# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0

# Shared N32H7 IP layer (N32H76x single-core and N32H78x dual-core)
zephyr_include_directories(${CMAKE_CURRENT_LIST_DIR})

if(CONFIG_N32H7_LOCK)
  zephyr_library_sources(${CMAKE_CURRENT_LIST_DIR}/n32h7_lock.c)
endif()

if(CONFIG_GPIO_N32H7 OR CONFIG_INTC_EXTI_N32H7 OR CONFIG_PINCTRL_N32H7)
  zephyr_library_sources(${CMAKE_CURRENT_LIST_DIR}/n32h7_gpioport.c)
  zephyr_library_sources(${CMAKE_CURRENT_LIST_DIR}/n32h7_owner.c)
endif()
