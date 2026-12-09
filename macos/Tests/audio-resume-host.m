#import <AppKit/AppKit.h>
#include <SDL.h>
#include <stdatomic.h>
static atomic_ulong callbacks;
static void audio(void *unused, Uint8 *stream, int len) {
    SDL_memset(stream, 0, len); // Real output device, silent fixture.
    atomic_fetch_add(&callbacks, 1);
}
int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        if (SDL_Init(SDL_INIT_AUDIO) != 0) return 2;
        SDL_AudioSpec spec = {0}; spec.freq = 48000; spec.format = AUDIO_F32SYS;
        spec.channels = 2; spec.samples = 512; spec.callback = audio;
        SDL_AudioDeviceID device = SDL_OpenAudioDevice(NULL, 0, &spec, NULL, 0);
        if (!device) return 3;
        SDL_PauseAudioDevice(device, 0);
        NSString *directory = @(getenv("ALICEHUB_VISIBILITY_DIR"));
        [NSTimer scheduledTimerWithTimeInterval:.05 repeats:YES block:^(NSTimer *timer) {
            if ([[NSFileManager defaultManager] fileExistsAtPath:[directory stringByAppendingPathComponent:@"quit"]]) {
                SDL_CloseAudioDevice(device); SDL_Quit(); exit(0);
            }
            BOOL paused = [[NSFileManager defaultManager] fileExistsAtPath:[directory stringByAppendingPathComponent:@"user-paused"]];
            SDL_PauseAudioDevice(device, paused ? 1 : 0);
            NSString *value = [NSString stringWithFormat:@"%lu", atomic_load(&callbacks)];
            [value writeToFile:[directory stringByAppendingPathComponent:@"callbacks"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
        }];
        [NSApp run];
        SDL_CloseAudioDevice(device); SDL_Quit();
    }
}
