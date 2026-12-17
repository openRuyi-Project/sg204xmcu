# SPDX-License-Identifier: Apache-2.0
board_runner_args(pyocd "--target=gd32e503vc")
include(${ZEPHYR_BASE}/boards/common/pyocd.board.cmake)
