#import <AVFoundation/AVFoundation.h>
#import <UIKit/UIKit.h>
#include <SDL.h>
#include <SDL_syswm.h>
#include <stdatomic.h>
#include <stdbool.h>

extern void alicehub_system3_on_background(bool paused);
extern void alicehub_system3_retry_audio(void);

static _Atomic bool system3_session_active = false;
static __weak UIWindow *system3_window;
static id system3_inactive_observer;
static id system3_active_observer;
static id system3_audio_interrupt_observer;
static id system3_audio_route_observer;

static void system3_remove_observers(void)
{
    atomic_store(&system3_session_active, false);
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    if (system3_inactive_observer) {
        [nc removeObserver:system3_inactive_observer];
        system3_inactive_observer = nil;
    }
    if (system3_active_observer) {
        [nc removeObserver:system3_active_observer];
        system3_active_observer = nil;
    }
    if (system3_audio_interrupt_observer) {
        [nc removeObserver:system3_audio_interrupt_observer];
        system3_audio_interrupt_observer = nil;
    }
    if (system3_audio_route_observer) {
        [nc removeObserver:system3_audio_route_observer];
        system3_audio_route_observer = nil;
    }
    system3_window = nil;
}

SDL_Window *alicehub_system3_create_window(const char *title, int x, int y, int w, int h, Uint32 flags)
{
    return SDL_CreateWindow(title, x, y, w, h,
        flags | SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_ALLOW_HIGHDPI);
}

SDL_Renderer *alicehub_system3_create_renderer(SDL_Window *window, int index, Uint32 flags)
{
    SDL_Renderer *renderer = SDL_CreateRenderer(window, index, flags);
    SDL_SysWMinfo info = {0};
    SDL_VERSION(&info.version);
    if (!renderer || !SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_UIKIT)
        return renderer;

    system3_remove_observers();

    UIWindow *native = info.info.uikit.window;
    for (UIScene *scene in UIApplication.sharedApplication.connectedScenes) {
        if ([scene isKindOfClass:UIWindowScene.class] &&
            scene.activationState == UISceneActivationStateForegroundActive) {
            native.windowScene = (UIWindowScene *)scene;
            break;
        }
    }
    system3_window = native;
    native.windowLevel = UIWindowLevelNormal + 1;
    [native makeKeyAndVisible];
    if (@available(iOS 16.0, *)) {
        [native.rootViewController setNeedsUpdateOfSupportedInterfaceOrientations];
        UIWindowSceneGeometryPreferencesIOS *preferences = [[UIWindowSceneGeometryPreferencesIOS alloc]
            initWithInterfaceOrientations:UIInterfaceOrientationMaskLandscape];
        [native.windowScene requestGeometryUpdateWithPreferences:preferences errorHandler:nil];
    } else {
        [UIViewController attemptRotationToDeviceOrientation];
    }

    UIView *view = native.rootViewController.view;
    UIButton *quit = [UIButton buttonWithType:UIButtonTypeSystem];
    [quit setImage:[UIImage systemImageNamed:@"xmark.circle.fill"] forState:UIControlStateNormal];
    quit.tintColor = UIColor.whiteColor;
    quit.backgroundColor = [UIColor colorWithWhite:0 alpha:0.5];
    quit.layer.cornerRadius = 20;
    quit.accessibilityLabel = NSLocalizedString(@"Quit", nil);
    [quit addAction:[UIAction actionWithHandler:^(UIAction *action) {
        SDL_Event event = {.type = SDL_QUIT};
        SDL_PushEvent(&event);
    }] forControlEvents:UIControlEventTouchUpInside];
    quit.translatesAutoresizingMaskIntoConstraints = NO;
    [view addSubview:quit];
    [NSLayoutConstraint activateConstraints:@[
        [quit.topAnchor constraintEqualToAnchor:view.safeAreaLayoutGuide.topAnchor constant:6],
        [quit.trailingAnchor constraintEqualToAnchor:view.safeAreaLayoutGuide.trailingAnchor constant:-6],
        [quit.widthAnchor constraintEqualToConstant:40],
        [quit.heightAnchor constraintEqualToConstant:40],
    ]];

    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    atomic_store(&system3_session_active, true);
    system3_inactive_observer = [nc addObserverForName:UISceneWillDeactivateNotification
        object:native.windowScene queue:nil usingBlock:^(NSNotification *notification) {
            (void)notification;
            if (!atomic_load(&system3_session_active))
                return;
            alicehub_system3_on_background(true);
        }];
    system3_active_observer = [nc addObserverForName:UISceneDidActivateNotification
        object:native.windowScene queue:nil usingBlock:^(NSNotification *notification) {
            (void)notification;
            if (!atomic_load(&system3_session_active))
                return;
            UIWindow *win = system3_window;
            if (win) {
                if (@available(iOS 16.0, *)) {
                    [win.rootViewController setNeedsUpdateOfSupportedInterfaceOrientations];
                    if (win.bounds.size.width < win.bounds.size.height) {
                        UIWindowSceneGeometryPreferencesIOS *preferences = [[UIWindowSceneGeometryPreferencesIOS alloc]
                            initWithInterfaceOrientations:UIInterfaceOrientationMaskLandscape];
                        [win.windowScene requestGeometryUpdateWithPreferences:preferences errorHandler:nil];
                    }
                }
                [win setNeedsLayout];
                [win layoutIfNeeded];
                [win.rootViewController.view setNeedsLayout];
                [win.rootViewController.view layoutIfNeeded];
            }
            alicehub_system3_on_background(false);
        }];
    system3_audio_interrupt_observer = [nc addObserverForName:AVAudioSessionInterruptionNotification
        object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *notification) {
            if (!atomic_load(&system3_session_active))
                return;
            NSNumber *type = notification.userInfo[AVAudioSessionInterruptionTypeKey];
            if (type && type.unsignedIntegerValue == AVAudioSessionInterruptionTypeEnded) {
                alicehub_system3_retry_audio();
            }
        }];
    system3_audio_route_observer = [nc addObserverForName:AVAudioSessionRouteChangeNotification
        object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *notification) {
            (void)notification;
            if (!atomic_load(&system3_session_active))
                return;
            alicehub_system3_retry_audio();
        }];

    return renderer;
}

void alicehub_system3_destroy_renderer(SDL_Renderer *renderer)
{
    system3_remove_observers();
    if (renderer)
        SDL_DestroyRenderer(renderer);
}
