#!/usr/bin/env python3
"""Exercise the Fire DVFSRC probe against mock DT and firmware interfaces."""
from pathlib import Path
import subprocess
import tempfile

source = (Path(__file__).resolve().parents[1] /
          'drivers/soc/mediatek/mtk-dvfsrc-stub.c').read_text()


def section(first, last):
    return source[source.index(first):source.index(last, source.index(first))]


code = r"""
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#define scnprintf snprintf
static char fire_spm_status[256];
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef uint32_t u32;
struct device { int dummy; };
struct platform_device { struct device dev; };
struct device_node { unsigned type, count, rates[8]; };
struct arm_smccc_res { unsigned long a0; };
static struct device_node dt;
static unsigned calls, selected, fail_at;
static bool devfreq, vscp;
#define IS_ENABLED(config) (config)
#define fire_register_vscp(dev,base) (vscp=true)
#define __iomem
#define module_param(...)
#define MODULE_PARM_DESC(...)
#define ARRAY_SIZE(x) (sizeof(x)/sizeof(*x))
#define dev_info(...)
#define dev_warn(...)
#define devm_platform_ioremap_resource(p,n) (p)
#define IS_ERR(x) false
#define mtk_dvfsrc_stub_dump(...)
#define mt6768_register_vcore(...)
#define readl(x) 0
#define writel(...)
#define of_node_put(n)
#define of_find_compatible_node(p,q,r) (&dt)
#define of_property_read_u32(n,key,dst) (*(dst)=(n)->type)
static int of_property_read_u32_array(struct device_node *n,const char *key,
                                      u32 *out,unsigned count) {
    assert(!strcmp(key, "freq_step"));
    if (count > n->count) return -EINVAL;
    memcpy(out, n->rates, count * sizeof(*out));
    return 0;
}
static int fire_dram_init(struct device *d, void *b) {devfreq=true; return 0;}
static void arm_smccc_smc(unsigned id,unsigned cmd,unsigned arg,unsigned rate,
                         int a,int b,int c,int d,struct arm_smccc_res *res) {
    assert(!a && !b && !c && !d);
    if (calls < 3) {
        assert(id==0xc2000506 && cmd==16 && arg==calls && rate==dt.rates[calls]);
    } else if (calls == 3) {
        assert(id==0xc200022a && !cmd && !rate);
        selected=arg;
    } else {
        assert(id==0xc2000506 && cmd==calls-4 && !arg && !rate);
    }
    res->a0 = (++calls == fail_at);
}
"""
code += section("#define MTK_SIP_SPM_DVFSRC_INIT", "static void mtk_dvfsrc_stub_dump")
code += section("static int mtk_dvfsrc_stub_probe", "static const struct of_device_id")
code += r"""
static void check(unsigned type,unsigned rate,unsigned count,int idx,bool want_devfreq) {
    struct platform_device p = {};
    dt=(struct device_node){type,count,{rate,2400,1534,99,88,77,66,55}};
    if (type==3) {dt.rates[1]=1534; dt.rates[2]=1200;}
    devfreq=vscp=false;
    calls=0;
    assert(mtk_dvfsrc_stub_probe(&p)==0);
    assert(calls==(idx<0?0:6));
    if (idx>=0) assert(selected==(unsigned)idx);
    assert(devfreq==want_devfreq);
    assert(vscp==(CONFIG_FIRE_SCP_CM4 && idx>=0 && !fail_at));
    if (!start) assert(!strcmp(fire_spm_status,"disabled"));
    else if (idx<0) assert(!strncmp(fire_spm_status,"skipped ",8));
    else {
        const char *rc[]={"step_rc=0/0/0 spm=0 init=0 start=0","step_rc=1/0/0",
                          "step_rc=0/1/0","step_rc=0/0/1","spm=1","init=1","start=1"};
        assert(strstr(fire_spm_status,rc[fail_at]));
    }
}
int main(void) {
    check(5,3200,3,0,false);
    check(6,3600,8,1,true);
    check(6,3200,3,2,false);
    check(3,1866,3,3,false);
    check(0,3600,3,1,true);
    check(0,3200,3,-1,false);
    check(0,0,0,-1,false);
    check(6,3600,2,-1,false);
    check(6,0,3,-1,false);
    check(6,4266,3,-1,false);
    for(fail_at=1;fail_at<=6;fail_at++) check(6,3600,3,1,false);
    fail_at=0;
    spmfw_idx=2;
    check(0,3200,3,2,false);
    spmfw_idx=4;
    check(6,3600,3,-1,false);
    start=false;
    spmfw_idx=-1;
    check(6,3600,3,-1,false);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'probe'
    for cm4 in (0, 1):
        subprocess.run(['cc', '-std=gnu11', '-Werror', f'-DCONFIG_FIRE_SCP_CM4={cm4}',
                        '-x', 'c', '-', '-o', exe], input=code, text=True, check=True)
        subprocess.run([exe], check=True)
print('PASS: Fire SPM profiles, SMC order, bad DT, overrides, devfreq and CM4 VSCP gating')
