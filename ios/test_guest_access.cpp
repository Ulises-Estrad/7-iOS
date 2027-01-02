// Exercise the actual generated accessors, including device reads and writes.
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
static uint8_t backing[1<<20];
uint8_t *vm_base=backing;
static unsigned polls, loads, stores, written, commits, invalid;
static const uint32_t VM_HLE_INJECT_BASE=0x10000;
static int vm_oob(uint32_t a, uint32_t n) { return uint64_t(a)+n>sizeof backing; }
static int vm_null_store(uint32_t a,uint32_t,int,void *) { return a<0x1000; }
static void ppu_null_read_report(uint32_t,int,void *) { ++invalid; }
static bool spu_raw_is_reg(uint32_t a) { return a==0x40004 || a==0x40008; }
static bool spu_raw_reg_load(uint32_t a,uint32_t *v) {
    ++loads;
    if(a!=0x40004) return false;
    *v=0xa133b456;
    return true;
}
static void spu_raw_reg_store(uint32_t,uint32_t v,unsigned w) {
    assert(w==4);
    ++stores; written=v;
}
extern "C" void cellGcm_ref_on_poll() { ++polls; backing[0x12008]=5; }
#define VM_WRITE_COH(a,b,n) do { ++commits; memcpy(backing+(uint32_t)(a),b,n); } while(0)
#undef _WIN32
extern "C" {
#include "test_guest_access.inc"
}
int main() {
    vm_write64(0x100010021ull,0x0102030405060708ull);
    assert(vm_read8(0x10021)==1 && vm_read16(0x10022)==0x0203);
    assert(vm_read32(0x100010024ull)==0x04050607 && vm_read64(0x10021)==0x0102030405060708ull);
    vm_write16(0x10022,0xabcd);
    vm_write8(0x10028,0xef);
    assert(vm_read64(0x10021)==0x01abcd04050607efull);
    vm_write32(0x40004,0xc123abe0);
    assert(written==0xc123abe0 && stores==1 && vm_read32(0x40004)==0xa133b456 && loads==1);
    vm_write32(0x40008,0x10205030);
    assert(vm_read32(0x40008)==0x10205030 && stores==2 && loads==2 && polls==0);
    assert(vm_read32(0x12008)==0x05000000 && polls==1);
    vm_write32(0,123); vm_write64(0xfffffffcu,7);
    assert(!vm_read32(0) && !vm_read16(0xffffffffu) && invalid==1 && commits==5);
    puts("PASS guest load/store byte order, wrap, guards, mailbox and fence");
}
