// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2019 MediaTek Inc.
 * Standalone MT6768 platform power/clock bringup for mali-r25p0.
 */

#include <linux/clk.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/device.h>
#include <linux/mutex.h>
#include <linux/regulator/consumer.h>
#include <mali_kbase.h>
#include <mali_kbase_defs.h>
#include <mali_kbase_config.h>
#include "mali_kbase_cpu_mt6893.h"
#include "mali_kbase_config_platform.h"
#include "platform/mtk_platform_common.h"
#include "mtk_gpufreq.h"
#include "ged_dvfs.h"

#define MALI_TAG "[GPU/MALI]"
#define mali_pr_info(fmt, args...) pr_info(MALI_TAG "[INFO]" fmt, ##args)

DEFINE_MUTEX(g_mfg_lock);
static DEFINE_MUTEX(g_flag_lock);
static int g_vgpu_power_on_flag;
static int g_is_suspend;

static const char * const mfg_clk_names[] = {
	"mtcmos_mfg_async",
	"mtcmos_mfg",
	"mtcmos_mfg_core0",
	"mtcmos_mfg_core1",
	"clk_mux",
	"subsys_mfg_cg",
};
static struct clk *mfg_clks[ARRAY_SIZE(mfg_clk_names)];
static struct clk *clk_main_parent;
static struct clk *clk_sub_parent;
static void __iomem *g_mfg_base;
static struct regulator *reg_vgpu;
static struct regulator *reg_vsram_gpu;

int mtk_get_vgpu_power_on_flag(void)
{
	int val;

	mutex_lock(&g_flag_lock);
	val = g_vgpu_power_on_flag;
	mutex_unlock(&g_flag_lock);
	return val;
}

int mtk_set_vgpu_power_on_flag(int power_on_id)
{
	mutex_lock(&g_flag_lock);
	g_vgpu_power_on_flag = power_on_id;
	mutex_unlock(&g_flag_lock);
	return 0;
}

void mtk_kbase_gpu_memory_debug_init(void) {}
void mtk_kbase_gpu_memory_debug_remove(void) {}
void proc_mali_register(void) {}
void mtk_kbase_reset_gpu_meminfo(void) {}
void mtk_kbase_set_gpu_meminfo(ssize_t index, int pid, int used_pages) {}
unsigned int g_mtk_gpu_total_memory_usage_in_pages_proc;
int mtk_common_init(struct kbase_device *kbdev) { return 0; }
void mtk_common_deinit(struct kbase_device *kbdev) {}
int mtk_kbase_gpu_debug_log(void) { return 0; }
int mtk_set_mt_gpufreq_target(int freq_id) { return 0; }
bool mtk_get_gpu_loading(unsigned int *pLoading) { if (pLoading) *pLoading = 0; return true; }
void mtk_GPU_STALL_RAW(unsigned int *diff, int size) {}
void (*ged_dvfs_cal_gpu_utilization_fp)(unsigned int *pui32Loading,
	unsigned int *pui32Block, unsigned int *pui32Idle);
void (*ged_dvfs_gpu_freq_commit_fp)(unsigned long ui32NewFreqID,
	GED_DVFS_COMMIT_TYPE eCommitType, int *pbCommited);
void gpufreq_dump_infra_status(void) {}
unsigned int gpufreq_get_cur_freq(enum gpufreq_target target) { return 500000; }
unsigned int gpufreq_get_cur_volt(enum gpufreq_target target) { return 80000; }
unsigned int gpufreq_get_shader_present(void) { return 0; }

static int pm_callback_power_on_nolock(struct kbase_device *kbdev)
{
	int i, ret;

	if (mtk_get_vgpu_power_on_flag() == MTK_VGPU_POWER_ON)
		return 0;
	if (g_is_suspend == 1)
		return 0;

	if (!IS_ERR_OR_NULL(reg_vsram_gpu)) {
		regulator_set_voltage(reg_vsram_gpu, 850000, 1050000);
		ret = regulator_enable(reg_vsram_gpu);
		mali_pr_info("vsram_gpu enable ret=%d\n", ret);
	}
	if (!IS_ERR_OR_NULL(reg_vgpu)) {
		regulator_set_voltage(reg_vgpu, 750000, 950000);
		ret = regulator_enable(reg_vgpu);
		mali_pr_info("vgpu enable ret=%d\n", ret);
	}

	for (i = 0; i < 5; i++) {
		if (!IS_ERR_OR_NULL(mfg_clks[i])) {
			ret = clk_prepare_enable(mfg_clks[i]);
			mali_pr_info("clk(%s) enable ret=%d\n", mfg_clk_names[i], ret);
		}
	}
	/* Switch clk_mux (index 4) to clk_sub_parent (SYSPLL_D3, 364MHz) before CG */
	if (!IS_ERR_OR_NULL(clk_sub_parent)) {
		ret = clk_prepare_enable(clk_sub_parent);
		if (ret)
			mali_pr_info("clk_sub_parent enable ret=%d\n", ret);
	}
	if (!IS_ERR_OR_NULL(mfg_clks[4]) && !IS_ERR_OR_NULL(clk_sub_parent)) {
		ret = clk_set_parent(mfg_clks[4], clk_sub_parent);
		if (ret)
			mali_pr_info("clk_set_parent(sub) ret=%d\n", ret);
	}
	if (!IS_ERR_OR_NULL(mfg_clks[5])) {
		ret = clk_prepare_enable(mfg_clks[5]);
		mali_pr_info("clk(%s) enable ret=%d\n", mfg_clk_names[5], ret);
	}
	/* MT6768 external CG / MFG async bridge + TIMESTAMP control (0x13000000) */
	if (g_mfg_base) {
		u32 val = readl(g_mfg_base + 0xb0);
		val &= ~((1U << 8) | (1U << 10));
		writel(val, g_mfg_base + 0xb0);
		writel(readl(g_mfg_base + 0x20) | (0xFU << 22), g_mfg_base + 0x20);
		writel(readl(g_mfg_base + 0x24) | 1U, g_mfg_base + 0x24);
		writel(0x00000003, g_mfg_base + 0x130);
	}
	mtk_set_vgpu_power_on_flag(MTK_VGPU_POWER_ON);
	return 1;
}

static void pm_callback_power_off_nolock(struct kbase_device *kbdev)
{
	int i;

	if (mtk_get_vgpu_power_on_flag() == MTK_VGPU_POWER_OFF)
		return;

	mtk_set_vgpu_power_on_flag(MTK_VGPU_POWER_OFF);
	for (i = ARRAY_SIZE(mfg_clks) - 1; i >= 0; i--) {
		if (!IS_ERR_OR_NULL(mfg_clks[i]))
			clk_disable_unprepare(mfg_clks[i]);
	}
	if (!IS_ERR_OR_NULL(clk_sub_parent))
		clk_disable_unprepare(clk_sub_parent);
	if (!IS_ERR_OR_NULL(reg_vgpu))
		regulator_disable(reg_vgpu);
	if (!IS_ERR_OR_NULL(reg_vsram_gpu))
		regulator_disable(reg_vsram_gpu);
}

static int pm_callback_power_on(struct kbase_device *kbdev)
{
	int ret;

	mutex_lock(&g_mfg_lock);
	ret = pm_callback_power_on_nolock(kbdev);
	mutex_unlock(&g_mfg_lock);
	return ret;
}

static void pm_callback_power_off(struct kbase_device *kbdev)
{
	mutex_lock(&g_mfg_lock);
	pm_callback_power_off_nolock(kbdev);
	mutex_unlock(&g_mfg_lock);
}

static void pm_callback_power_suspend(struct kbase_device *kbdev)
{
	mutex_lock(&g_mfg_lock);
	if (mtk_get_vgpu_power_on_flag() == MTK_VGPU_POWER_ON)
		pm_callback_power_off_nolock(kbdev);
	g_is_suspend = 1;
	mutex_unlock(&g_mfg_lock);
}

static void pm_callback_power_resume(struct kbase_device *kbdev)
{
	mutex_lock(&g_mfg_lock);
	g_is_suspend = 0;
	mutex_unlock(&g_mfg_lock);
}

struct kbase_pm_callback_conf pm_callbacks = {
	.power_on_callback = pm_callback_power_on,
	.power_off_callback = pm_callback_power_off,
	.power_suspend_callback = pm_callback_power_suspend,
	.power_resume_callback = pm_callback_power_resume,
};

static struct kbase_platform_config versatile_platform_config = {
};

struct kbase_platform_config *kbase_get_platform_config(void)
{
	return &versatile_platform_config;
}

int kbase_platform_early_init(void)
{
	return 0;
}

int mtk_platform_init(struct kbase_device *kbdev)
{
	struct device_node *np;
	int i;

	if (!kbdev)
		return -1;

	reg_vsram_gpu = devm_regulator_get_optional(kbdev->dev, "vsram_gpu");
	if (IS_ERR(reg_vsram_gpu))
		mali_pr_info("reg_vsram_gpu err=%ld\n", PTR_ERR(reg_vsram_gpu));
	reg_vgpu = devm_regulator_get_optional(kbdev->dev, "vgpu");
	if (IS_ERR(reg_vgpu))
		mali_pr_info("reg_vgpu err=%ld\n", PTR_ERR(reg_vgpu));

	np = of_find_compatible_node(NULL, NULL, "mediatek,gpufreq");
	if (np) {
		for (i = 0; i < ARRAY_SIZE(mfg_clk_names); i++) {
			mfg_clks[i] = of_clk_get_by_name(np, mfg_clk_names[i]);
			if (IS_ERR(mfg_clks[i]))
				mali_pr_info("of_clk_get_by_name(%s) err=%ld\n",
					     mfg_clk_names[i], PTR_ERR(mfg_clks[i]));
		}
		clk_main_parent = of_clk_get_by_name(np, "clk_main_parent");
		if (IS_ERR(clk_main_parent))
			mali_pr_info("of_clk_get_by_name(clk_main_parent) err=%ld\n",
				     PTR_ERR(clk_main_parent));
		clk_sub_parent = of_clk_get_by_name(np, "clk_sub_parent");
		if (IS_ERR(clk_sub_parent))
			mali_pr_info("of_clk_get_by_name(clk_sub_parent) err=%ld\n",
				     PTR_ERR(clk_sub_parent));
		of_node_put(np);
	} else {
		mali_pr_info("mediatek,gpufreq node not found\n");
	}
	g_mfg_base = ioremap(0x13000000, 0x1000);
	if (!g_mfg_base)
		mali_pr_info("ioremap(0x13000000) failed\n");

	g_is_suspend = -1;
	mali_pr_info("@%s: standalone mt6768 init done\n", __func__);
	return 0;
}
