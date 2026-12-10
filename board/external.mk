# Pull in every package defined in this external tree.
include $(sort $(wildcard $(BR2_EXTERNAL_KSL_PATH)/package/*/*.mk))
