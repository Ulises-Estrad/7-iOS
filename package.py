"""Assemble an unsigned device IPA with the owner's local game data."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import struct
import zipfile

APP = "Payload/Seven.app/"
ROOT = Path(__file__).resolve().parent


def required():
    items = re.findall(r'@"([^"]+)": @\((\d+)ULL\)', (ROOT / 'ios/main.m').read_text())
    if len(items) != 26:
        raise ValueError("Unexpected game manifest")
    return {name: int(size) for name, size in items}


def disc_files(directory):
    catalog = directory/'tracks.json'
    entries = json.loads(catalog.read_text(encoding='utf-8-sig'))['tracks']
    files = [row['file'] for row in entries]
    if len(files) != 40 or len(set(files)) != 40 or any(
            Path(f).name != f or not f.endswith('.wav') for f in files):
        raise ValueError("Invalid Net Disc 2 manifest")
    return {APP+'data/Net Disc 2/'+f: directory/f for f in files+['tracks.json']}


def pack_data(data, partial, disc=None):
    manifest = required()
    for name, size in manifest.items():
        source = data / name
        if not source.is_file() or source.stat().st_size != size:
            raise ValueError(f"Missing or mismatched file: {source}")
    with zipfile.ZipFile(partial, 'x', zipfile.ZIP_DEFLATED, compresslevel=1) as out:
        for name in manifest:
            print(name, flush=True)
            out.write(data / name, APP + 'data/' + name)


        if disc:
            for name, path in disc_files(disc).items():
                out.write(path,name)


def check_storage(info):
    if info.get("UIFileSharingEnabled") is not True:
        raise ValueError("Paired USB diagnostics need file sharing")
    if info.get("LSSupportsOpeningDocumentsInPlace") or info.get("UISupportsDocumentBrowser"):
        raise ValueError("This runtime exposes its Documents folder to the iOS Files app")


def add_icons(out, info):
    # The code-only build can be repackaged with the selected art on Windows.
    common = ['AppIcon20x20', 'AppIcon29x29', 'AppIcon40x40']
    for suffix, sizes in [('', ['AppIcon60x60']), ('~ipad', ['AppIcon76x76', 'AppIcon83.5x83.5'])]:
        info['CFBundleIcons' + suffix] = {
            'CFBundlePrimaryIcon': {'CFBundleIconFiles': common + sizes}
        }
    files = [name + scale + '.png' for name in common + ['AppIcon60x60'] for scale in ('@2x', '@3x')]
    files.extend(['AppIcon76x76~ipad.png', 'AppIcon76x76@2x~ipad.png', 'AppIcon83.5x83.5@2x~ipad.png'])
    for name in files:
        out.write(ROOT / 'icons' / name, APP + name, compress_type=zipfile.ZIP_STORED)
    out.writestr(APP + 'Info.plist', plistlib.dumps(info, fmt=plistlib.FMT_BINARY))


def finish(code, partial, destination, disc=None):
    expected = {APP+'data/'+name: size for name, size in required().items()}
    if disc:
        expected.update({name: path.stat().st_size for name,path in disc_files(disc).items()})
    with zipfile.ZipFile(code) as z, zipfile.ZipFile(partial, 'a') as out:
        if {i.filename: i.file_size for i in out.infolist()} != expected:
            raise ValueError("Incomplete data staging file")
        info = plistlib.loads(z.read(APP+'Info.plist'))
        check_storage(info)
        exe = z.read(APP+info['CFBundleExecutable'])
        if struct.unpack_from('<II', exe) != (0xfeedfacf, 0x100000c):
            raise ValueError("Expected arm64 Mach-O")
        for name in [b'_ppu_run', b'_seven_start', b'_ppu_recomp_register', b'_rr7_spu_register_all']:
            if name not in exe:
                raise ValueError(f"Game code missing: {name!r}")
        add_icons(out, info)
        for item in z.infolist():
            if item.is_dir() or item.filename == APP+'Info.plist':
                continue
            if not item.filename.startswith(APP) or '..' in Path(item.filename).parts or item.filename in expected:
                raise ValueError(item.filename)
            out.writestr(item, z.read(item))
    with zipfile.ZipFile(partial) as check:
        check_storage(plistlib.loads(check.read(APP+'Info.plist')))
        bad = check.testzip()
        if bad:
            raise ValueError(f'CRC failed: {bad}')
        if not check.getinfo(APP+'Seven').external_attr >> 16 & 0o111:
            raise ValueError('Executable mode missing')
    with partial.open('rb') as f:
        digest = hashlib.file_digest(f, 'sha256').hexdigest()
    os.replace(partial, destination)
    print(destination, destination.stat().st_size, digest)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('code', type=Path)
    parser.add_argument('data', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--disc', type=Path, help='Local Net Disc 2 folder with tracks.json and WAVs')
    args = parser.parse_args()
    if args.output.exists():
        raise FileExistsError(args.output)
    temp = args.output.with_suffix('.ipa.partial')
    pack_data(args.data, temp, args.disc)
    finish(args.code, temp, args.output, args.disc)
