// Replay RR7's boot requests against the exact SDK source used in this build.
#include <assert.h>
#include <stdio.h>
#include "sys_memory.h"
uint8_t *vm_base;
uint32_t ppu_vm_size;
uint32_t ppu_hle_inject_base;
#ifdef _WIN32
#define ps3_vm_virtual_free VirtualFree
#endif
#include "sys_memory.c"
#include "boot_memory_sequence.h"

static lv2_syscall_table table;
static uint32_t result(void) {
    uint32_t word;
    memcpy(&word, vm_to_host(0x10000), sizeof word);
    return __builtin_bswap32(word);
}

static void invoke(unsigned call, uint64_t a, uint64_t b, uint64_t c) {
    ppu_context ctx = {0};
    ctx.gpr[3] = a;
    ctx.gpr[4] = b;
    ctx.gpr[5] = c;
    assert(table.handlers[call] && table.handlers[call](&ctx) == CELL_OK);
}

int main(void) {
    ppu_vm_size = 0xE0000000u;
#ifdef _WIN32
    vm_base = VirtualAlloc(NULL, ppu_vm_size, MEM_RESERVE, PAGE_READWRITE);
    assert(vm_base && vm_commit(0x10000, 0x10000) == CELL_OK);
#else
    vm_base = mmap(NULL, ppu_vm_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(vm_base != MAP_FAILED);
#endif
    sys_memory_init(&table);
    enum { N = sizeof boot_memory_events / sizeof *boot_memory_events };
    uint32_t ids[N] = {0};
    for (int i = 0; i < N; ++i) {
        const struct boot_memory_event *e = &boot_memory_events[i];
        if (e->sc == 348 || e->sc == 341) {
            if (e->sc == 348) invoke(348, e->a0, e->a1, 0x10000);
            else invoke(341, 0x10000, e->a1, 0);
            ids[i] = result();
        } else {
            int j = i - 1;
            while (j >= 0 && (!ids[j] || boot_memory_events[j].old_identity != e->old_identity)) --j;
            assert(j >= 0);
            invoke(e->sc, ids[j], 0, 0);
            ids[j] = 0;
        }
    }
    assert(result() == 0x47CD0000 && s_total_allocated == 0x09CA0000);
    invoke(352, 0x10000, 0, 0);
    assert(result() == SYS_MEM_USER_TOTAL);
    printf("PASS: %d operations, final 33 MiB allocated at 0x%X\n", N, ids[N-1]);
    return 0;
}
