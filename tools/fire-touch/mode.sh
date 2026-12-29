#!/system/bin/sh
set -uf
export LC_ALL=C
fd=$2
mode=@MODE@
say() { printf 'ui_print %s\nui_print\n' "$*" >"/proc/self/fd/$fd"; }
die() { say "ERROR - $*"; exit 1; }
[ "$(getprop ro.product.device)" = fire ] || die "Expected fire"
[ "$(getprop sys.boot_completed)" != 1 ] || die "Recovery only"
slot=$(getprop ro.boot.slot_suffix)
case "$slot" in _a|_b) ;; *) die "Missing A/B slot";; esac
block=/dev/block/by-name/boot$slot
[ -b "$block" ] || die "Missing $block"
real=$(readlink -f "$block") || die "Cannot resolve boot"
grep -qx "PARTNAME=boot$slot" "/sys/class/block/${real##*/}/uevent" || die "Wrong partition"
[ "$(blockdev --getsize64 "$block")" = 134217728 ] || die "Expected 128 MiB"
say "FireTouch $mode / boot$slot"
dir=$(mktemp -d /tmp/firemode.XXXXXX) || die "No /tmp"
cd "$dir" || die "Cannot enter tmp"
trap 'rm -f before after field zero old new extra magic actual expected readback; cd /; rmdir "$dir"' EXIT
readpage() {
    dd if="$block" of=readback bs=4096 count=1 2>/dev/null && [ "$(stat -c %s readback)" = 4096 ]
}
readpage && cp readback before || die "Cannot read boot"
# Android boot v2, 2048-byte pages, 512-byte cmdline at 64, extra at 608.
slice() { dd if=before of="$3" bs=1 skip="$1" count="$2" 2>/dev/null; }
printf ANDROID! >expected
slice 0 8 magic && cmp -s magic expected || die "Invalid boot magic"
printf '\000\010\000\000\002\000\000\000' >expected
slice 36 8 actual && cmp -s actual expected || die "Need boot v2 / page 2048"
dd if=/dev/zero of=zero bs=1024 count=1 2>/dev/null || die "No space"
slice 608 1024 extra && cmp -s extra zero || die "Extended command line in use"
slice 64 512 field || die "Cannot read cmdline"
cmd=$(tr -d '\000' <field) || die "Cannot decode cmdline"
encode() {
    [ "${#1}" -lt 512 ] || return 1
    printf '%s' "$1" >"$2" && dd if=zero bs=1 count=$((512-${#1})) 2>/dev/null >>"$2" &&
    [ "$(stat -c %s "$2")" = 512 ]
}
encode "$cmd" old && cmp -s old field || die "Noncanonical or split cmdline"
suffix='fts_8720.spi66=1 spi_mt65xx.fire_fts_cs=1'
case "$cmd" in
    "$suffix") base= ;;
    *" $suffix") base=${cmd%" $suffix"} ;;
    *) base=$cmd ;;
esac
case " $base " in
    *" -- "*|*"fts_8720.spi66"*|*"fts-8720.spi66"*|*"spi_mt65xx.fire"*|*"spi-mt65xx.fire"*|*'"'*) die "Custom cmdline. Keep original and check manually";;
esac
case "$mode" in
    Default) next=$base ;;
    66) next="${base:+$base }$suffix" ;;
    *) die "Unknown mode";;
esac
[ "$next" != "$cmd" ] || { say "Already selected in boot header. No write."; exit 0; }
[ "$(getprop ro.boot.flash.locked)" = 0 ] || [ "$(getprop ro.boot.vbmeta.device_state)" = unlocked ] || die "Unlock state not confirmed"
encode "$next" new || die "Cmdline too long"
cp before after && dd if=new of=after bs=1 seek=64 conv=notrunc 2>/dev/null || die "Patch failed"
[ "$(stat -c %s after)" = 4096 ] || die "Invalid page"
dd if=after of=actual bs=1 skip=64 count=512 2>/dev/null && cmp -s actual new || die "Patch check failed"
readpage && cmp -s before readback || die "Boot changed during patch"
writepage() {
    dd if="$1" of="$block" bs=4096 count=1 conv=notrunc 2>/dev/null &&
    sync && readpage && cmp -s "$1" readback
}
say "Updating boot command line. AVB metadata unchanged."
if ! writepage after; then
    writepage before && die "Write failed. Original page restored"
    die "Stay in recovery. Restore known good boot image"
fi
say "Verified boot$slot. Mode $mode"
exit 0
