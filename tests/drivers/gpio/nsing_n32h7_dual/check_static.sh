#!/usr/bin/env sh
# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
#
# Static checks for STATIC-D01 / LCK-T01.
# Usage: check_static.sh <n32h76x_elf> <n32h78x_cm7_elf> <n32h78x_cm4_elf> \
#                        [n32h78x_cm7_local_backend_elf] [extra_elf...]
set -eu
if [ -z "${NM:-}" ]; then
	if command -v arm-zephyr-eabi-nm >/dev/null 2>&1; then
		NM=arm-zephyr-eabi-nm
	elif [ -n "${ZEPHYR_SDK_INSTALL_DIR:-}" ] && \
	     [ -x "$ZEPHYR_SDK_INSTALL_DIR/gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi-nm" ]; then
		NM="$ZEPHYR_SDK_INSTALL_DIR/gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi-nm"
	else
		echo "arm-zephyr-eabi-nm not found (set NM or ZEPHYR_SDK_INSTALL_DIR)" >&2
		exit 2
	fi
fi
if [ -z "${OBJDUMP:-}" ]; then
	if command -v arm-zephyr-eabi-objdump >/dev/null 2>&1; then
		OBJDUMP=arm-zephyr-eabi-objdump
	elif [ -n "${ZEPHYR_SDK_INSTALL_DIR:-}" ] && \
	     [ -x "$ZEPHYR_SDK_INSTALL_DIR/gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi-objdump" ]; then
		OBJDUMP="$ZEPHYR_SDK_INSTALL_DIR/gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi-objdump"
	else
		echo "arm-zephyr-eabi-objdump not found (set OBJDUMP or ZEPHYR_SDK_INSTALL_DIR)" >&2
		exit 2
	fi
fi

if [ "$#" -lt 3 ]; then
	echo "usage: $0 <n32h76x_elf> <cm7_elf> <cm4_elf>" >&2
	echo "       [cm7_local_backend_elf] [extra_elf...]" >&2
	exit 2
fi

fail=0
check_absent() {
	elf=$1
	pattern=$2
	if "$NM" "$elf" | grep -E "$pattern" >/dev/null; then
		echo "FAIL: $elf contains forbidden symbols matching: $pattern" >&2
		"$NM" "$elf" | grep -E "$pattern" | head -10 >&2
		fail=1
	fi
}
check_present() {
	elf=$1
	pattern=$2
	if ! "$NM" "$elf" | grep -E "$pattern" >/dev/null; then
		echo "FAIL: $elf is missing required symbol matching: $pattern" >&2
		fail=1
	fi
}

# N32H76x single-core: no driver lock/DCMU/shared/mbox symbols and no vendor
# M4/DCMU RCC helpers in the image.
check_absent "$1" 'n32h7_lock_|n32h7_dcmu|n32h7_shared|mbox_n32h7_dcmu'
check_absent "$1" 'n32h7_owner_exti_peer|RCC_EnableCM4|RCC_EnableDCMUReset'
check_absent "$1" 'RCC_ConfigM4|RCC_EnableM4'
check_present "$1" 'n32h7_gpioport_configure_pin'
check_present "$1" 'pinctrl_configure_pins'

for elf in "$2" "$3"; do
	check_present "$elf" 'n32h7_lock_dcmu_rx_isr'
	check_present "$elf" 'n32h7_lock_dcmu_tx_isr'
	check_present "$elf" 'n32h7_gpioport_configure_pin'
	check_present "$elf" 'pinctrl_configure_pins'
	check_present "$elf" 'n32h7_dcmu_mbox_send|n32h7_dcmu_isr'
done

if [ "$#" -ge 4 ]; then
	# CM7 local irq_lock backend (DCMU lock disabled): lock API exists but no
	# DCMU channel-3 protocol or mailbox symbols may be linked.
	check_absent "$4" 'n32h7_lock_dcmu_rx_isr|n32h7_lock_dcmu_tx_isr'
	check_absent "$4" 'n32h7_dcmu_mbox_send|n32h7_dcmu_isr'
	check_absent "$4" 'n32h7_lock_dcmu_start_manager'
	check_present "$4" 'n32h7_lock_acquire'
	check_present "$4" 'n32h7_gpioport_configure_pin'
	check_present "$4" 'pinctrl_configure_pins'
fi

# Source checks: data registers must use the 16-bit helpers only.
srcroot=$(dirname "$0")/../../../..
if grep -rnE --include='*.c' -- '->(PID|POD|PBSC|PBC)[^_]' \
	"$srcroot/soc/nsing/nsing_n32/n32h76x" \
	"$srcroot/soc/nsing/nsing_n32/common/n32h7" \
	"$srcroot/drivers/gpio/gpio_n32h7.c" \
	"$srcroot/drivers/pinctrl/pinctrl_n32h7.c" \
	"$srcroot/drivers/interrupt_controller/intc_exti_n32h7.c" \
	"$srcroot/drivers/interrupt_controller/intc_gpio_n32h7.c" \
	"$srcroot/drivers/clock_control/clock_n32h7.c" \
	"$srcroot/drivers/mbox/mbox_n32h7_dcmu.c" >/dev/null; then
	echo "FAIL: direct 32-bit data-register access found" >&2
	fail=1
fi

# EXTI bank selection must be compile-time (no runtime CPUID branch).
if grep -rnE --include='*.c' --include='*.h' 'CPUID' \
	"$srcroot/drivers/interrupt_controller/intc_exti_n32h7.c" \
	"$srcroot/soc/nsing/nsing_n32/common/n32h7/n32h7_exti_bank.h" >/dev/null 2>&1; then
	echo "FAIL: runtime CPUID-based EXTI bank selection found" >&2
	fail=1
fi
if ! grep -q 'EXTI->M4IMASK' "$srcroot/soc/nsing/nsing_n32/common/n32h7/n32h7_exti_bank.h" ||
   ! grep -q 'EXTI->M7IMASK' "$srcroot/soc/nsing/nsing_n32/common/n32h7/n32h7_exti_bank.h"; then
	echo "FAIL: EXTI bank header does not select M4/M7 compile-time banks" >&2
	fail=1
fi

# CM4 SRAMCODE text must fit its 64 KiB MPU window.
cm4_size=$("$NM" "$3" | awk '$3 == "__sramcode_text_reloc_size" { print $1; exit }')
if [ -z "$cm4_size" ]; then
	echo "FAIL: CM4 ELF lacks __sramcode_text_reloc_size" >&2
	fail=1
elif [ $((0x$cm4_size)) -gt $((0xFC00)) ]; then
	echo "FAIL: CM4 SRAMCODE size 0x$cm4_size exceeds 0xFC00" >&2
	fail=1
fi

# Every ELF carrying the CM4 SRAMCODE relocation symbol must stay within the
# 64 KiB MPU window; extra suite images (L3/pinctrl/no_exti) are covered too.
for elf in "$@"; do
	size=$("$NM" "$elf" | awk '$3 == "__sramcode_text_reloc_size" { print $1; exit }')
	if [ -n "$size" ] && [ $((0x$size)) -gt $((0xFC00)) ]; then
		echo "FAIL: $elf SRAMCODE size 0x$size exceeds 0xFC00" >&2
		fail=1
	fi
done

# Key lock/ISR/GPIO/pinctrl entry points must be relocated into SRAMCODE on
# CM4 (AHB SRAM window 0x30000400..0x3001f000).
for sym in n32h7_lock_acquire n32h7_lock_dcmu_rx_isr \
	   n32h7_gpioport_configure_pin pinctrl_configure_pins \
	   n32_exti_configure_line n32_gpio_intc_configure_line \
	   n32h7_dcmu_isr n32h7_dcmu_mbox_send; do
	addr=$("$NM" "$3" | awk -v s="$sym" '$3 == s { print $1; exit }')
	if [ -z "$addr" ]; then
		echo "FAIL: CM4 ELF is missing $sym" >&2
		fail=1
		continue
	fi
	v=$((0x$addr))
	if [ "$v" -lt $((0x30000400)) ] || [ "$v" -ge $((0x3001f000)) ]; then
		echo "FAIL: CM4 $sym at 0x$addr is outside SRAMCODE" >&2
		fail=1
	fi
done

# Unique definitions for shared entry points in every image.
for elf in "$1" "$2" "$3"; do
	for sym in n32h7_gpioport_configure_pin pinctrl_configure_pins \
		   n32_exti_configure_line n32_gpio_intc_configure_line; do
		count=$("$NM" "$elf" | awk -v s="$sym" \
			'$2 ~ /^[TtWw]$/ && $3 == s { n++ } END { print n+0 }')
		if [ "$count" -ne 1 ]; then
			echo "FAIL: $elf has $count definitions of $sym (expected 1)" >&2
			fail=1
		fi
	done
done

# Production code must never turn off permanent/shared gates.
if grep -rnE 'clock_control_off\([^)]*N32H7_CLOCK_(EXTI|EXTI_LP|AFIO|AFIO_LP|IWDG1|IWDG2)' \
	"$srcroot/drivers" "$srcroot/soc/nsing/nsing_n32" >/dev/null 2>&1; then
	echo "FAIL: production code calls clock_control_off on a permanent gate" >&2
	fail=1
fi

# N32H76x DTSI/board must not contain the DCMU lock-channel property.
if grep -rn 'nsing,lock-channel' "$srcroot/dts/arm/nsing/n32h76x" \
	"$srcroot/boards/nsing/n32h76x_stb" >/dev/null 2>&1; then
	echo "FAIL: N32H76x DTS contains nsing,lock-channel" >&2
	fail=1
fi

# Driver business logic must not branch on CORE_CM4.
if grep -rnE --include='*.c' --include='*.h' '(defined|ifdef)[[:space:]]*\(?CORE_CM4' \
	"$srcroot/drivers/gpio/gpio_n32h7.c" \
	"$srcroot/drivers/pinctrl/pinctrl_n32h7.c" \
	"$srcroot/drivers/interrupt_controller/intc_exti_n32h7.c" \
	"$srcroot/drivers/interrupt_controller/intc_gpio_n32h7.c" \
	"$srcroot/drivers/clock_control/clock_n32h7.c" \
	"$srcroot/drivers/mbox/mbox_n32h7_dcmu.c" \
	"$srcroot/soc/nsing/nsing_n32/common/n32h7/n32h7_gpioport.c" \
	"$srcroot/soc/nsing/nsing_n32/common/n32h7/n32h7_owner.c" >/dev/null 2>&1; then
	echo "FAIL: driver business logic branches on CORE_CM4" >&2
	fail=1
fi

# Lock-order guard: _locked helpers must not re-acquire the global lock, and
# ISR entry points must not call the blocking acquire API.
if awk '
	/^[a-zA-Z_].*_locked\(/ { in_locked = 1 }
	in_locked && /n32h7_lock_(acquire|try_acquire)/ { found = 1 }
	in_locked && /^}/ { in_locked = 0 }
	END { exit found ? 1 : 0 }
' "$srcroot/drivers/interrupt_controller/intc_exti_n32h7.c" \
  "$srcroot/drivers/interrupt_controller/intc_gpio_n32h7.c"; then
	:
else
	echo "FAIL: _locked helper calls n32h7_lock_acquire*" >&2
	fail=1
fi

if awk '
	/^static void .*_isr\(/ { in_isr = 1 }
	in_isr && /n32h7_lock_acquire\(/ { found = 1 }
	in_isr && /^}/ { in_isr = 0 }
	END { exit found ? 1 : 0 }
' "$srcroot/drivers/interrupt_controller/intc_exti_n32h7.c" \
  "$srcroot/drivers/interrupt_controller/intc_gpio_n32h7.c"; then
	:
else
	echo "FAIL: ISR calls blocking n32h7_lock_acquire" >&2
	fail=1
fi

# Relocation filters must match only .text.* sections.  A broad pattern
# such as ".*\.text.*" also matches .kobject_data.text*, shifting the
# pre0/final ITCM/SRAMCODE layout and corrupting ISR table pointers.
bad_filters=$(grep -h 'FILTER' \
	"$srcroot/soc/nsing/nsing_n32/n32h76x/CMakeLists.txt" \
	"$srcroot/soc/nsing/nsing_n32/n32h78x/CMakeLists.txt" | \
	sed -n 's/.*FILTER "\([^"]*\)".*/\1/p' | \
	grep -vxF '^\\.text\\.' || true)
if [ -n "$bad_filters" ]; then
	echo "FAIL: unexpected zephyr_code_relocate filter: $bad_filters" >&2
	fail=1
fi

# pre0 and final ELF key symbol addresses must agree, and relocated sections
# must not contain .kobject_data.text* input sections.
for elf in "$@"; do
	pre0="$(dirname "$elf")/zephyr_pre0.elf"
	if [ -f "$pre0" ]; then
		for sym in n32h7_gpioport_configure_pin pinctrl_configure_pins \
			   n32_exti_configure_line n32_gpio_intc_configure_line \
			   gpio_intc_ranges _sw_isr_table; do
			a=$("$NM" "$elf" | awk -v s="$sym" '$3 == s { print $1; exit }')
			b=$("$NM" "$pre0" | awk -v s="$sym" '$3 == s { print $1; exit }')
			if [ "$a" != "$b" ]; then
				echo "FAIL: $sym differs: $elf ($a) vs $pre0 ($b)" >&2
				fail=1
			fi
		done
	fi
	map="$(dirname "$elf")/zephyr.map"
	if [ -f "$map" ]; then
		if ! awk '
			/^\.itcm_text_reloc/ || /^\.sramcode_text_reloc/ {
				insec = 1
				next
			}
			/^\./ && insec { insec = 0 }
			insec && /kobject_data\.text/ { found = 1 }
			END { exit found ? 1 : 0 }
		' "$map"; then
			echo "FAIL: relocated text section in $map contains kobject_data.text" >&2
			fail=1
		fi
	fi
done

# Extra suite images must still contain the shared pin/GPIO entry points.
if [ "$#" -gt 4 ]; then
	shift 4
	for elf in "$@"; do
		check_present "$elf" 'n32h7_gpioport_configure_pin'
		check_present "$elf" 'pinctrl_configure_pins'
	done
fi

if [ "$fail" -ne 0 ]; then
	exit 1
fi
echo "static checks passed"
