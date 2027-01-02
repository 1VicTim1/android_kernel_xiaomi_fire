#!/usr/bin/env python3
"""Run the Fire AUXADC trim and MD1 conversion with simulated NVMEM and IIO."""
from pathlib import Path
import subprocess
import tempfile

drivers = Path(__file__).resolve().parents[1] / "drivers"
adc = (drivers / "iio/adc/mt6577_auxadc.c").read_text()
md = (drivers / "mtk-vendor/drivers/misc/mediatek/eccci/ccci_auxadc.c").read_text()
code = r"""
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
typedef uint32_t u32, __le32;
#define BIT(n) (1U << (n))
#define AUXADC_PRECISE 4096
#define MT6577_AUXADC_DAT_MASK 4095
#define clamp(v,l,h) ((v)<(l)?(l):((v)>(h)?(h):(v)))
#define le32_to_cpu(x) (x)
#define IS_ERR(x) (!(x))
#define PTR_ERR(x) (-517)
#define dev_err_probe(d,r,...) (r)
#define WRITE_ONCE(x,v) ((x)=(v))
#define smp_store_release(p,v) (*(p)=(v))
#define guard(x) (void)
static int md_adc_lock;
#define pr_info(...)
struct device {int dummy;};
struct nvmem_device {int dummy;} nv;
struct compat {int sample_data_cali;} compat={1};
struct mt6577_auxadc_device {struct compat *dev_comp; int gain_error,offset_error;} chip={&compat};
static u32 fuse;
static int sample, short_read, defer, puts_count;
#define device_property_present(d,n) 1
#define nvmem_device_get(d,n) (defer ? NULL : &nv)
#define nvmem_device_put(p) (++puts_count)
static int device_property_read_u32(struct device *d,const char *name,u32 *v) {
    if (!strcmp(name,"mediatek,cali-efuse-reg-offset")) *v=0x1a8;
    else if (!strcmp(name,"mediatek,cali-en-bit")) *v=20;
    else if (!strcmp(name,"mediatek,cali-ge-bit")) *v=10;
    else if (!strcmp(name,"mediatek,cali-oe-bit")) *v=0;
    else return -EINVAL;
    return 0;
}
static int nvmem_device_read(struct nvmem_device *p,u32 offset,int size,u32 *word) {
    assert(offset==0x1a8 && size==4);
    *word=fuse;
    return short_read ? 2 : 4;
}
struct chan {int channel;} channel={2};
struct iio_channel {struct chan *channel;} mdchan={&channel};
#define iio_channel_get(dev,n) (&mdchan)
#define iio_channel_release(c) ((void)0)
static int adc_val, adc_mV, adc_num, timeouts, delays;
#define msleep(ms) do { assert((ms)==20); delays++; } while (0)
"""
code += adc[adc.index("static int mt6577_auxadc_calibrate"):adc.index("static inline void mt6577_auxadc_mod_reg")]
code += r"""
static int iio_read_channel_raw(struct iio_channel *c,int *out) {
    if(timeouts>0) { timeouts--; return -ETIMEDOUT; }
    if(sample<0) return sample;
    *out=mt6577_auxadc_calibrate(&chip,sample);
    return 1;
}
"""
code += md[md.index("static int ccci_get_adc_info"):md.index("int ccci_get_adc_num")]
code += r"""
"""
code += md[md.index("static int ccci_ensure_adc"):md.index("int ccci_prepare_md_adc")]
code += r"""
int main(void) {
    defer=1;
    assert(mt6577_auxadc_load_trim(NULL,&chip)==-517 && !puts_count);
    defer=0; short_read=1;
    assert(mt6577_auxadc_load_trim(NULL,&chip)==-EIO && puts_count==1);
    short_read=0;
    assert(!mt6577_auxadc_load_trim(NULL,&chip));
    for (sample=0; sample<4096; sample++) {
        assert(!ccci_get_adc_info(NULL));
        assert(adc_num==2 && adc_val==sample && adc_mV==sample*1500/4096);
    }
    for (int ge=-512;ge<=511;ge+=31)
    for (int oe=-512;oe<=511;oe+=31) {
        fuse=BIT(20)|((ge+512)<<10)|(oe+512);
        assert(!mt6577_auxadc_load_trim(NULL,&chip));
        for (sample=0;sample<4096;sample+=13) {
            assert(!ccci_get_adc_info(NULL));
            int ref=(int)((sample-oe)/(1.0+ge/4096.0));
            assert(adc_val==clamp(ref,0,4095));
            assert(adc_mV==adc_val*1500/4096);
        }
    }
    assert(!delays);
    chip.dev_comp->sample_data_cali=0;
    chip.gain_error=chip.offset_error=0;
    sample=1024; timeouts=2;
    assert(!ccci_get_adc_info(NULL) && delays==2 && adc_mV==375);
    delays=0; sample=-EINVAL;
    assert(ccci_get_adc_info(NULL)==-EINVAL && !delays);
    sample=-ETIMEDOUT;
    assert(ccci_get_adc_info(NULL)==-ETIMEDOUT && delays==2 && adc_val==1024);
    adc_val=adc_mV=-1;
    assert(ccci_ensure_adc(NULL)==-ETIMEDOUT && adc_mV==-1);
    sample=274;
    assert(!ccci_ensure_adc(NULL) && adc_mV==100);
    sample=0;
    assert(!ccci_ensure_adc(NULL) && adc_val==274 && adc_mV==100);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "test"
    subprocess.run(["cc", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS: MD ADC codes, signed trim, saturation, deferred probe and bounded read retries")
