/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GPU_UNLOCK_CONFIG_H
#define GPU_UNLOCK_CONFIG_H

#include <linux/bits.h>

#include "hbm.h"

enum gu_option {
	GU_OPT_UNLOCK = BIT(0),
	GU_OPT_RESUME = BIT(1),
	GU_OPT_RUNTIME_RESUME = BIT(2),
	GU_OPT_VRAM_TEMPS = BIT(3),
	GU_OPT_TPC_UNLOCK = BIT(4),
};

struct gu_options {
	unsigned int enabled;
	struct gu_hbm_policy hbm;
};

int gu_config_init(void);
struct gu_options gu_config_resolve(const char *pci_name);
void gu_config_report_unmatched(void);

#endif
