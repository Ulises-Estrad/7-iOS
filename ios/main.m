#import <UIKit/UIKit.h>
#import <QuartzCore/CAMetalLayer.h>
#import <Metal/Metal.h>

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <unistd.h>
extern unsigned ppu_boot_frames_presented(void);
extern int seven_start(int argc, char **argv);

@interface Screen : UIView
@end
@implementation Screen
+ (Class)layerClass { return CAMetalLayer.class; }
@end

static CAMetalLayer *surface;
CAMetalLayer *SevenLayer(void) { return surface; }

@interface Port : UIResponder <UIApplicationDelegate>
@property(nonatomic,strong) UIWindow *window;
@property(nonatomic,strong) UILabel *status;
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
    self.status = [[UILabel alloc] initWithFrame:screen.bounds];
    self.status.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    self.status.textColor = UIColor.whiteColor;
    self.status.backgroundColor = [UIColor colorWithRed:0.025 green:0.09 blue:0.16 alpha:0.83];
    self.status.numberOfLines = 0;
    self.status.adjustsFontSizeToFitWidth = YES;
    self.status.minimumScaleFactor = 0.5;
    self.status.textAlignment = NSTextAlignmentCenter;
    [screen addSubview:self.status];
    [self.window makeKeyAndVisible];
    return YES;
}
- (void)applicationDidBecomeActive:(UIApplication *)app {
    if (self.ready) return;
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
        self.status.text = [NSString stringWithFormat:@"Missing or incomplete files\n%@", [missing componentsJoinedByString:@"\n"]];
        return;
    }
    NSString *documents = [NSHomeDirectory() stringByAppendingPathComponent:@"Documents"];
    NSString *hdd = [documents stringByAppendingPathComponent:@"dev_hdd0"];
    NSError *error = nil;
    if (![NSFileManager.defaultManager createDirectoryAtPath:hdd withIntermediateDirectories:YES attributes:nil error:&error] ||
        chdir(documents.fileSystemRepresentation) != 0) {
        self.status.text = error.localizedDescription ?: @"Cannot open save folder.";
        return;
    }
    setenv("PS3_VFS_ROOT", data.fileSystemRepresentation, 1);
    setenv("PS3_DEV_FLASH", [data stringByAppendingPathComponent:@"dev_flash"].fileSystemRepresentation, 1);
    setenv("RR7_FONT_DIR", [data stringByAppendingPathComponent:@"dev_flash/data/font"].fileSystemRepresentation, 1);
    setenv("PS3_HDD0_ROOT", hdd.fileSystemRepresentation, 1);
    setenv("GCM_FIFO_STRICT", "1", 1);
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO) < 0) {
        NSLog(@"SDL initialization: %s", SDL_GetError());
    }
    self.ready = YES;
    self.status.text = @"Starting Ridge Racer 7…";
    NSThread *game = [[NSThread alloc] initWithBlock:^{
        @autoreleasepool {
            NSString *elf = [data stringByAppendingPathComponent:@"EBOOT.elf"];
            char *args[] = {"Seven", (char *)elf.fileSystemRepresentation, NULL};
            int result = seven_start(2, args);
            dispatch_async(dispatch_get_main_queue(), ^{
                self.status.text = [NSString stringWithFormat:@"Game exited (%d)", result];
                self.status.hidden = NO;
            });
        }
    }];
    game.stackSize = 8 * 1024 * 1024;
    [game start];
    [NSTimer scheduledTimerWithTimeInterval:0.2 repeats:YES block:^(NSTimer *timer) {
        if (ppu_boot_frames_presented()) {
            self.status.hidden = YES;
            [timer invalidate];
        }
    }];
}
@end

int main(int argc, char **argv) {
    @autoreleasepool { return UIApplicationMain(argc,argv,nil,NSStringFromClass(Port.class)); }
}
