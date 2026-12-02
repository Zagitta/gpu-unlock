/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GPU_UNLOCK_VRAM_H
#define GPU_UNLOCK_VRAM_H

#include "recipes.h"

struct pci_dev;

/* Stage cards during enumeration. Start polling after the unlocks finish. */
void gu_vram_add(struct pci_dev *pdev, enum gu_vram kind);
void gu_vram_publish(void);
void gu_vram_remove(void);

#endif
