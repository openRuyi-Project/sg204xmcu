# SPDX-License-Identifier: Apache-2.0
# Host tests. Run "make -C tests/host check".
# Set PACKAGE to a built sg2042-mcu.bin to check it as well.
# Set MCU_UTIL_SRC to the tools/util directory of the original firmware
# tree to run the original mcu-util tool against the register code.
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
APP := $(ROOT)/tests/host/target.c $(ROOT)/src/flash_window.c $(ROOT)/src/update.c
APP_CFLAGS := -I$(ROOT)/tests/host/shim -I$(ROOT)/src

TESTS := $(OUT)/test_boot $(OUT)/test_regs $(OUT)/test_identify $(OUT)/test_host \
	$(OUT)/test_power $(OUT)/check_package
ifneq ($(MCU_UTIL_SRC),)
TESTS += $(OUT)/test_mcu_util
endif

check: $(TESTS) $(OUT)/fixtures/a.bin
	$(OUT)/test_boot $(OUT)/fixtures
	$(OUT)/test_regs $(OUT)/fixtures
	$(OUT)/test_identify
	$(OUT)/test_host
	$(OUT)/test_power
ifneq ($(MCU_UTIL_SRC),)
	$(OUT)/test_mcu_util $(OUT)/fixtures
endif
ifneq ($(PACKAGE),)
	$(OUT)/check_package $(PACKAGE)
endif

$(OUT)/fixtures/a.bin: $(ROOT)/tests/host/make_fixtures.py $(ROOT)/scripts/mkpackage.py
	$(PYTHON) $< $(OUT)/fixtures

$(OUT)/test_boot: $(ROOT)/tests/host/test_boot.c $(COMMON) $(wildcard $(ROOT)/common/*.h)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^)

$(OUT)/test_regs: $(ROOT)/tests/host/test_regs.c $(APP) $(COMMON) $(wildcard $(ROOT)/common/*.h) \
		$(ROOT)/src/host_regs.c $(wildcard $(ROOT)/src/*.h) $(wildcard $(ROOT)/tests/host/*.h)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(APP_CFLAGS) -o $@ $(ROOT)/tests/host/test_regs.c $(APP) $(COMMON)

$(OUT)/test_identify: $(ROOT)/tests/host/test_identify.c $(ROOT)/src/identify.c \
		$(ROOT)/src/identify.h $(ROOT)/src/sensors.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(APP_CFLAGS) -o $@ $(filter %.c,$^)

$(OUT)/test_host: $(ROOT)/tests/host/test_host.c $(ROOT)/src/host.c $(ROOT)/src/host.h \
		$(wildcard $(ROOT)/tests/host/shim/*.h $(ROOT)/tests/host/shim/zephyr/*.h)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(APP_CFLAGS) -o $@ $<

$(OUT)/test_power: $(ROOT)/tests/host/test_power.c $(ROOT)/src/power.c $(ROOT)/src/power.h \
		$(ROOT)/src/host.h $(ROOT)/tests/host/shim/zephyr/drivers/gpio.h \
		$(wildcard $(ROOT)/tests/host/shim/zephyr/*.h)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(APP_CFLAGS) -o $@ $<

MCU_UTIL := $(addprefix $(MCU_UTIL_SRC)/,main.c gd32e50_util.c gd32f4xx_util.c stm32l0_util.c md5.c)

$(OUT)/mcu-util/%.o: $(MCU_UTIL_SRC)/%.c
	@mkdir -p $(dir $@)
	$(CC) -std=gnu11 -O1 -g -w -U_FORTIFY_SOURCE -Dmain=mcu_util_main \
		-DVERSION='"host-test"' -I$(MCU_UTIL_SRC) -c -o $@ $<

$(OUT)/test_mcu_util: $(ROOT)/tests/host/test_mcu_util.c $(APP) $(COMMON) \
		$(patsubst $(MCU_UTIL_SRC)/%.c,$(OUT)/mcu-util/%.o,$(MCU_UTIL)) \
		$(ROOT)/src/host_regs.c $(wildcard $(ROOT)/src/*.h) $(wildcard $(ROOT)/common/*.h)
	$(CC) $(CFLAGS) $(APP_CFLAGS) -Wl,--wrap=open,--wrap=close,--wrap=ioctl -o $@ \
		$(ROOT)/tests/host/test_mcu_util.c $(APP) $(COMMON) $(filter %.o,$^)

$(OUT)/check_package: $(ROOT)/tests/host/check_package.c $(COMMON) $(wildcard $(ROOT)/common/*.h) $(ROOT)/VERSION
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -DEXPECTED_VERSION=$(VERSION_MAJOR) -o $@ $(filter %.c,$^)

clean:
	rm -rf $(OUT)
