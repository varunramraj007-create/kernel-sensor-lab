// SPDX-License-Identifier: GPL-2.0
/*
 * ksl_chardev.c - a character device: /dev/ksl_hello.
 *
 * "Everything is a file" in Linux. This module creates a device file;
 * whatever you write into it is kept in kernel memory and read back:
 *
 *   echo abc > /dev/ksl_hello
 *   cat /dev/ksl_hello            -> abc
 *
 * A "misc device" is the easiest way to get a /dev node: the kernel picks
 * the numbers and creates the file for us.
 */
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>

#define KSL_BUF_SIZE 256

static char ksl_buf[KSL_BUF_SIZE];
static size_t ksl_len;
static DEFINE_MUTEX(ksl_lock);  /* two programs may use the file at once */

static ssize_t ksl_read(struct file *file, char __user *ubuf,
			size_t count, loff_t *ppos)
{
	ssize_t ret;

	mutex_lock(&ksl_lock);
	/* Copies to user space and moves *ppos; returns 0 at the end (EOF). */
	ret = simple_read_from_buffer(ubuf, count, ppos, ksl_buf, ksl_len);
	mutex_unlock(&ksl_lock);
	return ret;
}

static ssize_t ksl_write(struct file *file, const char __user *ubuf,
			 size_t count, loff_t *ppos)
{
	if (count > KSL_BUF_SIZE)
		return -ENOSPC;     /* "No space left on device" */

	mutex_lock(&ksl_lock);
	/* Never touch a user pointer directly: copy_from_user checks it. */
	if (copy_from_user(ksl_buf, ubuf, count)) {
		mutex_unlock(&ksl_lock);
		return -EFAULT;
	}
	ksl_len = count;
	mutex_unlock(&ksl_lock);
	return count;
}

static const struct file_operations ksl_fops = {
	.owner = THIS_MODULE,
	.read  = ksl_read,
	.write = ksl_write,
};

static struct miscdevice ksl_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name  = "ksl_hello",           /* -> /dev/ksl_hello */
	.fops  = &ksl_fops,
	.mode  = 0666,
};

module_misc_device(ksl_misc);   /* registers on load, removes on unload */

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Kernel Sensor Lab");
MODULE_DESCRIPTION("Character device example: /dev/ksl_hello");
