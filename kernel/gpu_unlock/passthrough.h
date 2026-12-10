/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GPU_UNLOCK_PASSTHROUGH_H
#define GPU_UNLOCK_PASSTHROUGH_H

#include <linux/types.h>

struct pci_dev;

/* Block the secondary bus reset on a card, so a hypervisor attaching it
 * cannot reset it; gu_pt_release() clears every held flag again. Holding
 * the same card twice is not an error. */
int gu_pt_hold(struct pci_dev *pdev);
void gu_pt_release(void);

/* The held cards, one PCI address per line. */
ssize_t gu_pt_held_show(char *buf, size_t len);

/* Put a card's GSP boot-time registers back so a guest can boot GSP
 * without a reset. Returns 0, -EAGAIN while the card is not accessible,
 * -EBUSY while a host driver owns the card (the write takes WPR2 down
 * and must not run under live GSP), -EPERM when the ACR version stamp
 * is write protected and only a reset clears it, or -EIO when WPR2
 * would not take the clean state. */
int gu_pt_gsp_boot_reset(struct pci_dev *pdev);

#endif
