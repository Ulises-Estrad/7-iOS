"""Specialize the three gain loops and extract the unmodified reference jobs."""
import hashlib
import re
from pathlib import Path

IMAGE = 'spu_0023_at_00571300'
PREFIX = IMAGE + '_spu_func_000'
DIGESTS = {
    '03730': 'e028a40896e13f1c', '03600': 'ab45ef33fa213b4e',
    '03448': 'e9922cea02b8945f', '03724': '789c064f510e7aa6',
    '035F8': '634c35abb07a8bec',
}
HOOKS = {
    '03730': 'seven_envelope_ramp(ctx,1)',
    '03600': 'seven_envelope_ramp(ctx,0)',
    '03448': 'seven_envelope_gain(ctx)',
}


def prepare(source):
    cases = []
    for pc, expected in DIGESTS.items():
        signature = 'void ' + PREFIX + pc + '(spu_context* ctx) {'
        if source.count(signature) != 1:
            raise ValueError(f'Unexpected gain block {pc}')
        body = source.split(signature + '\n', 1)[1].split('\n}', 1)[0]
        if hashlib.sha256(body.encode()).hexdigest()[:16] != expected:
            raise ValueError(f'Changed gain block {pc}')
        ref = re.sub('g_spu_trampoline_fn = ' + PREFIX + r'([0-9A-F]+); return;',
                     r'return 0x\1;', body)
        assert 'g_spu_trampoline_fn' not in ref
        cases.append('case 0x' + pc + ': {\n' + ref + '\n    }')
        if pc in HOOKS:
            source = source.replace(signature, signature + '\n        (void)' + HOOKS[pc] + ';')
    test = Path(__file__).with_name('test_envelope.c').read_text()
    Path('test_envelope_generated.c').write_text(test.replace('/* LIFTED */', '\n'.join(cases)))
    return source.replace('#include "SevenSPU.h"', '#include "SevenSPU.h"\n#include "SevenEnvelope.h"')
