#import <AppKit/AppKit.h>
#include <unistd.h>

#if !__has_feature(objc_arc)
#error "AliceHub game visibility requires ARC for its asynchronous block state"
#endif

// Execute visibility changes inside the SDL process: accessory apps cannot
// reliably be hidden remotely with NSRunningApplication.hide().
__attribute__((constructor)) static void AliceHubVisibilityStart(void) {
    const char *path = getenv("ALICEHUB_VISIBILITY_DIR");
    if (!path || !*path) return;
    NSString *directory = [NSString stringWithUTF8String:path];
    dispatch_async(dispatch_get_main_queue(), ^{
        __block NSString *last = nil;
        __block NSMutableArray<NSWindow *> *windows = [NSMutableArray array];
        __block NSMutableSet<NSWindow *> *minimized = [NSMutableSet set];
        static dispatch_source_t timer;
        timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
        dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC, 10 * NSEC_PER_MSEC);
        dispatch_source_set_event_handler(timer, ^{
            NSString *request = [NSString stringWithContentsOfFile:[directory stringByAppendingPathComponent:@"request"] encoding:NSUTF8StringEncoding error:nil];
            if (!request || [request isEqualToString:last]) return;
            if ([request hasPrefix:@"hide:"]) {
                [windows removeAllObjects]; [minimized removeAllObjects];
                for (NSWindow *window in NSApp.windows) {
                    if (window.visible || window.miniaturized) {
                        [windows addObject:window];
                        if (window.miniaturized) { [minimized addObject:window]; [window deminiaturize:nil]; }
                        [window orderOut:nil];
                    }
                }
                [NSApp hide:nil];
            } else if ([request hasPrefix:@"show:"]) {
                [NSApp unhideWithoutActivation];
                for (NSWindow *window in (windows.count ? windows : NSApp.windows)) {
                    if (window.miniaturized) [window deminiaturize:nil];
                    [window makeKeyAndOrderFront:nil];
                }
                // Keep references so a repeated show request can recover focus as well.
            } else return;
            last = request;
            [request writeToFile:[directory stringByAppendingPathComponent:@"ack"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
        });
        dispatch_resume(timer);
    });
}
