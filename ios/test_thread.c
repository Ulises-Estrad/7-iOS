#include "SevenThread.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    const uint32_t page=0x4000, low=0xD0068000;
    // Both device reports. The write landed in the previous thread's guard.
    const uint32_t callers=0xD006C000u-0xD006B660u, frame=0xBCC0;
    assert(low+page-callers-frame==0xD005F9A0u);
    uint32_t n=seven_guest_stack_size(0x004BCAB8, page);
    uint32_t sp=low+n-callers-frame;
    assert(sp>=low+page && sp+frame<=low+n && (sp & 15)==0);
    assert(seven_guest_stack_size(0x004BCAB8, 0x100000)==0x100000);
    assert(seven_guest_stack_size(0x004CD308, page)==page);
    assert(seven_guest_stack_size(0x004BFFB0, 0x10000)==0x10000);
    puts("PASS guarded course loader stack, Mist Falls and Old Central");
}
