# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.28.0)

find_package(Zephyr COMPONENTS unittest REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(n32h7_gpio_exti_unit)

target_include_directories(testbinary PRIVATE
  ${ZEPHYR_BASE}/soc/nsing/nsing_n32/common/n32h7
)
target_sources(testbinary PRIVATE main.c)
