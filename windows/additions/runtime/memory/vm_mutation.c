#include <ps3emu/vm_mutation.h>
#include <stdatomic.h>
#include <limits.h>

/* 16 active bits, 47 generation bits, one sticky poison bit. No wrap/ABA. */
#define VM_ACTIVE_MASK UINT64_C(0xffff)
#define VM_GENERATION_INC UINT64_C(0x10000)
#define VM_GENERATION_MASK UINT64_C(0x7fffffffffff0000)
#define VM_POISON UINT64_C(0x8000000000000000)
#define VM_ARENA_BYTES UINT64_C(0x100000000)
_Static_assert(sizeof(uintptr_t) == 8, "native guest-arena coordinator requires a 64-bit host");
_Static_assert(ATOMIC_LLONG_LOCK_FREE == 2 && ATOMIC_POINTER_LOCK_FREE == 2,
               "VEH mutation metadata must always be lock-free");
static _Atomic uint64_t s_vm_mutation;
static _Atomic uintptr_t s_vm_arena;

static void vm_mutation_change(int entering)
{
    uint64_t old = atomic_load_explicit(&s_vm_mutation, memory_order_seq_cst);
    for (;;) {
        if (old & VM_POISON) return;
        uint64_t active = old & VM_ACTIVE_MASK;
        uint64_t next;
        if ((old & VM_GENERATION_MASK) == VM_GENERATION_MASK ||
            (entering ? active == VM_ACTIVE_MASK : active == 0)) {
            next = old | VM_POISON;
        } else {
            next = old + VM_GENERATION_INC;
            next = entering ? next + 1 : next - 1;
        }
        if (atomic_compare_exchange_weak_explicit(&s_vm_mutation, &old, next,
                                                   memory_order_seq_cst,
                                                   memory_order_seq_cst)) return;
    }
}
void ps3_vm_mutation_begin(void) { vm_mutation_change(1); }
void ps3_vm_mutation_end(void) { vm_mutation_change(0); }

void ps3_vm_mutation_enroll_4g(uintptr_t base)
{
    ps3_vm_mutation_begin();
    if (!base || base > UINTPTR_MAX - VM_ARENA_BYTES) base = 0;
    atomic_store_explicit(&s_vm_arena, base, memory_order_seq_cst);
    ps3_vm_mutation_end();
}
uint64_t ps3_vm_mutation_stamp(uintptr_t base)
{
    uint64_t before = atomic_load_explicit(&s_vm_mutation, memory_order_seq_cst);
    if (!before || (before & (VM_POISON | VM_ACTIVE_MASK)) || !base ||
        base > UINTPTR_MAX - VM_ARENA_BYTES) return 0;
    uintptr_t registered = atomic_load_explicit(&s_vm_arena, memory_order_seq_cst);
    uint64_t after = atomic_load_explicit(&s_vm_mutation, memory_order_seq_cst);
    return before == after && registered == base ? before : 0;
}

#ifdef _WIN32
/* The atomics before/after each original API do not touch errno/LastError. */
LPVOID ps3_vm_virtual_alloc(LPVOID address, SIZE_T size, DWORD type, DWORD protect)
{
    ps3_vm_mutation_begin();
    LPVOID result = VirtualAlloc(address, size, type, protect);
    ps3_vm_mutation_end();
    return result;
}
BOOL ps3_vm_virtual_free(LPVOID address, SIZE_T size, DWORD type)
{
    ps3_vm_mutation_begin();
    if ((type & MEM_RELEASE) &&
        atomic_load_explicit(&s_vm_arena, memory_order_seq_cst) == (uintptr_t)address)
        atomic_store_explicit(&s_vm_arena, 0, memory_order_seq_cst);
    BOOL result = VirtualFree(address, size, type);
    ps3_vm_mutation_end();
    return result;
}
BOOL ps3_vm_virtual_protect(LPVOID address, SIZE_T size, DWORD protect, PDWORD old)
{
    ps3_vm_mutation_begin();
    BOOL result = VirtualProtect(address, size, protect, old);
    ps3_vm_mutation_end();
    return result;
}
#endif

#ifdef PS3_VM_MUTATION_TEST
void ps3_vm_mutation_test_state(uint64_t state, uintptr_t base)
{
    atomic_store_explicit(&s_vm_arena, base, memory_order_seq_cst);
    atomic_store_explicit(&s_vm_mutation, state, memory_order_seq_cst);
}
uint64_t ps3_vm_mutation_test_read(void)
{
    return atomic_load_explicit(&s_vm_mutation, memory_order_seq_cst);
}
#endif
