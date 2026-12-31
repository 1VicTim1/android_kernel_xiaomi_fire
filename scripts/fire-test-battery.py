#!/usr/bin/env python3
"""Exercise the actual Fire SOC code on a host with simulated ADC, gauge and RTC."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
src = (root / "drivers/mtk-vendor/fire/fire_battery.c").read_text()


def section(start, end):
    return src[src.index(start):src.index(end, src.index(start))]


code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stddef.h>
#define clamp(x,l,h) ((x)<(l)?(l):((x)>(h)?(h):(x)))
#define max(a,b) ((a)>(b)?(a):(b))
#define min(a,b) ((a)<(b)?(a):(b))
#define DIV_ROUND_CLOSEST(x,y) (((x)+(y)/2)/(y))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define pr_info(...) ((void)0)
#define pr_warn_ratelimited(...) ((void)0)
enum { MT6358_AUXADC_BATADC, MT6358_AUXADC_VCDT, MT6358_AUXADC_BAT_TEMP };
struct iio_dev;
struct delayed_work { int unused; };
struct fire_charger_state { bool online; int chrg_stat; };
static struct fire_charger_state chg;
static int mv=3616, ma, car, rtc=6, fail, writes, gauge_error;
static int fire_adc_mv(struct iio_dev *adc, int ch, int *out) {
    *out = ch == MT6358_AUXADC_BATADC ? mv : 0;
    return *out < 0;
}
static int fire_gauge_read(int *a, int *c) { *a=ma; *c=car; return gauge_error; }
static int fire_charger_get(struct fire_charger_state *s) { *s=chg; return 0; }
static int fire_gauge_soc_load(void) { return rtc; }
static int fire_gauge_soc_save(int value) {
    writes++;
    if (fail) return -1;
    rtc=value;
    return 0;
}
static void fire_charger_temp(int dc, bool valid) { assert(!valid); }
static int fire_bat_ntc_dc(int v) { return 250; }
"""
code += section("#define FIRE_BAT_POLL", "static int fire_adc_mv")
code += section("static int fire_ocv_percent", "static int fire_bat_ntc_dc")
code += section("static void fire_battery_update", "static void fire_battery_work")
code += r"""
static int poll(struct fire_battery *fb, int v) {
    mv=v;
    fire_battery_update(fb);
    return fire_battery_capacity(fb);
}
int main(void) {
    struct fire_battery fb={0}, plugged={0};
    assert(poll(&fb,3616)==6);
    ma=-300;
    assert(poll(&fb,3390)==6);
    assert(poll(&fb,-1)==6);
    assert(poll(&fb,3390)==6);
    gauge_error=1;
    assert(poll(&fb,3390)==6);
    gauge_error=0;
    assert(poll(&fb,3390)==6 && writes==0);
    fail=1;
    assert(poll(&fb,3380)==0 && writes==1 && rtc==6);
    fail=0;
    assert(poll(&fb,3380)==0 && writes==2 && rtc==0 && fb.charge==0);
    assert(poll(&fb,3380)==0 && writes==2);
    chg.online=true;
    ma=500;
    assert(poll(&plugged,3691)==1 && plugged.charge==0);
    car=1000;
    assert(poll(&plugged,3720)==2 && rtc==2);
    chg.chrg_stat=3;
    assert(poll(&plugged,4380)==100 && rtc==100);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "soc"
    subprocess.run(["cc", "-std=c11", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS: transient dips, ADC/gauge failures, cutoff, RTC retry, charger boot and full")
