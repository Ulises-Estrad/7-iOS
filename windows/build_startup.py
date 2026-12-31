"""Build the measured Windows configuration with the shared startup timeline."""
from pathlib import Path
import subprocess
import sys

work = Path(sys.argv[1]).resolve()
layout = work/'analysis/display_layout983'
build = layout.parent/'display_scale974/build'
# Keep the preview-specific paint cancel and Industrial Drive fixes.
recipe = 'playtest-current-audio1213'
unit = 'results1085_ship_menu1069_ship_ppu_recomp_003'
intro = Path(__file__).resolve().parents[1]/'shared/Intro.cpp'
ninja = work/'toolkit/python-build-tools/bin/ninja.exe'
source = (layout/(unit+'.cpp')).read_bytes()
anchor = b'ctx->lr = 0x001AE2BC; func_00141060(ctx); DRAIN_TRAMPOLINE(ctx);'
assert source.count(anchor)==1
out = layout/'seven_short_start.cpp'
out.write_bytes(source.replace(anchor,anchor+b'\n        SevenIntro(vm_read32(ctx->gpr[29]+0x28));')
                .replace(b'#include "ppu_recomp.h"', b'#include "ppu_recomp.h"\n#include "' + intro.as_posix().encode() + b'"',1))
text=(layout/(recipe+'.ninja')).read_text()
text=text.replace(unit+'.cpp',out.name).replace(unit+'.obj','seven_short_start.obj')
text=text.replace(recipe+'.exe','Seven-optimized.exe')
net=next(layout.glob('*1212_e3580d036ceb*net_disc.cpp'))
forced=b'count>16 ? DiscOneRows+16 : candidates[rng%size]'
assert net.read_bytes().count(forced)==1 and net.name in text
(layout/'seven_music.cpp').write_bytes(net.read_bytes().replace(forced,b'candidates[rng%size]'))
text=text.replace(net.name,'seven_music.cpp').replace(net.stem+'.obj','seven_music.obj')
custom=layout/'seven_short_start.ninja'
custom.write_text(text)
subprocess.run([ninja,'-j','2','-f',custom,'layout983/Seven-optimized.exe'],cwd=build,check=True)
