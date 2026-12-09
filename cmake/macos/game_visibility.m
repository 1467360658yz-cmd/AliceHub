#import <AppKit/AppKit.h>
#include <unistd.h>
#include "game_audio.h"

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
        NSHashTable<NSWindow *> *windows = [NSHashTable weakObjectsHashTable];
        __block BOOL applying = NO;
        static dispatch_source_t timer;
        timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
        dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC, 10 * NSEC_PER_MSEC);
        dispatch_source_set_event_handler(timer, ^{
            NSString *request = [NSString stringWithContentsOfFile:[directory stringByAppendingPathComponent:@"request"] encoding:NSUTF8StringEncoding error:nil];
            if (applying || !request || [request isEqualToString:last]) return;
            if ([request hasPrefix:@"hide:"]) {
                if (!alicehub_audio_set_suspended(true)) return;
                [windows removeAllObjects];
                for (NSWindow *window in NSApp.windows) {
                    if (window.visible || window.miniaturized) {
                        [windows addObject:window];
                        [window orderOut:nil];
                    }
                }
                [NSApp hide:nil];
            } else if ([request hasPrefix:@"show:"]) {
                [NSApp unhideWithoutActivation];
                for (NSWindow *window in (windows.count ? windows.allObjects : NSApp.windows)) {
                    if (window.miniaturized) [window deminiaturize:nil];
                    [window makeKeyAndOrderFront:nil];
                }
                if (!alicehub_audio_set_suspended(false)) return;
                // Keep references so a repeated show request can recover focus as well.
            } else return;
            applying = YES;
            // Publish only after the current AppKit transaction and WindowServer flush.
            dispatch_async(dispatch_get_main_queue(), ^{
                for (NSWindow *window in windows) [window flushWindow];
                if ([request writeToFile:[directory stringByAppendingPathComponent:@"ack"] atomically:YES encoding:NSUTF8StringEncoding error:nil]) last = request;
                applying = NO;
            });
        });
        dispatch_resume(timer);
    });
}
