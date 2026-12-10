// SPDX-License-Identifier: GPL-2.0-only
/* VM passthrough support for the unlocked cards; see passthrough.h.
 *
 * A hypervisor that resets on attach would wipe the unlock, so the cards
 * are handed over without one: the bus reset is blocked with
 * PCI_DEV_FLAGS_NO_BUS_RESET (gu_pt_hold, cleared again by gu_pt_release
 * at unload), and the GSP boot-time registers are put back by hand
 * (gu_pt_gsp_boot_reset) whenever a card binds to vfio-pci.
 *
 * The register state is the same for every supported family. A guest's
 * Booter Load only runs from the state a freshly powered on card has:
 * the host's GSP run stamps its ACR version into
 * NV_PGC6_BSI_SECURE_SCRATCH_14 (bit 26 is the boot stage handoff flag)
 * and leaves WPR2 provisioned, while a stale stamp fails every load with
 * ACR_ERROR_BINARY_SEQUENCE_MISMATCH. At power on scratch 14 reads 0 and
 * WPR2 is down (hi=0) until FWSEC-FRTS runs, and the guest's own FWSEC
 * sizes the region again, so the low half only needs its power on
 * default back: 0x1ffffe00, measured on a CMP 170HX (GA100) and the same
 * value the GA100 recipe keeps WPR1 down with. It is not consulted while
 * WPR2 is down. Write order matters: the stamp first, then WPR2 high,
 * then WPR2 low.
 *
 * The offset of NV_PGC6_BSI_SECURE_SCRATCH_14 is published for TU102 and
 * GA102, shared with GA100, and implied for AD102 by
 * NV_PGC6_BSI_SECURE_SCRATCH_15 at +4.
 *
 * A stamp that will not clear is write protected: a guest that was
 * killed instead of shut down left it behind, and only a reset clears
 * it. That case returns -EPERM and the passthrough restore command
 * handles it.
 *
 * gu_pt_gsp_boot_reset is for the handover only: it runs when a card
 * binds to vfio-pci (the udev rule) and refuses -EBUSY while a host
 * driver owns the card, because the write takes WPR2 down from under
 * live GSP. A card whose guest is still running cannot be told apart
 * from one being handed over - vfio does not expose that - so the
 * bind-time ordering is what keeps running guests safe; a manual write
 * while a guest runs is an error the tooling cannot catch.
 *
 * To inspect the registers by hand, mmap the sysfs resource0 file;
 * read() on it fails while a driver owns the card. The offsets are
 * 0x1180f8 (scratch 14) and 0x1fa824/0x1fa828 (WPR2).
 */
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/pm_runtime.h>
#include <linux/string.h>

#include "passthrough.h"
#include "registers.h"

/* The registers live below this BAR0 size; every supported card maps far
 * more (16 MiB at least). */
#define GU_PT_MIN_BAR0		0x1fb000
#define GU_PT_MAX_DEVS		16

/* WPR2_ADDR_LO at power on; see the file comment. */
#define GU_PT_WPR2_LO_POWERON	0x1ffffe00u

static DEFINE_MUTEX(held_lock);
static struct pci_dev *held[GU_PT_MAX_DEVS];
static int nheld;

int gu_pt_hold(struct pci_dev *pdev)
{
	int i;

	mutex_lock(&held_lock);
	for (i = 0; i < nheld; i++)
		if (held[i] == pdev) {
			mutex_unlock(&held_lock);
			return 0;
		}
	if (nheld >= GU_PT_MAX_DEVS) {
		mutex_unlock(&held_lock);
		return -ENOSPC;
	}

	pci_dev_get(pdev);
	pci_dev_lock(pdev);
	pdev->dev_flags |= PCI_DEV_FLAGS_NO_BUS_RESET;
	pci_dev_unlock(pdev);
	held[nheld++] = pdev;
	pci_info(pdev, "gpu_unlock: passthrough: bus reset blocked\n");
	mutex_unlock(&held_lock);
	return 0;
}

void gu_pt_release(void)
{
	int i;

	mutex_lock(&held_lock);
	for (i = 0; i < nheld; i++) {
		if (!held[i])
			continue;
		pci_dev_lock(held[i]);
		held[i]->dev_flags &= ~PCI_DEV_FLAGS_NO_BUS_RESET;
		pci_dev_unlock(held[i]);
		pci_info(held[i], "gpu_unlock: passthrough: bus reset allowed again\n");
		pci_dev_put(held[i]);
		held[i] = NULL;
	}
	nheld = 0;
	mutex_unlock(&held_lock);
}

ssize_t gu_pt_held_show(char *buf, size_t len)
{
	size_t n = 0;
	int i, k;

	mutex_lock(&held_lock);
	for (i = 0; i < nheld; i++) {
		if (!held[i])
			continue;
		k = scnprintf(buf + n, len - n, "%s\n", pci_name(held[i]));
		if (k < 0 || (size_t)k >= len - n)
			break;
		n += k;
	}
	mutex_unlock(&held_lock);
	return n;
}

int gu_pt_gsp_boot_reset(struct pci_dev *pdev)
{
	void __iomem *bar;
	u32 stuck = 0;
	int ret, pm = 0;

	if (pci_resource_len(pdev, 0) < GU_PT_MIN_BAR0)
		return -EINVAL;

	pci_dev_lock(pdev);
	/* The write takes WPR2 down: it must never run under a host driver's
	 * live GSP. Only the handover states are safe - bound to vfio-pci or
	 * unbound. */
	if (pdev->driver && strcmp(pdev->driver->name, "vfio-pci")) {
		ret = -EBUSY;
		pci_err(pdev, "gpu_unlock: passthrough: card is in use by %s; the GSP boot restore is for the vfio handover only\n",
			pdev->driver->name);
		goto out_unlock;
	}
#ifdef GU_PM_ACTIVE_HAS_IGNORE
	pm = pm_runtime_get_if_active(&pdev->dev, true);
#else
	pm = pm_runtime_get_if_active(&pdev->dev);
#endif
	if (pm <= 0) {
		ret = -EAGAIN;
		goto out_unlock;
	}
	if (pdev->current_state != PCI_D0) {
		ret = -EAGAIN;
		goto out_pm;
	}
	bar = pci_iomap(pdev, 0, 0);
	if (!bar) {
		ret = -ENOMEM;
		goto out_pm;
	}

	if (readl(bar) == 0xffffffffu) {
		/* BAR0 reads all ones: vfio-pci idled the card into D3; the
		 * modprobe.d file shipped with the package prevents that. */
		ret = -EAGAIN;
		pci_err(pdev, "gpu_unlock: passthrough: BAR0 inaccessible; load vfio-pci with disable_idle_d3=1\n");
		goto out_bar;
	}

	/* The ACR version stamp: 0 is the power on state. */
	writel(0, bar + GU_BSI_SECURE_SCRATCH_14_OFFSET);
	if (readl(bar + GU_BSI_SECURE_SCRATCH_14_OFFSET))
		stuck |= 1;
	/* WPR2 down, then the power on default low half. */
	writel(0, bar + GU_WPR2_ADDR_HI_OFFSET);
	writel(GU_PT_WPR2_LO_POWERON, bar + GU_WPR2_ADDR_LO_OFFSET);
	if (readl(bar + GU_WPR2_ADDR_HI_OFFSET))
		stuck |= 2;
	if (readl(bar + GU_WPR2_ADDR_LO_OFFSET) != GU_PT_WPR2_LO_POWERON)
		stuck |= 4;

	if (stuck & 1) {
		pci_err(pdev, "gpu_unlock: passthrough: ACR version stamp stuck, write protected since a guest was killed; /usr/lib/gpu-unlock/passthrough restore is needed\n");
		ret = -EPERM;
	} else if (stuck) {
		pci_err(pdev, "gpu_unlock: passthrough: WPR2 would not take the clean state\n");
		ret = -EIO;
	} else {
		pci_info(pdev, "gpu_unlock: passthrough: GSP boot state restored\n");
		ret = 0;
	}

out_bar:
	pci_iounmap(pdev, bar);
out_pm:
	if (pm > 0)
		pm_runtime_put(&pdev->dev);
out_unlock:
	pci_dev_unlock(pdev);
	return ret;
}
