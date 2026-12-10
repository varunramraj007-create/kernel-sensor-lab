################################################################################
#
# ksl-modules - out-of-tree kernel modules from kernel/ in this repository
#
################################################################################

KSL_MODULES_VERSION = 1.0
KSL_MODULES_SITE = $(BR2_EXTERNAL_KSL_PATH)/../kernel
KSL_MODULES_SITE_METHOD = local
KSL_MODULES_LICENSE = GPL-2.0

# One folder per module (each has its own Kbuild file).
KSL_MODULES_MODULE_SUBDIRS = 01_hello 02_params 03_chardev esp32_sensor

# esp32_sensor includes the shared protocol code from protocol/.
KSL_MODULES_MODULE_MAKE_OPTS = KSL_PROTO_DIR=$(BR2_EXTERNAL_KSL_PATH)/../protocol

$(eval $(kernel-module))
$(eval $(generic-package))
