################################################################################
#
# sensorview - user-space reader of the esp32_sensor sysfs files
#
################################################################################

SENSORVIEW_VERSION = 1.0
SENSORVIEW_SITE = $(BR2_EXTERNAL_KSL_PATH)/../userspace
SENSORVIEW_SITE_METHOD = local
SENSORVIEW_LICENSE = MIT

# Cross-compile with Buildroot's ARM compiler ($(TARGET_CC)).
define SENSORVIEW_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -std=c99 -Wall -Wextra \
		-o $(@D)/sensorview $(@D)/sensorview.c
endef

define SENSORVIEW_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/sensorview $(TARGET_DIR)/usr/bin/sensorview
endef

$(eval $(generic-package))
