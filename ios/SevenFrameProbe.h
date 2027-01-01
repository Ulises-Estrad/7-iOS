#import <QuartzCore/QuartzCore.h>

// Sample seven scanlines from the source of the display blit. Keep only
// aggregate brightness in Startup.log. Diagnostic previews are separate.
extern void SevenLog(const char *, ...);
static unsigned sevenFrames;
static unsigned seven_sample_frame(void) {
    unsigned n = ++sevenFrames;
    // Consecutive pairs cover both sides of a double-buffered scanout.
    return n <= 4 || (n <= 36001 && n % 300 <= 1) ? n : 0;
}

static void seven_probe(id<MTLCommandBuffer> cb, id<MTLTexture> src, unsigned frame) {
    NSUInteger w = src.width, h = src.height;
    if (!w || h < 8 || (src.pixelFormat != MTLPixelFormatRGBA8Unorm &&
                         src.pixelFormat != MTLPixelFormatBGRA8Unorm)) {
        SevenLog("frame=%u source=%lux%lu format=%lu", frame, (unsigned long)w,
                 (unsigned long)h, (unsigned long)src.pixelFormat);
        return;
    }
    NSUInteger stride = (4 * w + 255) & ~(NSUInteger)255;
    id<MTLBuffer> rows = [src.device newBufferWithLength:7*stride options:MTLResourceStorageModeShared];
    if (!rows) return;
    id<MTLBlitCommandEncoder> copy = [cb blitCommandEncoder];
    for (unsigned i = 0; i < 7; ++i) {
        [copy copyFromTexture:src sourceSlice:0 sourceLevel:0
                  sourceOrigin:MTLOriginMake(0, h*(i+1)/8, 0) sourceSize:MTLSizeMake(w,1,1)
                      toBuffer:rows destinationOffset:i*stride destinationBytesPerRow:stride
         destinationBytesPerImage:stride];
    }
    [copy endEncoding];
    [cb addCompletedHandler:^(id<MTLCommandBuffer> completed) {
        if (completed.status != MTLCommandBufferStatusCompleted) {
            SevenLog("frame=%u Metal error=%ld", frame, (long)completed.error.code);
            return;
        }
        unsigned peak = 0, lit = 0, alpha = 0;
        for (unsigned i = 0; i < 7; ++i) {
            const unsigned char *p = (const unsigned char *)rows.contents + i*stride;
            for (NSUInteger x = 0; x < w; ++x, p+=4) {
                unsigned v = MAX(p[0], MAX(p[1], p[2]));
                if (peak < v) peak = v;
                lit += v > 8;
                alpha += p[3] != 0;
            }
        }
        SevenLog("frame=%u source=%lux%lu peak=%u lit=%u/%u alpha=%u", frame,
                 (unsigned long)w, (unsigned long)h, peak, lit, (unsigned)(7*w), alpha);
    }];
}

#include "SevenPacing.h"
extern int SevenVideoDisplayed(void);
extern int SevenWorldDisplayed(void);
extern void SevenPresented(unsigned phase,double stamp,unsigned session);
extern unsigned SevenDiscSession(void);
static unsigned sevenSession;
static unsigned sevenPreview, sevenPhase;
static void seven_sample_scene(unsigned carDraws, rr7_hud_range hud,unsigned count) {
    static SevenVisits visits;
    switch (hud.kind) {
        case RR7_HUD_AV: sevenPhase=SEVEN_AV; break;
        case RR7_HUD_REPLAY: sevenPhase=SEVEN_REPLAY; break;
        case RR7_HUD_INTRO: sevenPhase=SEVEN_INTRO; break;
        case RR7_HUD_RESULTS: sevenPhase=SEVEN_RESULTS; break;
        case RR7_HUD_RACE:
            sevenPhase=hud.overlay<hud.end ? SEVEN_PAUSE : SEVEN_DRIVE;
            break;
        default:
            sevenPhase=carDraws>=8 ? SEVEN_MACHINE : (SevenVideoDisplayed() && count<=80) ? SEVEN_MOVIE :
                       SevenWorldDisplayed() ? SEVEN_WORLD : SEVEN_MENU;
            break;
    }
    static SevenCourseVisits courses;
    sevenSession=SevenDiscSession();
    sevenPreview=seven_preview_slot(&visits,sevenPhase);
    if (sevenSession && !sevenPreview)
        sevenPreview=seven_course_preview(&courses,sevenSession,sevenPhase,CACurrentMediaTime());
}
static void seven_save_preview(id<MTLCommandBuffer> cb) {
    if (!sevenPreview || !seven_preview_pso || !seven_history || !seven_height || !seven_width) return;
    unsigned w=MIN((unsigned)seven_width,896u);
    unsigned h=MAX(1u,(unsigned)(w*seven_height/seven_width));
    if (h>512) return;
    NSUInteger bytes=4*w*h;
    id<MTLBuffer> out=[s_dev newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    if (!out) return;
    unsigned input[]={(unsigned)seven_width,(unsigned)seven_height,w,h};
    id<MTLComputeCommandEncoder> c=[cb computeCommandEncoder];
    if (!c) return;
    [c setComputePipelineState:seven_preview_pso];
    [c setBuffer:seven_history offset:0 atIndex:0];
    [c setBuffer:out offset:0 atIndex:1];
    [c setBytes:input length:sizeof input atIndex:2];
    [c dispatchThreadgroups:MTLSizeMake((w+7)/8,(h+7)/8,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
    [c endEncoding];
    unsigned frame=sevenFrames,which=sevenPreview;
    [cb addCompletedHandler:^(id<MTLCommandBuffer> completed) {
        if (completed.status!=MTLCommandBufferStatusCompleted) return;
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
            @autoreleasepool {
                NSString *file=[NSString stringWithFormat:@"Documents/SevenFrame%u.rgba",which];
                NSString *path=[NSHomeDirectory() stringByAppendingPathComponent:file];
                uint32_t header[]={0x31523753u,frame,w,h};
                NSMutableData *data=[NSMutableData dataWithCapacity:sizeof header+bytes];
                [data appendBytes:header length:sizeof header];
                [data appendBytes:out.contents length:bytes];
                BOOL ok=[data writeToFile:path atomically:YES];
                SevenLog("game preview=%u frame=%u size=%ux%u stored=%d",which,frame,w,h,ok);
            }
        });
    }];
}
