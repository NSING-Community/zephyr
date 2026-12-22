# SPDX-License-Identifier: Apache-2.0

board_runner_args(jlink "--device=N32H765II" "--speed=100" "--iface=SWD" "--no-erase")
include(${ZEPHYR_BASE}/boards/common/jlink.board.cmake)
