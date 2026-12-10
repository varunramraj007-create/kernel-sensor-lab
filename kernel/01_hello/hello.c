// SPDX-License-Identifier: GPL-2.0
/*
 * hello.c - your first kernel module.
 *
 * A module is code you can add to (insmod/modprobe) and remove from (rmmod)
 * a running kernel. It has no main(): the kernel calls the function marked
 * with module_init() when it loads, and module_exit() when it unloads.
 * pr_info() is the kernel's printf; read its output with `dmesg`.
 */
#include <linux/init.h>
#include <linux/module.h>
#include <linux/printk.h>

static int __init ksl_hello_init(void)
{
	pr_info("ksl_hello: hello, kernel!\n");
	return 0;       /* 0 = loaded fine; a negative errno would refuse loading */
}

static void __exit ksl_hello_exit(void)
{
	pr_info("ksl_hello: goodbye\n");
}

module_init(ksl_hello_init);
module_exit(ksl_hello_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Kernel Sensor Lab");
MODULE_DESCRIPTION("Hello world: the smallest possible kernel module");
