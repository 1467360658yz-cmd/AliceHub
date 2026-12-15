// C ABI bridge from System 1-3 C++ modifier API to desktop/mobile modifier hosts.
#if defined(_WIN32) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_MACOS) || defined(ALICEHUB_IOS)

#include <cstdlib>
#include <cstring>
#include <string>

#include "../system3/system3_modifier.h"

#if defined(__GNUC__) || defined(__clang__)
#define ALICEHUB_S3_EXPORT __attribute__((visibility("default")))
#else
#define ALICEHUB_S3_EXPORT
#endif

extern "C" {

ALICEHUB_S3_EXPORT const char *alicehub_s3_current_game(void)
{
	return system3_modifier_current_game();
}

ALICEHUB_S3_EXPORT char *alicehub_s3_live_state_json(void)
{
	std::string json = system3_modifier_get_live_state_json();
	char *copy = static_cast<char *>(std::malloc(json.size() + 1));
	if (!copy)
		return nullptr;
	std::memcpy(copy, json.c_str(), json.size() + 1);
	return copy;
}

ALICEHUB_S3_EXPORT void alicehub_s3_set_game_locks(const char *game_id, int mask)
{
	system3_modifier_set_game_locks(game_id, mask);
}

ALICEHUB_S3_EXPORT int alicehub_s3_get_game_locks(const char *game_id)
{
	return system3_modifier_get_game_locks(game_id);
}

ALICEHUB_S3_EXPORT void alicehub_s3_apply_action(const char *action_spec)
{
	system3_modifier_apply_action(action_spec);
}

ALICEHUB_S3_EXPORT void alicehub_s3_request_restart(void)
{
	system3_modifier_request_restart();
}

ALICEHUB_S3_EXPORT bool alicehub_s3_save_screenshot(const char *path)
{
	return system3_modifier_save_screenshot(path);
}

} // extern "C"

#endif /* _WIN32 || ALICEHUB_DESKTOP_POSIX */
