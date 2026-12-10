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

test:
	@echo "no tests yet"

coverage:
	@echo "no coverage yet"

tools:
	@echo "no tools yet"

firmware:
	@echo "no firmware yet"

board:
	@echo "no board yet"

qemu-test:
	@echo "no qemu tests yet"

clean:
	rm -rf $(TEST_BIN) $(TOOLS_BIN) coverage
