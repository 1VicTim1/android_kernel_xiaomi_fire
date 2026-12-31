#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Run the Fire charge worker policy and SYV690 transitions with fake MMIO."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1] / "drivers/mtk-vendor/fire"
src = (root / "fire_charger.c").read_text()
hdr = (root / "fire_charger.h").read_text()
code = r"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define HZ 100
#define BIT(n) (1U<<(n))
#define GENMASK(h,l) ((~0U>>(31-(h))) & (~0U<<(l)))
#define FIELD_PREP(m,x) ((m)&(x))
#define FIELD_GET(m,x) ((m)&(x))
#define max(x,y) ((x)>(y)?(x):(y))
#define min(x,y) ((x)<(y)?(x):(y))
#define clamp(x,a,b) ((x)<(a)?(a):((x)>(b)?(b):(x)))
#define time_before(a,b) ((long)((a)-(b))<0)
#define time_after_eq(a,b) (!time_before(a,b))
#define pr_info(...) ((void)0)
#define usleep_range(a,b) ((void)0)
static unsigned long jiffies;
static unsigned regs[32], routed, busy, fail;
static struct {
    bool routed, hv_tried, hv_active, bc12_available, ac_valid, paused;
    struct { int input_limit_ma; } st;
    unsigned long ramp_after;
    unsigned long hv_after, hv_until;
    int cb1, cb2, usb_ma, ac_ma, ac_ichg, usb_ichg;
} fire_chg = {.bc12_available=true, .ac_valid=true, .cb1=1, .cb2=2,
              .usb_ma=1500, .ac_ma=2000, .ac_ichg=2300, .usb_ichg=1550};
static int mt6768_musb_route_bc12(int a,int b) {
    if (busy) return -EISCONN;
    assert(!routed);
    routed=a|b;
    return 0;
}
static void gpio_set_value(int pin, int value) {
    assert(!value);
    routed &= ~pin;
}
#define regmap_read(map,r,p) (*(p)=regs[r],0)
#define regmap_update_bits(map,r,m,v) (fail==(r)+1 ? -EIO : (regs[r]=(regs[r]&~(m))|((v)&(m)),0))
#define regmap_read_poll_timeout(map,r,x,cond,d,t) ((x)=0,(cond)?0:-ETIMEDOUT)
"""
code += hdr[hdr.index('struct fire_charger_state'):hdr.index('#if IS_ENABLED')]
code += (root / "fire_charge_policy.h").read_text()
code += src[src.index('#define REG00'):src.index('#define FIRE_CHG_POLL')]
code += src[src.index('static int fire_set_input_limit'):src.index('/* Only the PN 1')]
code += src[src.index('static int fire_hv_release'):src.index('static void fire_fallback')]
code += r"""
static struct fire_charger_state dcp = {
    .online=true, .vbus_type=3, .vbus_mv=5000, .vbat_mv=3700, .chrg_stat=2
};
static void apply(struct fire_charger_state *s,enum fire_zone z, bool attach) {
    s->hvdcp=false;
    for (int i=0;i<7;i++) {
        assert(!fire_apply_budget(s,true,z,attach && !i,0));
        fire_chg.st.input_limit_ma=s->input_limit_ma;
        if (!attach) fire_chg.ramp_after=jiffies;
    }
    assert(s->input_limit_ma<=2000 && s->charge_limit_ma<=2300);
}
int main(void) {
    struct fire_charger_state s=dcp;
    assert(fire_zone_next(FIRE_NORMAL,450,true)==FIRE_HOT);
    assert(fire_zone_next(FIRE_HOT,440,true)==FIRE_HOT);
    assert(fire_zone_next(FIRE_HOT,430,true)==FIRE_WARM);
    assert(fire_zone_next(FIRE_WARM,400,true)==FIRE_NORMAL);
    assert(fire_zone_next(FIRE_NORMAL,0,true)==FIRE_COLD);
    assert(fire_zone_next(FIRE_COLD,50,true)==FIRE_COLD);
    assert(fire_zone_next(FIRE_NORMAL,310,false)==FIRE_NO_TEMP);
    apply(&s,FIRE_NORMAL,true);
    assert(!routed && s.input_limit_ma==750);
    assert(fire_ramp_ma(2000,1500,128,true)==1300);
    assert(fire_ramp_ma(2000,1500,64,true)==1750);
    assert(fire_ramp_ma(2000,1500,-1,true)==500);
    assert(fire_ramp_ma(1000,2000,0,false)==1000);
    assert(fire_ramp_ma(2000,1500,0,false)==1500);
    jiffies+=3*HZ;
    busy=1; apply(&s,FIRE_NORMAL,false); assert(!routed);
    busy=0; apply(&s,FIRE_NORMAL,false);
    assert(routed==3 && (regs[2]&8) && !s.hvdcp && s.input_limit_ma==500);
    s.vbus_type=4;
    apply(&s,FIRE_NORMAL,false); assert(!s.hvdcp);
    s.vbus_mv=9000;
    apply(&s,FIRE_NORMAL,false);
    assert(s.hvdcp && s.input_limit_ma==2000 && s.charge_limit_ma==2240 && regs[13]==0xb4);
    apply(&s,FIRE_HOT,false);
    assert(!routed && !(regs[2]&8) && !(regs[3]&16) && regs[13]==0x94);
    s=dcp; apply(&s,FIRE_NORMAL,true);
    jiffies+=3*HZ; apply(&s,FIRE_NORMAL,false); assert(routed);
    jiffies+=5*HZ; apply(&s,FIRE_NORMAL,false); assert(!routed);
    jiffies+=5*HZ; apply(&s,FIRE_NORMAL,false); assert(!routed);
    s=dcp; apply(&s,FIRE_NORMAL,true);
    jiffies+=3*HZ; apply(&s,FIRE_NORMAL,false); assert(routed);
    s.online=false; apply(&s,FIRE_NORMAL,true); assert(!routed);
    s=dcp; s.pd=true; s.contract_mv=9000; s.contract_ma=2000;
    apply(&s,FIRE_NORMAL,true); assert(s.input_limit_ma==500);
    s.vbus_mv=9000; apply(&s,FIRE_NORMAL,false);
    assert(!routed && s.input_limit_ma==2000 && regs[13]==0xb4);
    s.contract_ma=1250; apply(&s,FIRE_NORMAL,false); assert(s.input_limit_ma==1250);
    s.vbus_mv=10000; apply(&s,FIRE_NORMAL,false); assert(!(regs[3]&16));
    s=dcp; s.vbus_type=5; jiffies+=6*HZ;
    apply(&s,FIRE_NORMAL,false); assert(!routed && s.input_limit_ma==500);
    s.typec_rp=true; s.contract_ma=3000;
    apply(&s,FIRE_NORMAL,false); assert(s.input_limit_ma==2000 && !routed);
    apply(&s,FIRE_NO_TEMP,false); assert(!(regs[3]&16));
    s=dcp; apply(&s,FIRE_NORMAL,true); jiffies+=4*HZ;
    fail=3; assert(fire_apply_budget(&s,true,FIRE_NORMAL,false,0)==-EIO);
    assert(!routed);
    for (int type=0;type<=7;type++)
    for (int t=-100;t<=600;t+=5)
    for (int v=4000;v<=10500;v+=100) {
        s=dcp; s.vbus_type=type; s.vbus_mv=v;
        bool fast=fire_fast_ok(&s,fire_zone_next(FIRE_NORMAL,t,true),true);
        int ma=fire_input_ma(&s,true,fast,false,1500,2000);
        if (!fast || type<2 || type>4 || v<4500 || v>5500) assert(ma<=500);
        assert(fire_input_ma(&s,false,fast,false,1500,2000)<=500);
        assert(fire_input_ma(&s,true,fast,true,1500,2000)<=500);
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp) / "charge")
    subprocess.run(["cc", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS: fixed PD budgets, HVDCP state, unplug, timeout, faults and thermal limits")
