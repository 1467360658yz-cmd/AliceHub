#ifndef ALICEHUB_SYSTEM3_MODIFIER_H
#define ALICEHUB_SYSTEM3_MODIFIER_H

#include <string>

class NACT;

void system3_modifier_reset(NACT *nact);
void system3_modifier_tick(NACT *nact);

const char *system3_modifier_current_game();
std::string system3_modifier_get_live_state_json();
void system3_modifier_set_game_locks(const char *game_id, int mask);
int system3_modifier_get_game_locks(const char *game_id);
void system3_modifier_apply_action(const char *action_spec);
void system3_modifier_request_restart();
bool system3_modifier_save_screenshot(const char *path);

#endif // ALICEHUB_SYSTEM3_MODIFIER_H
