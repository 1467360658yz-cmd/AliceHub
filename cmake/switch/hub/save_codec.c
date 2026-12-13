#include "xsystem4.h"

const char *display_utf0(const char *path)
{
    return path;
}

#ifdef _WIN32
#include <stddef.h>
#include <stdlib.h>

/* PE/COFF linkers resolve undefined symbols in archive members before
 * --gc-sections discards unreferenced functions from xsystem4/src/savedata.c.
 * Hub only calls savedata_export_pc_file_with_ain(), so these VM symbols are
 * unreachable dead code that gets stripped after link resolution. */
struct config config;
struct ain *ain;
void *heap;
size_t heap_size;
bool game_escalayer_reboot;
bool game_haharanman;
bool game_haruka;
bool game_maman;
bool game_night_remaster;
bool game_pascha3;
bool game_rance01;

const char *display_sjis0(const char *sjis) { return sjis; }
const char *display_sjis1(const char *sjis) { return sjis; }
char *gamedir_path(const char *path) { (void)path; abort(); }
char *savedir_path(const char *path) { (void)path; abort(); }

#define HUB_WIN32_DEAD_STUB(name) void name(void) { abort(); }
HUB_WIN32_DEAD_STUB(_vm_error)
HUB_WIN32_DEAD_STUB(ain_type_slot_width)
HUB_WIN32_DEAD_STUB(alloc_array)
HUB_WIN32_DEAD_STUB(alloc_page)
HUB_WIN32_DEAD_STUB(alloc_struct)
HUB_WIN32_DEAD_STUB(array_type)
HUB_WIN32_DEAD_STUB(delegate_clear)
HUB_WIN32_DEAD_STUB(delete_page)
HUB_WIN32_DEAD_STUB(elem_value_fini)
HUB_WIN32_DEAD_STUB(exit_unref)
HUB_WIN32_DEAD_STUB(global_get)
HUB_WIN32_DEAD_STUB(global_set)
HUB_WIN32_DEAD_STUB(heap_alloc_page)
HUB_WIN32_DEAD_STUB(heap_alloc_slot)
HUB_WIN32_DEAD_STUB(heap_alloc_string)
HUB_WIN32_DEAD_STUB(heap_get_page)
HUB_WIN32_DEAD_STUB(heap_get_string)
HUB_WIN32_DEAD_STUB(heap_ref)
HUB_WIN32_DEAD_STUB(heap_set_page)
HUB_WIN32_DEAD_STUB(modifier_on_config_loaded)
HUB_WIN32_DEAD_STUB(modifier_on_globals_loaded)
HUB_WIN32_DEAD_STUB(page_index_valid)
HUB_WIN32_DEAD_STUB(string_index_valid)
HUB_WIN32_DEAD_STUB(v12_array_length)
HUB_WIN32_DEAD_STUB(v12_array_new)
HUB_WIN32_DEAD_STUB(variable_fini)
HUB_WIN32_DEAD_STUB(variable_full_type)
HUB_WIN32_DEAD_STUB(variable_init_typed)
HUB_WIN32_DEAD_STUB(variable_initval)
HUB_WIN32_DEAD_STUB(variable_initval_typed)
HUB_WIN32_DEAD_STUB(variable_set)
HUB_WIN32_DEAD_STUB(variable_type)
#undef HUB_WIN32_DEAD_STUB
#endif
