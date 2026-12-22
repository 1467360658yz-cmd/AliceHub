// Session-local mailbox for the native UI. All VM changes use the engine's queued APIs.
#import <AppKit/AppKit.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(ALICEHUB_MODIFIER_SYSTEM4)
#include "../../xsystem4/include/modifier_api.h"
extern void input_set_gamepad_config_json(const char *json);
#elif defined(ALICEHUB_MODIFIER_SYSTEM3)
extern const char *alicehub_s3_current_game(void);
extern char *alicehub_s3_live_state_json(void);
extern void alicehub_s3_set_game_locks(const char *game_id, int mask);
extern int alicehub_s3_get_game_locks(const char *game_id);
extern void alicehub_s3_apply_action(const char *action_spec);
extern void alicehub_s3_request_restart(void);
extern bool alicehub_s3_save_screenshot(const char *path);
#else
#include "../../xsystem35/src/xsystem35_main.h"
#endif

// Native title-bar entry remains available while the game has keyboard focus.
@interface AliceHubModifierButton : NSObject
@property(nonatomic, copy) NSString *directory;
- (void)open:(id)sender;
@end
@implementation AliceHubModifierButton
- (void)open:(id)sender {
    [@"open" writeToFile:[self.directory stringByAppendingPathComponent:@"modifier-open"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
    pid_t pid = (pid_t)atoi(getenv("ALICEHUB_LAUNCHER_PID") ?: "0");
    if (pid > 0) [[NSRunningApplication runningApplicationWithProcessIdentifier:pid] activateWithOptions:NSApplicationActivateIgnoringOtherApps];
}
@end

static void installModifierButton(NSString *directory) {
    dispatch_async(dispatch_get_main_queue(), ^{
        static AliceHubModifierButton *target;
        static NSArray *uiObservers;
        target = [AliceHubModifierButton new]; target.directory = directory;
        NSHashTable<NSWindow *> *installed = [NSHashTable weakObjectsHashTable];
        void (^attachWindow)(NSWindow *) = ^(NSWindow *window) {
            if (!window || !(window.styleMask & NSWindowStyleMaskTitled) || [installed containsObject:window]) return;
            NSString *label = @(getenv("ALICEHUB_MODIFIER_LABEL") ?: "Modifier");
            NSButton *button = [NSButton buttonWithTitle:label target:target action:@selector(open:)];
            button.toolTip = [label stringByAppendingString:@" (⌘⇧M)"];
            button.frame = NSMakeRect(0, 0, 100, 24);
            NSTitlebarAccessoryViewController *accessory = [NSTitlebarAccessoryViewController new];
            accessory.view = button; accessory.layoutAttribute = NSLayoutAttributeRight;
            [window addTitlebarAccessoryViewController:accessory];
            [installed addObject:window];
        };
        void (^scanWindows)(void) = ^{
            for (NSWindow *window in NSApp.windows) {
                attachWindow(window);
            }
        };
        scanWindows();
        NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
        NSOperationQueue *mainQueue = [NSOperationQueue mainQueue];
        NSMutableArray *observers = [NSMutableArray array];
        for (NSNotificationName name in @[
            NSWindowDidBecomeKeyNotification,
            NSWindowDidBecomeMainNotification,
            NSWindowDidChangeOcclusionStateNotification,
            NSWindowDidDeminiaturizeNotification,
        ]) {
            [observers addObject:[center addObserverForName:name object:nil queue:mainQueue usingBlock:^(NSNotification *note) {
                if ([note.object isKindOfClass:NSWindow.class]) {
                    attachWindow((NSWindow *)note.object);
                } else {
                    scanWindows();
                }
            }]];
        }
        for (NSNotificationName name in @[
            NSApplicationDidFinishLaunchingNotification,
            NSApplicationDidUnhideNotification,
        ]) {
            [observers addObject:[center addObserverForName:name object:nil queue:mainQueue usingBlock:^(__unused NSNotification *note) {
                scanWindows();
            }]];
        }
        uiObservers = [observers copy];
        [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown handler:^NSEvent *(NSEvent *event) {
            NSEventModifierFlags flags = event.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagShift | NSEventModifierFlagControl | NSEventModifierFlagOption);
            if (flags == (NSEventModifierFlagCommand | NSEventModifierFlagShift) && [event.charactersIgnoringModifiers.lowercaseString isEqual:@"m"]) {
                [target open:nil]; return nil;
            }
            return event;
        }];
    });
}

static NSDictionary *snapshot(void) {
#if defined(ALICEHUB_MODIFIER_SYSTEM4)
    char *raw = modifier_api_get_live_state_json();
    NSString *game = @(modifier_api_current_game());
    NSString *engine = @"system4";
#elif defined(ALICEHUB_MODIFIER_SYSTEM3)
    char *raw = alicehub_s3_live_state_json();
    const char *cur = alicehub_s3_current_game();
    NSString *game = cur ? @(cur) : @"";
    NSString *engine = @"system3";
#else
    char *raw = xsystem35_modifier_live_state();
    const char *cur = xsystem35_modifier_current_game();
    NSString *game = cur ? @(cur) : @"";
    NSString *engine = @"system35";
#endif
    NSString *state = raw ? [NSString stringWithUTF8String:raw] : @"{}";
    free(raw);
    return @{@"engine":engine, @"game":game, @"state":state ?: @"{}"};
}

static NSDictionary *jsonReply(char *raw, NSString *fallback) {
    NSString *s = raw ? [NSString stringWithUTF8String:raw] : nil;
    free(raw);
    return @{@"json": (s && s.length > 0) ? s : fallback};
}

#if !defined(ALICEHUB_MODIFIER_SYSTEM4)
static NSDictionary *screenshotReply(bool ok, NSString *path) {
    NSDictionary *payload = ok
        ? @{@"ok": @YES, @"path": path ?: @""}
        : @{@"ok": @NO, @"error": @"capture_failed"};
    NSData *data = [NSJSONSerialization dataWithJSONObject:payload options:0 error:nil];
    NSString *json = data ? [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] : nil;
    return @{@"json": json ?: @"{\"ok\":false,\"error\":\"capture_failed\"}"};
}
#endif

static int optInt(NSDictionary *q, NSString *key, int fallback) {
    return [q[key] isKindOfClass:NSNumber.class] ? [q[key] intValue] : fallback;
}

static NSDictionary *handle(NSDictionary *q) {
    NSString *op = q[@"op"];
    // Reject malformed envelopes before calling typed C entry points.
    for (NSString *key in @[@"mask", @"game", @"font", @"scrollbar", @"letterSpacing", @"lineSpacing", @"overflowGuard", @"speed", @"enabled",
                            @"master", @"bgm", @"se", @"voice", @"muteMask", @"slot"]) {
        if (q[key] && ![q[key] isKindOfClass:NSNumber.class]) return @{@"error":@"Invalid number"};
    }
    if (q[@"gameID"] && ![q[@"gameID"] isKindOfClass:NSString.class]) return @{@"error":@"Invalid game ID"};
    if (([op isEqual:@"getGameLocks"] || [op isEqual:@"setGameLocks"]) && !q[@"gameID"]) return @{@"error":@"Missing game ID"};
    int mask = [q[@"mask"] intValue];
    id value = @YES;
    if ([op isEqual:@"state"]) return snapshot();
#if defined(ALICEHUB_MODIFIER_SYSTEM4)
    if ([op isEqual:@"getLocks"] || [op isEqual:@"setLocks"]) {
        int game = [q[@"game"] intValue];
        if (game < MODIFIER_LOCK_RANCE10 || game > MODIFIER_LOCK_RANCE09) return @{@"error":@"Invalid game"};
        if ([op isEqual:@"getLocks"]) value = @(modifier_api_get_lock_mask(game));
        else modifier_api_set_lock_mask(game, mask);
    }
    else if ([op isEqual:@"getGameLocks"]) value = @(modifier_api_get_game_lock_mask([q[@"gameID"] UTF8String]));
    else if ([op isEqual:@"setGameLocks"]) modifier_api_set_game_lock_mask([q[@"gameID"] UTF8String],mask);
    else if ([op isEqual:@"action"] && [q[@"action"] isKindOfClass:NSDictionary.class]) {
        NSData *data = [NSJSONSerialization dataWithJSONObject:q[@"action"] options:0 error:nil];
        NSString *json = data ? [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] : nil;
        if (!json) return @{@"error":@"Invalid action"};
        modifier_api_apply_live_action(json.UTF8String);
    } else if ([op isEqual:@"restart"]) modifier_api_restart_game();
    else if ([op isEqual:@"quit"]) modifier_api_quit_game();
    else if ([op isEqual:@"getControls"]) return @{@"speed":@(modifier_api_get_game_speed()), @"skip":@(modifier_api_get_ctrl_skip())};
    else if ([op isEqual:@"speed"]) modifier_api_set_game_speed([q[@"speed"] intValue]);
    else if ([op isEqual:@"skip"]) modifier_api_set_ctrl_skip([q[@"enabled"] boolValue]);
    else if ([op isEqual:@"scale"] || [op isEqual:@"fontAdjustments"]) {
        if (q[@"font"] || q[@"scrollbar"]) {
            int font = q[@"font"] ? [q[@"font"] intValue] : modifier_api_get_font_scale();
            int sb = q[@"scrollbar"] ? [q[@"scrollbar"] intValue] : modifier_api_get_scrollbar_scale();
            modifier_api_set_ui_scale(font, sb);
        }
        if (q[@"letterSpacing"]) modifier_api_set_letter_spacing([q[@"letterSpacing"] intValue]);
        if (q[@"lineSpacing"]) modifier_api_set_line_spacing([q[@"lineSpacing"] intValue]);
        if (q[@"overflowGuard"]) modifier_api_set_overflow_guard([q[@"overflowGuard"] boolValue]);
    }
    else if ([op isEqual:@"getFontAdjustments"]) {
        return @{
            @"font": @(modifier_api_get_font_scale()),
            @"scrollbar": @(modifier_api_get_scrollbar_scale()),
            @"letterSpacing": @(modifier_api_get_letter_spacing()),
            @"lineSpacing": @(modifier_api_get_line_spacing()),
            @"overflowGuard": @(modifier_api_get_overflow_guard()),
        };
    }
    else if ([op isEqual:@"reloadUpscaler"] || [op isEqual:@"setUpscaler"]) {
        id payloadObj = [q[@"config"] isKindOfClass:NSDictionary.class] ? q[@"config"]
            : ([q[@"mode"] isKindOfClass:NSString.class] ? q : nil);
        if (payloadObj) {
            NSData *data = [NSJSONSerialization dataWithJSONObject:payloadObj options:0 error:nil];
            NSString *json = data ? [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] : nil;
            if (!json) return @{@"error":@"Invalid upscaler config"};
            value = @(modifier_api_set_upscaler_json(json.UTF8String));
        } else {
            modifier_api_reload_upscaler();
        }
    }
    else if ([op isEqual:@"gamepad"] && [q[@"json"] isKindOfClass:NSString.class]) input_set_gamepad_config_json([q[@"json"] UTF8String]);
    else if ([op isEqual:@"getAudioMixer"]) return jsonReply(modifier_api_get_audio_mixer_json(), @"{\"supported\":false}");
    else if ([op isEqual:@"setAudioMixer"]) {
        modifier_api_set_audio_mixer(optInt(q, @"master", 100), optInt(q, @"bgm", 100),
            optInt(q, @"se", 100), optInt(q, @"voice", 100), (unsigned)optInt(q, @"muteMask", 0));
        NSMutableDictionary *d = [jsonReply(modifier_api_get_audio_mixer_json(), @"{\"supported\":true}") mutableCopy];
        d[@"value"] = @YES;
        return d;
    }
    else if ([op isEqual:@"quicksaveList"]) return jsonReply(modifier_api_quicksave_list_json(), @"{\"supported\":false,\"maxSlots\":0,\"slots\":[]}");
    else if ([op isEqual:@"quicksaveSave"]) return jsonReply(modifier_api_quicksave_save(optInt(q, @"slot", 0)), @"{\"ok\":false,\"error\":\"failed\"}");
    else if ([op isEqual:@"quicksaveLoad"]) return jsonReply(modifier_api_quicksave_load(optInt(q, @"slot", 0)), @"{\"ok\":false,\"error\":\"failed\"}");
    else if ([op isEqual:@"quicksaveDelete"]) return jsonReply(modifier_api_quicksave_delete(optInt(q, @"slot", 0)), @"{\"ok\":false,\"error\":\"failed\"}");
    else if ([op isEqual:@"screenshot"]) {
        if (![q[@"path"] isKindOfClass:NSString.class] || ![q[@"path"] length]) return @{@"error":@"Missing path"};
        return jsonReply(modifier_api_save_screenshot([q[@"path"] UTF8String]), @"{\"ok\":false,\"error\":\"failed\"}");
    }
    else return @{@"error":@"Unsupported operation"};
#elif defined(ALICEHUB_MODIFIER_SYSTEM3)
    if ([op isEqual:@"getGameLocks"]) {
        const char *gid = [q[@"gameID"] UTF8String];
        value = @((gid && gid[0]) ? alicehub_s3_get_game_locks(gid) : 0);
    } else if ([op isEqual:@"setGameLocks"]) {
        const char *gid = [q[@"gameID"] UTF8String];
        if (gid && gid[0]) alicehub_s3_set_game_locks(gid, mask);
        value = @((gid && gid[0]) ? alicehub_s3_get_game_locks(gid) : 0);
    } else if ([op isEqual:@"getLocks"]) {
        const char *gid = alicehub_s3_current_game();
        value = @((gid && gid[0]) ? alicehub_s3_get_game_locks(gid) : 0);
    } else if ([op isEqual:@"setLocks"]) {
        const char *gid = alicehub_s3_current_game();
        if (gid && gid[0]) alicehub_s3_set_game_locks(gid, mask);
        value = @((gid && gid[0]) ? alicehub_s3_get_game_locks(gid) : 0);
    } else if (([op isEqual:@"action35"] || [op isEqual:@"action3"]) && [q[@"action"] isKindOfClass:NSString.class]) {
        alicehub_s3_apply_action([q[@"action"] UTF8String]);
    } else if ([op isEqual:@"restart"]) {
        alicehub_s3_request_restart();
    } else if ([op isEqual:@"quit"]) {
        alicehub_s3_apply_action("sys3_quit_game");
    } else if ([op isEqual:@"screenshot"]) {
        if (![q[@"path"] isKindOfClass:NSString.class] || ![q[@"path"] length]) return @{@"error":@"Missing path"};
        return screenshotReply(alicehub_s3_save_screenshot([q[@"path"] UTF8String]), q[@"path"]);
    } else return @{@"error":@"Unsupported operation"};
#else
    if ([op isEqual:@"getLocks"]) value = @(xsystem35_modifier_get_locks());
    else if ([op isEqual:@"setLocks"]) xsystem35_modifier_set_locks(mask);
    else if ([op isEqual:@"action35"] && [q[@"action"] isKindOfClass:NSString.class]) xsystem35_modifier_apply_action([q[@"action"] UTF8String]);
    else if ([op isEqual:@"getAudioMixer"]) return jsonReply(xsystem35_get_audio_mixer_json(), @"{\"supported\":false}");
    else if ([op isEqual:@"setAudioMixer"]) {
        xsystem35_set_audio_mixer(optInt(q, @"master", 100), optInt(q, @"bgm", 100),
            optInt(q, @"se", 100), optInt(q, @"voice", 100), (unsigned)optInt(q, @"muteMask", 0));
        NSMutableDictionary *d = [jsonReply(xsystem35_get_audio_mixer_json(), @"{\"supported\":true}") mutableCopy];
        d[@"value"] = @YES;
        return d;
    }
    else if ([op isEqual:@"quicksaveList"]) return @{@"json":@"{\"supported\":false,\"maxSlots\":0,\"slots\":[]}"};
    else if ([op isEqual:@"quicksaveSave"] || [op isEqual:@"quicksaveLoad"] || [op isEqual:@"quicksaveDelete"])
        return @{@"json":@"{\"ok\":false,\"error\":\"unsupported\"}"};
    else if ([op isEqual:@"restart"]) { xsystem35_modifier_apply_action("sys35_restart_game"); }
    else if ([op isEqual:@"quit"]) { xsystem35_modifier_apply_action("sys35_quit_game"); }
    else if ([op isEqual:@"getControls"]) return @{@"speed":@(xsystem35_get_game_speed()), @"skip":@(xsystem35_get_ctrl_skip())};
    else if ([op isEqual:@"speed"]) xsystem35_set_game_speed([q[@"speed"] intValue]);
    else if ([op isEqual:@"skip"]) xsystem35_set_ctrl_skip([q[@"enabled"] boolValue]);
    else if ([op isEqual:@"scale"] || [op isEqual:@"fontAdjustments"]) {
        if (q[@"font"]) xsystem35_set_font_scale([q[@"font"] intValue]);
        if (q[@"letterSpacing"]) xsystem35_set_letter_spacing([q[@"letterSpacing"] intValue]);
        if (q[@"lineSpacing"]) xsystem35_set_line_spacing([q[@"lineSpacing"] intValue]);
        if (q[@"overflowGuard"]) xsystem35_set_overflow_guard([q[@"overflowGuard"] boolValue]);
    }
    else if ([op isEqual:@"getFontAdjustments"]) {
        return @{
            @"font": @(xsystem35_get_font_scale()),
            @"letterSpacing": @(xsystem35_get_letter_spacing()),
            @"lineSpacing": @(xsystem35_get_line_spacing()),
            @"overflowGuard": @(xsystem35_get_overflow_guard()),
        };
    }
    else if ([op isEqual:@"reloadUpscaler"] || [op isEqual:@"setUpscaler"]) {
        NSDictionary *cfgDict = [q[@"config"] isKindOfClass:NSDictionary.class] ? q[@"config"]
            : ([q[@"mode"] isKindOfClass:NSString.class] ? q : nil);
        if (cfgDict) {
            struct xsystem35_upscaler_config cfg;
            memset(&cfg, 0, sizeof(cfg));
            NSString *mode = [cfgDict[@"mode"] isKindOfClass:NSString.class] ? cfgDict[@"mode"] : @"default";
            snprintf(cfg.mode, sizeof(cfg.mode), "%s", mode.UTF8String ?: "default");
            if ([cfgDict[@"strength"] isKindOfClass:NSNumber.class]) { cfg.has_strength = true; cfg.strength = [cfgDict[@"strength"] intValue]; }
            if ([cfgDict[@"deblur"] isKindOfClass:NSNumber.class]) { cfg.has_deblur = true; cfg.deblur = [cfgDict[@"deblur"] intValue]; }
            if ([cfgDict[@"edgeThreshold"] isKindOfClass:NSNumber.class]) { cfg.has_edge_threshold = true; cfg.edge_threshold = [cfgDict[@"edgeThreshold"] intValue]; }
            if ([cfgDict[@"softness"] isKindOfClass:NSNumber.class]) { cfg.has_softness = true; cfg.softness = [cfgDict[@"softness"] intValue]; }
            if ([cfgDict[@"antiRing"] isKindOfClass:NSNumber.class]) { cfg.has_anti_ring = true; cfg.anti_ring = [cfgDict[@"antiRing"] boolValue] ? 1 : 0; }
            if ([cfgDict[@"vibrance"] isKindOfClass:NSNumber.class]) { cfg.has_vibrance = true; cfg.vibrance = [cfgDict[@"vibrance"] intValue]; }
            if ([cfgDict[@"gamma"] isKindOfClass:NSNumber.class]) { cfg.has_gamma = true; cfg.gamma_pct = [cfgDict[@"gamma"] intValue]; }
            if ([cfgDict[@"minScale"] isKindOfClass:NSNumber.class]) { cfg.has_min_scale = true; cfg.min_scale_pct = [cfgDict[@"minScale"] intValue]; }
            xsystem35_set_upscaler_config(&cfg);
        } else {
            xsystem35_reload_upscaler();
        }
    }
    else if ([op isEqual:@"gamepad"] && [q[@"json"] isKindOfClass:NSString.class]) xsystem35_set_gamepad_config_json([q[@"json"] UTF8String]);
    else if ([op isEqual:@"screenshot"]) {
        if (![q[@"path"] isKindOfClass:NSString.class] || ![q[@"path"] length]) return @{@"error":@"Missing path"};
        return screenshotReply(xsystem35_save_screenshot([q[@"path"] UTF8String]), q[@"path"]);
    }
    else return @{@"error":@"Unsupported operation"};
#endif
    return @{@"value":value};
}

__attribute__((constructor)) static void startModifier(void) {
    @autoreleasepool {
        const char *path = getenv("ALICEHUB_VISIBILITY_DIR");
        if (!path || !*path) path = getenv("ALICEHUB_RUNTIME_IPC_DIR");
        if (!path || !*path) return;
        NSString *directory = @(path);
        installModifierButton(directory);
#if defined(ALICEHUB_MODIFIER_SYSTEM4)
        if (getenv("ALICEHUB_GAME_SPEED")) modifier_api_set_game_speed(atoi(getenv("ALICEHUB_GAME_SPEED")));
#elif !defined(ALICEHUB_MODIFIER_SYSTEM3)
        if (getenv("ALICEHUB_GAME_SPEED")) xsystem35_set_game_speed(atoi(getenv("ALICEHUB_GAME_SPEED")));
#endif
        NSString *reqPath = [directory stringByAppendingPathComponent:@"modifier-request.json"];
        NSString *respPath = [directory stringByAppendingPathComponent:@"modifier-response.json"];
        char dirPathBuf[PATH_MAX];
        char reqPathBuf[PATH_MAX];
        if (![directory getFileSystemRepresentation:dirPathBuf maxLength:sizeof(dirPathBuf)]) return;
        if (![reqPath getFileSystemRepresentation:reqPathBuf maxLength:sizeof(reqPathBuf)]) return;
        NSString *reqPathCopy = [reqPath copy];
        NSString *respPathCopy = [respPath copy];
        NSData *dirPathBytes = [NSData dataWithBytes:dirPathBuf length:strlen(dirPathBuf) + 1];
        NSData *reqPathBytes = [NSData dataWithBytes:reqPathBuf length:strlen(reqPathBuf) + 1];

        // A serial worker remains responsive when the SDL main thread is busy drawing.
        // Drive IPC via kqueue VNODE events on the IPC directory and active request file,
        // keeping only a 2s safety fallback timer instead of 50Hz idle polling.
        dispatch_queue_t queue = dispatch_queue_create("AliceHub.Modifier", DISPATCH_QUEUE_SERIAL);
        static dispatch_source_t dirSource;
        static dispatch_source_t fileSource;
        static dispatch_source_t fallbackTimer;
        static dispatch_block_t checkRequest;

        __block NSString *last = nil;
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
                queue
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
                queue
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
            if (st.st_size <= 0 || st.st_size > 1024 * 1024)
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
                NSData *data = [NSData dataWithContentsOfFile:reqPathCopy];
                if (!data || data.length > 1024*1024) return;
                NSDictionary *q = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
                if (![q isKindOfClass:NSDictionary.class] || ![q[@"id"] isKindOfClass:NSString.class] || ![q[@"op"] isKindOfClass:NSString.class] || ![q[@"expires"] isKindOfClass:NSNumber.class]) return;
                NSString *reqID = q[@"id"];
                if ([reqID isEqual:last]) {
                    lastIno = st.st_ino;
                    lastSize = st.st_size;
                    lastMtime = st.st_mtimespec;
                    lastCtime = st.st_ctimespec;
                    hasLastStat = YES;
                    return;
                }
                NSDictionary *result = [q[@"expires"] doubleValue] < NSDate.date.timeIntervalSince1970 ? @{@"error":@"Request expired"} : handle(q);
                NSMutableDictionary *reply = [result mutableCopy]; reply[@"id"] = reqID;
                NSData *output = [NSJSONSerialization dataWithJSONObject:reply options:0 error:nil];
                if (output && [output writeToFile:respPathCopy atomically:YES]) {
                    last = reqID;
                    lastIno = st.st_ino;
                    lastSize = st.st_size;
                    lastMtime = st.st_mtimespec;
                    lastCtime = st.st_ctimespec;
                    hasLastStat = YES;
                }
            }
        };

        fallbackTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
        dispatch_source_set_timer(fallbackTimer, DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC, 500 * NSEC_PER_MSEC);
        dispatch_source_set_event_handler(fallbackTimer, ^{
            if (checkRequest) checkRequest();
        });
        dispatch_resume(fallbackTimer);
    }
}
