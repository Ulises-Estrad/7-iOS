#import <UIKit/UIKit.h>
#import <QuartzCore/CAMetalLayer.h>
#import <Metal/Metal.h>

extern int rsx_metal_backend_init(uint32_t width, uint32_t height, const char *title);
extern void rsx_metal_backend_present(void);
extern void rsx_metal_backend_shutdown(void);
extern int seven_start(const char *elf) __attribute__((weak_import));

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
    self.status.textAlignment = NSTextAlignmentCenter;
    [screen addSubview:self.status];
    [self.window makeKeyAndVisible];
    return YES;
}
- (void)applicationDidBecomeActive:(UIApplication *)app {
    if (self.ready) return;
    NSString *data = [NSHomeDirectory() stringByAppendingPathComponent:@"Documents/data"];
    NSMutableArray *missing = [NSMutableArray array];
    for (NSString *file in @[@"EBOOT.elf", @"PS3_GAME/USRDIR", @"dev_flash/data/font"]) {
        NSString *path = [data stringByAppendingPathComponent:file];
        BOOL directory = NO;
        if (![NSFileManager.defaultManager fileExistsAtPath:path isDirectory:&directory] ||
            ([file isEqualToString:@"EBOOT.elf"] ?
             directory || [NSFileManager.defaultManager attributesOfItemAtPath:path error:nil].fileSize != 7818800 :
             !directory)) [missing addObject:file];
    }
    if (seven_start && !missing.count) {
        self.ready = YES;
        self.status.hidden = YES;
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0), ^{
            int rc = seven_start([data stringByAppendingPathComponent:@"EBOOT.elf"].fileSystemRepresentation);
            dispatch_async(dispatch_get_main_queue(), ^{
                self.status.text = [NSString stringWithFormat:@"Runtime exited (%d)", rc];
                self.status.hidden = NO;
            });
        });
        return;
    }
    self.ready = rsx_metal_backend_init(1280,720,"Seven") == 0;
    if (self.ready) rsx_metal_backend_present();
    self.status.text = [NSString stringWithFormat:@"7-iOS  /  ARM64 runtime test\n%@\n%@\n%@",
        self.ready ? surface.device.name : @"Metal initialization failed",
        seven_start ? @"Game module linked" : @"Game module absent",
        missing.count ? [@"Check Documents/data/\n" stringByAppendingString:[missing componentsJoinedByString:@"\n"]] : @"Local data paths found"];
}
- (void)applicationWillResignActive:(UIApplication *)app {
    if (self.ready && !self.status.hidden) {
        rsx_metal_backend_shutdown();
        self.ready = NO;
    }
}
@end

int main(int argc, char **argv) {
    @autoreleasepool { return UIApplicationMain(argc,argv,nil,NSStringFromClass(Port.class)); }
}
