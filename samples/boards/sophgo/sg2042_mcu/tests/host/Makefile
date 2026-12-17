# SPDX-License-Identifier: Apache-2.0
# Host tests. Run "make -C tests/host check".
# Set PACKAGE to a built sg2042-mcu.bin to check it as well.
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../..)
include $(ROOT)/VERSION
OUT ?= $(ROOT)/tests/host/out
CC ?= cc
PYTHON ?= python3
CFLAGS += -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
	-I$(ROOT)/common -I$(ROOT)/tests/host
COMMON := $(ROOT)/common/boot.c $(ROOT)/common/update_log.c $(ROOT)/common/image.c \
	$(ROOT)/common/crc32.c $(ROOT)/tests/host/flash_sim.c

.PHONY: check clean
APP_CFLAGS := -I$(ROOT)/tests/host/shim -I$(ROOT)/src

TESTS := $(OUT)/test_boot $(OUT)/test_identify $(OUT)/check_package
check: $(TESTS) $(OUT)/fixtures/a.bin
	$(OUT)/test_boot $(OUT)/fixtures
	$(OUT)/test_identify
ifneq ($(PACKAGE),)
	$(OUT)/check_package $(PACKAGE)
endif

$(OUT)/fixtures/a.bin: $(ROOT)/tests/host/make_fixtures.py $(ROOT)/scripts/mkpackage.py
	$(PYTHON) $< $(OUT)/fixtures

$(OUT)/test_boot: $(ROOT)/tests/host/test_boot.c $(COMMON) $(wildcard $(ROOT)/common/*.h)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(OUT)/test_identify: $(ROOT)/tests/host/test_identify.c $(ROOT)/src/identify.c \
		$(ROOT)/src/identify.h $(ROOT)/src/sensors.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(APP_CFLAGS) -o $@ $(filter %.c,$^)

$(OUT)/check_package: $(ROOT)/tests/host/check_package.c $(COMMON) $(wildcard $(ROOT)/common/*.h) $(ROOT)/VERSION
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -DEXPECTED_VERSION=$(VERSION_MAJOR) -o $@ $(filter %.c,$^)

clean:
	rm -rf $(OUT)
