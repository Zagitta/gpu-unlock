// SPDX-License-Identifier: GPL-2.0-only
#include <linux/ctype.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "config.h"

static char *targets;
module_param(targets, charp, 0444);
MODULE_PARM_DESC(targets, "Unlock all or a comma-separated list of full PCI addresses");

static bool runtime_resume;
module_param(runtime_resume, bool, 0444);
MODULE_PARM_DESC(runtime_resume, "Experimental default for restoring unlocks before NVIDIA runtime resume (default: off)");

static bool vram_temps = true;
module_param(vram_temps, bool, 0444);
MODULE_PARM_DESC(vram_temps, "Default for reporting VRAM temperatures through hwmon (default: on)");

static bool tpc_unlock;
module_param(tpc_unlock, bool, 0444);
MODULE_PARM_DESC(tpc_unlock, "Default for unlocking healthy disabled TPCs on Turing (default: off)");

struct gu_rule {
	struct list_head node;
	struct gu_options options;
	unsigned int specified;
	bool legacy_target, matched;
	char selector[];
};

static LIST_HEAD(rules);
static struct gu_rule *all_rule;
static bool target_all;

const char *const gu_hbm_mode_names[GU_HBM_MODE_COUNT] = {
	[GU_HBM_OFF] = "off",
	[GU_HBM_AUTO] = "auto",
};

static bool valid_pci_name(const char *name)
{
	size_t domain_len = strspn(name, "0123456789abcdefABCDEF");

	if (domain_len < 4 || domain_len > 8)
		return false;
	name += domain_len;
	return strlen(name) == 8 && name[0] == ':' &&
		isxdigit(name[1]) && isxdigit(name[2]) && name[3] == ':' &&
		(name[4] == '0' || name[4] == '1') && isxdigit(name[5]) &&
		name[6] == '.' && name[7] >= '0' && name[7] <= '7';
}

static struct gu_rule *find_rule(const char *selector)
{
	struct gu_rule *rule;

	list_for_each_entry(rule, &rules, node)
		if (!strcasecmp(rule->selector, selector))
			return rule;
	return NULL;
}

static struct gu_rule *add_rule(const char *selector)
{
	struct gu_rule *rule;
	size_t size = strlen(selector) + 1;

	rule = kzalloc(struct_size(rule, selector, size), GFP_KERNEL);
	if (!rule)
		return NULL;
	memcpy(rule->selector, selector, size);
	list_add_tail(&rule->node, &rules);
	return rule;
}

static int parse_hbm_number(const char *value, u32 *setting, u32 min, u32 max)
{
	unsigned int number;
	int ret;

	if (*setting)
		return -EINVAL;
	ret = kstrtouint(value, 10, &number);
	if (ret)
		return ret;
	if (number < min || number > max)
		return -ERANGE;
	*setting = number;
	return 0;
}

static int parse_hbm_mode(const char *value, enum gu_hbm_mode *setting)
{
	enum gu_hbm_mode mode;

	if (*setting != GU_HBM_UNSET)
		return -EINVAL;
	for (mode = GU_HBM_OFF; mode < GU_HBM_MODE_COUNT; mode++) {
		if (!strcmp(value, gu_hbm_mode_names[mode])) {
			*setting = mode;
			return 0;
		}
	}
	return -EINVAL;
}

static int parse_option(struct gu_options *options, unsigned int *specified, char *field)
{
	static const struct {
		const char *name;
		unsigned int bit;
	} keys[] = {
		{ "unlock", GU_OPT_UNLOCK },
		{ "resume", GU_OPT_RESUME },
		{ "runtime_resume", GU_OPT_RUNTIME_RESUME },
		{ "vram_temps", GU_OPT_VRAM_TEMPS },
		{ "tpc_unlock", GU_OPT_TPC_UNLOCK },
	};
	struct gu_hbm_policy *hbm = &options->hbm;
	char *value = field;
	const char *key = strsep(&value, "=");
	unsigned int i, bit;
	int ret;

	if (!value)
		return -EINVAL;
	if (!strcmp(key, "hbm_idle"))
		return parse_hbm_mode(value, &hbm->mode);
	if (!strcmp(key, "hbm_idle_ms"))
		return parse_hbm_number(value, &hbm->idle_ms, GU_HBM_MIN_IDLE_MS, U32_MAX);
	if (!strcmp(key, "hbm_poll_ms"))
		return parse_hbm_number(value, &hbm->poll_ms, 1, GU_HBM_POLL_MS);
	if (!strcmp(key, "hbm_idle_ndiv")) {
		ret = parse_hbm_number(value, &hbm->ndiv, GU_HBM_IDLE_NDIV, GU_HBM_NDIV_MAX);
		if (!ret && hbm->ndiv != GU_HBM_IDLE_NDIV && hbm->ndiv < GU_HBM_NDIV_MIN)
			return -ERANGE;
		return ret;
	}
	if (!strcmp(key, "hbm_idle_pldiv"))
		return parse_hbm_number(value, &hbm->pldiv, 1, GU_HBM_PLDIV_MAX);
	if (!strcmp(key, "hbm_idle_refresh"))
		return parse_hbm_number(value, &hbm->refresh, GU_HBM_IDLE_REFRESH_MIN, GU_HBM_IDLE_REFRESH);
	if (strcmp(value, "1") && strcmp(value, "0"))
		return -EINVAL;
	for (i = 0; i < ARRAY_SIZE(keys); i++)
		if (!strcmp(key, keys[i].name))
			break;
	if (i == ARRAY_SIZE(keys))
		return -EINVAL;
	bit = keys[i].bit;
	if (*specified & bit)
		return -EINVAL;
	*specified |= bit;
	if (value[0] == '1')
		options->enabled |= bit;
	return 0;
}

static int set_gpu(const char *value, const struct kernel_param *kp)
{
	struct gu_options options = {};
	unsigned int specified = 0;
	struct gu_rule *rule;
	char *copy, *fields, *selector, *field;
	bool all;
	int ret = -EINVAL;

	copy = kstrdup(value, GFP_KERNEL);
	if (!copy)
		return -ENOMEM;
	fields = copy;
	selector = strsep(&fields, ",");
	all = !strcmp(selector, "all");
	if (!fields || (!all && !valid_pci_name(selector)))
		goto out;
	if (find_rule(selector)) {
		pr_err("gpu_unlock: duplicate gpu= selector %s\n", selector);
		kfree(copy);
		return -EINVAL;
	}
	while ((field = strsep(&fields, ","))) {
		ret = parse_option(&options, &specified, field);
		if (ret)
			goto out;
	}
	rule = add_rule(selector);
	if (!rule) {
		ret = -ENOMEM;
		goto out;
	}
	rule->options = options;
	rule->specified = specified;
	if (all)
		all_rule = rule;
out:
	if (ret == -EINVAL || ret == -ERANGE)
		pr_err("gpu_unlock: invalid gpu=%s\n", value);
	kfree(copy);
	return ret;
}

static void free_rules(void *unused)
{
	struct gu_rule *rule, *next;

	list_for_each_entry_safe(rule, next, &rules, node) {
		list_del(&rule->node);
		kfree(rule);
	}
}

static const struct kernel_param_ops gpu_ops = {
	.set = set_gpu,
	.free = free_rules,
};
module_param_cb(gpu, &gpu_ops, NULL, 0);
MODULE_PARM_DESC(gpu, "Repeatable all or full PCI address followed by comma-separated settings "
		 "(unlock, resume, runtime_resume, vram_temps, tpc_unlock, hbm_idle=off/auto, "
		 "hbm_idle_ms >= 100, hbm_poll_ms=1-20, hbm_idle_ndiv=20 or 40-255, "
		 "hbm_idle_pldiv=1-8, hbm_idle_refresh=6-48, subject to clock checks)");

int gu_config_init(void)
{
	char *copy, *list, *selector;
	struct gu_rule *rule;
	int ret = 0;

	if (!targets || !*targets)
		return 0;
	if (!strcmp(targets, "all")) {
		target_all = true;
		return 0;
	}
	copy = kstrdup(targets, GFP_KERNEL);
	if (!copy)
		return -ENOMEM;
	list = copy;
	while ((selector = strsep(&list, ","))) {
		if (!*selector && !list)
			break;
		if (!valid_pci_name(selector)) {
			pr_err("gpu_unlock: no supported card at \"%s\"\n", selector);
			continue;
		}
		rule = find_rule(selector);
		if (!rule)
			rule = add_rule(selector);
		if (!rule) {
			ret = -ENOMEM;
			break;
		}
		rule->legacy_target = true;
	}
	kfree(copy);
	return ret;
}

static void apply_rule(struct gu_options *options, const struct gu_rule *rule)
{
	const struct gu_hbm_policy *hbm = &rule->options.hbm;

	options->enabled &= ~rule->specified;
	options->enabled |= rule->options.enabled;
	if (hbm->mode != GU_HBM_UNSET)
		options->hbm.mode = hbm->mode;
	if (hbm->idle_ms)
		options->hbm.idle_ms = hbm->idle_ms;
	if (hbm->poll_ms)
		options->hbm.poll_ms = hbm->poll_ms;
	if (hbm->ndiv)
		options->hbm.ndiv = hbm->ndiv;
	if (hbm->pldiv)
		options->hbm.pldiv = hbm->pldiv;
	if (hbm->refresh)
		options->hbm.refresh = hbm->refresh;
}

struct gu_options gu_config_resolve(const char *pci_name)
{
	struct gu_rule *rule = find_rule(pci_name);
	struct gu_options options = {
		.enabled = GU_OPT_RESUME,
		.hbm = {
			.mode = GU_HBM_OFF,
			.idle_ms = GU_HBM_MIN_IDLE_MS,
			.poll_ms = GU_HBM_POLL_MS,
			.ndiv = GU_HBM_IDLE_NDIV,
			.pldiv = GU_HBM_IDLE_PLDIV,
			.refresh = GU_HBM_IDLE_REFRESH,
		},
	};

	if (target_all || (rule && rule->legacy_target))
		options.enabled |= GU_OPT_UNLOCK;
	if (runtime_resume)
		options.enabled |= GU_OPT_RUNTIME_RESUME;
	if (vram_temps)
		options.enabled |= GU_OPT_VRAM_TEMPS;
	if (tpc_unlock)
		options.enabled |= GU_OPT_TPC_UNLOCK;
	if (all_rule)
		apply_rule(&options, all_rule);
	if (rule) {
		apply_rule(&options, rule);
		rule->matched = true;
	}
	return options;
}

void gu_config_report_unmatched(void)
{
	struct gu_rule *rule;

	list_for_each_entry(rule, &rules, node)
		if (rule != all_rule && !rule->matched)
			pr_err("gpu_unlock: no supported card at \"%s\"\n", rule->selector);
}
