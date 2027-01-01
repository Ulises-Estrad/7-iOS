"""Exercise the shipped sound image against the scalar operations on the build host."""
from pathlib import Path
import mixer

def generate(original):
    cases=[]
    for match in mixer.BLOCK.finditer(original):
        loop=mixer.qualify(match)
        if not loop:
            continue
        body, condition, tail=loop
        # Use the real branch but cap arbitrary test inputs at three trips.
        cond=f'({condition}) && --limit'
        cases.append((match[1], 'do {\n'+body+'} while ('+cond+');',mixer.promote(body,cond)))
    assert len(cases)==147
    template=Path(__file__).with_suffix('.c').read_text()
    for key,index in (('SCALAR',1),('LOCAL',2)):
        switch='\n'.join(f'case {n}: {{ // {loop[0]}\n{loop[index]}\n}} break;'
                         for n,loop in enumerate(cases))
        template=template.replace('/* '+key+' */',switch)
    Path('test_mixer_generated.c').write_text(template.replace('LOOP_COUNT',str(len(cases))))

if __name__=='__main__':
    generate((Path('spu')/mixer.IMAGE/'spu_recomp.c').read_text())
