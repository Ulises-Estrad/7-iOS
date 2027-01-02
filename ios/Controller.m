#import <GameController/GameController.h>
#include "Diagnostics.h"
#include "SevenPad.h"
#include "../shared/Display.h"

static NSArray<GCExtendedGamepad *> *pads;
static void RefreshPads(void) {
    NSMutableArray *active = [NSMutableArray array];
    for (GCController *controller in GCController.controllers) {
        GCExtendedGamepad *pad = controller.extendedGamepad;
        if (!pad) continue;
        pad.buttonMenu.preferredSystemGestureState = GCSystemGestureStateDisabled;
        pad.buttonOptions.preferredSystemGestureState = GCSystemGestureStateDisabled;
        [active addObject:pad];
    }
    @synchronized (GCController.class) { pads = [active copy]; }
    SevenLog("controllers=%lu DualSense=%d", (unsigned long)active.count,
             [active.firstObject isKindOfClass:GCDualSenseGamepad.class]);
}

void SevenConnectControllers(void) {
    for (NSString *event in @[GCControllerDidConnectNotification, GCControllerDidDisconnectNotification]) {
        [NSNotificationCenter.defaultCenter addObserverForName:event object:nil
            queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) { RefreshPads(); }];
    }
    RefreshPads();
}

static uint8_t axis(float value) {
    if (fabsf(value) < 0.10f) return 128;
    float amount = (fabsf(value) - 0.10f) / 0.90f;
    return (uint8_t)lroundf(128 + (value < 0 ? -128 : 127) * fminf(amount, 1));
}

void SevenPollPads(PadHostState *states, int count) {
    @autoreleasepool {
        NSArray<GCExtendedGamepad *> *current;
        @synchronized (GCController.class) { current = pads; }
        for (int i = 0; i < count; i++) {
            PadHostState s = {.analog_lx=128, .analog_ly=128, .analog_rx=128, .analog_ry=128};
            if (i >= current.count) { states[i] = s; continue; }
            GCExtendedGamepad *g = current[i];
            s.connected = 1;
            // DualSense Create (Share) is the left system button. Options is on the right.
            if (g.buttonOptions.isPressed || ([g isKindOfClass:GCDualSenseGamepad.class] &&
                    ((GCDualSenseGamepad *)g).touchpadButton.isPressed)) s.buttons |= CELL_PAD_CTRL_SELECT;
            if (g.buttonMenu.isPressed) s.buttons |= CELL_PAD_CTRL_START;
            if (g.leftThumbstickButton.isPressed) s.buttons |= CELL_PAD_CTRL_L3;
            if (g.rightThumbstickButton.isPressed) s.buttons |= CELL_PAD_CTRL_R3;
#define MAP(input, flag, pressure) if (input.isPressed) { s.buttons |= CELL_PAD_CTRL_##flag; s.pressure = 255; }
            MAP(g.buttonA, CROSS, press_cross)
            MAP(g.buttonB, CIRCLE, press_circle)
            MAP(g.buttonX, SQUARE, press_square)
            MAP(g.buttonY, TRIANGLE, press_triangle)
            MAP(g.dpad.up, UP, press_up)
            MAP(g.dpad.down, DOWN, press_down)
            MAP(g.dpad.left, LEFT, press_left)
            MAP(g.dpad.right, RIGHT, press_right)
            MAP(g.leftShoulder, L1, press_l1)
            MAP(g.rightShoulder, R1, press_r1)
#undef MAP
            s.trigger_l2 = lroundf(g.leftTrigger.value * 255);
            s.trigger_r2 = lroundf(g.rightTrigger.value * 255);
            if (s.trigger_l2 > 23) s.buttons |= CELL_PAD_CTRL_L2;
            if (s.trigger_r2 > 23) s.buttons |= CELL_PAD_CTRL_R2;
            s.analog_lx = axis(g.leftThumbstick.xAxis.value);
            s.analog_ly = axis(-g.leftThumbstick.yAxis.value);
            s.analog_rx = axis(g.rightThumbstick.xAxis.value);
            s.analog_ry = axis(-g.rightThumbstick.yAxis.value);
            if (!i) {
                s.buttons=SevenMenuPad(s.buttons);
                // Movie scripts read both channels. Masking the button word
                // alone lets a consumed press leak into the next screen.
#define SYNC(key,member) s.member=(s.buttons&CELL_PAD_CTRL_##key) ? 255 : 0
                SYNC(CROSS,press_cross); SYNC(CIRCLE,press_circle);
                SYNC(TRIANGLE,press_triangle); SYNC(SQUARE,press_square);
                SYNC(UP,press_up); SYNC(DOWN,press_down);
                SYNC(LEFT,press_left); SYNC(RIGHT,press_right);
                SYNC(L1,press_l1); SYNC(R1,press_r1);
#undef SYNC
                if (!(s.buttons&CELL_PAD_CTRL_L2)) s.trigger_l2=0;
                if (!(s.buttons&CELL_PAD_CTRL_R2)) s.trigger_r2=0;
            }
            states[i] = s;
        }
    }
}
