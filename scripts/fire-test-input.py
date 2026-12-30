#!/usr/bin/env python3
"""Exercise the SYV690 input policy against a simulated REG00."""
from pathlib import Path
import tempfile
import subprocess

src = (Path(__file__).resolve().parents[1] /
       "drivers/mtk-vendor/fire/fire_charger.c").read_text()
code = r"""
#include <assert.h>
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
code += r"""
int main(void) {
    for (unsigned dt=0; dt<64; dt++)
    for (unsigned type=0; type<8; type++)
    for (unsigned raw=0; raw<256; raw++) {
        int ma=0;
        fire_chg.iinlim=dt;
        reg00=raw;
        unsigned expected=min(1500U,100+50*dt);
        if (type!=2 && type!=3)
            expected=min3(expected,500U,100+50*(raw%64));
        assert(!fire_set_input_limit(type,&ma));
        assert((unsigned)ma==expected && reg00/64==raw/64);
        assert(100+50*(reg00%64)==expected);
    }
    for (fail=1; fail<=3; fail++) {
        int ma=0;
        reg00=28;
        assert(fire_set_input_limit(5,&ma)==-EIO && ma==0);
    }
    fail=0;
    assert(!fire_set_input_limit(0,NULL) && reg00==8);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp) / "test")
    subprocess.run(["cc", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS: 131072 input combinations, I/O errors, readback mismatch and probe")
