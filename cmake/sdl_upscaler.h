#ifndef ALICEHUB_SDL_UPSCALER_H
#define ALICEHUB_SDL_UPSCALER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#if defined(XSYSTEM35_SDL_VERSION) && XSYSTEM35_SDL_VERSION == 3
#include <SDL3/SDL.h>
#else
#include <SDL.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Per-renderer resources shared by the SDL2/SDL3 engines. The native texture
// stays at game resolution for effects, screenshots and fallback draws.
typedef struct {
	SDL_Texture *output;
	SDL_Surface *converted;
	void *scratch;
	size_t scratch_cap;
	void *pool;
	uint64_t *row_hashes;
	uint8_t *row_hash_valid;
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
	bool anti_ring;
	bool output_valid;
	bool pool_failed;
	bool has_saved_scale_mode;
	SDL_ScaleMode saved_scale_mode;
	Uint8 gamma_lut[256];
} SdlUpscaler;

// Start with zeroed state. Reset after recreating the native texture, and
// pass NULL before destroying the renderer.
void sdl_upscaler_reset(SdlUpscaler *state, SDL_Texture *native);
void sdl_upscaler_dirty(SdlUpscaler *state, const SDL_Rect *area);
bool sdl_upscaler_is_active(const SdlUpscaler *state);

// The source is the game's RGB888 or indexed screen. If a 2x texture is
// returned, the optional source rectangle is converted to its coordinates.
SDL_Texture *sdl_upscaler_texture(SdlUpscaler *state, SDL_Renderer *renderer,
		SDL_Texture *native, SDL_Surface *source, SDL_Rect *src);

#ifdef __cplusplus
}
#endif

#endif
