# Kernel Sensor Lab - top-level Makefile.
#
#   make test        host unit tests (no hardware, no Buildroot needed)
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

UNIT_TESTS := $(TEST_BIN)/test_proto

test: $(UNIT_TESTS)
	@for t in $(UNIT_TESTS); do ./$$t || exit 1; done
	@echo "ALL UNIT TESTS PASSED"

$(TEST_BIN) $(TOOLS_BIN):
	mkdir -p $@

$(TEST_BIN)/test_proto: tests/test_proto.c $(PROTO_SRC) $(PROTO_HDR) tests/test_util.h | $(TEST_BIN)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ tests/test_proto.c $(PROTO_SRC)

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

$(TOOLS_BIN)/fake_esp32: tools/fake_esp32.c $(PROTO_SRC) $(PROTO_HDR) | $(TOOLS_BIN)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ tools/fake_esp32.c $(PROTO_SRC)

firmware:
	@echo "no firmware yet"

board:
	@echo "no board yet"

qemu-test:
	@echo "no qemu tests yet"

clean:
	rm -rf $(TEST_BIN) $(TOOLS_BIN) coverage
