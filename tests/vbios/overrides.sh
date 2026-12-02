#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Exercise overrides.c, recipes.c, and vbios.c directly, checking dedup,
# compact BDF/symlink formatting, procfs delivery, and the 8-card 1024-byte cap.
set -eu
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
mkdir -p "$tmp/linux"
for header in fs io kernel kmod kobject list mm module mutex pci slab string sysfs version; do
	: > "$tmp/linux/$header.h"
done
${CC:-cc} -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Werror -I"$tmp" -I"$repo/kernel/gpu_unlock" \
	"$repo/tests/vbios/overrides.c" "$repo/kernel/gpu_unlock/vbios.c" -o "$tmp/overrides"
"$tmp/overrides"
