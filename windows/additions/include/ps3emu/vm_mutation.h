/* Pinned native guest-arena mutation coordinator. C ABI; no reader exclusion. */
#ifndef PS3EMU_VM_MUTATION_H
#define PS3EMU_VM_MUTATION_H
#include <stdint.h>
#include <stddef.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#ifdef __cplusplus
extern "C" {
#endif

/* Atomics only. Overlap, failed API calls and abnormal unmatched calls fail safe. */
void ps3_vm_mutation_begin(void);
void ps3_vm_mutation_end(void);
void ps3_vm_mutation_enroll_4g(uintptr_t base);
/* Zero means strict queries; a nonzero stamp is valid only until it changes. */
uint64_t ps3_vm_mutation_stamp(uintptr_t base);

#ifdef _WIN32
LPVOID ps3_vm_virtual_alloc(LPVOID address, SIZE_T size, DWORD type, DWORD protect);
BOOL ps3_vm_virtual_free(LPVOID address, SIZE_T size, DWORD type);
BOOL ps3_vm_virtual_protect(LPVOID address, SIZE_T size, DWORD protect, PDWORD old);
#endif
#ifdef PS3_VM_MUTATION_TEST
/* Fixture-only state controls; not compiled or declared in the native port. */
void ps3_vm_mutation_test_state(uint64_t state, uintptr_t base);
uint64_t ps3_vm_mutation_test_read(void);
#endif

#ifdef __cplusplus
}
#endif
#endif
