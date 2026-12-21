#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Exercise the relink path with a simulated PCI device and a guarded BAR0.
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
sed -n '/^static int relink_one/,/^}/p' "$repo/kernel/gpu_unlock/main.c" > "$tmp/relink-code.c"
sed -n '/^#define GU_WPR2_ADDR_HI_OFFSET/p' "$repo/kernel/gpu_unlock/registers.h" > "$tmp/registers-code.h"
for api in modern legacy; do
	flags=
	[ "$api" != modern ] || flags=-DGU_PM_ACTIVE_HAS_IGNORE
	# shellcheck disable=SC2086
	${CC:-cc} -std=gnu11 -Wall -Wextra -Werror $flags -I"$tmp" \
		"$repo/tests/pcie/relink.c" -o "$tmp/relink"
	"$tmp/relink"
done
