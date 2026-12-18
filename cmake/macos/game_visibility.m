#import <AppKit/AppKit.h>
#include <limits.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "game_audio.h"

#if !__has_feature(objc_arc)
#error "AliceHub game visibility requires ARC for its asynchronous block state"
#endif

// Execute visibility changes inside the SDL process: accessory apps cannot
// reliably be hidden remotely with NSRunningApplication.hide().
__attribute__((constructor)) static void AliceHubVisibilityStart(void) {
    @autoreleasepool {
        const char *path = getenv("ALICEHUB_VISIBILITY_DIR");
        if (!path || !*path) return;
        NSString *directory = [NSString stringWithUTF8String:path];
        if (!directory) return;
        NSString *reqPath = [directory stringByAppendingPathComponent:@"request"];
        NSString *ackPath = [directory stringByAppendingPathComponent:@"ack"];
        char reqPathBuf[PATH_MAX];
        if (![reqPath getFileSystemRepresentation:reqPathBuf maxLength:sizeof(reqPathBuf)]) return;
        NSData *reqPathBytes = [NSData dataWithBytes:reqPathBuf length:strlen(reqPathBuf) + 1];

        // Poll request file metadata on a background serial queue so idle ticks never wake
        // the main thread or perform main-thread disk I/O. Only dispatch to main on change.
        dispatch_queue_t pollQueue = dispatch_queue_create("AliceHub.Visibility.Poll", DISPATCH_QUEUE_SERIAL);
        NSHashTable<NSWindow *> *windows = [NSHashTable weakObjectsHashTable];
        __block NSString *lastAcked = nil;
        __block BOOL inFlight = NO;
        __block BOOL hasLastStat = NO;
        __block ino_t lastIno = 0;
        __block off_t lastSize = 0;
        __block struct timespec lastMtime = {0, 0};
        __block struct timespec lastCtime = {0, 0};

        static dispatch_source_t timer;
        timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, pollQueue);
        dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC, 10 * NSEC_PER_MSEC);
        dispatch_source_set_event_handler(timer, ^{
            if (inFlight) return;
            struct stat st;
            const char *reqCPath = (const char *)reqPathBytes.bytes;
            if (stat(reqCPath, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > 4096)
                return;
            if (hasLastStat &&
                st.st_ino == lastIno &&
                st.st_size == lastSize &&
                st.st_mtimespec.tv_sec == lastMtime.tv_sec &&
                st.st_mtimespec.tv_nsec == lastMtime.tv_nsec &&
                st.st_ctimespec.tv_sec == lastCtime.tv_sec &&
                st.st_ctimespec.tv_nsec == lastCtime.tv_nsec) {
                return;
            }
            @autoreleasepool {
                NSString *request = [NSString stringWithContentsOfFile:reqPath encoding:NSUTF8StringEncoding error:nil];
                if (!request) return;
                if ([request isEqualToString:lastAcked]) {
                    lastIno = st.st_ino;
                    lastSize = st.st_size;
                    lastMtime = st.st_mtimespec;
                    lastCtime = st.st_ctimespec;
                    hasLastStat = YES;
                    return;
                }
                BOOL isHide = [request hasPrefix:@"hide:"];
                BOOL isShow = !isHide && [request hasPrefix:@"show:"];
                if (!isHide && !isShow) {
                    lastIno = st.st_ino;
                    lastSize = st.st_size;
                    lastMtime = st.st_mtimespec;
                    lastCtime = st.st_ctimespec;
                    hasLastStat = YES;
                    return;
                }

                inFlight = YES;
                ino_t snapIno = st.st_ino;
                off_t snapSize = st.st_size;
                struct timespec snapMtime = st.st_mtimespec;
                struct timespec snapCtime = st.st_ctimespec;
                dispatch_async(dispatch_get_main_queue(), ^{
                    if (isHide) {
                        // Best-effort audio pause: never block window hiding or spin-retry
                        // if CoreAudio fails (e.g. output device unplugged).
                        (void)alicehub_audio_set_suspended(true);
                        [windows removeAllObjects];
                        for (NSWindow *window in NSApp.windows) {
                            if (window.visible || window.miniaturized) {
                                [windows addObject:window];
                                [window orderOut:nil];
                            }
                        }
                        [NSApp hide:nil];
                    } else {
                        [NSApp unhideWithoutActivation];
                        for (NSWindow *window in (windows.count ? windows.allObjects : NSApp.windows)) {
                            if (window.miniaturized) [window deminiaturize:nil];
                            [window makeKeyAndOrderFront:nil];
                        }
                        // Best-effort audio resume: never stall acknowledgment or spin-retry
                        // if the output device disappeared while suspended.
                        (void)alicehub_audio_set_suspended(false);
                        // Keep references so a repeated show request can recover focus as well.
                    }
                    // Publish only after the current AppKit transaction and WindowServer flush.
                    dispatch_async(dispatch_get_main_queue(), ^{
                        for (NSWindow *window in windows) [window flushWindow];
                        dispatch_async(pollQueue, ^{
                            @autoreleasepool {
                                if ([request writeToFile:ackPath atomically:YES encoding:NSUTF8StringEncoding error:nil]) {
                                    lastAcked = request;
                                }
                                // Always record the stat snapshot so a failed ack write cannot
                                // trigger an unbounded 50ms retry storm on the same request file.
                                lastIno = snapIno;
                                lastSize = snapSize;
                                lastMtime = snapMtime;
                                lastCtime = snapCtime;
                                hasLastStat = YES;
                            }
                            inFlight = NO;
                        });
                    });
                });
            }
        });
        dispatch_resume(timer);
    }
}
