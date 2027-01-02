"""Compile the actual helper shader embedded by the patched Metal backend."""
import ast
from pathlib import Path
import shutil
import subprocess
import sys

video = Path('sdk/libs/video')
source = (video / 'rsx_metal_backend.m').read_text()
helper = source.split('static NSString* const kEngHelperMSL = @\n', 1)[1].split('";\n', 1)[0] + '"'
helper = helper.replace('#include "DisplayShader.inc"', (video / 'DisplayShader.inc').read_text().strip())
metal = ''.join(ast.literal_eval(line) for line in helper.splitlines() if line.strip())
assert all((' '+name+'(') in metal for name in ('eng_fullscreen_vs', 'eng_blit_fs', 'eng_depth_fs', 'seven_exposure', 'seven_preview', 'seven_lamp_depth'))
# Exercise exactly the same decision logic on the build host, without a GPU.
filter_src = metal[metal.index('struct SevenExposure'):metal.index('kernel void seven_exposure')]
Path('exposure.hpp').write_text('using uint = unsigned;\n' + filter_src.replace('device SevenExposure', 'SevenExposure'))
lamp_src = metal[metal.index('static uint seven_lamp_vote'):metal.index('kernel void seven_lamp_depth')]
Path('lights.hpp').write_text('using uint = unsigned;\n' + lamp_src)
path = Path('display.metal')
path.write_text(metal)
if sys.platform == 'darwin' and shutil.which('xcrun'):
    cmd = ['xcrun', '--sdk', 'iphoneos', 'metal']
    result = subprocess.run(cmd + ['-std=ios-metal2.4', '-c', str(path), '-o', 'display.air'],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if result.returncode:
        if not any(reason in result.stdout.lower() for reason in (
                'missing metal toolchain', 'unable to find utility "metal"', 'toolchain is not installed')):
            raise SystemExit(result.stdout)
        print('::warning::Runner lacks the Metal toolchain. Only the shader source check ran.')
    else:
        print('PASS compiled embedded iPhone display shaders')
else:
    print('Extracted display shaders. Xcode is required for offline compilation.')
