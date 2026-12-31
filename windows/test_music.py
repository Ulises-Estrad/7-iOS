"""Run the portable title and music checks on the Windows development machine."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tarfile
import tempfile

root = Path(__file__).resolve().parents[1]
game = Path(sys.argv[1]).resolve()
work = Path(sys.argv[2]).resolve()
cc = next((work/'toolkit').glob('llvm-mingw*/bin/clang++.exe'))
catalog = json.loads((game/'Net Disc 2/tracks.json').read_text(encoding='utf-8-sig'))
rows = (root/'shared/rr7_net_disc_metadata.inc').read_text(encoding='utf-8-sig').splitlines()
assert len(rows) == len(catalog['tracks']) == 40
for track in catalog['tracks']:
    values = (track['title'], track.get('menu_artist') or track['artist'], track['description'])
    assert any(all(json.dumps(v, ensure_ascii=False) in row for v in values) for row in rows)
with tempfile.TemporaryDirectory() as tmp:
    t = Path(tmp)
    with tarfile.open(root/'ios/workloads.tar.gz') as archive:
        (t/'ppu_recomp.h').write_bytes(archive.extractfile('ppu/ppu_recomp.h').read())
    (t/'startup.bin').write_bytes((work/'asset_analysis/samples/StartMenu/Obj_StartMenu.bin').read_bytes())
    subprocess.run([cc,'-O1','-static','-std=c++20','-I'+str(root/'shared'),'-I.',
                    root/'windows/test_music.cpp','-o','test.exe'],cwd=t,check=True)
    subprocess.run([t/'test.exe'], cwd=t, check=True, timeout=90,
                   env={**os.environ, 'PS3_VFS_ROOT':str(game)})
