#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# VERSION is the release version and the Makefile NV pin is the pinned NVIDIA
# input; every package metadata copy must match them.
set -eu
cd "$(dirname "$0")/.."

v=$(tr -d '[:space:]' < VERSION)
nv=$(sed -n 's/^NV[[:space:]]*:=[[:space:]]*//p' Makefile)
fail() { echo "version mismatch: $*" >&2; exit 1; }

[ -n "$v" ] || fail "VERSION is empty"
[ -n "$nv" ] || fail "Makefile NV is missing"
grep -qx "PACKAGE_VERSION=\"$v\"" kernel/gpu_unlock/dkms.conf ||
	fail "kernel/gpu_unlock/dkms.conf is not $v"
grep -q "MODULE_VERSION(\"$v\")" kernel/gpu_unlock/main.c ||
	fail "MODULE_VERSION in main.c is not $v"
grep -qx "pkgver=$v" packaging/arch/PKGBUILD ||
	fail "PKGBUILD pkgver is not $v"
grep -qx "_nv=$nv" packaging/arch/PKGBUILD ||
	fail "PKGBUILD _nv is not $nv"
grep -q "^%global nv $nv\$" packaging/rpm/gpu-unlock.spec ||
	fail "rpm spec nv is not $nv"
grep -qx "Version: $v" packaging/rpm/gpu-unlock.spec ||
	fail "rpm spec Version is not $v"
head -n 1 debian/changelog | grep -q "^gpu-unlock ($v)" ||
	fail "debian/changelog is not $v"
grep -qx "VERSION = \"$nv\"" firmware/extract_gsp.py ||
	fail "extract_gsp.py VERSION is not $nv"
grep -q "gpu-unlock/610.43.03/" kernel/gpu_unlock/recipes.h ||
	fail "recipes.h firmware path is not 610.43.03"
[ "$nv" = "610.43.03" ] ||
	fail "firmware path in recipes.h is pinned to 610.43.03, Makefile says $nv"
echo "version and pins consistent: gpu-unlock $v, NVIDIA $nv"
