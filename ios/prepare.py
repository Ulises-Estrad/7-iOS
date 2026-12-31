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
metal = 'sdk/libs/video/rsx_metal_backend.m'
patch(metal, 'static NSWindow*', 'static id')
patch(metal, 's_headless = 1;\n        rc = create_offscreen();', '''extern CAMetalLayer *SevenLayer(void);
        s_layer = SevenLayer();
        s_headless = !s_layer;
        if (s_layer) {
            s_layer.device = s_dev;
            s_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        }
        rc = s_headless ? create_offscreen() : 0;''')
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
patch(metal, '#import <Metal/Metal.h>', '#import <Metal/Metal.h>\nextern void SevenDrawable(void);')
m = Path(metal)
source = m.read_text()
present = 'if (drawable) [cb presentDrawable:drawable];'
if present in source:
    assert source.count(present) == 2
    m.write_text(source.replace(present, 'if (drawable) { [cb presentDrawable:drawable]; SevenDrawable(); }'))

# Install the POSIX implementation in the pinned SDK build tree.
sem = Path('sdk/runtime/syscalls/sys_semaphore.c')
threads = 'sdk/runtime/syscalls/sys_ppu_thread.c'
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

# Keep the guest's PUT and label stores paired with a ticker-owned drain.
video = Path('sdk/libs/video')
# Match the Windows port's guest video ABI. The platform defaults to 720p.
if 'ksvList' not in (video/'cellVideoOut.h').read_text():
    subprocess.run(['git', 'apply', '--include=libs/video/cellVideoOut.c',
                    '--include=libs/video/cellVideoOut.h',
                    str(Path(__file__).resolve().parents[1]/'windows/runtime.patch')],
                   cwd='sdk', check=True)

for header in ['SevenFifo.h', 'SevenFrameProbe.h']:
    (video/header).write_bytes((Path(__file__).parent/header).read_bytes())
gcm = video/'cellGcmSys.c'
if '#include "SevenFifo.h"' not in gcm.read_text():
    patch(gcm, 'void cellGcm_rsx_process_fifo(void)\n{', """#include "SevenFifo.h"
void cellGcm_rsx_process_fifo(void)
{
    pthread_mutex_lock(&publication);""")
    patch(gcm, '    ReleaseSRWLockExclusive(&s_gcm_fifo_lock);',
          """    ReleaseSRWLockExclusive(&s_gcm_fifo_lock);
    SevenDrainFinished(s_fifo_getoff);""")

# The HLE flip request names a buffer even when there was no 0xE944 flip.
patch(metal, 'if (s_eng_active) { rsx_draw_engine_present(); return; }', """if (s_eng_active) {
        extern u32 cellGcmGetCurrentDisplayBufferId(void);
        rsx_draw_engine_present_buffer(cellGcmGetCurrentDisplayBufferId());
        return;
    }""")
patch(metal, '    return src.sample(s, i.uv);', '    return float4(src.sample(s, i.uv).rgb, 1.0);')
if '#include "SevenFrameProbe.h"' not in m.read_text():
    patch(metal, 'static void eng_encode_records(id<MTLCommandBuffer> cb, id<MTLBuffer> stage)\n{',
          """#include "SevenFrameProbe.h"
static void eng_encode_records(id<MTLCommandBuffer> cb, id<MTLBuffer> stage,
                               id<MTLTexture> display, unsigned sample)
{
    // One slot per draw. Keep the queries off the hot path on normal frames.
    const unsigned count = s_eng_rec_count;
    id<MTLBuffer> visibility = nil;
    unsigned selected = 0, other = 0, textured = 0;
    if (sample && sample >= 120 && sample <= 601 && count) {
        visibility = [s_dev newBufferWithLength:8*count options:MTLResourceStorageModeShared];
        if (visibility) memset(visibility.contents, 0, 8*count);
    }""")
    patch(metal, '        eng_encode_records(cb, stage);', """        unsigned sample = drawable ? seven_sample_frame() : 0;
        eng_encode_records(cb, stage, present_dst, sample);""")
    patch(metal, '        if (!attach) {\n            rp.renderTargetWidth', """        if (visibility) rp.visibilityResultBuffer = visibility;
        if (!attach) {
            rp.renderTargetWidth""")
    patch(metal, '            eng_encode_draw(enc, &s_eng_rec[i], stage);', """            if (visibility && attach) {
                if (tex[0] == display) {
                    ++selected;
                    textured += s_eng_rec[i].tex[0] != 0;
                    [enc setVisibilityResultMode:MTLVisibilityResultModeBoolean offset:8*i];
                } else if (tex[0].height >= 240) {
                    ++other;
                }
            }
            eng_encode_draw(enc, &s_eng_rec[i], stage);""")
    patch(metal, '        [enc endEncoding];\n    }\n}\n\n/* Put a surface', """        [enc endEncoding];
    }
    if (visibility) {
        [cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
            if (done.status != MTLCommandBufferStatusCompleted) return;
            const uint64_t *slots = (const uint64_t *)visibility.contents;
            unsigned hits = 0;
            for (unsigned k=0; k<count; ++k) hits += slots[k] != 0;
            SevenLog("frame=%u displayDraws=%u textured=%u otherLarge=%u visibleDraws=%u",
                     sample, selected, textured, other, hits);
        }];
    }
}

/* Put a surface""")
    patch(metal, '        if (present_dst && dst) eng_blit_to_display(cb, present_dst, dst);',
          """        if (present_dst && dst) {
            eng_blit_to_display(cb, present_dst, dst);
            if (sample) seven_probe(cb, present_dst, sample);
        }""")
engine = video/'rsx_draw_engine.c'
if 'SevenLog(' not in engine.read_text():
    patch(engine, '    g.last_present_surface = target;', """    if (g.frames < 4 || (g.frames < 2401 && (g.frames+1)%120 <= 1)) {
        extern void SevenLog(const char *, ...);
        SevenLog("scan=%u buffer=%u offset=%08X draws=%u surfaces=%u",
                 g.frames+1, buffer_id, g.surfaces[target].offset, g.guest_draws, g.n_surfaces);
    }
    g.last_present_surface = target;""")

# Record display registration and a few screen-sized draws, even when the
# general SDK log is full. Avoid printing user input, geometry or shader text.
if 'SevenLog("display=' not in engine.read_text():
    patch(engine, '    d->valid = width && height;', """    d->valid = width && height;
    extern void SevenLog(const char *, ...);
    static unsigned registrations;
    if (registrations++ < 8) SevenLog("display=%u offset=%08X %ux%u pitch=%u",
                                      buffer_id, offset, width, height, pitch);""")
    patch(engine, '        g.be->set_scissor(g.be->user, sx, sy, sw, sh);', """        if (H >= 240 && (g.frames == 119 || g.frames == 480 || g.frames == 600)) {
            static unsigned previous, samples;
            if (previous != g.frames) { samples = 0; previous = g.frames; }
            if (samples++ < 4) {
                extern void SevenLog(const char *, ...);
                SevenLog("draw frame=%u rt=%08X pipe=%u vp=%.0fx%.0f sc=%u,%u,%u,%u tex=%X t0=%u mask=%08X blend=%u/%X/%X cull=%u/%X/%X depth=%u/%X alpha=%u/%X xf=%.3g,%.3g,%.3g,%.3g",
                         g.frames+1, g.surfaces[target].offset, pipeline, W,H, sx,sy,sw,sh,
                         tex_mask, textures[0], rs.color_mask, rs.blend_enable,rs.sf_rgb,rs.df_rgb,
                         rs.cull_enable,rs.cull_face,rs.front_face,rs.depth_test,rs.depth_func,
                         rs.alpha_test_enable,rs.alpha_func,xf[0],xf[1],xf[4],xf[5]);
            }
        }
        g.be->set_scissor(g.be->user, sx, sy, sw, sh);""")

# The host owns presentation dimensions. RSX video modes describe guest
# coordinates and must never resize the UIKit layer.
if 'SevenDisplay()' not in engine.read_text():
    (video/'Display.h').write_bytes((Path(__file__).resolve().parents[1]/'shared/Display.h').read_bytes())
    patch(metal, 'if (s_layer) s_layer.drawableSize = CGSizeMake((CGFloat)w, (CGFloat)h);',
          '/* layoutSubviews owns drawableSize */')
    patch(engine,'static u32 eng_current_target_set(u32 slots[RSX_BE_MAX_COLOR_TARGETS])', """
#include "Display.h"
static int rr7_scanout(u32 loc, u32 offset, u32 w, u32 h) {
    if (loc != RSX_LOCATION_LOCAL || w < 320 || h < 240) return 0;
    for (unsigned i=0;i<8;i++) {
        const eng_display_buffer* d=&g.display_buffers[i];
        if (d->valid && d->location==loc && d->offset==offset &&
            d->width==w && d->height==h) return 1;
    }
    return 0;
}

static u32 eng_current_target_set(u32 slots[RSX_BE_MAX_COLOR_TARGETS])""")
    patch(engine,'    const u32 first = eng_surface_get(', """    if (rr7_scanout(sf.color_location[sel],sf.color_offset[sel],sf.clip_w,sf.clip_h)) {
        // Latch once per frame, including all color and depth clears.
        static u32 frame;
        static RR7Display d;
        if (frame!=g.frames || !d.width) { frame=g.frames; d=SevenDisplay(); }
        u32 w=rr7_scale(d.width,d.scale), h=rr7_scale(d.height,d.scale);
        if (d.width && d.height && w<=ENG_MAX_SURFACE_DIM && h<=ENG_MAX_SURFACE_DIM) {
            sf.clip_w=w; sf.clip_h=h;
        }
    }
    const u32 first = eng_surface_get(""")
    patch(engine,'rt_w > g.width ? rt_w : g.width','rt_w ? rt_w : g.width')
    patch(engine,'rt_h > g.height ? rt_h : g.height','rt_h ? rt_h : g.height')
    for spaces in (37,41):
        key='eng_zdepth_get(sf.zeta_location, sf.zeta_offset,\n'+' '*spaces
        patch(engine,key+'sf.clip_w, sf.clip_h);',key+'g.surfaces[targets[0]].w, g.surfaces[targets[0]].h);')
    # A perspective camera keeps its vertical field of view on a wider output.
    # Leave screen-space passes and all offscreen maps in their original space.
    patch(engine,'    memcpy(g.vp_cb, g.rsx.constants,',"""    if (rs.depth_test && prim!=RSX_PRIMITIVE_QUADS &&
        rr7_scanout(g.surfaces[target].location,g.surfaces[target].offset,W,H)) {
        const float aspect=(float)g.surfaces[target].w/g.surfaces[target].h;
        if (aspect>16.f/9.f) xf[0]*=(16.f/9.f)/aspect;
        else xf[1]*=aspect/(16.f/9.f);
    }
    memcpy(g.vp_cb, g.rsx.constants,""")
    patch(engine,'    g.be->set_viewport(g.be->user, 0.0f, 0.0f, W, H);',"""    const int scanout = rr7_scanout(g.surfaces[target].location,g.surfaces[target].offset,W,H);
    const int ui = scanout && prim==RSX_PRIMITIVE_QUADS && !rs.depth_test && rs.blend_enable;
    const RR7Rect view=rr7_view(g.surfaces[target].w,g.surfaces[target].h,ui);
    g.be->set_viewport(g.be->user, view.x, view.y, view.w, view.h);""")
    patch(engine,'u32 sw = g.surfaces[target].w, sh = g.surfaces[target].h;', 'u32 sw = (u32)W, sh = (u32)H;')
    patch(engine,'        g.be->set_scissor(g.be->user, sx, sy, sw, sh);',"""        RR7Rect clip=rr7_scissor(view,(u32)W,(u32)H,(RR7Rect){sx,sy,sw,sh});
        if (!clip.w || !clip.h) return;
        g.be->set_scissor(g.be->user, clip.x,clip.y,clip.w,clip.h);""")

    patch(metal,'#import <Metal/Metal.h>','#import <Metal/Metal.h>\n#include "Display.h"')
    patch(metal,'    const u64 key = (u64)d->min_linear',"""    RR7Display cfg=SevenDisplay();
    const u32 aniso=d->min_linear ? cfg.anisotropy : 0;
    const u64 key = ((u64)aniso << 56) | ((u64)cfg.mipmaps << 55) | (u64)d->min_linear""")
    patch(metal,'sd.mipFilter = !d->mip_present ?',"""sd.maxAnisotropy = aniso ? aniso : 1;
    sd.mipFilter = cfg.mipmaps && d->min_linear ? MTLSamplerMipFilterLinear :
                   !d->mip_present ?""")
    patch(metal,'sd.lodMaxClamp = d->max_lod;', 'sd.lodMaxClamp = cfg.mipmaps && d->min_linear ? 32.f : d->max_lod;')
    # Apply FXAA once at presentation. Keep depth and resolve samplers untouched.
    start=m.read_text().index('"fragment float4 eng_blit_fs')
    old=m.read_text()[start:m.read_text().index('"fragment float eng_depth_fs',start)]
    patch(metal,old,(Path(__file__).parent/'DisplayShader.inc').read_text())
    patch(metal,'    [e setFragmentTexture:src atIndex:0];\n    [e setFragmentSamplerState:s_eng_point_sampler atIndex:0];',"""    [e setFragmentTexture:src atIndex:0];
    const unsigned fxaa=SevenDisplay().fxaa;
    [e setFragmentBytes:&fxaa length:sizeof(fxaa) atIndex:0];""")
