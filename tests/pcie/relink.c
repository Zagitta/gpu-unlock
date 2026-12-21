// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <linux/pci_regs.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

/* Only PCI, PM and locking boundaries are simulated. relink_one() is taken
 * directly from main.c by relink.sh. The simulated BAR0 ends at a guard
 * page: a read that escapes the mapping faults instead of passing silently,
 * so the bound under test is the one that protects the host. */
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef uint64_t resource_size_t;
#define __iomem
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define PCI_D0 0
#define READ_ONCE(x) (x)

struct device { int id; };
struct device_driver { const char *name; };
struct pci_dev {
	struct device dev;
	struct device_driver *driver;
	int current_state;
	u16 command;
	u64 bar0_len;
};
struct gu_family { int id; };
struct gu_card {
	u16 device;
	u32 chip;
	const struct gu_family *family;
};
struct gu_device {
	struct pci_dev *pdev;
	const struct gu_card *recipe;
};
struct card {
	struct gu_device device;
};

static struct device_driver nvidia = { .name = "nvidia" };
static struct device_driver vfio = { .name = "vfio-pci" };
static struct gu_family family;
static struct pci_dev pdev;
static struct gu_card recipe;
static struct card card;
static bool locked, pm_suspending;
static void *bar0;
static size_t bar0_alloc;
static unsigned int map_calls, unmap_calls, err_calls;
static unsigned int relink_calls, inforom_calls, ecc_calls, pm_puts;
static u64 relink_len;
static int relink_rc, pm_value;
static const struct gu_family *relink_family;

static void pci_dev_lock(struct pci_dev *dev) { assert(!locked && dev); locked = true; }
static void pci_dev_unlock(struct pci_dev *dev) { assert(locked && dev); locked = false; }
static int pm_runtime_get_if_active(struct device *dev
#ifdef GU_PM_ACTIVE_HAS_IGNORE
				    , bool ignore_runtime
#endif
)
{
	assert(locked && dev);
#ifdef GU_PM_ACTIVE_HAS_IGNORE
	assert(ignore_runtime);
#endif
	return pm_value;
}
static void pm_runtime_put(struct device *dev) { assert(locked && dev && pm_value > 0); pm_puts++; }
static int pci_read_config_word(struct pci_dev *dev, int offset, u16 *value)
{
	assert(locked && offset == PCI_COMMAND);
	*value = dev->command;
	return 0;
}
static u64 pci_resource_len(struct pci_dev *dev, unsigned int bar)
{
	assert(locked && bar == 0);
	return dev->bar0_len;
}
static void *pci_iomap(struct pci_dev *dev, int bar, unsigned long maxlen)
{
	assert(locked && dev == &pdev && bar == 0 && !maxlen);
	map_calls++;
	return bar0;
}
static void pci_iounmap(struct pci_dev *dev, void *addr)
{
	assert(locked && dev == &pdev && addr == bar0);
	unmap_calls++;
}
static int gu_pcie_relink(struct pci_dev *dev, void __iomem *bar, resource_size_t len,
			  const struct gu_family *fam)
{
	assert(locked && dev == &pdev && bar == bar0 && len == pdev.bar0_len);
	relink_calls++;
	relink_len = len;
	relink_family = fam;
	return relink_rc;
}
static void gu_inforom_log_ga100(struct device *dev, void __iomem *bar,
				 resource_size_t len, const char *stage)
{
	assert(locked && dev == &pdev.dev && bar == bar0 && len == pdev.bar0_len);
	assert(!strcmp(stage, "relink"));
	inforom_calls++;
}
static void gu_ecc_log(struct device *dev, void __iomem *bar,
		       resource_size_t len, const char *stage)
{
	assert(locked && dev == &pdev.dev && bar == bar0 && len == pdev.bar0_len);
	assert(!strcmp(stage, "relink"));
	ecc_calls++;
}
#define pci_err(pdev, ...) (err_calls++, (void)(pdev))
#define readl(addr) (*(volatile u32 *)(addr))

#include "registers-code.h"
#include "relink-code.c"

static void map_bar(u64 len, u32 wpr2)
{
	size_t page = 4096, readable;
	char *region;

	assert(len);
	readable = (len + page - 1) / page * page;
	bar0_alloc = readable + page;
	region = mmap(NULL, bar0_alloc, PROT_READ | PROT_WRITE,
		      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(region != MAP_FAILED);
	assert(!mprotect(region + readable, page, PROT_NONE));
	memset(region, 0, readable);
	if (GU_WPR2_ADDR_HI_OFFSET + 4 <= readable)
		memcpy(region + GU_WPR2_ADDR_HI_OFFSET, &wpr2, sizeof(wpr2));
	bar0 = region;
}
static void unmap_bar(void)
{
	assert(!munmap(bar0, bar0_alloc));
	bar0 = NULL;
}
static void init_card(u64 len, u32 wpr2)
{
	assert(!bar0);
	memset(&pdev, 0, sizeof(pdev));
	pdev.driver = &nvidia;
	pdev.current_state = PCI_D0;
	pdev.command = PCI_COMMAND_MEMORY;
	pdev.bar0_len = len;
	recipe.chip = 0x172;
	recipe.family = &family;
	card.device.pdev = &pdev;
	card.device.recipe = &recipe;
	map_calls = unmap_calls = err_calls = 0;
	relink_calls = inforom_calls = ecc_calls = pm_puts = 0;
	relink_rc = 0;
	relink_len = 0;
	relink_family = NULL;
	pm_value = 1;
	pm_suspending = false;
	map_bar(len, wpr2);
}

int main(void)
{
	/* A stock 16 MiB BAR0 relinks after the driver's devinit. */
	init_card(16 << 20, 0x000003f4);
	assert(!relink_one(&card));
	assert(relink_calls == 1 && relink_len == (u64)(16 << 20));
	assert(relink_family == &family);
	assert(map_calls == 1 && unmap_calls == 1 && pm_puts == 1 && !locked);
	assert(!err_calls && !inforom_calls && !ecc_calls);
	unmap_bar();

	/* GA100 logs its inforom and ECC state after a successful relink. */
	init_card(32 << 20, 0x000003f4);
	recipe.chip = 0x170;
	assert(!relink_one(&card));
	assert(relink_calls == 1 && inforom_calls == 1 && ecc_calls == 1);
	assert(map_calls == 1 && unmap_calls == 1 && !err_calls && !locked);
	unmap_bar();

	/* A failed relink propagates and skips the GA100 logs. */
	init_card(16 << 20, 0x000003f4);
	recipe.chip = 0x170;
	relink_rc = -ERANGE;
	assert(relink_one(&card) == -ERANGE);
	assert(relink_calls == 1 && !inforom_calls && !ecc_calls);
	assert(map_calls == 1 && unmap_calls == 1 && pm_puts == 1 && !locked);
	unmap_bar();

	/* The bound is exact: a BAR0 ending on the last WPR2 word relinks. */
	init_card(GU_WPR2_ADDR_HI_OFFSET + 4, 0x000003f4);
	assert(!relink_one(&card));
	assert(relink_calls == 1 && map_calls == 1 && unmap_calls == 1);
	assert(!err_calls && !locked);
	unmap_bar();

	/* One byte short: refused before the read, mapping released. */
	init_card(GU_WPR2_ADDR_HI_OFFSET + 3, 0x000003f4);
	assert(relink_one(&card) == -EINVAL);
	assert(!relink_calls && err_calls == 1);
	assert(map_calls == 1 && unmap_calls == 1 && pm_puts == 1 && !locked);
	unmap_bar();

	/* A small BAR0 never reaches the WPR2 read. */
	init_card(0x1000, 0x000003f4);
	assert(relink_one(&card) == -EINVAL);
	assert(!relink_calls && err_calls == 1);
	assert(map_calls == 1 && unmap_calls == 1 && !locked);
	unmap_bar();

	/* An unpublished WPR2 window retries, as before the bound. */
	static const u32 unpublished[] = { 0, ~0u, 0xbadf0000u };
	for (size_t i = 0; i < ARRAY_SIZE(unpublished); i++) {
		init_card(16 << 20, unpublished[i]);
		assert(relink_one(&card) == -EAGAIN);
		assert(!relink_calls && !err_calls);
		assert(map_calls == 1 && unmap_calls == 1 && pm_puts == 1 && !locked);
		unmap_bar();
	}

	/* Sleep, power and binding states stay ahead of the mapping. */
	init_card(16 << 20, 0x000003f4);
	pm_suspending = true;
	assert(relink_one(&card) == -EBUSY);
	assert(!map_calls && !unmap_calls && !pm_puts && !locked);
	unmap_bar();

	init_card(16 << 20, 0x000003f4);
	pm_value = 0;
	assert(relink_one(&card) == -EAGAIN);
	assert(!map_calls && !pm_puts && !locked);
	unmap_bar();

	init_card(16 << 20, 0x000003f4);
	pdev.driver = NULL;
	assert(relink_one(&card) == -ENODEV);
	assert(!map_calls && pm_puts == 1 && !locked);
	unmap_bar();

	init_card(16 << 20, 0x000003f4);
	pdev.driver = &vfio;
	assert(relink_one(&card) == -ENODEV);
	assert(!map_calls && pm_puts == 1 && !locked);
	unmap_bar();

	init_card(16 << 20, 0x000003f4);
	pdev.current_state = 3; /* PCI_D3hot */
	assert(relink_one(&card) == -ENODEV);
	assert(!map_calls && pm_puts == 1 && !locked);
	unmap_bar();

	init_card(16 << 20, 0x000003f4);
	pdev.command = 0; /* no memory decoding */
	assert(relink_one(&card) == -ENODEV);
	assert(!map_calls && pm_puts == 1 && !locked);
	unmap_bar();

	puts("relink: BAR0 bound at and below the WPR2 window, WPR2 validity, PM and binding early-outs, GA100 logs and map/unmap balance passed");
}
