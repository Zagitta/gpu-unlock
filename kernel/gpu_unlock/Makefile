# SPDX-License-Identifier: GPL-2.0-only
# Set KDIR to build for a kernel other than the running one.
KDIR ?= /lib/modules/$(shell uname -r)/build
LLVM ?= $(if $(shell grep -q '^CONFIG_CC_IS_CLANG=y$$' "$(KDIR)/.config" 2>/dev/null && echo 1),1,)
.PHONY: all clean
all clean:
	$(MAKE) $(if $(LLVM),LLVM=$(LLVM)) -C "$(KDIR)" M="$(CURDIR)" $(if $(filter clean,$@),clean,modules)
