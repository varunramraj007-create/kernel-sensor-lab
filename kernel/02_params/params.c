// SPDX-License-Identifier: GPL-2.0
/*
 * params.c - module parameters.
 *
 * Values can be passed when loading:   modprobe params name=dell count=2
 * and (because of permission 0644) read or changed later in:
 *   /sys/module/params/parameters/name
 *   /sys/module/params/parameters/count
 */
#include <linux/init.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/printk.h>

#define KSL_COUNT_MAX 10

static char *name = "world";
module_param(name, charp, 0644);
MODULE_PARM_DESC(name, "Who to greet (default: world)");

static int count = 1;
module_param(count, int, 0644);
MODULE_PARM_DESC(count, "How many greetings, 1..10 (default: 1)");

static int __init ksl_params_init(void)
{
	int i;

	if (count < 1 || count > KSL_COUNT_MAX) {
		pr_err("ksl_params: count=%d is out of range 1..%d\n",
		       count, KSL_COUNT_MAX);
		return -EINVAL;     /* modprobe fails with "Invalid argument" */
	}
	for (i = 0; i < count; i++)
		pr_info("ksl_params: hello %s\n", name);
	return 0;
}

static void __exit ksl_params_exit(void)
{
	pr_info("ksl_params: bye %s\n", name);
}

module_init(ksl_params_init);
module_exit(ksl_params_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Kernel Sensor Lab");
MODULE_DESCRIPTION("Module parameters example");
