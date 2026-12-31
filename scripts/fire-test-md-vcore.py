#!/usr/bin/env python3
"""Exercise Fire's real MD1 VCORE vote and post-start code with mock regulators."""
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
#include <limits.h>
#include <errno.h>
#include <stddef.h>
struct regulator { int live; } r, *vcore_reg_ref;
struct platform { int dev; } platform;
struct ops { int (*vcore_config)(unsigned); } ops;
struct hw { struct ops *plat_ptr; } hw = { &ops };
struct ccci_modem {struct platform *plat_dev; struct hw *hw_info;} mock_md = {&platform,&hw};
static struct { int md_gen; } md_cd_plat_val_ptr = {6293};
static int ap_plat_info=6768, fault, restores;
#define ccci_get_modem() (&mock_md)
#define md_cd_vcore_config_old(x) (-1)
#define CCCI_NORMAL_LOG(...) ((void)0)
#define IS_ERR(ptr) (!(ptr))
#define PTR_ERR(ptr) (-ENODEV)
#define regulator_count_voltages(reg) (fault==2 ? 0 : 2)
#define regulator_list_voltage(reg,i) (fault==3 ? -EINVAL : 800000)
#define regulator_set_voltage(reg,v,m) (fault==4 ? -EIO : 0)
#define md1_pmic_vmodem_restore() (++restores)
static struct regulator *regulator_get(int *dev, const char *name) {
    if (fault==1) return NULL;
    assert(!r.live);
    r.live=1;
    return &r;
}
static void regulator_put(struct regulator *reg) {
    assert(reg==&r && r.live);
    r.live=0;
}
"""
code += function("md_sys1_platform.c", "int md_cd_vcore_config(")
code += function("modem_sys1.c", "int ccci_md_post_start(")
code += r"""
int main(void) {
    ops.vcore_config=md_cd_vcore_config;
    for (fault=1; fault<=4; fault++) {
        assert(md_cd_vcore_config(1)<0);
        assert(!vcore_reg_ref && !r.live);
        assert(!ccci_md_post_start(false));
    }
    fault=0;
    for (int i=0; i<10; i++) {
        assert(!md_cd_vcore_config(1) && r.live);
        assert(!md_cd_vcore_config(1));
        assert(!ccci_md_post_start(false));
        assert(!vcore_reg_ref && !r.live && !restores);
    }
    assert(!md_cd_vcore_config(1));
    assert(!ccci_md_post_start(true));
    assert(!r.live && !vcore_reg_ref && restores==1);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp) / "test")
    subprocess.run(["cc", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS: failed votes, retry cleanup, successful start and VMODEM gating")
