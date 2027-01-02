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
struct ccci_ringbuf { struct { u32 read, write, length; } tx_control; };
struct md_ccif_queue {
    int tx_lock, ccif_ch, index; u32 tx_epoch;
    bool notify_pending;
    struct ccci_ringbuf *ringbuf, *ringbuf_bak[1];
};
struct traffic { short seq_nums[2][8]; unsigned logic_ch_pkt_cnt[8]; };
struct md_ccif_ctrl {
    void *ccif_ap_base;
    struct { int md_gen; } plat_val;
    struct md_ccif_queue txq[16];
    struct traffic traffic_info;
};
static struct md_ccif_ctrl ctrl={regs,{6293}}, *ccci_ccif_ctrl=&ctrl;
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
"""
code += src[src.index("static int md_ccif_send("):src.index("static const u8 boot_queues")]
code += r"""
enum { INVALID, GATED, BOOT_WAITING_FOR_HS2, READY, EXCEPTION, RESET, WAITING_TO_STOP };
enum { OUT, CCCI_MD_LOG_TX, CCCI_UART1_TX, CCCI_FS_TX, CCCI_RPC_TX };
#define QUEUE_NUM 16
#define CCCI_ERR_INVALID_QUEUE_INDEX 1001
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define unlikely(v) (v)
#define CCCI_ERROR_LOG(...) ((void)0)
#define pr_warn_ratelimited(...) ((void)0)
#define spin_lock_irqsave(l,f) do { assert(!locked); locked=1; (f)=0; } while (0)
#define spin_unlock_irqrestore(l,f) do { assert(locked && !(f)); locked=0; } while (0)
#define in_atomic() atomic_ctx
#define irqs_disabled() 0
#define msecs_to_jiffies(ms) (ms)
#define time_after_eq(a,b) ((long)((a)-(b)) >= 0)
struct ccci_header { unsigned channel, seq_num; };
struct sk_buff { void *data; unsigned len; };
struct ccci_per_md { int data_usb_bypass; } md;

static unsigned long jiffies;
static int locked, atomic_ctx, room, sleeps, fault, freed, result, state;
#define ccci_get_per_md_data() (&md)
#define ccci_fsm_get_md_state() state
#define fire_request_begin(s,q) 1
#define fire_request_end(id,seq,r) do { assert((id)==1); result=(r); } while (0)
#define ccci_ringbuf_writeable(rb,n) room
#define ccci_ringbuf_write(rb,d,n) (fault==1 ? -1 : (int)(n))
#define ccci_md_inc_tx_seq_num(t,h) ((h)->seq_num=(t)->seq_nums[OUT][(h)->channel]++)
#define ccci_channel_update_packet_counter(cnt,h) ((cnt)[(h)->channel]++)
#define ccif_note_boot_packet(...) ((void)0)
#define ccci_md_add_log_history(...) ((void)0)
#define ccci_free_skb(s) (++freed)
static void usleep_range(int min, int max) {
    assert(!locked && !atomic_ctx && ++sleeps <= 31);
    jiffies+=1000;
    if (fault==2) ctrl.txq[4].tx_epoch++;
    if (fault==2 || fault==3) room=1;
}
"""
code += src[src.index("#define CCIF_TX_TIMEOUT_MS"):src.index("static int md_ccif_stop_queue(")]
code += r"""
static void test_tx(void) {
    struct ccci_header hdr={CCCI_FS_TX};
    struct sk_buff skb={&hdr, 3476};
    struct ccci_ringbuf rb={{0, 0, 20480}};
    struct md_ccif_queue *q=&ctrl.txq[4];
    q->ccif_ch=4;
    q->ringbuf=&rb;
    writes=0;
    state=BOOT_WAITING_FOR_HS2;
    assert(md_ccif_op_send_skb(0,-1,&skb,1,1)==-CCCI_ERR_INVALID_QUEUE_INDEX);
    assert(md_ccif_op_send_skb(0,8,&skb,1,1)==-CCCI_ERR_INVALID_QUEUE_INDEX);
    assert(md_ccif_op_send_skb(0,4,&skb,1,0)==-EBUSY);
    atomic_ctx=1;
    assert(md_ccif_op_send_skb(0,4,&skb,1,1)==-EBUSY);
    atomic_ctx=0;
    state=WAITING_TO_STOP;
    assert(md_ccif_op_send_skb(0,4,&skb,1,1)==-ETXTBSY);
    assert(!sleeps && !locked);
    state=BOOT_WAITING_FOR_HS2;
    assert(md_ccif_op_send_skb(0,4,&skb,1,1)==-ETIMEDOUT);
    assert(result==-ETIMEDOUT && sleeps==30 && !locked);
    sleeps=0;
    fault=2;
    assert(md_ccif_op_send_skb(0,4,&skb,1,1)==-ENODEV);
    assert(sleeps==1 && !locked);
    fault=1;
    assert(md_ccif_op_send_skb(0,4,&skb,1,1)==-EIO);
    assert(!freed && !writes && !ctrl.traffic_info.seq_nums[OUT][CCCI_FS_TX]);
    fault=3;
    room=0;
    assert(!md_ccif_op_send_skb(0,4,&skb,1,1));
    assert(result==3476 && sleeps==2 && !locked && freed==1 && writes==2);
    assert(ctrl.traffic_info.seq_nums[OUT][CCCI_FS_TX]==1);
    assert(ctrl.traffic_info.logic_ch_pkt_cnt[CCCI_FS_TX]==1);
}
"""
code += r"""
int main(void) {
    struct ccci_ringbuf rb={{0, 40, 128}}, other={{0, 80, 128}};
    struct md_ccif_queue q={.ccif_ch=4,.ringbuf=&rb,.ringbuf_bak={&rb}};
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
    test_tx();
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp) / "ccif")
    subprocess.run(["cc", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS: CCIF gated, busy, exception ring, drained, one retry, timeout, reset, write failure, recovery")
