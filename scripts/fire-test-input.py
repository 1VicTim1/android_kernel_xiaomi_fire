#!/usr/bin/env python3
"""Exercise the SYV690 input policy against a simulated REG00."""
from pathlib import Path
import tempfile
import subprocess

src = (Path(__file__).resolve().parents[1] /
       "drivers/mtk-vendor/fire/fire_charger.c").read_text()
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stddef.h>
#define REG00 0
#define REG00_IINLIM 63U
#define FIELD_GET(m,x) ((x)&(m))
#define FIELD_PREP(m,x) ((x)&(m))
#define min(a,b) ((a)<(b)?(a):(b))
#define min3(a,b,c) min(min(a,b),c)
static struct { int map; unsigned iinlim; } fire_chg;
static unsigned reg00, fail;
#define regmap_read(map,r,p) (fail==1 ? -EIO : (*(p)=reg00,0))
#define regmap_update_bits(map,r,m,v) (fail==2 ? -EIO : (reg00=fail==3 ? reg00 : ((reg00&~(m))|(v)),0))
"""
code += src[src.index("static int fire_set_input_limit"):src.index("static void fire_chg_update")]
tc = (Path(__file__).resolve().parents[1] /
      "drivers/mtk-vendor/fire/fire_husb311.c").read_text()
code += "#define BIT(x) (1U << (x))\n"
code += tc[tc.index("#define TCPC_CC_STATUS_CC1_MASK"):tc.index("struct fire_husb311 {")]
code += r"""
enum typec_pwr_opmode {TYPEC_PWR_MODE_USB, TYPEC_PWR_MODE_1_5A, TYPEC_PWR_MODE_3_0A};
struct fire_husb311 { enum typec_pwr_opmode mode, candidate; unsigned char rp_cc; };
static bool raised;
#define typec_set_pwr_opmode(p,m) ((void)0)
static void fire_charger_typec_current(bool high) { raised=high; }
"""
code += tc[tc.index("static enum typec_pwr_opmode fire_rp_mode"):tc.index("static void fire_husb311_update")]
code += r"""
int main(void) {
    struct fire_husb311 chip={0};
    for (int cc=-1; cc<64; cc++)
    for (int pwr=-1; pwr<256; pwr++) {
        int ok = pwr>=0 && (pwr&0xd4)==4;
        int valid = cc==0x12 || cc==0x13 || cc==0x18 || cc==0x1c;
        assert(!!fire_rp_mode(cc,pwr)==(ok && valid));
    }
    fire_update_rp(&chip,0x12,4);
    assert(!raised);
    fire_update_rp(&chip,0x12,4);
    assert(raised && chip.mode==TYPEC_PWR_MODE_1_5A);
    fire_update_rp(&chip,0x18,4);
    assert(!raised);
    fire_update_rp(&chip,0x1c,4);
    assert(!raised);
    fire_update_rp(&chip,0x1c,4);
    assert(raised && chip.mode==TYPEC_PWR_MODE_3_0A);
    fire_update_rp(&chip,-EIO,4);
    assert(!raised);
    fire_update_rp(&chip,0x13,4);
    fire_update_rp(&chip,0x13,4);
    fire_update_rp(&chip,0x11,4);
    assert(!raised);
    for (unsigned high=0; high<=1; high++)
    for (unsigned dt=0; dt<64; dt++)
    for (unsigned type=0; type<8; type++)
    for (unsigned raw=0; raw<256; raw++) {
        int ma=0;
        fire_chg.iinlim=dt;
        reg00=raw;
        unsigned expected=min(1500U,100+50*dt);
        if (type!=2 && type!=3 && !high)
            expected=min3(expected,500U,100+50*(raw%64));
        assert(!fire_set_input_limit(type,high,&ma));
        assert((unsigned)ma==expected && reg00/64==raw/64);
        assert(100+50*(reg00%64)==expected);
    }
    for (fail=1; fail<=3; fail++) {
        int ma=0;
        reg00=28;
        assert(fire_set_input_limit(5,false,&ma)==-EIO && ma==0);
    }
    fail=0;
    assert(!fire_set_input_limit(0,false,NULL) && reg00==8);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp) / "test")
    subprocess.run(["cc", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS: 262144 input combinations, I/O errors, readback mismatch and probe")
