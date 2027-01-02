#import <UIKit/UIKit.h>
#import <QuartzCore/CAMetalLayer.h>
#import <Metal/Metal.h>

#import <AVFoundation/AVFoundation.h>
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <unistd.h>
#include "Diagnostics.h"
#include "../shared/Display.h"
extern void SevenConnectControllers(void);
extern int seven_start(int argc, char **argv);

@interface Screen : UIView
@end
@implementation Screen
+ (Class)layerClass { return CAMetalLayer.class; }
- (void)layoutSubviews {
    [super layoutSubviews];
    if (!self.window) return;
    CGFloat scale = self.window.screen.nativeScale;
    CGSize size = CGSizeMake(round(self.bounds.size.width*scale),round(self.bounds.size.height*scale));
    if (size.width<1 || size.height<1) return;
    CAMetalLayer *layer=(CAMetalLayer *)self.layer;
    layer.contentsScale=scale;
    if (!CGSizeEqualToSize(size,layer.drawableSize)) layer.drawableSize=size;
    SevenOutput((unsigned)size.width,(unsigned)size.height);
}
@end

static CAMetalLayer *surface;
CAMetalLayer *SevenLayer(void) { return surface; }

@interface Port : UIResponder <UIApplicationDelegate>
@property(nonatomic,strong) UIWindow *window;
@property(nonatomic,assign) BOOL ready;
@end
@implementation Port
- (BOOL)application:(UIApplication *)application didFinishLaunchingWithOptions:(NSDictionary *)options {
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIViewController *controller = [UIViewController new];
    Screen *screen = [[Screen alloc] initWithFrame:self.window.bounds];
    surface = (CAMetalLayer *)screen.layer;
    controller.view = screen;
    self.window.rootViewController = controller;
    screen.backgroundColor = UIColor.blackColor;
    self.window.backgroundColor = UIColor.blackColor;
    setenv("PS3_VERBOSE","0",1);  // Avoid a file lock on every guest semaphore wait.
    SevenBeginDiagnostics();
    [self.window makeKeyAndVisible];
    [screen setNeedsLayout];
    [screen layoutIfNeeded];
    SevenGraphicsInit();
    return YES;
}
- (void)applicationDidReceiveMemoryWarning:(UIApplication *)app {
    SevenMemoryWarning();
}
- (void)applicationWillTerminate:(UIApplication *)app {
    SevenLog("iOS will terminate");
}
- (void)applicationDidBecomeActive:(UIApplication *)app {
    if (self.ready) return;
    self.ready = YES;
    SevenLog("checking local data");
    NSString *data = [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"data"];
    NSMutableArray *missing = [NSMutableArray array];
    NSDictionary *sizes = @{
        @"PS3_GAME/ICON0.PNG": @(77970ULL),
        @"PS3_GAME/ICON1.PAM": @(2285568ULL),
        @"PS3_GAME/PARAM.SFO": @(976ULL),
        @"PS3_GAME/PIC0.PNG": @(171326ULL),
        @"PS3_GAME/PIC0_00.PNG": @(174895ULL),
        @"PS3_GAME/PIC0_01.PNG": @(171326ULL),
        @"PS3_GAME/PIC1.PNG": @(1633445ULL),
        @"PS3_GAME/PIC2.PNG": @(35740ULL),
        @"PS3_GAME/PIC2_00.PNG": @(36050ULL),
        @"PS3_GAME/PIC2_01.PNG": @(35740ULL),
        @"PS3_GAME/PS3LOGO.DAT": @(5120ULL),
        @"PS3_GAME/SND0.AT3": @(289960ULL),
        @"PS3_GAME/USRDIR/AURORAVISION.PAM": @(59576320ULL),
        @"PS3_GAME/USRDIR/BGM.NUB": @(615863504ULL),
        @"PS3_GAME/USRDIR/E3.PAM": @(151226368ULL),
        @"PS3_GAME/USRDIR/EBOOT.BIN": @(7821232ULL),
        @"PS3_GAME/USRDIR/ENDING.PAM": @(614176768ULL),
        @"PS3_GAME/USRDIR/GAME_DJ.NUB": @(152147600ULL),
        @"PS3_GAME/USRDIR/INTRO.PAM": @(164446208ULL),
        @"PS3_GAME/USRDIR/MENU.PAM": @(49606656ULL),
        @"PS3_GAME/USRDIR/RR7.DAT": @(5231794176ULL),
        @"PS3_GAME/USRDIR/TITLE.PAM": @(73951232ULL),
        @"PS3_GAME/USRDIR/TITLE2.PAM": @(76324864ULL),
        @"EBOOT.elf": @(7818800ULL),
        @"dev_flash/data/font/SCE-PS3-RD-R-LATIN.TTF": @(38388ULL),
        @"dev_flash/data/font/SCE-PS3-NR-R-JPN.TTF": @(3103800ULL),
    };
    for (NSString *file in sizes) {
        NSString *path = [data stringByAppendingPathComponent:file];
        NSDictionary *attrs = [NSFileManager.defaultManager attributesOfItemAtPath:path error:NULL];
        if (![attrs.fileType isEqualToString:NSFileTypeRegular] || attrs.fileSize != [sizes[file] unsignedLongLongValue])
            [missing addObject:file];
    }
    if (missing.count) {
        SevenLog("missing or incomplete: %s", [missing componentsJoinedByString:@", "].UTF8String);
        return;
    }
    NSString *documents = [NSHomeDirectory() stringByAppendingPathComponent:@"Documents"];
    NSString *hdd = [documents stringByAppendingPathComponent:@"dev_hdd0"];
    NSError *error = nil;
    if (![NSFileManager.defaultManager createDirectoryAtPath:hdd withIntermediateDirectories:YES attributes:nil error:&error] ||
        chdir(documents.fileSystemRepresentation) != 0) {
        SevenLog("save folder error: %s", error ? error.localizedDescription.UTF8String : strerror(errno));
        return;
    }
    extern int SevenApplyReset(void);
    if (!SevenApplyReset()) SevenLog("could not complete pending progress reset");
    setenv("PS3_VFS_ROOT", data.fileSystemRepresentation, 1);
    setenv("PS3_DEV_FLASH", [data stringByAppendingPathComponent:@"dev_flash"].fileSystemRepresentation, 1);
    setenv("RR7_FONT_DIR", [data stringByAppendingPathComponent:@"dev_flash/data/font"].fileSystemRepresentation, 1);
    setenv("PS3_HDD0_ROOT", hdd.fileSystemRepresentation, 1);
    setenv("GCM_FIFO_STRICT", "1", 1);
    SevenLog("data ready, initializing SDL");
    SDL_SetMainReady();
    SDL_SetHint("SDL_AUDIO_CATEGORY", "playback");
    AVAudioSession *session = AVAudioSession.sharedInstance;
    NSError *audioError = nil;
    if (![session setCategory:AVAudioSessionCategoryPlayback error:&audioError] ||
        ![session setActive:YES error:&audioError])
        SevenLog("audio session error %s",audioError.localizedDescription.UTF8String);
    if (SDL_Init(SDL_INIT_AUDIO) < 0) {
        SevenLog("SDL initialization: %s", SDL_GetError());
    }
    SevenConnectControllers();
    SevenLog("starting guest thread");
    NSThread *game = [[NSThread alloc] initWithBlock:^{
        @autoreleasepool {
            NSString *elf = [data stringByAppendingPathComponent:@"EBOOT.elf"];
            char *args[] = {"Seven", (char *)elf.fileSystemRepresentation, NULL};
            int result = seven_start(2, args);
            SevenLog("game returned %d", result);
        }
    }];
    game.stackSize = 8 * 1024 * 1024;
    [game start];
}
@end

int main(int argc, char **argv) {
    @autoreleasepool { return UIApplicationMain(argc,argv,nil,NSStringFromClass(Port.class)); }
}
