// SPDX-License-Identifier: GPL-2.0-only
/*
 * Turing (TU102/TU104/TU106) volatile TPC unlock via Row-0/1 fuse-shadow
 * re-sense.
 *
 * Requires DEBUGCTRL_PLM and FLOORSWEEP_PLM to have been opened during the
 * privileged Booter phase. All changes live in volatile software-override
 * fuse shadows and clear on power off; FUSE_WDATA is never written and
 * CMD_WRITE is never issued.
 */
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/io.h>
#include <linux/slab.h>

#include "recipes.h"
#include "registers.h"
#include "tpc.h"

#define TU_FUSE_BASE               0x00021000u
#define TU_FUSE_CTRL               (TU_FUSE_BASE + 0x000u)
#define TU_FUSE_WDATA              (TU_FUSE_BASE + 0x00cu)
#define TU_FUSE_EN_SW_OVERRIDE     (TU_FUSE_BASE + 0x040u)
#define TU_FUSE_DEBUGCTRL          (TU_FUSE_BASE + 0x060u)
#define TU_FUSE_SHADOW_START       (TU_FUSE_BASE + 0x100u)
#define TU_FUSE_SHADOW_END         (TU_FUSE_BASE + 0x1000u)
#define TU_FUSE_SHADOW_COUNT       ((TU_FUSE_SHADOW_END - TU_FUSE_SHADOW_START) / 4u)

#define TU_FUSE_OPT_PRIVKEY_ACC_DIS 0x00021324u
#define TU_FUSE_OPT_PRIV_SEC_EN     0x00021434u
#define TU_FUSE_OPT_SFK_ACC_DIS     0x000215a8u
#define TU_FUSE_OPT_GSP_DEBUG_DIS   0x0002174cu

#define TU_FUSE_STATUS_OPT_GPC      (TU_FUSE_BASE + 0xc1cu)
#define TU_FUSE_CTRL_OPT_TPC(g)     (TU_FUSE_BASE + 0x838u + (g) * 4u)
#define TU_FUSE_STATUS_OPT_TPC(g)   (TU_FUSE_BASE + 0xc38u + (g) * 4u)

#define TU_FUSE_DEBUGCTRL_SENSE_ZERO 0x00000020u
#define TU_FUSE_CTRL_CMD_MASK        0x00000003u
#define TU_FUSE_CTRL_CMD_SENSE_CTRL  0x00000003u
#define TU_FUSE_CTRL_STATE_MASK      (0x1fu << 16)
#define TU_FUSE_CTRL_STATE_IDLE      (4u << 16)

#define TU_MAX_GPCS                  6u
#define TU_SENSE_POLLS               5000u
#define TU_SENSE_GRACE_POLLS         5u
#define TU_STATUS_POLLS              50u

static bool tpc_poison(u32 v)
{
	return (v & 0xffff0000u) == 0xbadf0000u;
}

static bool tpc_bad(u32 v)
{
	return v == ~0u || tpc_poison(v);
}

static bool tpc_gate_open(u32 v)
{
	return !tpc_poison(v) && (v & GU_PLM_HOST_WRITE);
}

static bool tpc_non_overridable(u32 off)
{
	return off == TU_FUSE_OPT_PRIVKEY_ACC_DIS ||
	       off == TU_FUSE_OPT_SFK_ACC_DIS;
}

static int tpc_die_geometry(u32 chip, unsigned int *gpcs, unsigned int *tpc_per_gpc)
{
	switch (chip) {
	case 0x162: /* TU102 */
		*gpcs = 6;
		*tpc_per_gpc = 6;
		return 0;
	case 0x164: /* TU104 */
		*gpcs = 6;
		*tpc_per_gpc = 4;
		return 0;
	case 0x166: /* TU106 */
		*gpcs = 3;
		*tpc_per_gpc = 6;
		return 0;
	default:
		return -EOPNOTSUPP;
	}
}

static int tpc_sense_row0(void __iomem *bar, u32 orig_dbg)
{
	unsigned int i;
	int ret = -ETIMEDOUT;

	if (readl(bar + TU_FUSE_WDATA) != 0)
		return -EIO;

	writel(orig_dbg | TU_FUSE_DEBUGCTRL_SENSE_ZERO, bar + TU_FUSE_DEBUGCTRL);
	(void)readl(bar + TU_FUSE_DEBUGCTRL);
	writel(TU_FUSE_CTRL_CMD_SENSE_CTRL, bar + TU_FUSE_CTRL);

	for (i = 0; i < TU_SENSE_POLLS; i++) {
		u32 ctrl = readl(bar + TU_FUSE_CTRL);

		if (tpc_bad(ctrl)) {
			ret = -EIO;
			break;
		}
		if (i >= TU_SENSE_GRACE_POLLS &&
		    (ctrl & TU_FUSE_CTRL_STATE_MASK) == TU_FUSE_CTRL_STATE_IDLE &&
		    (ctrl & TU_FUSE_CTRL_CMD_MASK) == 0) {
			ret = 0;
			break;
		}
		udelay(10);
	}

	writel(0, bar + TU_FUSE_CTRL);
	writel(orig_dbg, bar + TU_FUSE_DEBUGCTRL);
	(void)readl(bar + TU_FUSE_DEBUGCTRL);

	if (!ret && readl(bar + TU_FUSE_WDATA) != 0)
		ret = -EIO;
	return ret;
}

static void tpc_restore_targets(void __iomem *bar, const struct gu_fuse_layout *layout,
				unsigned int gpcs, const u32 *opt_before,
				const u32 *ctrl_before)
{
	unsigned int g;

	for (g = 0; g < gpcs; g++) {
		bool opt_diff = readl(bar + layout->tpc_disable[g]) != opt_before[g];
		bool ctrl_diff = readl(bar + TU_FUSE_CTRL_OPT_TPC(g)) != ctrl_before[g];

		if (opt_diff)
			writel(opt_before[g], bar + layout->tpc_disable[g]);
		if (opt_diff || ctrl_diff)
			writel(ctrl_before[g], bar + TU_FUSE_CTRL_OPT_TPC(g));
	}
}

int gu_tpc_unlock(struct device *dev, void __iomem *bar, resource_size_t bar_len,
		  const struct gu_card *card)
{
	const struct gu_fuse_layout *layout = card->family->fuse;
	unsigned int gpcs, tpc_per_gpc, g, i, before_tpcs = 0, after_tpcs = 0;
	unsigned int unlock_count = 0, restored = 0;
	u32 boot0, ctrl, orig_dbg, en_sw, wdata, stat_gpc, wmask;
	u32 dbg_plm, fs_plm, priv_sec, gsp_dbg, sec2_scp, gsp_scp;
	u32 opt_before[TU_MAX_GPCS], def_before[TU_MAX_GPCS], cp_before[TU_MAX_GPCS];
	u32 ctrl_before[TU_MAX_GPCS], status_before[TU_MAX_GPCS];
	u32 unlock_mask[TU_MAX_GPCS] = { };
	u32 want_opt[TU_MAX_GPCS], want_ctrl[TU_MAX_GPCS], expected_status[TU_MAX_GPCS];
	u32 *shadows = NULL;
	bool targets_written = false;
	int ret;

	if (!layout || !layout->tpc_disable || !layout->tpc_defect || !layout->tpc_disable_cp)
		return -EOPNOTSUPP;
	if (bar_len < GU_SEC2_SCP_CTL_STAT_OFFSET + 4u)
		return -ERANGE;

	boot0 = readl(bar + GU_PMC_BOOT_0_OFFSET);
	if (tpc_bad(boot0) || ((boot0 >> 20) & 0x1ffu) != card->chip)
		return -ENODEV;
	ret = tpc_die_geometry(card->chip, &gpcs, &tpc_per_gpc);
	if (ret)
		return ret;
	if (gpcs > TU_MAX_GPCS || gpcs > layout->gpcs)
		return -EINVAL;
	wmask = (1u << tpc_per_gpc) - 1u;

	dbg_plm = readl(bar + GU_TU102_DEBUGCTRL_PLM_OFFSET);
	fs_plm = readl(bar + GU_TU102_FLOORSWEEP_PLM_OFFSET);
	ctrl = readl(bar + TU_FUSE_CTRL);
	orig_dbg = readl(bar + TU_FUSE_DEBUGCTRL);
	en_sw = readl(bar + TU_FUSE_EN_SW_OVERRIDE);
	wdata = readl(bar + TU_FUSE_WDATA);
	stat_gpc = readl(bar + TU_FUSE_STATUS_OPT_GPC);

	if (!tpc_gate_open(dbg_plm) || !tpc_gate_open(fs_plm) ||
	    tpc_poison(ctrl) || (ctrl & TU_FUSE_CTRL_STATE_MASK) != TU_FUSE_CTRL_STATE_IDLE ||
	    (ctrl & TU_FUSE_CTRL_CMD_MASK) != 0 ||
	    tpc_poison(orig_dbg) || tpc_bad(en_sw) || tpc_bad(stat_gpc)) {
		dev_err(dev, "gpu_unlock: tpc: preflight failed (dbg_plm=%#x fs_plm=%#x ctrl=%#x dbg=%#x en_sw=%#x stat_gpc=%#x)\n",
			dbg_plm, fs_plm, ctrl, orig_dbg, en_sw, stat_gpc);
		return -EIO;
	}
	if (wdata != 0) {
		dev_err(dev, "gpu_unlock: tpc: refusing nonzero FUSE_WDATA=%#x\n", wdata);
		return -EIO;
	}

	for (g = 0; g < gpcs; g++) {
		u32 status_off, def_bits;

		opt_before[g] = readl(bar + layout->tpc_disable[g]);
		def_before[g] = readl(bar + layout->tpc_defect[g]);
		cp_before[g] = readl(bar + layout->tpc_disable_cp[g]);
		ctrl_before[g] = readl(bar + TU_FUSE_CTRL_OPT_TPC(g));
		status_before[g] = readl(bar + TU_FUSE_STATUS_OPT_TPC(g));
		if (tpc_bad(opt_before[g]) || tpc_bad(def_before[g]) ||
		    tpc_bad(cp_before[g]) || tpc_bad(ctrl_before[g]) ||
		    tpc_bad(status_before[g])) {
			dev_err(dev, "gpu_unlock: tpc: unreadable TPC registers on gpc %u\n", g);
			return -EIO;
		}
		if (stat_gpc & BIT(g)) {
			want_opt[g] = opt_before[g];
			want_ctrl[g] = ctrl_before[g];
			expected_status[g] = status_before[g] & wmask;
			continue;
		}
		status_off = status_before[g] & wmask;
		before_tpcs += tpc_per_gpc - hweight32(status_off);
		def_bits = (def_before[g] | cp_before[g]) & wmask;
		unlock_mask[g] = status_off & ~def_bits;
		unlock_count += hweight32(unlock_mask[g]);
		want_opt[g] = (opt_before[g] & ~wmask) | (opt_before[g] & wmask & ~unlock_mask[g]);
		want_ctrl[g] = (ctrl_before[g] & ~wmask) | (ctrl_before[g] & wmask & ~unlock_mask[g]);
		expected_status[g] = status_off & ~unlock_mask[g];
	}

	if (!unlock_count) {
		dev_info(dev, "gpu_unlock: tpc: no healthy disabled TPCs to unlock (active=%u/%u TPCs, %u SMs)\n",
			 before_tpcs, gpcs * tpc_per_gpc, before_tpcs * 2u);
		return 0;
	}

	shadows = kmalloc_array(TU_FUSE_SHADOW_COUNT, sizeof(*shadows), GFP_KERNEL);
	if (!shadows)
		return -ENOMEM;

	for (i = 0; i < TU_FUSE_SHADOW_COUNT; i++)
		shadows[i] = readl(bar + TU_FUSE_SHADOW_START + i * 4u);

	ret = tpc_sense_row0(bar, orig_dbg);
	if (ret) {
		dev_err(dev, "gpu_unlock: tpc: Row-0/1 fuse re-sense failed (%d)\n", ret);
		goto out;
	}

	writel(1u, bar + TU_FUSE_EN_SW_OVERRIDE);
	if (readl(bar + TU_FUSE_EN_SW_OVERRIDE) != 1u) {
		dev_err(dev, "gpu_unlock: tpc: EN_SW_OVERRIDE did not latch\n");
		ret = -EIO;
		goto out;
	}

	for (i = 0; i < TU_FUSE_SHADOW_COUNT; i++) {
		u32 off = TU_FUSE_SHADOW_START + i * 4u;
		u32 pre = shadows[i];
		u32 cur;

		if (tpc_non_overridable(off)) {
			cur = readl(bar + off);
			if (!tpc_poison(pre) && pre != ~0u && cur != 0 && cur != pre) {
				dev_err(dev, "gpu_unlock: tpc: unexpected non-overridable shadow %#x (%#x -> %#x)\n",
					off, pre, cur);
				ret = -EIO;
				goto out;
			}
			continue;
		}
		if (tpc_poison(pre) || pre == ~0u)
			continue;
		if (readl(bar + off) != pre) {
			writel(pre, bar + off);
			cur = readl(bar + off);
			if (cur != pre) {
				dev_err(dev, "gpu_unlock: tpc: shadow restore failed at %#x (want=%#x got=%#x)\n",
					off, pre, cur);
				ret = -EIO;
				goto out;
			}
			restored++;
		}
	}

	targets_written = true;
	for (g = 0; g < gpcs; g++) {
		if (!unlock_mask[g])
			continue;
		if (want_opt[g] != opt_before[g])
			writel(want_opt[g], bar + layout->tpc_disable[g]);
		/* Always write CTRL_OPT_TPC_GPC to commit the STATUS transition. */
		writel(want_ctrl[g], bar + TU_FUSE_CTRL_OPT_TPC(g));
	}

	for (g = 0; g < gpcs; g++) {
		if (!unlock_mask[g])
			continue;
		for (i = 0; i < TU_STATUS_POLLS; i++) {
			if ((readl(bar + TU_FUSE_STATUS_OPT_TPC(g)) & wmask) == expected_status[g])
				break;
			udelay(100);
		}
	}

	for (g = 0; g < gpcs; g++) {
		u32 opt_after = readl(bar + layout->tpc_disable[g]);
		u32 ctrl_after = readl(bar + TU_FUSE_CTRL_OPT_TPC(g));
		u32 stat_after = readl(bar + TU_FUSE_STATUS_OPT_TPC(g));

		if (opt_after != want_opt[g] || ctrl_after != want_ctrl[g] ||
		    (stat_after & wmask) != expected_status[g]) {
			dev_err(dev, "gpu_unlock: tpc: gpc %u readback mismatch (opt=%#x/%#x ctrl=%#x/%#x status=%#x/%#x)\n",
				g, opt_after, want_opt[g], ctrl_after, want_ctrl[g],
				stat_after & wmask, expected_status[g]);
			ret = -EIO;
			goto rollback;
		}
		if (!(stat_gpc & BIT(g)))
			after_tpcs += tpc_per_gpc - hweight32(stat_after & wmask);
	}

	wdata = readl(bar + TU_FUSE_WDATA);
	en_sw = readl(bar + TU_FUSE_EN_SW_OVERRIDE);
	priv_sec = readl(bar + TU_FUSE_OPT_PRIV_SEC_EN);
	gsp_dbg = readl(bar + TU_FUSE_OPT_GSP_DEBUG_DIS);
	sec2_scp = readl(bar + GU_SEC2_SCP_CTL_STAT_OFFSET);
	gsp_scp = readl(bar + GU_GSP_SCP_CTL_STAT_OFFSET);
	dbg_plm = readl(bar + GU_TU102_DEBUGCTRL_PLM_OFFSET);
	fs_plm = readl(bar + GU_TU102_FLOORSWEEP_PLM_OFFSET);

	if (wdata != 0 || en_sw != 1u || priv_sec != 1u || gsp_dbg != 1u ||
	    tpc_bad(sec2_scp) || tpc_bad(gsp_scp) ||
	    (sec2_scp & GU_SCP_CTL_STAT_DEBUG_MODE) ||
	    (gsp_scp & GU_SCP_CTL_STAT_DEBUG_MODE) ||
	    !tpc_gate_open(dbg_plm) || !tpc_gate_open(fs_plm)) {
		dev_err(dev, "gpu_unlock: tpc: safety verification failed (wdata=%#x en_sw=%#x priv_sec=%#x gsp_dbg=%#x sec2_scp=%#x gsp_scp=%#x)\n",
			wdata, en_sw, priv_sec, gsp_dbg, sec2_scp, gsp_scp);
		ret = -EIO;
		goto rollback;
	}

	dev_info(dev, "gpu_unlock: tpc: unlocked %u -> %u TPCs (%u -> %u SMs, shadows_restored=%u)\n",
		 before_tpcs, after_tpcs, before_tpcs * 2u, after_tpcs * 2u, restored);
	ret = 0;
	goto out;

rollback:
	if (targets_written)
		tpc_restore_targets(bar, layout, gpcs, opt_before, ctrl_before);
out:
	kfree(shadows);
	return ret;
}
