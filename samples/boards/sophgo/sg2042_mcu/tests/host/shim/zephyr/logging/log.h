/* SPDX-License-Identifier: Apache-2.0 */
#ifndef SHIM_ZEPHYR_LOG_H
#define SHIM_ZEPHYR_LOG_H

#include <stdio.h>

#define LOG_MODULE_REGISTER(name)
#define LOG_ERR(...) (printf("err: " __VA_ARGS__), printf("\n"))
#define LOG_WRN(...) (printf("wrn: " __VA_ARGS__), printf("\n"))
#define LOG_INF(...) (printf("inf: " __VA_ARGS__), printf("\n"))

#endif
