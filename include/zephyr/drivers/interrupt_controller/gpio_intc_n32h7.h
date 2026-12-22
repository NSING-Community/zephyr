/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief N32H7 GPIO interrupt front-end public API.
 *
 * @defgroup n32h7_gpio_intc N32H7 GPIO interrupt front-end
 * @since 4.6
 * @{
 */

#ifndef ZEPHYR_INCLUDE_DRIVERS_INTERRUPT_CONTROLLER_GPIO_INTC_N32H7_H_
#define ZEPHYR_INCLUDE_DRIVERS_INTERRUPT_CONTROLLER_GPIO_INTC_N32H7_H_

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/drivers/interrupt_controller/intc_exti_n32h7.h>

typedef void (*n32_gpio_intc_cb_t)(uint16_t line, void *user);

/**
 * @brief Configure a GPIO EXTI line and register its callback.
 * @param line EXTI line 0-15
 * @param port GPIO port index
 * @param trig Trigger type
 * @param interrupt_enable Enable NVIC interrupt
 * @param event_enable Enable event wakeup
 * @param cb Callback invoked from ISR
 * @param user Callback user data
 * @retval 0 Success
 * @retval -EINVAL Invalid line, port or trigger
 * @retval -EBUSY Line busy or owned by another port
 */
int n32_gpio_intc_configure_line(uint16_t line, uint8_t port,
				 enum n32_exti_trigger trig,
				 bool interrupt_enable, bool event_enable,
				 n32_gpio_intc_cb_t cb, void *user);
/**
 * @brief Disable a GPIO EXTI line owned by a port.
 * @param line EXTI line 0-15
 * @param port Owning GPIO port index
 * @retval 0 Success
 * @retval -EINVAL Invalid line or port
 */
int n32_gpio_intc_disable_line(uint16_t line, uint8_t port);
/**
 * @brief Enable or disable the interrupt mask for an owned GPIO line.
 * @param line EXTI line 0-15
 * @param port Owning GPIO port index
 * @param enable true to enable
 * @retval 0 Success
 * @retval -EINVAL Invalid line or port
 */
int n32_gpio_intc_set_interrupt_mask(uint16_t line, uint8_t port, bool enable);
/**
 * @brief Return the local source port for a GPIO EXTI line.
 * @param line EXTI line 0-15
 * @retval Port index Configured source port
 * @retval -1 Unconfigured or invalid line
 */
int n32_gpio_intc_get_line_src_port(uint16_t line);
/**
 * @brief Register or replace the callback of a GPIO EXTI line.
 * @param line EXTI line 0-15
 * @param cb Callback invoked from ISR
 * @param user Callback user data
 * @retval 0 Success
 * @retval -EINVAL Invalid line or busy
 */
int n32_gpio_intc_set_irq_callback(uint16_t line, n32_gpio_intc_cb_t cb, void *user);
/**
 * @brief Remove the callback of a GPIO EXTI line.
 * @param line EXTI line 0-15
 * @retval 0 Success
 * @retval -EINVAL Invalid line
 */
int n32_gpio_intc_remove_irq_callback(uint16_t line);
/**
 * @brief Return pending bits for GPIO EXTI lines 0-15.
 */
uint32_t n32_gpio_intc_get_pending(void);

/** @} */

#endif /* ZEPHYR_INCLUDE_DRIVERS_INTERRUPT_CONTROLLER_GPIO_INTC_N32H7_H_ */
