/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT nsing_n32h7_gpio

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_utils.h>
#include <zephyr/kernel.h>
#include <zephyr/pm/device.h>
#include <zephyr/pm/device_runtime.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#include <soc.h>
#include <n32h7_hal.h>
#include <n32h7_lock.h>
#include <n32h7_gpioport.h>
#if defined(CONFIG_GPIO_INTC_N32H7)
#include <zephyr/drivers/interrupt_controller/gpio_intc_n32h7.h>
#endif

struct gpio_n32h7_config {
	struct gpio_driver_config common;
	clock_control_subsys_t clock_id;
	uint8_t port;

	DEVICE_MMIO_NAMED_ROM(regs);
};

struct gpio_n32h7_data {
	struct gpio_driver_data common;
	sys_slist_t callbacks;
	struct k_spinlock lock;
	gpio_flags_t flags[GPIO_MAX_PINS_PER_PORT];
	atomic_t pin_claimed;
	struct n32h7_gpio_pm_ctx pm_ctx;

	DEVICE_MMIO_NAMED_RAM(regs);
};

#define DEV_CFG(dev) ((const struct gpio_n32h7_config *)(dev)->config)
#define DEV_DATA(dev) ((struct gpio_n32h7_data *)(dev)->data)
#define DEV_REGS(dev) ((GPIO_Module *)DEVICE_MMIO_NAMED_GET(dev, regs))

static int gpio_n32h7_pm_action(const struct device *dev,
				enum pm_device_action action);

#define GPIO_N32H7_INIT(n)							\
	static const struct gpio_n32h7_config gpio_n32h7_cfg_##n = {		\
		DEVICE_MMIO_NAMED_ROM_INIT(regs, DT_DRV_INST(n)),				\
		.common = GPIO_COMMON_CONFIG_FROM_DT_INST(n),			\
		.clock_id = (clock_control_subsys_t)(uintptr_t)			\
			    DT_INST_CLOCKS_CELL(n, clkid),			\
		.port = (uint8_t)((DT_INST_REG_ADDR(n) - GPIOA_BASE) / 0x400U),	\
	};									\
	static struct gpio_n32h7_data gpio_n32h7_data_##n;			\
	PM_DEVICE_DT_INST_DEFINE(n, gpio_n32h7_pm_action);			\
	DEVICE_DT_INST_DEFINE(n, gpio_n32h7_init,				\
			      PM_DEVICE_DT_INST_GET(n),				\
			      &gpio_n32h7_data_##n, &gpio_n32h7_cfg_##n,	\
			      PRE_KERNEL_1, CONFIG_GPIO_INIT_PRIORITY,		\
			      &gpio_n32h7_api)

#define GPIO_N32H7_ALLOWED_FLAGS						\
	(GPIO_INPUT | GPIO_OUTPUT | GPIO_PULL_UP | GPIO_PULL_DOWN |		\
	 GPIO_SINGLE_ENDED | GPIO_LINE_OPEN_DRAIN |				\
	 GPIO_OUTPUT_INIT_LOW | GPIO_OUTPUT_INIT_HIGH |				\
	 GPIO_OUTPUT_INIT_LOGICAL | GPIO_ACTIVE_LOW | GPIO_INT_WAKEUP)

static int gpio_n32h7_flags_to_conf(gpio_flags_t flags, uint8_t port,
				    gpio_pin_t pin, pinctrl_soc_pin_t *conf)
{
	uint32_t mode = N32H7_GPIO_MODE_ANALOG;
	uint32_t pull = N32H7_GPIO_PULL_NONE;
	bool open_drain = false;
	bool level_valid = false;
	bool level_high = false;
	bool disconnected = false;

	flags &= ~(GPIO_ACTIVE_LOW | GPIO_OUTPUT_INIT_LOGICAL | GPIO_INT_WAKEUP);
	if ((flags & ~GPIO_N32H7_ALLOWED_FLAGS) != 0U) {
		return -ENOTSUP;
	}
	if ((flags & (GPIO_PULL_UP | GPIO_PULL_DOWN)) ==
	    (GPIO_PULL_UP | GPIO_PULL_DOWN)) {
		return -EINVAL;
	}
	if ((flags & GPIO_LINE_OPEN_DRAIN) != 0U &&
	    (flags & GPIO_SINGLE_ENDED) == 0U) {
		return -EINVAL;
	}
	if ((flags & (GPIO_OUTPUT_INIT_LOW | GPIO_OUTPUT_INIT_HIGH)) != 0U) {
		if ((flags & GPIO_OUTPUT) == 0U) {
			return -EINVAL;
		}
		if ((flags & (GPIO_OUTPUT_INIT_LOW | GPIO_OUTPUT_INIT_HIGH)) ==
		    (GPIO_OUTPUT_INIT_LOW | GPIO_OUTPUT_INIT_HIGH)) {
			return -EINVAL;
		}
		level_valid = true;
		level_high = (flags & GPIO_OUTPUT_INIT_HIGH) != 0U;
	}
	if ((flags & (GPIO_INPUT | GPIO_OUTPUT)) == 0U) {
		if ((flags & (GPIO_PULL_UP | GPIO_PULL_DOWN |
			      GPIO_SINGLE_ENDED)) != 0U) {
			return -ENOTSUP;
		}
		mode = N32H7_GPIO_MODE_ANALOG;
		disconnected = true;
		goto build;
	}
	if ((flags & GPIO_OUTPUT) != 0U) {
		mode = N32H7_GPIO_MODE_OUTPUT;
		if ((flags & GPIO_SINGLE_ENDED) != 0U) {
			if ((flags & GPIO_LINE_OPEN_DRAIN) == 0U) {
				return -ENOTSUP;
			}
			open_drain = true;
		}
	} else {
		if ((flags & GPIO_SINGLE_ENDED) != 0U) {
			return -EINVAL;
		}
		mode = N32H7_GPIO_MODE_INPUT;
	}
	if ((flags & GPIO_PULL_UP) != 0U) {
		pull = N32H7_GPIO_PULL_UP;
	} else if ((flags & GPIO_PULL_DOWN) != 0U) {
		pull = N32H7_GPIO_PULL_DOWN;
	}
build:
	conf->pinmux = ((uint32_t)port << 16) | ((uint32_t)pin << 8) |
		       (mode << 2) | pull;
	conf->drive_ua = 0U;
	conf->slew = N32H7_SLEW_KEEP;
	conf->flags = disconnected ? N32H7_PIN_F_DISCONNECTED : 0U;
	if (open_drain) {
		conf->pinmux |= N32H7_PIN_OPEN_DRAIN;
	}
	if (level_valid) {
		conf->pinmux |= N32H7_PIN_OUTPUT_VALID;
		if (level_high) {
			conf->pinmux |= N32H7_PIN_OUTPUT_HIGH;
		}
	}
	return 0;
}

static void gpio_n32h7_store_flags_locked(struct gpio_n32h7_data *data,
					  gpio_pin_t pin, gpio_flags_t flags)
{
	data->flags[pin] = flags & (GPIO_INPUT | GPIO_OUTPUT | GPIO_PULL_UP |
				    GPIO_PULL_DOWN | GPIO_SINGLE_ENDED |
				    GPIO_LINE_OPEN_DRAIN);
}

static int gpio_n32h7_pin_configure(const struct device *dev, gpio_pin_t pin,
				    gpio_flags_t flags)
{
	const struct gpio_n32h7_config *cfg = DEV_CFG(dev);
	struct gpio_n32h7_data *data = DEV_DATA(dev);
	pinctrl_soc_pin_t conf;
	const bool hold = (flags & (GPIO_INPUT | GPIO_OUTPUT)) != 0U;
	bool was, lp_acquired = false;
	int ret;

	if (!gpio_port_pin_is_supported(cfg->common.port_pin_mask, pin)) {
		return -EINVAL;
	}
	ret = gpio_n32h7_flags_to_conf(flags, cfg->port, pin, &conf);
	if (ret < 0) {
		return ret;
	}
	ret = pm_device_runtime_get(dev);
	if (ret < 0) {
		return ret;
	}
	was = atomic_test_bit(&data->pin_claimed, pin);
	if (hold && !was) {
		ret = n32h7_gpioport_lp_get(cfg->port);
		if (ret < 0) {
			(void)pm_device_runtime_put(dev);
			return ret;
		}
		lp_acquired = true;
	}
	ret = n32h7_gpioport_configure_pin(DEV_REGS(dev), pin, conf, true);
#if defined(CONFIG_GPIO_INTC_N32H7)
	if (ret == 0 && (conf.flags & N32H7_PIN_F_DISCONNECTED) != 0U &&
	    pin < N32_EXTI_NUM_GPIO_LINES &&
	    n32_gpio_intc_get_line_src_port(pin) == (int)cfg->port) {
		/* Disconnecting a pin must not leave a stale EXTI pending or
		 * deliver a later interrupt for the old configuration.
		 */
		ret = n32_gpio_intc_disable_line(pin, cfg->port);
	}
#endif
	if (ret == 0) {
		k_spinlock_key_t key = k_spin_lock(&data->lock);

		gpio_n32h7_store_flags_locked(data, pin, flags);
		if (hold && !was) {
			atomic_set_bit(&data->pin_claimed, pin);
		} else if (!hold && was) {
			atomic_clear_bit(&data->pin_claimed, pin);
		}
		k_spin_unlock(&data->lock, key);
	}
	if (ret < 0) {
		if (lp_acquired) {
			(void)n32h7_gpioport_lp_put(cfg->port);
		}
		(void)pm_device_runtime_put(dev);
		return ret;
	}
	if (hold && !was) {
		return 0;
	}
	if (!hold && was) {
		ret = n32h7_gpioport_lp_put(cfg->port);
		if (ret < 0) {
			k_spinlock_key_t key = k_spin_lock(&data->lock);

			atomic_set_bit(&data->pin_claimed, pin);
			k_spin_unlock(&data->lock, key);
			(void)pm_device_runtime_put(dev);
			return ret;
		}
		ret = pm_device_runtime_put(dev);
		if (ret < 0) {
			k_spinlock_key_t key = k_spin_lock(&data->lock);

			atomic_set_bit(&data->pin_claimed, pin);
			k_spin_unlock(&data->lock, key);
			(void)n32h7_gpioport_lp_get(cfg->port);
			(void)pm_device_runtime_put(dev);
			return ret;
		}
	}
	ret = pm_device_runtime_put(dev);
	/* On failure the pin was already cleared from pin_claimed and its LP
	 * reference released above; keep it unclaimed instead of reporting a
	 * claimed pin without the matching PM/LPEN references.
	 */
	return ret;
}

static int gpio_n32h7_port_guard(const struct device *dev)
{
	struct gpio_n32h7_data *data = DEV_DATA(dev);

	/* With runtime PM enabled, port-wide operations require at least one
	 * pin to be claimed through gpio_pin_configure(); pinctrl-only ports
	 * hold no claim and are rejected with -EIO.
	 */
	if (atomic_get(&data->pin_claimed) == 0U &&
	    pm_device_runtime_is_enabled(dev)) {
		return -EIO;
	}
	return 0;
}

static int gpio_n32h7_port_get_raw(const struct device *dev, gpio_port_value_t *value)
{
	const struct gpio_n32h7_config *cfg = DEV_CFG(dev);
	int ret = gpio_n32h7_port_guard(dev);

	if (ret < 0) {
		return ret;
	}
	if (value == NULL) {
		return -EINVAL;
	}
	*value = n32h7_gpioport_read_pid(DEV_REGS(dev)) & cfg->common.port_pin_mask;
	return 0;
}

static int gpio_n32h7_port_set_masked_raw(const struct device *dev,
					  gpio_port_pins_t mask,
					  gpio_port_value_t value)
{
	const struct gpio_n32h7_config *cfg = DEV_CFG(dev);
	int ret = gpio_n32h7_port_guard(dev);

	if (ret < 0) {
		return ret;
	}
	mask &= cfg->common.port_pin_mask;
	return n32h7_gpioport_set_masked(DEV_REGS(dev), (uint16_t)mask,
					 (uint16_t)value);
}

static int gpio_n32h7_port_set_bits_raw(const struct device *dev,
					gpio_port_pins_t pins)
{
	const struct gpio_n32h7_config *cfg = DEV_CFG(dev);
	int ret = gpio_n32h7_port_guard(dev);

	if (ret < 0) {
		return ret;
	}
	pins &= cfg->common.port_pin_mask;
	return n32h7_gpioport_set_bits(DEV_REGS(dev), (uint16_t)pins);
}

static int gpio_n32h7_port_clear_bits_raw(const struct device *dev,
					  gpio_port_pins_t pins)
{
	const struct gpio_n32h7_config *cfg = DEV_CFG(dev);
	int ret = gpio_n32h7_port_guard(dev);

	if (ret < 0) {
		return ret;
	}
	pins &= cfg->common.port_pin_mask;
	return n32h7_gpioport_clear_bits(DEV_REGS(dev), (uint16_t)pins);
}

static int gpio_n32h7_port_toggle_bits(const struct device *dev,
				       gpio_port_pins_t pins)
{
	const struct gpio_n32h7_config *cfg = DEV_CFG(dev);
	int ret = gpio_n32h7_port_guard(dev);

	if (ret < 0) {
		return ret;
	}
	pins &= cfg->common.port_pin_mask;
	return n32h7_gpioport_toggle_bits(DEV_REGS(dev), (uint16_t)pins);
}

#if defined(CONFIG_GPIO_GET_CONFIG)
static int gpio_n32h7_pin_get_config(const struct device *dev, gpio_pin_t pin,
				     gpio_flags_t *flags)
{
	const struct gpio_n32h7_config *cfg = DEV_CFG(dev);
	struct gpio_n32h7_data *data = DEV_DATA(dev);
	struct n32h7_port_lock plock;
	k_spinlock_key_t key;
	gpio_flags_t out = 0U, stored;
	uint32_t pmode, pupd, potype;
	uint16_t pod;
	int ret, put_ret;

	if (flags == NULL) {
		return -EINVAL;
	}
	if (!gpio_port_pin_is_supported(cfg->common.port_pin_mask, pin)) {
		return -EINVAL;
	}
	/* PM get outside all driver locks (may run RESUME -> clock_control_on). */
	ret = pm_device_runtime_get(dev);
	if (ret < 0) {
		return ret;
	}

	/* Thread-only API: acquire global lock + port lock for a coherent
	 * multi-register snapshot (N32H76x: global inline no-op; N32H78x:
	 * DCMU/fallback bounded wait).  Propagate lock errors before reading.
	 */
	ret = n32h7_gpioport_lock(cfg->port, &plock);
	if (ret < 0) {
		goto out_put;
	}
	pmode = sys_read32((mm_reg_t)(uintptr_t)&DEV_REGS(dev)->PMODE);
	pupd = sys_read32((mm_reg_t)(uintptr_t)&DEV_REGS(dev)->PUPD);
	potype = sys_read32((mm_reg_t)(uintptr_t)&DEV_REGS(dev)->POTYPE);
	pod = n32h7_gpioport_read_pod(DEV_REGS(dev));
	(void)n32h7_gpioport_unlock(cfg->port, &plock);

	/* Short local data->lock for local flags; peer cannot modify local RAM. */
	key = k_spin_lock(&data->lock);
	stored = data->flags[pin];
	k_spin_unlock(&data->lock, key);

	out = stored;

	switch ((pmode >> (2U * pin)) & 0x3U) {
	case N32H7_GPIO_MODE_INPUT:
		out |= GPIO_INPUT;
		out &= ~GPIO_OUTPUT;
		break;
	case N32H7_GPIO_MODE_OUTPUT:
		out |= GPIO_OUTPUT;
		out &= ~GPIO_INPUT;
		if ((stored & GPIO_INPUT) != 0U) {
			out |= GPIO_INPUT;      /* INPUT|OUTPUT is invisible in PMODE */
		}
		break;
	case N32H7_GPIO_MODE_AF:
	case N32H7_GPIO_MODE_ANALOG:
	default:
		out = GPIO_DISCONNECTED;         /* AF/analog is not a GPIO direction */
		goto out_put;
	}

	switch ((pupd >> (2U * pin)) & 0x3U) {
	case 0U:
		out &= ~(GPIO_PULL_UP | GPIO_PULL_DOWN);
		break;
	case 1U:
		out |= GPIO_PULL_UP;
		out &= ~GPIO_PULL_DOWN;
		break;
	case 2U:
		out |= GPIO_PULL_DOWN;
		out &= ~GPIO_PULL_UP;
		break;
	default:
		ret = -EIO;                      /* PUPD=11 reserved */
		goto out_put;
	}

	out &= ~(GPIO_OUTPUT_INIT_LOW | GPIO_OUTPUT_INIT_HIGH);
	if (((pmode >> (2U * pin)) & 0x3U) == N32H7_GPIO_MODE_OUTPUT) {
		if (((potype >> pin) & 1U) != 0U) {
			out |= GPIO_SINGLE_ENDED | GPIO_LINE_OPEN_DRAIN;
		} else {
			out &= ~(GPIO_SINGLE_ENDED | GPIO_LINE_OPEN_DRAIN);
		}
		out |= ((pod >> pin) & 1U) != 0U ? GPIO_OUTPUT_INIT_HIGH
						  : GPIO_OUTPUT_INIT_LOW;
	} else {
		out &= ~(GPIO_SINGLE_ENDED | GPIO_LINE_OPEN_DRAIN);
	}

out_put:
	put_ret = pm_device_runtime_put(dev);
	if (ret == 0 && put_ret < 0) {
		ret = put_ret;
	}
	if (ret == 0) {
		*flags = out;
	}
	return ret;
}
#endif

#if defined(CONFIG_GPIO_GET_DIRECTION)
static int gpio_n32h7_port_get_direction(const struct device *port,
					 gpio_port_pins_t map,
					 gpio_port_pins_t *inputs,
					 gpio_port_pins_t *outputs)
{
	const struct gpio_n32h7_config *cfg = DEV_CFG(port);
	struct gpio_n32h7_data *data = DEV_DATA(port);
	struct n32h7_port_lock plock;
	k_spinlock_key_t key;
	gpio_port_pins_t in = 0U, out = 0U;
	uint32_t pmode;
	int ret, put_ret;

	map &= cfg->common.port_pin_mask;
	ret = pm_device_runtime_get(port);
	if (ret < 0) {
		return ret;
	}
	ret = n32h7_gpioport_lock(cfg->port, &plock);
	if (ret < 0) {
		goto out_put;
	}
	pmode = sys_read32((mm_reg_t)(uintptr_t)&DEV_REGS(port)->PMODE);
	(void)n32h7_gpioport_unlock(cfg->port, &plock);

	key = k_spin_lock(&data->lock);
	for (uint32_t i = 0U; i < GPIO_MAX_PINS_PER_PORT; i++) {
		const gpio_port_pins_t bit = (gpio_port_pins_t)BIT(i);
		const uint32_t mode = (pmode >> (2U * i)) & 0x3U;

		if ((map & bit) == 0U) {
			continue;
		}
		if (mode == N32H7_GPIO_MODE_INPUT) {
			in |= bit;
		} else if (mode == N32H7_GPIO_MODE_OUTPUT) {
			out |= bit;
			if ((data->flags[i] & GPIO_INPUT) != 0U) {
				in |= bit;
			}
		}
	}
	k_spin_unlock(&data->lock, key);

	if (inputs != NULL) {
		*inputs = in;
	}
	if (outputs != NULL) {
		*outputs = out;
	}
out_put:
	put_ret = pm_device_runtime_put(port);
	return (ret < 0) ? ret : ((put_ret < 0) ? put_ret : 0);
}
#endif

#if defined(CONFIG_GPIO_INTC_N32H7)
static void gpio_n32h7_isr(uint16_t line, void *user)
{
	const struct device *dev = user;
	struct gpio_n32h7_data *data = DEV_DATA(dev);

	gpio_fire_callbacks(&data->callbacks, dev, BIT(line));
}

static int gpio_n32h7_pin_interrupt_configure(const struct device *dev,
					      gpio_pin_t pin,
					      enum gpio_int_mode mode,
					      enum gpio_int_trig trig)
{
	const struct gpio_n32h7_config *cfg = DEV_CFG(dev);
	const bool wake = ((uint32_t)trig & GPIO_INT_WAKEUP) != 0U;
	enum n32_exti_trigger n32_trig;
	int ret;

	if (pin >= N32_EXTI_NUM_GPIO_LINES ||
	    !gpio_port_pin_is_supported(cfg->common.port_pin_mask, pin)) {
		return -EINVAL;
	}
	if (mode == GPIO_INT_MODE_DISABLED) {
		if (n32_gpio_intc_get_line_src_port(pin) == (int)cfg->port) {
			ret = n32_gpio_intc_disable_line(pin, cfg->port);
			if (ret < 0) {
				return ret;
			}
		}
		return 0;
	}
#if defined(CONFIG_GPIO_ENABLE_DISABLE_INTERRUPT)
	if (mode == GPIO_INT_MODE_DISABLE_ONLY) {
		return n32_gpio_intc_set_interrupt_mask(pin, cfg->port, false);
	}
	if (mode == GPIO_INT_MODE_ENABLE_ONLY) {
		return n32_gpio_intc_set_interrupt_mask(pin, cfg->port, true);
	}
#endif
	if (mode == GPIO_INT_MODE_LEVEL) {
		return -ENOTSUP;
	}
	if (mode != GPIO_INT_MODE_EDGE) {
		return -EINVAL;
	}
	switch ((uint32_t)trig & (GPIO_INT_LOW_0 | GPIO_INT_HIGH_1)) {
	case GPIO_INT_TRIG_LOW:
		n32_trig = N32_EXTI_TRIG_FALLING;
		break;
	case GPIO_INT_TRIG_HIGH:
		n32_trig = N32_EXTI_TRIG_RISING;
		break;
	case GPIO_INT_TRIG_BOTH:
		n32_trig = N32_EXTI_TRIG_BOTH;
		break;
	default:
		return -EINVAL;
	}
	return n32_gpio_intc_configure_line(pin, cfg->port, n32_trig, true, wake,
					    gpio_n32h7_isr, (void *)dev);
}

static int gpio_n32h7_manage_callback(const struct device *dev,
				      struct gpio_callback *callback, bool set)
{
	struct gpio_n32h7_data *data = DEV_DATA(dev);
	unsigned int key;
	int ret;

	if (callback == NULL) {
		return -EINVAL;
	}
	key = irq_lock();
	ret = gpio_manage_callback(&data->callbacks, callback, set);
	irq_unlock(key);
	return ret;
}

static uint32_t gpio_n32h7_get_pending_int(const struct device *dev)
{
	const struct gpio_n32h7_config *cfg = DEV_CFG(dev);
	uint32_t pend = n32_gpio_intc_get_pending();
	uint32_t out = 0U;

	for (uint16_t line = 0U; line < N32_EXTI_NUM_GPIO_LINES; line++) {
		if ((pend & BIT(line)) != 0U &&
		    n32_gpio_intc_get_line_src_port(line) == (int)cfg->port) {
			out |= BIT(line);
		}
	}
	return out;
}
#endif

static int gpio_n32h7_pm_action(const struct device *dev,
				enum pm_device_action action)
{
	const struct gpio_n32h7_config *cfg = DEV_CFG(dev);
	struct gpio_n32h7_data *data = DEV_DATA(dev);
	const struct device *rcc = DEVICE_DT_GET(DT_NODELABEL(rcc));
	int ret;

	switch (action) {
	case PM_DEVICE_ACTION_TURN_ON:
	case PM_DEVICE_ACTION_TURN_OFF:
		return 0;
	case PM_DEVICE_ACTION_RESUME:
		if (!device_is_ready(rcc)) {
			return -ENODEV;
		}
		ret = clock_control_on(rcc, cfg->clock_id);
		if (ret < 0) {
			return ret;
		}
		if (data->pm_ctx.valid) {
			ret = n32h7_gpioport_restore(DEV_REGS(dev), &data->pm_ctx);
			if (ret < 0) {
				(void)clock_control_off(rcc, cfg->clock_id);
				return ret;
			}
			data->pm_ctx.valid = false;
		}
		return 0;
	case PM_DEVICE_ACTION_SUSPEND:
		ret = n32h7_gpioport_save(DEV_REGS(dev), &data->pm_ctx);
		if (ret < 0) {
			return ret;
		}
		if (!device_is_ready(rcc)) {
			data->pm_ctx.valid = false;
			return -ENODEV;
		}
		ret = clock_control_off(rcc, cfg->clock_id);
		if (ret < 0) {
			return ret;
		}
		return 0;
	default:
		return -ENOTSUP;
	}
}

static int gpio_n32h7_init(const struct device *dev)
{
	const struct gpio_n32h7_config *cfg = DEV_CFG(dev);
	struct gpio_n32h7_data *data = DEV_DATA(dev);
	int ret;

	DEVICE_MMIO_NAMED_MAP(dev, regs, K_MEM_CACHE_NONE);
	if ((uint32_t)(uintptr_t)cfg->clock_id !=
	    n32h7_gpioport_clock_id(cfg->port)) {
		return -EINVAL;
	}
	sys_slist_init(&data->callbacks);
	atomic_clear(&data->pin_claimed);
	ret = pm_device_driver_init(dev, gpio_n32h7_pm_action);
	if (ret < 0) {
		return ret;
	}
#if IS_ENABLED(CONFIG_PM_DEVICE_RUNTIME)
	ret = pm_device_runtime_enable(dev);
	if (ret < 0) {
		return ret;
	}
#endif
	return 0;
}

static DEVICE_API(gpio, gpio_n32h7_api) = {
	.pin_configure = gpio_n32h7_pin_configure,
#if defined(CONFIG_GPIO_GET_CONFIG)
	.pin_get_config = gpio_n32h7_pin_get_config,
#endif
	.port_get_raw = gpio_n32h7_port_get_raw,
	.port_set_masked_raw = gpio_n32h7_port_set_masked_raw,
	.port_set_bits_raw = gpio_n32h7_port_set_bits_raw,
	.port_clear_bits_raw = gpio_n32h7_port_clear_bits_raw,
	.port_toggle_bits = gpio_n32h7_port_toggle_bits,
#if defined(CONFIG_GPIO_INTC_N32H7)
	.pin_interrupt_configure = gpio_n32h7_pin_interrupt_configure,
	.manage_callback = gpio_n32h7_manage_callback,
	.get_pending_int = gpio_n32h7_get_pending_int,
#endif
#if defined(CONFIG_GPIO_GET_DIRECTION)
	.port_get_direction = gpio_n32h7_port_get_direction,
#endif
};

DT_INST_FOREACH_STATUS_OKAY(GPIO_N32H7_INIT)
