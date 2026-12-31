#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Exercise the actual CCIF doorbell and HS2 retry with simulated MMIO."""
from pathlib import Path
import subprocess
import tempfile

src = (Path(__file__).resolve().parents[1] /
       "drivers/mtk-vendor/drivers/misc/mediatek/eccci/hif/ccci_hif_ccif.c").read_text()
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
typedef uint32_t u32;
#define __iomem
#define BIT(i) (1U << (i))
#define guard(t) (void)
#define READ_ONCE(v) (v)
#define CCCI_NORMAL_LOG(...) ((void)0)
#define mb() ((void)0)
#define APCCIF_BUSY 4
#define APCCIF_TCHNUM 12
#define RB_NORMAL 0
#define H2D_SRAM 15
static unsigned char regs[16];
static struct { void *ccif_ap_base; } ctrl={regs}, *ccci_ccif_ctrl=&ctrl;
static int devapc_flag_lock, devapc_check_flag;
static unsigned busy, writes;
static u32 ioread32(void *addr) {
    assert(devapc_check_flag && addr==regs+APCCIF_BUSY);
    return busy;
}
static void writel(u32 value, void *addr) {
    assert(devapc_check_flag);
    if (writes++ == 0) {
        assert(addr==regs+APCCIF_BUSY && value==BIT(4));
    } else {
        assert(writes==2 && addr==regs+APCCIF_TCHNUM && value==4);
    }
}
struct ccci_ringbuf { struct { u32 read, write, length; } tx_control; };
struct md_ccif_queue {
    int tx_lock, ccif_ch;
    bool notify_pending;
    struct ccci_ringbuf *ringbuf, *ringbuf_bak[1];
};
"""
code += src[src.index("static int md_ccif_send("):src.index("static const u8 boot_queues")]
code += r"""
int main(void) {
    struct ccci_ringbuf rb={{0, 40, 128}}, other={{0, 80, 128}};
    struct md_ccif_queue q={0,4,false,&rb,{&rb}};
    assert(md_ccif_send(4,&q.notify_pending)==-EAGAIN);
    assert(q.notify_pending && !writes);
    devapc_check_flag=1;
    busy=BIT(4)|BIT(H2D_SRAM);
    assert(md_ccif_send(H2D_SRAM, NULL)==-EBUSY);
    ccif_retry_boot_tx(&q);
    assert(q.notify_pending && !writes);
    busy=0;
    q.ringbuf=&other;
    ccif_retry_boot_tx(&q);
    assert(q.notify_pending && !writes);
    q.ringbuf=&rb;
    rb.tx_control.read=40;
    ccif_retry_boot_tx(&q);
    assert(!q.notify_pending && !writes);
    rb.tx_control.read=0;
    busy=BIT(4);
    assert(!md_ccif_send(4,&q.notify_pending));
    assert(q.notify_pending && !writes);
    busy=0;
    ccif_retry_boot_tx(&q);
    ccif_retry_boot_tx(&q);
    assert(!q.notify_pending && writes==2 && rb.tx_control.write==40);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp) / "ccif")
    subprocess.run(["cc", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS: CCIF gated, busy, exception ring, drained, one retry, no packet replay")
