#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Build actual TCPM requests using the Fire connector and synthetic adapters."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
tcpm = (root / "drivers/usb/typec/tcpm/tcpm.c").read_text()
pd = (root / "include/linux/usb/pd.h").read_text()
fire = (root / "drivers/mtk-vendor/fire/fire_pd.c").read_text()
code = r"""
#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#include <errno.h>
typedef uint32_t u32;
#define min(a,b) ((a)<(b)?(a):(b))
#define BIT(x) (1U<<(x))
#define POWER_SUPPLY_USB_TYPE_PD 1
#define POWER_SUPPLY_USB_TYPE_PD_PPS 2
#define power_supply_changed(x) ((void)0)
#define tcpm_log(...) ((void)0)
struct tcpm_port {
    int usb_type;
    unsigned nr_snk_pdo,nr_source_caps,operating_snk_mw;
    const u32 *snk_pdo;
    u32 source_caps[7],req_current_limit,req_supply_voltage;
    struct {bool supported;} pps_data;
};
"""
code += pd[pd.index("#define PDO_MAX_OBJECTS"):pd.index("static inline unsigned int pdo_pps_apdo_min_voltage")]
code += pd[pd.index("#define RDO_OBJ_POS_SHIFT"):pd.index("static inline unsigned int rdo_op_power")]
code += fire[fire.index("static const u32 sink_pdos"):fire.index("static const struct property_entry")]
code += tcpm[tcpm.index("#define min_power("):tcpm.index("static unsigned int tcpm_pd_select_pps_apdo")]
code += tcpm[tcpm.index("static int tcpm_pd_build_request("):tcpm.index("static int tcpm_pd_send_request(")]
code += r"""
int main(void) {
    u32 rdo;
    struct tcpm_port p={.snk_pdo=sink_pdos,.nr_snk_pdo=2,.operating_snk_mw=10000};
    assert(sink_pdos[1]==0x2d0c8);
    assert(tcpm_pd_build_request(&p,&rdo)==-EINVAL);
    p.nr_source_caps=1;
    p.source_caps[0]=PDO_FIXED(5000,500,0);
    assert(!tcpm_pd_build_request(&p,&rdo));
    assert(rdo_index(rdo)==1 && rdo_op_current(rdo)==500);
    p.nr_source_caps=4;
    p.source_caps[0]=PDO_FIXED(5000,3000,0);
    p.source_caps[1]=PDO_FIXED(9000,3000,0);
    p.source_caps[2]=PDO_FIXED(12000,3000,0);
    p.source_caps[3]=PDO_FIXED(20000,5000,0);
    assert(!tcpm_pd_build_request(&p,&rdo));
    assert(rdo_index(rdo)==2 && rdo_op_current(rdo)==2000);
    assert(p.req_supply_voltage==9000 && p.req_current_limit==2000);
    p.source_caps[1]=PDO_FIXED(9000,1000,0);
    assert(!tcpm_pd_build_request(&p,&rdo));
    assert(rdo_index(rdo)==1 && rdo_op_current(rdo)==2000);
    p.source_caps[0]=PDO_FIXED(5000,1500,0);
    assert(!tcpm_pd_build_request(&p,&rdo));
    assert(rdo_index(rdo)==2 && rdo_op_current(rdo)==1000);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp) / "pd")
    subprocess.run(["cc", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS: Linux TCPM requests on Fire PDOs, 5V/9V, current cap, reject 12V/20V")
