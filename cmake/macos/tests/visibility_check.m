#import <AppKit/AppKit.h>
#include <SDL.h>
int main(int argc,char **argv) { @autoreleasepool {
 SDL_Init(SDL_INIT_VIDEO); SDL_Window *w=SDL_CreateWindow("Visibility regression fixture",20,20,320,200,SDL_WINDOW_SHOWN);
 if(!w)return 2;
 for(int i=0;i<1000;i++){ SDL_PumpEvents();
  int visible=0; for(NSWindow *win in NSApp.windows)if(win.visible)visible++;
  NSString *state=[NSString stringWithFormat:@"%d",visible];
  [state writeToFile:[[@(getenv("ALICEHUB_VISIBILITY_DIR")) stringByAppendingPathComponent:@"state"] stringByStandardizingPath] atomically:YES encoding:NSUTF8StringEncoding error:nil];
  SDL_Delay(10);
 }
 SDL_DestroyWindow(w); SDL_Quit(); return 0;
}}
