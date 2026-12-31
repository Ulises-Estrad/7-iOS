// Sample seven scanlines from the source of the display blit. Keep only
// aggregate brightness in Startup.log. No images or full-frame stalls.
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
