from pathlib import Path
import mixer
import envelope
import tarfile
import hashlib
import subprocess
import sys

archive = Path('../ios/workloads.tar.gz')
if hashlib.sha256(archive.read_bytes()).hexdigest() != '632da5ac3e585f225611a46000362d2c7c4f7ceec111520bdc16331f25647f79':
    raise ValueError('Unexpected PPU or SPU source archive')
with tarfile.open(archive) as tar:
    for member in tar:
        if not member.isfile() or '..' in Path(member.name).parts or not member.name.startswith(('ppu/', 'spu/')):
            raise ValueError(member.name)
        tar.extract(member)
for p in Path('spu').glob('*/spu_recomp.*'):
    source=p.read_text().replace('../../runtime/spu/', '')
    if p.suffix=='.c':
        header='#include "spu_helpers.h"'
        assert source.count(header)==1,p
        source=source.replace(header,header+'\n#include "SevenSPU.h"')
        if p.parent.name==envelope.IMAGE:
            source=envelope.prepare(source)
        if p.parent.name==mixer.IMAGE:
            import test_mixer
            test_mixer.generate(source)
            source=mixer.specialize(source)
            source=source.replace('#include "SevenSPU.h"', '#include "SevenSPU.h"\n#include "SevenMixer.h"')
    p.write_text(source)
p = Path('spu/spu_workloads.c')
s = p.read_text()
start = s.index('    if (rr7_dsp_fma_enabled())')
end = s.index('    spu_begin_image(0);', start)
s = s[:start] + s[s.index('    spu_begin_image(42); spu_', start):end].replace('    }\n', '') + s[end:]
p.write_text(s)
subprocess.run([sys.executable, 'sdk/tools/gen_hle_nids.py', '--out', 'ppu_hle_nids.cpp', '--all'], check=True)
host = Path('../windows/host')
font = (host/'font_overrides.cpp').read_text().replace('../toolkit/ps3recomp/', 'sdk/')
font = font.replace('#include <ps3emu/vm_mutation.h>', '')
# The entire iOS guest mapping is writable from creation.
font = font[:font.index('#ifdef _WIN32', font.index('void initialize_ft('))] + font[font.index('    uint32_t lib=base+32u'):]
Path('font_overrides.cpp').write_text(font)
Path('dmux_overrides.cpp').write_text((host/'dmux_overrides.cpp').read_text())
Path('media_trace.h').write_text((host/'media_trace.h').read_text().replace('<windows.h>', '"win32_compat.h"'))
s = Path('sdk/templates/project/main.cpp').read_text()
s = s.replace('int main(int argc, char** argv)', '''extern "C" void cellVideoOut_set_resolution(uint8_t);
extern "C" void rr7_register_font_overrides();
extern "C" void rr7_register_hle_overrides();
extern "C" void rr7_register_pamf_overrides();
extern "C" void rr7_register_dmux_overrides();
extern "C" void rr7_register_vdec_overrides();
extern "C" void rr7_register_adec_overrides();
extern "C" void rr7_register_atrac_overrides();
extern "C" void vm_write_bytes(uint64_t addr, const void *source, uint32_t length) {
    uint32_t offset = static_cast<uint32_t>(addr);
    if (offset < ppu_vm_size && length <= ppu_vm_size - offset)
        memcpy(vm_base + offset, source, length);
}
extern "C" int seven_start(int argc, char** argv)''')
s = s.replace('    lv2_init_syscalls();', '''    // Same guest video mode as windows/host/main.cpp, independent of the
    // phone's native canvas and the world-only resolution scale.
    cellVideoOut_set_resolution(1);
    rr7_register_hle_overrides();
    rr7_register_font_overrides();
    rr7_register_pamf_overrides();
    rr7_register_dmux_overrides();
    rr7_register_vdec_overrides();
    rr7_register_adec_overrides();
    rr7_register_atrac_overrides();
    lv2_init_syscalls();''')
s = s.replace('    vm_base = (uint8_t*)calloc(1, 0xE0000000u);', """    void *mapping = mmap(nullptr, 0xE0000000ULL, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANON, -1, 0);
    vm_base = mapping == MAP_FAILED ? nullptr : static_cast<uint8_t*>(mapping);""")
def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(old)
    return text.replace(old, new)

s = replace_once(s, 'int rsx_ok = (rsx_backend_init(WINDOW_WIDTH, WINDOW_HEIGHT, title) == 0);',
                 'int rsx_ok = 1;')
s = replace_once(s, '            cellGcmTickVBlank();', '            SevenTick();\n            cellGcmTickVBlank();')
s = replace_once(s, '    ppu_guest_call(opd, a0, a1, a2, a3, a4, a5, a6, a7);',
                 '''    static std::atomic_uint count{0};
    const unsigned n = count.fetch_add(1, std::memory_order_relaxed);
    if (n < 4) SevenLog("graphics callback %u OPD=0x%08X", n, opd);
    ppu_guest_call(opd, a0, a1, a2, a3, a4, a5, a6, a7);''')
# Ticks only set pending bits. RR7 blocks on a vblank semaphore before
# another HLE call can deliver the interrupt.
s = replace_once(s, '            cellGcmTickFlip();', '            cellGcmTickFlip();\n            ppu_gcm_pump();')
s = replace_once(s, """ else if (fc == 0) {
                rsx_backend_present();
            }""", '')
s = replace_once(s, '    uint32_t entry = ppu_load_elf', '    SevenLog("guest memory ready");\n    uint32_t entry = ppu_load_elf')
s = replace_once(s, '    derive_vfs_root(argv[1]);', """    derive_vfs_root(argv[1]);
    char path[1024];
    snprintf(path, sizeof path, "%s/PS3_GAME/PARAM.SFO", ppu_vfs_root);
    cellGame_init_from_paramsfo(path);
    SevenLog("ELF ready, registering guest functions");""")
s = replace_once(s, '    CreateThread(NULL, 4u * 1024 * 1024, frame_clock, NULL, 0, NULL);',
                 """    if (SevenInitMetal() != 0) return 3;
    if (!CreateThread(NULL, 4u * 1024 * 1024, frame_clock, NULL, 0, NULL)) {
        SevenLog("frame clock creation failed");
        return 4;
    }
    SevenLog("dispatching entry 0x%08X", entry);""")
# The FIFO decoder can discover a flip after the first pending check.
# Retire its bit now, as in the Windows clock, to avoid a second present.
s = replace_once(s, 'if (fc != last_flip) {', 'if (fc != last_flip) {\n                cellGcm_take_flip_pending();')
s = replace_once(s, '        Sleep(4);\n        ULONGLONG now = GetTickCount64();',
                 '        uint64_t now = SevenWaitPut(next_tick);')
s = replace_once(s, 'ULONGLONG next_tick = GetTickCount64();',
                 'uint64_t next_tick = seven_now_ns(); unsigned phase=0;')
s = replace_once(s, 'next_tick += 16;', 'next_tick = seven_next_tick(next_tick,&phase);')
s = replace_once(s, '(long long)(now - next_tick) >= 0 && fired < 240', 'now >= next_tick && fired < 3')
s = replace_once(s, 'fired >= 240) next_tick = now;',
                 'fired >= 3 && next_tick <= now) next_tick = seven_next_tick(now,&phase);')
# The clock is a permanent native thread. Metal allocates autoreleased
# descriptors and compiler temporaries while decoding, before the per-submit pool.
if s.count("cellGcm_rsx_process_fifo();") != 2:
    raise ValueError("clock drain sites changed")
s = s.replace("cellGcm_rsx_process_fifo();", "SevenProcessFIFO();")
Path('boot.cpp').write_text("""#include <sys/mman.h>
#include <atomic>
extern "C" void SevenLog(const char *, ...);
extern "C" int SevenInitMetal(void);
extern "C" void SevenTick(void);
#include "SevenClock.h"
extern "C" uint64_t SevenWaitPut(uint64_t);
extern "C" void ppu_gcm_pump(void);
extern "C" void SevenProcessFIFO(void);
extern "C" void cellGame_init_from_paramsfo(const char *);
""" + s)

# Hook only after the startup task has loaded its private SWG resource.
unit = Path('ppu/ppu_recomp.cpp_003.cpp')
call = b'ctx->lr = 0x001AE2BC; func_00141060(ctx); DRAIN_TRAMPOLINE(ctx);'
unit.write_bytes(b'extern "C" void SevenIntro(unsigned);\n' + replace_once(
    unit.read_bytes(), call, call + b'\n        SevenIntro(vm_read32(ctx->gpr[29] + 0x28));'))


Path('AtracSource.h').write_bytes((host/'AtracSource.h').read_bytes())
for kind in ['adec', 'vdec', 'atrac']:
    name = kind + '_overrides.cpp'
    Path(name).write_text((host / name).read_text())
with Path('atrac_overrides.cpp').open('a') as decoder:
    decoder.write('\n#include "rr7_stock_music.inc"\n')
ff = (host/'ffmpeg9_runtime.h').read_text()
ff = ff.replace('name=nullptr;', 'name=&::name;')
start = ff.index('    void load()')
end = ff.index('inline Api& api()')
ff = ff[:start] + '''    void load() {
        ready = avcodec_version() == LIBAVCODEC_VERSION_INT &&
                avutil_version() == LIBAVUTIL_VERSION_INT &&
                swscale_version() == LIBSWSCALE_VERSION_INT;
        error = ready ? nullptr : "FFmpeg version mismatch";
    }
};
''' + ff[end:]
Path('ffmpeg9_runtime.h').write_text(ff)

# RR7 BC7C8: publish the actual guest commands and let the ticker read
# them before DrawThread can overwrite the old bank's linking JUMP.
unit = Path('ppu/ppu_recomp.cpp_001.cpp')
import json
shared = Path(__file__).resolve().parents[1]/'shared'
for num, hooks in json.loads((shared/'music_hooks.json').read_text()).items():
    path=Path(f'ppu/ppu_recomp.cpp_{int(num):03d}.cpp')
    text=path.read_bytes().decode('latin1').replace('\r','')
    text=replace_once(text,'#include "ppu_recomp.h"', '#include "ppu_recomp.h"\n#include "rr7_net_disc.h"')
    for fn, changes in hooks.items():
        marker='void func_'+fn+'(ppu_context* ctx) {'
        start=text.index(marker)+len(marker)
        end=text.index('\n}',start)
        lines=text[start:end].splitlines()
        for pos,count,body in reversed(changes):
            lines[pos:pos+count]=body.splitlines()
        text=text[:start]+'\n'.join(lines)+text[end:]
    path.write_bytes(text.encode('latin1'))

raw = unit.read_bytes()
# Windows ready1024. Retain the original non-due and unfinished paths.
a = raw.index(b'loc_000BDD94:')
b = raw.index(b'ctx->lr = 0x000BDDA8; func_000BC7C8(ctx);', a)
old = b'if ((!((ctx->cr >> 0) & 2))) goto loc_000BDC40;'
assert raw[a:b].count(old)==1
raw = raw[:a] + raw[a:b].replace(old,b"""if ((!((ctx->cr >> 0) & 2)) &&
            !seven_ready_label(ctx->thread_id,ctx->gpr[9],ctx->gpr[0]))
            goto loc_000BDC40;""") + raw[b:]
# Windows ready-wait 1037. Read the actual fence again on a due frame.
start=raw.index(b'loc_000BDC28:')
line=b'ctx->gpr[0] = vm_read32(ctx->gpr[9] + 0x0);'
pos=raw.index(line,start)+len(line)
raw=raw[:pos]+b"""
        if (!ctx->gpr[0] && ctx->thread_id==1 && (ctx->cr & (2u<<12)) && ctx->gpr[9]==0x20000800u) {
            const auto limit=std::chrono::steady_clock::now()+std::chrono::milliseconds(1);
            do {
                std::this_thread::sleep_for(std::chrono::microseconds(100));
                ctx->gpr[0]=vm_read32(0x20000800u);
            } while (!ctx->gpr[0] && std::chrono::steady_clock::now()<limit);
        }""" +raw[pos:]
anchor = raw.index(b'ctx->lr = 0x000BC848; func_003A7154(ctx);')
begin = raw.index(b'vm_write32(ctx->gpr[3] + 0x0, ctx->gpr[0]);', anchor)
label = b'vm_write32(ctx->gpr[11] + 0x0, ctx->gpr[0]);'
end = raw.index(label, begin) + len(label)
assert 0 < begin-anchor < 1600 and end-begin < 300
unit.write_bytes(b"""#include "SevenReady.h"
#include <chrono>
#include <thread>
extern "C" void SevenScene(unsigned);
extern "C" void SevenBeginPut(void);
extern "C" unsigned SevenDiscSession(void);
extern "C" int SevenEndPut(unsigned);
extern "C" void SevenLog(const char *, ...);
""" + raw[:begin] + b"""{
        const unsigned put = (unsigned)ctx->gpr[0];
        const auto submitted=std::chrono::steady_clock::now();
        const auto activeAtPut=seven_thread_cpu_ns();
        SevenBeginPut();
        SevenScene(vm_read32(0x103996e4));
        """ + raw[begin:end] + b"""
        int consumed = SevenEndPut(put);
        static thread_local unsigned frames, timeouts, count;
        static thread_local double sum, maximum;
        const auto released=std::chrono::steady_clock::now();
        using SevenMs=std::chrono::duration<double,std::milli>;
        const double ms=SevenMs(released-submitted).count();
        // Split actual bank retire latency from everything the guest did
        // since release of its previous bank, including its own waits.
        static thread_local std::chrono::steady_clock::time_point previous;
        static thread_local unsigned visit, n, slow, sampled;
        static thread_local uint64_t priorCPU, activeNS;
        const auto activeAtRelease=seven_thread_cpu_ns();
        static thread_local double guest, wait, highGuest, highWait;
        const unsigned session=SevenDiscSession();
        if (visit!=session) {
            visit=session;
            n=slow=sampled=0;
            activeNS=0;
            guest=wait=highGuest=highWait=0;
        } else if (session) {
            const double work=SevenMs(submitted-previous).count();
            if (priorCPU && activeAtPut>=priorCPU) {
                activeNS+=activeAtPut-priorCPU;
                ++sampled;
            }
            guest+=work;
            wait+=ms;
            if (work>highGuest) highGuest=work;
            if (ms>highWait) highWait=ms;
            slow+=work+ms>1000./60.;
            if (++n==120) {
                SevenLog("bank stream=%u visit=%u n=%u guest=%.2f wait=%.2f maxGuest=%.2f maxWait=%.2f overCPU=%u cpuSamples=%u threadMs=%.2f",
                         session&255u,session>>8,n,guest/n,wait/n,highGuest,highWait,slow,
                         sampled,sampled ? double(activeNS)/sampled/1e6 : 0.);
                n=slow=sampled=0;
                activeNS=0;
                guest=wait=highGuest=highWait=0;
            }
        }
        previous=released;
        priorCPU=activeAtRelease;
        sum+=ms;
        if (ms>maximum) maximum=ms;
        ++count;
        ++frames;
        if ((!consumed && ++timeouts <= 3) || frames == 1 || (frames <= 36000 && frames % 300 == 0)) {
            SevenLog("publication=%u put=%08X consumed=%d timeouts=%u menu=%u waitMs=%.3f peakWaitMs=%.3f",
                     frames, put, consumed, timeouts, (unsigned)vm_read32(0x103996E4),sum/count, maximum);
            count=0;
            sum=maximum=0;
        }
        }""" + raw[end:])

# Same SWG entry point and text lookup as the Windows guest.
for number, anchor, redirect in [
    (2, b'void func_0013A6E4(ppu_context* ctx) {', b'if (SevenGraphicsText(ctx)) return;'),
    (8, b'if ((!((ctx->cr >> 0) & 2))) goto loc_0036C148;', b'if (SevenGraphicsDraw(ctx)) goto loc_0036C148;'),
]:
    path = Path(f'ppu/ppu_recomp.cpp_{number:03d}.cpp')
    raw = path.read_bytes()
    assert raw.count(anchor) == 1
    inc = b'#include "ppu_recomp.h"'
    decl = b'\nextern "C" bool SevenGraphicsText(ppu_context*);\nextern "C" bool SevenGraphicsDraw(ppu_context*);\n'
    path.write_bytes(raw.replace(inc, inc + decl, 1).replace(anchor, anchor + b'\n        ' + redirect))

# The Windows scripts update loaded SWG resources, then dispatch the original
# interpreter. Keep the help cache keys in sync with text lookup.
def hook(number, declarations, replacements):
    path = Path(f'ppu/ppu_recomp.cpp_{number:03d}.cpp')
    text = path.read_bytes().decode('latin1').replace('\r', '')
    text = replace_once(text, '#include "ppu_recomp.h"', '#include "ppu_recomp.h"\n'+declarations)
    for anchor, code in replacements:
        text = replace_once(text, anchor, anchor+'\n        '+code)
    path.write_bytes(text.encode('latin1'))

hook(3, 'extern "C" unsigned SevenGraphicsHelpKey(unsigned);', [
    ('ctx->lr = 0x001AAA48; func_0040B74C(ctx); DRAIN_TRAMPOLINE(ctx);',
     'ctx->gpr[3]=SevenGraphicsHelpKey(uint32_t(ctx->gpr[3]));')])
hook(8, 'void rr7_single_player_swg(ppu_context*);', [
    ('void func_0036C520(ppu_context* ctx) {','rr7_single_player_swg(ctx);')])
hook(7, '''void rr7_single_player_push(ppu_context*);
void rr7_single_player_string(ppu_context*);
bool rr7_skip_hidden_row(ppu_context*,bool);''', [
    ('loc_0036A4CC:\n        ctx->gpr[3] = ctx->gpr[31] | ctx->gpr[31];\n        ctx->lr = 0x0036A4D4; func_00369940(ctx); DRAIN_TRAMPOLINE(ctx);',
     'rr7_single_player_string(ctx);'),
    ('ctx->lr = 0x0036A674; func_00369940(ctx); DRAIN_TRAMPOLINE(ctx);',
     'if (ctx->gpr[3] && (ctx->gpr[3]<=9 || ctx->gpr[3]==99 || ctx->gpr[3]==100)) rr7_single_player_push(ctx);')])
path=Path('ppu/ppu_recomp.cpp_007.cpp')
text=path.read_bytes().decode('latin1')
for name, down in [('func_0036AF64','true'),('func_0036AFA8','false')]:
    start = text.index('void '+name+'(ppu_context* ctx) {')
    end = text.index('\n}',start)
    part = text[start:end]
    part = replace_once(part, '{', '''{
        const uint64_t receiver = ctx->gpr[3];
        static thread_local bool repeating = false;
        const bool skip = !repeating && rr7_skip_hidden_row(ctx, '''+down+''');''')
    part = replace_once(part, '        return;', '''        if (skip) {
            repeating = true;
            ctx->gpr[3] = receiver;
            '''+name+'''(ctx);
            repeating = false;
        }
        return;''')
    text=text[:start]+part+text[end:]
path.write_bytes(text.encode('latin1'))

hook(3, 'extern "C" void SevenOptionsManager(unsigned);', [
    ('void func_001BF42C(ppu_context* ctx) {',
     'if (ctx->lr==0x00288A50) SevenOptionsManager(uint32_t(ctx->gpr[3]));')])

hook(3, 'extern "C" unsigned SevenOptionSound(unsigned);', [
    ('void func_001AAF28(ppu_context* ctx) {',
     'ctx->gpr[3]=SevenOptionSound(unsigned(ctx->gpr[3]));')])

# 391B18 receives the audio event and copies the ready 7.1 block.
path=Path('ppu/ppu_recomp.cpp_008.cpp')
s=path.read_bytes().decode('latin1')
s=replace_once(s,'#include "ppu_recomp.h"', '#include "ppu_recomp.h"\nextern "C" int SevenWriteAudio(uint64_t,uint64_t,uint64_t);\nextern "C" void SevenAudioStage(unsigned);')
# Monotonic phase boundaries, once per real game audio job. Neither
# queue, worker signaling, nor the guest's own timer is replaced.
for phase, token in enumerate(('ctx->lr = 0x00391B60;', 'ctx->lr = 0x00391B70; func_003903B8(ctx); DRAIN_TRAMPOLINE(ctx);',
                               'goto loc_00391B98;', 'ctx->lr = 0x00391C08; func_0038FF14(ctx); DRAIN_TRAMPOLINE(ctx);')):
    marker=f'SevenAudioStage({phase});'
    s=replace_once(s,token,marker+'\n        '+token if phase==0 else token+'\n        '+marker)
s=replace_once(s,'ctx->lr = 0x00391BFC; func_004023F8(ctx); DRAIN_TRAMPOLINE(ctx);',
    "ctx->lr = 0x00391BFC;\n        if (!SevenWriteAudio(ctx->gpr[3],ctx->gpr[4],ctx->gpr[5])) { func_004023F8(ctx); DRAIN_TRAMPOLINE(ctx); }")
path.write_bytes(s.encode('latin1'))

# The slot table constructed at 38FC2C has parallel 0x190, 0x90 and
# 0x60 arrays. Validate the index *before* multiplying it at 38F840.
hook(8, 'extern "C" void SevenLog(const char*, ...);', [
    ('void func_0038ECA0(ppu_context* ctx) {', '''{
        const unsigned index=unsigned(ctx->gpr[3]);
        const unsigned manager=vm_read32(ctx->gpr[2]-0x6B9C);
        const unsigned count=manager ? vm_read32(manager+0x68) : 0;
        const unsigned base=manager ? vm_read32(manager+0xB0) : 0;
        const unsigned data=manager ? vm_read32(manager+0xB8) : 0;
        if (index>=count || !base || !data || index>=0x10000u ||
            !vm_read32(base+index*0x190+0x188)) {
            static unsigned logged;
            if (__atomic_fetch_add(&logged,1,__ATOMIC_RELAXED)<8)
                SevenLog("invalid event slot index=%u count=%u table=%08X data=%08X",index,count,base,data);
            ctx->gpr[3]=uint64_t(-2);
            return;
        }
        }''')])

# CPamfDemuxer::Stop posts 0x198 and signals 0x13c without owning
# mutex 0x138. Stop can run after the reader checked the flag but before
# it registered its wait. Keep the reader's normal lock, predicate loops,
# stream cleanup and join. Only those three waits recheck after one tick.
path=Path('ppu/ppu_recomp.cpp_006.cpp')
text=path.read_bytes().decode('latin1').replace('\r','')
start=text.index('void func_002D2560(ppu_context* ctx) {')
end=text.index('\n}',start)
reader=text[start:end]
wait='''ctx->gpr[3] = vm_read32(ctx->gpr[31] + 0x13C);
        ctx->gpr[4] = (int64_t)(int32_t)(0);
        ctx->gpr[11] = (int64_t)(int32_t)(0x6B);
        lv2_syscall(ctx);'''
if (reader.count(wait)!=3 or
    reader[reader.index('loc_002D2C20:'):reader.index('loc_002D2C50:')].count(wait)!=1 or
    reader[reader.index('loc_002D2C78:'):reader.index('loc_002D2CB4:')].count(wait)!=2):
    raise ValueError('unexpected PAMF reader wait sequence')
bounded=wait.replace('(int32_t)(0);','(int32_t)(16667);')
path.write_bytes((text[:start]+reader.replace(wait,bounded)+text[end:]).encode('latin1'))

# Match the Windows result dispatch. There is one reservation per type per
# race. Failed writes release the reservation, even when the list is full.
hook(0, '''extern "C" void SevenEnterResults();
extern "C" void SevenWatchResult();
extern "C" int SevenBeginRecording(unsigned);''', [
    ('void func_0003FD6C(ppu_context* ctx) {','SevenEnterResults();'),
    ('void func_00044DB0(ppu_context* ctx) {',
     'if ((uint32_t)ctx->gpr[4]==0 && (uint32_t)ctx->gpr[5]==2) SevenWatchResult();'),
    ('loc_00045218:', 'if (!SevenBeginRecording(2)) goto loc_00044E7C;'),
])
first=Path('ppu/ppu_recomp.cpp_000.cpp')
body=first.read_bytes().decode('latin1')
first.write_bytes(replace_once(body,'ctx->lr = 0x0004524C;',
    'if (!SevenBeginRecording(1)) goto loc_00044E7C;\n        ctx->lr = 0x0004524C;').encode('latin1'))

# Start playback on the live AV receiver. Do not synthesize another Play
# input, return to the disc screen or release to a different recording.
hook(5, '''extern "C" int SevenTakeReplay();
extern "C" void SevenReplayTransition(int);
extern "C" void SevenReplayPlaying();''', [
    ('void func_00288DDC(ppu_context* ctx) {', '''if (SevenTakeReplay()) {
            ppu_context request=*ctx;
            func_00288998(&request); DRAIN_TRAMPOLINE(&request);
        }'''),
    ('if (((ctx->cr >> 28) & 2)) goto loc_00289198;', 'SevenReplayTransition(0);'),
    ('loc_00289198:', 'SevenReplayTransition(1);'),
    ('void func_0026D140(ppu_context* ctx) {','SevenReplayPlaying();')])

# The translator emitted these relative switch tables as unresolvable
# calls. The landing pads are local to each translated entry, including
# the two extra copies of the second switch. Preserve the guest tail.
def av_switch(unit, table, offsets):
    path=Path(f'ppu/ppu_recomp.cpp_{unit:03d}.cpp')
    s=path.read_bytes().decode('latin1').replace('\r','')
    branch='ps3_indirect_call(ctx); return;'
    words=''.join(f'\n        /* TODO: .word 0x{x:08X} */;' for x in offsets)
    anchor=branch+words+f'\nloc_{table+24:08X}:'
    jumps=['switch ((uint32_t)ctx->ctr) {']
    for delta in offsets:
        target=table+delta
        jumps.append(f'case 0x{target:08X}u: goto loc_{target:08X};')
    jumps+=['default: '+branch,'}']
    s=replace_once(s,anchor,'\n        '.join(jumps)+f'\nloc_{table+24:08X}:')
    for delta,value in zip(offsets[1:],('4','8','0x1E','0x24','0x2A'),strict=True):
        line=f'        ctx->gpr[4] = (int64_t)(int32_t)({value});\n        goto loc_{table+28:08X};'
        s=replace_once(s,line,f'loc_{table+delta:08X}:\n'+line)
    path.write_bytes(s.encode('latin1'))

av_switch(5,0x28A22C,[24,84,92,100,108,116])
for unit in (5,18,27):
    av_switch(unit,0x28A30C,[24,220,228,236,244,252])

# Match the Windows VMX compatibility path, restricted to the seven
# on-disc AV input streams. User data never selects it based on course.
scene_entries=['00244528','00246A80','00249DC8','0024C538','0024F138','00251514','00254D74']
hook(5,'#include "SevenReplayMath.h"\nextern "C" void SevenLog(const char*, ...);'
       '\nextern "C" unsigned SevenDiscSession() { return seven_replay::session(); }',[
    ('void func_0026BE84(ppu_context* ctx) {','''const uint32_t start=uint32_t(ctx->gpr[4]);
        const auto demo=seven_replay::identify(uint32_t(ctx->lr),uint32_t(ctx->gpr[5]),
            [start](uint32_t i) { return vm_read8(start+i); });
        seven_replay::Import stream{demo && ctx->gpr[3]>12 ? uint32_t(ctx->gpr[3])-12 : 0u,demo};
        if (stream.target) SevenLog("AV disc signature=%u VMX input=%08X",demo,stream.target);'''),
    ('void func_0026B84C(ppu_context* ctx) {','seven_replay::reset_channel(ctx->gpr[3],ctx->gpr[4]);'),
    ('void func_0026CE6C(ppu_context* ctx) {','seven_replay::reset_input(ctx->gpr[3],ctx->gpr[4]);'),
    *[('void func_'+addr+'(ppu_context* ctx) {',
       'seven_replay::update_scene(ctx->gpr[3],'+('true' if addr=='0024C538' else 'false')+
       ',[](uint32_t p){return vm_read32(p);});') for addr in scene_entries],
])
vmx={
    'a[i]*c[i]+b[i]': ('seven_replay::fused(d,a,b,c,false);',8348),
    'b[i]-a[i]*c[i]': ('seven_replay::fused(d,a,b,c,true);',945),
    '1.0f/sqrtf(b[i])': ('for(int i=0;i<4;i++) d[i]=seven_replay::evaluate(b[i],false,(ctx->vscr&65536)!=0);',321),
    '1.0f/b[i]': ('for(int i=0;i<4;i++) d[i]=seven_replay::evaluate(b[i],true,(ctx->vscr&65536)!=0);',49),
}
totals=dict.fromkeys(vmx,0)
for path in sorted(Path('ppu').glob('ppu_recomp.cpp_*.cpp')):
    text=path.read_bytes().decode('latin1')
    changed=False
    for expr,(alt,expected) in vmx.items():
        original='for(int i=0;i<4;i++) d[i]='+expr+';'
        count=text.count(original)
        if count:
            totals[expr]+=count
            text=text.replace(original,'if (seven_replay::active()) { '+alt+' } else { '+original+' }')
            changed=True
    if changed:
        if '#include "SevenReplayMath.h"' not in text:
            text=replace_once(text,'#include "ppu_recomp.h"', '#include "ppu_recomp.h"\n#include "SevenReplayMath.h"')
        path.write_bytes(text.encode('latin1'))
if totals!={expr:expected for expr,(_,expected) in vmx.items()}:
    raise ValueError(f'Unexpected VMX translation counts {totals}')
print(f'AV input math checked at {sum(totals.values())} VMX sites')

# The primary perspective command feeds both the object visibility tests
# and the projection builder. Limit the wider visibility lens to main-view
# commands from a recognized AV disc stream. HUD and cube cameras use
# separate records. Keep the original lens bits in the raster projection.
path=Path('ppu/ppu_recomp.cpp_001.cpp')
text=path.read_bytes().decode('latin1')
text=replace_once(text,'#include "SevenReplayMath.h"',
                  '#include "SevenReplayMath.h"\n#include "SevenCamera.h"\n#include "Display.h"')
def camera_edit(addr, before, after):
    global text
    start=text.index(f'void func_{addr}(ppu_context* ctx) {{')
    end=text.index('\n}',start)
    text=text[:start]+replace_once(text[start:end],before,after)+text[end:]

camera_edit('000C5024','void func_000C5024(ppu_context* ctx) {',
    '''void func_000C5024(ppu_context* ctx) {
        const bool mainView=uint32_t(ctx->gpr[3])==0;''')
camera_edit('000C5024','vm_write32(ctx->gpr[3] + 0x190, tmp);',
    '''if (mainView) {
            const uint32_t camera=uint32_t(ctx->gpr[3]);
            float extent=1.f;
            if (seven_replay::active()) {
                const auto d=SevenDisplay();
                extent=seven_camera::visibility_extent(vm_read16(camera+0x1A4),
                    vm_read16(camera+0x1A6),d.width,d.height);
            }
            tmp=seven_camera::lens.visibility(camera,tmp,extent);
        }
        vm_write32(ctx->gpr[3] + 0x190, tmp);''')
camera_edit('000D038C','vm_read32(ctx->gpr[31] + 0x190);',
    '''seven_camera::lens.projection(uint32_t(ctx->gpr[31]),
            vm_read32(ctx->gpr[31] + 0x190));''')
path.write_bytes(text.encode('latin1'))
