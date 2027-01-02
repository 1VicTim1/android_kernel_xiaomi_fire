#!/usr/bin/env python3
"""Round-trip both MD GPIO RPC formats with dynamic Linux chip bases."""
from pathlib import Path
import tempfile
import subprocess

port = Path(__file__).resolve().parents[1] / 'drivers/mtk-vendor/drivers/misc/mediatek/eccci/port'
src = (port / 'port_rpc.c').read_text()
hdr = (port / 'port_rpc.h').read_text()


def section(text, first, last):
    return text[text.index(first):text.index(last, text.index(first))]


code = r"""
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include <errno.h>
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
#define __packed __attribute__((packed))
#define __free(x)
#define ARRAY_SIZE(x) (sizeof(x)/sizeof(*x))
#define FS_FUNC_FAIL -5
#define CCCI_NORMAL_LOG(...)
#define CCCI_ERROR_LOG(...)
#define get_md_adc_info(a,b) 2
#define get_md_adc_val(a) 100
#define kmemdup_nul(p,n,g) strndup(p,n)
#define kfree free
struct property {const char *name; int pin;};
struct device_node {int dummy;} node_mock;
static struct property props[] = {
    {"GPIO_FDD_BAND_SUPPORT_DETECT_1ST_PIN",37},
    {"GPIO_SIM1_HOT_PLUG",47}, {"GPIO-SIM2-SCLK",157}, {NULL,0}
};
#define for_each_property_of_node(n,p) for(p=props;p->name;p++)
#define of_find_compatible_node(a,b,c) (&node_mock)
static int base, last;
static int gpio_get_value(int gpio) { last=gpio; return 1; }
static int of_property_read_u32_index(struct device_node *n,const char *name,int i,u32 *out) {
    struct property *p;
    for_each_property_of_node(n,p)
        if (!strcmp(p->name,name)) { *out=p->pin; return 0; }
    return -EINVAL;
}
static int of_get_named_gpio(struct device_node *n,const char *name,int i) {
    u32 pin;
    return of_property_read_u32_index(n,name,1,&pin) ? -EINVAL : base+pin;
}
"""
code += section(hdr, '#ifdef CONFIG_MTK_TC1_FEATURE\n/* hardcode', 'struct ccci_rpc_dsp_emi_mpu_input')
code += section(hdr, 'struct gpio_item {', 'extern int IMM_get_adc_channel_num')
code += section(src, 'static struct gpio_item gpio_mapping_table', 'static int get_md_adc_val')
code += section(src, 'static char *md_gpio_name_convert', 'static int get_dram_type_clk')
code += section(src, 'static void ccci_rpc_get_gpio_adc(', 'int ccci_rpc_remap_queue')
ccif = (port.parent / 'hif/ccci_hif_ccif.c').read_text()
code += r'''
typedef int32_t s32;
#define U32_MAX UINT32_MAX
#define BIT(n) (1U << (n))
static u16 get_unaligned_le16(const void *ptr) {
    const u8 *p = ptr;
    return p[0] | p[1]<<8;
}
static u32 get_unaligned_le32(const void *ptr) {
    const u8 *p = ptr;
    return p[0] | p[1]<<8 | p[2]<<16 | (u32)p[3]<<24;
}
'''
code += section(ccif, 'struct fire_detail {', 'struct fire_request {')
code += section(ccif, 'static void fire_decode_rf(', '/* Length-prefixed RPC arguments')
for suffix in ('', '_v2'):
    code += r"""
static void testSUFFIX(void) {
    struct ccci_rpc_gpio_adc_intputSUFFIX in = {.gpioValidPinMask=1};
    struct ccci_rpc_gpio_adc_outputSUFFIX out = {};
    strcpy(in.gpioPinName[0],"GPIO_FDD_Band_Support_Detection_1");
    in.reqMask=RPC_REQ_GPIO_PIN;
    ccci_rpc_get_gpio_adcSUFFIX(&in,&out);
    assert(out.gpioPinNum[0]==37);
    in.gpioPinNum[0]=out.gpioPinNum[0];
    in.reqMask=RPC_REQ_GPIO_VALUE;
    last=-1;
    ccci_rpc_get_gpio_adcSUFFIX(&in,&out);
    assert(last==base+37 && out.gpioPinValue[0]==1);
    in.reqMask|=RPC_REQ_GPIO_PIN;
    strcpy(in.gpioPinName[0],"GPIO_SIM1_HOT_PLUG");
    ccci_rpc_get_gpio_adcSUFFIX(&in,&out);
    assert(last==base+47 && out.gpioPinNum[0]==47);
    assert(get_md_gpio_val(157)==1 && last==base+157);
    assert(get_md_gpio_val(99)==FS_FUNC_FAIL && last==base+157);
    memset(&out, 0x0f, sizeof(out));
    in.reqMask |= RPC_REQ_ADC_PIN | RPC_REQ_ADC_VALUE;
    in.adcChMeasCount=3;
    ccci_rpc_get_gpio_adcSUFFIX(&in,&out);
    out.gpioPinValue[1]=0;
    u8 packet[20+sizeof(out)] = {[4]=2,[8]=4,[16]=sizeof(out)};
    memcpy(packet+20,&out,sizeof(out));
    struct fire_detail d = {.kind=FIRE_UNKNOWN};
    for (unsigned len=0;len<sizeof(packet);len++) {
        fire_decode_rf(&d,packet,len);
        assert(d.kind==FIRE_UNKNOWN);
    }
    fire_decode_rf(&d,packet,sizeof(packet));
    assert(d.kind==FIRE_RF && d.index==ARRAY_SIZE(out.gpioPinValue));
    assert(d.high==1 && d.valid==3 && d.status==2 && d.value==300);
    assert(d.gpio_pin[0]==47 && d.gpio_pin[1]==0x0f0f0f0f);

    in.adcChNum=2;
    d.kind=FIRE_UNKNOWN;
    fire_decode_rf_query(&d,(const u8 *)&in,sizeof(in)-1);
    assert(d.kind==FIRE_UNKNOWN);
    fire_decode_rf_query(&d,(const u8 *)&in,sizeof(in));
    assert(d.kind==FIRE_RF_QUERY && d.index==ARRAY_SIZE(in.gpioPinNum));
    assert(d.high==in.reqMask && d.valid==1 && d.status==2 && d.value==3);
    in.reqMask=RPC_REQ_GPIO_VALUE;
    fire_decode_rf_query(&d,(const u8 *)&in,sizeof(in));
    assert(d.gpio_pin[0]==37 && d.gpio_pin[1]==U32_MAX);
}
""".replace('SUFFIX', suffix)
code += 'int main(void) {for(base=0;base<=1024;base+=512){test();test_v2();}}'
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'gpio'
    subprocess.run(['cc', '-Werror', '-x', 'c', '-', '-o', exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print('PASS: MD GPIO V1/V2, RF requests and replies, truncated packets, named and numeric pins, bases 0/512/1024')
