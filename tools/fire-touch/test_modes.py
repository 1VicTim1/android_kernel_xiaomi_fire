import os,subprocess,tempfile,struct,zipfile
from pathlib import Path
src=Path.cwd()
with tempfile.TemporaryDirectory() as d:
    os.chdir(d)
    f=Path(d)/'boot_a'
    Path('uevent').write_text('PARTNAME=boot_a\n')
    def test(mode,ok=True,locked=False):
        with zipfile.ZipFile(src/('FireTouch-'+mode+'.zip')) as z:
            assert not z.testzip()
            s=z.read('META-INF/com/google/android/update-binary').decode()
        s=s.replace('/dev/block/by-name/',d+'/').replace('[ -b ','[ -f ').replace('"/sys/class/block/${real##*/}/uevent"','"uevent"')
        s='''getprop() { case "$1" in ro.product.device) echo fire;; ro.boot.slot_suffix) echo _a;; ro.boot.flash.locked) echo LOCK;; esac; }
blockdev() { echo 134217728; }
exec 3>&1
'''.replace('LOCK',str(int(locked)))+s
        b=f.read_bytes()
        r=subprocess.run(['sh','-c',s,'test','3','3','zip'],capture_output=True)
        assert (r.returncode==0)==ok,(r.stdout,r.stderr)
        if not ok: assert b==f.read_bytes()
    for cmd in (b'',b'bootopt=64S3,32N2,64N2 androidboot.init_fatal_reboot_target=recovery',b'abc  '):
        b=bytearray(os.urandom(16384))
        b[:8]=b'ANDROID!'
        b[36:44]=struct.pack('<II',2048,2)
        b[64:576]=cmd.ljust(512,b'\0')
        b[608:1632]=bytes(1024)
        f.write_bytes(b)
        test('Default')
        assert b==f.read_bytes()
        test('66',False,True)
        test('66')
        expected=cmd+(b' ' if cmd else b'')+b'fts_8720.spi66=1 spi_mt65xx.fire_fts_cs=1'
        assert f.read_bytes()==b[:64]+expected.ljust(512,b'\0')+b[576:]
        test('66')
        test('Default')
        assert f.read_bytes()==b
        for offset in [0,36,40,608,575]:
            bad=b.copy()
            bad[offset]=1
            f.write_bytes(bad)
            test('66',False)
    print('passed')
