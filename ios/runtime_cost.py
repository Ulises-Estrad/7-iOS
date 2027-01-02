"""Specialize the pinned runtime's hot paths for the iOS release.

The desktop SDK's watchpoints, address histograms, forced test values and
spin tracers are opt-in developer features. Even when disabled they visit
several thread locals per guest access. Preserve the actual device effects.
"""
import re


def change(text, before, after):
    if text.count(before) != 1:
        raise ValueError(f"runtime shape changed around {before[:64]}")
    return text.replace(before, after)


def ppu(text):
    marker = '/* Seven: release guest loads */'
    if marker in text:
        return text
    start = text.index("uint8_t  vm_read8 (uint64_t a) {")
    end = text.index("/* Self-arming write-watch", start)
    loads = text[start:end]
    # Reuse the SDK register and poll paths verbatim. In particular a
    # read of the outbound mailbox must consume exactly one value.
    mmio = loads[loads.index("    if (spu_raw_is_reg"):loads.index("    /* PPU_FORCE_READ_ADDR=<hex>")]
    poll = loads[loads.index("    if ((uint32_t)a == (VM_HLE_INJECT_BASE"):loads.index("    uint32_t v; memcpy(&v, vm_base")]
    if "spu_raw_reg_load" not in mmio or "cellGcm_ref_on_poll();" not in poll:
        raise ValueError("missing device side effects")
    out = [marker]
    for bits in (8, 16, 32, 64):
        width = bits // 8
        name = f"vm_read{bits}"
        if loads.count(name) != 1:
            raise ValueError(name)
        out.append(f"uint{bits}_t {name}(uint64_t a) {{")
        out.append(f"    if (vm_oob((uint32_t)a,{width})) return 0;")
        if bits != 16:
            out.append(f"    if ((uint32_t)a < 0x10000u) ppu_null_read_report((uint32_t)a, {width}, __builtin_return_address(0));")
        if bits == 32:
            out.extend([mmio, poll])
        out.append(f"    uint{bits}_t v; memcpy(&v, vm_base + (uint32_t)a, {width});")
        out.append("    return v;" if bits == 8 else f"    return __builtin_bswap{bits}(v);")
        out.append("}")
    text = text[:start] + "\n".join(out) + "\n" + text[end:]
    a = text.index("void vm_write8 (uint64_t a, uint8_t  v)")
    b = text.index("/* ---- malloc allocation tracker", a)
    writes, count = re.subn(r"barrier_watch_hit\([^;]+?__builtin_return_address\(0\)\);", "", text[a:b])
    if count != 5 or any(writes.count(thing) != 4 for thing in ("VM_WRITE_COH(", "vm_oob(", "vm_null_store(")):
        raise ValueError("guest store shape changed")
    return text[:a] + writes + text[b:]


def spu(text):
    marker = '/* Seven: resident audio */'
    if marker in text:
        return text
    # No policy jobs enter this path. Leave LS-zero completion and
    # interrupt handling in the normal dispatcher. Keep the step counter
    # and stack reset entry check, skip the desktop task tracing ring.
    anchor = '            spu_task_launch_check(ctx, (void*)fn);'
    return change(text, anchor, """            /* Seven: resident audio */
            if (ctx->image_id==41 && !ctx->policy_mode && (ctx->pc & SPU_LS_MASK)) {
                extern void spu_check_stack_reset(spu_context*, void (*)(spu_context*));
                spu_check_stack_reset(ctx,fn);
                ++ctx->steps;
            } else {
                spu_task_launch_check(ctx, (void*)fn);
            }""")


def prepare(loader, directory):
    text = ppu(loader.read_text())
    loader.write_text(text)
    start = text.index("/* Seven: release guest loads */")
    writes = text.index("void vm_write8 (uint64_t a, uint8_t  v)")
    (loader.parents[3]/"test_guest_access.inc").write_text(
        text[start:text.index("/* Self-arming write-watch", start)] +
        text[writes:text.index("/* ---- malloc allocation tracker", writes)].rstrip()[:-1])
    drain = directory/'spu_drain.c'
    drain.write_text(spu(drain.read_text()))
    channels = directory/'spu_channels.c'
    text = channels.read_text()
    before = 'if (!ctx->host_depth || !s_spu_halt_armed || ctx->policy_mode) return;'
    if before in text:
        channels.write_text(change(text, before,
            'if (!s_stack_reset_count || !ctx->host_depth || !s_spu_halt_armed || ctx->policy_mode) return;'))
