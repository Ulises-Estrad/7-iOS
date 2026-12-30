/* Opt-in runtime regression. No game or renderer is booted in this mode. */
#include "ppu_recomp.h"
#include <atomic>
#include <thread>
#include <vector>
#include <stdexcept>
#include <cstdio>

extern "C" {
extern uint8_t* vm_base;
extern PPU_THREAD_LOCAL ppu_context* g_active_ctx;
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
void ppu_register_function(uint64_t, void (*)(ppu_context*));
uint64_t ppu_guest_call(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                        uint64_t, uint64_t, uint64_t, uint64_t);
uint64_t ppu_guest_call_ct(uint32_t, uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                           uint64_t, uint64_t, uint64_t, uint64_t);
void vm_write32(uint64_t, uint32_t);
uint32_t vm_read32(uint64_t);
}

namespace {
constexpr uint32_t outer_code = 0x07000010, inner_code = 0x07000020, throw_code = 0x07000030;
constexpr uint32_t stable_code = 0x07000040;
std::atomic<unsigned> failures{0}, entered{0};
std::atomic<uint32_t> stacks[8];
std::atomic<uint32_t> pointers[8];
void pending(void*) { ++failures; }
void inner(ppu_context* c) {
    auto* outer = reinterpret_cast<ppu_context*>(static_cast<uintptr_t>(c->gpr[4]));
    if (c->gpr[1] >= outer->gpr[1] - 0x100 || c->gpr[13] != outer->gpr[13]) ++failures;
    if (c->thread_id != outer->thread_id || g_active_ctx != c || g_trampoline_fn) ++failures;
    vm_write32(c->gpr[1] - 16, (uint32_t)c->gpr[3] ^ 0xABCDEF01u);
    c->gpr[3] += 1;
}
void throws(ppu_context*) { throw std::runtime_error("callback regression"); }
void stable(ppu_context* c) {
    const auto id = (unsigned)c->gpr[3];
    if (c->gpr[13] != pointers[id] ||
        vm_read32(c->gpr[13] - 0x7000 + 0x100) != (id ^ 0x6A5A1234u)) ++failures;
    c->gpr[3] = id + 9;
}
void outer(ppu_context* c) {
    const auto id = (unsigned)c->gpr[3];
    stacks[id].store((uint32_t)c->gpr[1]);
    pointers[id].store((uint32_t)c->gpr[13]);
    const auto tls_base = c->gpr[13] - 0x7000;
    if (tls_base < 0xB0000000u || tls_base >= 0xC0000000u) ++failures;
    if (vm_read32(tls_base) != vm_read32(0x4D8F80) || vm_read32(tls_base + 0x100)) ++failures;
    vm_write32(tls_base + 0x100, id ^ 0x6A5A1234u);
    vm_write32(c->gpr[1] - 16, id ^ 0xA5A5A5A5u);
    entered.fetch_add(1);
    while (entered.load() != 8) std::this_thread::yield();
    if (vm_read32(tls_base + 0x100) != (id ^ 0x6A5A1234u)) ++failures;
    g_trampoline_fn = pending;
    const auto value = ppu_guest_call_ct(inner_code, 0x55, id,
        reinterpret_cast<uintptr_t>(c), 0, 0, 0, 0, 0, 0);
    if (value != id + 1 || g_active_ctx != c || g_trampoline_fn != pending) ++failures;
    if (vm_read32(c->gpr[1] - 16) != (id ^ 0xA5A5A5A5u)) ++failures;
    try { ppu_guest_call_ct(throw_code, 0, 0, 0, 0, 0, 0, 0, 0, 0); ++failures; }
    catch (const std::runtime_error&) { }
    if (g_active_ctx != c || g_trampoline_fn != pending) ++failures;
    g_trampoline_fn = nullptr;
    c->gpr[3] = id + 7;
}
}

extern "C" int rr7_run_callback_probe(void) {
    ppu_register_function(outer_code, outer);
    ppu_register_function(inner_code, inner);
    ppu_register_function(throw_code, throws);
    ppu_register_function(stable_code, stable);
    vm_write32(0x9000, outer_code);
    vm_write32(0x9004, 0x55);
    std::vector<std::thread> workers;
    for (unsigned i = 0; i < 8; ++i) workers.emplace_back([i] {
        g_trampoline_fn = pending;
        const auto value = i & 1
            ? ppu_guest_call(0x9000, i, 0, 0, 0, 0, 0, 0, 0)
            : ppu_guest_call_ct(outer_code, 0x55, i, 0, 0, 0, 0, 0, 0, 0);
        if (value != i + 7 || g_active_ctx || g_trampoline_fn != pending) ++failures;
        const auto repeat = ppu_guest_call_ct(stable_code, 0x55, i, 0, 0, 0, 0, 0, 0, 0);
        if (repeat != i + 9 || g_active_ctx || g_trampoline_fn != pending) ++failures;
        g_trampoline_fn = nullptr;
    });
    for (auto& worker : workers) worker.join();
    for (unsigned i = 0; i < 8; ++i) {
        if (stacks[i] < 0xB0000000u || stacks[i] >= 0xC0000000u) ++failures;
        for (unsigned j = i + 1; j < 8; ++j)
            if (stacks[i] == stacks[j] || pointers[i] == pointers[j]) ++failures;
    }
    std::printf("[callback-test] %s: 8 concurrent stacks and private TLS images, OPD/code paths, nested canaries, stable TLS inheritance and exception restoration (%u failures)\n",
                failures ? "FAIL" : "PASS", failures.load());
    return failures ? 1 : 0;
}
