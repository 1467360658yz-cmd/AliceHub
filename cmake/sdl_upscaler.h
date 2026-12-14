#ifndef ALICEHUB_SDL_UPSCALER_H
#define ALICEHUB_SDL_UPSCALER_H

#include <SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

// Per-renderer resources shared by the two SDL2 engines. The native texture
// stays at game resolution for effects, screenshots and fallback draws.
typedef struct {
	SDL_Texture *output;
	SDL_Surface *converted;
	void *scratch;
	SDL_Rect dirty;
	int width, height;
	int mode;
	int strength;
	int deblur;
	int edge_threshold;
	int softness;
	int vibrance;
	int gamma_pct;
	int min_scale_pct;
	SDL_bool anti_ring;
	Uint8 gamma_lut[256];
} SdlUpscaler;

// Start with zeroed state. Reset after recreating the native texture, and
// pass NULL before destroying the renderer.
void sdl_upscaler_reset(SdlUpscaler *state, SDL_Texture *native);
void sdl_upscaler_dirty(SdlUpscaler *state, const SDL_Rect *area);

// The source is the game's RGB888 or indexed screen. If a 2x texture is
// returned, the optional source rectangle is converted to its coordinates.
SDL_Texture *sdl_upscaler_texture(SdlUpscaler *state, SDL_Renderer *renderer,
		SDL_Texture *native, SDL_Surface *source, SDL_Rect *src);

#ifdef __cplusplus
}
#endif

#endif
