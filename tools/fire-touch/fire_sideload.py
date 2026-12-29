#!/usr/bin/env python3
"""Build Fire recovery zips locally. No flashing or sideload is initiated here."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

SIZE = 134217728
SCRIPT = r'''#!/system/bin/sh
set -u
fd=$2
zip=$3
say() { printf 'ui_print %s\nui_print\n' "$*" >"/proc/self/fd/$fd"; }
die() { say "ERROR - $*"; exit 1; }
hash() {
    line=$(sha256sum "$1") || return 1
    printf '%s\n' "${line%% *}"
}
[ "$(getprop ro.product.device)" = fire ] || die "Expected fire"
[ "$(getprop sys.boot_completed)" != 1 ] || die "Recovery only"
slot=$(getprop ro.boot.slot_suffix)
case "$slot" in _a|_b) ;; *) die "No A/B slot detected";; esac
block=/dev/block/by-name/boot$slot
[ -b "$block" ] || die "Missing $block"
real=$(readlink -f "$block") || die "No block device"
grep -qx "PARTNAME=boot$slot" "/sys/class/block/${real##*/}/uevent" || die "Unexpected partition"
[ "$(blockdev --getsize64 "$block")" = 134217728 ] || die "Expected 128 MiB boot"
say "FireTouch - @ACTION@ - boot$slot"
for tool in sha256sum dd unzip mktemp sync stat; do
    command -v "$tool" >/dev/null || die "Missing $tool"
done
dir=$(mktemp -d /tmp/firetouch.XXXXXX) || die "Cannot use /tmp"
trap 'rm -f "$dir/boot.img" "$dir/old.img"; rmdir "$dir"' EXIT
current=$(hash "$block") || die "Read boot failed"
say "Current SHA256 $current"
[ '@ACTION@' != check ] || { say "Read only check completed"; exit 0; }
[ "$(getprop ro.boot.flash.locked)" = 0 ] || [ "$(getprop ro.boot.vbmeta.device_state)" = unlocked ] || die "Unlock state unknown or locked"
[ "$slot" = '@SLOT@' ] || die "Wrong slot"
[ "$current" != '@NEW@' ] || { say "Already installed"; exit 0; }
[ "$current" = '@OLD@' ] || die "Boot does not match expected starting image"
unzip -o "$zip" boot.img -d "$dir" >/dev/null || die "Cannot extract boot.img"
[ "$(stat -c %s "$dir/boot.img")" = 134217728 ] || die "Bad size"
[ "$(hash "$dir/boot.img")" = '@NEW@' ] || die "Image hash mismatch"
dd if="$block" of="$dir/old.img" bs=1048576 || die "Not enough space in /tmp for rollback"
[ "$(hash "$dir/old.img")" = "$current" ] || die "Rollback hash mismatch"
write_verified() {
    dd if="$1" of="$block" bs=1048576 conv=notrunc || return 1
    sync
    [ "$(hash "$block")" = "$2" ]
}
say "Writing boot$slot"
if ! write_verified "$dir/boot.img" '@NEW@'; then
    write_verified "$dir/old.img" "$current" && die "Write failed, previous boot restored"
    die "Write failed. Stay in recovery. Use the original boot saved on PC."
fi
say "Verified boot$slot - @ACTION@ complete"
exit 0
'''

def require(cond, msg):
    if not cond:
        raise SystemExit(msg)

def check(data):
    require(len(data)==SIZE and data[:8]==b'ANDROID!', 'Expected a full 128 MiB ANDROID! boot.img')
    require(struct.unpack_from('<II',data,36)==(2048,2), 'Expected 2048-byte pages, boot header v2')
    n=struct.unpack_from('<I',data,8)[0]
    require(0<n<SIZE-2048, 'Invalid kernel size')

def digest(data):
    return hashlib.sha256(data).hexdigest()

def package(action, slot='', old='', data=None):
    text=SCRIPT.replace('@ACTION@',action).replace('@SLOT@',slot).replace('@OLD@',old).replace('@NEW@',digest(data or b''))
    name='FireTouch-'+action+'-sideload.zip'
    prefix='META-INF/com/google/android/'
    with ZipFile(name,'w',ZIP_DEFLATED,compresslevel=1) as z:
        info=ZipInfo(prefix+'update-binary')
        info.external_attr=0o100755<<16
        z.writestr(info,text)
        z.writestr(prefix+'updater-script','# FireTouch\n')
        if data is not None:
            z.writestr('boot.img',data)
    print(name)

def adb(*args):
    return subprocess.check_output(['adb',*args])

def prop(key):
    return adb('shell','getprop',key).decode().strip()

def backup():
    require(prop('ro.product.device')=='fire','Expected fire')
    slot=prop('ro.boot.slot_suffix')
    require(slot in ('_a','_b'),'Cannot determine active slot')
    dest=Path('original-boot'+slot+'.img')
    require(not dest.exists(), 'Keep existing backup. Use a new directory.')
    block='/dev/block/by-name/boot'+slot
    require(adb('shell','blockdev','--getsize64',block).strip()==str(SIZE).encode(),'Unexpected boot size or insufficient access')
    data=adb('exec-out','cat',block)
    check(data)
    require(adb('shell','sha256sum',block).split()[0].decode()==digest(data),'Backup verification failed')
    with dest.open('xb') as f:
        f.write(data)
    require(digest(dest.read_bytes())==digest(data),'PC backup readback failed')
    print(dest, digest(data))
    return slot,data

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('boot',nargs='?',type=Path,help='Test boot.img, omit to generate read-only check ZIP')
    parser.add_argument('--original',type=Path,help='Existing full active boot backup, instead of reading via adb')
    parser.add_argument('--slot',choices=['a','b'])
    args=parser.parse_args()
    if args.boot is None:
        package('check')
        return
    require(bool(args.original)==bool(args.slot),'Use --original and --slot together')
    new=args.boot.read_bytes()
    check(new)
    if args.original:
        slot,old='_'+args.slot,args.original.read_bytes()
        check(old)
    else:
        slot,old=backup()
    require(old!=new,'Test boot matches original')
    print('boot'+slot,'original',digest(old),'test',digest(new))
    package('restore',slot,digest(new),old)
    package('install',slot,digest(old),new)

if __name__=='__main__':
    main()
