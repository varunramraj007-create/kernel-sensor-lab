// SPDX-License-Identifier: MIT
/*
 * ksl_proto_kernel.c - build the shared protocol code into this module.
 *
 * The real code lives in protocol/ksl_proto.c so the ESP32 firmware, the
 * PC tools and this driver all use the very same parser. Kbuild compiles
 * only files in the module's own folder, so we include it here.
 * (KSL_PROTO_DIR, set in Kbuild, points at the protocol/ folder.)
 */
#include "ksl_proto.c"
