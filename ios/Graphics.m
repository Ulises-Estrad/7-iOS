#import <UIKit/UIKit.h>
#import <QuartzCore/CAMetalLayer.h>
#include "../shared/Display.h"
#include "Diagnostics.h"
extern unsigned SevenGraphicsRevision(void);
extern void SevenGraphicsPixels(uint8_t*,unsigned);
extern CAMetalLayer *SevenLayer(void);

void SevenStoreGraphics(unsigned bits) {
    @autoreleasepool {
        [NSUserDefaults.standardUserDefaults setInteger:bits forKey:@"graphics"];
        SevenLog("applied resolutionScale=%u fxaa=%u mipmaps=%u anisotropy=%u",
                 bits&255,(bits>>8)&1,(bits>>9)&1,bits>>10);
    }
}

// The common Options page uses straight-alpha ARGB. Composite at output
// resolution so the scene quality setting never changes label placement.
void SevenGraphicsTick(void) {
    static unsigned last;
    static CGSize previous;
    static CALayer *page;
    unsigned revision=SevenGraphicsRevision();
    CAMetalLayer *layer=SevenLayer();
    if (last==revision && CGSizeEqualToSize(previous,layer.drawableSize)) return;
    last=revision;
    previous=layer.drawableSize;
    if (!last) { [page removeFromSuperlayer]; page=nil; return; }
    if (!page) {
        page=[CALayer layer];
        [layer addSublayer:page];
    }
    unsigned density=previous.height>720 ? 2 : 1;
    size_t w=960*density,h=540*density;
    NSMutableData *data=[NSMutableData dataWithLength:w*h*4];
    SevenGraphicsPixels(data.mutableBytes,density);
    CGColorSpaceRef cs=CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef provider=CGDataProviderCreateWithCFData((__bridge CFDataRef)data);
    CGImageRef image=CGImageCreate(w,h,8,32,w*4,cs,kCGBitmapByteOrder32Little|kCGImageAlphaFirst,
                                   provider,NULL,true,kCGRenderingIntentDefault);
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    RR7Rect view=rr7_view((unsigned)previous.width,(unsigned)previous.height,1);
    CGFloat scale=layer.contentsScale;
    // The custom page sits inside the left Options frame.
    page.frame=CGRectMake(0,0,view.w/scale,view.h/scale);
    page.contents=(__bridge id)image;
    [CATransaction commit];
    CGImageRelease(image);
    CGDataProviderRelease(provider);
    CGColorSpaceRelease(cs);
}
int SevenStoreName(const char *name) {
    @autoreleasepool {
        NSString *text=[NSString stringWithUTF8String:name];
        if (!text) return 0;
        [NSUserDefaults.standardUserDefaults setObject:text forKey:@"playerName"];
        return [[NSUserDefaults.standardUserDefaults stringForKey:@"playerName"] isEqualToString:text];
    }
}
void SevenGraphicsInit(void) {
    extern void SevenLoadName(const char*);
    SevenLoadName([NSUserDefaults.standardUserDefaults stringForKey:@"playerName"].UTF8String);
    SevenLoadGraphics((unsigned)[NSUserDefaults.standardUserDefaults integerForKey:@"graphics"]);
    [NSTimer scheduledTimerWithTimeInterval:1.0/60 repeats:YES block:^(NSTimer *timer) {
        SevenGraphicsTick();
    }];
}
