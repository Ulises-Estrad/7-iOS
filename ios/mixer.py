"""Keep the resident sound processor's registers in locals across pure loops.

Only spans with one label, straight-line local-store math, and a single
conditional branch back to that label qualify. Calls, DMA, event waits and
branches to any other address remain original code. No arithmetic is reordered.
"""
import re

IMAGE = 'spu_0041_at_00606080'
BLOCK = re.compile(r'^(loc_[0-9A-F]{8}):\n((?:[ \t]+.*\n|\n)+)', re.M)
BRANCH = re.compile(r'^        if \((ctx->gpr\[\d+\]\._u(?:16|32)\[0\] [!=]= 0)\) goto (loc_[0-9A-F]{8});\n', re.M)
OP = re.compile(r'        (?:(?:ctx->gpr\[\d+\] = spu_\w+|spu_ls_write128)\([^;{}]*\)|/\*[^*]*\*/);')
REG = re.compile(r'ctx->gpr\[(\d+)\]')


def qualify(m):
    name, block = m.groups()
    branch = BRANCH.search(block)
    if not branch or branch[2] != name:
        return None
    body = block[:branch.start()]
    if len(body.splitlines()) < 3 or any(not OP.fullmatch(line) for line in body.splitlines()):
        return None
    # The image owns a private LS. Only those two wrappers take a context.
    rest = REG.sub('', re.sub(r'spu_ls_(?:read|write)128\(ctx,', '(', body))
    if 'ctx' in rest:
        return None
    return body, branch[1], block[branch.end():]


def promote(body, condition):
    regs = sorted(set(REG.findall(body + condition)), key=int)
    results = set(re.findall(r'ctx->gpr\[(\d+)\] = ', body))
    local = lambda text: REG.sub(r'sr\1', text)
    rows = ['    {']
    rows += [f'        u128 sr{i}=ctx->gpr[{i}];' for i in regs]
    loop, test = local(body), local(condition)
    loop = re.sub(r'spu_shufb\((sr\d+), \1, (sr\d+)\)', r'seven_shuffle_one(\1, \2)', loop)
    # Addresses are evaluated in word zero. If the ONLY full-width use of
    # a register is a single vector increment, carry a scalar address and
    # apply the accumulated modulo-32-bit delta to all lanes at loop exit.
    fixups = []
    for reg in regs:
        inc = re.compile(rf'\bsr{reg} = spu_ai\(sr{reg}, (-?\d+)\);')
        match = inc.search(loop)
        if not match or len(inc.findall(loop)) != 1:
            continue
        address = f'sr{reg}._u32[0]'
        rest = inc.sub('', loop) + test
        if re.search(rf'\bsr{reg}\b', rest.replace(address, '')):
            continue
        rows.append(f'        uint32_t addr{reg}={address};')
        loop = inc.sub(f'addr{reg}+=(uint32_t)({match[1]});',loop)
        loop, test = (x.replace(address,f'addr{reg}') for x in (loop,test))
        fixups.append(f'        sr{reg}=spu_a(sr{reg},spu_splat_u32(addr{reg}-{address}));')
    rows += ['        do {', loop.rstrip(), '        } while ('+test+');', *fixups]
    rows += [f'        ctx->gpr[{i}]=sr{i};' for i in regs if i in results]
    return '\n'.join([*rows, '    }', ''])


def specialize(source):
    changed = set()
    def rewrite(match):
        span = qualify(match)
        if not span:
            return match[0]
        body, condition, after = span
        changed.add(match[1])
        return match[1]+':\n'+promote(body,condition)+after

    source = BLOCK.sub(rewrite, source)
    required = {'loc_0000AB10','loc_0000B488','loc_00007988','loc_00002A68'}
    if not required <= changed or len(changed) != 147:
        raise ValueError(f'Unexpected audio image: {len(changed)} resident loops')
    print(f'Kept registers local in {len(changed)} resident audio loops')
    return source
