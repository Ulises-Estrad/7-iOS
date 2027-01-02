// Exercise the pinned SDK implementation with a synthetic guest and real
// files under the harness's private working directory. No controller needed.
#include <assert.h>
#include "cellSaveData.c"

int g_resv_store_active;
uint32_t g_ww_lo, g_ww_hi;
void ppu_resv_break_store(uint64_t ea) { (void)ea; }
void ps3_ww_report_inline(uint32_t addr, uint64_t val, int width) {}
int spu_coh_is_reserved(uint32_t addr) { return 0; }
void spu_lockline_lock(void) {}
void spu_lockline_unlock(void) {}
void spu_coh_notify_write(uint32_t addr) {}
void ps3_hle_register_ctx(uint32_t nid,const char* name,void (*fn)(ppu_context*)) {}

enum { PREFIX=0x10100, LIST=0x10200, BUF=0x10300, ENTRIES=0x11000,
       PARAMS=0x13000, NAME=0x14000, DATA=0x40000 };
static int next, reading, fail;
static const char *payload, *detail;
static uint32_t length;
static void simulate(uint32_t opd, uint64_t result, uint64_t get, uint64_t set,
                     uint64_t d,uint64_t e,uint64_t f,uint64_t g,uint64_t h) {
    switch (opd) {
    case 1:  // All existing rows are compatible, even if the SDK offers zero first.
        vm_write32(set+8,vm_read32(get+4));
        vm_write32(set+12,vm_read32(get+8));
        break;
    case 2:
        if (!reading) {
            CellSaveDataSystemFileParam* params=(void*)(vm_base+PARAMS);
            memset(params,0,sizeof(*params));
            snprintf(params->detail,sizeof params->detail,"%s",
                     detail ? detail : "1:33.764\nCAT. 1 BISONTE\nAviator Loop\nDriver");
            strcpy(params->listParam,payload);
            vm_write32(set,PARAMS);
        }
        break;
    case 3:
        if (next++) {
            assert(vm_read32(get)==length);
            vm_write32(result,fail==1 ? (uint32_t)-2 : CELL_SAVEDATA_CBRESULT_OK_LAST);
            return;
        }
        if (fail==2) { vm_write32(result,CELL_SAVEDATA_CBRESULT_OK_LAST); return; }
        strcpy((char*)vm_base+NAME,payload);
        vm_write32(set,reading ? CELL_SAVEDATA_FILEOP_READ : CELL_SAVEDATA_FILEOP_WRITE);
        vm_write32(set+8,CELL_SAVEDATA_FILETYPE_SECUREFILE);
        vm_write32(set+28,NAME);
        vm_write32(set+36,length);
        vm_write32(set+40,fail==3 ? 8 : length);
        vm_write32(set+44,DATA);
        break;
    default: assert(0);
    }
}
ps3_guest_caller_fn g_ps3_guest_caller=simulate;

int seven_test_payload(int kind,int read,int failure,
                       const void *expected,uint32_t size,const char *description) {
    assert(expected && size && size<=0x20000);
    length=size;
    detail=description;
    assert(cellSaveData_set_scratch_region(0x20000,0x20000)==0);
    next=0; reading=read; fail=failure;
    payload=kind==0 ? "GAME" : kind==1 ? "REPLAY" : "GHOST";
    if (reading) memset(vm_base+DATA,0,length);
    else memcpy(vm_base+DATA,expected,length);
    snprintf((char*)vm_base+PREFIX,32,"BLJS10001%s",payload);
    vm_write32(LIST+8,PREFIX);
    vm_write32(BUF,100);
    vm_write32(BUF+4,64);
    vm_write32(BUF+32,8192);
    vm_write32(BUF+36,ENTRIES);
    CellSaveDataSetBuf* buf=(void*)(uintptr_t)BUF;
    CellSaveDataStatCallback stat=(CellSaveDataStatCallback)(uintptr_t)2;
    CellSaveDataFileCallback file=(CellSaveDataFileCallback)(uintptr_t)3;
    int result;
    if (!kind)
        result=(reading ? cellSaveDataAutoLoad : cellSaveDataAutoSave)(
            0,(char*)(uintptr_t)PREFIX,0,buf,stat,file,0,NULL);
    else
        result=(reading ? cellSaveDataListLoad2 : cellSaveDataListSave2)(
            0,(void*)(uintptr_t)LIST,buf,(CellSaveDataListCallback)(uintptr_t)1,stat,file,0,NULL);
    if (reading && !result) assert(!memcmp(vm_base+DATA,expected,length));
    return result;
}

int seven_test_io(int kind,int read,int byte,int failure) {
    uint8_t data[32];
    memset(data,byte,sizeof data);
    return seven_test_payload(kind,read,failure,data,sizeof data,NULL);
}
