from pathlib import Path
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED
for mode in ('Default','66'):
    with ZipFile('FireTouch-'+mode+'.zip','w',ZIP_DEFLATED) as z:
        prefix='META-INF/com/google/android/'
        i=ZipInfo(prefix+'update-binary')
        i.external_attr=0o100755<<16
        z.writestr(i,Path('mode.sh').read_text().replace('@MODE@',mode))
        z.writestr(prefix+'updater-script','# FireTouch\n')
