#define SDL_MAIN_HANDLED
#include "ArchiveExtract.h"
#include "ArchiveBridge.h"
#include "SDL.h"
#include "SDL_system.h"
#include "xsystem4_main.h"
#include <zlib.h>
#include <stdbool.h>
bool savedata_export_pc_file(const char *src, const char *dst);
bool savedata_export_pc_file_with_ain(const char *src, const char *dst, const char *ain_path);
bool savedata_file_has_xsystem4_only_state(const char *src);
#include "../EnginePlatform.h"
#include "../../xsystem4/include/input.h"
#include "xsystem35_main.h"
int system3_main(int argc, char **argv);
const char *alicehub_s3_current_game(void);
char *alicehub_s3_live_state_json(void);
void alicehub_s3_set_game_locks(const char *game_id, int mask);
int alicehub_s3_get_game_locks(const char *game_id);
void alicehub_s3_apply_action(const char *action_spec);
void alicehub_s3_request_restart(void);
bool alicehub_s3_save_screenshot(const char *path);
#include "modifier_api.h"
