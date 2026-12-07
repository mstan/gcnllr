# SPDX-License-Identifier: MIT
"""Stage CPython's application-local Windows runtime for the player launcher."""
import argparse,hashlib,json,shutil,urllib.request,zipfile
from pathlib import Path,PurePosixPath

VERSION='3.12.5'
ARCHIVE='python-'+VERSION+'-embed-amd64.zip'
URL='https://www.python.org/ftp/python/'+VERSION+'/'+ARCHIVE
# CPython's published SPDX package checksum.
SHA256='54d4a758fbc87bd425a32b2f390077e6e8c2c0155d9907739240322ee84e44ab'

def stage(destination,cache):
    destination=Path(destination);cache=Path(cache);cache.mkdir(parents=True,exist_ok=True)
    archive=cache/ARCHIVE
    if not archive.exists():
        pending=archive.with_suffix('.pending')
        with urllib.request.urlopen(URL) as source,pending.open('xb') as target:shutil.copyfileobj(source,target)
        if hashlib.sha256(pending.read_bytes()).hexdigest()!=SHA256:raise ValueError('Bundled runtime download hash differs')
        pending.replace(archive)
    if hashlib.sha256(archive.read_bytes()).hexdigest()!=SHA256:raise ValueError('Bundled runtime archive hash differs')
    destination.mkdir(parents=True,exist_ok=True)
    with zipfile.ZipFile(archive) as package:
        for info in package.infolist():
            name=PurePosixPath(info.filename)
            if name.is_absolute() or '..' in name.parts or '\\' in info.filename:raise ValueError('Invalid runtime member')
            if not info.is_dir():
                path=destination.joinpath(*name.parts);path.parent.mkdir(parents=True,exist_ok=True)
                with package.open(info) as source,path.open('wb') as target:shutil.copyfileobj(source,target)
    # Isolated from the player's installed Python, registry, site and PYTHONPATH.
    (destination/'python312._pth').write_text('python312.zip\n.\n../tools\n',encoding='ascii')
    files={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in destination.iterdir() if p.is_file() and p.name!='runtime.json'}
    (destination/'runtime.json').write_text(json.dumps({'version':VERSION,'archive_sha256':SHA256,'files':files},indent=2)+'\n')
    return destination

def verify(destination):
    destination=Path(destination);receipt=json.loads((destination/'runtime.json').read_text())
    if receipt['archive_sha256']!=SHA256:raise ValueError('Unqualified bundled runtime')
    if set(receipt['files'])!={p.name for p in destination.iterdir() if p.is_file() and p.name!='runtime.json'}:raise ValueError('Bundled runtime member set differs')
    for name,expected in receipt['files'].items():
        if Path(name).name!=name or hashlib.sha256((destination/name).read_bytes()).hexdigest()!=expected:raise ValueError('Bundled runtime content differs')
    for name in ('python.exe','pythonw.exe','python312.dll','python312.zip','LICENSE.txt','python312._pth'):
        if name not in receipt['files']:raise ValueError('Incomplete bundled runtime: '+name)


def copy_runtime(source,destination):
    """Copy the verified player runtime without the archive's signing catalog.

    python.cat describes the upstream archive's signed file set; the player
    runtime includes a deliberately adjusted isolated search path. The catalog
    is not loaded by Python and is not a player runtime dependency.
    """
    source=Path(source);destination=Path(destination)
    verify(source)
    if destination.exists():raise ValueError('Preserve existing player runtime staging')
    receipt=json.loads((source/'runtime.json').read_text())
    omitted=[name for name in ('python.cat',) if name in receipt['files']]
    files={name:value for name,value in receipt['files'].items() if name not in omitted}
    destination.mkdir(parents=True)
    for name in files:shutil.copy2(source/name,destination/name)
    receipt['files']=files
    receipt['omitted_archive_members']=omitted
    (destination/'runtime.json').write_text(json.dumps(receipt,indent=2)+'\n')
    verify(destination)
    return destination

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--destination',type=Path,required=True);parser.add_argument('--cache',type=Path,required=True)
    args=parser.parse_args();stage(args.destination,args.cache);verify(args.destination)
