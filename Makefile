# Kernel Sensor Lab - top-level Makefile.
#
#   make test        host unit tests + sensorview test (no hardware, no Buildroot)
#   make coverage    line coverage of the shared protocol code
#   make tools       build tools/bin/fake_esp32 (pretend ESP32)
#   make firmware    build all ESP32 apps (needs ESP-IDF: . ~/esp/esp-idf/export.sh)
#   make board       build the emulated board with Buildroot (30-90 min first time)
#   make qemu-test   boot the board with the fake ESP32 and run every in-board check
#   make clean
#
# Override the Buildroot locations if yours differ:
#   make board BUILDROOT_DIR=~/buildroot BR_OUT=~/br-ksl

CC      ?= gcc
CFLAGS  ?= -std=c99 -Wall -Wextra -Werror -O2 -g
CPPFLAGS += -Iprotocol -Itests

BUILDROOT_DIR ?= $(HOME)/buildroot
BR_OUT        ?= $(HOME)/br-ksl

TEST_BIN  := tests/bin
TOOLS_BIN := tools/bin

.PHONY: all test coverage tools firmware board qemu-test clean

all: test tools

PROTO_SRC := protocol/ksl_proto.c
PROTO_HDR := protocol/ksl_proto.h

UNIT_TESTS := $(TEST_BIN)/test_proto $(TEST_BIN)/test_sensor_math

# Pure (hardware-free) parts of the ESP32 firmware, tested on the PC.
FW_PURE_SRC := firmware/components/dht22/dht22_decode.c                firmware/components/sensors/sensor_math.c
FW_PURE_INC := -Ifirmware/components/dht22 -Ifirmware/components/sensors

APP_BIN := userspace/bin

test: $(UNIT_TESTS) $(APP_BIN)/sensorview
	@for t in $(UNIT_TESTS); do ./$$t || exit 1; done
	@sh tests/test_sensorview.sh
	@echo "ALL UNIT TESTS PASSED"

$(TEST_BIN) $(TOOLS_BIN) $(APP_BIN):
	mkdir -p $@

$(TEST_BIN)/test_proto: tests/test_proto.c $(PROTO_SRC) $(PROTO_HDR) tests/test_util.h | $(TEST_BIN)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ tests/test_proto.c $(PROTO_SRC)

$(TEST_BIN)/test_sensor_math: tests/test_sensor_math.c $(FW_PURE_SRC) tests/test_util.h | $(TEST_BIN)
	$(CC) $(CPPFLAGS) $(FW_PURE_INC) $(CFLAGS) -o $@ tests/test_sensor_math.c $(FW_PURE_SRC)

# Line coverage of the shared protocol code; fails below 80 %.
COV_MIN := 80
coverage:
	@mkdir -p coverage
	$(CC) $(CPPFLAGS) -std=c99 -O0 -g --coverage -c $(PROTO_SRC) -o coverage/ksl_proto.o
	$(CC) $(CPPFLAGS) -std=c99 -O0 -g -c tests/test_proto.c -o coverage/test_proto.o
	$(CC) --coverage -o coverage/test_proto coverage/test_proto.o coverage/ksl_proto.o
	@./coverage/test_proto > /dev/null
	@gcov -n -o coverage $(PROTO_SRC) | grep -A1 "ksl_proto.c'" | tail -1 | \
	  awk -F'[:%]' '{ print "protocol/ksl_proto.c line coverage:" $$2 "%"; \
	                 if ($$2 + 0 < $(COV_MIN)) { print "below $(COV_MIN)%"; exit 1 } }'

tools: $(TOOLS_BIN)/fake_esp32

# sensorview built for the PC (the board gets its own ARM build from Buildroot).
$(APP_BIN)/sensorview: userspace/sensorview.c | $(APP_BIN)
	$(CC) $(CFLAGS) -o $@ userspace/sensorview.c

$(TOOLS_BIN)/fake_esp32: tools/fake_esp32.c $(PROTO_SRC) $(PROTO_HDR) | $(TOOLS_BIN)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ tools/fake_esp32.c $(PROTO_SRC)

FW_APPS := 01_blink 02_sensors_print 03_sensor_link

# Builds every ESP32 app. Flashing is a separate, manual step (README stage 1).
firmware:
	@test -n "$(IDF_PATH)" || { echo "ESP-IDF not loaded: run  . ~/esp/esp-idf/export.sh  first"; exit 1; }
	@for app in $(FW_APPS); do \
	  echo "=== firmware/apps/$$app"; \
	  (cd firmware/apps/$$app && idf.py build) || exit 1; \
	done
	@echo "ALL FIRMWARE APPS BUILT"

# Applies board/configs/ksl_defconfig on the first run and whenever that file
# changed since (it replaces settings made with menuconfig; keep yours with
# make -C ~/br-ksl savedefconfig). Then builds whatever is out of date.
board: $(BR_OUT)/.config
	$(MAKE) -C $(BR_OUT)

$(BR_OUT)/.config: board/configs/ksl_defconfig
	@test -d $(BUILDROOT_DIR) || { echo "Buildroot not found at $(BUILDROOT_DIR) (see README stage 2)"; exit 1; }
	$(MAKE) -C $(BUILDROOT_DIR) O=$(BR_OUT) BR2_EXTERNAL=$(CURDIR)/board ksl_defconfig

qemu-test:
	BR_OUT=$(BR_OUT) tests/qemu_boot_test.sh $(QEMU_GROUPS)

clean:
	rm -rf $(TEST_BIN) $(TOOLS_BIN) $(APP_BIN) coverage
