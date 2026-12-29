/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GPU_UNLOCK_TPC_H
#define GPU_UNLOCK_TPC_H

#include <linux/types.h>

struct device;
struct gu_card;

/*
 * Unlock healthy SKU-disabled TPCs on Turing (TU102/TU104/TU106) via volatile
 * Row-0/1 fuse-shadow re-sense. Only clears disabled TPCs inside active GPCs
 * where both DEFECTIVE and DISABLE_CP are 0; defective TPCs and fused-off GPCs
 * are left untouched. Never writes FUSE_WDATA or issues CMD_WRITE.
 */
int gu_tpc_unlock(struct device *dev, void __iomem *bar, resource_size_t bar_len,
		  const struct gu_card *card);

#endif
