// SPDX-License-Identifier: GPL-2.0
/*
 * esp32_sensor - driver for an ESP32 "sensor chip" on a serial port.
 *
 * The device tree says (board/dts/ksl-vexpress.dts):
 *
 *     &v2m_serial1 { esp32-sensor { compatible = "ksl,esp32-sensor"; ... }; };
 *
 * so the kernel's serdev bus hands UART1 to this driver. The ESP32 sends
 * text lines (see protocol/ksl_proto.h); we keep the newest reading and
 * show it as files in sysfs:
 *
 *   /sys/bus/serial/devices/serial0-0/temperature   milli-degC  (24600 = 24.6 C)
 *   .../humidity      milli-%     .../light   0-100 %    .../motion  0/1
 *   .../seq  .../last_update_ms  .../errors  .../fw_version
 *
 * The ESP32's LED becomes a normal Linux LED:
 *
 *   /sys/class/leds/esp32:blue/brightness   (0/1, and triggers like heartbeat)
 *
 * Commands to the ESP32 ($LED, $INT) must be confirmed with $ACK. We keep a
 * "desired" and an "acked" copy of each setting; a work item sends whatever
 * differs, retries 3 times, and re-sends everything when the ESP32 says
 * $HELLO (it just rebooted and forgot its settings).
 */
#include <linux/device.h>
#include <linux/jiffies.h>
#include <linux/leds.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/property.h>
#include <linux/serdev.h>
#include <linux/slab.h>
#include <linux/sysfs.h>
#include <linux/workqueue.h>

#include "ksl_proto.h"

#define ESP32_BAUD              115200
#define ESP32_DEFAULT_INTERVAL  2000    /* ms, if the device tree says nothing */
#define ESP32_ACK_TIMEOUT_MS    500
#define ESP32_MAX_ATTEMPTS      3
#define ESP32_WRITE_TIMEOUT_MS  100

enum esp32_cmd {
	ESP32_CMD_NONE,
	ESP32_CMD_LED,
	ESP32_CMD_INT,
};

struct esp32_sensor {
	struct serdev_device *serdev;
	struct led_classdev led;
	struct delayed_work sync_work;

	/*
	 * lock protects every field below. It is a mutex (may sleep) because
	 * all users run in process context: serdev receive callbacks, sysfs
	 * reads, the LED's brightness_set_blocking and our work item.
	 */
	struct mutex lock;
	struct ksl_line_buf lb;         /* bytes of the line being received */
	struct ksl_reading last;        /* newest good reading */
	bool have_reading;
	unsigned long last_jiffies;     /* when "last" arrived */
	u32 errors;                     /* damaged/impossible lines + failed commands */
	u32 fw_version;                 /* from $HELLO, 0 = not seen yet */

	/* Command sync: send whatever differs between desired and acked. */
	int desired_led;
	int acked_led;                  /* -1 = unknown (after probe or $HELLO) */
	u32 desired_interval;
	u32 acked_interval;             /* 0 = unknown */
	enum esp32_cmd inflight;        /* command waiting for its $ACK */
	u32 inflight_value;
	int attempts;
	bool stalled;                   /* gave up; wait for a change or $HELLO */
	bool removing;                  /* driver is going away: queue nothing */
};

/* Run the sync work now. Call with es->lock held. */
static void esp32_kick_sync(struct esp32_sensor *es)
{
	if (!es->removing)
		mod_delayed_work(system_wq, &es->sync_work, 0);
}

/* ---------- receiving ---------- */

/*
 * $ACK has no sequence number, so a late duplicate ACK (from a retry) could
 * in theory confirm the next command of the same type. The window is tiny
 * and the next $HELLO resync repairs it; a real product would number its
 * commands.
 */
static void esp32_handle_ack(struct esp32_sensor *es, enum ksl_msg_type what)
{
	if (es->inflight == ESP32_CMD_LED && what == KSL_MSG_LED)
		es->acked_led = es->inflight_value;
	else if (es->inflight == ESP32_CMD_INT && what == KSL_MSG_INT)
		es->acked_interval = es->inflight_value;
	else
		return;         /* late duplicate ACK from a retry: ignore */

	es->inflight = ESP32_CMD_NONE;
	esp32_kick_sync(es);    /* maybe another setting is waiting */
}

/* One complete line arrived. Call with es->lock held. */
static void esp32_handle_line(struct esp32_sensor *es)
{
	struct device *dev = &es->serdev->dev;
	struct ksl_msg msg;
	int rc = ksl_parse(es->lb.buf, es->lb.len, &msg);

	if (rc == KSL_ERR_NO_START) {
		/* No '$' at all: ESP32 boot text, not a protocol line. */
		dev_dbg(dev, "ignored non-protocol line\n");
		return;
	}
	if (rc != KSL_OK) {
		es->errors++;
		dev_warn_ratelimited(dev, "bad line from ESP32 (error %d)\n", rc);
		return;
	}

	switch (msg.type) {
	case KSL_MSG_READING:
		es->last = msg.u.reading;
		es->have_reading = true;
		es->last_jiffies = jiffies;
		dev_dbg(dev, "reading seq=%u temp=%d hum=%d light=%u motion=%u\n",
			msg.u.reading.seq, msg.u.reading.temp_centi_c,
			msg.u.reading.hum_centi_pct, msg.u.reading.light_pct,
			msg.u.reading.motion);
		break;
	case KSL_MSG_HELLO:
		es->fw_version = msg.u.fw_version;
		dev_info(dev, "ESP32 firmware %u says hello, sending settings\n",
			 msg.u.fw_version);
		es->acked_led = -1;
		es->acked_interval = 0;
		es->inflight = ESP32_CMD_NONE;
		es->stalled = false;
		esp32_kick_sync(es);
		break;
	case KSL_MSG_ACK:
		dev_dbg(dev, "ACK %s\n",
			msg.u.acked == KSL_MSG_LED ? "LED" : "INT");
		esp32_handle_ack(es, msg.u.acked);
		break;
	default:
		dev_dbg(dev, "ignored command-type line from ESP32\n");
		break;
	}
}

/* serdev calls this (in process context) whenever bytes arrive on UART1. */
static size_t esp32_receive_buf(struct serdev_device *serdev,
				const u8 *data, size_t count)
{
	struct esp32_sensor *es = serdev_device_get_drvdata(serdev);
	size_t i;

	mutex_lock(&es->lock);
	for (i = 0; i < count; i++) {
		int rc = ksl_line_feed(&es->lb, (char)data[i]);

		if (rc == 1) {
			esp32_handle_line(es);
		} else if (rc < 0) {
			es->errors++;
			dev_warn_ratelimited(&serdev->dev,
					     "dropped an over-long line\n");
		}
	}
	mutex_unlock(&es->lock);
	return count;           /* we always take every byte */
}

static const struct serdev_device_ops esp32_serdev_ops = {
	.receive_buf  = esp32_receive_buf,
	.write_wakeup = serdev_device_write_wakeup,
};

/* ---------- sending commands ---------- */

/*
 * Pick the command to send (or re-send). Returns the length of the line in
 * buf, or 0 when there is nothing to do. Call with es->lock held.
 */
static int esp32_next_command(struct esp32_sensor *es, char *buf, size_t size)
{
	struct device *dev = &es->serdev->dev;
	struct ksl_msg msg = { 0 };
	int len;

	if (es->inflight != ESP32_CMD_NONE &&
	    es->attempts >= ESP32_MAX_ATTEMPTS) {
		u32 wanted = es->inflight == ESP32_CMD_LED ?
			     (u32)es->desired_led : es->desired_interval;

		es->errors++;
		dev_warn_ratelimited(dev, "ESP32 did not answer %s after %d tries\n",
				     es->inflight == ESP32_CMD_LED ? "LED" : "INT",
				     ESP32_MAX_ATTEMPTS);
		/* Stall only if nobody asked for something new meanwhile. */
		es->stalled = wanted == es->inflight_value;
		es->inflight = ESP32_CMD_NONE;
		if (es->stalled)
			return 0;
	}

	if (es->inflight == ESP32_CMD_NONE) {
		if (es->stalled)
			return 0;
		if (es->desired_interval != es->acked_interval) {
			es->inflight = ESP32_CMD_INT;
			es->inflight_value = es->desired_interval;
		} else if (es->desired_led != es->acked_led) {
			es->inflight = ESP32_CMD_LED;
			es->inflight_value = es->desired_led;
		} else {
			return 0;       /* ESP32 already has every setting */
		}
		es->attempts = 0;
	}

	if (es->inflight == ESP32_CMD_INT) {
		msg.type = KSL_MSG_INT;
		msg.u.interval_ms = es->inflight_value;
	} else {
		msg.type = KSL_MSG_LED;
		msg.u.led_on = es->inflight_value;
	}
	len = ksl_format(buf, size, &msg);
	if (len < 0) {          /* cannot happen with checked values */
		es->inflight = ESP32_CMD_NONE;
		return 0;
	}
	es->attempts++;
	return len;
}

static void esp32_sync_work(struct work_struct *work)
{
	struct esp32_sensor *es = container_of(to_delayed_work(work),
					       struct esp32_sensor, sync_work);
	char line[KSL_MAX_LINE + 2];
	int len;

	mutex_lock(&es->lock);
	len = es->removing ? 0 : esp32_next_command(es, line, sizeof(line));
	mutex_unlock(&es->lock);
	if (len == 0)
		return;

	/* Write without holding the lock: the receive path needs it. */
	serdev_device_write(es->serdev, line, len,
			    msecs_to_jiffies(ESP32_WRITE_TIMEOUT_MS));

	/*
	 * No ACK in time? Then this work runs again and retries. An ACK
	 * re-queues it immediately instead (mod_delayed_work in the ACK path).
	 */
	mutex_lock(&es->lock);
	if (!es->removing)
		queue_delayed_work(system_wq, &es->sync_work,
				   msecs_to_jiffies(ESP32_ACK_TIMEOUT_MS));
	mutex_unlock(&es->lock);
}

/* ---------- the LED ---------- */

/*
 * The LED core calls this in process context. Triggers such as "timer" may
 * call it very often; we only record the newest wish, so a flood of changes
 * collapses into "send the latest value".
 */
static int esp32_led_set(struct led_classdev *cdev, enum led_brightness value)
{
	struct esp32_sensor *es = container_of(cdev, struct esp32_sensor, led);

	mutex_lock(&es->lock);
	es->desired_led = value ? 1 : 0;
	es->stalled = false;
	/* If a command is waiting for its ACK, the ACK will kick the work. */
	if (es->inflight == ESP32_CMD_NONE)
		esp32_kick_sync(es);
	mutex_unlock(&es->lock);
	return 0;
}

/* ---------- sysfs files ---------- */

enum esp32_field {
	F_TEMPERATURE, F_HUMIDITY, F_LIGHT, F_MOTION, F_SEQ, F_AGE,
};

static ssize_t esp32_show_field(struct device *dev, char *buf,
				enum esp32_field field)
{
	struct esp32_sensor *es = dev_get_drvdata(dev);
	struct ksl_reading r;
	unsigned long age;
	bool have;

	mutex_lock(&es->lock);
	have = es->have_reading;
	r = es->last;
	age = jiffies - es->last_jiffies;
	mutex_unlock(&es->lock);

	if (!have)
		return -ENODATA;        /* cat prints "No data available" */

	switch (field) {
	case F_TEMPERATURE:
		if (r.temp_centi_c == KSL_VALUE_NA)
			return -ENODATA;
		return sysfs_emit(buf, "%d\n", r.temp_centi_c * 10);
	case F_HUMIDITY:
		if (r.hum_centi_pct == KSL_VALUE_NA)
			return -ENODATA;
		return sysfs_emit(buf, "%d\n", r.hum_centi_pct * 10);
	case F_LIGHT:
		return sysfs_emit(buf, "%u\n", r.light_pct);
	case F_MOTION:
		return sysfs_emit(buf, "%u\n", r.motion);
	case F_SEQ:
		return sysfs_emit(buf, "%u\n", r.seq);
	case F_AGE:
		return sysfs_emit(buf, "%u\n", jiffies_to_msecs(age));
	}
	return -EINVAL;
}

#define ESP32_FIELD_ATTR(_name, _field)                                   \
static ssize_t _name##_show(struct device *dev,                           \
			    struct device_attribute *attr, char *buf)     \
{                                                                         \
	return esp32_show_field(dev, buf, _field);                        \
}                                                                         \
static DEVICE_ATTR_RO(_name)

ESP32_FIELD_ATTR(temperature, F_TEMPERATURE);
ESP32_FIELD_ATTR(humidity, F_HUMIDITY);
ESP32_FIELD_ATTR(light, F_LIGHT);
ESP32_FIELD_ATTR(motion, F_MOTION);
ESP32_FIELD_ATTR(seq, F_SEQ);
ESP32_FIELD_ATTR(last_update_ms, F_AGE);

static ssize_t errors_show(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	struct esp32_sensor *es = dev_get_drvdata(dev);
	u32 v;

	mutex_lock(&es->lock);
	v = es->errors;
	mutex_unlock(&es->lock);
	return sysfs_emit(buf, "%u\n", v);
}
static DEVICE_ATTR_RO(errors);

static ssize_t fw_version_show(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	struct esp32_sensor *es = dev_get_drvdata(dev);
	u32 v;

	mutex_lock(&es->lock);
	v = es->fw_version;
	mutex_unlock(&es->lock);
	return sysfs_emit(buf, "%u\n", v);
}
static DEVICE_ATTR_RO(fw_version);

static struct attribute *esp32_attrs[] = {
	&dev_attr_temperature.attr,
	&dev_attr_humidity.attr,
	&dev_attr_light.attr,
	&dev_attr_motion.attr,
	&dev_attr_seq.attr,
	&dev_attr_last_update_ms.attr,
	&dev_attr_errors.attr,
	&dev_attr_fw_version.attr,
	NULL
};
ATTRIBUTE_GROUPS(esp32);

/* ---------- probe / remove ---------- */

static u32 esp32_read_interval(struct device *dev)
{
	u32 ms = ESP32_DEFAULT_INTERVAL;

	if (device_property_read_u32(dev, "poll-interval-ms", &ms))
		return ESP32_DEFAULT_INTERVAL;
	if (ms < KSL_INT_MIN_MS || ms > KSL_INT_MAX_MS) {
		dev_warn(dev, "poll-interval-ms=%u out of range %d..%d, using %d\n",
			 ms, KSL_INT_MIN_MS, KSL_INT_MAX_MS,
			 ESP32_DEFAULT_INTERVAL);
		return ESP32_DEFAULT_INTERVAL;
	}
	return ms;
}

/* The kernel calls probe when the device tree node matches our driver. */
static int esp32_probe(struct serdev_device *serdev)
{
	struct device *dev = &serdev->dev;
	struct esp32_sensor *es;
	unsigned int baud;
	int ret;

	es = devm_kzalloc(dev, sizeof(*es), GFP_KERNEL);
	if (!es)
		return -ENOMEM;

	es->serdev = serdev;
	mutex_init(&es->lock);
	ksl_line_init(&es->lb);
	INIT_DELAYED_WORK(&es->sync_work, esp32_sync_work);
	es->desired_led = 0;
	es->acked_led = -1;
	es->desired_interval = esp32_read_interval(dev);
	es->acked_interval = 0;

	serdev_device_set_drvdata(serdev, es);
	serdev_device_set_client_ops(serdev, &esp32_serdev_ops);

	ret = serdev_device_open(serdev);
	if (ret)
		return dev_err_probe(dev, ret, "cannot open the UART\n");

	baud = serdev_device_set_baudrate(serdev, ESP32_BAUD);
	if (baud != ESP32_BAUD)
		dev_warn(dev, "UART runs at %u baud, wanted %d\n", baud, ESP32_BAUD);
	serdev_device_set_flow_control(serdev, false);
	ret = serdev_device_set_parity(serdev, SERDEV_PARITY_NONE);
	if (ret)
		dev_warn(dev, "cannot set parity (%d)\n", ret);

	es->led.name = "esp32:blue";
	es->led.max_brightness = 1;
	es->led.brightness_set_blocking = esp32_led_set;
	ret = led_classdev_register(dev, &es->led);
	if (ret) {
		serdev_device_close(serdev);
		return dev_err_probe(dev, ret, "cannot register the LED\n");
	}

	/* Send the report interval (and LED off) as soon as possible. */
	queue_delayed_work(system_wq, &es->sync_work, 0);
	dev_info(dev, "ESP32 sensor ready, asking for a reading every %u ms\n",
		 es->desired_interval);
	return 0;
}

static void esp32_remove(struct serdev_device *serdev)
{
	struct esp32_sensor *es = serdev_device_get_drvdata(serdev);
	struct ksl_msg off = { .type = KSL_MSG_LED, .u.led_on = 0 };
	char line[KSL_MAX_LINE + 2];
	bool led_maybe_on;
	int len;

	led_classdev_unregister(&es->led);

	mutex_lock(&es->lock);
	es->removing = true;            /* nobody may queue the work now */
	led_maybe_on = es->acked_led != 0;
	mutex_unlock(&es->lock);
	cancel_delayed_work_sync(&es->sync_work);

	/*
	 * The work that would send "LED off" was just cancelled, so send it
	 * once ourselves (best effort: no ACK, no retry) and leave the ESP32
	 * LED dark after rmmod.
	 */
	len = ksl_format(line, sizeof(line), &off);
	if (led_maybe_on && len > 0)
		serdev_device_write(serdev, line, len,
				    msecs_to_jiffies(ESP32_WRITE_TIMEOUT_MS));

	serdev_device_close(serdev);    /* no more receive_buf calls after this */
	dev_info(&serdev->dev, "ESP32 sensor removed\n");
}

static const struct of_device_id esp32_of_match[] = {
	{ .compatible = "ksl,esp32-sensor" },
	{ }
};
MODULE_DEVICE_TABLE(of, esp32_of_match);

static struct serdev_device_driver esp32_driver = {
	.probe  = esp32_probe,
	.remove = esp32_remove,
	.driver = {
		.name           = "esp32_sensor",
		.of_match_table = esp32_of_match,
		.dev_groups     = esp32_groups,
	},
};
module_serdev_device_driver(esp32_driver);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Kernel Sensor Lab");
MODULE_DESCRIPTION("ESP32 sensor on a serial port (serdev, sysfs, LED class)");
