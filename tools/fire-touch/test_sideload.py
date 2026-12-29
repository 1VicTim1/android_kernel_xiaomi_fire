import os, tempfile, subprocess
from pathlib import Path
import fire_sideload as m
with tempfile.TemporaryDirectory() as d:
    os.chdir(d)
    blk=Path(d)/'boot_a'
    for i,f in enumerate([blk,Path('boot.img')]):
        with f.open('wb') as b:
            b.write(b'ANDROID!'+m.struct.pack('<I',1000000)+bytes([i])*24+m.struct.pack('<II',2048,2))
            b.truncate(m.SIZE)
    old=m.digest(blk.read_bytes())
    new=m.digest(Path('boot.img').read_bytes())
    m.prop=lambda k: 'fire' if k=='ro.product.device' else '_a'
    m.adb=lambda *a: blk.read_bytes() if a[0]=='exec-out' else (str(m.SIZE) if a[1]=='blockdev' else old).encode()
    m.package('check')
    import sys
    sys.argv=['fire_sideload.py','boot.img']
    m.main()
    def test(action,ok=True,slot='_a'):
        z='FireTouch-'+action+'-sideload.zip'
        with m.ZipFile(z) as f:
            s=f.read('META-INF/com/google/android/update-binary').decode()
        s=s.replace('/dev/block/by-name/',d+'/').replace('[ -b ','[ -f ').replace('"/sys/class/block/${real##*/}/uevent"','"uevent"')
        Path('uevent').write_text('PARTNAME=boot_a\n')
        s='''getprop() { case "$1" in ro.product.device) echo fire;; ro.boot.slot_suffix) echo SLOT;; ro.boot.flash.locked) echo 0;; esac; }
blockdev() { stat -c %s "$2"; }
'''.replace('SLOT',slot)+s
        # use output FD 3 like recovery
        r=subprocess.run(['sh','-c','exec 3>&1\n'+s,'test','3','3',z],capture_output=True)
        print(action, r.returncode,r.stdout[-100:])
        assert (r.returncode==0)==ok,(r.stdout,r.stderr)
    test('check')
    test('install',False,'_b')
    with blk.open('r+b') as b: b.write(b'X')
    test('install',False)
    with blk.open('r+b') as b: b.write(b'A')
    test('install')
    assert m.digest(blk.read_bytes())==new
    test('restore')
    assert m.digest(blk.read_bytes())==old
