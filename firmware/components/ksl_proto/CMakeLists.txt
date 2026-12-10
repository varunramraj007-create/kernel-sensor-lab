# Wraps the shared protocol (protocol/ at the top of the repo) as an
# ESP-IDF component, so the firmware uses the very same parser as the
# kernel driver and the PC tools.
idf_component_register(SRCS "${CMAKE_CURRENT_LIST_DIR}/../../../protocol/ksl_proto.c"
                       INCLUDE_DIRS "../../../protocol")
