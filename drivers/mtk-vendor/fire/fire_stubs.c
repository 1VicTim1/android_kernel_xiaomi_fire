#include <linux/stacktrace.h>
// SPDX-License-Identifier: GPL-2.0
/*
 * Xiaomi fire: stand-ins for vendor providers mediatek_v2 links against
 * but MT6768 does not use for display: MML (newer SoCs' media path),
 * the frequency meter, DRAMC info, MMDVFS debug, and the SMI and IOMMU
 * debug helpers (smi-dbg, iommu_debug), the GIC IRQ dump and the SLC
 * group id of dma-bufs (MT6768 has no system level cache).
 */

#include <linux/dma-buf.h>
#include <linux/errno.h>
#include <linux/platform_device.h>
#include <linux/seq_file.h>

#include "mtk-mml-drm-adaptor.h"
#include "clk-fmeter.h"
#include "clkchk.h"
#include "clkbuf-ctrl.h"
#include "mtk-mmdvfs-debug.h"
#include <soc/mediatek/dramc.h>
#include <soc/mediatek/smi.h>
#include "iommu_debug.h"

struct mml_drm_ctx *mml_drm_get_context(struct platform_device *pdev,
					struct mml_drm_param *disp)
{
	return ERR_PTR(-ENODEV);
}

void mml_drm_put_context(struct mml_drm_ctx *dctx) { }
bool mml_drm_ctx_idle(struct mml_drm_ctx *dctx) { return true; }
void mml_drm_kick_done(struct mml_drm_ctx *dctx) { }

int mml_drm_get_hw_caps(u32 *mode_caps, u32 *pq_caps)
{
	*mode_caps = 0;
	*pq_caps = 0;
	return 0;
}

enum mml_mode mml_drm_query_cap(struct mml_drm_ctx *dctx,
				struct mml_frame_info *info)
{
	return MML_MODE_NOT_SUPPORT;
}

bool mml_drm_query_hw_support(const struct mml_frame_info *info)
{
	return false;
}

int mml_drm_query_multi_layer(struct mml_drm_ctx *dctx,
			      struct mml_frame_info *infos, u32 cnt,
			      u32 duration_us)
{
	return -ENODEV;
}

s32 mml_drm_racing_config_sync(struct mml_drm_ctx *dctx, struct cmdq_pkt *pkt)
{
	return -ENODEV;
}

s32 mml_drm_racing_stop_sync(struct mml_drm_ctx *dctx, struct cmdq_pkt *pkt)
{
	return -ENODEV;
}

void mml_drm_set_panel_pixel(struct mml_drm_ctx *dctx, u32 panel_width,
			     u32 panel_height) { }
void mml_drm_split_info(struct mml_submit *submit,
			struct mml_submit *submit_pq) { }

s32 mml_drm_stop(struct mml_drm_ctx *dctx, struct mml_submit *submit,
		 bool force)
{
	return -ENODEV;
}

s32 mml_drm_submit(struct mml_drm_ctx *dctx, struct mml_submit *submit,
		   void *cb_param)
{
	return -ENODEV;
}

void mml_drm_submit_timeout(void) { }

struct platform_device *mml_get_plat_device(struct platform_device *pdev)
{
	return NULL;
}

unsigned int mt_get_fmeter_freq(unsigned int id, enum FMETER_TYPE type)
{
	return 0;
}

unsigned int mtk_dramc_get_ddr_type(void)
{
	return 0;
}

void mmdvfs_debug_status_dump(struct seq_file *file) { }

void mtk_smi_dbg_dump_for_disp(void) { }

s32 mtk_smi_dbg_hang_detect(char *user)
{
	return 0;
}

int mtk_smi_dbg_register_notifier(struct notifier_block *nb)
{
	return 0;
}

int mtk_iommu_register_fault_callback(int port, mtk_iommu_fault_callback_t fn,
				      void *cb_data, bool is_vpu)
{
	return 0;
}

void mt_irq_dump_status(unsigned int irq) { }

int dma_buf_get_gid(struct dma_buf *dmabuf)
{
	return -EOPNOTSUPP;
}

void clkchk_external_dump(void) { }

/*
 * MT6382 bridge XO: LK leaves it enabled for the boot logo. Without the
 * clkbuf driver keep it as is (on) instead of toggling it.
 */
int clkbuf_xo_ctrl(char *cmd, int xo_id, u32 input)
{
	return 0;
}

/* GPU: frequency meter readback, only used for debug output */
unsigned int mt_get_abist_freq(unsigned int id)
{
	return 0;
}

/* GPU: dma-buf names for the MTK heaps' debug, not ported */
long mtk_dma_buf_set_name(struct dma_buf *dmabuf, const char *buf)
{
	return 0;
}

/* GPU: bandwidth QoS hint (gpu_bm/mtk_gpu_qos), not ported */
void MTKGPUQoS_mode_ratio(int mode) { }

void mdss_prim_panel_fb_unblank(int timeout) { }

#include <linux/spi/spi.h>
void mt_spi_enable_master_clk(struct spi_device *spidev) { }
void mt_spi_disable_master_clk(struct spi_device *spidev) { }

#include <linux/panic_notifier.h>
#include <linux/kmsg_dump.h>
#include <linux/font.h>
#include <linux/io.h>
#include <linux/delay.h>

static void __iomem *panic_fb;

static void panic_draw_char(int cx, int cy, char c)
{
	const struct font_desc *f = find_font("VGA8x16");
	const u8 *g;
	int x, y;
	u32 *fb = (u32 __force *)panic_fb;
	if (!f || !fb || (unsigned char)c >= 128)
		return;
	g = (const u8 *)f->data + (unsigned char)c * 16;
	for (y = 0; y < 16; y++) {
		u8 row = g[y];
		int py = cy * 18 + y + 40;
		if (py >= 2440) break;
		for (x = 0; x < 8; x++) {
			int px = cx * 9 + x + 20;
			if (px >= 1060) break;
			fb[py * 1088 + px] = (row & (0x80 >> x)) ? 0xffffffffU : 0xffaa0000U;
		}
	}
}

static int fire_panic_fb_dump(struct notifier_block *nb, unsigned long action, void *data)
{
	unsigned long entries[20];
	unsigned int nr, n;
	char line[128];
	int i, k, cy = 0;

	if (!panic_fb)
		return NOTIFY_DONE;
	for (i = 0; i < 1088 * 2460; i++)
		((u32 __force *)panic_fb)[i] = 0xffaa0000U;

	snprintf(line, sizeof(line), "PANIC: %s", data ? (const char *)data : "(null)");
	for (k = 0; line[k] && k < 85; k++)
		panic_draw_char(k, cy, line[k]);
	cy += 2;

	nr = stack_trace_save(entries, ARRAY_SIZE(entries), 0);
	for (n = 0; n < nr && cy < 60; n++) {
		snprintf(line, sizeof(line), "#%02u %pS", n, (void *)entries[n]);
		for (k = 0; line[k] && k < 85; k++)
			panic_draw_char(k, cy, line[k]);
		cy += 2;
	}
	mdelay(15000);
	return NOTIFY_DONE;
}

static struct notifier_block fire_panic_nb = {
	.notifier_call = fire_panic_fb_dump,
	.priority = INT_MAX,
};

static int __init fire_panic_fb_init(void)
{
	panic_fb = ioremap_wc(0x7b830000, 1088 * 2460 * 4);
	atomic_notifier_chain_register(&panic_notifier_list, &fire_panic_nb);
	return 0;
}
early_initcall(fire_panic_fb_init);
