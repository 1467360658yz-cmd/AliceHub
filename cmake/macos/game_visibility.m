#import <AppKit/AppKit.h>
#include <fcntl.h>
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
        if (!path || !*path) path = getenv("ALICEHUB_RUNTIME_IPC_DIR");
        if (!path || !*path) return;
        NSString *directory = [NSString stringWithUTF8String:path];
        if (!directory) return;
        NSString *reqPath = [directory stringByAppendingPathComponent:@"request"];
        NSString *ackPath = [directory stringByAppendingPathComponent:@"ack"];
        char dirPathBuf[PATH_MAX];
        char reqPathBuf[PATH_MAX];
        if (![directory getFileSystemRepresentation:dirPathBuf maxLength:sizeof(dirPathBuf)]) return;
        if (![reqPath getFileSystemRepresentation:reqPathBuf maxLength:sizeof(reqPathBuf)]) return;
        NSData *dirPathBytes = [NSData dataWithBytes:dirPathBuf length:strlen(dirPathBuf) + 1];
        NSData *reqPathBytes = [NSData dataWithBytes:reqPathBuf length:strlen(reqPathBuf) + 1];

        // Watch IPC directory and request file via kqueue VNODE events on a background serial
        // queue so idle ticks never wake the main thread or poll at 20Hz. Keep only a 2s safety
        // fallback timer and AppKit visibility/key notifications to guarantee prompt delivery.
        dispatch_queue_t pollQueue = dispatch_queue_create("AliceHub.Visibility.Poll", DISPATCH_QUEUE_SERIAL);
        NSHashTable<NSWindow *> *windows = [NSHashTable weakObjectsHashTable];
        static dispatch_source_t dirSource;
        static dispatch_source_t fileSource;
        static dispatch_source_t fallbackTimer;
        static dispatch_block_t checkRequest;
        static NSArray *appObservers;

        __block NSString *lastAcked = nil;
        __block BOOL inFlight = NO;
        __block BOOL pendingRescan = NO;
        __block BOOL hasLastStat = NO;
        __block ino_t lastIno = 0;
        __block off_t lastSize = 0;
        __block struct timespec lastMtime = {0, 0};
        __block struct timespec lastCtime = {0, 0};
        __block ino_t watchedFileIno = 0;

        void (^attachFileWatcher)(ino_t) = ^(ino_t targetIno) {
            if (fileSource) {
                dispatch_source_cancel(fileSource);
                fileSource = nil;
                watchedFileIno = 0;
            }
            const char *reqCPath = (const char *)reqPathBytes.bytes;
            int reqFd = open(reqCPath, O_EVTONLY);
            if (reqFd < 0) return;
            dispatch_source_t fs = dispatch_source_create(
                DISPATCH_SOURCE_TYPE_VNODE,
                (uintptr_t)reqFd,
                DISPATCH_VNODE_WRITE | DISPATCH_VNODE_RENAME | DISPATCH_VNODE_EXTEND | DISPATCH_VNODE_DELETE | DISPATCH_VNODE_ATTRIB,
                pollQueue
            );
            if (!fs) {
                close(reqFd);
                return;
            }
            watchedFileIno = targetIno;
            fileSource = fs;
            dispatch_source_set_cancel_handler(fs, ^{ close(reqFd); });
            dispatch_source_set_event_handler(fs, ^{
                if (fileSource && watchedFileIno == targetIno) {
                    unsigned long flags = dispatch_source_get_data(fileSource);
                    if (flags & (DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME)) {
                        dispatch_source_cancel(fileSource);
                        fileSource = nil;
                        watchedFileIno = 0;
                    }
                }
                if (checkRequest) checkRequest();
            });
            dispatch_resume(fs);
        };

        void (^attachDirWatcher)(void) = ^{
            if (dirSource) return;
            const char *dirCPath = (const char *)dirPathBytes.bytes;
            int dirFd = open(dirCPath, O_EVTONLY);
            if (dirFd < 0) return;
            dispatch_source_t ds = dispatch_source_create(
                DISPATCH_SOURCE_TYPE_VNODE,
                (uintptr_t)dirFd,
                DISPATCH_VNODE_WRITE | DISPATCH_VNODE_RENAME | DISPATCH_VNODE_EXTEND,
                pollQueue
            );
            if (!ds) {
                close(dirFd);
                return;
            }
            dirSource = ds;
            dispatch_source_set_cancel_handler(ds, ^{ close(dirFd); });
            dispatch_source_set_event_handler(ds, ^{
                if (checkRequest) checkRequest();
            });
            dispatch_resume(ds);
        };

        checkRequest = ^{
            attachDirWatcher();
            if (inFlight) {
                pendingRescan = YES;
                return;
            }
            struct stat st;
            const char *reqCPath = (const char *)reqPathBytes.bytes;
            if (stat(reqCPath, &st) != 0 || !S_ISREG(st.st_mode))
                return;
            if (!fileSource || watchedFileIno != st.st_ino) {
                attachFileWatcher(st.st_ino);
                // Re-stat in case a non-atomic writer populated the file between stat and open.
                if (st.st_size == 0 && (stat(reqCPath, &st) != 0 || !S_ISREG(st.st_mode)))
                    return;
            }
            if (st.st_size <= 0 || st.st_size > 4096)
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
                                // trigger an unbounded retry storm on the same request file.
                                lastIno = snapIno;
                                lastSize = snapSize;
                                lastMtime = snapMtime;
                                lastCtime = snapCtime;
                                hasLastStat = YES;
                            }
                            inFlight = NO;
                            if (pendingRescan) {
                                pendingRescan = NO;
                                if (checkRequest) checkRequest();
                            }
                        });
                    });
                });
            }
        };

        fallbackTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, pollQueue);
        dispatch_source_set_timer(fallbackTimer, DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC, 500 * NSEC_PER_MSEC);
        dispatch_source_set_event_handler(fallbackTimer, ^{
            if (checkRequest) checkRequest();
        });
        dispatch_resume(fallbackTimer);

        dispatch_async(dispatch_get_main_queue(), ^{
            NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
            NSOperationQueue *mainQueue = [NSOperationQueue mainQueue];
            NSMutableArray *observers = [NSMutableArray array];
            for (NSNotificationName name in @[
                NSWindowDidBecomeKeyNotification,
                NSWindowDidMiniaturizeNotification,
                NSApplicationDidHideNotification,
                NSApplicationDidUnhideNotification,
            ]) {
                [observers addObject:[center addObserverForName:name object:nil queue:mainQueue usingBlock:^(__unused NSNotification *note) {
                    dispatch_async(pollQueue, ^{
                        if (checkRequest) checkRequest();
                    });
                }]];
            }
            appObservers = [observers copy];
        });
    }
}
