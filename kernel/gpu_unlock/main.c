// SPDX-License-Identifier: GPL-2.0-only
#include <linux/async.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/suspend.h>

#include "unlock_610.h"
#include "recipes.h"

static char *targets;
module_param(targets, charp, 0444);
MODULE_PARM_DESC(targets,
	"\"all\" or comma-separated PCI addresses of cards to unlock; an address"
	" missing from the card table is identified from the hardware instead");

static bool resume = true;
module_param(resume, bool, 0644);
MODULE_PARM_DESC(resume, "Unlock the cards again after resume from suspend, which powers them off (default: on)");

/* A target card. Those unlocked at boot stay listed, with a reference, to be
 * unlocked again after each resume. A card identified through the chip family
 * instead of the device table carries its own gu_card in here. */
struct card {
	struct list_head node;
	struct gu_device device;
	struct gu_card recipe;
	bool unlocked;
	bool prepared;
};

static LIST_HEAD(cards);
static ASYNC_DOMAIN_EXCLUSIVE(unlock_domain);
static struct gpu_unlock_610_shared shared;

/* The next NVIDIA display function after from, like pci_get_device(). */
static struct pci_dev *next_display(struct pci_dev *from)
{
	struct pci_dev *pdev = from;

	while ((pdev = pci_get_device(PCI_VENDOR_ID_NVIDIA, PCI_ANY_ID, pdev)))
		if ((pdev->class >> 8) == PCI_CLASS_DISPLAY_VGA ||
		    (pdev->class >> 8) == PCI_CLASS_DISPLAY_3D)
			return pdev;
	return NULL;
}

/* PMC_BOOT_0 of an unbound card, to identify a card the device table misses. */
static int probe_chip(struct pci_dev *pdev, u32 *impl)
{
	void __iomem *bar;
	u32 boot0;
	int ret;

	ret = pci_request_region(pdev, 0, "gpu_unlock");
	if (ret)
		return ret;
	ret = pci_enable_device_mem(pdev);
	if (ret)
		goto err_region;
	bar = pci_iomap(pdev, 0, 0);
	if (!bar) {
		ret = -ENOMEM;
		goto err_disable;
	}
	boot0 = ioread32(bar); /* PMC_BOOT_0 */
	pci_iounmap(pdev, bar);
	pci_disable_device(pdev);
	pci_release_region(pdev, 0);
	if (!boot0 || boot0 == ~0u)
		return -EIO;
	*impl = (boot0 >> 20) & 0x1ff;
	return 0;

err_disable:
	pci_disable_device(pdev);
err_region:
	pci_release_region(pdev, 0);
	return ret;
}

/* At boot, before nvidia binds the card. Runs concurrently for each card. */
static void unlock_one(void *data, async_cookie_t cookie)
{
	struct card *card = data;
	struct pci_dev *pdev = card->device.pdev;
	int ret;

	pci_dev_lock(pdev);
	ret = pdev->driver ? -EBUSY : gpu_unlock_610_unlock(&card->device, &shared, false);
	pci_dev_unlock(pdev);
	if (ret)
		pci_err(pdev, "gpu_unlock: unlock failed (%d)\n", ret);
	else
		pci_info(pdev, "gpu_unlock: unlocked\n");
	card->unlocked = !ret;
}

/* After resume, before nvidia resumes the card it suspended. Losing power in
 * suspend to RAM reset the selectors. Runs concurrently for each card. */
static void unlock_again(void *data, async_cookie_t cookie)
{
	struct card *card = data;
	struct pci_dev *pdev = card->device.pdev;
	bool nvidia;
	int ret = 0;

	pci_dev_lock(pdev);
	nvidia = pdev->driver && !strcmp(pdev->driver->name, "nvidia");
	if (nvidia)
		ret = gpu_unlock_610_unlock(&card->device, &shared, true);
	pci_dev_unlock(pdev);
	if (!nvidia)
		pci_info(pdev, "gpu_unlock: not bound to nvidia, left as is after resume\n");
	else if (ret == -EALREADY)
		pci_info(pdev, "gpu_unlock: still unlocked after resume\n");
	else if (ret)
		pci_err(pdev, "gpu_unlock: unlock after resume failed (%d)\n", ret);
	else
		pci_info(pdev, "gpu_unlock: unlocked again after resume\n");
}

/* Prepare all selected firmware families, then run the ready cards concurrently. */
static void unlock_cards(async_func_t unlock)
{
	struct card *card;
	int ret;

	list_for_each_entry(card, &cards, node) {
		ret = gpu_unlock_610_load_shared(&card->device, &shared);
		card->prepared = !ret;
		if (ret)
			pci_err(card->device.pdev, "gpu_unlock: firmware load failed (%d)\n", ret);
	}
	/* Publish the completed cache only after every selected family is prepared. */
	list_for_each_entry(card, &cards, node) {
		if (card->prepared)
			async_schedule_domain(unlock, card, &unlock_domain);
	}
	async_synchronize_full_domain(&unlock_domain);
	gpu_unlock_610_release_shared(&shared);
}

static void drop_card(struct card *card)
{
	list_del(&card->node);
	pci_dev_put(card->device.pdev);
	kfree(card);
}

/* nvidia resumes its cards from its own notifier, at the default priority 0,
 * once this returns: every card must be finished by then. */
static int gpu_unlock_pm_notify(struct notifier_block *nb, unsigned long event, void *unused)
{
	if (event == PM_POST_SUSPEND && resume)
		unlock_cards(unlock_again);
	return NOTIFY_DONE;
}

static struct notifier_block pm_nb = {
	.notifier_call = gpu_unlock_pm_notify,
	.priority = 1,
};

/* True when the comma-separated targets list names this PCI device. */
static bool listed(const char *name)
{
	const char *entry, *end;

	for (entry = targets; *entry; entry = *end ? end + 1 : end) {
		end = strchrnul(entry, ',');
		if (strlen(name) == end - entry && !strncasecmp(name, entry, end - entry))
			return true;
	}
	return false;
}

static void report_unmatched(void)
{
	const char *entry, *end;
	struct card *card;
	bool matched;

	for (entry = targets; *entry; entry = *end ? end + 1 : end) {
		end = strchrnul(entry, ',');
		matched = false;
		list_for_each_entry(card, &cards, node) {
			const char *name = pci_name(card->device.pdev);

			if (strlen(name) == end - entry && !strncasecmp(name, entry, end - entry)) {
				matched = true;
				break;
			}
		}
		if (!matched)
			pr_err("gpu_unlock: no supported card at \"%.*s\"\n",
			       (int)(end - entry), entry);
	}
}

static int __init gpu_unlock_init(void)
{
	struct pci_dev *pdev = NULL;
	struct card *card, *next;
	const struct gu_card *recipe;
	const struct gu_family *family;
	u32 impl;
	bool all, enumerated = true;

	/* Loaded ahead of nvidia on every boot; the command line is the opt-in. */
	if (!targets || !*targets)
		return 0;
	all = !strcmp(targets, "all");
	while ((pdev = next_display(pdev))) {
		if (!all && !listed(pci_name(pdev)))
			continue;
		card = kzalloc(sizeof(*card), GFP_KERNEL);
		if (!card) {
			pci_err(pdev, "gpu_unlock: card allocation failed\n");
			enumerated = false;
			pci_dev_put(pdev);
			break;
		}
		recipe = gu_card_find(pdev->device);
		if (recipe) {
			card->device.recipe = recipe;
		} else {
			/* A card named by address that the device table misses:
			 * identify the chip family from the hardware and accept
			 * it if that family has a recipe. "all" never gets here,
			 * and unlock_610 re-checks the chip on the card before it
			 * writes anything. */
			if (probe_chip(pdev, &impl)) {
				pci_info(pdev, "gpu_unlock: card not in the table, PMC_BOOT_0 unreadable, skipped\n");
				kfree(card);
				continue;
			}
			family = gu_family_from_chip(impl);
			if (!family) {
				pci_info(pdev, "gpu_unlock: card not in the table, chip implementation %#x has no recipe, skipped\n",
					 impl);
				kfree(card);
				continue;
			}
			card->recipe.device = pdev->device;
			card->recipe.chip = impl;
			card->recipe.family = family;
			card->device.recipe = &card->recipe;
			pci_info(pdev, "gpu_unlock: device %#06x not in the table, accepted as implementation %#x, family %s\n",
				 pdev->device, impl, family->name);
		}
		card->device.pdev = pci_dev_get(pdev);
		list_add_tail(&card->node, &cards);
	}
	if (!all && enumerated)
		report_unmatched();
	/* nvidia loads once this returns: every card must be finished by then. */
	unlock_cards(unlock_one);
	list_for_each_entry_safe(card, next, &cards, node)
		if (!card->unlocked)
			drop_card(card);
	if (!list_empty(&cards))
		register_pm_notifier(&pm_nb);
	return 0;
}

static void __exit gpu_unlock_exit(void)
{
	struct card *card, *next;

	if (!list_empty(&cards))
		unregister_pm_notifier(&pm_nb);
	list_for_each_entry_safe(card, next, &cards, node)
		drop_card(card);
}

module_init(gpu_unlock_init);
module_exit(gpu_unlock_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Ampere pre-driver hardware unlock");
MODULE_VERSION("2.0.0");
