#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
dest=$(realpath -m "${1:?external module directory required}")
[[ $dest != "$PWD" && $dest != / ]] || exit 2
if [[ -d $dest && ! -e $dest/.fire-stage && -n $(ls -A "$dest") ]]; then
    echo "Choose an empty staging directory" >&2
    exit 2
fi
mkdir -p "$dest"
touch "$dest/.fire-stage"
cp -p fire-gki/Kbuild "$dest/"
cp -p --parents -t "$dest" include/dt-bindings/{clock,power,reset}/*6768* \
    drivers/clk/mediatek/{*.h,clk-mt6768*.c,clk-{mtk,pll,gate,apmixed,cpumux,mux}.c,reset.c} \
    drivers/pinctrl/{*.h,mediatek/{*.h,mtk-eint.c,pinctrl-{mtk-common-v2,paris,mt6768}.c}} \
    drivers/soc/mediatek/{mtk-infracfg,mtk-pmic-wrap}.c drivers/mtk-vendor/drivers/soc/mediatek/{mtk-scpsys.c,mtk-scpsys-mt6768.c,*.h} \
    drivers/regulator/mt6358-regulator.c drivers/mmc/host/{mtk-sd.c,*.h} drivers/watchdog/mtk_wdt.c \
    drivers/tty/serial/8250/{8250_mtk.c,*.h} drivers/mfd/{mt6397-core,mt6397-irq,mt6358-irq}.c \
    drivers/mtk-vendor/fire_accdet.c sound/soc/codecs/mt6358.{c,h} sound/soc/mediatek/common/{*.h,mtk-btcvsd.c} \
    drivers/mtk-vendor/sound/soc/{codecs/{aw87xxx,sipa},mediatek/{common,mt6768}}/*.[ch]
cp -p --parents -t "$dest" drivers/tty/serial/serial_mctrl_gpio.h drivers/mmc/host/cqhci-{core,crypto}.c \
    drivers/mtk-vendor/include/linux/soc/mediatek/mtk_sip_svc.h drivers/mtk-vendor/include/dt-bindings/power/{mt6768,mt8192}-power.h drivers/mtk-vendor/drivers/i2c/i2c-mt65xx.c \
    drivers/mtk-vendor/fire/fire_{charger.h,charger.c,battery.c,gauge.c,cpufreq.c,board_thermal.c,scpsys_clk.c} \
    drivers/iio/adc/{mt6359-auxadc,mt6577_auxadc}.c

cp -p --parents -t "$dest" drivers/rtc/rtc-mt6397.c drivers/input/keyboard/mtk-pmic-keys.c \
    drivers/nvmem/mtk-efuse.c drivers/spi/spi-mt65xx.c drivers/phy/mediatek/{phy-mtk-tphy.c,phy-mtk-io.h}

cp -p --parents -t "$dest" drivers/usb/phy/phy-generic.{c,h} \
    drivers/usb/musb/{*.h,musb_core.c,musb_trace.c,musb_gadget_ep0.c,musb_gadget.c,musb_debugfs.c,mediatek.c}

cp -p --parents -t "$dest" drivers/mtk-vendor/drivers/input/keyboard/mtk-kpd.c \
    drivers/mtk-vendor/drivers/input/touchscreen/focaltech_FT8720/{*.[ch],include/firmware/fw_sample.i} \
    drivers/mtk-vendor/drivers/gpu/drm/mediatek/mediatek_v2/mtk_disp_notify.{c,h}

cp -p --parents -t "$dest" drivers/dma-buf/heaps/system_heap.c drivers/mtk-vendor/fire/fire_mtk_heaps.c

drm=drivers/mtk-vendor/drivers/gpu/drm
cp -p --parents -t "$dest" "$drm"/mediatek/mediatek_v2/mtk_panel_ext.{c,h} \
    "$drm"/panel/{panel-fire-m19a.c,fire-ktd3136.h} \
    drivers/mtk-vendor/include/{uapi/drm/mediatek_drm.h,linux/soc/mediatek/mtk-cmdq-ext.h,linux/mailbox/mtk-cmdq-mailbox-ext.h}

gpu=drivers/mtk-vendor/drivers/gpu/mediatek
cp -p --parents -t "$dest" "$gpu"/hal/mtk_gpu_utility.c \
    "$gpu"/gpufreq/v2_legacy/{gpufreq_v2_legacy,gpufreq_history_legacy,gpufreq_debug_legacy,gpufreq_history_mt6768,gpuppm_legacy,gpufreq_mt6768}.c
find "$gpu"/{gpufreq,ged/include,mt-plat} drivers/mtk-vendor/drivers/misc/mediatek/include \
    -type f -name '*.h' -exec cp -p --parents -t "$dest" {} +

# Keep Kleaf's declared outputs synchronized with the external Kbuild.
cp -p fire-gki/Makefile "$dest/"
make --no-print-directory -f fire-gki/Kbuild -f - print-outs <<'MAKE' > "$dest/BUILD.bazel"
print-outs:
	@echo 'load("//build/kernel/kleaf:kernel.bzl", "kernel_module")'
	@echo
	@echo 'kernel_module('
	@echo '    name = "fire_modules",'
	@echo '    kernel_build = "//common:kernel_aarch64",'
	@echo '    srcs = glob(["**/*.c", "**/*.h", "**/*.i", "Kbuild", "Makefile"]),'
	@echo '    outs = ['
	@for mod in $(sort $(obj-m:.o=.ko)); do printf '        "%s",\n' "$$mod"; done
	@echo '    ],'
	@echo ')'
MAKE
