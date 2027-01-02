from pathlib import Path
import subprocess

def patch(path, before, after):
    p = Path(path)
    s = p.read_text()
    if before not in s:
        if after in s:
            return
        raise ValueError(f"{p}: missing {before}")
    p.write_text(s.replace(before, after, 1))

patch('sdk/CMakeLists.txt', 'find_package(SDL2 QUIET)', 'set(SDL2_FOUND TRUE)')
patch('sdk/CMakeLists.txt', '-framework AppKit', '-framework UIKit')
patch('sdk/CMakeLists.txt', 'if(UNIX)\n    find_package(glslang CONFIG QUIET)',
      'if(FALSE) # iOS links pinned ARM64 libraries\n    find_package(glslang CONFIG QUIET)')
translator = 'sdk/libs/video/rsx_shader_msl.cpp'
patch(translator, '<glslang/SPIRV/GlslangToSpv.h>', '<SPIRV/GlslangToSpv.h>')
patch(translator, 'SPVC_MSL_PLATFORM_MACOS', 'SPVC_MSL_PLATFORM_IOS')
patch('sdk/CMakeLists.txt', '-msse4.1', '# ARM64 uses the portable path')

compat = 'sdk/runtime/platform/win32_compat.c'
patch(compat, '#  include <mach/mach_vm.h>', '#  include <mach/vm_map.h>')
patch(compat, 'mach_vm_address_t a = (mach_vm_address_t)addr;', 'vm_address_t a = (vm_address_t)addr;')
patch(compat, 'mach_vm_size_t    sz', 'vm_size_t         sz')
patch(compat, 'mach_vm_region(mach_task_self()', 'vm_region_64(mach_task_self()')

# Use one input source. SDL must not open the same controller on a guest worker.
pad = 'sdk/libs/input/cellPad.c'
src = Path(pad).read_text()
layout = src[src.index('typedef struct {'):src.index('} PadHostState;') + len('} PadHostState;')]
flags = [line for line in Path('sdk/libs/input/cellPad.h').read_text().splitlines()
         if line.startswith('#define CELL_PAD_CTRL_') and 'CELL_PAD_CTRL_PS ' not in line]
assert len(flags) == 16
Path('SevenPad.h').write_text('#include <stdint.h>\n' + '\n'.join(flags) + '\n' +
                               layout.replace('u16 ', 'uint16_t ').replace('u8 ', 'uint8_t '))
patch(pad, '    pad_init_backend();', '    /* GameController initialized on main */')
patch(pad, '    pad_poll_sdl2();', """    extern void SevenPollPads(PadHostState *, int);
    SevenPollPads(s_host_state, PAD_MAX_HOST_PORTS);""")
# Install the POSIX implementation in the pinned SDK build tree.
sem = Path('sdk/runtime/syscalls/sys_semaphore.c')
threads = 'sdk/runtime/syscalls/sys_ppu_thread.c'
# The host stack holds translated calls only. The guest has its own guarded
# memory below. 256 MiB per PPU thread competes with new tracks and Metal
# allocations for contiguous address space on a phone.
patch(threads, '#define PPU_HOST_STACK_BYTES  (256u * 1024u * 1024u)',
               '#define PPU_HOST_STACK_BYTES  (32u * 1024u * 1024u)')
sem.with_name('SevenThread.h').write_bytes((Path(__file__).parent/'SevenThread.h').read_bytes())
if 'seven_guest_stack_size(' not in Path(threads).read_text():
    patch(threads, 'int64_t sys_ppu_thread_create(ppu_context* ctx)',
          '#include "SevenThread.h"\nint64_t sys_ppu_thread_create(ppu_context* ctx)')
    patch(threads, '    /* Allocate guest stack */',
          '    stack_size = seven_guest_stack_size(entry, stack_size);\n    /* Allocate guest stack */')
sem.with_name('SevenSemaphore.h').write_bytes((Path(__file__).parent/'SevenSemaphore.h').read_bytes())
if 'seven_thread_priority(' not in Path(threads).read_text():
    with open(threads, 'a') as out:
        out.write("""
int32_t seven_thread_priority(uint64_t id) {
    table_lock();
    ppu_thread_info *thread = find_thread(id);
    int32_t priority = thread ? thread->priority : 1000;
    table_unlock();
    return priority;
}
""")
source = sem.read_text()
if '#include "SevenSemaphore.h"' not in source:
    def insert_before(marker, body):
        if source.count(marker) != 1:
            raise ValueError(marker)
        return source.replace(marker, body + marker)

    source = insert_before('static void write_be32',
                  '#include "SevenSemaphore.h"\nextern int32_t seven_thread_priority(uint64_t);\n')
    source = insert_before('    pthread_cond_destroy(&s->cv);',
                  """    pthread_mutex_lock(&s->mtx);
    int busy = s->waiters;
    pthread_mutex_unlock(&s->mtx);
    if (busy) {
        sem_table_unlock();
        return (int32_t)CELL_EBUSY;
    }
""")
    for fn, body in {
        'wait_impl': """int64_t result = seven_wait_locked(s, timeout_us, priority);""",
        'trywait': """int64_t result = (int32_t)CELL_EBUSY;
    if (s->value > 0) { --s->value; result = CELL_OK; }""",
        'post': """int64_t result = seven_post_locked(s, count);""",
        'get_value': """int32_t val = s->value;
    pthread_mutex_unlock(&s->mtx);
    if (out_addr) write_be32(out_addr, (uint32_t)val);
    return CELL_OK;"""
    }.items():
        marker = 'int64_t sys_semaphore_' + fn + '(ppu_context* ctx)\n{'
        left = source.index(marker)
        right = source.index('\n}', left)
        method = source[left:right]
        method = method[:method.index('    sys_semaphore_info* s = &g_sys_semaphores[sem_id - 1];')]
        if fn == 'wait_impl':
            method += '    int32_t priority = seven_thread_priority(ctx->thread_id);\n'
        method += """    sys_semaphore_info *s = seven_lock_sem(sem_id);
    if (!s) return (int32_t)CELL_ESRCH;
    """ + body
        if fn in ('wait_impl', 'post'):
            method += f"""
    if (sem_id <= 7 && ctx->thread_id == 1) {{
        static unsigned logged;
        if (logged < 12) {{
            ++logged;
            fprintf(stderr, "[startup] main {fn} sem=%u result=%lld\\n", sem_id, (long long)result);
        }}
    }}"""
        if fn != 'get_value':
            method += '\n    pthread_mutex_unlock(&s->mtx);\n    return result;'
        source = source[:left] + method + source[right:]
    sem.write_text(source)

# Use the same active-range allocator and container syscalls as the Windows port.
memory = Path('sdk/runtime/syscalls/sys_memory.c')
if 'find_gap_locked(' not in memory.read_text():
    subprocess.run(['git', 'apply', '--include=runtime/syscalls/sys_memory.c',
                    str((Path(__file__).resolve().parents[1]/'windows/runtime.patch'))],
                   cwd='sdk', check=True)
    patch(memory, '#include <ps3emu/vm_mutation.h>', '/* iOS uses the POSIX VM path */')
    patch(memory, '    return allocate_user(size, flags, 0, addr_out);', r"""    int64_t result = allocate_user(size, flags, 0, addr_out);
    if (result || size == 0x2100000u)
        fprintf(stderr, "[memory] size=0x%llX result=0x%X\n", (unsigned long long)size, (unsigned)result);
    return result;""")
loader = Path('sdk/runtime/ppu/ppu_loader.cpp')
source = loader.read_text()
stub = '    case 352: {   /* sys_memory_get_user_memory_size'
if stub in source:
    start = source.index(stub)
    end = source.index('    case 330:', start)
    loader.write_text(source[:start] + '    /* 352 uses the registered live memory totals. */\n' + source[end:])
assert 'find_gap_locked(' in memory.read_text()
assert 'case 352:' not in loader.read_text()

# All three filesystem entry points converge here. The packaged disc is
# read-only and iOS preserves the original uppercase filenames.
fs=Path('sdk/runtime/syscalls/sys_fs.c')
(fs.parent/'SevenDisc.h').write_bytes((Path(__file__).parent/'SevenDisc.h').read_bytes())
if 'SevenDisc.h' not in fs.read_text():
    fallback='void ps3_vfs_ps3game_fallback(char* path, size_t cap)\n{'
    patch(fs,fallback,'#include "SevenDisc.h"\n'+fallback+'\n    seven_disc_filename(path);')
    patch(fs,'fs_normalize_sep(alt);\n        if (stat(alt, &st)',
          'fs_normalize_sep(alt);\n        seven_disc_filename(alt);\n        if (stat(alt, &st)')

# Keep the guest's PUT and label stores paired with a ticker-owned drain.
video = Path('sdk/libs/video')
# Match the Windows port's guest video ABI. The platform defaults to 720p.
if 'ksvList' not in (video/'cellVideoOut.h').read_text():
    subprocess.run(['git', 'apply', '--include=libs/video/cellVideoOut.c',
                    '--include=libs/video/cellVideoOut.h',
                    str(Path(__file__).resolve().parents[1]/'windows/runtime.patch')],
                   cwd='sdk', check=True)

for header in ['SevenFifo.h', 'SevenClock.h', 'SevenFlip.h', 'SevenPacket.h', 'SevenPacing.h', 'SevenFrameProbe.h']:
    (video/header).write_bytes((Path(__file__).parent/header).read_bytes())
gcm = video/'cellGcmSys.c'
# Keep renderer edits reviewable as a diff against the exact SDK revision.
def sdk_patch(name):
    patch_data=(Path(__file__).resolve().parent/name).read_bytes().replace(b'\r\n',b'\n')
    subprocess.run(['git','apply','--ignore-space-change','--whitespace=nowarn'],
                   cwd='sdk',check=True,input=patch_data)

if '#include "SevenFlip.h"' not in gcm.read_text():
    sdk_patch('flip.patch')
if '#include "SevenPacket.h"' not in gcm.read_text():
    sdk_patch('stream.patch')

ios=Path(__file__).resolve().parent
for source in (ios/'SevenScanout.h',ios/'SevenLights.h',ios/'SevenMesh.h',ios/'SevenConstants.h',ios/'SevenFragment.h',ios/'DisplayShader.inc',ios.parent/'shared/HudLayout.h',ios.parent/'shared/WideLayout.h',ios.parent/'shared/Display.h'):
    (video/source.name).write_bytes(source.read_bytes())
if '#include "SevenScanout.h"' not in (video/'rsx_draw_engine.c').read_text():
    sdk_patch('metal.patch')

# Bring in the Windows event queue and the lifted SPU wait/resume ABI.
windows = Path(__file__).resolve().parents[1]/'windows'
lv2 = Path('sdk/runtime/syscalls/lv2_register.c')
if 'spu_receive_event_service' not in lv2.read_text():
    delta=(windows/'runtime.patch').read_bytes().replace(b'\r\n',b'\n')
    subprocess.run(['git','apply','--ignore-space-change',
                    '--include=runtime/spu/spu_*.c','--include=runtime/spu/spu_lifted_job.h',
                    '--include=runtime/spu/spu_workload.h','--include=runtime/spu/spu_coherency.h',
                    '--include=libs/spurs/*',
                    '--include=runtime/syscalls/lv2_register.c',
                    '--include=runtime/syscalls/sys_event.c',
                    '--include=runtime/syscalls/sys_event.h'],cwd='sdk',check=True,input=delta)
    Path('sdk/runtime/spu/spurs_trace.h').write_bytes((windows/'additions/runtime/spu/spurs_trace.h').read_bytes())
    patch(lv2,'ctx->rcv_evt_n = 4;', '''ctx->rcv_evt_n = 4;
                static unsigned firstReply;
                if (!__atomic_exchange_n(&firstReply,1,__ATOMIC_RELAXED)) {
                    extern void SevenLog(const char*, ...);
                    SevenLog("SPU receive_event resumed on queue %u",qid);
                }''')

# The resident mixer is a separate lifted thread. Scheduling the SDL
# consumer alone leaves the producer competing with the renderer.
if 'Seven mixer QoS' not in lv2.read_text():
    patch(lv2,'    spu_lifted_thread_run(t->sctx, &r);',"""#if defined(__APPLE__)
    if (t->sctx && t->sctx->image_id==42) {
        extern void SevenLog(const char*,...);
        int result=pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE,0);
        SevenLog("Seven mixer QoS rc=%d",result);
    }
#endif
    spu_lifted_thread_run(t->sctx, &r);""")

# Thread stacks have guard pages *inside* the VM. Don't walk arbitrary
# guest words (or follow stale back-chain pointers) in a fault reporter.
if 'SevenLog("guest stack' not in loader.read_text():
    src=loader.read_text()
    start=src.index('    /* also show cia/lr',src.index('void ppu_dump_guest_stack(ppu_context* ctx'))
    end=src.index('\n}',start)
    loader.write_text(src[:start]+'''    SevenLog("guest stack %s sp=%08X pc=%08X lr=%08X r3=%08X r31=%08X", tag?tag:"?",
             sp, (unsigned)ctx->cia, (unsigned)ctx->lr, (unsigned)ctx->gpr[3], (unsigned)ctx->gpr[31]);'''+src[end:])
    patch(loader,'extern "C" void ppu_dump_guest_stack(ppu_context* ctx', 'extern "C" void SevenLog(const char*, ...);\nextern "C" void ppu_dump_guest_stack(ppu_context* ctx')

audio=Path("sdk/libs/audio/cellAudio.c")
audio.with_name('SevenAudio.h').write_bytes((ios/'SevenAudio.h').read_bytes())
if '#include "SevenAudio.h"' not in audio.read_text():
    sdk_patch('audio.patch')

from storage import install_storage
install_storage(Path("sdk/libs/system/cellSaveData.c"))

if 'mfc_engine mfc;' not in Path('sdk/runtime/spu/spu_context.h').read_text():
    sdk_patch('mfc.patch')

# A reserving worker must leave the coherence list before Darwin unmaps its stack.
coh=Path('sdk/runtime/spu/spu_coherency.c')
worker=coh.with_name('spu_workload.c')
if 'seven_worker_exit' not in worker.read_text():
    patch(coh, """    for (int i = 0; i < SPU_COH_MAX_CTX; i++) {
        if (s_coh_ctxs[i] == ctx) return;
        if (s_coh_ctxs[i] == NULL) { s_coh_ctxs[i] = ctx; return; }
    }""", """    int hole = -1;
    for (int i = 0; i < SPU_COH_MAX_CTX; i++) {
        if (s_coh_ctxs[i] == ctx) return;
        if (!s_coh_ctxs[i] && hole < 0) hole = i;
    }
    if (hole >= 0) { s_coh_ctxs[hole] = ctx; return; }""")
    patch(coh,'{ s_coh_ctxs[i] = NULL; break; }','s_coh_ctxs[i] = NULL;')
    t=coh.read_text()
    a=t.index('            static int _n',t.index('void spu_coh_forget_range'))
    coh.write_text(t[:a]+t[t.index('            s_coh_ctxs[i] = NULL;',a):])
    patch(worker,'static void* spu_async_thread(void* p) { spu_async_run((spu_async_job*)p); return NULL; }', """
static void seven_worker_exit(void *unused) {
    pthread_t self = pthread_self();
    uintptr_t top = (uintptr_t)pthread_get_stackaddr_np(self);
    size_t bytes = pthread_get_stacksize_np(self);
    extern void spu_coh_forget_range(uintptr_t,uintptr_t);
    if (bytes && top >= bytes) spu_coh_forget_range(top-bytes,top);
}
static void* spu_async_thread(void* p) {
    pthread_cleanup_push(seven_worker_exit, NULL);
    spu_async_run((spu_async_job*)p);
    pthread_cleanup_pop(1);
    return NULL;
}""")
    patch(worker,'pthread_attr_setstacksize(&attr, 256u << 20)', 'pthread_attr_setstacksize(&attr, 16u << 20)')
    patch(worker,'if (prc != 0) return 0;',"""if (prc != 0) {
        extern void SevenLog(const char*,...);
        SevenLog("SPU worker creation failed rc=%d",prc);
        return 0;
    }""")

# Reuse available threads only for short, independent SPURS jobs.
import jobs
jobs.prepare(worker.parent)
import runtime_cost
runtime_cost.prepare(loader, worker.parent)

# Match the name shown by the menu, user-info API, results and saved recordings.
for name in ('User','ps3recomp_user'):
    patch('sdk/libs/system/cellSysutil.c',f'const char* s = "{name}";',
          """extern void SevenPlayerName(char*,unsigned);
        char s[17]; SevenPlayerName(s,sizeof s);""")
patch('sdk/libs/system/cellUserInfo.c',
      'strncpy(stat->name, EMU_USER_NAME, CELL_USERINFO_USERNAME_SIZE - 1);',
      """extern void SevenPlayerName(char*,unsigned);
    SevenPlayerName(stat->name,sizeof stat->name);""")
