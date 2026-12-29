#!/sbin/sh
# Redmi 12 4G fire, recovery only. No slot switching or AVB edits.
set -u
action=${1:-check}
fd=
say() {
    if [ -n "$fd" ]; then
        printf 'ui_print %s\nui_print\n' "$*" >"/proc/self/fd/$fd"
    else
        echo "$*"
    fi
}
fail() { say "ERROR - $*"; exit 1; }
hash() {
    line=$(sha256sum "$1") || return 1
    printf '%s\n' "${line%% *}"
}
case "$action" in check|backup|install|restore) ;; *) fail "Use check, backup, install or restore";; esac
[ "$(getprop sys.boot_completed)" != 1 ] || fail "Run in recovery"
[ "$(getprop ro.bootmode)" = recovery ] || [ -n "$(getprop ro.twrp.version)" ] || [ -n "$(getprop ro.orangefox.version)" ] || fail "Recovery not detected"
device=$(getprop ro.product.device)
[ "$device" = fire ] || fail "Expected fire, detected $device"
slot=$(getprop ro.boot.slot_suffix)
case "$slot" in _a|_b) ;; *) fail "Active slot unknown";; esac
block=/dev/block/by-name/boot$slot
[ -b "$block" ] || fail "Missing $block"
real=$(readlink -f "$block") || fail "Cannot resolve boot"
[ "$(cat /sys/class/block/${real##*/}/uevent | grep '^PARTNAME=')" = "PARTNAME=boot$slot" ] || fail "Partition mismatch"
size=$(blockdev --getsize64 "$block") || fail "Cannot read boot size"
[ "$size" = 134217728 ] || fail "Unexpected boot size $size"
dir=/sdcard/FireTouch
orig=$dir/original-boot$slot.img
testimg=$dir/boot.img
say "fire / boot$slot / $real / $size bytes"
checkimage() {
    [ -f "$1" ] && [ ! -L "$1" ] || fail "Missing image $1"
    [ "$(stat -c %s "$1")" = "$size" ] || fail "Expected a full 128 MiB boot image"
    [ "$(dd if="$1" bs=1 count=8 2>/dev/null)" = 'ANDROID!' ] || fail "Bad boot magic"
    [ "$(od -An -tu4 -j40 -N4 "$1" | tr -d '[:space:]')" = 2 ] || fail "Expected boot header v2"
    [ "$(od -An -tu4 -j36 -N4 "$1" | tr -d '[:space:]')" = 2048 ] || fail "Unexpected page size"
}
verify() {
    checkimage "$1"
    expected=$(awk 'NR==1 {print $1}' "$1.sha256") || fail "Missing $1.sha256"
    actual=$(hash "$1") || fail "Cannot hash image"
    [ -n "$actual" ] && [ "$actual" = "$expected" ] || fail "SHA256 mismatch for $1"
}
[ -d "$dir" ] || fail "Decrypt storage and copy boot.img and boot.img.sha256 into $dir"
if [ "$action" = check ] || [ "$action" = install ]; then
    verify "$testimg"
    say "Test image SHA256 $actual"
    [ "$action" != check ] || exit 0
fi
[ "$(getprop ro.boot.flash.locked)" = 0 ] || [ "$(getprop ro.boot.vbmeta.device_state)" = unlocked ] || fail "Unlocked state not confirmed"
if [ "$action" != restore ] && [ ! -e "$orig" ]; then
    [ ! -e "$orig.sha256" ] && [ ! -e "$orig.tmp" ] && [ ! -L "$orig.tmp" ] || fail "Existing backup metadata or partial backup"
    say "Backing up boot$slot"
    dd if="$block" of="$orig.tmp" bs=1048576 || fail "Backup failed"
    sync
    checkimage "$orig.tmp"
    old=$(hash "$block") || fail "Cannot read original"
    [ "$(hash "$orig.tmp")" = "$old" ] || fail "Backup mismatch"
    mv "$orig.tmp" "$orig" || fail "Cannot save backup"
    echo "$old" >"$orig.sha256" || fail "Cannot save hash"
    sync
fi
verify "$orig"
old=$actual
say "Saved original $orig / $old"
[ "$action" != backup ] || exit 0
current=$(hash "$block") || fail "Cannot read active boot"
if [ "$action" = install ]; then
    [ "$current" = "$old" ] || fail "Boot changed since backup. Restore first or archive old backup."
    verify "$testimg"
    sourceimg=$testimg
else
    sourceimg=$orig
fi
[ "$current" != "$actual" ] || { say "Already installed"; exit 0; }
write_image() {
    dd if="$1" of="$block" bs=1048576 conv=notrunc || return 1
    sync
    result=$(hash "$block") && [ "$result" = "$2" ]
}
say "Writing $sourceimg to boot$slot"
if ! write_image "$sourceimg" "$actual"; then
    if [ "$action" = install ]; then
        verify "$orig"
        write_image "$orig" "$old" && fail "Install failed. Original restored."
    fi
    fail "Write failed. Stay in recovery and restore original boot."
fi
say "Verified boot$slot / $actual"
exit 0
