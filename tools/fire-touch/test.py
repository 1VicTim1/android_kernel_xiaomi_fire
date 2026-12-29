from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile
from subprocess import run
import hashlib,struct
with TemporaryDirectory() as d:
    p=Path(d)
    img=p/'boot.img'
    blk=p/'boot_a'
    for i,f in enumerate([blk,img]):
        with f.open('wb') as b:
            b.write(b'ANDROID!'+bytes([i])*28+struct.pack('<II',2048,2))
            b.truncate(134217728)
    def digest(f): return hashlib.sha256(f.read_bytes()).hexdigest()
    old=digest(blk)
    new=digest(img)
    sha=p/'boot.img.sha256'
    sha.write_text(new)
    def test(action,ok=True,slot='_a'):
        s=ZipFile('FireTouch-'+action+'.zip').read('META-INF/com/google/android/update-binary').decode()
        assert 'action='+action+'\n' in s
        s=s.replace('/sdcard/FireTouch',d).replace('/dev/block/by-name/',d+'/').replace('[ -b ','[ -f ').replace('cat /sys/class/block/${real##*/}/uevent','echo PARTNAME=boot_a')
        s='''getprop() { case "$1" in ro.bootmode) echo recovery;; ro.product.device) echo fire;; ro.boot.slot_suffix) echo SLOT;; ro.boot.flash.locked) echo 0;; esac; }
blockdev() { stat -c %s "$2"; }
'''.replace('SLOT',slot)+s
        r=run(['sh','-c',s,'test','3','1'],capture_output=True)
        assert (r.returncode==0)==ok,(r.stdout,r.stderr)
        print(action, r.returncode)
    test('check')
    test('backup')
    test('install',False,'_x')
    sha.write_text('broken')
    test('install',False)
    assert digest(blk)==old
    sha.write_text(new)
    test('install')
    assert digest(blk)==new
    test('restore')
    assert digest(blk)==old
