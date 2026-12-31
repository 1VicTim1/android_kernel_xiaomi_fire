#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Run the Fire BC1.2 policy and routing functions with mock GPIO and I2C."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
src = (root / "drivers/mtk-vendor/fire/fire_charger.c").read_text()
usb = (root / "drivers/usb/musb/mediatek.c").read_text()
code = r"""
#include <stdbool.h>
#include <errno.h>
#include <assert.h>
#include <stddef.h>
#define guard(t) (void)
static int mt6768_port_lock;
#define MUSB_PERIPHERAL 2
#define USB_SPEED_UNKNOWN 0
#define BIT(n) (1U<<(n))
#define usleep_range(a,b) ((void)0)
static struct { int lock, port_mode, is_host; struct { int speed; } g; } port, *mt6768_port;
static struct { unsigned cb1, cb2; } fire_chg = {1,2};
struct fire_charger_state { int online, faults, vbus_mv, vbus_type; bool typec_rp; };
static unsigned lines, calls, fail;
#define REG02 2
#define REG0B 11
#define REG0B_PG_STAT 4
#define REG0B_VBUS_STAT 224
#define FIELD_GET(m,v) (((v)&(m))>>5)
static unsigned result = 4 | (3<<5);
static void gpio_set_value(unsigned pin, int on) {
    if (on) lines |= pin; else lines &= ~pin;
}
static int start(unsigned mask, unsigned val) {
    assert(lines==3 && mask==14 && val==2);
    calls++;
    return fail==1 ? -EIO : 0;
}
#define regmap_update_bits(m,r,mask,v) start(mask,v)
#define regmap_read_poll_timeout(m,r,reg,cond,d,t) ((reg)=(r)==REG02 ? 0 : result, assert(lines==3), !(cond) || fail==2 ? -ETIMEDOUT : 0)
"""
code += src[src.index("#define  REG02_HVDCP_EN"):src.index("#define REG03")]
code += usb[usb.index("int mt6768_musb_route_bc12"):usb.index("static void mt6768_set_port")]
code += src[src.index("static bool fire_5v_input"):src.index("static void fire_chg_update")]
code += r"""
int main(void) {
    struct fire_charger_state st = {1,0,5000,5};
    for (int type=0; type<8; ++type) {
        st.vbus_type=type;
        assert(fire_bc12_candidate(&st)==(type==0 || type==5 || type==6));
        assert(fire_extra_current(&st,true)==(type==4));
        assert(!fire_extra_current(&st,false));
        st.typec_rp=true;
        assert(!fire_bc12_candidate(&st));
        assert(fire_extra_current(&st,true));
        st.typec_rp=false;
    }
    st.vbus_type=5;
    st.online=0; assert(!fire_bc12_candidate(&st));
    st.online=1; st.faults=1; assert(!fire_bc12_candidate(&st));
    st.faults=0; st.vbus_mv=9000; assert(!fire_bc12_candidate(&st));
    st.vbus_type=4;
    assert(!fire_extra_current(&st,true));
    st.vbus_mv=5000; st.faults=1;
    assert(!fire_extra_current(&st,true));
    assert(fire_bc12_detect()==-EAGAIN);
    mt6768_port=&port;
    assert(fire_bc12_detect()==-EBUSY);
    port.port_mode=2; port.is_host=1; assert(fire_bc12_detect()==-EBUSY);
    port.is_host=0; port.g.speed=3; assert(fire_bc12_detect()==-EISCONN);
    assert(!calls && !lines);
    port.g.speed=0;
    assert(!fire_bc12_detect() && !lines);
    result=0;
    assert(fire_bc12_detect()==-ENOLINK && !lines);
    for (unsigned type=0; type<=6; type++) {
        result=4 | (type<<5);
        assert(fire_bc12_detect()==(type>=1 && type<=4 ? 0 : -ETIMEDOUT));
        assert(!lines);
    }
    assert(calls==9);
    fail=1; assert(fire_bc12_detect()==-EIO && !lines);
    fail=2; assert(fire_bc12_detect()==-ETIMEDOUT && !lines && calls==11);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp) / "bc12")
    subprocess.run(["cc", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS: BC1.2 eligibility, USB guard, routing, I/O failure and timeout")
