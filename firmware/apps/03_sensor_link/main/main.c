/*
 * 03_sensor_link - the final firmware: the ESP32 becomes a "sensor chip"
 * that the Linux board talks to over the USB serial port (UART0).
 *
 *   ESP32 -> Linux:  $HELLO,1*XX  at start, then  $KSL,seq,temp,hum,light,motion*XX
 *   Linux -> ESP32:  $LED,1*XX  $INT,1000*XX      ESP32 answers  $ACK,LED*XX ...
 *
 * UART0 now carries ONLY protocol lines, so sdkconfig.defaults turns all
 * log output off (one stray log line would be a "bad line" for the driver).
 *
 * Two FreeRTOS tasks:
 *   link_rx_task  reads bytes, builds lines, obeys commands
 *   sensor_task   reads the sensors every interval and sends $KSL
 * A mutex makes sure their output lines never get mixed up.
 */
#include "driver/gpio.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "ksl_proto.h"
#include "sensors.h"

#define FW_VERSION          1
#define LINK_UART           UART_NUM_0      /* the USB serial chip */
#define LINK_BAUD           115200
#define LINK_RX_BUF         1024
#define LINK_READ_CHUNK     64
#define LINK_READ_WAIT_MS   100
#define DEFAULT_INTERVAL_MS 2000
#define TASK_STACK          4096

static SemaphoreHandle_t s_tx_lock;
static TaskHandle_t s_sensor_task;
static volatile uint32_t s_interval_ms = DEFAULT_INTERVAL_MS;

static void send_msg(const struct ksl_msg *m)
{
    char line[KSL_MAX_LINE + 2];
    int n = ksl_format(line, sizeof(line), m);

    if (n <= 0)
        return;
    xSemaphoreTake(s_tx_lock, portMAX_DELAY);
    uart_write_bytes(LINK_UART, line, (size_t)n);
    xSemaphoreGive(s_tx_lock);
}

static void send_ack(enum ksl_msg_type what)
{
    struct ksl_msg ack = { .type = KSL_MSG_ACK, .u.acked = what };

    send_msg(&ack);
}

static void handle_line(const struct ksl_line_buf *lb)
{
    struct ksl_msg m;

    if (ksl_parse(lb->buf, lb->len, &m) != KSL_OK)
        return;         /* damaged or unknown: Linux will retry */
    switch (m.type) {
    case KSL_MSG_LED:
        gpio_set_level(SENSOR_PIN_LED, m.u.led_on ? 1 : 0);
        send_ack(KSL_MSG_LED);
        break;
    case KSL_MSG_INT:
        s_interval_ms = m.u.interval_ms;    /* parser checked 500..60000 */
        send_ack(KSL_MSG_INT);
        xTaskNotifyGive(s_sensor_task);     /* use the new interval now */
        break;
    default:
        break;          /* readings/HELLO/ACK are ESP32 -> Linux only */
    }
}

static void link_rx_task(void *arg)
{
    struct ksl_line_buf lb;
    uint8_t chunk[LINK_READ_CHUNK];

    (void)arg;
    ksl_line_init(&lb);
    for (;;) {
        int n = uart_read_bytes(LINK_UART, chunk, sizeof(chunk),
                                pdMS_TO_TICKS(LINK_READ_WAIT_MS));
        int i;

        for (i = 0; i < n; i++) {
            if (ksl_line_feed(&lb, (char)chunk[i]) == 1)
                handle_line(&lb);
        }
    }
}

static void sensor_task(void *arg)
{
    struct ksl_msg m = { .type = KSL_MSG_READING };
    uint32_t seq = 0;

    (void)arg;
    for (;;) {
        sensors_read(&m.u.reading);
        m.u.reading.seq = ++seq;
        send_msg(&m);
        /* Sleep for one interval, or less if a new $INT arrives. */
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(s_interval_ms));
    }
}

static void link_uart_init(void)
{
    uart_config_t cfg = {
        .baud_rate = LINK_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    ESP_ERROR_CHECK(uart_driver_install(LINK_UART, LINK_RX_BUF, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(LINK_UART, &cfg));
}

void app_main(void)
{
    struct ksl_msg hello = { .type = KSL_MSG_HELLO, .u.fw_version = FW_VERSION };

    gpio_reset_pin(SENSOR_PIN_LED);
    gpio_set_direction(SENSOR_PIN_LED, GPIO_MODE_OUTPUT);
    gpio_set_level(SENSOR_PIN_LED, 0);
    sensors_init();
    link_uart_init();
    s_tx_lock = xSemaphoreCreateMutex();
    configASSERT(s_tx_lock);

    send_msg(&hello);   /* "I just started: send me your settings" */
    xTaskCreate(sensor_task, "sensor", TASK_STACK, NULL, 5, &s_sensor_task);
    xTaskCreate(link_rx_task, "link_rx", TASK_STACK, NULL, 6, NULL);
}
