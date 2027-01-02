#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#import <os/log.h>
#import <os/proc.h>
#include <mach/mach.h>
#include <stdatomic.h>
#include <pthread.h>
#include "SevenPacing.h"
#include <unistd.h>
#include <fcntl.h>
#include "Diagnostics.h"
#include "../shared/Display.h"

extern unsigned ppu_boot_frames_presented(void);
extern unsigned cellGcm_flip_request_count(void);
extern int rsx_metal_backend_init(uint32_t, uint32_t, const char *);
static int logFD = -1;
static double began;
static atomic_uint messages, draws, ticks;

void SevenLog(const char *format, ...) {
    if (atomic_fetch_add(&messages, 1) >= 4096) return;
    char buf[512];
    va_list args;
    va_start(args, format);
    vsnprintf(buf, sizeof(buf), format, args);
    va_end(args);
    os_log_info(OS_LOG_DEFAULT, "[RR7] %{public}s", buf);
    if (logFD >= 0) dprintf(logFD, "%7.3f  %s\n", CACurrentMediaTime() - began, buf);
}

extern void cellGcm_rsx_process_fifo(void);
void SevenProcessFIFO(void) {
    @autoreleasepool {
        cellGcm_rsx_process_fifo();
    }
}

// UIKit cannot release GPU resources still referenced by an open command
// stream. Transfer the request to its owner and trim at the next frame.
static atomic_uint urgentTrim;
static void memorySample(const char *reason) {
    task_vm_info_data_t vm = {0};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(),TASK_VM_INFO,(task_info_t)&vm,&count)!=KERN_SUCCESS ||
        count < TASK_VM_INFO_REV1_COUNT) return;
    if (logFD >= 0) dprintf(logFD,"%7.3f  memory %s footprintKB=%llu residentKB=%llu availableKB=%zu ticks=%u draws=%u\n",
        CACurrentMediaTime()-began,reason,(unsigned long long)(vm.phys_footprint>>10),
        (unsigned long long)(vm.resident_size>>10),os_proc_available_memory()>>10,
        atomic_load(&ticks),atomic_load(&draws));
}
void SevenMemoryWarning(void) {
    atomic_store(&urgentTrim,1);
    memorySample("warning");
}
unsigned SevenTakeMemoryWarning(void) {
    return atomic_load(&urgentTrim) && atomic_exchange(&urgentTrim,0);
}
static void sampleLater(unsigned i) {
    if (i > 7200) return;
    unsigned delay=i<10?1:i<600?5:30;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,delay*NSEC_PER_SEC),
                   dispatch_get_global_queue(QOS_CLASS_UTILITY,0), ^{
        if (i<600) SevenLog("ticks=%u flips=%u presented=%u drawables=%u thermal=%ld",atomic_load(&ticks),
                             cellGcm_flip_request_count(),ppu_boot_frames_presented(),atomic_load(&draws),
                             (long)NSProcessInfo.processInfo.thermalState);
        // Independent of the verbose boot log's message quota.
        if (i>=600 || !(i%10)) memorySample("periodic");
        sampleLater(i+delay);
    });
}

void SevenTick(void) { atomic_fetch_add(&ticks, 1); }
void SevenPresented(unsigned phase,double stamp,unsigned session) {
    static const char *const names[SEVEN_SCENES]={
        "menu","video","machine","av","intro","race","pause","replay","results","world"
    };
    static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
    static SevenPacing state;
    static SevenRun run;
    SevenRun result;
    SevenWindow done;
    pthread_mutex_lock(&lock);
    int ready=seven_presented(&state,phase,stamp,&done);
    int measured=seven_measure_run(&run,session,phase,stamp,&result);
    pthread_mutex_unlock(&lock);
    if (measured) {
        const SevenWindow *w=&result.timing;
        SevenLog("AV timing course=%u visit=%u complete=%u intervals=%u elapsedMs=%.3f fps=%.3f p50=%u p95=%u p99=%u worst=%.2f over20=%u over40=%u dropped=%u unordered=%u",
                 seven_course(result.session),result.session>>8,result.complete,w->count,w->sum,
                 w->count*1000./w->sum,seven_percentile(w,50),seven_percentile(w,95),
                 seven_percentile(w,99),w->worst,w->late,w->slow,w->dropped,w->unordered);
    }
    if (ready) {
        SevenLog("screen phase=%s intervals=%u elapsedMs=%.3f p95=%u p99=%u worst=%.2f over20=%u over40=%u dropped=%u unordered=%u",
                 names[done.phase],done.count,done.sum,seven_percentile(&done,95),seven_percentile(&done,99),
                 done.worst,done.late,done.slow,done.dropped,done.unordered);
    }
}

void SevenDrawable(void) {
    static double last;
    static unsigned frames,late,slow;
    const double now = CACurrentMediaTime();
    if (last) {
        late += now-last > .020;
        slow += now-last > .040;
        if (++frames == 300) {
            SevenLog("frame intervals=%u over20ms=%u over40ms=%u",frames,late,slow);
            frames=late=slow=0;
        }
    }
    last=now;
    if (!atomic_fetch_add(&draws, 1)) SevenLog("first Metal drawable scheduled");
}

// Only layer setup needs the UI thread. The game and frame clock run separately.
int SevenInitMetal(void) {
    __block int rc = -1;
    SevenLog("initializing Metal");
    dispatch_sync(dispatch_get_main_queue(), ^{
        RR7Display d = SevenDisplay();
        SevenLog("output=%ux%u resolutionScale=%u", d.width,d.height,d.scale);
        if (d.width && d.height) rc = rsx_metal_backend_init(d.width,d.height,"Ridge Racer 7");
    });
    SevenLog("Metal init rc=%d", rc);
    return rc;
}

void SevenBeginDiagnostics(void) {
    began = CACurrentMediaTime();
    NSString *dir = [NSHomeDirectory() stringByAppendingPathComponent:@"Documents"];
    for (unsigned i=1;i<=SEVEN_PREVIEWS;i++) {
        NSString *name = [NSString stringWithFormat:@"SevenFrame%u.rgba",i];
        unlink([dir stringByAppendingPathComponent:name].fileSystemRepresentation);
    }
    NSString *path = [dir stringByAppendingPathComponent:@"Startup.log"];
    rename(path.fileSystemRepresentation,
           [dir stringByAppendingPathComponent:@"Previous.log"].fileSystemRepresentation);
    logFD = open(path.fileSystemRepresentation, O_WRONLY|O_CREAT|O_TRUNC|O_APPEND, 0600);
    SevenLog("Ridge Racer 7 build %s, %s", [[NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleVersion"] UTF8String],
             NSProcessInfo.processInfo.operatingSystemVersionString.UTF8String);

    // Keep a bounded copy of runtime warnings. A busy logger must never stall a guest thread.
    int fds[2];
    if (pipe(fds) == 0) {
        int reader = fds[0], writer = fds[1];
        int saved = dup(STDERR_FILENO);
        if (saved >= 0 && fcntl(writer, F_SETFL, O_NONBLOCK) == 0 && dup2(writer, STDERR_FILENO) >= 0) {
            dispatch_queue_t queue = dispatch_get_global_queue(QOS_CLASS_UTILITY, 0);
            dispatch_async(queue, ^{
                char buf[4096];
                size_t remaining = 1024 * 1024;
                ssize_t n;
                while ((n = read(reader, buf, sizeof(buf))) > 0) {
                    size_t size = MIN(remaining, (size_t)n);
                    if (size && logFD >= 0) write(logFD, buf, size);
                    remaining -= size;
                }
                close(reader);
            });
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3600 * NSEC_PER_SEC), queue, ^{
                dup2(saved, STDERR_FILENO);
                close(saved);
            });
        } else {
            close(reader);
            if (saved >= 0) close(saved);
        }
        close(writer);
    }
    sampleLater(0);
}
