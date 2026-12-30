#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Run after olddefconfig in an LLVM-enabled arm64 build environment.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(realpath "${1:?pass configured output directory}")
for opt in FIRE_MTK_VDEC VIDEO_MEDIATEK_VCU MTK_FPSGO_V3 MTK_PERFORMANCE_MODULE; do
    grep -qx "CONFIG_$opt=y" "$out/.config" || { echo "Missing CONFIG_$opt=y" >&2; exit 1; }
done
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
v=drivers/mtk-vendor
m=$v/drivers/media/platform
p=$v/drivers/misc/mediatek/performance
g=$v/drivers/gpu
objs=("$g/mediatek/ged/src/ged_kpi.o" "$g/drm/mediatek/mediatek_v2/mtk_drm_arr.o" "$v/fire/fire_cpufreq.o" "$v/fire/fire_stubs.o")
make O="$out" -j"${JOBS:-2}" "$m/mtk-vcodec/" "$m/mtk-vcu/" "$p/" "${objs[@]}"
cd "$out"
ld.lld -r --whole-archive "$m/mtk-vcodec/built-in.a" "$m/mtk-vcu/built-in.a" "$p/built-in.a" "${objs[@]}" -o "$tmp"/fire-integrated.o
llvm-nm -u "$tmp"/fire-integrated.o > "$tmp"/fire-undefined
llvm-nm --defined-only "$tmp"/fire-integrated.o |awk '{print $NF}' > "$tmp"/fire-defined
for sym in mtk_vcodec_dec_probe mtk_vcu_probe powerhal_cpu_ctrl_init fpsgo_init fpsgo_max_render_blc ged_kpi_output_gfx_info2_fp ged_kpi_set_target_FPS_margin drm_register_fps_chg_callback; do grep -x "$sym" "$tmp"/fire-defined; done
if grep -E ' (cmdq_sec_|dmabuf_to_secure_handle|is_disable_map_sec|mtk_smi_dbg_.*pwr_ctrl_cb|fpsgo_|power2fpsgo_|turn_(on|off)_vip_|change_dpt_support_driver_hook|powerhal_|vcu_|vdec_|mtk_vcodec_)' "$tmp"/fire-undefined; then exit 1; fi
echo PASS
