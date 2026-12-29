from pathlib import Path
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED
s=Path('fire-touch.sh').read_text()
for action in ['check','backup','install','restore']:
    binary=s.replace('action=${1:-check}\nfd=\n',f'action={action}\nfd=$2\n')
    with ZipFile(f'FireTouch-{action}.zip','w') as z:
        prefix='META-INF/com/google/android/'
        i=ZipInfo(prefix+'update-binary')
        i.external_attr=0o100755<<16
        z.writestr(i,binary,compress_type=ZIP_DEFLATED)
        z.writestr(prefix+'updater-script','# Dummy for recovery\n')
