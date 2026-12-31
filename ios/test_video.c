#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "cellVideoOut.c"

static uint8_t ram[2048];
uint8_t *vm_base = ram;

int main(void) {
    _Static_assert(offsetof(CellVideoOutDeviceInfo, availableModes) == 32, "PS3 mode table");
    _Static_assert(sizeof(CellVideoOutDeviceInfo) == 456, "PS3 device info size");
    uint8_t *p = ram + 128;
    p[456] = 0x55;
    assert(cellVideoOutGetDeviceInfo(0, 0, (void *)128) == 0);
    assert(p[0] == 1 && p[4] == 4 && p[5] == 1 && p[456] == 0x55);
    for (int i = 0; i < 4; ++i) {
        uint8_t *mode = p + 32 + 8*i;
        assert(mode[6] == 0 && mode[7] == 1);
    }
    assert(p[48] == CELL_VIDEO_OUT_RESOLUTION_720);
    assert(p[56] == CELL_VIDEO_OUT_RESOLUTION_1080);
    assert(cellVideoOutGetState(0, 0, (void *)128) == 0);
    assert(p[0] == 0 && p[8] == CELL_VIDEO_OUT_RESOLUTION_720);
    puts("PASS: display connection, guest mode offsets, refresh rates and 720p state");
}
