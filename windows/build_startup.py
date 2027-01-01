"""Build the measured Windows configuration with the shared startup timeline."""
from pathlib import Path
import subprocess
import sys

work = Path(sys.argv[1]).resolve()
layout = work/'analysis/display_layout983'
build = layout.parent/'display_scale974/build'
# Keep the preview-specific paint cancel and Industrial Drive fixes.
recipe = 'playtestreflection-fixed-view-split-rows1228'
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
music=net.read_bytes().replace(forced,b'candidates[rng%size]')
lookup=b'bool rr7_net_disc_lookup_text(ppu_context* ctx)'
hook=b'    if (lookup_ufra_invitation(ctx)) return true;'
assert music.count(lookup)==music.count(hook)==1
music=music.replace(lookup,(intro.parent/'DiscHelp.inc').read_bytes()+b'\n'+lookup)
music=music.replace(hook,b'    if (lookup_disc_help(ctx)) return true;\n'+hook)
(layout/'seven_music.cpp').write_bytes(music)
text=text.replace(net.name,'seven_music.cpp').replace(net.stem+'.obj','seven_music.obj')
# Layer the tested preview fixes onto the later split-row renderer, without
# overwriting objects or the archive used to reproduce the benchmark.
preview=(layout/'playtest-current-audio1213.ninja').read_text()
def link_inputs(graph,target):
    return next(l for l in graph.splitlines() if l.startswith('build layout983/'+target+'.exe:')).split()
old=link_inputs(preview,'playtest-current-audio1213')
current=link_inputs(text,'Seven-optimized')
for suffix in ('000.obj','010.obj'):
    corrected=next(x for x in old if 'body-color-cancel1213' in x and x.endswith(suffix))
    original=next(x for x in current if x.endswith(('ppu_recomp_'+suffix,'ppu_recomp_'+suffix.replace('.obj','.cpp.obj'))))
    before='build layout983/Seven-optimized.exe:'
    pos=text.index(before)
    text=text[:pos]+text[pos:].replace(' '+original+' ',' '+corrected+' ',1)
    if 'build '+corrected+':' not in text:
        rule=preview[preview.index('build '+corrected+':'):].split('\n\n',1)[0]
        text+='\n\n'+rule+'\n\n'
renderer=recipe+'3558df9c_renderer'
src=(layout/(renderer+'.c')).read_bytes()
for before,after in [(b'nitrous-current-scene1126.inc',b'nitrous-industrial-grade1213.inc'),
                     (b'_u==2 && dr->fp_addr==0x043e3e81u && rr7_boost_scene_unit(dr,0)',
                      b'_u == 2 && rr7_boost_transition_grade(dr) && rr7_boost_scene_unit(dr, 0)')]:
    assert src.count(before)==1
    src=src.replace(before,after)
(layout/'seven_renderer.c').write_bytes(src)
overlay=(layout/(renderer+'-overlay.json')).read_text()
assert renderer+'.c' in overlay
(layout/'seven_renderer-overlay.json').write_text(overlay.replace(renderer+'.c','seven_renderer.c'))
text=text.replace(renderer,'seven_renderer').replace(recipe+'.a','seven_runtime.a')
custom=layout/'seven_short_start.ninja'
custom.write_text(text)
subprocess.run([ninja,'-j','2','-f',custom,'layout983/Seven-optimized.exe'],cwd=build,check=True)
