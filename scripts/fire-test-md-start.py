#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Run the MD1 startup sequence with a mocked MT6358 regulator."""
from pathlib import Path
import subprocess
import tempfile

fsm = (Path(__file__).resolve().parents[1] /
       "drivers/mtk-vendor/drivers/misc/mediatek/eccci/fsm")


def function(file, signature):
    src = (fsm / file).read_text()
    start = src.index(signature)
    return src[start:src.index("\n}", start) + 2] + "\n"


code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#define MD_SETTING_FIRST_BOOT 4
#define CCCI_BOOTUP_LOG(...) ((void)0)
#define MT6358_BUCK_VMODEM_ELR0 0x15a6
#define pr_warn(...) ((void)0)
#define FIRE_VMODEM_750MV_SEL 40
#define FIRE_VMODEM_CON1 0x158a
#define FIRE_VMODEM_VOSEL_MASK 127
#define msecs_to_jiffies(x) (x)
#define jiffies 0
struct ccci_modem;
struct platform_ops {int (*start_platform)(struct ccci_modem *);} ops;
struct hw {struct platform_ops *plat_ptr;} hw = {&ops};
struct ccci_modem {
    struct {struct {unsigned setting;} config;} per_md_data;
    struct hw *hw_info;
} mock_md = {.hw_info=&hw};
struct regmap {unsigned sleep, active;} mock_map;
struct regulator {int syncs;} supply;
struct {unsigned reg_vol0,reg_vol1; struct regulator *reg_ref;} md_reg_table[1];
static int fail_init, inits, started;
static bool fire=true;
#define ccci_get_modem() (&mock_md)
#define md_sys1_sw_init(m) ((void)0)
#define fire_md_platform() fire
#define fire_vmodem_map() (&mock_map)
#define regulator_list_voltage(r,s) (500000+6250*(s))
#define regulator_sync_voltage(r) ((r)->syncs++,0)
#define regmap_read(m,r,out) (*(out)=(r)==FIRE_VMODEM_CON1?(m)->sleep:(m)->active,0)
#define regmap_update_bits(m,r,mask,v) ((m)->sleep=((m)->sleep & ~(mask)) | (v),0)
#define ccci_md_start() (started++,0)
static int init(struct ccci_modem *m) {
    inits++;
    if (fail_init) return -1;
    md_reg_table[0].reg_ref=&supply;
    md_reg_table[0].reg_vol0=md_reg_table[0].reg_vol1=750000;
    return 0;
}
"""
hdr = (fsm / "md_sys1_platform.h").read_text()
start = hdr.index("struct fire_vmodem_boot {")
code += hdr[start:hdr.index("};", start)+2] + "\n"
code += function("modem_sys1.c", "int ccci_md_prepare_platform(")
code += function("md_sys1_platform.c", "void fire_vmodem_boot_refresh(")
code += function("md_sys1_platform.c", "void fire_vmodem_boot_end(")
code += function("md_sys1_platform.c", "void fire_vmodem_boot_begin(")
code += r"""
static int attempt(bool hold) {
    struct fire_vmodem_boot vmodem={};
    unsigned long vmodem_deadline;
    int ret;
    started=supply.syncs=0;
    mock_map.sleep=0x185;
    mock_map.active=0;
"""
src = (fsm / "ccci_fsm.c").read_text()
start = src.index("ret = ccci_md_prepare_platform();")
code += src[start:src.index("ctl->boot_count++;", start)]
code += r"""
    assert(started==1 && vmodem_deadline>0);
    assert(vmodem.active==hold);
    assert(mock_map.sleep==(hold ? 0x1a8 : 0x185));
    fire_vmodem_boot_refresh(&vmodem);
    assert(supply.syncs==hold);
    mock_map.active=40;
    fire_vmodem_boot_refresh(&vmodem);
    assert(supply.syncs==hold);
    fire_vmodem_boot_end(&vmodem);
    assert(!vmodem.active && mock_map.sleep==0x185);
    return 0;
fail:
    assert(!started && !vmodem.active && mock_map.sleep==0x185);
    return ret;
}
int main(void) {
    ops.start_platform=init;
    mock_md.per_md_data.config.setting=MD_SETTING_FIRST_BOOT;
    md_reg_table[0].reg_vol0=md_reg_table[0].reg_vol1=825000;
    fail_init=1;
    assert(attempt(true)==-1 && inits==1);
    fail_init=0;
    assert(!attempt(true) && inits==2);
    assert(!attempt(true) && inits==2);
    fire=false;
    assert(!attempt(false));
    fire=true;
    md_reg_table[0].reg_vol1=825000;
    assert(!attempt(false));
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "test"
    subprocess.run(["cc", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS: MD1 first start, restart, VMODEM refresh, restore and platform guards")
