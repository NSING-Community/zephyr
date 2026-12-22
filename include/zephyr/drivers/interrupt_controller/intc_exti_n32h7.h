/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief N32H76x/N32H78x EXTI interrupt controller public API.
 *
 * @defgroup n32h7_exti N32H7 EXTI controller
 * @since 4.6
 * @{
 */

#ifndef ZEPHYR_INCLUDE_DRIVERS_INTERRUPT_CONTROLLER_INTC_EXTI_N32H7_H_
#define ZEPHYR_INCLUDE_DRIVERS_INTERRUPT_CONTROLLER_INTC_EXTI_N32H7_H_

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/types.h>
#include <zephyr/sys/util.h>

#define N32_EXTI_NUM_LINES      91U
#define N32_EXTI_NUM_GPIO_LINES 16U

#define N32_EXTI_CORE_EITHER 0U
#define N32_EXTI_CORE_CM7    1U
#define N32_EXTI_CORE_CM4    2U

enum n32_exti_line_kind {
	N32_EXTI_LINE_RESERVED = 0,
	N32_EXTI_LINE_CONFIGURABLE = 1,
	N32_EXTI_LINE_DIRECT = 2,
};

enum n32_exti_trigger {
	N32_EXTI_TRIG_NONE = 0,
	N32_EXTI_TRIG_RISING = 1,
	N32_EXTI_TRIG_FALLING = 2,
	N32_EXTI_TRIG_BOTH = 3,
};

enum n32_exti_wakeup {
	N32_EXTI_WAKE_ANY = 0,
	N32_EXTI_WAKE_CM7 = 1,
	N32_EXTI_WAKE_CM4 = 2,
	N32_EXTI_WAKE_NONE = 3,
};

#define N32_EXTI_WAKE_M7 N32_EXTI_WAKE_CM7

struct n32_exti_line_info {
	enum n32_exti_line_kind kind;
	uint8_t reg_bit;
	uint8_t gpio;
	uint8_t nvic_connected;
	uint8_t wakeup;
	uint8_t irq_core;
	int16_t irq;
	const char *name;
};

struct n32_exti_line_config {
	enum n32_exti_trigger trigger;
	bool interrupt_enable;
	bool event_enable;
};

/**
 * @brief Get static metadata for an EXTI line.
 * @param line Logical EXTI line
 * @param info Destination metadata
 * @retval 0 Success
 * @retval -EINVAL Invalid line or NULL pointer
 */
int n32_exti_get_line_info(uint16_t line, struct n32_exti_line_info *info);
/**
 * @brief Configure a non-GPIO configurable or direct EXTI line.
 * @param line Logical EXTI line
 * @param cfg Line configuration
 * @retval 0 Success
 * @retval -EINVAL Invalid line or configuration
 * @retval -ENOTSUP Unsupported direct-line interrupt
 * @retval -ENODEV Controller not ready
 */
int n32_exti_configure_line(uint16_t line, const struct n32_exti_line_config *cfg);
/**
 * @brief Configure a GPIO-backed EXTI line source and trigger.
 * @param line Logical EXTI line
 * @param port GPIO port index (0 = GPIOA)
 * @param cfg Line configuration
 * @retval 0 Success
 * @retval -EINVAL Invalid line, port or configuration
 * @retval -ENOTSUP Unsupported direct-line interrupt
 * @retval -EBUSY Peer owns the line with a different configuration
 */
int n32_exti_gpio_configure(uint16_t line, uint8_t port,
			    const struct n32_exti_line_config *cfg);
/**
 * @brief Disable and release a configurable EXTI line.
 * @param line Logical EXTI line
 * @retval 0 Success
 * @retval -EINVAL Invalid or reserved line
 * @retval -ENODEV Controller not ready
 */
int n32_exti_disable_line(uint16_t line);

/**
 * @brief Enable or disable the current core interrupt mask for a line.
 * @param line Logical EXTI line
 * @param enable true to enable
 * @retval 0 Success
 * @retval -EINVAL Invalid or reserved line
 * @retval -ENOTSUP Direct line without NVIC connection
 */
int n32_exti_set_interrupt_mask(uint16_t line, bool enable);
/**
 * @brief Read the current core interrupt mask for a line.
 * @param line Logical EXTI line
 * @param enable Destination mask value
 * @retval 0 Success
 * @retval -EINVAL Invalid line or NULL pointer
 */
int n32_exti_get_interrupt_mask(uint16_t line, bool *enable);
/**
 * @brief Enable or disable the current core event mask for a line.
 * @param line Logical EXTI line
 * @param enable true to enable
 * @retval 0 Success
 * @retval -EINVAL Invalid line or missing trigger
 */
int n32_exti_set_event_mask(uint16_t line, bool enable);
/**
 * @brief Read the current core event mask for a line.
 * @param line Logical EXTI line
 * @param enable Destination mask value
 * @retval 0 Success
 * @retval -EINVAL Invalid line or NULL pointer
 */
int n32_exti_get_event_mask(uint16_t line, bool *enable);

/**
 * @brief Clear the pending flag for a configurable line.
 * @param line Logical EXTI line
 * @retval 0 Success
 * @retval -EINVAL Invalid line
 */
int n32_exti_clear_pending(uint16_t line);
/**
 * @brief Read the pending flag for a configurable line.
 * @param line Logical EXTI line
 * @param pending Destination pending value
 * @retval 0 Success
 * @retval -EINVAL Invalid line or NULL pointer
 */
int n32_exti_is_pending(uint16_t line, bool *pending);
/**
 * @brief Return the pending bitmap for EXTI lines 0-15.
 */
uint32_t n32_exti_get_pending_bank0(void);

/**
 * @brief Trigger a software interrupt on a configurable line.
 * @param line Logical EXTI line
 * @retval 0 Success
 * @retval -EINVAL Invalid line
 * @retval -ENODEV Controller not ready
 */
int n32_exti_sw_interrupt(uint16_t line);

/**
 * @brief Configure interrupt/event masks for a direct-event line.
 * @param line Logical EXTI line
 * @param interrupt_enable Enable NVIC interrupt
 * @param event_enable Enable event wakeup
 * @retval 0 Success
 * @retval -EINVAL Invalid line
 * @retval -ENOTSUP Direct line without NVIC connection
 */
int n32_exti_drc_configure(uint16_t line, bool interrupt_enable, bool event_enable);
/**
 * @brief Read the masks of a direct-event line.
 * @param line Logical EXTI line
 * @param interrupt_enable Destination interrupt mask
 * @param event_enable Destination event mask
 * @retval 0 Success
 * @retval -EINVAL Invalid line or NULL pointer
 */
int n32_exti_drc_get_mask(uint16_t line, bool *interrupt_enable, bool *event_enable);

/**
 * @brief Select the EXTI line used for trigger selection.
 * @param line TSSEL line index 0-15
 * @retval 0 Success
 * @retval -EINVAL Invalid line
 * @retval -ENODEV Controller not ready
 */
int n32_exti_tssel_select(uint8_t line);
/**
 * @brief Read the selected trigger-selection line.
 * @param line Destination TSSEL line index
 * @retval 0 Success
 * @retval -EINVAL NULL pointer
 */
int n32_exti_tssel_get(uint8_t *line);

/**
 * @brief Read back the AFIO GPIO source port for an EXTI line.
 * @param line Logical EXTI line 0-15
 * @param port Destination GPIO port index
 * @retval 0 Success
 * @retval -EINVAL Invalid line or NULL pointer
 * @retval -EIO Hardware source mismatch
 */
int n32_exti_gpio_get_source(uint16_t line, uint8_t *port);

/**
 * @brief Configure a non-GPIO configurable or direct EXTI line.
 * @param line Logical EXTI line
 * @param cfg Line configuration
 * @retval 0 Success
 * @retval -EINVAL Invalid line or configuration
 * @retval -ENOTSUP Unsupported direct-line interrupt
 * @retval -ENODEV Controller not ready
 */
/**
 * @name Internal locked variants
 * Callers must hold the N32H7 global lock and the EXTI controller spinlock.
 * @{
 */
int n32_exti_configure_line_locked(uint16_t line,
				   const struct n32_exti_line_config *cfg);
/**
 * @brief Configure a GPIO-backed EXTI line source and trigger.
 * @param line Logical EXTI line
 * @param port GPIO port index (0 = GPIOA)
 * @param cfg Line configuration
 * @retval 0 Success
 * @retval -EINVAL Invalid line, port or configuration
 * @retval -ENOTSUP Unsupported direct-line interrupt
 * @retval -EBUSY Peer owns the line with a different configuration
 */
int n32_exti_gpio_configure_locked(uint16_t line, uint8_t port,
				   const struct n32_exti_line_config *cfg);
/**
 * @brief Disable and release a configurable EXTI line.
 * @param line Logical EXTI line
 * @retval 0 Success
 * @retval -EINVAL Invalid or reserved line
 * @retval -ENODEV Controller not ready
 */
int n32_exti_disable_line_locked(uint16_t line);
/**
 * @brief Enable or disable the current core interrupt mask for a line.
 * @param line Logical EXTI line
 * @param enable true to enable
 * @retval 0 Success
 * @retval -EINVAL Invalid or reserved line
 * @retval -ENOTSUP Direct line without NVIC connection
 */
int n32_exti_set_interrupt_mask_locked(uint16_t line, bool enable);
/**
 * @brief Enable or disable the current core event mask for a line.
 * @param line Logical EXTI line
 * @param enable true to enable
 * @retval 0 Success
 * @retval -EINVAL Invalid line or missing trigger
 */
int n32_exti_set_event_mask_locked(uint16_t line, bool enable);
/**
 * @brief Trigger a software interrupt on a configurable line.
 * @param line Logical EXTI line
 * @retval 0 Success
 * @retval -EINVAL Invalid line
 * @retval -ENODEV Controller not ready
 */
int n32_exti_sw_interrupt_locked(uint16_t line);
/**
 * @brief Configure interrupt/event masks for a direct-event line.
 * @param line Logical EXTI line
 * @param interrupt_enable Enable NVIC interrupt
 * @param event_enable Enable event wakeup
 * @retval 0 Success
 * @retval -EINVAL Invalid line
 * @retval -ENOTSUP Direct line without NVIC connection
 */
int n32_exti_drc_configure_locked(uint16_t line, bool interrupt_enable,
				  bool event_enable);
/**
 * @brief Select the EXTI line used for trigger selection.
 * @param line TSSEL line index 0-15
 * @retval 0 Success
 * @retval -EINVAL Invalid line
 * @retval -ENODEV Controller not ready
 */
int n32_exti_tssel_select_locked(uint8_t line);
/** @} */

/** @} */

#endif /* ZEPHYR_INCLUDE_DRIVERS_INTERRUPT_CONTROLLER_INTC_EXTI_N32H7_H_ */
