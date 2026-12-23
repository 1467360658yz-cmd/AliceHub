cmake_minimum_required(VERSION 3.18)
project(AliceHubSystem3 LANGUAGES C CXX)
option(ALICEHUB_OHOS "Build system3 shared library for HarmonyOS NEXT (OpenHarmony)" OFF)
option(ALICEHUB_VITA "Build system3 executable for PlayStation Vita (VitaSDK)" OFF)

if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

include(FetchContent)
FetchContent_Declare(system3_source
  URL https://codeload.github.com/kichikuou/system3-sdl2/tar.gz/ca0f09a19e149f1906e0dd423cf6e3eb4ff06efe
  URL_HASH SHA256=bd1944c7703ca7fe9086b0492186961e8449b97f4f1eb021cab42b3fbaf81626
  SOURCE_SUBDIR unused) # v1.8.0; build against AliceHub's SDL, not the standalone app
FetchContent_Declare(ymfm
  URL https://codeload.github.com/aaronsgiles/ymfm/tar.gz/10c72f79bea3e0ab66af32d4295519aa17e6ea0f
  URL_HASH SHA256=f361fe98f7d420e9f5cde8f78687f97215729bd53776e020013c2808ebc4e955
  SOURCE_SUBDIR unused)
FetchContent_Declare(sdl2_ttf
  URL https://github.com/libsdl-org/SDL_ttf/releases/download/release-2.24.0/SDL2_ttf-2.24.0.tar.gz
  URL_HASH SHA256=0b2bf1e7b6568adbdbc9bb924643f79d9dedafe061fa1ed687d1d9ac4e453bfd
  SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(system3_source ymfm sdl2_ttf)

if(EMSCRIPTEN)
  add_library(SDL2::SDL2 INTERFACE IMPORTED)
  set_target_properties(SDL2::SDL2 PROPERTIES
    INTERFACE_COMPILE_OPTIONS "-sUSE_SDL=2"
    INTERFACE_LINK_OPTIONS "-sUSE_SDL=2")
  add_library(Freetype::Freetype INTERFACE IMPORTED)
  set_target_properties(Freetype::Freetype PROPERTIES
    INTERFACE_COMPILE_OPTIONS "-sUSE_FREETYPE=1"
    INTERFACE_LINK_OPTIONS "-sUSE_FREETYPE=1")
  add_library(ZLIB::ZLIB INTERFACE IMPORTED)
  set_target_properties(ZLIB::ZLIB PROPERTIES
    INTERFACE_COMPILE_OPTIONS "-sUSE_ZLIB=1"
    INTERFACE_LINK_OPTIONS "-sUSE_ZLIB=1")
else()
  if(NOT TARGET SDL2::SDL2)
    if(ALICEHUB_VITA)
      find_package(PkgConfig REQUIRED)
      pkg_check_modules(VITA_SDL2 REQUIRED IMPORTED_TARGET sdl2)
      add_library(SDL2::SDL2 ALIAS PkgConfig::VITA_SDL2)
    else()
      find_package(SDL2 CONFIG REQUIRED)
    endif()
  endif()
  find_package(Freetype REQUIRED)
endif()

set(src "${system3_source_SOURCE_DIR}/src")
file(GLOB vm_sources "${src}/sys/*.cpp")
list(REMOVE_ITEM vm_sources
  "${src}/sys/mako_midi.cpp"
  "${src}/sys/mako_music.cpp"
  "${src}/sys/dri.cpp"
  "${src}/sys/game_id.cpp"
  "${src}/sys/scenario.cpp"
  "${src}/sys/msgskip.cpp"
  "${src}/sys/nact_sys1.cpp"
  "${src}/sys/nact_gakuenking.cpp"
  "${src}/sys/nact.cpp"
  "${src}/sys/nact_sys2.cpp"
  "${src}/sys/nact_sys3.cpp"
  "${src}/sys/ags.cpp"
  "${src}/sys/ags_cursor.cpp"
  "${src}/sys/ags_draw.cpp"
  "${src}/sys/ags_gl3.cpp"
  "${src}/sys/ags_gm3.cpp"
  "${src}/sys/ags_pms.cpp"
  "${src}/sys/ags_text.cpp"
  "${src}/sys/ags_vsp.cpp"
  "${src}/sys/ags_vsp2l.cpp"
  "${src}/sys/ags_window.cpp"
  "${src}/sys/nact_input.cpp")

function(alicehub_patch_replace var orig repl desc)
  set(_before "${${var}}")
  string(REPLACE "${orig}" "${repl}" _after "${_before}")
  if(_after STREQUAL _before)
    message(FATAL_ERROR "Could not apply System 3 patch: ${desc}")
  endif()
  set(${var} "${_after}" PARENT_SCOPE)
endfunction()

# --- Patch sys/game_id.cpp (register PC-9801 Ningyo -Tsutako- CRC32 + GDISK.DAT / AGAME.DAT auto-detection + game ID aliases) ---
set(orig_game_id_cpp "${src}/sys/game_id.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_game_id_cpp}")
file(READ "${orig_game_id_cpp}" patched_game_id_cpp)
alicehub_patch_replace(patched_game_id_cpp
  [=[#include <string.h>]=]
  [=[#include <string.h>
#ifndef _MSC_VER
#include <strings.h>
#endif]=]
  "GameId include <strings.h>")
alicehub_patch_replace(patched_game_id_cpp
  [=[#define CRC32_NINGYO		0xd491e7ab	// 人魚 -蘿子-]=]
  [=[#define CRC32_NINGYO		0xd491e7ab	// 人魚 -蘿子-
#define CRC32_NINGYO_PC98	0x00b218b3	// 人魚 -蘿子- (PC-9801)]=]
  "GameId CRC32_NINGYO_PC98 define")
alicehub_patch_replace(patched_game_id_cpp
  [=[	{GameId::NINGYO, "ningyo", 3, "人魚 -蘿子-", JAPANESE, CRC32_NINGYO},]=]
  [=[	{GameId::NINGYO, "ningyo", 3, "人魚 -蘿子-", JAPANESE, CRC32_NINGYO},
	{GameId::NINGYO, "ningyo_pc98", 3, "人魚 -蘿子-", JAPANESE, CRC32_NINGYO_PC98},]=]
  "GameId CRC32_NINGYO_PC98 table entry")
alicehub_patch_replace(patched_game_id_cpp
  [=[} // namespace

GameId::GameId(const Config& config)
	: game(UNKNOWN), name(nullptr), sys_ver(3), title(nullptr), language(JAPANESE), encoding("Shift_JIS")
{
	const CRCTable* entry = nullptr;
	if (!config.game_id.empty()) {
		for (const CRCTable* t = crc_table; t->id; t++) {
			if (t->id == config.game_id) {
				entry = t;
				break;
			}
		}
		if (!entry)
			sys_error("Unknown game ID: %s", config.game_id.c_str());
	} else {
		uint32_t crc32_a = calc_crc32("ADISK.DAT");
		uint32_t crc32_b = calc_crc32("BDISK.DAT");
		entry = lookup(crc32_a, crc32_b);
		if (crc32_a && !entry) {]=]
  [=[const CRCTable* find_entry_by_id(const char* id)
{
	if (!id || !*id)
		return nullptr;
	for (const CRCTable* t = crc_table; t->id; t++) {
		if (strcasecmp(t->id, id) == 0)
			return t;
	}
	return nullptr;
}

const CRCTable* detect_entry_by_crc(uint32_t* out_crc_a, uint32_t* out_crc_b)
{
	uint32_t crc32_a = calc_crc32("ADISK.DAT");
	uint32_t crc32_b = calc_crc32("BDISK.DAT");
	const CRCTable* entry = lookup(crc32_a, crc32_b);
	if (!crc32_a && !entry) {
		uint32_t gdisk_crc = calc_crc32("GDISK.DAT");
		if (gdisk_crc) {
			crc32_a = gdisk_crc;
			entry = lookup(crc32_a, 0);
		} else {
			uint32_t agame_crc = calc_crc32("AGAME.DAT");
			if (agame_crc) {
				crc32_a = agame_crc;
				entry = lookup(crc32_a, 0);
			}
		}
	}
	if (out_crc_a)
		*out_crc_a = crc32_a;
	if (out_crc_b)
		*out_crc_b = crc32_b;
	return entry;
}

bool file_exists_ci(const char* name)
{
	return FILEIO::open(name, FILEIO_READ_BINARY) != nullptr;
}

const CRCTable* resolve_game_id_alias(const Config& config)
{
	const char* id = config.game_id.c_str();

	static const struct {
		const char* alias;
		const char* target;
	} direct_aliases[] = {
		{"abunai_bunkasai", "bunkasai"},
		{"abunai_tengu", "tengu"},
		{"dr_stop", "drstop"},
		{"dpsall", "dps_all"},
		{"gakuenking", "gakuen_king"},
		{"gakuensenki", "gakuen"},
		{"gakuen_senki", "gakuen"},
		{"mugenhouyou", "mugen"},
		{"mugen_houyou", "mugen"},
		{"ningyo_tsutako", "ningyo"},
		{"only_you", "onlyyou"},
		{"otomesenki", "otome"},
		{"otome_senki", "otome"},
		{"toushin2sp", "toushin2_sp"},
		{"toushin2gd", "toushin2_gd"},
		{"toushinhint", "toushin_hint"},
		{"rance2hint", "rance2_hint"},
		{"rance3hint", "rance3_hint"},
		{"rance4opt", "rance4_opt"},
		{"dalkhint", "dalk_hint"},
		{"ayumihint", "ayumi_hint"},
		{"yakata1", "yakata"},
		{"yakata2_eng", "yakata2"},
		{"vampire", "little_vampire"},
		{"littlevampire", "little_vampire"},
		{"onlyyoudemo", "onlyyou_demo"},
		{"progomake", "prog_omake"},
		{"nisenaguri", "nise_naguri"},
		{"sdpsmaria", "sdps_maria"},
		{"sdps_maria_eng", "sdps_maria"},
		{"sdpstono", "sdps_tono"},
		{"sdpskaizoku", "sdps_kaizoku"},
		{"dpssgfahren", "dps_sg_fahren"},
		{"dpssgkatei", "dps_sg_katei"},
		{"dpssgnobunaga", "dps_sg_nobunaga"},
		{"dpssg2antique", "dps_sg2_antique"},
		{"dpssg2ikenai", "dps_sg2_ikenai"},
		{"dpssg2akai", "dps_sg2_akai"},
		{"dpssg3rabbit", "dps_sg3_rabbit"},
		{"dpssg3shinkon", "dps_sg3_shinkon"},
		{"dpssg3sotsugyou", "dps_sg3_sotsugyou"},
	};
	for (const auto& a : direct_aliases) {
		if (strcasecmp(id, a.alias) == 0)
			return find_entry_by_id(a.target);
	}

	// Umbrella aliases spanning CD/FD/Live/episode variants: prefer exact CRC match
	// within the variant family, then fall back to disk/config layout for modified disks.
	if (strcasecmp(id, "sdps") == 0 || strcasecmp(id, "superdps") == 0) {
		const CRCTable* detected = detect_entry_by_crc(nullptr, nullptr);
		if (detected && (detected->game == GameId::SDPS_MARIA || detected->game == GameId::SDPS_TONO || detected->game == GameId::SDPS_KAIZOKU))
			return detected;
		return find_entry_by_id("sdps_maria");
	}
	if (strcasecmp(id, "ayumi") == 0 || strcasecmp(id, "ayumichan") == 0 || strcasecmp(id, "ayumi_chan") == 0) {
		const CRCTable* detected = detect_entry_by_crc(nullptr, nullptr);
		if (detected && (detected->game == GameId::AYUMI_CD || detected->game == GameId::AYUMI_FD || detected->game == GameId::AYUMI_PROTO))
			return detected;
		return find_entry_by_id((file_exists_ci("ACG0.DAT") || file_exists_ci("ACG1.DAT") || !config.playlist.empty() || file_exists_ci("playlist.txt")) ? "ayumi_cd" : "ayumi_fd");
	}
	if (strcasecmp(id, "ayumilive") == 0 || strcasecmp(id, "ayumi_live") == 0) {
		const CRCTable* detected = detect_entry_by_crc(nullptr, nullptr);
		if (detected && (detected->game == GameId::AYUMI_LIVE_FULL || detected->game == GameId::AYUMI_LIVE_256))
			return detected;
		return find_entry_by_id("ayumi_live_full");
	}
	if (strcasecmp(id, "prostudentg") == 0 || strcasecmp(id, "prog") == 0 || strcasecmp(id, "prostudent_g") == 0) {
		const CRCTable* detected = detect_entry_by_crc(nullptr, nullptr);
		if (detected && (detected->game == GameId::PROG_CD || detected->game == GameId::PROG_FD))
			return detected;
		return find_entry_by_id((file_exists_ci("AG00.DAT") || !config.playlist.empty() || file_exists_ci("playlist.txt")) ? "prog_cd" : "prog_fd");
	}
	if (strcasecmp(id, "ambivalenz") == 0) {
		const CRCTable* detected = detect_entry_by_crc(nullptr, nullptr);
		if (detected && (detected->game == GameId::AMBIVALENZ_CD || detected->game == GameId::AMBIVALENZ_FD))
			return detected;
		return find_entry_by_id((file_exists_ci("AG00.DAT") || !config.playlist.empty() || file_exists_ci("playlist.txt")) ? "ambivalenz_cd" : "ambivalenz_fd");
	}
	if (strcasecmp(id, "funnybee") == 0) {
		const CRCTable* detected = detect_entry_by_crc(nullptr, nullptr);
		if (detected && (detected->game == GameId::FUNNYBEE_CD || detected->game == GameId::FUNNYBEE_FD))
			return detected;
		return find_entry_by_id((file_exists_ci("AG00.DAT") || !config.playlist.empty() || file_exists_ci("playlist.txt")) ? "funnybee_cd" : "funnybee_fd");
	}
	if (strcasecmp(id, "yakata3") == 0) {
		const CRCTable* detected = detect_entry_by_crc(nullptr, nullptr);
		if (detected && (detected->game == GameId::YAKATA3_CD || detected->game == GameId::YAKATA3_FD))
			return detected;
		return find_entry_by_id((file_exists_ci("AG00.DAT") || !config.playlist.empty() || file_exists_ci("playlist.txt")) ? "yakata3_cd" : "yakata3_fd");
	}
	return nullptr;
}

} // namespace

GameId::GameId(const Config& config)
	: game(UNKNOWN), name(nullptr), sys_ver(3), title(nullptr), language(JAPANESE), encoding("Shift_JIS")
{
	const CRCTable* entry = nullptr;
	if (!config.game_id.empty()) {
		entry = find_entry_by_id(config.game_id.c_str());
		if (!entry)
			entry = resolve_game_id_alias(config);
		if (!entry)
			sys_error("Unknown game ID: %s", config.game_id.c_str());
	} else {
		uint32_t crc32_a = 0;
		uint32_t crc32_b = 0;
		entry = detect_entry_by_crc(&crc32_a, &crc32_b);
		if (crc32_a && !entry) {]=]
  "game_id.cpp GDISK.DAT/AGAME.DAT auto-detection and game ID alias resolution")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/game_id.cpp" CONTENT "${patched_game_id_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/game_id.cpp")

# --- Patch fm/makofm.h, fm/makofm.cpp, and copy fm/mako_ymfm.{h,cpp} so #include "makofm.h" picks patched header ---
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/fm")
set(orig_makofm_h "${src}/fm/makofm.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_makofm_h}")
file(READ "${orig_makofm_h}" patched_makofm_h)
alicehub_patch_replace(patched_makofm_h
  [=[	uint16_t GetWord(int offset) const {
		return data[offset] | data[offset + 1] << 8;
	}]=]
  [=[	uint16_t GetWord(size_t offset) const {
		if (offset >= data.size() || data.size() - offset < 2)
			return 0;
		return data[offset] | data[offset + 1] << 8;
	}]=]
  "MakoFM::GetWord bounds check")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/fm/makofm.h" CONTENT "#include <stddef.h>\n${patched_makofm_h}" @ONLY)

set(_ymfm_h_src "${src}/fm/mako_ymfm.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ymfm_h_src}")
file(READ "${_ymfm_h_src}" _ymfm_h_content)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/fm/mako_ymfm.h" CONTENT "${_ymfm_h_content}" @ONLY)

set(orig_mako_ymfm_cpp "${src}/fm/mako_ymfm.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_mako_ymfm_cpp}")
file(READ "${orig_mako_ymfm_cpp}" patched_mako_ymfm_cpp)
alicehub_patch_replace(patched_mako_ymfm_cpp
  [=[void MakoYmfm::Generate(int16_t* buf, int samples) {
	const emulated_time output_step = 0x100000000ull / sample_rate;
	const emulated_time opna_step   = 0x100000000ull / opna.sample_rate(OPNA_CLOCK);

	for (int i = 0; i < samples * 2; i += 2) {
		ymfm::ym2608::output_data opna_output;
		// generate at the appropriate sample rate
		assert(opna_pos <= output_pos);
		while (opna_pos <= output_pos) {
			if (!queue.empty()) {
				auto w = queue.front();
				opna.write(w.port, w.addr);
				opna.write(w.port + 1, w.val);
				queue.pop();
			}
			opna.generate(&opna_output);
			opna_pos += opna_step;
		}
		buf[i] = mixSample(opna_output.data[0], opna_output.data[2]);
		buf[i+1] = mixSample(opna_output.data[1], opna_output.data[2]);
		output_pos += output_step;
	}
}]=]
  [=[void MakoYmfm::Generate(int16_t* buf, int samples) {
	const emulated_time output_step = 0x100000000ull / sample_rate;
	const emulated_time opna_step   = 0x100000000ull / opna.sample_rate(OPNA_CLOCK);
	ymfm::ym2608::output_data batch[64];

	int i = 0;
	while (i < samples) {
		if (!queue.empty()) {
			ymfm::ym2608::output_data opna_output;
			assert(opna_pos <= output_pos);
			while (opna_pos <= output_pos) {
				if (!queue.empty()) {
					auto w = queue.front();
					opna.write(w.port, w.addr);
					opna.write(w.port + 1, w.val);
					queue.pop();
				}
				opna.generate(&opna_output);
				opna_pos += opna_step;
			}
			buf[i * 2] = mixSample(opna_output.data[0], opna_output.data[2]);
			buf[i * 2 + 1] = mixSample(opna_output.data[1], opna_output.data[2]);
			output_pos += output_step;
			i++;
			continue;
		}
		assert(opna_pos <= output_pos);
		int out_count = 0;
		int opna_count = 0;
		uint8_t sample_idx[64];
		emulated_time sim_out = output_pos;
		emulated_time sim_opna = opna_pos;
		while (i + out_count < samples && out_count < 64) {
			int needed = 0;
			emulated_time next_opna = sim_opna;
			while (next_opna <= sim_out) {
				next_opna += opna_step;
				needed++;
			}
			if (needed == 0 || opna_count + needed > 64)
				break;
			sim_opna = next_opna;
			opna_count += needed;
			sample_idx[out_count] = static_cast<uint8_t>(opna_count - 1);
			sim_out += output_step;
			out_count++;
		}
		if (out_count > 0) {
			opna.generate(batch, opna_count);
			opna_pos += static_cast<emulated_time>(opna_count) * opna_step;
			for (int k = 0; k < out_count; k++) {
				const auto& o = batch[sample_idx[k]];
				buf[(i + k) * 2] = mixSample(o.data[0], o.data[2]);
				buf[(i + k) * 2 + 1] = mixSample(o.data[1], o.data[2]);
			}
			output_pos = sim_out;
			i += out_count;
		} else {
			ymfm::ym2608::output_data opna_output = {};
			while (opna_pos <= output_pos) {
				opna.generate(&opna_output);
				opna_pos += opna_step;
			}
			buf[i * 2] = mixSample(opna_output.data[0], opna_output.data[2]);
			buf[i * 2 + 1] = mixSample(opna_output.data[1], opna_output.data[2]);
			output_pos += output_step;
			i++;
		}
	}
}]=]
  "MakoYmfm::Generate batch opna.generate calls when register queue is empty")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/fm/mako_ymfm.cpp" CONTENT "${patched_mako_ymfm_cpp}" @ONLY)

set(orig_makofm_cpp "${src}/fm/makofm.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_makofm_cpp}")
file(READ "${orig_makofm_cpp}" patched_makofm_cpp)
alicehub_patch_replace(patched_makofm_cpp
  [=[MakoFM::MakoFM(std::vector<uint8_t> data) :
	data(std::move(data)),
	tone_offset(GetWord(0)),
	ver(GetWord(2)) {
	memset(work, 0, sizeof(work));
	for (int ch = 0; ch < MAKO_MAXCH; ch++) {
		work[ch].Q = 7;
		work[ch].default_length = 64;
		work[ch].octave = 4;
		work[ch].octave_temp = 4;
		work[ch].vol = 120;
		work[ch].panpot = 0x40;
	}
}]=]
  [=[MakoFM::MakoFM(std::vector<uint8_t> data) :
	data(std::move(data)),
	tone_offset(GetWord(0)),
	ver(GetWord(2)) {
	memset(work, 0, sizeof(work));
	bool valid_header = this->data.size() >= static_cast<size_t>(4 + MAKO_MAXCH * 4) && !(tone_offset == 0 && ver == 0);
	for (int ch = 0; ch < MAKO_MAXCH; ch++) {
		work[ch].Q = 7;
		work[ch].default_length = 64;
		work[ch].octave = 4;
		work[ch].octave_temp = 4;
		work[ch].vol = 120;
		work[ch].panpot = 0x40;
		if (!valid_header) {
			work[ch].part_enable = PART_DISABLED;
			part_looped |= 1 << ch;
		}
	}
}]=]
  "MakoFM header validation in ctor")

alicehub_patch_replace(patched_makofm_cpp
  [=[void MakoFM::InitChannel(int ch) {
	work[ch].part_offset = GetWord(4 + ch * 4);
	if (!work[ch].part_offset) {
		work[ch].part_enable = PART_DISABLED;
		part_looped |= 1 << ch;
		return;
	}
	uint16_t block0_offset = GetWord(work[ch].part_offset);
	if (block0_offset >= 0xff00) {
		work[ch].part_enable = PART_DISABLED;
		part_looped |= 1 << ch;
		return;
	}
	work[ch].jump_ptr = work[ch].part_offset + 2;
	work[ch].seq_ptr = block0_offset;
}]=]
  [=[void MakoFM::InitChannel(int ch) {
	if (work[ch].part_enable == PART_DISABLED ||
	    data.size() < static_cast<size_t>(4 + MAKO_MAXCH * 4) ||
	    (tone_offset == 0 && ver == 0)) {
		work[ch].part_enable = PART_DISABLED;
		part_looped |= 1 << ch;
		return;
	}
	work[ch].part_offset = GetWord(4 + ch * 4);
	if (!work[ch].part_offset || static_cast<size_t>(work[ch].part_offset) + 2 > data.size()) {
		work[ch].part_enable = PART_DISABLED;
		part_looped |= 1 << ch;
		return;
	}
	uint16_t block0_offset = GetWord(work[ch].part_offset);
	if (block0_offset >= 0xff00 || block0_offset >= data.size()) {
		work[ch].part_enable = PART_DISABLED;
		part_looped |= 1 << ch;
		return;
	}
	work[ch].jump_ptr = work[ch].part_offset + 2;
	work[ch].seq_ptr = block0_offset;
}]=]
  "MakoFM::InitChannel bounds check")

alicehub_patch_replace(patched_makofm_cpp
  [=[void MakoFM::ExecSequence(int ch, bool execcmd) {
	if (execcmd)
		goto execcmd;

	if (work[ch].part_enable != 1)
		return;
	if (work[ch].length_counter > 1) {
		work[ch].length_counter--;
		return;
	}
	if (!work[ch].rest)
		goto note1;

 execcmd:
	cmdFF = 0;
	work[ch].seq_ptr = ExecCmd(ch, &data[work[ch].seq_ptr]) - data.data();
	if (cmdFF) {
		uint16_t block_addr = GetWord(work[ch].jump_ptr);
		work[ch].jump_ptr += 2;
		if (block_addr >> 8 == 0xff) {
			part_looped |= 1 << ch;
			if (work[ch].part_enable == PART_DISABLED)
				return;
			if (work[ch].part_enable == 0) {
				work[ch].part_enable = 0xff;
				cmdFF = 0;
				return;
			}
			work[ch].jump_ptr = work[ch].part_offset + (block_addr & 0xff) * 2;
			block_addr = GetWord(work[ch].jump_ptr);
			work[ch].jump_ptr += 2;
		}
		work[ch].seq_ptr = block_addr;
		cmdFF = 0;
		goto execcmd;
	}]=]
  [=[void MakoFM::ExecSequence(int ch, bool execcmd) {
	if (work[ch].part_enable == PART_DISABLED || work[ch].seq_ptr >= data.size()) {
		work[ch].part_enable = PART_DISABLED;
		part_looped |= 1 << ch;
		return;
	}
	int steps = 0;
	if (execcmd)
		goto execcmd;

	if (work[ch].part_enable != 1)
		return;
	if (work[ch].length_counter > 1) {
		work[ch].length_counter--;
		return;
	}
	if (!work[ch].rest)
		goto note1;

 execcmd:
	if (work[ch].part_enable == PART_DISABLED || work[ch].seq_ptr >= data.size() || ++steps > 1024) {
		work[ch].part_enable = PART_DISABLED;
		part_looped |= 1 << ch;
		return;
	}
	cmdFF = 0;
	{
		const uint8_t* next_code = ExecCmd(ch, &data[work[ch].seq_ptr]);
		if (work[ch].part_enable == PART_DISABLED)
			return;
		if (next_code < data.data() || next_code > data.data() + data.size()) {
			work[ch].part_enable = PART_DISABLED;
			part_looped |= 1 << ch;
			return;
		}
		work[ch].seq_ptr = static_cast<uint16_t>(next_code - data.data());
	}
	if (cmdFF) {
		if (static_cast<size_t>(work[ch].jump_ptr) + 2 > data.size()) {
			work[ch].part_enable = PART_DISABLED;
			part_looped |= 1 << ch;
			return;
		}
		uint16_t block_addr = GetWord(work[ch].jump_ptr);
		work[ch].jump_ptr += 2;
		if (block_addr >> 8 == 0xff) {
			part_looped |= 1 << ch;
			if (work[ch].part_enable == PART_DISABLED)
				return;
			if (work[ch].part_enable == 0) {
				work[ch].part_enable = 0xff;
				cmdFF = 0;
				return;
			}
			size_t next_jump = static_cast<size_t>(work[ch].part_offset) + (block_addr & 0xff) * 2;
			if (next_jump + 2 > data.size()) {
				work[ch].part_enable = PART_DISABLED;
				part_looped |= 1 << ch;
				return;
			}
			work[ch].jump_ptr = static_cast<uint16_t>(next_jump);
			block_addr = GetWord(work[ch].jump_ptr);
			work[ch].jump_ptr += 2;
		}
		if (block_addr >= data.size()) {
			work[ch].part_enable = PART_DISABLED;
			part_looped |= 1 << ch;
			return;
		}
		work[ch].seq_ptr = block_addr;
		cmdFF = 0;
		goto execcmd;
	}]=]
  "MakoFM::ExecSequence bounds & disable guards")

alicehub_patch_replace(patched_makofm_cpp
  [=[const uint8_t* MakoFM::ExecCmd(int ch, const uint8_t* code) {
	bool cont = true;
	while (cont) {
		if (*code < 0xe0)
			return ExecNote(ch, code);
		cont = false;
		uint8_t a = *code++;
		switch (a) {
		case 0xec:	// Part end
			work[ch].part_enable = PART_DISABLED;
			part_looped |= 1 << ch;
			break;

		case 0xff:	// Jump
			cmdFF = 0xff;
			break;

		case 0xeb:	// Pan
			work[ch].panpot = *code++;
			ExecPan(ch);
			cont = true;
			break;

		case 0xee:  // Octave++
			work[ch].octave++;
			cont = true;
			break;

		case 0xef:  // Octave--
			work[ch].octave--;
			cont = true;
			break;

		case 0xf0:  // Octave
			work[ch].octave = *code++;
			cont = true;
			break;

		case 0xf1:  // Temporary octave
			work[ch].octave_temp = *code++;
			cont = true;
			break;

		case 0xf2:  // Q (1-8)
			work[ch].flags &= ~ALT_Q_FORMAT;
			work[ch].Q = *code++ + 1;
			cont = true;
			break;

		case 0xea:  // Q (alt)
			work[ch].flags |= ALT_Q_FORMAT;
			work[ch].Q = *code++;
			cont = true;
			break;

		case 0xe9:  // Tie
			work[ch].flags |= SKIP_KEYOFF;
			cont = true;
			break;

		case 0xe7:  // Frq LFO
			work[ch].flfo_params.delay   = code[0] | code[1] << 8;
			work[ch].flfo_params.counter = code[2] | code[3] << 8;
			work[ch].flfo_params.value   = code[4] | code[5] << 8;
			work[ch].flfo_params.max     = code[6] | code[7] << 8;
			code += 8;
			work[ch].flags |= SW_FRQLFO_ENABLED;
			work[ch].flags &= ~FRQLFO_DIRECTION;
			SetFLFO(ch, false);
			cont = true;
			break;

		case 0xe6:  // Vol LFO (PSG)
			work[ch].vlfo_params.delay   = code[0] | code[1] << 8;
			work[ch].vlfo_params.counter = code[2] | code[3] << 8;
			work[ch].vlfo_params.value   = code[4] | code[5] << 8;
			work[ch].vlfo_params.max     = code[6] | code[7] << 8;
			code += 8;
			work[ch].fm_delay = work[ch].vlfo_params.delay;
			work[ch].sw_lfo_val = 0;
			work[ch].flags |= SW_VOLLFO_ENABLED;
			work[ch].flags &= ~VOLLFO_DIRECTION;
			SetVLFO(ch, false);
			cont = true;
			break;

		case 0xf3:  // Default length
			{
				uint8_t a = *code++;
				if (a < 0x80)
					work[ch].default_length = a;
				else
					work[ch].default_length = (a - 0x80) << 8 | *code++;
			}
			cont = true;
			break;

		case 0xe5:  // LFO flags
			work[ch].flags &= ~0x70;
			work[ch].flags |= (*code++ & 7) << 4;
			cont = true;
			break;

		case 0xe8:  // Vol LFO (FM)
			work[ch].vlfo_params.delay   = code[0] | code[1] << 8;
			work[ch].vlfo_params.counter = code[2] | code[3] << 8;
			work[ch].vlfo_params.value   = code[4] | code[5] << 8;
			work[ch].vlfo_params.max     = code[6] | code[7] << 8;
			work[ch].fm_delay            = code[8] | code[9] << 8;
			code += 10;
			work[ch].flags |= SW_VOLLFO_ENABLED;
			cont = true;
			break;

		case 0xf4:  // Tempo
			tempo = *code++;
			cont = true;
			break;

		case 0xf5:  // FM tone set
			work[ch].tone_num = *code++;
			SetFMTone(ch, &data[tone_offset + TONE_DATA_SIZE * work[ch].tone_num]);
			ExecHWLFO(ch);
			cont = true;
			break;

		case 0xf7:  // Temp octave--
			work[ch].octave_temp = work[ch].octave - 1;
			work[ch].use_temp_octave = 1;
			cont = true;
			break;

		case 0xf8:  // Temp octave++
			work[ch].octave_temp = work[ch].octave + 1;
			work[ch].use_temp_octave = 1;
			cont = true;
			break;

		case 0xf9:  // Absolute vol
			work[ch].vol = work[ch].tl4_vol = std::min(*code++, static_cast<uint8_t>(127));
			SetVol(ch);
			cont = true;
			break;

		case 0xe1:  // Relative vol
			work[ch].vol = work[ch].tl4_vol =
				std::min(static_cast<uint8_t>(work[ch].vol + *code++),
						 static_cast<uint8_t>(127));
			SetVol(ch);
			cont = true;
			break;

		case 0xe4:  // HW_LFO
			hwlfo = *code++ | 8;
			work[ch].pms_param = *code++;
			work[ch].ams_param = *code++;
			work[ch].flags |= USE_HW_LFO;
			ExecHWLFO(ch);
			cont = true;
			break;

		case 0xfc:  // Detune
			work[ch].detune = *(const int8_t*)code++;
			cont = true;
			break;

		case 0xfe:
			code += 3;
			cont = true;
			break;

		case 0xf6:
			code += 2;
			cont = true;
			break;

		case 0xfa:
		case 0xfd:
			code++;
			cont = true;
			break;

		case 0xe0:
			current_mark = *code++;
			cont = true;
			break;

		default:
			WARNING("MakoFM: unknown command 0x%02x", a);
			work[ch].part_enable = PART_DISABLED;
			part_looped |= 1 << ch;
			break;
		}
	}
	return code;
}

const uint8_t* MakoFM::ExecNote(int ch, const uint8_t* code) {
	uint8_t note = *code++;
	if (note < 13) {
		work[ch].note = note;
		work[ch].length = *code++;
	} else if (note < 26) {
		work[ch].note = note - 13;
		work[ch].length = code[0] | code[1] << 8;
		code += 2;
	} else if (0x80 <= note && note < 0x80 + 13) {
		work[ch].note = note - 0x80;
		work[ch].length = work[ch].default_length;
	} else {
		WARNING("MakoFM: unknown command: 0x%02x", note);
		work[ch].part_enable = PART_DISABLED;
		part_looped |= 1 << ch;
		return code;
	}

	if (!work[ch].use_temp_octave)
		work[ch].octave_temp = work[ch].octave;
	work[ch].use_temp_octave = 0;

	uint16_t freq = 0;
	if (work[ch].note) {
		if (IsFMchannel(ch))
			freq = FMFreqTable[work[ch].note - 1] | work[ch].octave_temp << 11;
		else
			freq = PSGFreqTable[work[ch].note - 1] >> work[ch].octave_temp;
	}]=]
  [=[const uint8_t* MakoFM::ExecCmd(int ch, const uint8_t* code) {
	const uint8_t* const end = data.data() + data.size();
	auto need = [&](size_t n) -> bool {
		if (code < data.data() || code > end || static_cast<size_t>(end - code) < n) {
			work[ch].part_enable = PART_DISABLED;
			part_looped |= 1 << ch;
			return false;
		}
		return true;
	};

	bool cont = true;
	while (cont) {
		if (!need(1))
			break;
		if (*code < 0xe0)
			return ExecNote(ch, code);
		cont = false;
		uint8_t a = *code++;
		switch (a) {
		case 0xec:	// Part end
			work[ch].part_enable = PART_DISABLED;
			part_looped |= 1 << ch;
			break;

		case 0xff:	// Jump
			cmdFF = 0xff;
			break;

		case 0xeb:	// Pan
			if (!need(1)) break;
			work[ch].panpot = *code++;
			ExecPan(ch);
			cont = true;
			break;

		case 0xee:  // Octave++
			work[ch].octave++;
			cont = true;
			break;

		case 0xef:  // Octave--
			work[ch].octave--;
			cont = true;
			break;

		case 0xf0:  // Octave
			if (!need(1)) break;
			work[ch].octave = *code++;
			cont = true;
			break;

		case 0xf1:  // Temporary octave
			if (!need(1)) break;
			work[ch].octave_temp = *code++;
			cont = true;
			break;

		case 0xf2:  // Q (1-8)
			if (!need(1)) break;
			work[ch].flags &= ~ALT_Q_FORMAT;
			work[ch].Q = (*code++ & 7) + 1;
			cont = true;
			break;

		case 0xea:  // Q (alt)
			if (!need(1)) break;
			work[ch].flags |= ALT_Q_FORMAT;
			work[ch].Q = *code++;
			cont = true;
			break;

		case 0xe9:  // Tie
			work[ch].flags |= SKIP_KEYOFF;
			cont = true;
			break;

		case 0xe7:  // Frq LFO
			if (!need(8)) break;
			work[ch].flfo_params.delay   = code[0] | code[1] << 8;
			work[ch].flfo_params.counter = code[2] | code[3] << 8;
			work[ch].flfo_params.value   = code[4] | code[5] << 8;
			work[ch].flfo_params.max     = code[6] | code[7] << 8;
			code += 8;
			work[ch].flags |= SW_FRQLFO_ENABLED;
			work[ch].flags &= ~FRQLFO_DIRECTION;
			SetFLFO(ch, false);
			cont = true;
			break;

		case 0xe6:  // Vol LFO (PSG)
			if (!need(8)) break;
			work[ch].vlfo_params.delay   = code[0] | code[1] << 8;
			work[ch].vlfo_params.counter = code[2] | code[3] << 8;
			work[ch].vlfo_params.value   = code[4] | code[5] << 8;
			work[ch].vlfo_params.max     = code[6] | code[7] << 8;
			code += 8;
			work[ch].fm_delay = work[ch].vlfo_params.delay;
			work[ch].sw_lfo_val = 0;
			work[ch].flags |= SW_VOLLFO_ENABLED;
			work[ch].flags &= ~VOLLFO_DIRECTION;
			SetVLFO(ch, false);
			cont = true;
			break;

		case 0xf3:  // Default length
			{
				if (!need(1)) break;
				uint8_t len_b = *code++;
				if (len_b < 0x80)
					work[ch].default_length = len_b;
				else {
					if (!need(1)) break;
					work[ch].default_length = (len_b - 0x80) << 8 | *code++;
				}
			}
			cont = true;
			break;

		case 0xe5:  // LFO flags
			if (!need(1)) break;
			work[ch].flags &= ~0x70;
			work[ch].flags |= (*code++ & 7) << 4;
			cont = true;
			break;

		case 0xe8:  // Vol LFO (FM)
			if (!need(10)) break;
			work[ch].vlfo_params.delay   = code[0] | code[1] << 8;
			work[ch].vlfo_params.counter = code[2] | code[3] << 8;
			work[ch].vlfo_params.value   = code[4] | code[5] << 8;
			work[ch].vlfo_params.max     = code[6] | code[7] << 8;
			work[ch].fm_delay            = code[8] | code[9] << 8;
			code += 10;
			work[ch].flags |= SW_VOLLFO_ENABLED;
			cont = true;
			break;

		case 0xf4:  // Tempo
			if (!need(1)) break;
			{
				uint8_t t = *code++;
				tempo = t ? t : 120;
			}
			cont = true;
			break;

		case 0xf5:  // FM tone set
			if (!need(1)) break;
			work[ch].tone_num = *code++;
			{
				size_t tone_pos = static_cast<size_t>(tone_offset) + static_cast<size_t>(TONE_DATA_SIZE) * work[ch].tone_num;
				if (tone_pos + TONE_DATA_SIZE > data.size()) {
					work[ch].part_enable = PART_DISABLED;
					part_looped |= 1 << ch;
					break;
				}
				SetFMTone(ch, &data[tone_pos]);
			}
			ExecHWLFO(ch);
			cont = true;
			break;

		case 0xf7:  // Temp octave--
			work[ch].octave_temp = work[ch].octave - 1;
			work[ch].use_temp_octave = 1;
			cont = true;
			break;

		case 0xf8:  // Temp octave++
			work[ch].octave_temp = work[ch].octave + 1;
			work[ch].use_temp_octave = 1;
			cont = true;
			break;

		case 0xf9:  // Absolute vol
			if (!need(1)) break;
			work[ch].vol = work[ch].tl4_vol = std::min(*code++, static_cast<uint8_t>(127));
			SetVol(ch);
			cont = true;
			break;

		case 0xe1:  // Relative vol
			if (!need(1)) break;
			{
				int v = work[ch].vol + static_cast<int8_t>(*code++);
				work[ch].vol = work[ch].tl4_vol = static_cast<uint8_t>(std::clamp(v, 0, 127));
			}
			SetVol(ch);
			cont = true;
			break;

		case 0xe4:  // HW_LFO
			if (!need(3)) break;
			hwlfo = *code++ | 8;
			work[ch].pms_param = *code++;
			work[ch].ams_param = *code++;
			work[ch].flags |= USE_HW_LFO;
			ExecHWLFO(ch);
			cont = true;
			break;

		case 0xfc:  // Detune
			if (!need(1)) break;
			work[ch].detune = *(const int8_t*)code++;
			cont = true;
			break;

		case 0xfe:
			if (!need(3)) break;
			code += 3;
			cont = true;
			break;

		case 0xf6:
			if (!need(2)) break;
			code += 2;
			cont = true;
			break;

		case 0xfa:
		case 0xfd:
			if (!need(1)) break;
			code++;
			cont = true;
			break;

		case 0xe0:
			if (!need(1)) break;
			current_mark = *code++;
			cont = true;
			break;

		default:
			WARNING("MakoFM: unknown command 0x%02x", a);
			work[ch].part_enable = PART_DISABLED;
			part_looped |= 1 << ch;
			break;
		}
	}
	return code;
}

const uint8_t* MakoFM::ExecNote(int ch, const uint8_t* code) {
	const uint8_t* const end = data.data() + data.size();
	if (code < data.data() || code >= end) {
		work[ch].part_enable = PART_DISABLED;
		part_looped |= 1 << ch;
		return code;
	}
	uint8_t note = *code++;
	if (note < 13) {
		if (code >= end) {
			work[ch].part_enable = PART_DISABLED;
			part_looped |= 1 << ch;
			return code;
		}
		work[ch].note = note;
		work[ch].length = *code++;
	} else if (note < 26) {
		if (static_cast<size_t>(end - code) < 2) {
			work[ch].part_enable = PART_DISABLED;
			part_looped |= 1 << ch;
			return code;
		}
		work[ch].note = note - 13;
		work[ch].length = code[0] | code[1] << 8;
		code += 2;
	} else if (0x80 <= note && note < 0x80 + 13) {
		work[ch].note = note - 0x80;
		work[ch].length = work[ch].default_length;
	} else {
		WARNING("MakoFM: unknown command: 0x%02x", note);
		work[ch].part_enable = PART_DISABLED;
		part_looped |= 1 << ch;
		return code;
	}

	if (!work[ch].use_temp_octave)
		work[ch].octave_temp = work[ch].octave;
	work[ch].use_temp_octave = 0;

	uint16_t freq = 0;
	if (work[ch].note) {
		if (IsFMchannel(ch))
			freq = FMFreqTable[work[ch].note - 1] | ((work[ch].octave_temp & 7) << 11);
		else
			freq = PSGFreqTable[work[ch].note - 1] >> (work[ch].octave_temp & 7);
	}]=]
  "MakoFM::ExecCmd and ExecNote bounds checks")
alicehub_patch_replace(patched_makofm_cpp
  [=[	work[ch].sw_lfo_val = work[ch].vlfo_params.value;  // bug (should be +=)?
	if (work[ch].vlfo_params.value & 0x8000) {
		if (work[ch].vlfo_params.max >= work[ch].sw_lfo_val) {
			work[ch].sw_lfo_val = work[ch].vlfo_params.max;
			SetVLFO(ch, true);  // negate add_value, max
			work[ch].flags |= VOLLFO_DIRECTION;
		}
	} else {
		if (work[ch].vlfo_params.max >= work[ch].sw_lfo_val) {
			work[ch].sw_lfo_val = work[ch].vlfo_params.max;
			SetVLFO(ch, true);  // negate add_value, max
			work[ch].flags |= VOLLFO_DIRECTION;
		}
	}]=]
  [=[	work[ch].sw_lfo_val += work[ch].vlfo_params.value;
	if (work[ch].vlfo_params.value & 0x8000) {
		if (static_cast<int16_t>(work[ch].vlfo_params.max) >= static_cast<int16_t>(work[ch].sw_lfo_val)) {
			work[ch].sw_lfo_val = work[ch].vlfo_params.max;
			SetVLFO(ch, true);  // negate add_value, max
			work[ch].flags &= ~VOLLFO_DIRECTION;
		}
	} else {
		if (static_cast<int16_t>(work[ch].sw_lfo_val) >= static_cast<int16_t>(work[ch].vlfo_params.max)) {
			work[ch].sw_lfo_val = work[ch].vlfo_params.max;
			SetVLFO(ch, true);  // negate add_value, max
			work[ch].flags |= VOLLFO_DIRECTION;
		}
	}]=]
  "MakoFM::ExecVLFO accumulate sw_lfo_val with signed bounds and direction flag")
alicehub_patch_replace(patched_makofm_cpp
  [=[		if (work[ch].vlfo_counter--) {
			work[ch].vlfo_val = work[ch].vlfo_params.value;	// value2
			work[ch].vlfo_mode = 4;	// to mode2
		}]=]
  [=[		if (work[ch].vlfo_counter-- == 0) {
			work[ch].vlfo_val = work[ch].vlfo_params.value;	// value2
			work[ch].vlfo_mode = 4;	// to mode2
		}]=]
  "MakoFM::ExecVLFOp decrement counter until zero before mode2")
alicehub_patch_replace(patched_makofm_cpp
  [=[void MakoFM::ExecHWLFO(int ch) {
	if ((work[ch].flags & USE_HW_LFO) == 0)
		return;
	assert(!"not implemented");
}]=]
  [=[void MakoFM::ExecHWLFO(int ch) {
	if ((work[ch].flags & USE_HW_LFO) == 0)
		return;
	WriteFM(0, 0x22, hwlfo);
}]=]
  "MakoFM::ExecHWLFO write OPNA HW LFO register 0x22 instead of assert")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/fm/makofm.cpp" CONTENT "${patched_makofm_cpp}" @ONLY)

if(NOT EMSCRIPTEN)
# --- Patch generic/mako.cpp ---
set(orig_mako_cpp "${src}/generic/mako.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_mako_cpp}")
file(READ "${orig_mako_cpp}" patched_mako_cpp)
alicehub_patch_replace(patched_mako_cpp
  [=[#include <memory>]=]
  [=[#include <atomic>
#include <stdlib.h>
#include <memory>]=]
  "MAKO include <atomic>")
alicehub_patch_replace(patched_mako_cpp
  [=[void mix_pcm(Uint8* out, int len)
{
	while (SDL_AudioStreamAvailable(pcm_stream) < len && !pcm_input_finished) {
		if (pcm_loops == 0) {
			SDL_AudioStreamFlush(pcm_stream);
			pcm_input_finished = true;
			break;
		}
		SDL_AudioStreamPut(pcm_stream, pcm_src.data(), static_cast<int>(pcm_src.size()));
		if (pcm_loops > 0)
			pcm_loops--;
	}]=]
  [=[bool g_audio_paused = false;
std::atomic<bool> g_fm_active{false};
std::atomic<bool> g_music_active{false};
std::atomic<bool> g_music_playing{false};
std::atomic<bool> g_pcm_playing{false};
std::atomic<int> g_fm_mark{0};
std::atomic<int> g_fm_loop{0};

void mix_pcm(Uint8* out, int len)
{
	while (SDL_AudioStreamAvailable(pcm_stream) < len && !pcm_input_finished) {
		if (pcm_loops == 0 || pcm_src.empty()) {
			SDL_AudioStreamFlush(pcm_stream);
			pcm_input_finished = true;
			break;
		}
		if (SDL_AudioStreamPut(pcm_stream, pcm_src.data(), static_cast<int>(pcm_src.size())) < 0) {
			pcm_input_finished = true;
			break;
		}
		if (pcm_loops > 0)
			pcm_loops--;
	}]=]
  "MAKO mix_pcm empty/error infinite loop guard and lock-free status atomics")
alicehub_patch_replace(patched_mako_cpp
  [=[void audio_callback(void*, Uint8* stream, int len)
{
	SDL_memset(stream, 0, len);
	if (fm) {
		int frames = len / 4;
		int16_t* tmp = SDL_stack_alloc(int16_t, frames * 2);
		fm->Process(tmp, frames);
		SDL_MixAudioFormat(stream, reinterpret_cast<Uint8*>(tmp), AUDIO_S16SYS, len, SDL_MIX_MAXVOLUME);
		SDL_stack_free(tmp);
	}
	if (music)
		music->mix(stream, len);
	if (pcm_stream)
		mix_pcm(stream, len);
}]=]
  [=[void audio_callback(void*, Uint8* stream, int len)
{
	if (fm) {
		fm->Process(reinterpret_cast<int16_t*>(stream), len / 4);
		int mark = 0, loop = 0;
		fm->get_mark(&mark, &loop);
		g_fm_mark.store(mark, std::memory_order_relaxed);
		g_fm_loop.store(loop, std::memory_order_relaxed);
	} else {
		SDL_memset(stream, 0, len);
	}
	if (music) {
		music->mix(stream, len);
		g_music_playing.store(music->is_playing(), std::memory_order_relaxed);
	}
	if (pcm_stream) {
		mix_pcm(stream, len);
		g_pcm_playing.store(!pcm_input_finished || SDL_AudioStreamAvailable(pcm_stream) > 0, std::memory_order_relaxed);
	} else {
		g_pcm_playing.store(false, std::memory_order_relaxed);
	}
}]=]
  "MAKO audio_callback direct FM render and lock-free atomic status updates")
alicehub_patch_replace(patched_mako_cpp
  [=[	for (int i = 1; i <= 99; i++)
		cd_track[i] = 0;]=]
  [=[	for (int i = 0; i <= 99; i++)
		cd_track[i] = 0;]=]
  "MAKO::MAKO zero-initialize cd_track[0]")
alicehub_patch_replace(patched_mako_cpp
  [=[	want.samples = 4096;]=]
  [=[	want.samples = 2048;]=]
  "MAKO lower audio callback buffer to reduce lock stalls")
alicehub_patch_replace(patched_mako_cpp
  [=[	if (!g_device) {
		WARNING("SDL_OpenAudioDevice failed: %s", SDL_GetError());
		use_fm = false;
	} else {
		SDL_PauseAudioDevice(g_device, 0);
	}

	midi = std::make_unique<MAKOMidi>(config.midi_device);
	if (!midi->is_available())
		use_fm = true;]=]
  [=[	if (!g_device) {
		WARNING("SDL_OpenAudioDevice failed: %s", SDL_GetError());
	} else {
		SDL_PauseAudioDevice(g_device, 0);
	}

	midi = std::make_unique<MAKOMidi>(config.midi_device);
	if (!midi->is_available())
		use_fm = true;]=]
  "MAKO::MAKO keep use_fm enabled across audio reopen")
alicehub_patch_replace(patched_mako_cpp
  [=[void MAKO::play_music(int page)
{
	if (current_music == page)
		return;

	stop_music();

	size_t track = page < 100 ? cd_track[page] : 0;
	if (track && is_cd_available()) {]=]
  [=[void MAKO::play_music(int page)
{
	if (page <= 0) {
		stop_music();
		return;
	}
	if (current_music == page)
		return;

	stop_music();

	size_t track = (page >= 0 && page < 100) ? cd_track[page] : 0;
	if (track && is_cd_available()) {
		if (!g_device)
			return;]=]
  "MAKO::play_music reject page<=0 and guard CD-DA !g_device")
alicehub_patch_replace(patched_mako_cpp
  [=[	if (g_device)
		SDL_CloseAudioDevice(g_device);
	SDL_QuitSubSystem(SDL_INIT_AUDIO);]=]
  [=[	if (g_device) {
		SDL_CloseAudioDevice(g_device);
		g_device = 0;
	}
	fm.reset();
	music.reset();
	if (pcm_stream) {
		SDL_FreeAudioStream(pcm_stream);
		pcm_stream = nullptr;
	}
	pcm_src.clear();
	pcm_loops = 0;
	pcm_input_finished = false;
	g_audio_paused = false;
	g_fm_active.store(false, std::memory_order_release);
	g_music_active.store(false, std::memory_order_release);
	g_music_playing.store(false, std::memory_order_relaxed);
	g_pcm_playing.store(false, std::memory_order_release);
	g_fm_mark.store(0, std::memory_order_relaxed);
	g_fm_loop.store(0, std::memory_order_relaxed);
#ifndef __EMSCRIPTEN__
	for (const char* p : playlist)
		free(const_cast<char*>(p));
	playlist.clear();
#endif
	SDL_QuitSubSystem(SDL_INIT_AUDIO);]=]
  "MAKO::~MAKO reset g_device and free playlist")
alicehub_patch_replace(patched_mako_cpp
  [=[	} else if (use_fm) {
		std::vector<uint8_t> data = amus.load(page);
		if (data.empty())
			return;
		auto f = std::make_unique<MakoYmfm>(SAMPLE_RATE, std::move(data));]=]
  [=[	} else if (use_fm) {
		if (!g_device)
			return;
		std::vector<uint8_t> data = amus.load(page);
		if (data.size() < 4 + 9 * 4 ||
		    (data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 0))
			return;
		auto f = std::make_unique<MakoYmfm>(SAMPLE_RATE, std::move(data));]=]
  "MAKO::play_music non-MAKO data validation")
alicehub_patch_replace(patched_mako_cpp
  [=[		SDL_LockAudioDevice(g_device);
		music = std::move(m);
		SDL_UnlockAudioDevice(g_device);]=]
  [=[		SDL_LockAudioDevice(g_device);
		music = std::move(m);
		g_music_playing.store(music->is_playing(), std::memory_order_relaxed);
		g_music_active.store(true, std::memory_order_release);
		SDL_UnlockAudioDevice(g_device);]=]
  "MAKO::play_music mirror music active atomic")
alicehub_patch_replace(patched_mako_cpp
  [=[		SDL_LockAudioDevice(g_device);
		fm = std::move(f);
		SDL_UnlockAudioDevice(g_device);]=]
  [=[		SDL_LockAudioDevice(g_device);
		fm = std::move(f);
		int mark = 0, loop = 0;
		fm->get_mark(&mark, &loop);
		g_fm_mark.store(mark, std::memory_order_relaxed);
		g_fm_loop.store(loop, std::memory_order_relaxed);
		g_fm_active.store(true, std::memory_order_release);
		SDL_UnlockAudioDevice(g_device);]=]
  "MAKO::play_music mirror fm active atomic")
alicehub_patch_replace(patched_mako_cpp
  [=[		SDL_LockAudioDevice(g_device);
		std::unique_ptr<MakoMusic> old_music = std::move(music);
		std::unique_ptr<MakoYmfm> old_fm = std::move(fm);
		SDL_UnlockAudioDevice(g_device);]=]
  [=[		SDL_LockAudioDevice(g_device);
		std::unique_ptr<MakoMusic> old_music = std::move(music);
		std::unique_ptr<MakoYmfm> old_fm = std::move(fm);
		g_music_active.store(false, std::memory_order_release);
		g_music_playing.store(false, std::memory_order_relaxed);
		g_fm_active.store(false, std::memory_order_release);
		g_fm_mark.store(0, std::memory_order_relaxed);
		g_fm_loop.store(0, std::memory_order_relaxed);
		SDL_UnlockAudioDevice(g_device);]=]
  "MAKO::stop_music clear status atomics")
alicehub_patch_replace(patched_mako_cpp
  [=[bool MAKO::check_music()
{
	SDL_LockAudioDevice(g_device);
	if (fm) {
		int mark, loop;
		fm->get_mark(&mark, &loop);
		SDL_UnlockAudioDevice(g_device);
		return !loop;
	}
	if (music) {
		bool playing = music->is_playing();
		SDL_UnlockAudioDevice(g_device);
		return playing;
	}
	SDL_UnlockAudioDevice(g_device);
	return midi->is_playing();
}]=]
  [=[bool MAKO::check_music()
{
	if (g_fm_active.load(std::memory_order_acquire))
		return !g_fm_loop.load(std::memory_order_relaxed);
	if (g_music_active.load(std::memory_order_acquire))
		return g_music_playing.load(std::memory_order_relaxed);
	return midi->is_playing();
}]=]
  "MAKO::check_music lock-free atomic poll")
alicehub_patch_replace(patched_mako_cpp
  [=[void MAKO::get_mark(int* mark, int* loop)
{
	SDL_LockAudioDevice(g_device);
	if (fm) {
		fm->get_mark(mark, loop);
		SDL_UnlockAudioDevice(g_device);
		return;
	}
	SDL_UnlockAudioDevice(g_device);
	midi->get_mark(mark, loop);
}]=]
  [=[void MAKO::get_mark(int* mark, int* loop)
{
	if (g_fm_active.load(std::memory_order_acquire)) {
		*mark = g_fm_mark.load(std::memory_order_relaxed);
		*loop = g_fm_loop.load(std::memory_order_relaxed);
		return;
	}
	midi->get_mark(mark, loop);
}]=]
  "MAKO::get_mark lock-free atomic poll")
alicehub_patch_replace(patched_mako_cpp
  [=[	SDL_LockAudioDevice(g_device);
	pcm_stream = stream;
	pcm_src = std::move(src);
	pcm_loops = loops ? loops : -1;
	pcm_input_finished = false;
	SDL_UnlockAudioDevice(g_device);]=]
  [=[	SDL_LockAudioDevice(g_device);
	pcm_stream = stream;
	pcm_src = std::move(src);
	pcm_loops = loops ? loops : -1;
	pcm_input_finished = false;
	g_pcm_playing.store(true, std::memory_order_release);
	SDL_UnlockAudioDevice(g_device);]=]
  "MAKO::play_pcm set pcm_playing atomic")
alicehub_patch_replace(patched_mako_cpp
  [=[	SDL_LockAudioDevice(g_device);
	SDL_AudioStream* old = pcm_stream;
	pcm_stream = nullptr;
	pcm_src.clear();
	pcm_input_finished = false;
	SDL_UnlockAudioDevice(g_device);]=]
  [=[	SDL_LockAudioDevice(g_device);
	SDL_AudioStream* old = pcm_stream;
	pcm_stream = nullptr;
	pcm_src.clear();
	pcm_input_finished = false;
	g_pcm_playing.store(false, std::memory_order_release);
	SDL_UnlockAudioDevice(g_device);]=]
  "MAKO::stop_pcm clear pcm_playing atomic")
alicehub_patch_replace(patched_mako_cpp
  [=[bool MAKO::check_pcm()
{
	// 再生中でtrue
	SDL_LockAudioDevice(g_device);
	bool playing = pcm_stream &&
		(!pcm_input_finished || SDL_AudioStreamAvailable(pcm_stream) > 0);
	SDL_UnlockAudioDevice(g_device);
	return playing;
}]=]
  [=[bool MAKO::check_pcm()
{
	return g_pcm_playing.load(std::memory_order_acquire);
}]=]
  "MAKO::check_pcm lock-free atomic poll")
alicehub_patch_replace(patched_mako_cpp
  [=[void MAKO::play_pcm(int page, int loops)
{
	stop_pcm();]=]
  [=[static void system3_open_audio_device()
{
	if (g_device)
		return;
	SDL_AudioSpec want;
	SDL_zero(want);
	want.freq = SAMPLE_RATE;
	want.format = AUDIO_S16SYS;
	want.channels = 2;
	want.samples = 2048;
	want.callback = &audio_callback;
	g_device = SDL_OpenAudioDevice(nullptr, 0, &want, &g_device_spec, 0);
	if (g_device)
		SDL_PauseAudioDevice(g_device, g_audio_paused ? 1 : 0);
}

void system3_set_audio_paused(bool paused)
{
	g_audio_paused = paused;
	if (g_device)
		SDL_PauseAudioDevice(g_device, paused ? 1 : 0);
}

void system3_handle_audio_device_removed(uint32_t dev)
{
	if (g_device && dev == static_cast<uint32_t>(g_device)) {
		SDL_CloseAudioDevice(g_device);
		g_device = 0;
		if (!g_audio_paused)
			system3_open_audio_device();
	}
}

void system3_retry_audio_device()
{
	if (!g_device && SDL_WasInit(SDL_INIT_AUDIO))
		system3_open_audio_device();
}

void MAKO::play_pcm(int page, int loops)
{
	stop_pcm();
	if (!g_device)
		return;]=]
  "MAKO system3_set_audio_paused and play_pcm !g_device guard")
alicehub_patch_replace(patched_mako_cpp
  [=[		// AMSE形式 (乙女戦記)
		data = amse.load(page);
		if (data.empty())
			return;
		uint32_t amse_size = SDL_SwapLE32(*reinterpret_cast<uint32_t*>(&data[8]));
		// 4-bit PCM -> 8-bit PCM, mono, 8000Hz
		for (uint32_t i = 12; i < amse_size; i++) {
			src.push_back(data[i] & 0xf0);
			src.push_back((data[i] & 0x0f) << 4);
		}
		stream = SDL_NewAudioStream(AUDIO_U8, 1, 8000,
								   g_device_spec.format, g_device_spec.channels, g_device_spec.freq);
	}
	if (!stream) {
		WARNING("SDL_NewAudioStream failed: %s", SDL_GetError());
		return;
	}]=]
  [=[		// AMSE形式 (乙女戦記)
		data = amse.load(page);
		if (data.size() < 12)
			return;
		uint32_t amse_size = SDL_SwapLE32(*reinterpret_cast<uint32_t*>(&data[8]));
		if (amse_size > data.size())
			amse_size = static_cast<uint32_t>(data.size());
		if (amse_size <= 12)
			return;
		// 4-bit PCM -> 8-bit PCM, mono, 8000Hz
		for (uint32_t i = 12; i < amse_size; i++) {
			src.push_back(data[i] & 0xf0);
			src.push_back((data[i] & 0x0f) << 4);
		}
		stream = SDL_NewAudioStream(AUDIO_U8, 1, 8000,
								   g_device_spec.format, g_device_spec.channels, g_device_spec.freq);
	}
	if (!stream || src.empty()) {
		if (stream)
			SDL_FreeAudioStream(stream);
		else
			WARNING("SDL_NewAudioStream failed: %s", SDL_GetError());
		return;
	}]=]
  "MAKO::play_pcm AMSE bounds and non-empty guard")
alicehub_patch_replace(patched_mako_cpp
  [=[	} else {
		// AMSE形式 (乙女戦記)]=]
  [=[	} else if (game_id.is(GameId::NISE_NAGURI)) {
		// Zero-terminated 4-bit PCM in AMUS.DAT (にせなぐりまくりたわあ).
		// An optional "MP" header supplies the frequency in units of 100 Hz.
		data = amus.load(page);
		if (data.empty())
			return;
		size_t pos = 0;
		int freq = 8000;
		if (data.size() >= 16 && data[0] == 'M' && data[1] == 'P' &&
			data[2] == 100 && data[3] == 0) {
			freq = (data[4] | (data[5] << 8)) * 100;
			pos = 16;
		}
		if (freq == 0) {
			WARNING("Invalid PCM freq in AMUS.DAT page %d", page);
			return;
		}
		while (pos < data.size() && data[pos] != 0) {
			src.push_back(data[pos] & 0xf0);
			src.push_back((data[pos] & 0x0f) << 4);
			pos++;
		}
		if (pos == data.size()) {
			WARNING("Unterminated PCM in AMUS.DAT page %d", page);
			return;
		}
		stream = SDL_NewAudioStream(AUDIO_U8, 1, freq,
								   g_device_spec.format, g_device_spec.channels, g_device_spec.freq);
	} else {
		// AMSE形式 (乙女戦記)]=]
  "MAKO::play_pcm AMUS.DAT 4-bit PCM for Nise Naguri (upstream 4aec5db)")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/mako.cpp" CONTENT "${patched_mako_cpp}" @ONLY)

# --- Patch sys/mako_music.cpp (guard audio callback against consecutive-EOF loop deadlock) ---
set(orig_mako_music_cpp "${src}/sys/mako_music.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_mako_music_cpp}")
file(READ "${orig_mako_music_cpp}" patched_mako_music_cpp)
alicehub_patch_replace(patched_mako_music_cpp
  [=[		initialized = true;
		spec_.freq = static_cast<int>(mp3.sampleRate);
		spec_.format = AUDIO_S16SYS;
		spec_.channels = static_cast<Uint8>(mp3.channels);]=]
  [=[		if (mp3.channels == 0 || mp3.channels > 2) {
			WARNING("Unsupported MP3 channel count %u in %s", mp3.channels, path.c_str());
			drmp3_uninit(&mp3);
			return;
		}
		initialized = true;
		spec_.freq = static_cast<int>(mp3.sampleRate);
		spec_.format = AUDIO_S16SYS;
		spec_.channels = static_cast<Uint8>(mp3.channels);]=]
  "Mp3Decoder reject >2 channels to prevent pcm array overflow")
alicehub_patch_replace(patched_mako_music_cpp
  [=[		stb_vorbis_info info = stb_vorbis_get_info(vorbis);
		spec_.freq = static_cast<int>(info.sample_rate);
		spec_.format = AUDIO_S16SYS;
		spec_.channels = static_cast<Uint8>(info.channels);]=]
  [=[		stb_vorbis_info info = stb_vorbis_get_info(vorbis);
		if (info.channels <= 0 || info.channels > 2) {
			WARNING("Unsupported OGG channel count %d in %s", info.channels, path.c_str());
			stb_vorbis_close(vorbis);
			vorbis = nullptr;
			return;
		}
		spec_.freq = static_cast<int>(info.sample_rate);
		spec_.format = AUDIO_S16SYS;
		spec_.channels = static_cast<Uint8>(info.channels);]=]
  "OggDecoder reject >2 channels to prevent pcm array overflow")
alicehub_patch_replace(patched_mako_music_cpp
  [=[	while (SDL_AudioStreamAvailable(stream) < len && !input_finished)
		decode();]=]
  [=[	int consecutive_eof = 0;
	while (SDL_AudioStreamAvailable(stream) < len && !input_finished) {
		constexpr int CHUNK_FRAMES = 1024;
		DecodedChunk chunk = decoder->decode(CHUNK_FRAMES);
		if (chunk.frames == 0) {
			if (loops_ && --loops_ == 0) {
				SDL_AudioStreamFlush(stream);
				input_finished = true;
				break;
			}
			if (++consecutive_eof >= 2) {
				SDL_AudioStreamFlush(stream);
				input_finished = true;
				break;
			}
			decoder->seek_start();
			continue;
		}
		consecutive_eof = 0;
		const SDL_AudioSpec& spec = decoder->spec();
		int bytes = chunk.frames * SDL_AUDIO_BITSIZE(spec.format) / 8 * spec.channels;
		if (bytes <= 0 || SDL_AudioStreamPut(stream, chunk.data, bytes) < 0) {
			WARNING("SDL_AudioStreamPut failed: %s", SDL_GetError());
			SDL_AudioStreamFlush(stream);
			input_finished = true;
			break;
		}
	}]=]
  "MakoMusic::mix consecutive-EOF deadlock guard without resampler false positives")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/mako_music.cpp" CONTENT "${patched_mako_music_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/mako_music.cpp")
else()
# --- Patch emscripten/mako.cpp (AMSE bounds, NISE_NAGURI 4-bit PCM, FM header guard, Emscripten 7.0.5 EM_ASM, audio stubs) ---
set(orig_mako_cpp "${src}/emscripten/mako.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_mako_cpp}")
file(READ "${orig_mako_cpp}" patched_mako_cpp)
alicehub_patch_replace(patched_mako_cpp
  [=[	for (int i = 1; i <= 99; i++)
		cd_track[i] = 0;]=]
  [=[	for (int i = 0; i <= 99; i++)
		cd_track[i] = 0;]=]
  "Emscripten MAKO::MAKO zero-initialize cd_track[0]")
alicehub_patch_replace(patched_mako_cpp
  [=[void MAKO::play_music(int page)
{
	if (current_music == page)
		return;

	stop_music();

	int track = page < 100 ? cd_track[page] : 0;
	if (track && is_cd_available()) {
		EM_ASM_ARGS({ xsystem35.cdPlayer.play($0, $1); },
					cd_track[page] + 1, next_loop ? 0 : 1);
	} else {
		std::vector<uint8_t> data = amus.load(page);
		if (data.empty())
			return;
		int rate = EM_ASM_INT({ return xsystem35.audio.enable_audio_hook(); });
		fm = std::make_unique<MakoYmfm>(rate, std::move(data));
	}]=]
  [=[void MAKO::play_music(int page)
{
	if (page <= 0) {
		stop_music();
		return;
	}
	if (current_music == page)
		return;

	stop_music();

	int track = (page >= 0 && page < 100) ? cd_track[page] : 0;
	if (track && is_cd_available()) {
		EM_ASM({ if (globalThis.xsystem35?.cdPlayer?.play) globalThis.xsystem35.cdPlayer.play($0, $1); },
			   cd_track[page] + 1, next_loop ? 1 : 0);
	} else {
		std::vector<uint8_t> data = amus.load(page);
		if (data.size() < 4 + 9 * 4 ||
		    (data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 0))
			return;
		int rate = EM_ASM_INT({ return globalThis.xsystem35?.audio?.enable_audio_hook ? globalThis.xsystem35.audio.enable_audio_hook() : 0; });
		if (rate <= 0)
			return;
		fm = std::make_unique<MakoYmfm>(rate, std::move(data));
	}]=]
  "Emscripten MAKO::play_music page/FM header validation and EM_ASM modernization")
alicehub_patch_replace(patched_mako_cpp
  [=[	return EM_ASM_INT_V( return xsystem35.cdPlayer.getPosition(); ) != 0;]=]
  [=[	return EM_ASM_INT({ return globalThis.xsystem35?.cdPlayer?.getPosition ? globalThis.xsystem35.cdPlayer.getPosition() : 0; }) != 0;]=]
  "Emscripten MAKO::check_music modernize EM_ASM_INT_V")
alicehub_patch_replace(patched_mako_cpp
  [=[	// WAV形式 (Only You)
	std::vector<uint8_t> wav_buffer = awav.load(page);
	if (wav_buffer.empty()) {
		std::vector<uint8_t> buffer = amse.load(page);
		if (!buffer.empty()) {
			// AMSE形式 (乙女戦記)
			uint32_t amse_size = SDL_SwapLE32(*reinterpret_cast<uint32_t*>(&buffer[8]));
			int samples = (amse_size - 12) * 2;
			int total = samples + 0x24;

			wav_buffer.resize(total + 8);
			memcpy(wav_buffer.data(), header, 44);
			wav_buffer[ 4] = (total >>  0) & 0xff;
			wav_buffer[ 5] = (total >>  8) & 0xff;
			wav_buffer[ 6] = (total >> 16) & 0xff;
			wav_buffer[ 7] = (total >> 24) & 0xff;
			wav_buffer[40] = (samples >>  0) & 0xff;
			wav_buffer[41] = (samples >>  8) & 0xff;
			wav_buffer[42] = (samples >> 16) & 0xff;
			wav_buffer[43] = (samples >> 24) & 0xff;
			for (uint32_t i = 12, p = 44; i < amse_size; i++) {
				wav_buffer[p++] = buffer[i] & 0xf0;
				wav_buffer[p++] = (buffer[i] & 0x0f) << 4;
			}
		}
	}
	if (muspcm_load_data(wav_buffer.data(), wav_buffer.size()))
		EM_ASM({ xsystem35.audio.pcm_start(0, $0); }, loops);]=]
  [=[	// WAV形式 (Only You)
	std::vector<uint8_t> wav_buffer = awav.load(page);
	if (wav_buffer.empty() && game_id.is(GameId::NISE_NAGURI)) {
		// Zero-terminated 4-bit PCM in AMUS.DAT (にせなぐりまくりたわあ).
		std::vector<uint8_t> data = amus.load(page);
		if (!data.empty()) {
			size_t pos = 0;
			uint32_t freq = 8000;
			if (data.size() >= 16 && data[0] == 'M' && data[1] == 'P' &&
			    data[2] == 100 && data[3] == 0) {
				freq = static_cast<uint32_t>(data[4] | (data[5] << 8)) * 100u;
				pos = 16;
			}
			if (freq > 0) {
				size_t end = pos;
				while (end < data.size() && data[end] != 0)
					end++;
				if (end < data.size() && end > pos) {
					uint32_t samples = static_cast<uint32_t>((end - pos) * 2);
					uint32_t total = samples + 0x24u;
					wav_buffer.resize(static_cast<size_t>(total) + 8);
					memcpy(wav_buffer.data(), header, 44);
					wav_buffer[ 4] = (total >>  0) & 0xff;
					wav_buffer[ 5] = (total >>  8) & 0xff;
					wav_buffer[ 6] = (total >> 16) & 0xff;
					wav_buffer[ 7] = (total >> 24) & 0xff;
					wav_buffer[24] = (freq >>  0) & 0xff;
					wav_buffer[25] = (freq >>  8) & 0xff;
					wav_buffer[26] = (freq >> 16) & 0xff;
					wav_buffer[27] = (freq >> 24) & 0xff;
					wav_buffer[28] = (freq >>  0) & 0xff;
					wav_buffer[29] = (freq >>  8) & 0xff;
					wav_buffer[30] = (freq >> 16) & 0xff;
					wav_buffer[31] = (freq >> 24) & 0xff;
					wav_buffer[40] = (samples >>  0) & 0xff;
					wav_buffer[41] = (samples >>  8) & 0xff;
					wav_buffer[42] = (samples >> 16) & 0xff;
					wav_buffer[43] = (samples >> 24) & 0xff;
					for (size_t i = pos, p = 44; i < end; i++) {
						wav_buffer[p++] = data[i] & 0xf0;
						wav_buffer[p++] = (data[i] & 0x0f) << 4;
					}
				}
			}
		}
	} else if (wav_buffer.empty()) {
		std::vector<uint8_t> buffer = amse.load(page);
		if (buffer.size() >= 12) {
			// AMSE形式 (乙女戦記)
			uint32_t amse_size = SDL_SwapLE32(*reinterpret_cast<uint32_t*>(&buffer[8]));
			if (amse_size > buffer.size())
				amse_size = static_cast<uint32_t>(buffer.size());
			if (amse_size > 12) {
				uint32_t samples = (amse_size - 12) * 2;
				uint32_t total = samples + 0x24u;

				wav_buffer.resize(static_cast<size_t>(total) + 8);
				memcpy(wav_buffer.data(), header, 44);
				wav_buffer[ 4] = (total >>  0) & 0xff;
				wav_buffer[ 5] = (total >>  8) & 0xff;
				wav_buffer[ 6] = (total >> 16) & 0xff;
				wav_buffer[ 7] = (total >> 24) & 0xff;
				wav_buffer[40] = (samples >>  0) & 0xff;
				wav_buffer[41] = (samples >>  8) & 0xff;
				wav_buffer[42] = (samples >> 16) & 0xff;
				wav_buffer[43] = (samples >> 24) & 0xff;
				for (uint32_t i = 12, p = 44; i < amse_size; i++) {
					wav_buffer[p++] = buffer[i] & 0xf0;
					wav_buffer[p++] = (buffer[i] & 0x0f) << 4;
				}
			}
		}
	}
	if (!wav_buffer.empty() && muspcm_load_data(wav_buffer.data(), wav_buffer.size()))
		EM_ASM({ if (globalThis.xsystem35?.audio?.pcm_start) globalThis.xsystem35.audio.pcm_start(0, $0); }, loops);]=]
  "Emscripten MAKO::play_pcm AMSE bounds check and NISE_NAGURI 4-bit PCM support")
alicehub_patch_replace(patched_mako_cpp
  [=[extern "C" {

EMSCRIPTEN_KEEPALIVE
bool audio_callback(Uint8 *stream, int len) {]=]
  [=[void system3_set_audio_paused(bool paused)
{
	(void)paused;
}

void system3_handle_audio_device_removed(uint32_t dev)
{
	(void)dev;
}

void system3_retry_audio_device()
{
}

extern "C" {

EMSCRIPTEN_KEEPALIVE
bool audio_callback(Uint8 *stream, int len) {]=]
  "Emscripten MAKO audio lifecycle stubs")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/mako.cpp" CONTENT "${patched_mako_cpp}" @ONLY)
endif()

# --- Patch encoding.cpp ---
set(orig_encoding_cpp "${src}/encoding.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_encoding_cpp}")
file(READ "${orig_encoding_cpp}" patched_encoding_cpp)
alicehub_patch_replace(patched_encoding_cpp
  [=[	int next_codepoint(std::string_view& s) override
	{
		int code = (unsigned char)s[0];
		if (is_2byte(code)) {
			code = (code << 8) | (unsigned char)s[1];
			s.remove_prefix(2);
		} else {
			s.remove_prefix(1);
		}
		return sjis_to_unicode(code);
	}]=]
  [=[	int next_codepoint(std::string_view& s) override
	{
		if (s.empty())
			return 0;
		int code = (unsigned char)s[0];
		if (is_2byte(code) && s.size() >= 2 && static_cast<unsigned char>(s[1]) >= 0x40) {
			code = (code << 8) | (unsigned char)s[1];
			s.remove_prefix(2);
		} else {
			s.remove_prefix(1);
			if (code >= 0x80 && !(code >= 0xa0 && code <= 0xdf))
				return '?';
		}
		return sjis_to_unicode(code);
	}]=]
  "SjisEncoding::next_codepoint bounds check")
alicehub_patch_replace(patched_encoding_cpp
  [=[			int u;
			if (*src <= 0xdf) {
				u = (src[0] & 0x1f) << 6 | (src[1] & 0x3f);
				src += 2;
			} else if (*src <= 0xef) {
				u = (src[0] & 0xf) << 12 | (src[1] & 0x3f) << 6 | (src[2] & 0x3f);
				src += 3;
			} else {]=]
  [=[			int u;
			if (*src < 0xc2) {
				result += '?';
				src++;
				continue;
			} else if (*src <= 0xdf) {
				if (src + 2 > end || (src[1] & 0xc0) != 0x80) {
					result += '?';
					src++;
					continue;
				}
				u = (src[0] & 0x1f) << 6 | (src[1] & 0x3f);
				src += 2;
			} else if (*src <= 0xef) {
				if (src + 3 > end || (src[1] & 0xc0) != 0x80 || (src[2] & 0xc0) != 0x80) {
					result += '?';
					src++;
					continue;
				}
				u = (src[0] & 0xf) << 12 | (src[1] & 0x3f) << 6 | (src[2] & 0x3f);
				src += 3;
			} else {]=]
  "SjisEncoding::fromUtf8 truncated UTF-8 guard")
alicehub_patch_replace(patched_encoding_cpp
  [=[			if (*src >= 0xa0 && *src <= 0xdf) {
				c = 0xff60 + *src - 0xa0;
				src++;
			} else {
				c = s2u[*src - 0x80][*(src+1) - 0x40];
				src += 2;
			}]=]
  [=[			if (*src >= 0xa0 && *src <= 0xdf) {
				c = 0xff60 + *src - 0xa0;
				src++;
			} else if (src + 1 < end && src[1] >= 0x40) {
				c = s2u[*src - 0x80][*(src+1) - 0x40];
				if (c == 0)
					c = '?';
				src += 2;
			} else {
				c = '?';
				src += (src + 1 < end && src[1] < 0x20) ? 2 : 1;
			}]=]
  "SjisEncoding::toUtf8 trail byte guard")
alicehub_patch_replace(patched_encoding_cpp
  [=[		return s2u[(code >> 8) - 0x80][(code & 0xff) - 0x40];]=]
  [=[		uint8_t hi = static_cast<uint8_t>(code >> 8);
		uint8_t lo = static_cast<uint8_t>(code & 0xff);
		if (hi < 0x80 || lo < 0x40)
			return '?';
		uint16 r = s2u[hi - 0x80][lo - 0x40];
		return r ? r : '?';]=]
  "SjisEncoding::sjis_to_unicode bounds check")
alicehub_patch_replace(patched_encoding_cpp
  [=[	int next_codepoint(std::string_view& s) override
	{
		int code;
		unsigned char c = s[0];

		if (c <= 0x7f) {
			code = c;
			s.remove_prefix(1);
		} else if (c <= 0xbf) {
			// Invalid UTF-8 sequence
			code = '?';
			s.remove_prefix(1);
		} else if (c <= 0xdf) {
			code = (s[0] & 0x1f) << 6 | (s[1] & 0x3f);
			s.remove_prefix(2);
		} else if (c <= 0xef) {
			code = (s[0] & 0xf) << 12 | (s[1] & 0x3f) << 6 | (s[2] & 0x3f);
			s.remove_prefix(3);
		} else if (c <= 0xf7) {
			code = (s[0] & 0x7) << 18 | (s[1] & 0x3f) << 12 | (s[2] & 0x3f) << 6 | (s[3] & 0x3f);
			s.remove_prefix(4);
		} else {]=]
  [=[	int next_codepoint(std::string_view& s) override
	{
		if (s.empty())
			return 0;
		int code;
		unsigned char c = s[0];

		if (c <= 0x7f) {
			code = c;
			s.remove_prefix(1);
		} else if (c <= 0xbf) {
			// Invalid UTF-8 sequence
			code = '?';
			s.remove_prefix(1);
		} else if (c <= 0xdf) {
			if (c < 0xc2 || s.size() < 2 || (static_cast<unsigned char>(s[1]) & 0xc0) != 0x80) {
				code = 0xfffd;
				s.remove_prefix(1);
			} else {
				code = (s[0] & 0x1f) << 6 | (s[1] & 0x3f);
				s.remove_prefix(2);
			}
		} else if (c <= 0xef) {
			if (s.size() < 3 ||
			    (static_cast<unsigned char>(s[1]) & 0xc0) != 0x80 ||
			    (static_cast<unsigned char>(s[2]) & 0xc0) != 0x80) {
				code = 0xfffd;
				s.remove_prefix(1);
			} else {
				code = (s[0] & 0xf) << 12 | (s[1] & 0x3f) << 6 | (s[2] & 0x3f);
				s.remove_prefix(3);
			}
		} else if (c <= 0xf7) {
			if (s.size() < 4 ||
			    (static_cast<unsigned char>(s[1]) & 0xc0) != 0x80 ||
			    (static_cast<unsigned char>(s[2]) & 0xc0) != 0x80 ||
			    (static_cast<unsigned char>(s[3]) & 0xc0) != 0x80) {
				code = 0xfffd;
				s.remove_prefix(1);
			} else {
				code = (s[0] & 0x7) << 18 | (s[1] & 0x3f) << 12 | (s[2] & 0x3f) << 6 | (s[3] & 0x3f);
				s.remove_prefix(4);
			}
		} else {]=]
  "Utf8Encoding::next_codepoint bounds check")
alicehub_patch_replace(patched_encoding_cpp
  [=[int Encoding::mbslen(std::string_view s)
{
	int len = 0;
	while (!s.empty()) {
		int n = mblen((unsigned char)s[0]);
		s.remove_prefix(n);
		len++;
	}
	return len;
}]=]
  [=[int Encoding::mbslen(std::string_view s)
{
	int len = 0;
	while (!s.empty()) {
		(void)next_codepoint(s);
		len++;
	}
	return len;
}]=]
  "Encoding::mbslen bounds check")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/encoding.cpp" CONTENT "${patched_encoding_cpp}" @ONLY)

# --- Patch config.cpp (case-insensitive system3.ini + UTF-8 BOM + safe trim) ---
set(orig_config_cpp "${src}/config.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_config_cpp}")
file(READ "${orig_config_cpp}" patched_config_cpp)
alicehub_patch_replace(patched_config_cpp
  [=[#else
#include <unistd.h>
#endif]=]
  [=[#else
#include <dirent.h>
#include <unistd.h>
#endif]=]
  "config.cpp include <dirent.h>")
alicehub_patch_replace(patched_config_cpp
  [=[char *trim(char *s)
{
	while (isspace((unsigned char)*s))
		s++;
	char *p = s + strlen(s) - 1;
	while (p > s && isspace((unsigned char)*p))
		*p-- = '\0';
	return s;
}]=]
  [=[char *trim(char *s)
{
	while (isspace((unsigned char)*s))
		s++;
	if (!*s)
		return s;
	char *p = s + strlen(s) - 1;
	while (p > s && isspace((unsigned char)*p))
		*p-- = '\0';
	return s;
}

FILE *open_ini_case_insensitive()
{
	FILE *fp = fopen(INIFILENAME, "r");
	if (fp)
		return fp;
#ifndef _WIN32
	DIR *d = opendir(".");
	if (!d)
		return nullptr;
	while (struct dirent *entry = readdir(d)) {
		if (strcasecmp(INIFILENAME, entry->d_name) == 0) {
			fp = fopen(entry->d_name, "r");
			break;
		}
	}
	closedir(d);
#endif
	return fp;
}]=]
  "config.cpp trim empty guard and case-insensitive ini open")
alicehub_patch_replace(patched_config_cpp
  [=[void Config::load_ini()
{
	FILE *fp = fopen(INIFILENAME, "r");
	if (!fp)
		return;

	enum {
		NO_SECTION,
		CONFIG,
		STRING,
	} current_section = NO_SECTION;

	char line[256];
	for (int lineno = 1; fgets(line, sizeof(line), fp); lineno++) {
		char val[256];

		if (line[0] == ';')  // comment
			continue;
		if (is_empty_line(line))
			continue;

		if (sscanf(line, "[%[^]]]", val)) {]=]
  [=[void Config::load_ini()
{
	FILE *fp = open_ini_case_insensitive();
	if (!fp)
		return;

	enum {
		NO_SECTION,
		CONFIG,
		STRING,
	} current_section = NO_SECTION;

	char line[256];
	for (int lineno = 1; fgets(line, sizeof(line), fp); lineno++) {
		char val[256];
		char *p = line;
		if (lineno == 1 &&
		    static_cast<unsigned char>(p[0]) == 0xef &&
		    static_cast<unsigned char>(p[1]) == 0xbb &&
		    static_cast<unsigned char>(p[2]) == 0xbf) {
			p += 3;
		}
		while (isspace(static_cast<unsigned char>(*p)))
			p++;

		if (*p == ';')  // comment
			continue;
		if (is_empty_line(p))
			continue;

		if (sscanf(p, "[%[^]]]", val)) {]=]
  "config.cpp load_ini BOM and case-insensitive open")
alicehub_patch_replace(patched_config_cpp
  [=[			std::tie(key, val) = parse_keyval(line);]=]
  [=[			std::tie(key, val) = parse_keyval(p);]=]
  "config.cpp parse_keyval uses BOM-stripped pointer")
alicehub_patch_replace(patched_config_cpp
  [=[			else if (!strcasecmp(key, "game"))
				game_id = val;
			else if (!strcasecmp(key, "encoding"))
				encoding = val;]=]
  [=[			else if (!strcasecmp(key, "game") || !strcasecmp(key, "encoding")) {
				char *clean = val;
				if (*clean == '"') {
					clean++;
					char *q = strchr(clean, '"');
					if (q) *q = '\0';
				} else {
					for (char *c = clean; *c; c++) {
						if (*c == ';' || *c == '#' || (*c == '/' && c[1] == '/')) {
							*c = '\0';
							break;
						}
					}
				}
				clean = trim(clean);
				if (!strcasecmp(key, "game"))
					game_id = clean;
				else
					encoding = clean;
			}]=]
  "config.cpp strip inline comments on game and encoding")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/config.cpp" CONTENT "${patched_config_cpp}" @ONLY)

# --- Patch fileio.cpp (cached case-insensitive lookup + LF/CRLF AG00.DAT lines) ---
set(orig_fileio_cpp "${src}/fileio.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_fileio_cpp}")
file(READ "${orig_fileio_cpp}" patched_fileio_cpp)
alicehub_patch_replace(patched_fileio_cpp
  [=[#include "fileio.h"
#include <vector>
#include <string.h>
#include <stdlib.h>
#include <sys/types.h>
#ifndef _WIN32
#include <dirent.h>
#endif]=]
  [=[#include "fileio.h"
#include <ctype.h>
#include <errno.h>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <string.h>
#include <stdlib.h>
#include <sys/types.h>
#ifdef _WIN32
#include <io.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif]=]
  "fileio.cpp include cache headers")
alicehub_patch_replace(patched_fileio_cpp
  [=[std::string FindFile(const std::string& dir, const char* filename) {
	std::string path = dir + "/" + filename;

#ifndef _WIN32
	// Case-insensitive search for files in `dir`.
	DIR* d = opendir(dir.c_str());
	if (!d)
		return path;

	while (struct dirent* entry = readdir(d)) {
		if (strcasecmp(filename, entry->d_name) == 0)
			path = dir + "/" + entry->d_name;
	}
	closedir(d);
#endif
	return path;
}

} // namespace

void FILEIO::set_savedir(const std::string& dir)
{
	savedir = dir;
	while (!savedir.empty() && savedir.back() == '/')
		savedir.pop_back();
}

int FILEIO::stat_save(int index, struct stat* buf)
{
	return stat(FindFile(savedir, savefile_name(index).c_str()).c_str(), buf);
}

FILEIO::~FILEIO(void)
{
	fclose(fp);
#ifdef __EMSCRIPTEN__
	if (mode_ & FILEIO_WRITE_BINARY)
		EM_ASM( xsystem35.shell.syncfs(); );
#endif
}

// static
std::unique_ptr<FILEIO> FILEIO::open(const char *file_name, int mode)
{
	std::string path =
		FindFile((mode & FILEIO_SAVEDATA) ? savedir : ".", file_name);

	mode &= ~FILEIO_SAVEDATA;

	FILE* fp = NULL;
	if(mode == FILEIO_READ_BINARY) {
		fp = fopen(path.c_str(), "rb");
	} else if(mode == FILEIO_WRITE_BINARY) {
		fp = fopen(path.c_str(), "wb");
	}
	return fp ? std::unique_ptr<FILEIO>(new FILEIO(fp, mode)) : nullptr;
}]=]
  [=[#ifndef _WIN32
struct DirCacheEntry {
	bool has_stat = false;
	dev_t dev = 0;
	ino_t ino = 0;
	off_t size = 0;
	time_t mtime_sec = 0;
	long mtime_nsec = 0;
	time_t ctime_sec = 0;
	long ctime_nsec = 0;
	std::unordered_map<std::string, std::string> lower_to_actual;
};

std::mutex g_dir_cache_mutex;
std::unordered_map<std::string, DirCacheEntry> g_dir_cache;
std::string g_cached_cwd;

std::string ascii_lower(const char* s) {
	std::string out;
	if (!s)
		return out;
	out.reserve(strlen(s));
	for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p) {
		unsigned char c = *p;
		out.push_back(static_cast<char>((c >= 'A' && c <= 'Z') ? (c + ('a' - 'A')) : c));
	}
	return out;
}

std::string make_dir_cache_key_locked(const std::string& dir) {
	if (!dir.empty() && dir[0] == '/')
		return dir;
	if (g_cached_cwd.empty()) {
		char cwd[4096];
		if (getcwd(cwd, sizeof(cwd)))
			g_cached_cwd = cwd;
	}
	if (!g_cached_cwd.empty())
		return g_cached_cwd + "\n" + dir;
	return dir;
}

void read_dir_stat(const struct stat& st, DirCacheEntry& out) {
	out.has_stat = true;
	out.dev = st.st_dev;
	out.ino = st.st_ino;
	out.size = st.st_size;
#if defined(__APPLE__)
	out.mtime_sec = st.st_mtimespec.tv_sec;
	out.mtime_nsec = st.st_mtimespec.tv_nsec;
	out.ctime_sec = st.st_ctimespec.tv_sec;
	out.ctime_nsec = st.st_ctimespec.tv_nsec;
#elif defined(__linux__) || defined(__ANDROID__)
	out.mtime_sec = st.st_mtim.tv_sec;
	out.mtime_nsec = st.st_mtim.tv_nsec;
	out.ctime_sec = st.st_ctim.tv_sec;
	out.ctime_nsec = st.st_ctim.tv_nsec;
#else
	out.mtime_sec = st.st_mtime;
	out.mtime_nsec = 0;
	out.ctime_sec = st.st_ctime;
	out.ctime_nsec = 0;
#endif
}

bool dir_stat_matches(const DirCacheEntry& a, const DirCacheEntry& b) {
	return a.has_stat && b.has_stat &&
	       a.dev == b.dev &&
	       a.ino == b.ino &&
	       a.size == b.size &&
	       a.mtime_sec == b.mtime_sec &&
	       a.mtime_nsec == b.mtime_nsec &&
	       a.ctime_sec == b.ctime_sec &&
	       a.ctime_nsec == b.ctime_nsec;
}

std::string FindFileCached(const std::string& dir, const char* filename, bool force_refresh, bool* matched) {
	if (matched)
		*matched = false;
	std::string path = dir + "/" + filename;
	std::string lower = ascii_lower(filename);
	const bool is_game_dir = (dir == ".");

	std::lock_guard<std::mutex> lock(g_dir_cache_mutex);
	std::string key = make_dir_cache_key_locked(dir);
	auto it = g_dir_cache.find(key);
	bool need_scan = force_refresh || it == g_dir_cache.end();
	DirCacheEntry cur_meta;
	if (!need_scan && !is_game_dir) {
		struct stat st;
		if (stat(dir.c_str(), &st) == 0)
			read_dir_stat(st, cur_meta);
		need_scan = !dir_stat_matches(it->second, cur_meta);
	}
	if (need_scan) {
		if (!cur_meta.has_stat) {
			struct stat st;
			if (stat(dir.c_str(), &st) == 0)
				read_dir_stat(st, cur_meta);
		}
		if (g_dir_cache.size() >= 16 && it == g_dir_cache.end())
			g_dir_cache.clear();
		DirCacheEntry entry = cur_meta;
		if (DIR* d = opendir(dir.c_str())) {
			while (struct dirent* de = readdir(d)) {
				std::string low = ascii_lower(de->d_name);
				auto existing = entry.lower_to_actual.find(low);
				if (existing == entry.lower_to_actual.end() ||
				    strcmp(de->d_name, existing->second.c_str()) < 0) {
					entry.lower_to_actual[low] = de->d_name;
				}
			}
			closedir(d);
		}
		it = g_dir_cache.insert_or_assign(key, std::move(entry)).first;
	}
	auto fit = it->second.lower_to_actual.find(lower);
	if (fit != it->second.lower_to_actual.end()) {
		if (matched)
			*matched = true;
		return dir + "/" + fit->second;
	}
	return path;
}

void RecordCreatedFile(const std::string& dir, const std::string& actual_path) {
	size_t slash = actual_path.find_last_of('/');
	std::string base = (slash == std::string::npos) ? actual_path : actual_path.substr(slash + 1);
	struct stat st;
	DirCacheEntry cur_meta;
	if (stat(dir.c_str(), &st) == 0)
		read_dir_stat(st, cur_meta);
	std::lock_guard<std::mutex> lock(g_dir_cache_mutex);
	std::string key = make_dir_cache_key_locked(dir);
	auto it = g_dir_cache.find(key);
	if (it != g_dir_cache.end()) {
		it->second.has_stat = cur_meta.has_stat;
		it->second.dev = cur_meta.dev;
		it->second.ino = cur_meta.ino;
		it->second.size = cur_meta.size;
		it->second.mtime_sec = cur_meta.mtime_sec;
		it->second.mtime_nsec = cur_meta.mtime_nsec;
		it->second.ctime_sec = cur_meta.ctime_sec;
		it->second.ctime_nsec = cur_meta.ctime_nsec;
		it->second.lower_to_actual[ascii_lower(base.c_str())] = base;
	}
}
#endif

#ifndef __EMSCRIPTEN__
struct StagedSave {
	std::string dir;
	std::string final_path;
	std::string tmp_path;
};

std::mutex g_staged_saves_mutex;
std::unordered_map<FILE*, StagedSave> g_staged_saves;

#ifdef _WIN32
bool utf8_to_wide_path(const std::string& path, std::wstring& out) {
	if (path.empty())
		return false;
	UINT cp = CP_UTF8;
	DWORD flags = MB_ERR_INVALID_CHARS;
	int n = MultiByteToWideChar(cp, flags, path.c_str(), -1, nullptr, 0);
	if (n <= 0) {
		cp = CP_ACP;
		flags = 0;
		n = MultiByteToWideChar(cp, flags, path.c_str(), -1, nullptr, 0);
	}
	if (n <= 0)
		return false;
	out.resize(static_cast<size_t>(n));
	return MultiByteToWideChar(cp, flags, path.c_str(), -1, &out[0], n) > 0;
}

void remove_staged_tmp(const std::string& tmp_path) {
	std::wstring wtmp;
	if (utf8_to_wide_path(tmp_path, wtmp)) {
		if (_wremove(wtmp.c_str()) == 0)
			return;
	}
	remove(tmp_path.c_str());
}
#else
void remove_staged_tmp(const std::string& tmp_path) {
	remove(tmp_path.c_str());
}
#endif

bool atomic_replace_save(const std::string& tmp_path, const std::string& final_path) {
#ifdef _WIN32
	std::wstring wtmp, wdst;
	if (!utf8_to_wide_path(tmp_path, wtmp) || !utf8_to_wide_path(final_path, wdst))
		return false;
	const DWORD flags = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
	for (int attempt = 0; attempt < 5; ++attempt) {
		if (MoveFileExW(wtmp.c_str(), wdst.c_str(), flags))
			return true;
		DWORD err = GetLastError();
		if (err != ERROR_ACCESS_DENIED && err != ERROR_SHARING_VIOLATION)
			break;
		Sleep(static_cast<DWORD>(10u * static_cast<unsigned>(attempt + 1)));
	}
	return false;
#elif defined(__vita__) || defined(ALICEHUB_VITA)
	/* VitaSDK newlib _rename_r() unlinks dst before renaming src -> dst;
	 * move any existing save aside to .switch-old first so a power loss never leaves no save. */
	struct stat st;
	if (stat(final_path.c_str(), &st) == 0) {
		if (!S_ISREG(st.st_mode))
			return false;
		std::string bak = final_path + ".switch-old";
		remove(bak.c_str());
		if (rename(final_path.c_str(), bak.c_str()) != 0)
			return false;
		if (rename(tmp_path.c_str(), final_path.c_str()) == 0) {
			remove(bak.c_str());
			return true;
		}
		rename(bak.c_str(), final_path.c_str());
		return false;
	}
	if (errno != ENOENT)
		return false;
	return rename(tmp_path.c_str(), final_path.c_str()) == 0;
#elif defined(__SWITCH__)
	if (rename(tmp_path.c_str(), final_path.c_str()) == 0)
		return true;
	struct stat st;
	if (stat(final_path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
		return false;
	std::string bak = final_path + ".switch-old";
	remove(bak.c_str());
	if (rename(final_path.c_str(), bak.c_str()) != 0)
		return false;
	if (rename(tmp_path.c_str(), final_path.c_str()) == 0) {
		remove(bak.c_str());
		return true;
	}
	rename(bak.c_str(), final_path.c_str());
	return false;
#else
	return rename(tmp_path.c_str(), final_path.c_str()) == 0;
#endif
}
#endif

} // namespace

void fileio_clear_dir_cache()
{
#ifndef _WIN32
	std::lock_guard<std::mutex> lock(g_dir_cache_mutex);
	g_dir_cache.clear();
	g_cached_cwd.clear();
#endif
}

void FILEIO::set_savedir(const std::string& dir)
{
	savedir = dir;
	while (!savedir.empty() && savedir.back() == '/')
		savedir.pop_back();
	fileio_clear_dir_cache();
}

int FILEIO::stat_save(int index, struct stat* buf)
{
	std::string name = savefile_name(index);
	std::string exact = savedir + "/" + name;
	if (stat(exact.c_str(), buf) == 0)
		return 0;
#ifndef _WIN32
	bool matched = false;
	std::string path = FindFileCached(savedir, name.c_str(), false, &matched);
	if (matched && path != exact) {
		if (stat(path.c_str(), buf) == 0)
			return 0;
		path = FindFileCached(savedir, name.c_str(), true, &matched);
		if (matched)
			return stat(path.c_str(), buf);
	}
#endif
	return -1;
}

FILEIO::~FILEIO(void)
{
#ifndef __EMSCRIPTEN__
	StagedSave staged;
	bool is_staged = false;
	if (fp) {
		std::lock_guard<std::mutex> lock(g_staged_saves_mutex);
		auto it = g_staged_saves.find(fp);
		if (it != g_staged_saves.end()) {
			staged = std::move(it->second);
			g_staged_saves.erase(it);
			is_staged = true;
		}
	}
	if (is_staged) {
		bool ok = !ferror(fp) && fflush(fp) == 0;
#ifdef _WIN32
		if (ok && _commit(_fileno(fp)) != 0)
			ok = false;
#elif !defined(__SWITCH__) && !defined(__vita__) && !defined(ALICEHUB_VITA)
		if (ok && fsync(fileno(fp)) != 0 && errno != EINVAL && errno != EROFS && errno != ENOSYS)
			ok = false;
#endif
		if (fclose(fp) != 0)
			ok = false;
		if (ok) {
			if (atomic_replace_save(staged.tmp_path, staged.final_path)) {
#ifndef _WIN32
				RecordCreatedFile(staged.dir, staged.final_path);
#endif
			} else {
				remove_staged_tmp(staged.tmp_path);
			}
		} else {
			remove_staged_tmp(staged.tmp_path);
		}
		return;
	}
#endif
	fclose(fp);
#ifdef __EMSCRIPTEN__
	if (mode_ & FILEIO_WRITE_BINARY)
		EM_ASM({ if (globalThis.xsystem35?.shell?.syncfs) globalThis.xsystem35.shell.syncfs(); });
#endif
}

// static
std::unique_ptr<FILEIO> FILEIO::open(const char *file_name, int mode)
{
	const bool is_savedata = (mode & FILEIO_SAVEDATA) != 0;
	const std::string dir = is_savedata ? savedir : ".";
	mode &= ~FILEIO_SAVEDATA;

	FILE* fp = NULL;
	if (mode == FILEIO_READ_BINARY) {
		std::string exact = dir + "/" + file_name;
		fp = fopen(exact.c_str(), "rb");
#ifndef _WIN32
		if (!fp) {
			bool matched = false;
			std::string path = FindFileCached(dir, file_name, false, &matched);
			if (matched && path != exact) {
				fp = fopen(path.c_str(), "rb");
				if (!fp) {
					path = FindFileCached(dir, file_name, true, &matched);
					if (matched)
						fp = fopen(path.c_str(), "rb");
				}
			}
		}
#endif
	} else if (mode == FILEIO_WRITE_BINARY) {
		std::string exact = dir + "/" + file_name;
		std::string path = exact;
#ifndef _WIN32
		if (access(exact.c_str(), F_OK) != 0) {
			path = FindFileCached(dir, file_name, false, nullptr);
		}
#endif
#ifndef __EMSCRIPTEN__
		if (is_savedata) {
			std::string tmp_path = path + ".tmp";
			fp = fopen(tmp_path.c_str(), "wb");
			if (fp) {
				std::lock_guard<std::mutex> lock(g_staged_saves_mutex);
				g_staged_saves[fp] = StagedSave{dir, path, tmp_path};
			}
		} else
#endif
		{
			fp = fopen(path.c_str(), "wb");
#ifndef _WIN32
			if (fp)
				RecordCreatedFile(dir, path);
#endif
		}
	}
	return fp ? std::unique_ptr<FILEIO>(new FILEIO(fp, mode)) : nullptr;
}]=]
  "fileio.cpp cached case-insensitive directory lookup")
alicehub_patch_replace(patched_fileio_cpp
  [=[std::string FILEIO::gets()
{
	std::string s;
	for (;;) {
		int c = getc();
		if (c == '\r' || c == EOF)
			break;
		if(c != '\n')
			s.push_back(c);
	}
	return s;
}]=]
  [=[std::string FILEIO::gets()
{
	std::string s;
	for (;;) {
		int c = getc();
		if (c == EOF)
			break;
		if (c == '\r') {
			int next = getc();
			if (next != '\n' && next != EOF)
				ungetc(next, fp);
			break;
		}
		if (c == '\n')
			break;
		s.push_back(c);
	}
	return s;
}]=]
  "FILEIO::gets LF and CRLF support")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/fileio.cpp" CONTENT "${patched_fileio_cpp}" @ONLY)

# --- Patch sys/scenario.h and sys/scenario.cpp (bounds-checked dynamic string reads) ---
set(orig_scenario_h "${src}/sys/scenario.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_scenario_h}")
file(READ "${orig_scenario_h}" patched_scenario_h)
alicehub_patch_replace(patched_scenario_h
  [=[#include <utility>
#include <vector>
#include <stdint.h>
#include "dri.h"]=]
  [=[#include <string>
#include <utility>
#include <vector>
#include <stdint.h>
#include "dri.h"]=]
  "Scenario::scenario.h include <string>")
alicehub_patch_replace(patched_scenario_h
  [=[	uint8_t getd() { return data_[addr_++]; }
	uint16_t getw() {
		uint16_t w = data_[addr_++];
		w |= data_[addr_++] << 8;
		return w;
	}
	void ungetd() { addr_--; }
	void skip_syseng_string(Encoding *enc, uint8_t terminator);
	void get_syseng_string(char* buf, int size, Encoding *enc, uint8_t terminator);]=]
  [=[	bool eof() const { return !data_ || addr_ < 0 || static_cast<size_t>(addr_) >= data_size_; }
	const uint8_t* raw_data() const { return data_; }
	size_t raw_size() const { return data_size_; }
	uint8_t getd() { return data_[addr_++]; }
	uint8_t getd_checked();
	uint16_t getw() {
		uint16_t w = data_[addr_++];
		w |= data_[addr_++] << 8;
		return w;
	}
	void ungetd() { addr_--; }
	int safe_mblen(Encoding *enc, uint8_t first_byte) const;
	void skip_syseng_string(Encoding *enc, uint8_t terminator);
	void get_syseng_string(char* buf, int size, Encoding *enc, uint8_t terminator);
	std::string get_syseng_string_dynamic(Encoding *enc, uint8_t terminator);]=]
  "Scenario bounded string API decls")
alicehub_patch_replace(patched_scenario_h
  [=[	void open(const char* file_name) { adisk.open(file_name); }]=]
  [=[	void open(const char* file_name);]=]
  "Scenario::open declaration")
alicehub_patch_replace(patched_scenario_h
  [=[	const uint8_t* data_;
	size_t data_size_;
	int page_;
	int addr_;
	int cmd_addr_;]=]
  [=[	std::vector<uint8_t> old_page_;
	const uint8_t* data_ = nullptr;
	size_t data_size_ = 0;
	int page_ = 0;
	int addr_ = 0;
	int cmd_addr_ = 0;]=]
  "Scenario member default initializers and old_page_")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scenario.h" CONTENT "${patched_scenario_h}" @ONLY)

set(orig_scenario_cpp "${src}/sys/scenario.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_scenario_cpp}")
file(READ "${orig_scenario_cpp}" patched_scenario_cpp)
alicehub_patch_replace(patched_scenario_cpp
  [=[void Scenario::skip_syseng_string(Encoding *enc, uint8_t terminator)
{
	for (uint8_t c = getd(); c != terminator; c = getd()) {
		if (c == '\\')
			c = getd();
		skip(enc->mblen(c) - 1);
	}
}

void Scenario::get_syseng_string(char* buf, int size, Encoding *enc, uint8_t terminator)
{
	int i = 0;
	for (uint8_t c = getd(); c != terminator; c = getd()) {
		if (c == '\\')
			c = getd();
		int len = enc->mblen(c);
		if (i + len >= size)
			sys_error("String buffer overrun at %d:%04x", page_, cmd_addr_);
		buf[i++] = c;
		for (int j = 1; j < len; ++j)
			buf[i++] = getd();
	}
	buf[i] = '\0';
}]=]
  [=[uint8_t Scenario::getd_checked()
{
	if (!data_ || addr_ < 0 || static_cast<size_t>(addr_) >= data_size_)
		sys_error("Scenario error: unexpected end of page at %d:%04x", page_, cmd_addr_);
	return data_[addr_++];
}

int Scenario::safe_mblen(Encoding *enc, uint8_t first_byte) const
{
	int len = enc->mblen(first_byte);
	if (len <= 1)
		return 1;
	if (!data_ || addr_ < 0 || static_cast<size_t>(addr_) >= data_size_)
		return 1;
	size_t rem = data_size_ - static_cast<size_t>(addr_);
	if (enc->mblen(0xc2) == 2) {
		// UTF-8 mode: only consume multi-byte sequences with valid lead and continuation bytes
		// so untranslated Shift-JIS text in partially translated scripts never eats terminators/opcodes.
		if (first_byte < 0xc2 || first_byte > 0xf4 || rem < static_cast<size_t>(len - 1))
			return 1;
		for (int j = 0; j < len - 1; ++j) {
			if ((data_[addr_ + j] & 0xc0) != 0x80)
				return 1;
		}
		return len;
	}
	// Shift-JIS mode: require a valid SJIS trail byte so stray UTF-8/CP1252 bytes never eat '\'' / '"' / ':'.
	uint8_t trail = data_[addr_];
	if (trail < 0x40 || trail == 0x7f || trail > 0xfc)
		return 1;
	return 2;
}

void Scenario::skip_syseng_string(Encoding *enc, uint8_t terminator)
{
	for (;;) {
		uint8_t c = getd_checked();
		if (c == terminator)
			break;
		if (c == '\\')
			c = getd_checked();
		int len = safe_mblen(enc, c);
		for (int j = 1; j < len; ++j)
			(void)getd_checked();
	}
}

void Scenario::get_syseng_string(char* buf, int size, Encoding *enc, uint8_t terminator)
{
	int i = 0;
	for (;;) {
		uint8_t c = getd_checked();
		if (c == terminator)
			break;
		if (c == '\\')
			c = getd_checked();
		int len = safe_mblen(enc, c);
		if (i + len >= size)
			sys_error("String buffer overrun at %d:%04x", page_, cmd_addr_);
		buf[i++] = c;
		for (int j = 1; j < len; ++j)
			buf[i++] = getd_checked();
	}
	buf[i] = '\0';
}

std::string Scenario::get_syseng_string_dynamic(Encoding *enc, uint8_t terminator)
{
	std::string out;
	for (;;) {
		uint8_t c = getd_checked();
		if (c == terminator)
			break;
		if (c == '\\')
			c = getd_checked();
		int len = safe_mblen(enc, c);
		out.push_back(static_cast<char>(c));
		for (int j = 1; j < len; ++j)
			out.push_back(static_cast<char>(getd_checked()));
	}
	return out;
}]=]
  "Scenario::getd_checked and bounded syseng string helpers")
alicehub_patch_replace(patched_scenario_cpp
  [=[void Scenario::page_jump(int page, int addr)
{
	std::vector<uint8_t>* page_data = load_page(page);
	if (page_data) {
		data_ = page_data->data();
		data_size_ = page_data->size();
	} else {
		data_ = nullptr;
		data_size_ = 0;
	}
	page_ = page;
	cmd_addr_ = addr_ = addr;
}]=]
  [=[void Scenario::open(const char* file_name)
{
	if (data_ && page_ >= 0 && static_cast<size_t>(page_) < pages_.size() &&
	    data_ == pages_[page_].data()) {
		old_page_ = std::move(pages_[page_]);
		data_ = old_page_.data();
		data_size_ = old_page_.size();
	}
	pages_.clear();
	adisk.open(file_name);
}

void Scenario::page_jump(int page, int addr)
{
	std::vector<uint8_t>* page_data = load_page(page);
	old_page_.clear();
	if (page_data) {
		data_ = page_data->data();
		data_size_ = page_data->size();
	} else {
		data_ = nullptr;
		data_size_ = 0;
	}
	page_ = page;
	cmd_addr_ = addr_ = addr;
}]=]
  "Scenario::open preserve active page and clear pages_ cache")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scenario.cpp" CONTENT "${patched_scenario_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/scenario.cpp")

# Copy msgskip.cpp and patch nact.h so every translation unit sees patched scenario.h and msgskip query
set(_nact_h_src "${src}/sys/nact.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_nact_h_src}")
file(READ "${_nact_h_src}" patched_nact_h)
alicehub_patch_replace(patched_nact_h
  [=[	int get_scenario_page() const { return sco.page(); }]=]
  [=[	int get_scenario_page() const { return sco.page(); }
	MsgSkip* get_msgskip() const { return msgskip; }
	void sys_sleep_interruptible(int ms);
	bool is_msgskip_active() const;
#ifdef __ANDROID__
	void flush_inject_paragraph(bool next_is_a = false);
	void prefetch_upcoming_paragraphs();
#endif
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
	void handle_translated_page_break() {
		cmd_a();
		if (game_id.is_system1_dps()) {
			text_refresh = false;
		}
	}
	int current_text_window() const { return text_window; }
#endif]=]
  "NACT::is_msgskip_active public declaration")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nact.h" CONTENT "${patched_nact_h}" @ONLY)

set(_msgskip_src "${src}/sys/msgskip.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_msgskip_src}")
file(READ "${_msgskip_src}" patched_msgskip_cpp)
alicehub_patch_replace(patched_msgskip_cpp
  [=[void MsgSkip::activate(bool enable)
{
	if (activated != enable) {
		activated = enable;
		g_nact->set_skip_menu_state(enabled, activated);
	}
}]=]
  [=[void MsgSkip::activate(bool enable)
{
	bool changed = false;
	if (enable && (flags & MSGSKIP_SKIP_UNSEEN) && !enabled) {
		enabled = true;
		changed = true;
	}
	if (activated != enable) {
		activated = enable;
		changed = true;
	}
	if (changed && g_nact) {
		g_nact->set_skip_menu_state(enabled, activated);
	}
}]=]
  "MsgSkip::activate unlock enabled when MSGSKIP_SKIP_UNSEEN is set")
alicehub_patch_replace(patched_msgskip_cpp
  [=[void MsgSkip::set_flags(unsigned val, unsigned mask) {
	flags &= ~mask;
	flags |= (val & mask);
}]=]
  [=[void MsgSkip::set_flags(unsigned val, unsigned mask) {
	flags &= ~mask;
	flags |= (val & mask);
	if ((flags & MSGSKIP_SKIP_UNSEEN) && !enabled) {
		enabled = true;
		if (g_nact)
			g_nact->set_skip_menu_state(enabled, activated);
	}
}]=]
  "MsgSkip::set_flags re-enable skip menu when MSGSKIP_SKIP_UNSEEN is set")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/msgskip.cpp" CONTENT "${patched_msgskip_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/msgskip.cpp")

# --- Patch sys/dri.cpp (prevent page<=0 buffer underflow & invalid header sector crash) ---
set(orig_dri_cpp "${src}/sys/dri.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_dri_cpp}")
file(READ "${orig_dri_cpp}" patched_dri_cpp)
alicehub_patch_replace(patched_dri_cpp
  [=[#include "fileio.h"]=]
  [=[#include "fileio.h"
#include <array>
#include <utility>

namespace {
constexpr size_t DRI_FILE_CACHE_SLOTS = 8;
struct DriOpenSlot {
	std::string name;
	std::unique_ptr<FILEIO> fio;
	uint64_t lru = 0;
};
std::array<DriOpenSlot, DRI_FILE_CACHE_SLOTS> g_dri_open_cache;
uint64_t g_dri_open_lru = 0;

FILEIO* dri_get_cached_file(const std::string& name) {
	for (auto& slot : g_dri_open_cache) {
		if (slot.fio && slot.name == name) {
			slot.lru = ++g_dri_open_lru;
			return slot.fio.get();
		}
	}
	auto fio = FILEIO::open(name.c_str(), FILEIO_READ_BINARY);
	if (!fio)
		return nullptr;
	size_t victim = 0;
	uint64_t oldest = UINT64_MAX;
	for (size_t i = 0; i < DRI_FILE_CACHE_SLOTS; ++i) {
		if (!g_dri_open_cache[i].fio) {
			victim = i;
			break;
		}
		if (g_dri_open_cache[i].lru < oldest) {
			oldest = g_dri_open_cache[i].lru;
			victim = i;
		}
	}
	g_dri_open_cache[victim].name = name;
	g_dri_open_cache[victim].fio = std::move(fio);
	g_dri_open_cache[victim].lru = ++g_dri_open_lru;
	return g_dri_open_cache[victim].fio.get();
}
} // namespace

void dri_clear_open_cache() {
	for (auto& slot : g_dri_open_cache) {
		slot.fio.reset();
		slot.name.clear();
		slot.lru = 0;
	}
}]=]
  "Dri persistent open FILEIO cache")
alicehub_patch_replace(patched_dri_cpp
  [=[	int link_sector = fio->getw();
	int data_sector = fio->getw();

	link_table.resize((data_sector - link_sector) * 256);]=]
  [=[	int link_sector = fio->getw();
	int data_sector = fio->getw();
	if (link_sector < 1 || data_sector <= link_sector)
		return;

	link_table.resize((data_sector - link_sector) * 256);]=]
  "Dri::open validate sector bounds")
alicehub_patch_replace(patched_dri_cpp
  [=[	if (static_cast<size_t>(page) >= link_table.size() / 2)
		return {};]=]
  [=[	if (page <= 0 || static_cast<size_t>(page) > link_table.size() / 2)
		return {};]=]
  "Dri::load reject page <= 0 underflow")
alicehub_patch_replace(patched_dri_cpp
  [=[	fname[0] = 'A' + disk_index - 1;
	auto fio = FILEIO::open(fname.c_str(), FILEIO_READ_BINARY);
	if (!fio)
		return {};]=]
  [=[	fname[0] = 'A' + disk_index - 1;
	FILEIO* fio = dri_get_cached_file(fname);
	if (!fio)
		return {};]=]
  "Dri::load reuse persistent open FILEIO handles")
alicehub_patch_replace(patched_dri_cpp
  [=[		case GameId::YAKATA3_FD:
			name = "AMUS_AL3.MDA";]=]
  [=[		case GameId::YAKATA3_FD:
		case GameId::NISE_NAGURI:
			name = "AMUS_AL3.MDA";]=]
  "Dri::load_mda Nise Naguri uses AMUS_AL3.MDA (upstream 4aec5db)")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/dri.cpp" CONTENT "${patched_dri_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/dri.cpp")

# --- Patch sys/nact_gakuenking.cpp (touch/D-pad input, load_game/troop fixes) ---
set(orig_gakuenking_cpp "${src}/sys/nact_gakuenking.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_gakuenking_cpp}")
file(READ "${orig_gakuenking_cpp}" patched_gakuenking_cpp)
alicehub_patch_replace(patched_gakuenking_cpp
  [=[#include "nact.h"]=]
  [=[#include <cstdlib>
#include "nact.h"

bool system3_last_key_from_pointer();]=]
  "Gakuen KING declare system3_last_key_from_pointer")
alicehub_patch_replace(patched_gakuenking_cpp
  [=[			if (key & 0x30) {
				int x, y;
				get_cursor(&x, &y);  // pumps the events SDL_GetMouseState needs
				uint32_t buttons = SDL_GetMouseState(NULL, NULL);
				if (!buttons)
					D01 = (key & 0x10) ? 0x10 : 0x20;  // Enter or the cancel key
				else
					move_input_click(buttons & SDL_BUTTON_LMASK, x, y);
				return;
			}]=]
  [=[			if (key & 0x30) {
				int x, y;
				bool from_pointer = system3_last_key_from_pointer();
				get_cursor(&x, &y);  // pumps the events SDL_GetMouseState needs
				uint32_t buttons = SDL_GetMouseState(NULL, NULL);
				if (!buttons && !from_pointer)
					D01 = (key & 0x10) ? 0x10 : 0x20;  // Enter or the cancel key
				else
					move_input_click(buttons ? ((buttons & SDL_BUTTON_LMASK) != 0) : ((key & 0x10) != 0), x, y);
				return;
			}]=]
  "Gakuen KING run_move_input touchscreen click dispatch")
alicehub_patch_replace(patched_gakuenking_cpp
  [=[		set_cursor(99, 223);
		const TroopButton* hover = nullptr;

		while (!terminate) {
			int mx, my;
			get_cursor(&mx, &my);
			uint8_t key = get_key();

			const TroopButton* under_cursor = troop_button_at(mx, my);
			if (under_cursor != hover) {
				if (hover)
					draw_troop_button(TROOP_BUTTON_NORMAL_X, *hover);
				if (under_cursor)
					draw_troop_button(TROOP_BUTTON_HOVER_X, *under_cursor);
				hover = under_cursor;
			}

			if (!key) {
				sys_sleep(16);
				continue;
			}
			if (key & 0x20) {
				wait_key_release(0x20);
				break;
			}
			if (!(key & 0x10)) {
				// Direction keys jump the pointer between the six buttons.
				if (key & 1) my -= 48;
				if (key & 2) my += 48;
				if (key & 4) mx -= 32;
				if (key & 8) mx += 32;
				set_cursor(std::clamp(mx, 35, 99), std::clamp(my, 223, 271));
				wait_key_release(0x0f);
				continue;
			}]=]
  [=[		int cx = 99, cy = 223;
		int seen_x = 0, seen_y = 0;
		get_cursor(&seen_x, &seen_y);
		set_cursor(cx, cy);
		const TroopButton* hover = nullptr;

		while (!terminate) {
			uint8_t key = get_key();
			int mx, my;
			get_cursor(&mx, &my);
			if (mouse_move_enabled || mx != seen_x || my != seen_y || system3_last_key_from_pointer()) {
				cx = mx;
				cy = my;
				seen_x = mx;
				seen_y = my;
			}

			const TroopButton* under_cursor = troop_button_at(cx, cy);
			if (under_cursor != hover) {
				if (hover)
					draw_troop_button(TROOP_BUTTON_NORMAL_X, *hover);
				if (under_cursor)
					draw_troop_button(TROOP_BUTTON_HOVER_X, *under_cursor);
				hover = under_cursor;
			}

			if (!key) {
				sys_sleep(16);
				continue;
			}
			if (key & 0x20) {
				wait_key_release(0x20);
				break;
			}
			if (!(key & 0x10)) {
				// Direction keys jump the pointer between the six buttons.
				if (key & 1) cy -= 48;
				if (key & 2) cy += 48;
				if (key & 4) cx -= 32;
				if (key & 8) cx += 32;
				cx = std::clamp(cx, 35, 99);
				cy = std::clamp(cy, 223, 271);
				set_cursor(cx, cy);
				wait_key_release(0x0f);
				continue;
			}]=]
  "Gakuen KING run_troop_allocation internal cursor tracking when mouse_move_enabled is false")
alicehub_patch_replace(patched_gakuenking_cpp
  [=[	void apply_troop_change(const TroopButton& b) {
		uint16_t step = b.step > 0 ? b.step : -b.step;
		if (b.step > 0) {
			if (VAR_UNASSIGNED_TROOPS < step)
				step = VAR_UNASSIGNED_TROOPS;
			if (static_cast<uint16_t>(VAR_TROOP_COUNT_FULL + step) >= VAR_TROOP_LIMIT)
				step = VAR_TROOP_LIMIT - VAR_TROOP_COUNT_FULL;
			VAR_TROOP_COUNT_FULL += step;
			VAR_UNASSIGNED_TROOPS -= step;
		} else {
			if (VAR_TROOP_COUNT_FULL < step)
				step = VAR_TROOP_COUNT_FULL;
			VAR_TROOP_COUNT_FULL -= step;
			VAR_UNASSIGNED_TROOPS += step;
		}
		// A unit never drops below one student.
		if (VAR_TROOP_COUNT_FULL == 0) {
			VAR_TROOP_COUNT_FULL = 1;
			VAR_UNASSIGNED_TROOPS--;
		}
		VAR_TROOP_COUNT = VAR_TROOP_COUNT_FULL;
	}]=]
  [=[	void apply_troop_change(const TroopButton& b) {
		uint16_t step = b.step > 0 ? b.step : -b.step;
		if (b.step > 0) {
			if (VAR_UNASSIGNED_TROOPS < step)
				step = VAR_UNASSIGNED_TROOPS;
			if (VAR_TROOP_COUNT_FULL >= VAR_TROOP_LIMIT)
				step = 0;
			else if (static_cast<uint32_t>(VAR_TROOP_COUNT_FULL) + step > VAR_TROOP_LIMIT)
				step = VAR_TROOP_LIMIT - VAR_TROOP_COUNT_FULL;
			VAR_TROOP_COUNT_FULL += step;
			VAR_UNASSIGNED_TROOPS -= step;
		} else {
			if (VAR_TROOP_COUNT_FULL < step)
				step = VAR_TROOP_COUNT_FULL;
			VAR_TROOP_COUNT_FULL -= step;
			VAR_UNASSIGNED_TROOPS += step;
		}
		// A unit never drops below one student.
		if (VAR_TROOP_COUNT_FULL == 0 && VAR_UNASSIGNED_TROOPS > 0) {
			VAR_TROOP_COUNT_FULL = 1;
			VAR_UNASSIGNED_TROOPS--;
		}
		VAR_TROOP_COUNT = VAR_TROOP_COUNT_FULL;
	}]=]
  "Gakuen KING apply_troop_change unsigned underflow guards")
alicehub_patch_replace(patched_gakuenking_cpp
  [=[		clear_map_layers();
		map_out_of_bounds_tile = CELL_EMPTY;
		reset_map_overview();]=]
  [=[		clear_map_layers();
		map_out_of_bounds_tile = data[SAVE_OFF_OOB_TILE];
		path.clear();
		key_last_mode = -1;
		map_view_drawn = false;
		map_sprite_drawn = false;
		reset_map_overview();]=]
  "Gakuen KING load_game restore OOB tile and reset path/map state")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nact_gakuenking.cpp" CONTENT "${patched_gakuenking_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/nact_gakuenking.cpp")

# Nise Naguri game specific commands, backported from upstream 4aec5db.
list(APPEND vm_sources "${CMAKE_CURRENT_SOURCE_DIR}/nact_patton.cpp")

# --- Patch sys/ags.h (pixel bounds + invalidate_screen, set_box bounds) ---
set(orig_ags_h "${src}/sys/ags.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_ags_h}")
file(READ "${orig_ags_h}" patched_ags_h)
alicehub_patch_replace(patched_ags_h
  [=[	uint8 get_pixel(int dest, int x, int y) const { return vram[dest][y][x]; }
	void set_pixel(int dest, int x, int y, uint8 color) { vram[dest][y][x] = color; }]=]
  [=[	uint8 get_pixel(int dest, int x, int y) const {
		if (dest < 0 || dest >= 3 || x < 0 || x >= 640 || y < 0 || y >= 480)
			return 0;
		return vram[dest][y][x];
	}
	void set_pixel(int dest, int x, int y, uint8 color) {
		if (dest < 0 || dest >= 3 || x < 0 || x >= 640 || y < 0 || y >= 480)
			return;
		vram[dest][y][x] = color;
		if (dest == 0)
			invalidate_screen(x, y, 1, 1);
	}]=]
  "AGS::get_pixel and set_pixel bounds and invalidate_screen")
alicehub_patch_replace(patched_ags_h
  [=[	void set_text_window_frame(int index, bool frame) {
		text_w[index - 1].frame = frame;
	}]=]
  [=[	void set_text_window_frame(int index, bool frame) {
		text_w[index - 1].frame = frame;
	}
	bool get_text_window_rect(int index, int* sx, int* sy, int* ex, int* ey) const {
		if (index < 1 || index > 10)
			return false;
		const Window& w = text_w[index - 1];
		*sx = w.sx;
		*sy = w.sy;
		*ex = w.ex;
		*ey = w.ey;
		return true;
	}]=]
  "AGS::get_text_window_rect helper for Android async live-swap")
alicehub_patch_replace(patched_ags_h
  [=[	void set_box(int index, uint8 color, int sx, int sy, int ex, int ey) {
		box[index - 1] = {color, sx, sy, ex, ey};
	}]=]
  [=[	void set_box(int index, uint8 color, int sx, int sy, int ex, int ey) {
		if (1 <= index && index <= 20)
			box[index - 1] = {color, sx, sy, ex, ey};
	}]=]
  "AGS::set_box index bounds guard")
alicehub_patch_replace(patched_ags_h
  [=[	std::vector<uint32_t> get_screen_palette() const;]=]
  [=[	std::vector<uint32_t> get_screen_palette() const;
	// Copies program palette entries to the screen palette.
	void apply_palette(int first, int count) {
		if (first < 0 || count <= 0 || first + count > 256)
			return;
		SDL_SetPaletteColors(screen_palette, program_palette->colors + first, first, count);
		dirty_rect = {0, 0, screen_width, screen_height};
	}
	// An offscreen CG sharing the screen palette, so blits keep the indices.
	CG create_offscreen(int width, int height) {
		CG cg(0, 0, width, height);
		if (cg)
			SDL_SetSurfacePalette(cg.surface(), screen_palette);
		return cg;
	}
	void blit_cg(CG& dest, CG& cg, const SDL_Rect* src, int dx, int dy) {
		if (!dest || !cg)
			return;
		SDL_Rect dstrect = { dx, dy, src ? src->w : cg.width(), src ? src->h : cg.height() };
		SDL_BlitSurface(cg.surface(), src, dest.surface(), &dstrect);
	}]=]
  "AGS apply_palette, create_offscreen and CG to CG blit for Nise Naguri (upstream 4aec5db)")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ags.h" CONTENT "${patched_ags_h}" @ONLY)

# --- Patch sys/ags_vsp.cpp, ags_vsp2l.cpp, ags_gl3.cpp, ags_gm3.cpp, ags_pms.cpp, ags_draw.cpp, ags_window.cpp, ags_cursor.cpp ---
set(orig_ags_vsp_cpp "${src}/sys/ags_vsp.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_ags_vsp_cpp}")
file(READ "${orig_ags_vsp_cpp}" patched_ags_vsp_cpp)
alicehub_patch_replace(patched_ags_vsp_cpp
  [=[CG AGS::load_vsp(const std::vector<uint8_t>& data, bool set_palette, int transparent)
{
	// ヘッダ取得
	int sx = data[0] | (data[1] << 8);
	int sy = data[2] | (data[3] << 8);
	int ex = data[4] | (data[5] << 8);
	int ey = data[6] | (data[7] << 8);
	int width = ex - sx;
	int height = ey - sy;
	uint8 base = (data[9] & 0x0f) << 4;]=]
  [=[CG AGS::load_vsp(const std::vector<uint8_t>& data, bool set_palette, int transparent)
{
	if (data.size() < 0x3a)
		return CG();

	// ヘッダ取得
	int sx = data[0] | (data[1] << 8);
	int sy = data[2] | (data[3] << 8);
	int ex = data[4] | (data[5] << 8);
	int ey = data[6] | (data[7] << 8);
	int width = ex - sx;
	int height = ey - sy;
	if (width <= 0 || height <= 0 || height > 480)
		return CG();
	uint8 base = (data[9] & 0x0f) << 4;]=]
  "ags_vsp header size and dimension guards")
alicehub_patch_replace(patched_ags_vsp_cpp
  [=[	CG cg(game_id.is(GameId::GAKUEN_SENKI) ? sx : sx * 8, sy, width * 8, height);
	if (transparent >= 0) {
		SDL_SetColorKey(cg.surface(), SDL_TRUE, transparent | base);
	}
	uint8 cgdata[4][2][480], mask = 0;
	int p = 0x3a;
	memset(cgdata, 0, sizeof(cgdata));

	for(int x = 0; x < width; x++) {
		for(int pl = 0;  pl < 4; pl++) {
			int y = 0;
			while(y < height) {
				uint8 d1 = data[p++];
				if(d1 == 0) {
					int length = data[p++] + 1;
					for(int i = 0; i < length; i++) {
						cgdata[pl][0][y] = cgdata[pl][1][y];
						y++;
					}
				} else if(d1 == 1) {
					int length = data[p++] + 1;
					uint8 d2 = data[p++];
					for(int i = 0; i < length; i++) {
						cgdata[pl][0][y++] = d2;
					}
				} else if(d1 == 2) {
					int length = data[p++] + 1;
					uint8 d2 = data[p++];
					uint8 d3 = data[p++];
					for(int i = 0; i < length; i++) {
						cgdata[pl][0][y++] = d2;
						cgdata[pl][0][y++] = d3;
					}
				} else if(d1 == 3) {
					int length = data[p++] + 1;
					for(int i = 0; i < length; i++) {
						cgdata[pl][0][y] = cgdata[0][0][y] ^ mask;
						y++;
					}
					mask = 0;
				} else if(d1 == 4) {
					int length = data[p++] + 1;
					for(int i = 0; i < length; i++) {
						cgdata[pl][0][y] = cgdata[1][0][y] ^ mask;
						y++;
					}
					mask = 0;
				} else if(d1 == 5) {
					int length = data[p++] + 1;
					for(int i = 0; i < length; i++) {
						cgdata[pl][0][y] = cgdata[2][0][y] ^ mask;
						y++;
					}
					mask = 0;
				} else if(d1 == 6) {
					mask = 0xff;
				} else if(d1 == 7) {
					cgdata[pl][0][y++] = data[p++];
				} else {
					cgdata[pl][0][y++] = d1;
				}
			}
		}]=]
  [=[	CG cg(game_id.is(GameId::GAKUEN_SENKI) ? sx : sx * 8, sy, width * 8, height);
	if (!cg.surface())
		return cg;
	if (transparent >= 0) {
		SDL_SetColorKey(cg.surface(), SDL_TRUE, transparent | base);
	}
	uint8 cgdata[4][2][480], mask = 0;
	size_t p = 0x3a;
	memset(cgdata, 0, sizeof(cgdata));

	for(int x = 0; x < width; x++) {
		for(int pl = 0;  pl < 4; pl++) {
			int y = 0;
			while(y < height && p < data.size()) {
				uint8 d1 = data[p++];
				if(d1 == 0) {
					if (p >= data.size()) break;
					int length = data[p++] + 1;
					for(int i = 0; i < length && y < height; i++) {
						cgdata[pl][0][y] = cgdata[pl][1][y];
						y++;
					}
				} else if(d1 == 1) {
					if (p + 2 > data.size()) break;
					int length = data[p++] + 1;
					uint8 d2 = data[p++];
					for(int i = 0; i < length && y < height; i++) {
						cgdata[pl][0][y++] = d2;
					}
				} else if(d1 == 2) {
					if (p + 3 > data.size()) break;
					int length = data[p++] + 1;
					uint8 d2 = data[p++];
					uint8 d3 = data[p++];
					for(int i = 0; i < length && y < height; i++) {
						cgdata[pl][0][y++] = d2;
						if (y < height)
							cgdata[pl][0][y++] = d3;
					}
				} else if(d1 == 3) {
					if (p >= data.size()) break;
					int length = data[p++] + 1;
					for(int i = 0; i < length && y < height; i++) {
						cgdata[pl][0][y] = cgdata[0][0][y] ^ mask;
						y++;
					}
					mask = 0;
				} else if(d1 == 4) {
					if (p >= data.size()) break;
					int length = data[p++] + 1;
					for(int i = 0; i < length && y < height; i++) {
						cgdata[pl][0][y] = cgdata[1][0][y] ^ mask;
						y++;
					}
					mask = 0;
				} else if(d1 == 5) {
					if (p >= data.size()) break;
					int length = data[p++] + 1;
					for(int i = 0; i < length && y < height; i++) {
						cgdata[pl][0][y] = cgdata[2][0][y] ^ mask;
						y++;
					}
					mask = 0;
				} else if(d1 == 6) {
					mask = 0xff;
				} else if(d1 == 7) {
					if (p >= data.size()) break;
					cgdata[pl][0][y++] = data[p++];
				} else {
					cgdata[pl][0][y++] = d1;
				}
			}
		}]=]
  "ags_vsp RLE input and stack buffer bounds guards")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ags_vsp.cpp" CONTENT "${patched_ags_vsp_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/ags_vsp.cpp")

set(orig_ags_vsp2l_cpp "${src}/sys/ags_vsp2l.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_ags_vsp2l_cpp}")
file(READ "${orig_ags_vsp2l_cpp}" patched_ags_vsp2l_cpp)
alicehub_patch_replace(patched_ags_vsp2l_cpp
  [=[CG AGS::load_vsp2l(const std::vector<uint8_t>& data, int transparent)
{
	// ヘッダ取得
	int sx = data[0] | (data[1] << 8);
	int sy = data[2] | (data[3] << 8);
	int ex = data[4] | (data[5] << 8);
	int ey = data[6] | (data[7] << 8);
	int width = ex - sx;
	int height = ey - sy;]=]
  [=[CG AGS::load_vsp2l(const std::vector<uint8_t>& data, int transparent)
{
	if (data.size() < 0x1a)
		return CG();

	// ヘッダ取得
	int sx = data[0] | (data[1] << 8);
	int sy = data[2] | (data[3] << 8);
	int ex = data[4] | (data[5] << 8);
	int ey = data[6] | (data[7] << 8);
	int width = ex - sx;
	int height = ey - sy;
	if (width <= 0 || height <= 0 || height > 200)
		return CG();]=]
  "ags_vsp2l header size and dimension guards")
alicehub_patch_replace(patched_ags_vsp2l_cpp
  [=[	CG cg(sx * 8, sy * 2, width * 8, height * 2);
	if (transparent >= 0) {
		SDL_SetColorKey(cg.surface(), SDL_TRUE, transparent | base);
	}
	uint8 cgdata[3][2][200], mask = 0;
	int p = 0x1a;
	memset(cgdata, 0, sizeof(cgdata));

	for(int x = 0; x < width; x++) {
		for(int pl = 0;  pl < 3; pl++) {
			int y = 0;
			while(y < height) {
				uint8 d1 = data[p++];
				if(d1 == 0) {
					int length = data[p++] + 1;
					for(int i = 0; i < length; i++) {
						cgdata[pl][0][y] = cgdata[pl][1][y];
						y++;
					}
				} else if(d1 == 1) {
					int length = data[p++] + 1;
					uint8 d2 = data[p++];
					for(int i = 0; i < length; i++) {
						cgdata[pl][0][y++] = d2;
					}
				} else if(d1 == 2) {
					int length = data[p++] + 1;
					uint8 d2 = data[p++];
					uint8 d3 = data[p++];
					for(int i = 0; i < length; i++) {
						cgdata[pl][0][y++] = d2;
						cgdata[pl][0][y++] = d3;
					}
				} else if(d1 == 3) {
					int length = data[p++] + 1;
					for(int i = 0; i < length; i++) {
						cgdata[pl][0][y] = cgdata[0][0][y] ^ mask;
						y++;
					}
					mask = 0;
				} else if(d1 == 4) {
					int length = data[p++] + 1;
					for(int i = 0; i < length; i++) {
						cgdata[pl][0][y] = cgdata[1][0][y] ^ mask;
						y++;
					}
					mask = 0;
				} else if(d1 == 5) {
					int length = data[p++] + 1;
					for(int i = 0; i < length; i++) {
						cgdata[pl][0][y] = cgdata[2][0][y] ^ mask;
						y++;
					}
					mask = 0;
				} else if(d1 == 6) {
					mask = 0xff;
				} else if(d1 == 7) {
					cgdata[pl][0][y++] = data[p++];
				} else {
					cgdata[pl][0][y++] = d1;
				}
			}
		}]=]
  [=[	CG cg(sx * 8, sy * 2, width * 8, height * 2);
	if (!cg.surface())
		return cg;
	if (transparent >= 0) {
		SDL_SetColorKey(cg.surface(), SDL_TRUE, transparent | base);
	}
	uint8 cgdata[3][2][200], mask = 0;
	size_t p = 0x1a;
	memset(cgdata, 0, sizeof(cgdata));

	for(int x = 0; x < width; x++) {
		for(int pl = 0;  pl < 3; pl++) {
			int y = 0;
			while(y < height && p < data.size()) {
				uint8 d1 = data[p++];
				if(d1 == 0) {
					if (p >= data.size()) break;
					int length = data[p++] + 1;
					for(int i = 0; i < length && y < height; i++) {
						cgdata[pl][0][y] = cgdata[pl][1][y];
						y++;
					}
				} else if(d1 == 1) {
					if (p + 2 > data.size()) break;
					int length = data[p++] + 1;
					uint8 d2 = data[p++];
					for(int i = 0; i < length && y < height; i++) {
						cgdata[pl][0][y++] = d2;
					}
				} else if(d1 == 2) {
					if (p + 3 > data.size()) break;
					int length = data[p++] + 1;
					uint8 d2 = data[p++];
					uint8 d3 = data[p++];
					for(int i = 0; i < length && y < height; i++) {
						cgdata[pl][0][y++] = d2;
						if (y < height)
							cgdata[pl][0][y++] = d3;
					}
				} else if(d1 == 3) {
					if (p >= data.size()) break;
					int length = data[p++] + 1;
					for(int i = 0; i < length && y < height; i++) {
						cgdata[pl][0][y] = cgdata[0][0][y] ^ mask;
						y++;
					}
					mask = 0;
				} else if(d1 == 4) {
					if (p >= data.size()) break;
					int length = data[p++] + 1;
					for(int i = 0; i < length && y < height; i++) {
						cgdata[pl][0][y] = cgdata[1][0][y] ^ mask;
						y++;
					}
					mask = 0;
				} else if(d1 == 5) {
					if (p >= data.size()) break;
					int length = data[p++] + 1;
					for(int i = 0; i < length && y < height; i++) {
						cgdata[pl][0][y] = cgdata[2][0][y] ^ mask;
						y++;
					}
					mask = 0;
				} else if(d1 == 6) {
					mask = 0xff;
				} else if(d1 == 7) {
					if (p >= data.size()) break;
					cgdata[pl][0][y++] = data[p++];
				} else {
					cgdata[pl][0][y++] = d1;
				}
			}
		}]=]
  "ags_vsp2l RLE input and stack buffer bounds guards")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ags_vsp2l.cpp" CONTENT "${patched_ags_vsp2l_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/ags_vsp2l.cpp")

set(orig_ags_gl3_cpp "${src}/sys/ags_gl3.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_ags_gl3_cpp}")
file(READ "${orig_ags_gl3_cpp}" patched_ags_gl3_cpp)
alicehub_patch_replace(patched_ags_gl3_cpp
  [=[CG AGS::load_gl3(const std::vector<uint8_t>& data, bool set_palette, int transparent)
{
	// ヘッダ取得
	uint16 tmp = (data[0x30] | (data[0x31] << 8)) - 0x8000;
	int sx = tmp % 80;
	int sy = tmp / 80;
	int width = data[0x32] | (data[0x33] << 8);
	int height = data[0x34] | (data[0x35] << 8);]=]
  [=[CG AGS::load_gl3(const std::vector<uint8_t>& data, bool set_palette, int transparent)
{
	if (data.size() < 0x36)
		return CG();

	// ヘッダ取得
	uint16 tmp = (data[0x30] | (data[0x31] << 8)) - 0x8000;
	int sx = tmp % 80;
	int sy = tmp / 80;
	int width = data[0x32] | (data[0x33] << 8);
	int height = data[0x34] | (data[0x35] << 8);
	if (width <= 0 || height <= 0)
		return CG();]=]
  "ags_gl3 header size and dimension guards")
alicehub_patch_replace(patched_ags_gl3_cpp
  [=[	CG cg(sx * 8, sy, width * 8, height);
	if (transparent >= 0) {]=]
  [=[	CG cg(sx * 8, sy, width * 8, height);
	if (!cg.surface())
		return cg;
	if (transparent >= 0) {]=]
  "ags_gl3 null surface guard")
alicehub_patch_replace(patched_ags_gl3_cpp
  [=[		// Transfer to the surface
		for (int x = 0; x < width; x++) {]=]
  [=[		// Transfer to the surface
		int max_w = width < 80 ? width : 80;
		for (int x = 0; x < max_w; x++) {]=]
  "ags_gl3 clamp transfer loop to max_w")
alicehub_patch_replace(patched_ags_gl3_cpp
  [=[			while(x < width) {
				uint8 d1 = data[p++];
				if(d1 == 0x0) {
					uint8 d2 = data[p++];
					if(d2 < 0x80) {
						uint8 d3 = data[p++];
						for(int i = 0; i < d2; i++) {
							cgdata[pl][x++][0] = d3;
						}
					} else {
						uint8 d3 = cgdata[pl][x + 1][2];
						for(int i = 0; i < d2 - 0x80; i++) {
							cgdata[pl][x++][0] = d3;
						}
					}
				} else if(d1 == 0x1) {
					cgdata[pl][x++][0] = data[p++];
				} else if(0x2 <= d1 && d1 <= 0x7) {
					uint8 d2 = data[p++];
					for(int i = 0; i < d1; i++) {
						cgdata[pl][x++][0] = d2;
					}
				} else if(0x8 <= d1 && d1 <= 0xd) {
					uint8 d2 = cgdata[pl][x + 1][2];
					for(int i = 0; i < d1 - 6; i++) {
						cgdata[pl][x++][0] = d2;
					}
				} else if(d1 == 0xe) {
					uint8 d2 = data[p++];
					for(int i = 0; i < d2; i++) {
						cgdata[pl][x][0] = cgdata[2][x][0];
						x++;
					}
				} else if(d1 == 0xf) {
					uint8 d2 = data[p++];
					if(d2 < 0x80) {
						for(int i = 0; i < d2; i++) {
							cgdata[pl][x][0] = cgdata[0][x][0];
							x++;
						}
					} else {
						for(int i = 0; i < d2 - 0x80; i++) {
							cgdata[pl][x][0] = cgdata[1][x][0];
							x++;
						}
					}
				} else {
					cgdata[pl][x++][0] = d1;
				}
			}]=]
  [=[			int max_w = width < 80 ? width : 80;
			while(x < max_w && static_cast<size_t>(p) < data.size()) {
				uint8 d1 = data[p++];
				if(d1 == 0x0) {
					if (static_cast<size_t>(p) >= data.size()) break;
					uint8 d2 = data[p++];
					if(d2 < 0x80) {
						if (static_cast<size_t>(p) >= data.size()) break;
						uint8 d3 = data[p++];
						for(int i = 0; i < d2 && x < max_w; i++) {
							cgdata[pl][x++][0] = d3;
						}
					} else {
						uint8 d3 = (x + 1 < 80) ? cgdata[pl][x + 1][2] : 0;
						for(int i = 0; i < d2 - 0x80 && x < max_w; i++) {
							cgdata[pl][x++][0] = d3;
						}
					}
				} else if(d1 == 0x1) {
					if (static_cast<size_t>(p) >= data.size()) break;
					cgdata[pl][x++][0] = data[p++];
				} else if(0x2 <= d1 && d1 <= 0x7) {
					if (static_cast<size_t>(p) >= data.size()) break;
					uint8 d2 = data[p++];
					for(int i = 0; i < d1 && x < max_w; i++) {
						cgdata[pl][x++][0] = d2;
					}
				} else if(0x8 <= d1 && d1 <= 0xd) {
					uint8 d2 = (x + 1 < 80) ? cgdata[pl][x + 1][2] : 0;
					for(int i = 0; i < d1 - 6 && x < max_w; i++) {
						cgdata[pl][x++][0] = d2;
					}
				} else if(d1 == 0xe) {
					if (static_cast<size_t>(p) >= data.size()) break;
					uint8 d2 = data[p++];
					for(int i = 0; i < d2 && x < max_w; i++) {
						cgdata[pl][x][0] = cgdata[2][x][0];
						x++;
					}
				} else if(d1 == 0xf) {
					if (static_cast<size_t>(p) >= data.size()) break;
					uint8 d2 = data[p++];
					if(d2 < 0x80) {
						for(int i = 0; i < d2 && x < max_w; i++) {
							cgdata[pl][x][0] = cgdata[0][x][0];
							x++;
						}
					} else {
						for(int i = 0; i < d2 - 0x80 && x < max_w; i++) {
							cgdata[pl][x][0] = cgdata[1][x][0];
							x++;
						}
					}
				} else {
					cgdata[pl][x++][0] = d1;
				}
			}]=]
  "ags_gl3 bounds checks for x+1 and RLE runs")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ags_gl3.cpp" CONTENT "${patched_ags_gl3_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/ags_gl3.cpp")

set(orig_ags_gm3_cpp "${src}/sys/ags_gm3.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_ags_gm3_cpp}")
file(READ "${orig_ags_gm3_cpp}" patched_ags_gm3_cpp)
alicehub_patch_replace(patched_ags_gm3_cpp
  [=[CG AGS::load_gm3(const std::vector<uint8_t>& data, int transparent)
{
	// ヘッダ取得
	uint16 tmp = (data[0x30] | (data[0x31] << 8)) - 0x8000;
	int sx = tmp % 80;
	int sy = tmp / 80;
	int width = data[0x32] | (data[0x33] << 8);
	int height = data[0x34] | (data[0x35] << 8);]=]
  [=[CG AGS::load_gm3(const std::vector<uint8_t>& data, int transparent)
{
	if (data.size() < 0x36)
		return CG();

	// ヘッダ取得
	uint16 tmp = (data[0x30] | (data[0x31] << 8)) - 0x8000;
	int sx = tmp % 80;
	int sy = tmp / 80;
	int width = data[0x32] | (data[0x33] << 8);
	int height = data[0x34] | (data[0x35] << 8);
	if (width <= 0 || height <= 0)
		return CG();]=]
  "ags_gm3 header size and dimension guards")
alicehub_patch_replace(patched_ags_gm3_cpp
  [=[	CG cg(sx * 8, sy * 2, width * 8, height * 2);
	if (transparent >= 0) {]=]
  [=[	CG cg(sx * 8, sy * 2, width * 8, height * 2);
	if (!cg.surface())
		return cg;
	if (transparent >= 0) {]=]
  "ags_gm3 null surface guard")
alicehub_patch_replace(patched_ags_gm3_cpp
  [=[		// Transfer to the surface
		for (int x = 0; x < width; x++) {]=]
  [=[		// Transfer to the surface
		int max_w = width < 80 ? width : 80;
		for (int x = 0; x < max_w; x++) {]=]
  "ags_gm3 clamp transfer loop to max_w")
alicehub_patch_replace(patched_ags_gm3_cpp
  [=[			while(x < width) {
				uint8 d1 = data[p++];
				if(d1 == 0x0) {
					uint8 d2 = data[p++];
					if(d2 < 0x80) {
						uint8 d3 = data[p++];
						for(int i = 0; i < d2; i++) {
							cgdata[pl][x++][0] = d3;
						}
					} else {
						uint8 d3 = cgdata[pl][x + 1][2];
						for(int i = 0; i < d2 - 0x80; i++) {
							cgdata[pl][x++][0] = d3;
						}
					}
				} else if(d1 == 0x1) {
					cgdata[pl][x++][0] = data[p++];
				} else if(0x2 <= d1 && d1 <= 0x7) {
					uint8 d2 = data[p++];
					for(int i = 0; i < d1; i++) {
						cgdata[pl][x++][0] = d2;
					}
				} else if(0x8 <= d1 && d1 <= 0xd) {
					uint8 d2 = cgdata[pl][x + 1][2];
					for(int i = 0; i < d1 - 6; i++) {
						cgdata[pl][x++][0] = d2;
					}
				} else if(d1 == 0xe) {
					uint8 d2 = data[p++];
					for(int i = 0; i < d2; i++) {
						cgdata[pl][x][0] = cgdata[2][x][0];
						x++;
					}
				} else if(d1 == 0xf) {
					uint8 d2 = data[p++];
					if(d2 < 0x80) {
						for(int i = 0; i < d2; i++) {
							cgdata[pl][x][0] = cgdata[0][x][0];
							x++;
						}
					} else {
						for(int i = 0; i < d2 - 0x80; i++) {
							cgdata[pl][x][0] = cgdata[1][x][0];
							x++;
						}
					}
				} else {
					cgdata[pl][x++][0] = d1;
				}
			}]=]
  [=[			int max_w = width < 80 ? width : 80;
			while(x < max_w && static_cast<size_t>(p) < data.size()) {
				uint8 d1 = data[p++];
				if(d1 == 0x0) {
					if (static_cast<size_t>(p) >= data.size()) break;
					uint8 d2 = data[p++];
					if(d2 < 0x80) {
						if (static_cast<size_t>(p) >= data.size()) break;
						uint8 d3 = data[p++];
						for(int i = 0; i < d2 && x < max_w; i++) {
							cgdata[pl][x++][0] = d3;
						}
					} else {
						uint8 d3 = (x + 1 < 80) ? cgdata[pl][x + 1][2] : 0;
						for(int i = 0; i < d2 - 0x80 && x < max_w; i++) {
							cgdata[pl][x++][0] = d3;
						}
					}
				} else if(d1 == 0x1) {
					if (static_cast<size_t>(p) >= data.size()) break;
					cgdata[pl][x++][0] = data[p++];
				} else if(0x2 <= d1 && d1 <= 0x7) {
					if (static_cast<size_t>(p) >= data.size()) break;
					uint8 d2 = data[p++];
					for(int i = 0; i < d1 && x < max_w; i++) {
						cgdata[pl][x++][0] = d2;
					}
				} else if(0x8 <= d1 && d1 <= 0xd) {
					uint8 d2 = (x + 1 < 80) ? cgdata[pl][x + 1][2] : 0;
					for(int i = 0; i < d1 - 6 && x < max_w; i++) {
						cgdata[pl][x++][0] = d2;
					}
				} else if(d1 == 0xe) {
					if (static_cast<size_t>(p) >= data.size()) break;
					uint8 d2 = data[p++];
					for(int i = 0; i < d2 && x < max_w; i++) {
						cgdata[pl][x][0] = cgdata[2][x][0];
						x++;
					}
				} else if(d1 == 0xf) {
					if (static_cast<size_t>(p) >= data.size()) break;
					uint8 d2 = data[p++];
					if(d2 < 0x80) {
						for(int i = 0; i < d2 && x < max_w; i++) {
							cgdata[pl][x][0] = cgdata[0][x][0];
							x++;
						}
					} else {
						for(int i = 0; i < d2 - 0x80 && x < max_w; i++) {
							cgdata[pl][x][0] = cgdata[1][x][0];
							x++;
						}
					}
				} else {
					cgdata[pl][x++][0] = d1;
				}
			}]=]
  "ags_gm3 bounds checks for x+1 and RLE runs")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ags_gm3.cpp" CONTENT "${patched_ags_gm3_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/ags_gm3.cpp")

set(orig_ags_pms_cpp "${src}/sys/ags_pms.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_ags_pms_cpp}")
file(READ "${orig_ags_pms_cpp}" patched_ags_pms_cpp)
alicehub_patch_replace(patched_ags_pms_cpp
  [=[CG AGS::load_pms(int page, const std::vector<uint8_t>& data, bool set_palette, int transparent)
{
	// ヘッダ取得
	int sx = data[0x0] | (data[0x1] << 8);
	int sy = data[0x2] | (data[0x3] << 8);
	int ex = data[0x4] | (data[0x5] << 8);
	int ey = data[0x6] | (data[0x7] << 8);
	int width = ex - sx + 1;
	int height = ey - sy + 1;
	uint16_t mask = data[0xa] | (data[0xb] << 8);]=]
  [=[CG AGS::load_pms(int page, const std::vector<uint8_t>& data, bool set_palette, int transparent)
{
	if (data.size() < 0x320)
		return CG();

	// ヘッダ取得
	int sx = data[0x0] | (data[0x1] << 8);
	int sy = data[0x2] | (data[0x3] << 8);
	int ex = data[0x4] | (data[0x5] << 8);
	int ey = data[0x6] | (data[0x7] << 8);
	int width = ex - sx + 1;
	int height = ey - sy + 1;
	if (width <= 0 || height <= 0)
		return CG();
	uint16_t mask = data[0xa] | (data[0xb] << 8);]=]
  "ags_pms header size and positive dimension guards")
alicehub_patch_replace(patched_ags_pms_cpp
  [=[	CG cg(sx, sy, width, height);
	if (transparent >= 0) {]=]
  [=[	CG cg(sx, sy, width, height);
	if (!cg.surface())
		return cg;
	if (transparent >= 0) {]=]
  "ags_pms null surface guard")
alicehub_patch_replace(patched_ags_pms_cpp
  [=[			uint8_t d1 = data[p++];
			if (d1 == 0xff) {
				int length = data[p++] + 3;
				memcpy(buf[0].data() + x, buf[1].data() + x, length);
				x += length;
			} else if (d1 == 0xfe) {
				int length = data[p++] + 3;
				memcpy(buf[0].data() + x, buf[2].data() + x, length);
				x += length;
			} else if (d1 == 0xfd) {
				int length = data[p++] + 4;
				uint8_t d2 = data[p++];
				memset(buf[0].data() + x, d2, length);
				x += length;
			} else if (d1 == 0xfc) {
				int length = data[p++] + 3;
				uint8_t d2 = data[p++];
				uint8_t d3 = data[p++];
				for(int i = 0; i < length; i++) {
					buf[0][x++] = d2;
					buf[0][x++] = d3;
				}
			} else if (d1 == 0xfb || d1 == 0xfa || d1 == 0xf9 || d1 == 0xf8) {
				buf[0][x++] = data[p++];
			} else {
				buf[0][x++] = d1;
			}]=]
  [=[			uint8_t d1 = data[p++];
			if (d1 == 0xff) {
				if (p >= data.size()) return cg;
				int length = std::min(static_cast<int>(data[p++]) + 3, width - x);
				memcpy(buf[0].data() + x, buf[1].data() + x, length);
				x += length;
			} else if (d1 == 0xfe) {
				if (p >= data.size()) return cg;
				int length = std::min(static_cast<int>(data[p++]) + 3, width - x);
				memcpy(buf[0].data() + x, buf[2].data() + x, length);
				x += length;
			} else if (d1 == 0xfd) {
				if (p + 2 > data.size()) return cg;
				int length = std::min(static_cast<int>(data[p++]) + 4, width - x);
				uint8_t d2 = data[p++];
				memset(buf[0].data() + x, d2, length);
				x += length;
			} else if (d1 == 0xfc) {
				if (p + 3 > data.size()) return cg;
				int length = data[p++] + 3;
				uint8_t d2 = data[p++];
				uint8_t d3 = data[p++];
				for (int i = 0; i < length && x < width; i++) {
					buf[0][x++] = d2;
					if (x < width)
						buf[0][x++] = d3;
				}
			} else if (d1 == 0xfb || d1 == 0xfa || d1 == 0xf9 || d1 == 0xf8) {
				if (p >= data.size()) return cg;
				buf[0][x++] = data[p++];
			} else {
				buf[0][x++] = d1;
			}]=]
  "ags_pms RLE output and input bounds checks")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ags_pms.cpp" CONTENT "${patched_ags_pms_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/ags_pms.cpp")

set(orig_ags_draw_cpp "${src}/sys/ags_draw.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_ags_draw_cpp}")
file(READ "${orig_ags_draw_cpp}" patched_ags_draw_cpp)
alicehub_patch_replace(patched_ags_draw_cpp
  [=[void AGS::paint(int x, int y, uint8 color)
{
	uint8_t old_color = vram[0][y][x];]=]
  [=[void AGS::paint(int x, int y, uint8 color)
{
	if (x < 0 || x >= 640 || y < 0 || y >= screen_height)
		return;
	uint8_t old_color = vram[0][y][x];]=]
  "AGS::paint bounds guard")
alicehub_patch_replace(patched_ags_draw_cpp
  [=[	for(int y = sy, h = 0; h < height && y < 480; y += 2, h += 2) {
		for(int x = sx, w = 0; w < width && x < 640; x += 2, w += 2) {
			vram[0][y][x] = 255;
		}
		for(int x = sx + 1, w = 1; w < width && x < 640; x += 2, w += 2) {
			vram[0][y + 1][x] = 255;
		}
	}]=]
  [=[	for(int y = sy, h = 0; h < height && y < 480; y += 2, h += 2) {
		if (y < 0) continue;
		for(int x = sx, w = 0; w < width && x < 640; x += 2, w += 2) {
			if (x >= 0) vram[0][y][x] = 255;
		}
		if (y + 1 < 480) {
			for(int x = sx + 1, w = 1; w < width && x < 640; x += 2, w += 2) {
				if (x >= 0) vram[0][y + 1][x] = 255;
			}
		}
	}]=]
  "AGS::draw_mesh y+1 and negative bounds guard")
alicehub_patch_replace(patched_ags_draw_cpp
  [=[	Box& b = box[index - 1];
	if (1 <= index && index <= 10) {]=]
  [=[	if (index < 1 || index > 20)
		return;
	Box& b = box[index - 1];
	if (1 <= index && index <= 10) {]=]
  "AGS::draw_box index bounds guard")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ags_draw.cpp" CONTENT "${patched_ags_draw_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/ags_draw.cpp")

set(orig_ags_window_cpp "${src}/sys/ags_window.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_ags_window_cpp}")
file(READ "${orig_ags_window_cpp}" patched_ags_window_cpp)
alicehub_patch_replace(patched_ags_window_cpp
  [=[	// 画面退避
	if (w.save) {
		w.screen = CG(sx, sy, width, height);
		SDL_SetPaletteColors(w.screen.palette(), screen_palette->colors, 0, 256);

		SDL_Rect rect = {sx, sy, width, height};
		SDL_BlitSurface(hBmpScreen[0], &rect, w.screen.surface(), NULL);
	}]=]
  [=[	// 画面退避
	if (w.save && width > 0 && height > 0) {
		w.screen = CG(sx, sy, width, height);
		if (w.screen) {
			SDL_SetPaletteColors(w.screen.palette(), screen_palette->colors, 0, 256);

			SDL_Rect rect = {sx, sy, width, height};
			SDL_BlitSurface(hBmpScreen[0], &rect, w.screen.surface(), NULL);
		}
	}]=]
  "AGS::open_text_window non-empty dimensions and null surface guard")
alicehub_patch_replace(patched_ags_window_cpp
  [=[	// 窓退避
	if (w.save) {
		w.window = CG(sx, sy, width, height);
		SDL_SetPaletteColors(w.window.palette(), screen_palette->colors, 0, 256);

		SDL_Rect rect = {sx, sy, width, height};
		SDL_BlitSurface(hBmpScreen[0], &rect, w.window.surface(), NULL);
	}]=]
  [=[	// 窓退避
	if (w.save && width > 0 && height > 0) {
		w.window = CG(sx, sy, width, height);
		if (w.window) {
			SDL_SetPaletteColors(w.window.palette(), screen_palette->colors, 0, 256);

			SDL_Rect rect = {sx, sy, width, height};
			SDL_BlitSurface(hBmpScreen[0], &rect, w.window.surface(), NULL);
		}
	}]=]
  "AGS::close_text_window non-empty dimensions and null surface guard")
alicehub_patch_replace(patched_ags_window_cpp
  [=[	// 画面退避
	if (w.save) {
		w.screen = CG(wsx, wsy, wwidth, wheight);
		SDL_SetPaletteColors(w.screen.palette(), screen_palette->colors, 0, 256);

		SDL_Rect rect = {wsx, wsy, wwidth, wheight};
		SDL_BlitSurface(hBmpScreen[0], &rect, w.screen.surface(), NULL);
	}]=]
  [=[	// 画面退避
	if (w.save && wwidth > 0 && wheight > 0) {
		w.screen = CG(wsx, wsy, wwidth, wheight);
		if (w.screen) {
			SDL_SetPaletteColors(w.screen.palette(), screen_palette->colors, 0, 256);

			SDL_Rect rect = {wsx, wsy, wwidth, wheight};
			SDL_BlitSurface(hBmpScreen[0], &rect, w.screen.surface(), NULL);
		}
	}]=]
  "AGS::open_menu_window non-empty dimensions and null surface guard")
alicehub_patch_replace(patched_ags_window_cpp
  [=[		case GameId::GAKUEN_KING:
			switch (i) {]=]
  [=[		case GameId::NISE_NAGURI:
			switch (i) {
			default:
			case 0: text_w[i].reset(112, 310, 624, 388, false, false); break;
			case 1: text_w[i].reset(48, 308, 592, 397, false, false); break;
			case 2: text_w[i].reset(0, 0, 639, 399, false, false); break;
			case 3: text_w[i].reset(48, 350, 592, 397, false, false); break;
			}
			switch (i) {
			default:
			case 0: menu_w[i].reset(416, 24, 592, 248, true, true); break;
			case 1: menu_w[i].reset(32, 16, 192, 216, true, true); break;
			case 2: menu_w[i].reset(448, 16, 608, 216, true, true); break;
			case 3: menu_w[i].reset(32, 256, 192, 400, true, true); break;
			case 4: menu_w[i].reset(448, 256, 608, 400, true, true); break;
			}
			break;
		case GameId::GAKUEN_KING:
			switch (i) {]=]
  "AGS::init_windows Nise Naguri window layout (upstream 4aec5db)")
alicehub_patch_replace(patched_ags_window_cpp
  [=[void AGS::clear_menu_window()
{
	SDL_Rect rect = {0, 0, 640, 480};
	SDL_FillRect(hBmpScreen[2], &rect, menu.back_color);
	menu.reset_pos(2, 2);
}

void AGS::open_menu_window(int index)
{]=]
  [=[#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
void ags_android_clear_pending_menu_draws();
void ags_android_flush_pending_menu_draws(AGS* ags);
#endif

void AGS::clear_menu_window()
{
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
	ags_android_clear_pending_menu_draws();
#endif
	SDL_Rect rect = {0, 0, 640, 480};
	SDL_FillRect(hBmpScreen[2], &rect, menu.back_color);
	menu.reset_pos(2, 2);
}

void AGS::open_menu_window(int index)
{
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
	ags_android_flush_pending_menu_draws(this);
#endif]=]
  "AGS menu batching hooks in clear_menu_window and open_menu_window")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ags_window.cpp" CONTENT "${patched_ags_window_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/ags_window.cpp")

set(orig_ags_cursor_cpp "${src}/sys/ags_cursor.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_ags_cursor_cpp}")
file(READ "${orig_ags_cursor_cpp}" patched_ags_cursor_cpp)
alicehub_patch_replace(patched_ags_cursor_cpp
  [=[		// フォント生成
		uint8 amask[128], xmask[128];
		memset(amask, 0, sizeof(amask));
		memset(xmask, 0, sizeof(xmask));

		for(int y = 0; y < 32; y++) {
			for(int x = 0; x < 32; x += 8) {
				amask[y * 4 + (x >> 3)]  = (pat[y + 1][x + 1] == 0) ? 0x80 : 0;
				amask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 2] == 0) ? 0x40 : 0;
				amask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 3] == 0) ? 0x20 : 0;
				amask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 4] == 0) ? 0x10 : 0;
				amask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 5] == 0) ? 0x08 : 0;
				amask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 6] == 0) ? 0x04 : 0;
				amask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 7] == 0) ? 0x02 : 0;
				amask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 8] == 0) ? 0x01 : 0;

				xmask[y * 4 + (x >> 3)]  = (pat[y + 1][x + 1] == 1) ? 0x80 : 0;
				xmask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 2] == 1) ? 0x40 : 0;
				xmask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 3] == 1) ? 0x20 : 0;
				xmask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 4] == 1) ? 0x10 : 0;
				xmask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 5] == 1) ? 0x08 : 0;
				xmask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 6] == 1) ? 0x04 : 0;
				xmask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 7] == 1) ? 0x02 : 0;
				xmask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 8] == 1) ? 0x01 : 0;
			}
		}
		if(hCursor[i]) {
			SDL_FreeCursor(hCursor[i]);
		}
		// TODO: fix amask/xmask values
		hCursor[i] = SDL_CreateCursor(amask, xmask, 32, 32, 2, 2);]=]
  [=[		// フォント生成 (SDL2: mask=1 opaque, data=0 white / data=1 black)
		uint8 data[128], mask[128];
		memset(data, 0, sizeof(data));
		memset(mask, 0, sizeof(mask));

		for(int y = 0; y < 32; y++) {
			for(int x = 0; x < 32; x += 8) {
				mask[y * 4 + (x >> 3)]  = (pat[y + 1][x + 1] != 0) ? 0x80 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 2] != 0) ? 0x40 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 3] != 0) ? 0x20 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 4] != 0) ? 0x10 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 5] != 0) ? 0x08 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 6] != 0) ? 0x04 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 7] != 0) ? 0x02 : 0;
				mask[y * 4 + (x >> 3)] |= (pat[y + 1][x + 8] != 0) ? 0x01 : 0;

				data[y * 4 + (x >> 3)]  = (pat[y + 1][x + 1] == 2) ? 0x80 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 2] == 2) ? 0x40 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 3] == 2) ? 0x20 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 4] == 2) ? 0x10 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 5] == 2) ? 0x08 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 6] == 2) ? 0x04 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 7] == 2) ? 0x02 : 0;
				data[y * 4 + (x >> 3)] |= (pat[y + 1][x + 8] == 2) ? 0x01 : 0;
			}
		}
		if(hCursor[i]) {
			SDL_FreeCursor(hCursor[i]);
		}
		hCursor[i] = SDL_CreateCursor(data, mask, 32, 32, 2, 2);]=]
  "AGS::load_cursor SDL2 data/mask polarity fix")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ags_cursor.cpp" CONTENT "${patched_ags_cursor_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/ags_cursor.cpp")

# --- Patch sys/nact_sys1.cpp ---
set(orig_nact_sys1 "${src}/sys/nact_sys1.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_nact_sys1}")
file(READ "${orig_nact_sys1}" patched_nact_sys1)
alicehub_patch_replace(patched_nact_sys1
  [=[			} else if (is_message(cmd)) {
				sco.skip(encoding->mblen(cmd) - 1);]=]
  [=[			} else if (is_message(cmd)) {
				sco.skip(sco.safe_mblen(encoding.get(), cmd) - 1);]=]
  "NACT_Sys1 branch skip safe_mblen")
alicehub_patch_replace(patched_nact_sys1
  [=[		case 7:
			// Dummied. 0 - "Switch to interlace mode," 1 - disable.
			break;
		default:
			WARNING("Unimplemented command: Y %d, %d", cmd, param);]=]
  [=[		case 7:
			// Dummied. 0 - "Switch to interlace mode," 1 - disable.
			break;
		case 240:
			ags->draw_hankaku = (param == 1) ? true : false;
			break;
		default:
			WARNING("Unimplemented command: Y %d, %d", cmd, param);]=]
  "NACT_GakuenSenki Y 240 hankaku support")
alicehub_patch_replace(patched_nact_sys1
  [=[		case 3:
			WAIT(param * 1000);
			break;
		case 255:]=]
  [=[		case 3:
			WAIT(param * 1000);
			break;
		case 240:
			ags->draw_hankaku = (param == 1) ? true : false;
			break;
		case 255:]=]
  "NACT_Intruder Y 240 hankaku support")
alicehub_patch_replace(patched_nact_sys1
  [=[	// 表示する動詞のチェック
	bool chk[MAX_VERB] = {};
	int page = 0;

	if (game_id.is(GameId::GAKUEN_SENKI))
		menu_window = 1;
	int menu_max = ags->calculate_menu_max(menu_window);

	for (const MenuItem& item : menu_items) {
		chk[item.verb] = true;
	}
	int cnt = std::count(chk, chk + MAX_VERB, true);

top:
	// メニュー項目の準備
	int id[32], index = 0;

	ags->clear_menu_window();
	ags->draw_menu = true;

	if(cnt <= menu_max) {
		// 1ページ内に全て表示できる
		for(int i = 0; i < MAX_VERB; i++) {
			if(chk[i]) {
				ags->draw_text(caption_verb[i]);
				ags->menu.newline();
				id[index++] = i;
			}
		}
	} else {
top2:
		for(int i = page; i < MAX_VERB; i++) {
			if(chk[i]) {
				ags->draw_text(caption_verb[i]);
				ags->menu.newline();
				id[index++] = i;
			}
			page = i + 1;
			if(index == menu_max - 1) {
				break;
			}
		}
		if(index == 0) {
			// 最初のページに戻る
			page = 0;
			goto top2;
		}
		// 次のページを追加
		ags->draw_text(strings.next_page);
		ags->menu.newline();
		id[index++] = -1;
	}]=]
  [=[	if (menu_items.empty()) {
		sco.jump_to(sco.default_addr());
		return;
	}

	// 表示する動詞のチェック
	bool chk[MAX_VERB] = {};
	int page = 0;

	if (game_id.is(GameId::GAKUEN_SENKI))
		menu_window = 1;
	int menu_max = ags->calculate_menu_max(menu_window);
	if (menu_max > 32) menu_max = 32;
	if (menu_max < 2) menu_max = 2;

	for (const MenuItem& item : menu_items) {
		if (item.verb >= 0 && item.verb < MAX_VERB)
			chk[item.verb] = true;
	}
	int cnt = std::count(chk, chk + MAX_VERB, true);
	if (cnt == 0) {
		sco.jump_to(sco.default_addr());
		menu_items.clear();
		return;
	}

top:
	// メニュー項目の準備
	int id[32], index = 0;

	ags->clear_menu_window();
	ags->draw_menu = true;

	if(cnt <= menu_max) {
		// 1ページ内に全て表示できる
		for(int i = 0; i < MAX_VERB && index < 32; i++) {
			if(chk[i]) {
				ags->draw_text(caption_verb[i]);
				ags->menu.newline();
				id[index++] = i;
			}
		}
	} else {
top2:
		for(int i = page; i < MAX_VERB && index < 31; i++) {
			if(chk[i]) {
				ags->draw_text(caption_verb[i]);
				ags->menu.newline();
				id[index++] = i;
			}
			page = i + 1;
			if(index == menu_max - 1) {
				break;
			}
		}
		if(index == 0) {
			// 最初のページに戻る
			page = 0;
			goto top2;
		}
		// 次のページを追加
		ags->draw_text(strings.next_page);
		ags->menu.newline();
		id[index++] = -1;
	}]=]
  "NACT_Sys1::cmd_open_verb empty menu, verb, and id[32] bounds guards")
alicehub_patch_replace(patched_nact_sys1
  [=[	for (const MenuItem& item : menu_items) {
		if (item.verb == verb) {
			chk[item.obj] = true;
			addr[item.obj] = item.addr;
		}
	}
	int cnt = std::count(chk, chk + MAX_OBJ, true);
	// 目的語がない場合
	if(chk[0] && cnt == 1) {
		sco.jump_to(addr[0]);
		return;
	}
	// 以後、obj=0は戻るとして扱う
	chk[0] = false;
	addr[0] = sco.default_addr();

top:
	// メニュー項目の準備
	int id[32], index = 0;

	ags->clear_menu_window();
	ags->draw_menu = true;

	if(cnt <= menu_max - 1) {
		// 1ページ内に全て表示できる
		for(int i = 0; i < MAX_OBJ; i++) {
			if(chk[i]) {
				ags->draw_text(caption_obj[i]);
				ags->menu.newline();
				id[index++] = i;
			}
		}
		// 戻るを追加
		ags->draw_text(strings.back);
		ags->menu.newline();
		id[index++] = 0;
	} else {
top2:
		for(int i = page; i < MAX_OBJ; i++) {
			if(chk[i]) {
				ags->draw_text(caption_obj[i]);
				ags->menu.newline();
				id[index++] = i;
			}
			page = i + 1;
			if(index == menu_max - 2) {
				break;
			}
		}
		if(index == 0) {
			// 最初のページに戻る
			page = 0;
			goto top2;
		}
		// 戻るを追加
		ags->draw_text(strings.back);
		ags->menu.newline();
		id[index++] = 0;

		// 次のページを追加
		ags->draw_text(strings.next_page);
		ags->menu.newline();
		id[index++] = -1;
	}]=]
  [=[	if (menu_max > 32) menu_max = 32;
	if (menu_max < 3) menu_max = 3;
	for (const MenuItem& item : menu_items) {
		if (item.verb == verb && item.obj >= 0 && item.obj < MAX_OBJ) {
			chk[item.obj] = true;
			addr[item.obj] = item.addr;
		}
	}
	int cnt = std::count(chk, chk + MAX_OBJ, true);
	// 目的語がない場合
	if(chk[0] && cnt == 1) {
		sco.jump_to(addr[0]);
		return;
	}
	// 以後、obj=0は戻るとして扱う
	chk[0] = false;
	addr[0] = sco.default_addr();
	cnt = std::count(chk, chk + MAX_OBJ, true);

top:
	// メニュー項目の準備
	int id[32], index = 0;

	ags->clear_menu_window();
	ags->draw_menu = true;

	if(cnt <= menu_max - 1) {
		// 1ページ内に全て表示できる
		for(int i = 0; i < MAX_OBJ && index < 31; i++) {
			if(chk[i]) {
				ags->draw_text(caption_obj[i]);
				ags->menu.newline();
				id[index++] = i;
			}
		}
		// 戻るを追加
		ags->draw_text(strings.back);
		ags->menu.newline();
		id[index++] = 0;
	} else {
top2:
		for(int i = page; i < MAX_OBJ && index < 30; i++) {
			if(chk[i]) {
				ags->draw_text(caption_obj[i]);
				ags->menu.newline();
				id[index++] = i;
			}
			page = i + 1;
			if(index == menu_max - 2) {
				break;
			}
		}
		if(index == 0) {
			// 最初のページに戻る
			page = 0;
			goto top2;
		}
		// 戻るを追加
		ags->draw_text(strings.back);
		ags->menu.newline();
		id[index++] = 0;

		// 次のページを追加
		ags->draw_text(strings.next_page);
		ags->menu.newline();
		id[index++] = -1;
	}]=]
  "NACT_Sys1::cmd_open_obj obj and id[32] bounds guards")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nact_sys1.cpp" CONTENT "${patched_nact_sys1}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/nact_sys1.cpp")

# --- Patch sys/nact.cpp ---
set(orig_nact_cpp "${src}/sys/nact.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_nact_cpp}")
file(READ "${orig_nact_cpp}" patched_nact_cpp)
alicehub_patch_replace(patched_nact_cpp
  [=[extern SDL_Window* g_window;]=]
  [=[extern SDL_Window* g_window;
void system3_reset_input_state();
bool system3_has_active_touch();
void fileio_clear_dir_cache();
void dri_clear_open_cache();
bool ags_pc98_font_is_gb2312_for_encoding(const char* encoding);
extern "C" {
void alicehub_sys3_idle_wait_ms(Uint32 max_ms);
void alicehub_sys3_set_timerslack_mode(int mode);
uint64_t alicehub_sys3_get_rendered_frame_count(void);
#ifdef __EMSCRIPTEN__
int system3_scale_sleep_ms(int ms);
#endif
}]=]
  "NACT input state reset decl")
alicehub_patch_replace(patched_nact_cpp
  [=[	ags = new AGS(config, game_id);]=]
  [=[	ags = new AGS(config, game_id);
	if (ags_pc98_font_is_gb2312_for_encoding(game_id.encoding) && game_id.language != ENGLISH) {
		if (strings.back == encoding->fromUtf8(u8"戻る"))
			strings.back = "\x8c\x54\x8e\x77";
		if (strings.next_page == encoding->fromUtf8(u8"次のページ"))
			strings.next_page = "\x98\x61\x99\xb9\x99\xb1";
	}]=]
  "NACT::NACT Chinese PC-98 FONT.bmp default menu strings")
alicehub_patch_replace(patched_nact_cpp
  [=[	platform_initialize();]=]
  [=[	system3_reset_input_state();
	dri_clear_open_cache();
	fileio_clear_dir_cache();
	platform_initialize();]=]
  "NACT::NACT reset input state")
alicehub_patch_replace(patched_nact_cpp
  [=[void NACT::sys_sleep(int ms) {
	pump_events();
	ags->update_screen();
#ifdef ENABLE_DEBUGGER
	if (g_debugger)
		g_debugger->on_sleep();
#endif
#ifdef __EMSCRIPTEN__
	emscripten_sleep(ms);
#else
	SDL_Delay(ms);
#endif
}]=]
  [=[void NACT::sys_sleep(int ms) {
	Uint32 t0 = SDL_GetTicks();
	pump_events();
	ags->update_screen();
#ifdef ENABLE_DEBUGGER
	if (g_debugger)
		g_debugger->on_sleep();
#endif
#ifdef __EMSCRIPTEN__
	int scaled = system3_scale_sleep_ms(ms);
	Uint32 elapsed = SDL_GetTicks() - t0;
	int rem = (scaled > 0 && elapsed < static_cast<Uint32>(scaled)) ? (scaled - static_cast<int>(elapsed)) : 0;
	emscripten_sleep(rem);
#else
	Uint32 elapsed = SDL_GetTicks() - t0;
	if (ms > 0 && elapsed < static_cast<Uint32>(ms))
		SDL_Delay(static_cast<Uint32>(ms) - elapsed);
#endif
}

void NACT::sys_sleep_interruptible(int ms) {
	Uint32 t0 = SDL_GetTicks();
	pump_events();
	system3_modifier_tick(this);
	ags->update_screen();
#ifdef ENABLE_DEBUGGER
	if (g_debugger)
		g_debugger->on_sleep();
#endif
#ifdef __EMSCRIPTEN__
	int scaled = system3_scale_sleep_ms(ms);
	Uint32 elapsed = SDL_GetTicks() - t0;
	int rem = (scaled > 0 && elapsed < static_cast<Uint32>(scaled)) ? (scaled - static_cast<int>(elapsed)) : 0;
	emscripten_sleep(rem);
#else
	Uint32 elapsed = SDL_GetTicks() - t0;
	if (ms > 0 && elapsed < static_cast<Uint32>(ms))
		alicehub_sys3_idle_wait_ms(static_cast<Uint32>(ms) - elapsed);
#endif
}]=]
  "NACT::sys_sleep subtract VSync/present elapsed time to restore 60 FPS")
alicehub_patch_replace(patched_nact_cpp
  [=[		std::string line = fio->gets();
		if (sscanf_s(line.c_str(), "%d,%d,%d,%d", &d0, &d1, &d2, &d3) != 4)
			sys_error("AG00.DAT: parse error");]=]
  [=[		std::string line = fio->gets();
		if (line.size() >= 3 &&
		    static_cast<unsigned char>(line[0]) == 0xef &&
		    static_cast<unsigned char>(line[1]) == 0xbb &&
		    static_cast<unsigned char>(line[2]) == 0xbf) {
			line.erase(0, 3);
		}
		if (sscanf_s(line.c_str(), "%d,%d,%d,%d", &d0, &d1, &d2, &d3) != 4)
			sys_error("AG00.DAT: parse error");]=]
  "NACT::NACT AG00.DAT UTF-8 BOM strip")
alicehub_patch_replace(patched_nact_cpp
  [=[NACT::~NACT()
{
	delete ags;
	delete mako;
	delete msgskip;

	platform_finalize();
}]=]
  [=[NACT::~NACT()
{
	if (sdl_gamecontroller) {
		SDL_GameControllerClose(sdl_gamecontroller);
		sdl_gamecontroller = NULL;
	}
	delete ags;
	delete mako;
	delete msgskip;
	dri_clear_open_cache();

	platform_finalize();
}]=]
  "NACT::~NACT close gamecontroller")
alicehub_patch_replace(patched_nact_cpp
  [=[	char buf[200];
	if (first_byte == '\'' || first_byte == '"') {  // SysEng
		sco.get_syseng_string(buf, sizeof(buf), encoding.get(), first_byte);
	} else {
		int i = 0;
		uint8_t c = first_byte;
		while (is_message(c)) {
			int len = encoding->mblen(c);
			buf[i++] = c;
			for (int j = 1; j < len; ++j)
				buf[i++] = sco.getd();
			c = sco.getd();
		}
		sco.ungetd();
		buf[i] = '\0';
	}]=]
  [=[	std::string buf;
	if (first_byte == '\'' || first_byte == '"') {  // SysEng
		buf = sco.get_syseng_string_dynamic(encoding.get(), first_byte);
	} else {
		uint8_t c = first_byte;
		while (is_message(c)) {
			int len = sco.safe_mblen(encoding.get(), c);
			buf.push_back(static_cast<char>(c));
			for (int j = 1; j < len; ++j)
				buf.push_back(static_cast<char>(sco.getd_checked()));
			if (sco.eof())
				break;
			c = sco.getd_checked();
			if (!is_message(c)) {
				sco.ungetd();
				break;
			}
		}
	}]=]
  "NACT::message std::string dynamic buffer")
alicehub_patch_replace(patched_nact_cpp
  [=[		for (int i = 0; i < d1; i++) {
			caption_verb[i] = fio->gets();
		}
		for (int i = 0; i < d2; i++) {
			caption_obj[i] = fio->gets();
		}]=]
  [=[		for (int i = 0; i < d1; i++) {
			std::string s = fio->gets();
			if (i < MAX_VERB) caption_verb[i] = std::move(s);
		}
		for (int i = 0; i < d2; i++) {
			std::string s = fio->gets();
			if (i < MAX_OBJ) caption_obj[i] = std::move(s);
		}]=]
  "NACT::NACT AG00.DAT verb/obj bounds guard")
alicehub_patch_replace(patched_nact_cpp
  [=[	TRACE("[%x,%s,%s:", addr,
		encoding->toUtf8(caption_verb[verb]).c_str(),
		encoding->toUtf8(caption_obj[obj]).c_str());]=]
  [=[	TRACE("[%x,%s,%s:", addr,
		(verb >= 0 && verb < MAX_VERB) ? encoding->toUtf8(caption_verb[verb]).c_str() : "?",
		(obj >= 0 && obj < MAX_OBJ) ? encoding->toUtf8(caption_obj[obj]).c_str() : "?");]=]
  "NACT::cmd_set_verbobj bounds guard")
alicehub_patch_replace(patched_nact_cpp
  [=[	TRACE(":%d,%x,%s,%s:", condition, addr,
		encoding->toUtf8(caption_verb[verb]).c_str(),
		encoding->toUtf8(caption_obj[obj]).c_str());]=]
  [=[	TRACE(":%d,%x,%s,%s:", condition, addr,
		(verb >= 0 && verb < MAX_VERB) ? encoding->toUtf8(caption_verb[verb]).c_str() : "?",
		(obj >= 0 && obj < MAX_OBJ) ? encoding->toUtf8(caption_obj[obj]).c_str() : "?");]=]
  "NACT::cmd_set_verbobj2 bounds guard")
alicehub_patch_replace(patched_nact_cpp
  [=[bool NACT::load(int index)
{
	auto fio = FILEIO::open_save(index, FILEIO_READ_BINARY);
	if (!fio)
		return false;
	fio->seek(112, SEEK_SET);

	int next_page = fio->getw() - 1;
	fio->getw();
	fio->getw();	// cg no?
	fio->getw();
	int next_music = fio->getw();
	fio->getw();
	int next_addr = fio->getw();
	fio->getw();
	for (int i = 0; i < 512; i++) {
		var[i] = fio->getw();
	}
	ags->load(fio.get());
	for (int i = 0; i < 10; i++) {
		tvar[i] = fio->read_string(22);
	}
	for (int i = 0; i < 30; i++) {
		for (int j = 0; j < 10; j++) {
			tvar_stack[i][j] = fio->read_string(22);
		}
	}
	for (int i = 0; i < 30; i++) {
		for (int j = 0; j < 20; j++) {
			var_stack[i][j] = fio->getw();
		}
	}
	fio.reset();

	sco.page_jump(next_page, next_addr);

	mako->play_music(next_music);
	return true;
}

bool NACT::save(int index, const char header[112])
{
	auto fio = FILEIO::open_save(index, FILEIO_WRITE_BINARY);
	if (!fio)
		return false;

	fio->write(header, 112);
	fio->putw(sco.page() + 1);
	fio->putw(0);
	fio->putw(0);	// cg no?
	fio->putw(0);
	fio->putw(mako->current_music);
	fio->putw(0);
	fio->putw(sco.current_addr());
	fio->putw(0);
	for (int i = 0; i < 512; i++) {
		fio->putw(var[i]);
	}
	ags->save(fio.get());
	for (int i = 0; i < 10; i++) {
		fio->write_string(tvar[i], 22);
	}
	for (int i = 0; i < 30; i++) {
		for (int j = 0; j < 10; j++) {
			fio->write_string(tvar_stack[i][j], 22);
		}
	}
	for (int i = 0; i < 30; i++) {
		for (int j = 0; j < 20; j++) {
			fio->putw(var_stack[i][j]);
		}
	}

	assert(fio->tell() == 9510);
	return true;
}]=]
  [=[bool NACT::load(int index)
{
	auto fio = FILEIO::open_save(index, FILEIO_READ_BINARY);
	if (!fio)
		return false;
	std::vector<uint8_t> buf(9510);
	if (!fio->read(buf.data(), buf.size())) {
		WARNING("save slot %d is shorter than 9510 bytes", index);
		return false;
	}
	auto read_u16 = [&](size_t off) -> uint16_t {
		return static_cast<uint16_t>(buf[off] | (buf[off + 1] << 8));
	};
	int next_page = static_cast<int>(read_u16(112)) - 1;
	int next_music = read_u16(120);
	int next_addr = read_u16(124);
	if (next_page < 0 || next_addr < 2) {
		WARNING("save slot %d has invalid scenario address %d:%04x", index, next_page, next_addr);
		return false;
	}
	if (fio->seek(1152, SEEK_SET) != 0)
		return false;

	for (int i = 0; i < 512; i++) {
		var[i] = read_u16(128 + static_cast<size_t>(i) * 2);
	}
	ags->load(fio.get());
	auto read_str = [&](size_t off) -> std::string {
		const char* p = reinterpret_cast<const char*>(buf.data() + off);
		size_t len = 0;
		while (len < 22 && p[len] != '\0')
			len++;
		return std::string(p, len);
	};
	size_t off = 1490;
	for (int i = 0; i < 10; i++) {
		tvar[i] = read_str(off);
		off += 22;
	}
	for (int i = 0; i < 30; i++) {
		for (int j = 0; j < 10; j++) {
			tvar_stack[i][j] = read_str(off);
			off += 22;
		}
	}
	for (int i = 0; i < 30; i++) {
		for (int j = 0; j < 20; j++) {
			var_stack[i][j] = read_u16(off);
			off += 2;
		}
	}
	fio.reset();

	sco.set_call_stack({});
	sco.page_jump(next_page, next_addr);

	mako->play_music(next_music);
	return true;
}

bool NACT::save(int index, const char header[112])
{
	auto fio = FILEIO::open_save(index, FILEIO_WRITE_BINARY);
	if (!fio)
		return false;

	if (!fio->write(header, 112))
		return false;
	fio->putw(sco.page() + 1);
	fio->putw(0);
	fio->putw(0);	// cg no?
	fio->putw(0);
	fio->putw(mako->current_music);
	fio->putw(0);
	fio->putw(sco.current_addr());
	fio->putw(0);
	for (int i = 0; i < 512; i++) {
		fio->putw(var[i]);
	}
	ags->save(fio.get());
	for (int i = 0; i < 10; i++) {
		if (!fio->write_string(tvar[i], 22))
			return false;
	}
	for (int i = 0; i < 30; i++) {
		for (int j = 0; j < 10; j++) {
			if (!fio->write_string(tvar_stack[i][j], 22))
				return false;
		}
	}
	for (int i = 0; i < 30; i++) {
		for (int j = 0; j < 20; j++) {
			fio->putw(var_stack[i][j]);
		}
	}

	return fio->tell() == 9510;
}]=]
  "NACT::load validate 9510-byte save and clear call_stack; NACT::save check write errors")
alicehub_patch_replace(patched_nact_cpp
  [=[#include "texthook.h"]=]
  [=[#include "texthook.h"
#ifdef __ANDROID__
#include <algorithm>
#include <cstdlib>
#include "translated_text.h"
extern "C" {
bool alicehub_sys3_is_inject_enabled(void);
bool alicehub_sys3_is_prefetch_enabled(void);
char *alicehub_sys3_begin_inject(const char *utf8, bool cache_only, bool *out_pending);
char *alicehub_sys3_poll_inject(const char *utf8, bool *out_still_running);
char *alicehub_sys3_translate_for_inject(const char *utf8, bool cache_only);
void alicehub_sys3_prefetch_batch(const char *payload_utf8, size_t len, bool blocking);
void system3_drain_stale_taps_after_wait(void);
}
bool ags_android_decode_sys3_text(std::string_view raw, bool draw_hankaku, std::string& out_utf8);
void ags_android_draw_prebuilt_utf8(AGS* ags, std::string_view source, std::string_view utf8, bool text_wait);
void ags_android_draw_raw_no_inject(AGS* ags, std::string_view raw, bool text_wait);
void ags_android_clear_pending_menu_draws();

namespace {
struct Sys3InjectParaBuf {
	std::vector<std::string> raw_lines;
	bool trailing_newline = false;
	bool text_wait_enb = false;
	bool active = false;
};
struct Sys3AsyncSwap {
	bool active = false;
	std::string source_utf;
	int screen = 0;
	int first_row = 0;
	int end_row = 0;
	std::vector<uint8_t> saved_pixels;
	AGS::TextContext saved_text = {};
	Uint32 start_ticks = 0;
};
constexpr Uint32 kSys3TranslateTimeoutMs = 65000u;
constexpr int kSys3VramWidth = 640;
Sys3InjectParaBuf g_sys3_para_buf;
sys3_text::TimedLine g_sys3_timed_line;
Sys3AsyncSwap g_sys3_async_swap;
int g_sys3_last_prefetch_page = -1;
int g_sys3_last_prefetch_start = -1;
Uint32 g_sys3_last_prefetch_ticks = 0;

void sys3_cancel_async_swap()
{
	g_sys3_async_swap.active = false;
	g_sys3_async_swap.source_utf.clear();
	g_sys3_async_swap.saved_pixels.clear();
}

void sys3_reset_inject_state()
{
	sys3_cancel_async_swap();
	g_sys3_para_buf = Sys3InjectParaBuf{};
	g_sys3_timed_line = {};
	g_sys3_last_prefetch_page = -1;
	g_sys3_last_prefetch_start = -1;
	ags_android_clear_pending_menu_draws();
}

bool sys3_poll_async_swap(AGS* ags, int text_window, bool show_push)
{
	if (!g_sys3_async_swap.active || !ags)
		return false;
	if (!alicehub_sys3_is_inject_enabled() || ags->dest_screen != g_sys3_async_swap.screen ||
	    static_cast<Uint32>(SDL_GetTicks() - g_sys3_async_swap.start_ticks) >= kSys3TranslateTimeoutMs) {
		sys3_cancel_async_swap();
		return false;
	}
	bool still_running = false;
	char *tr_utf = alicehub_sys3_poll_inject(g_sys3_async_swap.source_utf.c_str(), &still_running);
	if (tr_utf && tr_utf[0] != '\0') {
		Sys3AsyncSwap swap = std::move(g_sys3_async_swap);
		g_sys3_async_swap = Sys3AsyncSwap{};
		auto pixel = swap.saved_pixels.begin();
		for (int y = swap.first_row; y < swap.end_row; ++y) {
			for (int x = 0; x < kSys3VramWidth; ++x, ++pixel) {
				// set_pixel invalidates each changed pixel on the visible screen.
				if (ags->get_pixel(swap.screen, x, y) != *pixel)
					ags->set_pixel(swap.screen, x, y, *pixel);
			}
		}
		ags->text = swap.saved_text;
		ags_android_draw_prebuilt_utf8(ags, swap.source_utf, tr_utf, false);
		if (show_push)
			ags->draw_push(text_window);
		ags->update_screen();
		std::free(tr_utf);
		return true;
	}
	std::free(tr_utf);
	if (!still_running) {
		sys3_cancel_async_swap();
	}
	return false;
}
} // namespace
#endif]=]
  "nact.cpp Android inject declarations and paragraph buffer")
alicehub_patch_replace(patched_nact_cpp
  [=[void NACT::text_wait()]=]
  [=[bool NACT::is_msgskip_active() const
{
	return msgskip && msgskip->is_activated();
}

#ifdef __ANDROID__
void NACT::flush_inject_paragraph(bool next_is_a)
{
	if (!g_sys3_para_buf.active)
		return;
	sys3_cancel_async_swap();
	Sys3InjectParaBuf para = std::move(g_sys3_para_buf);
	g_sys3_para_buf = Sys3InjectParaBuf{};

	std::string merged_utf;
	bool any_translatable = false;
	for (size_t i = 0; i < para.raw_lines.size(); ++i) {
		std::string line_utf;
		if (ags_android_decode_sys3_text(para.raw_lines[i], ags->draw_hankaku, line_utf))
			any_translatable = true;
		if (!line_utf.empty()) {
			if (!merged_utf.empty())
				merged_utf.push_back('\n');
			merged_utf.append(line_utf);
		}
	}

	bool drew_translated = false;
	bool armed_async_swap = false;
	Sys3AsyncSwap pending_swap;
	if (any_translatable && !merged_utf.empty() && alicehub_sys3_is_inject_enabled()) {
		bool skipping = is_msgskip_active();
		if (!skipping) {
			// Kick off non-blocking lookahead BEFORE checking the current paragraph so
			// current and upcoming paragraphs translate in parallel.
			prefetch_upcoming_paragraphs();
		}
		bool pending = false;
		char *tr_utf = alicehub_sys3_begin_inject(merged_utf.c_str(), skipping, &pending);
		if (!tr_utf && pending && !skipping) {
			const Uint32 join_start = SDL_GetTicks();
			bool still_running = true;
			while (alicehub_sys3_is_inject_enabled() && !terminate &&
			       static_cast<Uint32>(SDL_GetTicks() - join_start) < 75u) {
				SDL_PumpEvents();
				alicehub_sys3_idle_wait_ms(16);
				tr_utf = alicehub_sys3_poll_inject(merged_utf.c_str(), &still_running);
				if (tr_utf || !still_running)
					break;
			}
			if (static_cast<Uint32>(SDL_GetTicks() - join_start) >= 20u) {
				system3_drain_stale_taps_after_wait();
			}
			if (!tr_utf && still_running && next_is_a) {
				int sx = 0, sy = 0, ex = 0, ey = 0;
				if (ags->get_text_window_rect(text_window, &sx, &sy, &ex, &ey)) {
					// Only use live-swap when the original paragraph fits on a single page;
					// multi-page paragraphs fall through to synchronous wait so an inner
					// overflow cmd_a() can never prematurely swap the whole paragraph onto page 1.
					AGS::TextContext sim = ags->text;
					bool fits_single_page = (sim.pos.y + sim.font_size <= ey);
					for (size_t i = 1; fits_single_page && i < para.raw_lines.size(); ++i) {
						sim.newline();
						fits_single_page = (sim.pos.y + sim.font_size <= ey);
					}
					// T can move the cursor outside the text window. Raw glyphs also
					// extend past its right edge, so save the affected VRAM rows on
					// the actual target screen with one em of vertical overhang.
					const int first = std::max(0, ags->text.pos.y - sim.font_size);
					const int end = std::min(480, sim.pos.y + 2 * sim.font_size);
					if (fits_single_page && first < end) {
						pending_swap.screen = ags->dest_screen;
						pending_swap.first_row = first;
						pending_swap.end_row = end;
						pending_swap.saved_pixels.resize((end - first) * kSys3VramWidth);
						auto pixel = pending_swap.saved_pixels.begin();
						for (int y = first; y < end; ++y) {
							for (int x = 0; x < kSys3VramWidth; ++x)
								*pixel++ = ags->get_pixel(pending_swap.screen, x, y);
						}
						pending_swap.active = true;
						pending_swap.source_utf = merged_utf;
						pending_swap.saved_text = ags->text;
						pending_swap.start_ticks = SDL_GetTicks();
						armed_async_swap = true;
					}
				}
			}
			if (!tr_utf && still_running && !armed_async_swap) {
				const Uint32 wait_start = SDL_GetTicks();
				while (alicehub_sys3_is_inject_enabled() && !terminate &&
				       static_cast<Uint32>(SDL_GetTicks() - wait_start) < kSys3TranslateTimeoutMs) {
					SDL_PumpEvents();
					alicehub_sys3_idle_wait_ms(16);
					tr_utf = alicehub_sys3_poll_inject(merged_utf.c_str(), &still_running);
					if (tr_utf || !still_running)
						break;
				}
				system3_drain_stale_taps_after_wait();
			}
		}
		if (tr_utf && tr_utf[0] != '\0') {
			ags_android_draw_prebuilt_utf8(ags, merged_utf, tr_utf, para.text_wait_enb);
			drew_translated = true;
		}
		std::free(tr_utf);
	}
	if (drew_translated) {
		if (para.trailing_newline && !next_is_a) {
			if (ags->return_text_line(text_window))
				cmd_a();
		}
		return;
	}

	bool auto_page_broke = false;
	for (size_t i = 0; i < para.raw_lines.size(); ++i) {
		ags_android_draw_raw_no_inject(ags, para.raw_lines[i], armed_async_swap ? false : para.text_wait_enb);
		bool emit_nl = (i + 1 < para.raw_lines.size()) || (para.trailing_newline && !next_is_a);
		if (emit_nl) {
			if (ags->return_text_line(text_window)) {
				auto_page_broke = true;
				cmd_a();
			}
		}
	}
	if (armed_async_swap && !auto_page_broke) {
		g_sys3_async_swap = std::move(pending_swap);
	}
}

void NACT::prefetch_upcoming_paragraphs()
{
	if (!alicehub_sys3_is_prefetch_enabled() || is_msgskip_active() || !encoding)
		return;
	const uint8_t* data = sco.raw_data();
	const size_t size = sco.raw_size();
	// execute() has already fetched the opcode when it flushes a paragraph.
	// Start at the opcode so its operands never become dialogue. Jumps and
	// loads reset both scenario addresses to the destination.
	const int cur = sco.cmd_addr();
	if (!data || cur < 0 || static_cast<size_t>(cur) >= size)
		return;

	int cur_page = sco.page();
	Uint32 now_ticks = SDL_GetTicks();
	if (cur_page == g_sys3_last_prefetch_page &&
	    cur == g_sys3_last_prefetch_start &&
	    static_cast<Uint32>(now_ticks - g_sys3_last_prefetch_ticks) < 3000U) {
		return;
	}

	size_t pos = static_cast<size_t>(cur);
	const size_t limit = std::min(size, pos + static_cast<size_t>(12288));
	const size_t max_items = 32;
	std::vector<std::string> upcoming;
	upcoming.reserve(max_items);
	std::string cur_para;
	bool para_active = false;
	bool cur_translatable = false;
	bool cur_para_trailing_r = false;
	bool in_menu = false;
	std::string menu_item;
	bool menu_translatable = false;

	auto finish_para = [&]() {
		if (cur_translatable && !cur_para.empty() && upcoming.size() < max_items) {
			upcoming.push_back(std::move(cur_para));
		}
		cur_para.clear();
		para_active = false;
		cur_translatable = false;
		cur_para_trailing_r = false;
	};
	auto finish_menu = [&]() {
		if (menu_translatable && !menu_item.empty() && upcoming.size() < max_items) {
			upcoming.push_back(std::move(menu_item));
		}
		menu_item.clear();
		menu_translatable = false;
	};
	auto skip_cali = [&]() -> bool {
		int p = 1;
		while (p > 0 && pos < limit) {
			uint8_t d = data[pos++];
			if (0x80 <= d && d <= 0xbf) {
				p++;
			} else if ((0xc0 <= d && d <= 0xff) || (0x00 <= d && d <= 0x3f)) {
				if (pos >= limit) return false;
				pos++;
				p++;
			} else if (0x40 <= d && d <= 0x76) {
				p++;
			} else if (0x77 <= d && d <= 0x7e) {
				p--;
			} else if (d == 0x7f) {
				return p == 2;
			} else {
				return false;
			}
		}
		return false;
	};
	auto skip_calis = [&](int n) -> bool {
		for (int i = 0; i < n; ++i) {
			if (!skip_cali())
				return false;
		}
		return true;
	};

	const bool is_sys3 = (game_id.sys_ver == 3);
	sys3_text::TimedLine timed;
	int steps = 0;
	while (pos < limit && upcoming.size() < max_items && steps < 800) {
		steps++;
		uint8_t c = data[pos];
		if (is_message(c)) {
			size_t seg_start = pos;
			while (pos < limit && is_message(data[pos])) {
				int mbl = encoding->mblen(data[pos]);
				if (mbl <= 0 || pos + static_cast<size_t>(mbl) > limit)
					break;
				pos += static_cast<size_t>(mbl);
			}
			if (pos > seg_start) {
				std::string_view segment(reinterpret_cast<const char*>(data + seg_start), pos - seg_start);
				std::string line_utf;
				// Match message(): a timed line is its own request, even before R.
				// Inspect the actual page so the scan limit cannot split a cache key.
				if (is_sys3 && !in_menu && !para_active && pos < size && data[pos] == 'Y') {
					auto raw = timed.collect(cur_page, data, size, pos, segment,
						[&](uint8_t ch) { return encoding->mblen(ch); });
					if (!raw.empty()) {
						pos = timed.end_offset();
						if (pos > limit)
							break;
						if (ags_android_decode_sys3_text(raw, ags->draw_hankaku, line_utf))
							upcoming.push_back(std::move(line_utf));
						continue;
					}
				}
				bool tr = ags_android_decode_sys3_text(segment, ags->draw_hankaku, line_utf);
				if (in_menu) {
					if (tr) menu_translatable = true;
					menu_item.append(line_utf);
				} else {
					para_active = true;
					if (tr) cur_translatable = true;
					if (!line_utf.empty()) {
						if (!cur_para.empty() && cur_para_trailing_r)
							cur_para.push_back('\n');
						cur_para.append(line_utf);
					}
					cur_para_trailing_r = false;
				}
			} else {
				break;
			}
			continue;
		}
		pos++;
		if (c == '\'' || c == '"') {
			std::string raw_seg;
			while (pos < limit) {
				uint8_t ch = data[pos++];
				if (ch == c)
					break;
				if (ch == '\\') {
					if (pos >= limit) { pos = limit; break; }
					ch = data[pos++];
				}
				int mbl = encoding->mblen(ch);
				if (mbl <= 0) mbl = 1;
				if (pos + static_cast<size_t>(mbl - 1) > limit) { pos = limit; break; }
				raw_seg.push_back(static_cast<char>(ch));
				for (int j = 1; j < mbl; ++j)
					raw_seg.push_back(static_cast<char>(data[pos++]));
			}
			if (!raw_seg.empty()) {
				std::string line_utf;
				bool tr = ags_android_decode_sys3_text(
						std::string_view(raw_seg.data(), raw_seg.size()),
						ags->draw_hankaku, line_utf);
				if (in_menu) {
					if (tr) menu_translatable = true;
					menu_item.append(line_utf);
				} else {
					para_active = true;
					if (tr) cur_translatable = true;
					if (!line_utf.empty()) {
						if (!cur_para.empty() && cur_para_trailing_r)
							cur_para.push_back('\n');
						cur_para.append(line_utf);
					}
					cur_para_trailing_r = false;
				}
			}
			continue;
		}
		if (c == 'A') {
			finish_para();
			continue;
		}
		if (c == 'R') {
			// Match NACT::cmd_r(): a single R keeps lines in the same paragraph; a second
			// consecutive R flushes the paragraph so prefetched keys match runtime keys.
			if (para_active) {
				if (!cur_para_trailing_r) {
					cur_para_trailing_r = true;
				} else {
					finish_para();
				}
			}
			continue;
		}
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
			continue;
		}
		if (!is_sys3) {
			break;
		}
		switch (c) {
		case '$':
			finish_para();
			if (in_menu) {
				finish_menu();
				in_menu = false;
			} else {
				if (pos + 2 > limit) { pos = limit; break; }
				pos += 2;
				in_menu = true;
			}
			break;
		case ']':
		case '}':
		case 'F':
			finish_para();
			break;
		case '!': {
			finish_para();
			if (pos >= limit) { pos = limit; break; }
			uint8_t idx = data[pos++];
			if (idx >= 0xc0) {
				if (pos >= limit) { pos = limit; break; }
				pos++;
			}
			if (!skip_cali()) pos = limit;
			break;
		}
		case '{':
			finish_para();
			if (!skip_cali() || pos + 2 > limit) { pos = limit; break; }
			pos += 2;
			break;
		case '@':
			finish_para();
			pos = limit;
			break;
		case '\\':
			finish_para();
			if (pos + 2 > limit) { pos = limit; break; }
			pos += 2;
			break;
		case '&':
			finish_para();
			pos = limit;
			break;
		case '%':
		case 'G':
		case 'L':
		case 'Q':
			finish_para();
			if (!skip_cali()) pos = limit;
			break;
		case 'S':
		case 'X':
			finish_para();
			if (pos >= limit) { pos = limit; break; }
			pos++;
			break;
		case '[':
			finish_para();
			if (pos + 4 > limit) { pos = limit; break; }
			pos += 4;
			break;
		case ':':
			finish_para();
			if (!skip_cali() || pos + 4 > limit) { pos = limit; break; }
			pos += 4;
			break;
		case 'B':
			finish_para();
			if (pos >= limit) { pos = limit; break; }
			pos++;
			if (!skip_calis(6)) pos = limit;
			break;
		case 'E':
		case 'I':
			finish_para();
			if (!skip_calis(6)) pos = limit;
			break;
		case 'H':
			finish_para();
			if (pos >= limit) { pos = limit; break; }
			pos++;
			if (!skip_cali()) pos = limit;
			break;
		case 'J':
		case 'T':
		case 'U':
		case 'V':
		case 'Y':
		case 'Z':
			finish_para();
			if (!skip_calis(2)) pos = limit;
			break;
		case 'N':
			finish_para();
			if (pos >= limit) { pos = limit; break; }
			pos++;
			if (!skip_calis(2)) pos = limit;
			break;
		case 'P':
			finish_para();
			if (!skip_calis(4)) pos = limit;
			break;
		case 'W':
			finish_para();
			if (!skip_calis(3)) pos = limit;
			break;
		case 'M':
			finish_para();
			while (pos < limit && data[pos] != ':') {
				int mbl = encoding->mblen(data[pos]);
				if (mbl <= 0 || pos + static_cast<size_t>(mbl) > limit) { pos = limit; break; }
				pos += static_cast<size_t>(mbl);
			}
			if (pos < limit) pos++;
			break;
		default:
			pos = limit;
			break;
		}
	}
	finish_menu();
	finish_para();
	if (upcoming.empty())
		return;

	std::string payload;
	for (size_t i = 0; i < upcoming.size(); ++i) {
		if (i > 0)
			payload.push_back(static_cast<char>(0x1e));
		payload.append(upcoming[i]);
	}
	g_sys3_last_prefetch_page = cur_page;
	g_sys3_last_prefetch_start = cur;
	g_sys3_last_prefetch_ticks = now_ticks;
	alicehub_sys3_prefetch_batch(payload.data(), payload.size(), false);
}
#endif

void NACT::text_wait()]=]
  "NACT::is_msgskip_active and Android inject coalescing/prefetch")
alicehub_patch_replace(patched_nact_cpp
  [=[	// １コマンド実行
	uint8 cmd = sco.fetch_command();

	if(verb_obj && cmd != '[' && cmd != ':') {
		// 動詞-目的語メニューの表示
		sco.ungetd();
		cmd_open_verb();
		return;
	}]=]
  [=[	// １コマンド実行
	uint8 cmd = sco.fetch_command();

#ifdef __ANDROID__
	if (g_sys3_para_buf.active) {
		bool is_text_or_nl = (cmd == 'R' || cmd == '\'' || cmd == '"' || is_message(cmd));
		if ((verb_obj && cmd != '[' && cmd != ':') || !is_text_or_nl) {
			flush_inject_paragraph(cmd == 'A');
		}
	}
#endif

	if(verb_obj && cmd != '[' && cmd != ':') {
		// 動詞-目的語メニューの表示
		sco.ungetd();
		cmd_open_verb();
		return;
	}]=]
  "NACT::execute flush coalesced Android inject paragraph before non-text command")
alicehub_patch_replace(patched_nact_cpp
  [=[	ags->draw_text(buf, text_wait_enb);]=]
  [=[#ifdef __ANDROID__
	// Preserve script timing and msgskip positions even when an entire
	// typewriter line needs to be translated as one sentence.
	auto& timed = g_sys3_timed_line;
	const bool inject = !ags->draw_menu && alicehub_sys3_is_inject_enabled();
	bool handled = false;
	if (inject && !g_sys3_para_buf.active && game_id.sys_ver == 3 && is_message(first_byte)) {
		std::string part;
		handled = timed.take(sco.page(), sco.current_addr(), part);
		if (!handled) {
			auto raw = timed.collect(sco.page(), sco.raw_data(), sco.raw_size(), sco.current_addr(),
				buf, [&](uint8_t c) { return encoding->mblen(c); });
			if (!raw.empty()) {
				std::string line;
				char *translated = ags_android_decode_sys3_text(raw, ags->draw_hankaku, line)
					? alicehub_sys3_translate_for_inject(line.c_str(), is_msgskip_active()) : nullptr;
				timed.distribute(translated ? translated : "", line);
				std::free(translated);
				handled = timed.take(sco.page(), sco.current_addr(), part);
			}
		}
		if (handled) {
			if (!timed.translated) {
				ags_android_draw_raw_no_inject(ags, buf, text_wait_enb);
			} else if (!part.empty()) {
				// Layout is already applied to the whole line. A part can end in a word space.
				ags_android_draw_prebuilt_utf8(ags, {}, part, text_wait_enb);
			}
		}
	} else {
		timed = {};
	}
	if (!inject) {
		ags->draw_text(buf, text_wait_enb);
	} else if (!handled) {
		if (g_sys3_para_buf.active && !g_sys3_para_buf.trailing_newline && !g_sys3_para_buf.raw_lines.empty()) {
			g_sys3_para_buf.raw_lines.back().append(buf);
		} else {
			if (!g_sys3_para_buf.active) {
				g_sys3_para_buf.raw_lines.clear();
				g_sys3_para_buf.active = true;
			}
			g_sys3_para_buf.raw_lines.push_back(buf);
			g_sys3_para_buf.trailing_newline = false;
		}
		g_sys3_para_buf.text_wait_enb = text_wait_enb;
	}
#else
	ags->draw_text(buf, text_wait_enb);
#endif]=]
  "NACT::message coalesce consecutive dialogue lines for Android inject")
alicehub_patch_replace(patched_nact_cpp
  [=[void NACT::cmd_r()
{
	texthook_newline();

	TRACE("R");

	// ウィンドウの表示範囲外の場合は改ページ
	if(ags->return_text_line(text_window)) {
		cmd_a();
	}
}]=]
  [=[void NACT::cmd_r()
{
	texthook_newline();

	TRACE("R");

#ifdef __ANDROID__
	if (g_sys3_para_buf.active) {
		if (!g_sys3_para_buf.trailing_newline) {
			g_sys3_para_buf.trailing_newline = true;
			return;
		}
		flush_inject_paragraph(false);
	}
#endif

	// ウィンドウの表示範囲外の場合は改ページ
	if(ags->return_text_line(text_window)) {
		cmd_a();
	}
}]=]
  "NACT::cmd_r coalesce paragraph newlines for Android inject")
alicehub_patch_replace(patched_nact_cpp
  [=[void NACT::cmd_a()
{
	texthook_nextpage();

	TRACE("A");

	if (msgskip->skipping()) {
		if (msgskip->get_flags() & MSGSKIP_STOP_ON_CLICK && get_key())
			msgskip->activate(false);
	} else if (show_push) {
		ags->draw_push(text_window);
	}

	get_wheel();  // clear wheel input

	// キーが押されて離されるまで待機
	while (!msgskip->skipping()) {
		if(terminate) {
			return;
		}
		if (get_key() || get_wheel() < 0) {
			break;
		}
		sys_sleep(16);
	}
	sys_sleep(30);
	if (!msgskip->skipping()) {
		wait_key_release(0x1f);
	}]=]
  [=[void NACT::cmd_a()
{
#ifdef __ANDROID__
	if (g_sys3_para_buf.active)
		flush_inject_paragraph(true);
	prefetch_upcoming_paragraphs();
#endif
	texthook_nextpage();

	TRACE("A");

	if (msgskip->skipping()) {
		if (msgskip->get_flags() & MSGSKIP_STOP_ON_CLICK && get_key())
			msgskip->activate(false);
	} else if (show_push) {
		ags->draw_push(text_window);
	}

	get_wheel();  // clear wheel input

	// キーが押されて離されるまで待機
	int static_idle_iters = 0;
	bool slack_relaxed = false;
	while (!msgskip->skipping()) {
		if(terminate) {
#ifdef __ANDROID__
			sys3_cancel_async_swap();
#endif
			if (slack_relaxed)
				alicehub_sys3_set_timerslack_mode(0);
			return;
		}
		const uint64_t frames_before = alicehub_sys3_get_rendered_frame_count();
#ifdef __ANDROID__
		sys3_poll_async_swap(ags, text_window, show_push);
#endif
		if (get_key() || get_wheel() < 0) {
			break;
		}
		const bool has_async_swap =
#ifdef __ANDROID__
			g_sys3_async_swap.active;
#else
			false;
#endif
		const bool has_touch = system3_has_active_touch();
		const bool has_dirty = !SDL_RectEmpty(&ags->dirty_rect) ||
		                       alicehub_sys3_get_rendered_frame_count() != frames_before;
		if (has_dirty || has_async_swap || has_touch) {
			static_idle_iters = 0;
			if (slack_relaxed) {
				alicehub_sys3_set_timerslack_mode(0);
				slack_relaxed = false;
			}
			sys_sleep(16);
		} else if (static_idle_iters >= 4) {
			if (!slack_relaxed) {
				alicehub_sys3_set_timerslack_mode(1);
				slack_relaxed = true;
			}
			sys_sleep_interruptible(50);
		} else {
			static_idle_iters++;
			sys_sleep(16);
		}
		if (alicehub_sys3_get_rendered_frame_count() != frames_before) {
			static_idle_iters = 0;
			if (slack_relaxed) {
				alicehub_sys3_set_timerslack_mode(0);
				slack_relaxed = false;
			}
		}
	}
	if (slack_relaxed)
		alicehub_sys3_set_timerslack_mode(0);
#ifdef __ANDROID__
	sys3_cancel_async_swap();
#endif
	sys_sleep(30);
	if (!msgskip->skipping()) {
		wait_key_release(0x3f);
	}]=]
  "NACT::cmd_a flush/poll async live-swap, prefetch, and wait release on 0x3f")
alicehub_patch_replace(patched_nact_cpp
  [=[void NACT::cmd_page_jump()
{
	int next_page = cali();
	sco.page_jump(next_page, 2);

	TRACE("&%d:", next_page);
}

void NACT::cmd_page_call()
{
	int next_page = cali();
	sco.page_call(next_page);

	TRACE("%%%d:", next_page);
}]=]
  [=[void NACT::cmd_page_jump()
{
	int next_page = cali();
	sco.page_jump(next_page, 2);
#ifdef __ANDROID__
	prefetch_upcoming_paragraphs();
#endif

	TRACE("&%d:", next_page);
}

void NACT::cmd_page_call()
{
	int next_page = cali();
	sco.page_call(next_page);
#ifdef __ANDROID__
	prefetch_upcoming_paragraphs();
#endif

	TRACE("%%%d:", next_page);
}]=]
  "NACT::cmd_page_jump and cmd_page_call pre-translate upcoming scene")
alicehub_patch_replace(patched_nact_cpp
  [=[	if (selection != -1) {
		sco.jump_to(menu_items[selection].addr);
	}
	menu_items.clear();]=]
  [=[	if (selection != -1) {
		sco.jump_to(menu_items[selection].addr);
#ifdef __ANDROID__
		prefetch_upcoming_paragraphs();
#endif
	}
	menu_items.clear();]=]
  "NACT::cmd_open_menu pre-translate chosen branch")
alicehub_patch_replace(patched_nact_cpp
  [=[	sco.page_jump(next_page, next_addr);

	mako->play_music(next_music);
	return true;]=]
  [=[#ifdef __ANDROID__
	sys3_reset_inject_state();
#endif
	sco.page_jump(next_page, next_addr);
#ifdef __ANDROID__
	prefetch_upcoming_paragraphs();
#endif

	mako->play_music(next_music);
	return true;]=]
  "NACT::load clear buffered Android inject state and pre-translate loaded page")
alicehub_patch_replace(patched_nact_cpp
  [=[	delete ags;
	delete mako;
	delete msgskip;]=]
  [=[#ifdef __ANDROID__
	sys3_reset_inject_state();
#endif
	delete ags;
	delete mako;
	delete msgskip;]=]
  "NACT::~NACT clear buffered Android inject state")
alicehub_patch_replace(patched_nact_cpp
  [=[#include "nact.h"]=]
  [=[#include "nact.h"
#include "system3_modifier.h"]=]
  "nact.cpp include system3_modifier.h")
alicehub_patch_replace(patched_nact_cpp
  [=[NACT::~NACT()
{
	if (sdl_gamecontroller) {]=]
  [=[NACT::~NACT()
{
	system3_modifier_reset(nullptr);
	if (sdl_gamecontroller) {]=]
  "NACT::~NACT reset system3 modifier state")
alicehub_patch_replace(patched_nact_cpp
  [=[int NACT::mainloop()
{
	msgskip->load_from_file();

	int sleep_cnt = 0;
	while(!terminate) {
#ifdef ENABLE_DEBUGGER
		if (g_debugger && g_debugger->trapped()) {
			sco.update_cmd_addr();
			ags->update_screen();
			g_debugger->repl(0);
		}
#endif
		execute();
		// 512コマンド実行毎にSleep(10)
		if(!(sleep_cnt = (sleep_cnt + 1) & 0x1ff)) {
			sys_sleep(10);
		}
	}]=]
  [=[int NACT::mainloop()
{
	msgskip->load_from_file();
	system3_modifier_reset(this);

	int sleep_cnt = 0;
	while(!terminate) {
#ifdef ENABLE_DEBUGGER
		if (g_debugger && g_debugger->trapped()) {
			sco.update_cmd_addr();
			ags->update_screen();
			g_debugger->repl(0);
		}
#endif
		execute();
		if ((sleep_cnt & 0x3f) == 0) {
			system3_modifier_tick(this);
		}
		// 512コマンド実行毎にSleep(10)
		if(!terminate && !(sleep_cnt = (sleep_cnt + 1) & 0x1ff)) {
			sys_sleep(10);
		}
	}]=]
  "NACT::mainloop reset and throttled tick for system3 modifier")
alicehub_patch_replace(patched_nact_cpp
  [=[void NACT::sys_sleep(int ms) {
	Uint32 t0 = SDL_GetTicks();
	pump_events();
	ags->update_screen();]=]
  [=[void NACT::sys_sleep(int ms) {
	Uint32 t0 = SDL_GetTicks();
	pump_events();
	system3_modifier_tick(this);
	ags->update_screen();]=]
  "NACT::sys_sleep tick system3 modifier")
alicehub_patch_replace(patched_nact_cpp
  [=[	Uint32 dwTime = SDL_GetTicks() + text_wait_time;]=]
  [=[#ifdef __EMSCRIPTEN__
	Uint32 dwTime = SDL_GetTicks() + system3_scale_sleep_ms(text_wait_time);
#else
	Uint32 dwTime = SDL_GetTicks() + text_wait_time;
#endif]=]
  "NACT::text_wait scale duration by game speed on Emscripten")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nact.cpp" CONTENT "${patched_nact_cpp}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/nact.cpp")

# --- Patch sys/nact_sys2.cpp ---
set(orig_nact_sys2 "${src}/sys/nact_sys2.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_nact_sys2}")
file(READ "${orig_nact_sys2}" patched_nact_sys2)
# System 2 pushes FFFFh when the divisor is zero (upstream ede0439).
alicehub_patch_replace(patched_nact_sys2
  [=[			if(cali[p - 1]) {
				cali[p - 2] = cali[p - 2] / cali[p - 1];
			} else {
				cali[p - 2] = 0;
			}]=]
  [=[			if(cali[p - 1]) {
				cali[p - 2] = cali[p - 2] / cali[p - 1];
			} else {
				cali[p - 2] = 65535;
			}]=]
  "NACT_Sys2::cali returns 0xFFFF on division by zero")
alicehub_patch_replace(patched_nact_sys2
  [=[sco.skip(encoding->mblen(cmd) - 1);]=]
  [=[sco.skip(sco.safe_mblen(encoding.get(), cmd) - 1);]=]
  "NACT_Sys2 branch skip safe_mblen")
alicehub_patch_replace(patched_nact_sys2
  [=[void NACT_Sys2::cmd_m()
{
	char string[33];

	int d = sco.getd();
	if (d == '\'' || d == '"') {  // SysEng
		sco.get_syseng_string(string, sizeof(string), encoding.get(), d);
	} else {
		int p = 0;
		while(d != ':') {
			string[p++] = d;
			d = sco.getd();
		}
		string[p] = '\0';
	}]=]
  [=[void NACT_Sys2::cmd_m()
{
	std::string string;

	int d = sco.getd_checked();
	if (d == '\'' || d == '"') {  // SysEng
		string = sco.get_syseng_string_dynamic(encoding.get(), static_cast<uint8_t>(d));
	} else {
		while (d != ':') {
			string.push_back(static_cast<char>(d));
			d = sco.getd_checked();
		}
	}]=]
  "NACT_Sys2::cmd_m std::string dynamic buffer")
alicehub_patch_replace(patched_nact_sys2
  [=[	// 指定した桁数だけ出力
	char string[9];
	int p = 0;
	if(length == 0) {]=]
  [=[	if (length < 0 || length >= 9)
		return;
	// 指定した桁数だけ出力
	char string[9];
	int p = 0;
	if(length == 0) {]=]
  "NACT_Sys2::cmd_h length bounds guard")
alicehub_patch_replace(patched_nact_sys2
  [=[	// 表示する動詞のチェック
	bool chk[MAX_VERB] = {};
	int page = 0;

	for (const MenuItem& item : menu_items) {
		chk[item.verb] = true;
	}

	// メニュー項目の準備
	int id[32], index = 0;

	ags->clear_menu_window();
	ags->draw_menu = true;

	for(int i = 0; i < MAX_VERB; i++) {
		if(chk[i]) {
			ags->draw_text(caption_verb[i]);
			ags->menu.newline();
			id[index++] = i;
		}
	}
	ags->draw_menu = false;]=]
  [=[	if (menu_items.empty()) {
		sco.jump_to(sco.default_addr());
		return;
	}

	// 表示する動詞のチェック
	bool chk[MAX_VERB] = {};
	int page = 0;

	for (const MenuItem& item : menu_items) {
		if (item.verb >= 0 && item.verb < MAX_VERB)
			chk[item.verb] = true;
	}

	// メニュー項目の準備
	int id[32], index = 0;

	ags->clear_menu_window();
	ags->draw_menu = true;

	for(int i = 0; i < MAX_VERB && index < 32; i++) {
		if(chk[i]) {
			ags->draw_text(caption_verb[i]);
			ags->menu.newline();
			id[index++] = i;
		}
	}
	ags->draw_menu = false;
	if (index == 0) {
		sco.jump_to(sco.default_addr());
		menu_items.clear();
		return;
	}]=]
  "NACT_Sys2::cmd_open_verb empty menu, verb, and id[32] bounds guards")
alicehub_patch_replace(patched_nact_sys2
  [=[	for (const MenuItem& item : menu_items) {
		if (item.verb == verb) {
			chk[item.obj] = true;
			addr[item.obj] = item.addr;
		}
	}
	// 目的語がない場合
	if(chk[0]) {
		sco.jump_to(addr[0]);
		return;
	}
	// 以後、obj=0は戻るとして扱う
	chk[0] = false;
	addr[0] = sco.default_addr();

	// メニュー項目の準備
	int id[32], index = 0;

	ags->clear_menu_window();
	ags->draw_menu = true;

	for(int i = 0; i < MAX_OBJ; i++) {
		if(chk[i]) {
			ags->draw_text(caption_obj[i]);
			ags->menu.newline();
			id[index++] = i;
		}
	}]=]
  [=[	for (const MenuItem& item : menu_items) {
		if (item.verb == verb && item.obj >= 0 && item.obj < MAX_OBJ) {
			chk[item.obj] = true;
			addr[item.obj] = item.addr;
		}
	}
	// 目的語がない場合
	if(chk[0]) {
		sco.jump_to(addr[0]);
		return;
	}
	// 以後、obj=0は戻るとして扱う
	chk[0] = false;
	addr[0] = sco.default_addr();

	// メニュー項目の準備
	int id[32], index = 0;

	ags->clear_menu_window();
	ags->draw_menu = true;

	for(int i = 0; i < MAX_OBJ && index < 31; i++) {
		if(chk[i]) {
			ags->draw_text(caption_obj[i]);
			ags->menu.newline();
			id[index++] = i;
		}
	}]=]
  "NACT_Sys2::cmd_open_obj obj and id[32] bounds guards")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nact_sys2.cpp" CONTENT "${patched_nact_sys2}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/nact_sys2.cpp")

# --- Patch sys/nact_sys3.cpp ---
set(orig_nact_sys3 "${src}/sys/nact_sys3.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_nact_sys3}")
file(READ "${orig_nact_sys3}" patched_nact_sys3)
# System 3 pushes FFFFh when the divisor is zero (upstream ede0439).
alicehub_patch_replace(patched_nact_sys3
  [=[			if(cali[p - 1]) {
				cali[p - 2] = cali[p - 2] / cali[p - 1];
			} else {
				cali[p - 2] = 0;
			}]=]
  [=[			if(cali[p - 1]) {
				cali[p - 2] = cali[p - 2] / cali[p - 1];
			} else {
				cali[p - 2] = 65535;
			}]=]
  "NACT_Sys3::cali returns 0xFFFF on division by zero")
alicehub_patch_replace(patched_nact_sys3
  [=[void NACT_Sys3::cmd_m()
{
	char string[22];

	int d = sco.getd();
	if (d == '\'' || d == '"') {  // SysEng
		sco.get_syseng_string(string, sizeof(string), encoding.get(), d);
	} else {
		int p = 0;
		while(d != ':') {
			string[p++] = d;
			d = sco.getd();
		}
		string[p] = '\0';
	}]=]
  [=[void NACT_Sys3::cmd_m()
{
	std::string string;

	int d = sco.getd_checked();
	if (d == '\'' || d == '"') {  // SysEng
		string = sco.get_syseng_string_dynamic(encoding.get(), static_cast<uint8_t>(d));
	} else {
		while (d != ':') {
			string.push_back(static_cast<char>(d));
			d = sco.getd_checked();
		}
	}]=]
  "NACT_Sys3::cmd_m std::string dynamic buffer")
alicehub_patch_replace(patched_nact_sys3
  [=[	} else if(tvar_index == 31) {
		sco.open(string);
	} else if(tvar_index == 32) {
		ags->set_cg_file(string);
	} else if(tvar_index == 33) {
		mako->amus.open(string);
		strcpy(string + strlen(string) - 3, "MDA");
		mako->mda.open(string);
	} else if(tvar_index == 34) {
		// mako->amse.open(string);
	}]=]
  [=[	} else if(tvar_index == 31) {
		sco.open(encoding->toUtf8(string).c_str());
	} else if(tvar_index == 32) {
		ags->set_cg_file(encoding->toUtf8(string).c_str());
	} else if(tvar_index == 33) {
		mako->stop_music();
		std::string utf8_name = encoding->toUtf8(string);
		mako->amus.open(utf8_name.c_str());
		if (utf8_name.size() >= 3) {
			utf8_name.replace(utf8_name.size() - 3, 3, "MDA");
		}
		mako->mda.open(utf8_name.c_str());
	} else if(tvar_index == 34) {
		mako->amse.open(encoding->toUtf8(string).c_str());
	}]=]
  "System 3 UTF-8 cmd_m filename, stop_music on amus switch, and amse open patch")
alicehub_patch_replace(patched_nact_sys3
  [=[		case 232:
			if(ags->screen_height != (param ? 480 : 400)) {
				// TODO: fix
				// SendMessage(g_hwnd, WM_USER + 2, param ? 480 : 400, 0);
				ags->screen_height = param ? 480 : 400;
			}
			break;]=]
  [=[		case 232:
			if(ags->screen_height != (param ? 480 : 400)) {
				ags->screen_height = param ? 480 : 400;
				ags->window_height = ags->screen_height;
				ags->invalidate_screen(0, 0, ags->screen_width, ags->screen_height);
			}
			break;]=]
  "System 3 Y 232 480p screen height resize")
alicehub_patch_replace(patched_nact_sys3
  [=[		case 254:
			RND = (game_id.is(GameId::YAKATA3_CD) || game_id.is(GameId::YAKATA3_FD) || game_id.is(GameId::NINGYO)) ? 1 : 0;
			break;]=]
  [=[		case 254:
			RND = (game_id.is(GameId::YAKATA3_CD) || game_id.is(GameId::YAKATA3_FD) || game_id.is(GameId::NINGYO) || ((game_id.is(GameId::PROG_CD) || game_id.is(GameId::MUGEN)) && mako->is_cd_available())) ? 1 : 0;
			break;]=]
  "System 3 Prostudent G CD-DA Y254 patch")
alicehub_patch_replace(patched_nact_sys3
  [=[		case 3:
			if(param == 10000) {
				wait_keydown = false;
			} else if(param == 10001) {
				wait_keydown = true;
			} else {
				Uint32 dwTime = SDL_GetTicks() + param * 1000 / 60;
				for(;;) {
					if(terminate) {
						return;
					}
					RND = get_key();
					if(RND && wait_keydown) {
						break;
					}
					if(dwTime <= SDL_GetTicks()) {
						break;
					}
					sys_sleep(16);
				}
			}
			break;]=]
  [=[		case 3:
			if(param == 10000) {
				wait_keydown = false;
			} else if(param == 10001) {
				wait_keydown = true;
			} else {
				Uint32 wait_ms = static_cast<Uint32>(param) * 1000 / 60;
				Uint32 dwTime = SDL_GetTicks() + wait_ms;
				uint8 latched_key = 0;
				for(;;) {
					if(terminate) {
						return;
					}
					RND = get_key();
					if(RND) {
						latched_key = RND;
						if(wait_keydown) {
							break;
						}
					}
					Uint32 now = SDL_GetTicks();
					if(SDL_TICKS_PASSED(now, dwTime)) {
						if(!RND && param <= 2) {
							RND = latched_key;
						}
						break;
					}
					Uint32 remaining = dwTime - now;
					sys_sleep(remaining < 16 ? static_cast<int>(remaining) : 16);
				}
			}
			break;]=]
  "System 3 Y 3 accurate wait, wrap safety, and short-poll tap latching")
alicehub_patch_replace(patched_nact_sys3
  [=[	if(cmd == 0) {
		for(int i = 0; i < 20; i++) {
			var[21 + i] = var_stack[index - 1][i];
		}
		for(int i = 0; i < 10; i++) {
			tvar[i] = tvar_stack[index - 1][i];
		}
	} else {
		for(int i = 0; i < 20; i++) {
			var_stack[index - 1][i] = var[21 + i];
		}
		for(int i = 0; i< 10; i++) {
			tvar_stack[index - 1][i] = tvar[i];
		}
	}]=]
  [=[	if (index < 1 || index > 30)
		return;
	if(cmd == 0) {
		for(int i = 0; i < 20; i++) {
			var[21 + i] = var_stack[index - 1][i];
		}
		for(int i = 0; i < 10; i++) {
			tvar[i] = tvar_stack[index - 1][i];
		}
	} else {
		for(int i = 0; i < 20; i++) {
			var_stack[index - 1][i] = var[21 + i];
		}
		for(int i = 0; i < 10; i++) {
			tvar_stack[index - 1][i] = tvar[i];
		}
	}]=]
  "NACT_Sys3::cmd_v var_stack bounds guard")
alicehub_patch_replace(patched_nact_sys3
  [=[				M_X = (x < 0) ? x : (x > 639) ? 639 : x;]=]
  [=[				M_X = (x < 0) ? 0 : (x > 639) ? 639 : x;]=]
  "NACT_Sys3 Y 70,2 clamp negative M_X to 0")
alicehub_patch_replace(patched_nact_sys3
  [=[				ags->draw_text(tvar[param - 1]);
				int padlen = cmd - 220 - encoding->mbslen(tvar[param - 1]);
				if (padlen > 0) {
					char pad[10] = "         ";
					pad[padlen] = '\0';
					ags->draw_text(pad);
				}]=]
  [=[				if (param < 1 || param > MAX_STRVAR)
					break;
				ags->draw_text(tvar[param - 1]);
				int padlen = cmd - 220 - encoding->mbslen(tvar[param - 1]);
				if (padlen > 0) {
					if (padlen > 9) padlen = 9;
					char pad[10] = "         ";
					pad[padlen] = '\0';
					ags->draw_text(pad);
				}]=]
  "NACT_Sys3 Y 221..229 tvar bounds guard")
alicehub_patch_replace(patched_nact_sys3
  [=[	// 表示する動詞のチェック
	bool chk[MAX_VERB] = {};
	int page = 0;

	for (const MenuItem& item : menu_items) {
		chk[item.verb] = true;
	}

	// メニュー項目の準備
	int id[32], index = 0;

	ags->clear_menu_window();
	ags->draw_menu = true;

	for(int i = 0; i < MAX_VERB; i++) {
		if(chk[i]) {
			ags->draw_text(caption_verb[i]);
			ags->menu.newline();
			id[index++] = i;
		}
	}
	ags->draw_menu = false;]=]
  [=[	if (menu_items.empty()) {
		sco.jump_to(sco.default_addr());
		return;
	}

	// 表示する動詞のチェック
	bool chk[MAX_VERB] = {};
	int page = 0;

	for (const MenuItem& item : menu_items) {
		if (item.verb >= 0 && item.verb < MAX_VERB)
			chk[item.verb] = true;
	}

	// メニュー項目の準備
	int id[32], index = 0;

	ags->clear_menu_window();
	ags->draw_menu = true;

	for(int i = 0; i < MAX_VERB && index < 32; i++) {
		if(chk[i]) {
			ags->draw_text(caption_verb[i]);
			ags->menu.newline();
			id[index++] = i;
		}
	}
	ags->draw_menu = false;
	if (index == 0) {
		sco.jump_to(sco.default_addr());
		menu_items.clear();
		return;
	}]=]
  "NACT_Sys3::cmd_open_verb empty menu, verb, and id[32] bounds guards")
alicehub_patch_replace(patched_nact_sys3
  [=[	for (const MenuItem& item : menu_items) {
		if (item.verb == verb) {
			chk[item.obj] = true;
			addr[item.obj] = item.addr;
		}
	}
	// 目的語がない場合
	if(chk[0]) {
		sco.jump_to(addr[0]);
		return;
	}
	// 以後、obj=0は戻るとして扱う
	chk[0] = false;
	addr[0] = sco.default_addr();

	// メニュー項目の準備
	int id[32], index = 0;

	ags->clear_menu_window();
	ags->draw_menu = true;

	for(int i = 0; i < MAX_OBJ; i++) {
		if(chk[i]) {
			ags->draw_text(caption_obj[i]);
			ags->menu.newline();
			id[index++] = i;
		}
	}]=]
  [=[	for (const MenuItem& item : menu_items) {
		if (item.verb == verb && item.obj >= 0 && item.obj < MAX_OBJ) {
			chk[item.obj] = true;
			addr[item.obj] = item.addr;
		}
	}
	// 目的語がない場合
	if(chk[0]) {
		sco.jump_to(addr[0]);
		return;
	}
	// 以後、obj=0は戻るとして扱う
	chk[0] = false;
	addr[0] = sco.default_addr();

	// メニュー項目の準備
	int id[32], index = 0;

	ags->clear_menu_window();
	ags->draw_menu = true;

	for(int i = 0; i < MAX_OBJ && index < 31; i++) {
		if(chk[i]) {
			ags->draw_text(caption_obj[i]);
			ags->menu.newline();
			id[index++] = i;
		}
	}]=]
  "NACT_Sys3::cmd_open_obj obj and id[32] bounds guards")
alicehub_patch_replace(patched_nact_sys3
  [=[	case GameId::TOUSHIN2:
	case GameId::NISE_NAGURI:
		return new NACT_Toushin2(config, game_id);]=]
  [=[	case GameId::TOUSHIN2:
		return new NACT_Toushin2(config, game_id);
	case GameId::NISE_NAGURI:
		return create_patton(config, game_id);]=]
  "NACT_Sys3::create Nise Naguri uses its own commands (upstream 4aec5db)")
alicehub_patch_replace(patched_nact_sys3
  [=[// static
NACT_Sys3* NACT_Sys3::create(]=]
  [=[NACT_Sys3* create_patton(const Config& config, const GameId& game_id);

// static
NACT_Sys3* NACT_Sys3::create(]=]
  "Declare create_patton (upstream 4aec5db)")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nact_sys3.cpp" CONTENT "${patched_nact_sys3}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/nact_sys3.cpp")

# --- Patch sys/ags_text.cpp ---
set(orig_ags_text "${src}/sys/ags_text.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_ags_text}")
file(READ "${orig_ags_text}" patched_ags_text)
alicehub_patch_replace(patched_ags_text
  [=[	case u'｝': return u'}';
	case u'~': return u'～';]=]
  [=[	case u'｝': return u'}';
	case u'～': return u'~';]=]
  "AGS convert_to_hankaku tilde mapping")
alicehub_patch_replace(patched_ags_text
  [=[#include "encoding.h"
#include "texthook.h"

namespace {]=]
  [=[#include "encoding.h"
#include "fileio.h"
#include "texthook.h"
#include <string.h>
#include <unordered_map>
#include <vector>
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
#include <cstdlib>
#include "translated_text.h"
extern "C" {
bool alicehub_sys3_is_inject_enabled(void);
char *alicehub_sys3_translate_for_inject(const char *utf8, bool cache_only);
#ifdef __ANDROID__
void alicehub_sys3_prefetch_batch(const char *payload_utf8, size_t len, bool blocking);
#endif
}
bool ags_android_decode_sys3_text(std::string_view raw, bool hankaku, std::string& out_utf8);
#endif

namespace {

struct CachedTtfGlyph {
	int w = 0;
	int h = 0;
	int miny = 0;
	int maxy = 0;
	int advance = 0;
	std::vector<uint8_t> pixels;
};

constexpr size_t MAX_TTF_GLYPH_CACHE_ENTRIES = 4096;
std::unordered_map<uint64_t, CachedTtfGlyph> g_ttf_glyph_cache;
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
std::unordered_map<int, TTF_Font*> g_android_cjk_fallback_fonts;
struct PendingMenuDraw {
	int pos_x = 0;
	int pos_y = 0;
	int font_size = 16;
	uint8 font_color = 0;
	bool draw_hankaku = false;
	bool continues_line = false;
	std::string raw_string;
	std::string decoded_utf8;
};
std::vector<PendingMenuDraw> g_pending_menu_draws;
thread_local bool g_prebuilt_utf8_mode = false;
thread_local bool g_bypass_inject_mode = false;
thread_local bool g_replay_menu_cache_only = false;

TTF_Font* get_android_cjk_fallback_font(int font_size)
{
	auto it = g_android_cjk_fallback_fonts.find(font_size);
	if (it != g_android_cjk_fallback_fonts.end())
		return it->second;
	TTF_Font* fb = nullptr;
#ifdef __ANDROID__
	static const char* kFallbackPaths[] = {
		"/system/fonts/NotoSansCJK-Regular.ttc",
		"/system/fonts/NotoSansSC-Regular.otf",
		"/system/fonts/NotoSansSC-VF.ttf",
		"/system/fonts/NotoSansHans-Regular.otf",
		"/system/fonts/SourceHanSansCN-Regular.otf",
		"/system/fonts/MiSans-Regular.ttf",
		"/system/fonts/HarmonyOS_Sans_SC_Regular.ttf",
		"/system/fonts/DroidSansFallback.ttf",
	};
	for (const char* path : kFallbackPaths) {
		fb = TTF_OpenFont(path, font_size);
		if (fb)
			break;
	}
#elif defined(ALICEHUB_OHOS)
	static const char* kOhosFallbackPaths[] = {
		"/system/fonts/HarmonyOS_Sans_SC.ttf",
		"/system/fonts/HarmonyOS_Sans_SC_Regular.ttf",
		"/system/fonts/NotoSansCJK-Regular.ttc",
	};
	for (const char* path : kOhosFallbackPaths) {
		fb = TTF_OpenFont(path, font_size);
		if (fb)
			break;
	}
#endif
	if (!fb) {
		if (SDL_RWops* rw = open_resource("HanaMinA.ttf", "fonts")) {
			fb = TTF_OpenFontRW(rw, 1, font_size);
		}
	}
	g_android_cjk_fallback_fonts.emplace(font_size, fb);
	return fb;
}

void append_utf8_cp(std::string& out, uint32_t cp)
{
	if (cp <= 0x7f) {
		out.push_back(static_cast<char>(cp));
	} else if (cp <= 0x7ff) {
		out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
		out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
	} else if (cp <= 0xffff) {
		out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
		out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
		out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
	} else if (cp <= 0x10ffff) {
		out.push_back(static_cast<char>(0xf0 | (cp >> 18)));
		out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
		out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
		out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
	}
}

uint32_t combine_voiced_kana(uint32_t prev, uint32_t mark)
{
	if (mark == 0x309b || mark == 0xff9e) { // ゛ / ﾞ
		if ((prev >= 0x304b && prev <= 0x3061 && (prev & 1) == 1) || // か..ち
		    (prev >= 0x3064 && prev <= 0x3068 && (prev & 1) == 0) || // つ..と
		    (prev >= 0x306f && prev <= 0x307b && (prev - 0x306f) % 3 == 0) || // は..ほ
		    (prev >= 0x30ab && prev <= 0x30c1 && (prev & 1) == 1) || // カ..チ
		    (prev >= 0x30c4 && prev <= 0x30c8 && (prev & 1) == 0) || // ツ..ト
		    (prev >= 0x30cf && prev <= 0x30db && (prev - 0x30cf) % 3 == 0)) { // ハ..ホ
			return prev + 1;
		}
		if (prev == 0x3046) return 0x3094; // う -> ゔ
		if (prev == 0x30a6) return 0x30f4; // ウ -> ヴ
	} else if (mark == 0x309c || mark == 0xff9f) { // ゜ / ﾟ
		if ((prev >= 0x306f && prev <= 0x307b && (prev - 0x306f) % 3 == 0) ||
		    (prev >= 0x30cf && prev <= 0x30db && (prev - 0x30cf) % 3 == 0)) {
			return prev + 2;
		}
	}
	return 0;
}

bool has_translatable_cp(const std::vector<uint32_t>& cps)
{
	for (uint32_t cp : cps) {
		if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
		    (cp >= 0xff21 && cp <= 0xff3a) || (cp >= 0xff41 && cp <= 0xff5a) ||
		    (cp >= 0x3041 && cp <= 0x3096) || (cp >= 0x30a1 && cp <= 0x30fa) ||
		    (cp >= 0xff66 && cp <= 0xff9d) ||
		    (cp >= 0x4e00 && cp <= 0x9fff) || (cp >= 0x3400 && cp <= 0x4dbf) ||
		    (cp >= 0xf900 && cp <= 0xfaff) || (cp >= 0x20000 && cp <= 0x2fa1f) ||
		    (cp >= 0x00c0 && cp <= 0x024f) || (cp >= 0x0400 && cp <= 0x04ff) ||
		    (cp >= 0xac00 && cp <= 0xd7af)) {
			return true;
		}
	}
	return false;
}

int decode_utf8_next(std::string_view& sv)
{
	if (sv.empty())
		return 0;
	unsigned char b0 = static_cast<unsigned char>(sv[0]);
	if (b0 < 0x80) {
		sv.remove_prefix(1);
		return b0;
	}
	if ((b0 & 0xe0) == 0xc0 && sv.size() >= 2 &&
	    (static_cast<unsigned char>(sv[1]) & 0xc0) == 0x80) {
		int cp = ((b0 & 0x1f) << 6) | (static_cast<unsigned char>(sv[1]) & 0x3f);
		sv.remove_prefix(2);
		return cp;
	}
	if ((b0 & 0xf0) == 0xe0 && sv.size() >= 3 &&
	    (static_cast<unsigned char>(sv[1]) & 0xc0) == 0x80 &&
	    (static_cast<unsigned char>(sv[2]) & 0xc0) == 0x80) {
		int cp = ((b0 & 0x0f) << 12) |
		         ((static_cast<unsigned char>(sv[1]) & 0x3f) << 6) |
		         (static_cast<unsigned char>(sv[2]) & 0x3f);
		sv.remove_prefix(3);
		return cp;
	}
	if ((b0 & 0xf8) == 0xf0 && sv.size() >= 4 &&
	    (static_cast<unsigned char>(sv[1]) & 0xc0) == 0x80 &&
	    (static_cast<unsigned char>(sv[2]) & 0xc0) == 0x80 &&
	    (static_cast<unsigned char>(sv[3]) & 0xc0) == 0x80) {
		int cp = ((b0 & 0x07) << 18) |
		         ((static_cast<unsigned char>(sv[1]) & 0x3f) << 12) |
		         ((static_cast<unsigned char>(sv[2]) & 0x3f) << 6) |
		         (static_cast<unsigned char>(sv[3]) & 0x3f);
		sv.remove_prefix(4);
		return cp;
	}
	sv.remove_prefix(1);
	return '?';
}
#endif

#ifdef __EMSCRIPTEN__
std::unordered_map<int, TTF_Font*> g_emscripten_cjk_fallback_fonts;
long g_emscripten_noto_sc_face_idx = -1;

TTF_Font* get_emscripten_cjk_fallback_font(int font_size)
{
	auto it = g_emscripten_cjk_fallback_fonts.find(font_size);
	if (it != g_emscripten_cjk_fallback_fonts.end())
		return it->second;
	TTF_Font* fb = nullptr;
	const char* noto_path = "/fonts/NotoSansCJK-Regular.ttc";
	if (g_emscripten_noto_sc_face_idx >= 0) {
		fb = TTF_OpenFontIndex(noto_path, font_size, g_emscripten_noto_sc_face_idx);
	} else if (TTF_Font* probe = TTF_OpenFontIndex(noto_path, font_size, 0)) {
		long best_idx = 0;
		bool best_is_mono = false;
		long faces = TTF_FontFaces(probe);
		for (long i = 0; i < faces; ++i) {
			TTF_Font* cand = (i == 0) ? probe : TTF_OpenFontIndex(noto_path, font_size, i);
			if (!cand)
				continue;
			const char* fam = TTF_FontFaceFamilyName(cand);
			bool is_sc = fam && (strstr(fam, " SC") != nullptr || strstr(fam, "CN") != nullptr);
			bool is_mono = is_sc && strstr(fam, "Mono") != nullptr;
			if (is_mono) {
				if (cand != probe) {
					TTF_CloseFont(probe);
					probe = cand;
				}
				best_idx = i;
				best_is_mono = true;
				break;
			}
			if (is_sc && best_idx == 0)
				best_idx = i;
			if (cand != probe)
				TTF_CloseFont(cand);
		}
		if (!best_is_mono && best_idx > 0) {
			if (TTF_Font* sc = TTF_OpenFontIndex(noto_path, font_size, best_idx)) {
				TTF_CloseFont(probe);
				probe = sc;
			}
		}
		g_emscripten_noto_sc_face_idx = best_idx;
		fb = probe;
	}
	if (!fb) {
		if (SDL_RWops* rw = open_resource("HanaMinA.ttf", "fonts"))
			fb = TTF_OpenFontRW(rw, 1, font_size);
	}
	g_emscripten_cjk_fallback_fonts.emplace(font_size, fb);
	return fb;
}
#endif

const CachedTtfGlyph& get_cached_ttf_glyph(TTF_Font* font, int font_size, uint32_t code, bool aa, bool prefer_cjk_fallback = false)
{
	const uint64_t key = (static_cast<uint64_t>(prefer_cjk_fallback ? 1 : 0) << 41) |
	                     (static_cast<uint64_t>(font_size & 0xff) << 33) |
	                     (static_cast<uint64_t>(aa ? 1 : 0) << 32) |
	                     static_cast<uint64_t>(code);
	auto it = g_ttf_glyph_cache.find(key);
	if (it != g_ttf_glyph_cache.end())
		return it->second;

	if (g_ttf_glyph_cache.size() >= MAX_TTF_GLYPH_CACHE_ENTRIES)
		g_ttf_glyph_cache.clear();

	CachedTtfGlyph g;
	TTF_Font* use_font = font;
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
	if (code >= 0x80) {
		if (prefer_cjk_fallback) {
			if (TTF_Font* fb = get_android_cjk_fallback_font(font_size)) {
				if (TTF_GlyphIsProvided32(fb, code))
					use_font = fb;
			}
		}
#ifdef __ANDROID__
		else if (use_font && !TTF_GlyphIsProvided32(use_font, code)) {
			if (TTF_Font* fb = get_android_cjk_fallback_font(font_size)) {
				if (TTF_GlyphIsProvided32(fb, code))
					use_font = fb;
			}
		}
#endif
	}
#elif defined(__EMSCRIPTEN__)
	if (code >= 0x80 && use_font && !TTF_GlyphIsProvided32(use_font, code)) {
		if (TTF_Font* fb = get_emscripten_cjk_fallback_font(font_size)) {
			if (TTF_GlyphIsProvided32(fb, code))
				use_font = fb;
		}
	}
#endif
	if (use_font) {
		SDL_Color white = {0xff, 0xff, 0xff, 0xff};
		SDL_Color black = {0, 0, 0, 0xff};
		SDL_Surface* fs = aa
			? TTF_RenderGlyph32_Shaded(use_font, code, white, black)
			: TTF_RenderGlyph32_Solid(use_font, code, white);
		if (fs) {
			if (fs->w > 0 && fs->h > 0 && fs->pixels) {
				g.w = fs->w;
				g.h = fs->h;
				g.pixels.resize(static_cast<size_t>(g.w) * static_cast<size_t>(g.h));
				for (int y = 0; y < g.h; ++y) {
					memcpy(g.pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(g.w),
					       static_cast<const uint8_t*>(fs->pixels) + static_cast<size_t>(fs->pitch) * static_cast<size_t>(y),
					       static_cast<size_t>(g.w));
				}
			}
			SDL_FreeSurface(fs);
		}
		int miny = 0, maxy = 0, advance = 0;
		if (TTF_GlyphMetrics32(use_font, code, NULL, NULL, &miny, &maxy, &advance) == 0) {
			g.miny = miny;
			g.maxy = maxy;
			g.advance = advance;
		}
	}
	auto res = g_ttf_glyph_cache.emplace(key, std::move(g));
	return res.first->second;
}

struct Pc98BitmapFont {
	static constexpr int WIDTH = 2048;
	static constexpr int HEIGHT = 2048;
	static constexpr int ROW_BYTES = WIDTH / 8;
	bool loaded = false;
	bool is_gb2312 = false;
	std::vector<uint8_t> bits;

	bool pixel(int x, int y) const {
		if (x < 0 || x >= WIDTH || y < 0 || y >= HEIGHT)
			return false;
		return (bits[static_cast<size_t>(y) * ROW_BYTES + (x >> 3)] & (0x80 >> (x & 7))) != 0;
	}
};

Pc98BitmapFont g_pc98_font;

uint16_t rd_le16(const uint8_t* p) {
	return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t rd_le32(const uint8_t* p) {
	return static_cast<uint32_t>(p[0]) |
	       (static_cast<uint32_t>(p[1]) << 8) |
	       (static_cast<uint32_t>(p[2]) << 16) |
	       (static_cast<uint32_t>(p[3]) << 24);
}

bool is_utf8_encoding_name(const char* enc) {
	if (!enc)
		return false;
	auto eq_ci = [](const char* a, const char* b) {
		while (*a && *b) {
			unsigned char ca = static_cast<unsigned char>(*a++);
			unsigned char cb = static_cast<unsigned char>(*b++);
			if (ca >= 'A' && ca <= 'Z') ca += 'a' - 'A';
			if (cb >= 'A' && cb <= 'Z') cb += 'a' - 'A';
			if (ca != cb) return false;
		}
		return *a == '\0' && *b == '\0';
	};
	return eq_ci(enc, "UTF-8") || eq_ci(enc, "UTF8");
}

bool pc98_cell_nonempty(int cx, int ry) {
	int gx = cx * 16;
	int gy = ry * 16;
	for (int dy = 0; dy < 16; dy++) {
		size_t row_off = static_cast<size_t>(gy + dy) * Pc98BitmapFont::ROW_BYTES + (gx >> 3);
		if (g_pc98_font.bits[row_off] != 0 || g_pc98_font.bits[row_off + 1] != 0)
			return true;
	}
	return false;
}

bool ank_to_zenkaku_jis(uint8_t b, bool is_gb2312, int& j1, int& j2) {
	if (b == 0x20) {
		j1 = 0x21;
		j2 = 0x21;
		return true;
	}
	if (b >= 0x21 && b <= 0x7e) {
		if (is_gb2312 ||
		    (b >= '0' && b <= '9') ||
		    (b >= 'A' && b <= 'Z') ||
		    (b >= 'a' && b <= 'z')) {
			j1 = 0x23;
			j2 = b;
			return true;
		}
		return false;
	}
	switch (b) {
	case 0xa1: j1 = 0x21; j2 = 0x23; return true; // 。
	case 0xa2: j1 = 0x21; j2 = is_gb2312 ? 0x38 : 0x56; return true; // 「
	case 0xa3: j1 = 0x21; j2 = is_gb2312 ? 0x39 : 0x57; return true; // 」
	case 0xa4: j1 = 0x21; j2 = 0x22; return true; // 、
	case 0xa5: j1 = 0x21; j2 = is_gb2312 ? 0x24 : 0x26; return true; // ・ / ·
	default: break;
	}
	if (b >= 0xa6 && b <= 0xdf) {
		static const uint16_t kana_jis[58] = {
			0x2472, 0x2421, 0x2423, 0x2425, 0x2427, 0x2429, 0x2463, 0x2465,
			0x2467, 0x2443, 0x213c, 0x2422, 0x2424, 0x2426, 0x2428, 0x242a,
			0x242b, 0x242d, 0x242f, 0x2431, 0x2433, 0x2435, 0x2437, 0x2439,
			0x243b, 0x243d, 0x243f, 0x2441, 0x2444, 0x2446, 0x2448, 0x244a,
			0x244b, 0x244c, 0x244d, 0x244e, 0x244f, 0x2452, 0x2455, 0x2458,
			0x245b, 0x245e, 0x245f, 0x2460, 0x2461, 0x2462, 0x2464, 0x2466,
			0x2468, 0x2469, 0x246a, 0x246b, 0x246c, 0x246d, 0x246f, 0x2473,
			0x212b, 0x212c,
		};
		uint16_t jis = kana_jis[b - 0xa6];
		j1 = jis >> 8;
		j2 = jis & 0xff;
		return true;
	}
	return false;
}

void draw_pc98_glyph(uint8_t (*vram)[640], int dest_x, int dest_y,
                     int src_x, int src_y, int src_w, int src_h,
                     int dst_w, int dst_h, uint8 color) {
	if (dst_w <= 0 || dst_h <= 0)
		return;
	const int y0 = std::max(0, -dest_y);
	const int y1 = std::min(dst_h, 480 - dest_y);
	const int x0 = std::max(0, -dest_x);
	const int x1 = std::min(dst_w, 640 - dest_x);
	if (y0 >= y1 || x0 >= x1)
		return;
	if (dst_w == src_w && dst_h == src_h &&
	    src_x >= 0 && src_x + src_w <= Pc98BitmapFont::WIDTH &&
	    src_y >= 0 && src_y + src_h <= Pc98BitmapFont::HEIGHT &&
	    (src_x & 7) == 0 && (src_w == 8 || src_w == 16)) {
		const uint8_t* bits = g_pc98_font.bits.data();
		const int byte_col = src_x >> 3;
		for (int y = y0; y < y1; y++) {
			const uint8_t* row_bits = bits + static_cast<size_t>(src_y + y) * Pc98BitmapFont::ROW_BYTES + byte_col;
			uint8_t* dst_row = &vram[dest_y + y][dest_x];
			if (src_w == 16) {
				uint16_t mask = (static_cast<uint16_t>(row_bits[0]) << 8) | row_bits[1];
				if (!mask)
					continue;
				for (int x = x0; x < x1; x++) {
					if (mask & (0x8000u >> x))
						dst_row[x] = color;
				}
			} else {
				uint8_t mask = row_bits[0];
				if (!mask)
					continue;
				for (int x = x0; x < x1; x++) {
					if (mask & (0x80u >> x))
						dst_row[x] = color;
				}
			}
		}
		return;
	}
	for (int y = y0; y < y1; y++) {
		int sy = src_y + (y * src_h) / dst_h;
		uint8_t* dst_row = &vram[dest_y + y][dest_x];
		for (int x = x0; x < x1; x++) {
			int sx = src_x + (x * src_w) / dst_w;
			if (g_pc98_font.pixel(sx, sy))
				dst_row[x] = color;
		}
	}
}

bool gaiji_has_bitmap(const uint8_t bitmap[32]) {
	for (int i = 0; i < 32; i++) {
		if (bitmap[i] != 0)
			return true;
	}
	return false;
}]=]
  "AGS PC-98 FONT.bmp helpers")
alicehub_patch_replace(patched_ags_text
  [=[	uint8 antialias_cache[256*7];
	if (antialias)
		memset(antialias_cache, 0, 256);

	TextContext& ctx = draw_menu ? menu : text;]=]
  [=[	static uint8 antialias_cache[256 * 7];
	static SDL_Color antialias_pal_snap[256];
	static int antialias_last_color = -1;
	TextContext& ctx = draw_menu ? menu : text;
	if (antialias) {
		if (antialias_last_color != static_cast<int>(ctx.font_color) ||
		    memcmp(antialias_pal_snap, screen_palette->colors, sizeof(antialias_pal_snap)) != 0) {
			memset(antialias_cache, 0, 256);
			memcpy(antialias_pal_snap, screen_palette->colors, sizeof(antialias_pal_snap));
			antialias_last_color = static_cast<int>(ctx.font_color);
		}
	}]=]
  "AGS::draw_text persist antialias_cache across calls")
alicehub_patch_replace(patched_ags_text
  [=[	TTF_Font* font = NULL;
	switch (ctx.font_size) {
	case 16: font = hFont16; break;
	case 24: font = hFont24; break;
	case 32: font = hFont32; break;
	case 48: font = hFont48; break;
	case 64: font = hFont64; break;
	}]=]
  [=[#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
	std::string injected_utf8_storage;
	bool draw_utf8 = false;
	if (g_prebuilt_utf8_mode) {
		draw_utf8 = true;
	} else if (!g_bypass_inject_mode && alicehub_sys3_is_inject_enabled() && g_nact && g_nact->encoding) {
		std::string src_utf;
		bool translatable = ags_android_decode_sys3_text(string, draw_hankaku, src_utf);
		if (draw_menu && !g_replay_menu_cache_only) {
			// Queue non-translatable fragments too. The width of a translated
			// label is unknown until replay, so a numeric suffix must follow it.
			if (string.empty())
				return;
			auto *prev = g_pending_menu_draws.empty() ? nullptr : &g_pending_menu_draws.back();
			bool same_line = prev && prev->pos_y == menu.pos.y && prev->pos_x == menu.pos.x;
			if (same_line && translatable && !prev->decoded_utf8.empty() &&
			    prev->font_size == menu.font_size && prev->font_color == menu.font_color &&
			    prev->draw_hankaku == draw_hankaku) {
				prev->raw_string.append(string);
				prev->decoded_utf8.append(src_utf);
			} else {
				PendingMenuDraw item;
				item.pos_x = menu.pos.x;
				item.pos_y = menu.pos.y;
				item.font_size = menu.font_size;
				item.font_color = menu.font_color;
				item.draw_hankaku = draw_hankaku;
				item.continues_line = same_line;
				item.raw_string.assign(string);
				if (translatable)
					item.decoded_utf8 = std::move(src_utf);
				g_pending_menu_draws.push_back(std::move(item));
			}
			return;
		} else if (translatable && !src_utf.empty()) {
			bool cache_only = g_replay_menu_cache_only || (!draw_menu && g_nact->is_msgskip_active());
			char *tr_utf = alicehub_sys3_translate_for_inject(src_utf.c_str(), cache_only);
			if (tr_utf && tr_utf[0] != '\0') {
				injected_utf8_storage = sys3_text::restore_spacing(src_utf, tr_utf);
				string = injected_utf8_storage;
				draw_utf8 = true;
			}
			std::free(tr_utf);
		}
	}
#endif
	if (g_pc98_font.loaded && !is_utf8_encoding_name(g_nact->game_id.encoding)
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
	    && !draw_utf8
#endif
	) {
		const int size = ctx.font_size > 0 ? ctx.font_size : 16;
		const int half_size = std::max(1, size / 2);
		const int base_y = ctx.pos.y;
		while (!string.empty()) {
			const char* ch_start = string.data();
			uint8_t b1 = static_cast<uint8_t>(string[0]);
			bool is_space = (b1 == ' ');
			if (((b1 >= 0x81 && b1 <= 0x9f) || (b1 >= 0xe0 && b1 <= 0xfc)) && string.size() >= 2) {
				uint8_t b2 = static_cast<uint8_t>(string[1]);
				if (b2 >= 0x40 && b2 <= 0xfc && b2 != 0x7f) {
					string.remove_prefix(2);
					uint16_t sjis = static_cast<uint16_t>((b1 << 8) | b2);
					int gaiji_idx = -1;
					if (sjis >= 0xeb9f && sjis <= 0xebfc)
						gaiji_idx = sjis - 0xeb9f;
					else if (sjis >= 0xec40 && sjis <= 0xec9e)
						gaiji_idx = sjis - 0xec40 + 94;
					if (gaiji_idx >= 0 && gaiji_idx < 188 && gaiji_has_bitmap(gaiji[gaiji_idx])) {
						draw_gaiji(screen, dest_x, base_y, gaiji[gaiji_idx], size, ctx.font_color);
					} else {
						if (!draw_menu) {
							std::string_view ch_sv(ch_start, 2);
							int code = g_nact->encoding->next_codepoint(ch_sv);
							if (code > 0)
								texthook_character(g_nact->get_scenario_page(), draw_hankaku ? convert_to_hankaku(code) : convert_to_zenkaku(code));
						}
						int j1 = (b1 - (b1 <= 0x9f ? 0x81 : 0xc1)) * 2 + 0x21;
						int j2;
						if (b2 >= 0x9f) {
							j1 += 1;
							j2 = b2 - 0x7e;
						} else {
							j2 = b2 - (b2 < 0x7f ? 0x1f : 0x20);
						}
						if (j1 >= 0x21 && j1 <= 0x7e && j2 >= 0x21 && j2 <= 0x7e) {
							draw_pc98_glyph(vram[screen], dest_x, base_y, (j1 - 0x20) * 16, j2 * 16, 16, 16, size, size, ctx.font_color);
						}
					}
					dest_x += size;
					if (!draw_menu && text_wait) {
						if (screen == 0)
							invalidate_screen(ctx.pos.x, base_y, dest_x - ctx.pos.x, size);
						ctx.pos.x = dest_x;
						g_nact->text_wait();
					}
					continue;
				}
			}
			string.remove_prefix(1);
			if (!draw_menu) {
				std::string_view ch_sv(ch_start, 1);
				int code = g_nact->encoding->next_codepoint(ch_sv);
				if (code > 0)
					texthook_character(g_nact->get_scenario_page(), draw_hankaku ? convert_to_hankaku(code) : convert_to_zenkaku(code));
			}
			int j1 = 0, j2 = 0;
			if (!draw_hankaku && ank_to_zenkaku_jis(b1, g_pc98_font.is_gb2312, j1, j2)) {
				draw_pc98_glyph(vram[screen], dest_x, base_y, (j1 - 0x20) * 16, j2 * 16, 16, 16, size, size, ctx.font_color);
				dest_x += size;
			} else {
				draw_pc98_glyph(vram[screen], dest_x, base_y, static_cast<int>(b1) * 8, 0, 8, 16, half_size, size, ctx.font_color);
				dest_x += half_size;
			}
			if (!draw_menu && text_wait && !is_space) {
				if (screen == 0)
					invalidate_screen(ctx.pos.x, base_y, dest_x - ctx.pos.x, size);
				ctx.pos.x = dest_x;
				g_nact->text_wait();
			}
		}
		if (!draw_menu && !text_wait && screen == 0)
			invalidate_screen(ctx.pos.x, base_y, dest_x - ctx.pos.x, size);
		ctx.pos.x = dest_x;
		return;
	}
	TTF_Font* font = hFont16;
	int effective_font_size = 16;
	switch (ctx.font_size) {
	case 16: font = hFont16; effective_font_size = 16; break;
	case 24: font = hFont24; effective_font_size = 24; break;
	case 32: font = hFont32; effective_font_size = 32; break;
	case 48: font = hFont48; effective_font_size = 48; break;
	case 64: font = hFont64; effective_font_size = 64; break;
	default: font = hFont16; effective_font_size = 16; break;
	}]=]
  "AGS::draw_text PC-98 FONT.bmp path and default font fallback")
alicehub_patch_replace(patched_ags_text
  [=[	while (!string.empty()) {
		int code = g_nact->encoding->next_codepoint(string);
		if(draw_hankaku) {
			code = convert_to_hankaku(code);
		} else {
			code = convert_to_zenkaku(code);
		}

		// 文字出力
		if (GAIJI_FIRST <= code && code <= GAIJI_LAST) {
			// Use unadjusted dest_y here.
			draw_gaiji(screen, dest_x, ctx.pos.y, gaiji[code - GAIJI_FIRST], ctx.font_size, ctx.font_color);
			dest_x += ctx.font_size;
		} else {
			if (!draw_menu)
				texthook_character(g_nact->get_scenario_page(), code);]=]
  [=[#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
	if (draw_utf8) {
		if (TTF_Font* fb = get_android_cjk_fallback_font(effective_font_size)) {
			ascent = TTF_FontAscent(fb);
			descent = TTF_FontDescent(fb);
			dest_y = ctx.pos.y - (ascent - descent - ctx.font_size) / 2;
		}
	}
	int wrap_right_x = screen_width > 16 ? (screen_width - 8) : 632;
	int wrap_bottom_y = -1;
	if (draw_utf8 && !draw_menu) {
		int tw = g_nact ? g_nact->current_text_window() : 0;
		if (tw >= 1 && tw <= 10 && text_w[tw - 1].ex > text_w[tw - 1].sx) {
			wrap_right_x = text_w[tw - 1].ex - 4;
			wrap_bottom_y = text_w[tw - 1].ey;
		} else {
			for (int wi = 0; wi < 10; ++wi) {
				if (text_w[wi].ex > text_w[wi].sx &&
				    ctx.origin_x >= text_w[wi].sx - 16 && ctx.origin_x <= text_w[wi].ex &&
				    ctx.pos.y >= text_w[wi].sy - 16 && ctx.pos.y <= text_w[wi].ey) {
					wrap_right_x = text_w[wi].ex - 4;
					wrap_bottom_y = text_w[wi].ey;
					break;
				}
			}
		}
	}
	auto advance_utf8_line = [&](bool has_more_text) -> bool {
		if (screen == 0)
			invalidate_screen(ctx.pos.x, dest_y, std::max(0, dest_x - ctx.pos.x), ascent - descent);
		ctx.newline();
		if (has_more_text && screen == 0 && wrap_bottom_y > 0 &&
		    ctx.pos.y + ctx.font_size > wrap_bottom_y && g_nact) {
			g_nact->handle_translated_page_break();
			if (g_nact->is_terminating())
				return false;
			if (ctx.current_line_height < ctx.font_size)
				ctx.current_line_height = ctx.font_size;
		}
		dest_x = ctx.pos.x;
		dest_y = ctx.pos.y - (ascent - descent - ctx.font_size) / 2;
		return true;
	};
#endif
	while (!string.empty()) {
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
		int code;
		if (draw_utf8) {
			code = decode_utf8_next(string);
			if (code == '\r')
				continue;
			if (code == '\n') {
				if (draw_menu) {
					code = ' ';
				} else {
					if (!advance_utf8_line(!string.empty()))
						break;
					continue;
				}
			}
			if (!draw_menu) {
				int est_adv = (code < 0x80) ? (effective_font_size / 2) : effective_font_size;
				if (dest_x > ctx.origin_x && dest_x + est_adv > wrap_right_x) {
					// Preserve script padding that fits, but never turn a page solely
					// for spaces. Leave an explicit newline for the normal handler.
					if (code == ' ' || code == 0x3000) {
						auto rest = string.substr(0, string.find('\n'));
						if (sys3_text::trim_spacing(rest).empty()) {
							string.remove_prefix(rest.size());
							continue;
						}
					}
					if (!advance_utf8_line(true))
						break;
				}
			}
		} else {
			code = g_nact->encoding->next_codepoint(string);
			if(draw_hankaku) {
				code = convert_to_hankaku(code);
			} else {
				code = convert_to_zenkaku(code);
			}
		}
#else
		int code = g_nact->encoding->next_codepoint(string);
		if(draw_hankaku) {
			code = convert_to_hankaku(code);
		} else {
			code = convert_to_zenkaku(code);
		}
#endif

		// 文字出力
		if (
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
		    !draw_utf8 &&
#endif
		    GAIJI_FIRST <= code && code <= GAIJI_LAST) {
			// Use unadjusted dest_y here.
			draw_gaiji(screen, dest_x, ctx.pos.y, gaiji[code - GAIJI_FIRST], ctx.font_size, ctx.font_color);
			dest_x += ctx.font_size;
		} else {
			if (!draw_menu
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
			    && !draw_utf8
#endif
			)
				texthook_character(g_nact->get_scenario_page(), code);]=]
  "AGS::draw_text Android UTF-8 inject decode and auto-wrap")
alicehub_patch_replace(patched_ags_text
  [=[			if (antialias)
				draw_char_antialias(screen, dest_x, dest_y, code, font, ctx.font_color, antialias_cache);
			else
				draw_char(screen, dest_x, dest_y, code, font, ctx.font_color);

			int miny, maxy, advance;
			TTF_GlyphMetrics(font, code, NULL, NULL, &miny, &maxy, &advance);
			// Some fonts report incorrect Ascent/Descent value so we need to fix them.
			if (miny < descent) descent = miny;
			if (maxy > ascent) ascent = maxy;
			dest_x += advance;]=]
  [=[			const CachedTtfGlyph& glyph = get_cached_ttf_glyph(
				font,
				effective_font_size,
				code < 0 ? 0u : static_cast<uint32_t>(code),
				antialias
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
				, draw_utf8
#endif
			);
			if (glyph.w > 0 && glyph.h > 0 && !glyph.pixels.empty()) {
				const int x0 = std::max(0, -dest_x);
				if (antialias) {
					for (int y = std::max(0, -dest_y); y < glyph.h && dest_y + y < 480; y++) {
						const uint8_t* pattern = glyph.pixels.data() + static_cast<size_t>(glyph.w) * static_cast<size_t>(y);
						uint8_t* dp = &vram[screen][dest_y + y][dest_x + x0];
						for (int x = x0; x < glyph.w && dest_x + x < 640; x++, dp++) {
							uint8 bg = *dp;
							int alpha = pattern[x] >> 5;
							if (alpha == 0) {
							} else if (alpha == 7) {
								*dp = ctx.font_color;
							} else if (antialias_cache[bg] & (1 << alpha)) {
								*dp = antialias_cache[alpha << 8 | bg];
							} else {
								antialias_cache[bg] |= 1 << alpha;
								int c = nearest_color((palR(ctx.font_color) * alpha + palR(bg) * (7 - alpha)) / 7,
								                      (palG(ctx.font_color) * alpha + palG(bg) * (7 - alpha)) / 7,
								                      (palB(ctx.font_color) * alpha + palB(bg) * (7 - alpha)) / 7);
								antialias_cache[alpha << 8 | bg] = c;
								*dp = c;
							}
						}
					}
				} else {
					for (int y = std::max(0, -dest_y); y < glyph.h && dest_y + y < 480; y++) {
						const uint8_t* pattern = glyph.pixels.data() + static_cast<size_t>(glyph.w) * static_cast<size_t>(y);
						for (int x = x0; x < glyph.w && dest_x + x < 640; x++) {
							if (pattern[x] != 0)
								vram[screen][dest_y + y][dest_x + x] = ctx.font_color;
						}
					}
				}
			}
			// Some fonts report incorrect Ascent/Descent value so we need to fix them.
			if (glyph.miny < descent) descent = glyph.miny;
			if (glyph.maxy > ascent) ascent = glyph.maxy;
			dest_x += glyph.advance;]=]
  "AGS::draw_text cached TTF glyph bitmap & metrics blit")
alicehub_patch_replace(patched_ags_text
  [=[extern "C" {

void EMSCRIPTEN_KEEPALIVE ags_setAntialiasedStringMode(int on) {
	antialias = on != 0;
}

}]=]
  [=[void ags_ttf_glyph_cache_clear()
{
	g_ttf_glyph_cache.clear();
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
	g_pending_menu_draws.clear();
	for (auto& kv : g_android_cjk_fallback_fonts) {
		if (kv.second)
			TTF_CloseFont(kv.second);
	}
	g_android_cjk_fallback_fonts.clear();
#elif defined(__EMSCRIPTEN__)
	for (auto& kv : g_emscripten_cjk_fallback_fonts) {
		if (kv.second)
			TTF_CloseFont(kv.second);
	}
	g_emscripten_cjk_fallback_fonts.clear();
#endif
}

#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
bool ags_android_decode_sys3_text(std::string_view raw, bool hankaku, std::string& out_utf8)
{
	out_utf8.clear();
	if (!g_nact || !g_nact->encoding || raw.empty())
		return false;
	std::vector<uint32_t> cps;
	cps.reserve(raw.size());
	std::string_view sv = raw;
	while (!sv.empty()) {
		int mbl = g_nact->encoding->mblen(static_cast<unsigned char>(sv[0]));
		if (mbl <= 0 || static_cast<size_t>(mbl) > sv.size()) {
			sv.remove_prefix(1);
			continue;
		}
		int cp = g_nact->encoding->next_codepoint(sv);
		if (cp <= 0 || (GAIJI_FIRST <= cp && cp <= GAIJI_LAST))
			continue;
		cp = hankaku ? convert_to_hankaku(cp) : convert_to_zenkaku(cp);
		if (!cps.empty()) {
			uint32_t combined = combine_voiced_kana(cps.back(), static_cast<uint32_t>(cp));
			if (combined != 0) {
				cps.back() = combined;
				continue;
			}
		}
		cps.push_back(static_cast<uint32_t>(cp));
	}
	bool translatable = has_translatable_cp(cps);
	out_utf8.reserve(cps.size() * 3);
	for (uint32_t cp : cps)
		append_utf8_cp(out_utf8, cp);
	return translatable;
}

void ags_android_draw_prebuilt_utf8(AGS* ags, std::string_view source, std::string_view utf8, bool text_wait)
{
	if (!ags || utf8.empty())
		return;
	auto positioned = sys3_text::restore_spacing(source, utf8);
	g_prebuilt_utf8_mode = true;
	ags->draw_text(positioned, text_wait);
	g_prebuilt_utf8_mode = false;
}

void ags_android_draw_raw_no_inject(AGS* ags, std::string_view raw, bool text_wait)
{
	if (!ags || raw.empty())
		return;
	g_bypass_inject_mode = true;
	ags->draw_text(raw, text_wait);
	g_bypass_inject_mode = false;
}

void ags_android_clear_pending_menu_draws()
{
	g_pending_menu_draws.clear();
}

void ags_android_flush_pending_menu_draws(AGS* ags)
{
	if (!ags || g_pending_menu_draws.empty())
		return;
	std::vector<PendingMenuDraw> items = std::move(g_pending_menu_draws);
	g_pending_menu_draws.clear();

	if (alicehub_sys3_is_inject_enabled()) {
#ifdef __ANDROID__
		std::string payload;
		for (const auto& item : items) {
			if (item.decoded_utf8.empty())
				continue;
			if (!payload.empty())
				payload.push_back(static_cast<char>(0x1e));
			payload.append(item.decoded_utf8);
		}
		if (!payload.empty()) {
			// Submit priority menu batch asynchronously (even with lookahead off), then wait while pumping SDL events.
			alicehub_sys3_prefetch_batch(payload.data(), payload.size(), true);
		}
#endif
		bool cache_only = false;
		for (const auto& item : items) {
			if (item.decoded_utf8.empty())
				continue;
			char *tr = alicehub_sys3_translate_for_inject(item.decoded_utf8.c_str(), cache_only);
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX)
			if (!tr)
				cache_only = true;
#endif
			std::free(tr);
		}
	}

	const SDL_Point saved_pos = ags->menu.pos;
	const int saved_font_size = ags->menu.font_size;
	const uint8 saved_font_color = ags->menu.font_color;
	const int saved_line_h = ags->menu.current_line_height;
	const bool saved_draw_menu = ags->draw_menu;
	const bool saved_hankaku = ags->draw_hankaku;

	ags->draw_menu = true;
	g_replay_menu_cache_only = true;
	for (const auto& item : items) {
		if (!item.continues_line)
			ags->menu.pos.x = item.pos_x;
		ags->menu.pos.y = item.pos_y;
		ags->menu.font_size = item.font_size;
		ags->menu.font_color = item.font_color;
		ags->draw_hankaku = item.draw_hankaku;
		ags->draw_text(item.raw_string, false);
	}
	g_replay_menu_cache_only = false;

	ags->menu.pos = saved_pos;
	ags->menu.font_size = saved_font_size;
	ags->menu.font_color = saved_font_color;
	ags->menu.current_line_height = saved_line_h;
	ags->draw_menu = saved_draw_menu;
	ags->draw_hankaku = saved_hankaku;
}
#endif

void ags_pc98_font_unload()
{
	g_pc98_font.bits.clear();
	g_pc98_font.bits.shrink_to_fit();
	g_pc98_font.loaded = false;
	g_pc98_font.is_gb2312 = false;
}

bool ags_pc98_font_is_gb2312()
{
	return g_pc98_font.loaded && g_pc98_font.is_gb2312;
}

bool ags_pc98_font_is_gb2312_for_encoding(const char* encoding)
{
	return g_pc98_font.loaded && g_pc98_font.is_gb2312 && !is_utf8_encoding_name(encoding);
}

void ags_pc98_font_load()
{
	ags_pc98_font_unload();
	auto fio = FILEIO::open("FONT.BMP", FILEIO_READ_BINARY);
	if (!fio)
		return;
	uint8_t hdr[62];
	if (!fio->read(hdr, sizeof(hdr)))
		return;
	if (hdr[0] != 'B' || hdr[1] != 'M')
		return;
	uint32_t data_off = rd_le32(hdr + 10);
	uint32_t dib_size = rd_le32(hdr + 14);
	int32_t width = static_cast<int32_t>(rd_le32(hdr + 18));
	int32_t height = static_cast<int32_t>(rd_le32(hdr + 22));
	uint16_t planes = rd_le16(hdr + 26);
	uint16_t bpp = rd_le16(hdr + 28);
	uint32_t compression = rd_le32(hdr + 30);
	if (dib_size < 40 || width != Pc98BitmapFont::WIDTH ||
	    (height != Pc98BitmapFont::HEIGHT && height != -Pc98BitmapFont::HEIGHT) ||
	    planes != 1 || bpp != 1 || compression != 0 || data_off < 14 + dib_size + 8)
		return;
	uint8_t pal[8];
	fio->seek(static_cast<long>(14 + dib_size), SEEK_SET);
	if (!fio->read(pal, sizeof(pal)))
		return;
	int lum0 = pal[2] * 30 + pal[1] * 59 + pal[0] * 11;
	int lum1 = pal[6] * 30 + pal[5] * 59 + pal[4] * 11;
	bool invert = lum0 < lum1;
	std::vector<uint8_t> raw(static_cast<size_t>(Pc98BitmapFont::ROW_BYTES) * Pc98BitmapFont::HEIGHT);
	fio->seek(static_cast<long>(data_off), SEEK_SET);
	if (!fio->read(raw.data(), raw.size()))
		return;
	g_pc98_font.bits.resize(raw.size());
	bool top_down = height < 0;
	for (int y = 0; y < Pc98BitmapFont::HEIGHT; y++) {
		int src_y = top_down ? y : (Pc98BitmapFont::HEIGHT - 1 - y);
		const uint8_t* sp = raw.data() + static_cast<size_t>(src_y) * Pc98BitmapFont::ROW_BYTES;
		uint8_t* dp = g_pc98_font.bits.data() + static_cast<size_t>(y) * Pc98BitmapFont::ROW_BYTES;
		if (invert) {
			for (int x = 0; x < Pc98BitmapFont::ROW_BYTES; x++)
				dp[x] = static_cast<uint8_t>(~sp[x]);
		} else {
			memcpy(dp, sp, Pc98BitmapFont::ROW_BYTES);
		}
	}
	int gb2312_ext_cells = 0;
	for (int cx = 85; cx <= 87; cx++) {
		for (int ry = 0x21; ry <= 0x7e; ry++) {
			if (pc98_cell_nonempty(cx, ry))
				gb2312_ext_cells++;
		}
	}
	g_pc98_font.is_gb2312 = gb2312_ext_cells >= 32;
	g_pc98_font.loaded = true;
}

extern "C" {

void EMSCRIPTEN_KEEPALIVE ags_setAntialiasedStringMode(int on) {
	antialias = on != 0;
}

}]=]
  "AGS PC-98 FONT.bmp loader and lifecycle")
alicehub_patch_replace(patched_ags_text
  [=[	SDL_Surface* fs = TTF_RenderGlyph_Solid(font, code, white);

	// パターン出力
	for (int y = std::max(0, -dest_y); y < fs->h && dest_y + y < 480; y++) {
		uint8_t* pattern = (uint8_t*)fs->pixels + fs->pitch * y;
		for(int x = 0; x < fs->w && dest_x + x < 640; x++) {]=]
  [=[	SDL_Surface* fs = TTF_RenderGlyph_Solid(font, code, white);
	if (!fs)
		return;

	// パターン出力
	for (int y = std::max(0, -dest_y); y < fs->h && dest_y + y < 480; y++) {
		uint8_t* pattern = (uint8_t*)fs->pixels + fs->pitch * y;
		for(int x = std::max(0, -dest_x); x < fs->w && dest_x + x < 640; x++) {]=]
  "AGS::draw_char NULL glyph surface guard")
alicehub_patch_replace(patched_ags_text
  [=[	SDL_Surface* fs = TTF_RenderGlyph_Shaded(font, code, white, black);

	// パターン出力
	for (int y = std::max(0, -dest_y); y < fs->h && dest_y + y < 480; y++) {
		uint8_t* pattern = (uint8_t*)fs->pixels + fs->pitch * y;
		uint8_t* dp = &vram[dest][dest_y + y][dest_x];
		for(int x = 0; x < fs->w && dest_x + x < 640; x++, dp++) {]=]
  [=[	SDL_Surface* fs = TTF_RenderGlyph_Shaded(font, code, white, black);
	if (!fs)
		return;

	// パターン出力
	for (int y = std::max(0, -dest_y); y < fs->h && dest_y + y < 480; y++) {
		uint8_t* pattern = (uint8_t*)fs->pixels + fs->pitch * y;
		int x0 = std::max(0, -dest_x);
		uint8_t* dp = &vram[dest][dest_y + y][dest_x + x0];
		for(int x = x0; x < fs->w && dest_x + x < 640; x++, dp++) {]=]
  "AGS::draw_char_antialias NULL glyph surface guard")
alicehub_patch_replace(patched_ags_text
  [=[void AGS::draw_gaiji(int dest, int dest_x, int dest_y, const uint8_t bitmap[32], int size, uint8 color)
{
	bool pattern[16][16];]=]
  [=[void AGS::draw_gaiji(int dest, int dest_x, int dest_y, const uint8_t bitmap[32], int size, uint8 color)
{
	if (size <= 0 || dest < 0 || dest >= 3)
		return;
	bool pattern[16][16];]=]
  "AGS::draw_gaiji guard size <= 0 div-by-zero")
alicehub_patch_replace(patched_ags_text
  [=[	// パターン出力
	for(int y = 0; y < size && dest_y + y < 480; y++) {
		for(int x = 0; x < size && dest_x + x < 640; x++) {
			if(pattern[(y * 16) / size][(x * 16) / size]) {
				vram[dest][dest_y + y][dest_x + x] = color;
			}
		}
	}]=]
  [=[	// パターン出力
	for(int y = std::max(0, -dest_y); y < size && dest_y + y < 480; y++) {
		for(int x = std::max(0, -dest_x); x < size && dest_x + x < 640; x++) {
			if(pattern[(y * 16) / size][(x * 16) / size]) {
				vram[dest][dest_y + y][dest_x + x] = color;
			}
		}
	}]=]
  "AGS::draw_gaiji guard negative coordinates")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ags_text.cpp" CONTENT "${patched_ags_text}" @ONLY)
list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/ags_text.cpp")

# --- Patch sys/ags.cpp (RAM-buffered TTF font, dirty-gated present, mobile guards; Switch/Linux layer on top) ---
set(orig_ags_cpp "${src}/sys/ags.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_ags_cpp}")
file(READ "${orig_ags_cpp}" patched_ags_cpp)
alicehub_patch_replace(patched_ags_cpp
  [=[#include "fileio.h"]=]
  [=[#include "fileio.h"
#ifndef __EMSCRIPTEN__
#include "../sdl_upscaler.h"
#else
extern "C" int system3_scale_sleep_ms(int ms);
#endif
#include "../sdl_png_save.h"
#include <atomic>
#include <vector>
#ifndef _WIN32
#include <dirent.h>
#endif]=]
  "ags.cpp include <vector> and <dirent.h>")
alicehub_patch_replace(patched_ags_cpp
  [=[	bool ok = SDL_SaveBMP(sf, path) == 0;]=]
  [=[	bool ok = alicehub_path_has_bmp_suffix(path)
		? (SDL_SaveBMP(sf, path) == 0)
		: alicehub_save_sdl_surface_png(sf, path);]=]
  "AGS::save_screenshot save PNG by default")
alicehub_patch_replace(patched_ags_cpp
  [=[	SDL_SetWindowSize(g_window, window_width, window_height);
	SDL_RenderSetLogicalSize(g_renderer, window_width, window_height);]=]
  [=[#if !defined(__ANDROID__) && !defined(ALICEHUB_IOS) && !defined(__SWITCH__) && !defined(ALICEHUB_OHOS) && !defined(ALICEHUB_VITA)
	if (!(SDL_GetWindowFlags(g_window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)))
		SDL_SetWindowSize(g_window, window_width, window_height);
#endif
	SDL_RenderSetLogicalSize(g_renderer, window_width, window_height);]=]
  "AGS::AGS skip SDL_SetWindowSize on mobile")
alicehub_patch_replace(patched_ags_cpp
  [=[	sdlTexture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, screen_width, screen_height);]=]
  [=[	sdlTexture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, screen_width, screen_height);
#ifndef __EMSCRIPTEN__
	sdl_upscaler_reset(&upscaler, sdlTexture);
#endif]=]
  "AGS::AGS initialize the game upscaler")
alicehub_patch_replace(patched_ags_cpp
  [=[	// フォント
	TTF_Init();
	if (!config.font_file.empty()) {
		rw_font = open_file(config.font_file.c_str());
		if (!rw_font)
			sys_error("Cannot open font file %s", config.font_file.c_str());
	} else {
		rw_font = open_resource(FONT_RESOURCE_NAME, "fonts");
		if (!rw_font)
			sys_error("Cannot open default font");
	}
	hFont16 = TTF_OpenFontRW(rw_font, 0, 16);
	SDL_RWseek(rw_font, 0, SEEK_SET);
	hFont24 = TTF_OpenFontRW(rw_font, 0, 24);
	SDL_RWseek(rw_font, 0, SEEK_SET);
	hFont32 = TTF_OpenFontRW(rw_font, 0, 32);
	SDL_RWseek(rw_font, 0, SEEK_SET);
	hFont48 = TTF_OpenFontRW(rw_font, 0, 48);
	SDL_RWseek(rw_font, 0, SEEK_SET);
	hFont64 = TTF_OpenFontRW(rw_font, 0, 64);
	if (!hFont16 || !hFont24 || !hFont32 || !hFont48 || !hFont64) {
		sys_error("TTF_OpenFontRW failed: %s", TTF_GetError());
	}]=]
  [=[	// フォント: read entire TTF into RAM once so Android AAsset/disk seeks never stall glyph loads
	ags_ttf_glyph_cache_clear();
	g_ags_force_present.store(true, std::memory_order_release);
	g_ags_backgrounded = false;
	g_ags_textures_lost.store(false, std::memory_order_release);
	g_ags_native_texture_dirty = false;
	g_ags_native_dirty_rect = {};
	g_ags_tex_w = sdlTexture ? screen_width : 0;
	g_ags_tex_h = sdlTexture ? screen_height : 0;
	g_ags_last_fade_level = -1;
	g_ags_last_fade_color = -1;
	g_ags_last_scroll = 0;
	g_ags_last_scanline = NULL;
	rw_font = NULL;
	hFont16 = hFont24 = hFont32 = hFont48 = hFont64 = NULL;

	TTF_Init();
	SDL_RWops* src_rw = NULL;
	if (!config.font_file.empty()) {
		src_rw = open_file(config.font_file.c_str());
#ifndef _WIN32
		if (!src_rw && config.font_file.find('/') == std::string::npos) {
			if (DIR *d = opendir(".")) {
				while (struct dirent *entry = readdir(d)) {
					if (strcasecmp(config.font_file.c_str(), entry->d_name) == 0) {
						src_rw = open_file(entry->d_name);
						break;
					}
				}
				closedir(d);
			}
		}
#endif
		if (!src_rw) {
			WARNING("Cannot open font file %s, falling back to default font", config.font_file.c_str());
			src_rw = open_resource(FONT_RESOURCE_NAME, "fonts");
		}
	} else {
		src_rw = open_resource(FONT_RESOURCE_NAME, "fonts");
	}
	if (!src_rw) {
		TTF_Quit();
		sys_error("Cannot open default font");
	}

	bool font_loaded = read_rwops_all(src_rw, g_font_data);
	SDL_RWclose(src_rw);
	src_rw = NULL;
	if (!font_loaded) {
		g_font_data.clear();
		TTF_Quit();
		sys_error("Cannot read font data into memory");
	}

	auto open_mem_font = [&](int ptsize) -> TTF_Font* {
		SDL_RWops* mem_rw = SDL_RWFromConstMem(g_font_data.data(), static_cast<int>(g_font_data.size()));
		if (!mem_rw)
			return NULL;
		return TTF_OpenFontRW(mem_rw, 1, ptsize);
	};
	hFont16 = open_mem_font(16);
	hFont24 = open_mem_font(24);
	hFont32 = open_mem_font(32);
	hFont48 = open_mem_font(48);
	hFont64 = open_mem_font(64);
	if (!hFont16 || !hFont24 || !hFont32 || !hFont48 || !hFont64) {
		std::string err = TTF_GetError();
		if (hFont16) { TTF_CloseFont(hFont16); hFont16 = NULL; }
		if (hFont24) { TTF_CloseFont(hFont24); hFont24 = NULL; }
		if (hFont32) { TTF_CloseFont(hFont32); hFont32 = NULL; }
		if (hFont48) { TTF_CloseFont(hFont48); hFont48 = NULL; }
		if (hFont64) { TTF_CloseFont(hFont64); hFont64 = NULL; }
		g_font_data.clear();
		g_font_data.shrink_to_fit();
		TTF_Quit();
		sys_error("TTF_OpenFontRW failed: %s", err.c_str());
	}]=]
  "AGS::AGS RAM-buffered font loading with independent per-size SDL_RWFromConstMem")
alicehub_patch_replace(patched_ags_cpp
  [=[extern SDL_Window* g_window;
extern SDL_Renderer* g_renderer;]=]
  [=[extern SDL_Window* g_window;
extern SDL_Renderer* g_renderer;
void ags_pc98_font_load();
void ags_pc98_font_unload();
void ags_ttf_glyph_cache_clear();

namespace {
std::vector<uint8_t> g_font_data;
#ifndef __EMSCRIPTEN__
SdlUpscaler upscaler = {};
#endif
std::atomic<bool> g_ags_force_present{true};
bool g_ags_backgrounded = false;
std::atomic<bool> g_ags_textures_lost{false};
bool g_ags_native_texture_dirty = false;
SDL_Rect g_ags_native_dirty_rect = {};
int g_ags_tex_w = 0;
int g_ags_tex_h = 0;
int g_ags_last_fade_level = -1;
int g_ags_last_fade_color = -1;
int g_ags_last_scroll = 0;
SDL_Texture* g_ags_last_scanline = NULL;

bool upload_native_rect(SDL_Texture* tex, SDL_Surface* screen, const SDL_Rect& rect)
{
	if (!tex || !screen || SDL_RectEmpty(&rect))
		return true;
	SDL_Rect bounds = {0, 0, screen->w, screen->h};
	SDL_Rect clipped = {};
	if (!SDL_IntersectRect(&rect, &bounds, &clipped) || SDL_RectEmpty(&clipped))
		return true;
	SDL_Surface* sf = NULL;
	if (SDL_LockTextureToSurface(tex, &clipped, &sf) != 0 || !sf)
		return false;
	const int result = SDL_BlitSurface(screen, &clipped, sf, NULL);
	SDL_UnlockTexture(tex);
	return result == 0;
}

bool read_rwops_all(SDL_RWops* rw, std::vector<uint8_t>& out)
{
	out.clear();
	if (!rw)
		return false;
	Sint64 sz = SDL_RWsize(rw);
	if (sz > 0 && sz <= 64 * 1024 * 1024) {
		out.resize(static_cast<size_t>(sz));
		size_t total = 0;
		while (total < out.size()) {
			size_t got = SDL_RWread(rw, out.data() + total, 1, out.size() - total);
			if (got == 0)
				break;
			total += got;
		}
		out.resize(total);
		return total > 0;
	}
	uint8_t chunk[16384];
	for (;;) {
		size_t got = SDL_RWread(rw, chunk, 1, sizeof(chunk));
		if (got == 0)
			break;
		if (out.size() + got > 64 * 1024 * 1024) {
			out.clear();
			return false;
		}
		out.insert(out.end(), chunk, chunk + got);
	}
	return !out.empty();
}
} // namespace

void ags_set_backgrounded(bool backgrounded)
{
	g_ags_backgrounded = backgrounded;
#ifdef __ANDROID__
	extern void alicehub_sys3_reset_pacing();
	alicehub_sys3_reset_pacing();
#endif
	if (!backgrounded)
		g_ags_force_present.store(true, std::memory_order_release);
}

void ags_request_present()
{
	g_ags_force_present.store(true, std::memory_order_release);
}

void ags_mark_textures_lost()
{
	g_ags_textures_lost.store(true, std::memory_order_release);
	g_ags_force_present.store(true, std::memory_order_release);
}]=]
  "AGS PC-98 FONT.bmp decls, RAM font buffer, and render lifecycle helpers")
alicehub_patch_replace(patched_ags_cpp
  [=[	fio.reset();

	// SYSTEM3 初期化]=]
  [=[	fio.reset();
	ags_pc98_font_load();

	// SYSTEM3 初期化]=]
  "AGS::AGS load PC-98 FONT.bmp")
alicehub_patch_replace(patched_ags_cpp
  [=[	if (config.no_antialias)
		ags_setAntialiasedStringMode(0);]=]
  [=[	ags_setAntialiasedStringMode(!config.no_antialias);]=]
  "AGS::AGS always reset antialias static")
alicehub_patch_replace(patched_ags_cpp
  [=[	// フォント開放
	if (rw_font) {
		TTF_CloseFont(hFont16);
		TTF_CloseFont(hFont24);
		TTF_CloseFont(hFont32);
		TTF_CloseFont(hFont48);
		TTF_CloseFont(hFont64);
		SDL_RWclose(rw_font);
	}

	SDL_FreePalette(program_palette);

	for(int i = 0; i < 3; i++) {
		SDL_FreeSurface(hBmpScreen[i]);
	}

	SDL_DestroyTexture(sdlTexture);]=]
  [=[	ags_pc98_font_unload();
	ags_ttf_glyph_cache_clear();
	// フォント開放 (close all TTF_Font handles before releasing g_font_data)
	if (hFont16) { TTF_CloseFont(hFont16); hFont16 = NULL; }
	if (hFont24) { TTF_CloseFont(hFont24); hFont24 = NULL; }
	if (hFont32) { TTF_CloseFont(hFont32); hFont32 = NULL; }
	if (hFont48) { TTF_CloseFont(hFont48); hFont48 = NULL; }
	if (hFont64) { TTF_CloseFont(hFont64); hFont64 = NULL; }
	if (rw_font) {
		SDL_RWclose(rw_font);
		rw_font = NULL;
	}
	TTF_Quit();
	g_font_data.clear();
	g_font_data.shrink_to_fit();

	SDL_FreePalette(program_palette);

	for(int i = 0; i < 3; i++) {
		SDL_FreeSurface(hBmpScreen[i]);
	}

	if (scanline_texture) {
		SDL_DestroyTexture(scanline_texture);
		scanline_texture = NULL;
	}
#ifndef __EMSCRIPTEN__
	sdl_upscaler_reset(&upscaler, NULL);
#endif
	if (sdlTexture) {
		SDL_DestroyTexture(sdlTexture);
		sdlTexture = NULL;
	}
	g_ags_tex_w = 0;
	g_ags_tex_h = 0;
	g_ags_native_texture_dirty = false;
	g_ags_native_dirty_rect = {};
	g_ags_last_scanline = NULL;
	g_ags_force_present.store(true, std::memory_order_release);]=]
  "AGS::~AGS destroy fonts, RAM buffer, scanline_texture, and TTF_Quit")
alicehub_patch_replace(patched_ags_cpp
  [=[void AGS::invalidate_screen(int sx, int sy, int width, int height)
{
	SDL_Rect rect = {sx, sy, width, height};
	SDL_Rect screen_rect = {0, 0, screen_width, screen_height};
	SDL_IntersectRect(&rect, &screen_rect, &rect);
	SDL_UnionRect(&dirty_rect, &rect, &dirty_rect);
}]=]
  [=[void AGS::invalidate_screen(int sx, int sy, int width, int height)
{
	SDL_Rect rect = {sx, sy, width, height};
	SDL_Rect screen_rect = {0, 0, screen_width, screen_height};
	SDL_IntersectRect(&rect, &screen_rect, &rect);
	SDL_UnionRect(&dirty_rect, &rect, &dirty_rect);
	if (!SDL_RectEmpty(&rect))
		g_ags_force_present.store(true, std::memory_order_release);
}]=]
  "AGS::invalidate_screen marks present needed")
alicehub_patch_replace(patched_ags_cpp
  [=[void AGS::update_screen()
{
	if (!SDL_RectEmpty(&dirty_rect)) {
		SDL_Surface *sf;
		SDL_LockTextureToSurface(sdlTexture, &dirty_rect, &sf);
		SDL_BlitSurface(hBmpScreen[0], &dirty_rect, sf, NULL);
		SDL_UnlockTexture(sdlTexture);
		dirty_rect = {};
	}]=]
  [=[void AGS::update_screen()
{
	if (g_ags_backgrounded || !g_renderer)
		return;

	const bool textures_lost = g_ags_textures_lost.exchange(false, std::memory_order_acq_rel);
	if (textures_lost || !sdlTexture ||
	    g_ags_tex_w != screen_width || g_ags_tex_h != screen_height) {
		const bool had_scanline = (scanline_texture != NULL);
		if (sdlTexture) {
			SDL_DestroyTexture(sdlTexture);
			sdlTexture = NULL;
		}
		if (scanline_texture) {
			SDL_DestroyTexture(scanline_texture);
			scanline_texture = NULL;
		}
#if !defined(__ANDROID__) && !defined(ALICEHUB_IOS) && !defined(__SWITCH__) && !defined(ALICEHUB_OHOS) && !defined(ALICEHUB_VITA)
		if (!(SDL_GetWindowFlags(g_window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)))
			SDL_SetWindowSize(g_window, window_width, window_height);
#endif
		SDL_RenderSetLogicalSize(g_renderer, window_width, window_height);
		sdlTexture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, screen_width, screen_height);
#ifndef __EMSCRIPTEN__
		sdl_upscaler_reset(&upscaler, sdlTexture);
#endif
		g_ags_tex_w = sdlTexture ? screen_width : 0;
		g_ags_tex_h = sdlTexture ? screen_height : 0;
		if (had_scanline) {
			scanline_texture = create_scanline_texture(g_renderer, screen_width, screen_height);
		}
		g_ags_native_texture_dirty = false;
		g_ags_native_dirty_rect = {};
		dirty_rect = {0, 0, screen_width, screen_height};
		g_ags_force_present.store(true, std::memory_order_release);
	}

	const bool force_present = g_ags_force_present.exchange(false, std::memory_order_acq_rel);
	const bool has_dirty = !SDL_RectEmpty(&dirty_rect);
	const bool state_changed = force_present || has_dirty ||
	    fade_level != g_ags_last_fade_level ||
	    fade_color != g_ags_last_fade_color ||
	    scroll != g_ags_last_scroll ||
	    scanline_texture != g_ags_last_scanline;
	if (!state_changed)
		return;

	if (has_dirty) {
		if (!sdlTexture) {
			if (force_present)
				g_ags_force_present.store(true, std::memory_order_release);
			return;
		}
#ifndef __EMSCRIPTEN__
		if (sdl_upscaler_is_active(&upscaler)) {
			sdl_upscaler_dirty(&upscaler, &dirty_rect);
			if (!g_ags_native_texture_dirty) {
				g_ags_native_dirty_rect = dirty_rect;
				g_ags_native_texture_dirty = true;
			} else {
				SDL_UnionRect(&g_ags_native_dirty_rect, &dirty_rect, &g_ags_native_dirty_rect);
			}
		} else {
			SDL_Rect upload_rect = dirty_rect;
			if (g_ags_native_texture_dirty)
				SDL_UnionRect(&g_ags_native_dirty_rect, &dirty_rect, &upload_rect);
			if (!upload_native_rect(sdlTexture, hBmpScreen[0], upload_rect)) {
				if (force_present)
					g_ags_force_present.store(true, std::memory_order_release);
				return;
			}
			g_ags_native_texture_dirty = false;
			g_ags_native_dirty_rect = {};
			sdl_upscaler_dirty(&upscaler, &dirty_rect);
		}
#else
		if (!upload_native_rect(sdlTexture, hBmpScreen[0], dirty_rect)) {
			if (force_present)
				g_ags_force_present.store(true, std::memory_order_release);
			return;
		}
#endif
		dirty_rect = {};
	}
#ifndef __EMSCRIPTEN__
	else if (g_ags_native_texture_dirty && !sdl_upscaler_is_active(&upscaler)) {
		if (!sdlTexture) {
			if (force_present)
				g_ags_force_present.store(true, std::memory_order_release);
			return;
		}
		SDL_Rect flush_rect = SDL_RectEmpty(&g_ags_native_dirty_rect)
			? SDL_Rect{0, 0, screen_width, screen_height}
			: g_ags_native_dirty_rect;
		if (!upload_native_rect(sdlTexture, hBmpScreen[0], flush_rect)) {
			if (force_present)
				g_ags_force_present.store(true, std::memory_order_release);
			return;
		}
		g_ags_native_texture_dirty = false;
		g_ags_native_dirty_rect = {};
	}
#endif
	g_ags_last_fade_level = fade_level;
	g_ags_last_fade_color = fade_color;
	g_ags_last_scroll = scroll;
	g_ags_last_scanline = scanline_texture;]=]
  "AGS::update_screen dirty-gated present, background guard, texture resize/reset recovery")
alicehub_patch_replace(patched_ags_cpp
  [=[	SDL_RenderCopy(g_renderer, sdlTexture, &src, &dest);]=]
  [=[#ifndef __EMSCRIPTEN__
	SDL_Texture *display = sdl_upscaler_texture(&upscaler, g_renderer, sdlTexture, hBmpScreen[0], &src);
	if (display == sdlTexture && g_ags_native_texture_dirty) {
		SDL_Rect flush_rect = SDL_RectEmpty(&g_ags_native_dirty_rect)
			? SDL_Rect{0, 0, screen_width, screen_height}
			: g_ags_native_dirty_rect;
		if (upload_native_rect(sdlTexture, hBmpScreen[0], flush_rect)) {
			g_ags_native_texture_dirty = false;
			g_ags_native_dirty_rect = {};
		}
	}
	SDL_RenderCopy(g_renderer, display, &src, &dest);
#else
	SDL_RenderCopy(g_renderer, sdlTexture, &src, &dest);
#endif]=]
  "AGS::update_screen upscale the scrolled game image before fades, scanlines and controls")
alicehub_patch_replace(patched_ags_cpp
  [=[void AGS::fade_out(int duration_ms, bool white)
{
	if (fade_level)
		return;

	fade_color = white ? 255 : 0;

	Uint32 dwStart = SDL_GetTicks();
	while (fade_level < 255) {
		g_nact->sys_sleep(16);
		int t = SDL_GetTicks() - dwStart;
		fade_level = t >= duration_ms ? 255 : t * 255 / duration_ms;
	}
	update_screen();
}

void AGS::fade_in(int duration_ms)
{
	if (fade_level == 0)
		return;

	Uint32 dwStart = SDL_GetTicks();
	while (fade_level > 0) {
		g_nact->sys_sleep(16);
		int t = SDL_GetTicks() - dwStart;
		fade_level = t >= duration_ms ? 0 : (duration_ms - t) * 255 / duration_ms;
	}
	update_screen();
}]=]
  [=[void AGS::fade_out(int duration_ms, bool white)
{
	if (fade_level)
		return;

#ifdef __EMSCRIPTEN__
	duration_ms = system3_scale_sleep_ms(duration_ms);
#endif
	fade_color = white ? 255 : 0;

	Uint32 dwStart = SDL_GetTicks();
	while (fade_level < 255) {
		if (g_nact->is_terminating())
			return;
		g_nact->sys_sleep(16);
		Uint32 t = SDL_GetTicks() - dwStart;
		fade_level = (duration_ms <= 0 || t >= static_cast<Uint32>(duration_ms))
			? 255 : static_cast<int>((static_cast<uint64_t>(t) * 255u) / static_cast<uint64_t>(duration_ms));
	}
	update_screen();
}

void AGS::fade_in(int duration_ms)
{
	if (fade_level == 0)
		return;

#ifdef __EMSCRIPTEN__
	duration_ms = system3_scale_sleep_ms(duration_ms);
#endif
	Uint32 dwStart = SDL_GetTicks();
	while (fade_level > 0) {
		if (g_nact->is_terminating())
			return;
		g_nact->sys_sleep(16);
		Uint32 t = SDL_GetTicks() - dwStart;
		fade_level = (duration_ms <= 0 || t >= static_cast<Uint32>(duration_ms))
			? 0 : static_cast<int>((static_cast<uint64_t>(static_cast<Uint32>(duration_ms) - t) * 255u) / static_cast<uint64_t>(duration_ms));
	}
	update_screen();
}]=]
  "AGS::fade_out and fade_in terminate and zero-duration guards")
alicehub_patch_replace(patched_ags_cpp
  [=[bool EMSCRIPTEN_KEEPALIVE save_screenshot(const char* path) {
	return g_nact->ags->save_screenshot(path);
}

void EMSCRIPTEN_KEEPALIVE load_censor_list(const char *path) {
	return g_nact->ags->load_censor_list(path);
}]=]
  [=[bool EMSCRIPTEN_KEEPALIVE save_screenshot(const char* path) {
	if (!g_nact || !g_nact->ags || !path || !path[0])
		return false;
	return g_nact->ags->save_screenshot(path);
}

void EMSCRIPTEN_KEEPALIVE load_censor_list(const char *path) {
	if (!g_nact || !g_nact->ags)
		return;
	g_nact->ags->load_censor_list(path);
}]=]
  "ags.cpp null-guard save_screenshot and load_censor_list")

# --- Patch sys/nact_input.cpp (orphan-safe touch tracking, rapid-tap wait_key_release, lifecycle hooks; Switch/Linux layer on top) ---
set(orig_nact_input "${src}/sys/nact_input.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_nact_input}")
file(READ "${orig_nact_input}" patched_nact_input)
alicehub_patch_replace(patched_nact_input
  [=[extern SDL_Window* g_window;
static int mousex, mousey, wheel;
static TouchState touch_state = TOUCH_NONE;]=]
  [=[#include <algorithm>
#include <vector>

extern SDL_Window* g_window;
extern SDL_Renderer* g_renderer;
void ags_set_backgrounded(bool backgrounded);
void ags_request_present();
void ags_mark_textures_lost();
void system3_set_audio_paused(bool paused);
void system3_handle_audio_device_removed(uint32_t dev);
void system3_retry_audio_device();
#ifdef __EMSCRIPTEN__
void system3_set_ctrl_key_held(bool held);
#endif
extern "C" void alicehub_sys3_on_background(bool bg);

struct ActiveTouchFinger {
	SDL_TouchID touch_id;
	SDL_FingerID finger_id;
	bool is_edge;
};

static int mousex, mousey, wheel;
static TouchState touch_state = TOUCH_NONE;
static TouchState pending_touch_tap = TOUCH_NONE;
static Uint32 pending_touch_tap_tick = 0;
static std::vector<ActiveTouchFinger> active_touch_fingers;
static int touch_gesture_max_fingers = 0;
static bool ignore_pending_touch_tap = false;
static bool last_key_from_pointer = false;

static void recompute_touch_state()
{
	const size_t count = active_touch_fingers.size();
	if (count == 0) {
		touch_state = TOUCH_NONE;
		touch_gesture_max_fingers = 0;
	} else if (touch_gesture_max_fingers >= 3) {
		touch_state = TOUCH_NONE;
		pending_touch_tap = TOUCH_NONE;
	} else if (touch_gesture_max_fingers == 2) {
		touch_state = (count == 2) ? TOUCH_RBUTTON : TOUCH_NONE;
	} else if (count == 1) {
		touch_state = active_touch_fingers[0].is_edge ? TOUCH_RBUTTON : TOUCH_LBUTTON;
	} else if (count == 2) {
		touch_state = TOUCH_RBUTTON;
	} else {
		touch_state = TOUCH_NONE;
		pending_touch_tap = TOUCH_NONE;
	}
}

static void clear_touch_tracking()
{
	touch_state = TOUCH_NONE;
	pending_touch_tap = TOUCH_NONE;
	pending_touch_tap_tick = 0;
	active_touch_fingers.clear();
	touch_gesture_max_fingers = 0;
	ignore_pending_touch_tap = false;
}

static void reconcile_touch_fingers(bool before_new_press = false)
{
	if (active_touch_fingers.empty())
		return;
	// SDL's live snapshot may already exclude fingers whose UP is still queued
	// after this DOWN. Those fingers overlap the new press and are not orphans.
	SDL_Event releases[16];
	int release_count = 0;
	if (before_new_press) {
		release_count = SDL_PeepEvents(releases, SDL_arraysize(releases), SDL_PEEKEVENT,
		                               SDL_FINGERUP, SDL_FINGERUP);
		if (release_count < 0 || release_count == SDL_arraysize(releases))
			return; // Incomplete snapshot: defer pruning until after the pump.
	}
	const size_t before = active_touch_fingers.size();
	active_touch_fingers.erase(
		std::remove_if(active_touch_fingers.begin(), active_touch_fingers.end(),
			[&](const ActiveTouchFinger& f) {
				for (int i = 0; i < release_count; ++i) {
					const auto& up = releases[i].tfinger;
					if (up.touchId == f.touch_id && up.fingerId == f.finger_id)
						return false;
				}
				int n = SDL_GetNumTouchFingers(f.touch_id);
				if (n <= 0)
					return true;
				bool any_valid = false;
				for (int i = 0; i < n; ++i) {
					SDL_Finger* lf = SDL_GetTouchFinger(f.touch_id, i);
					if (!lf)
						continue;
					any_valid = true;
					if (lf->id == f.finger_id)
						return false;
				}
				return any_valid;
			}),
		active_touch_fingers.end());
	if (active_touch_fingers.size() != before) {
		// A missed UP must preserve the gesture peak until the last finger lifts.
		if (active_touch_fingers.empty()) {
			pending_touch_tap = TOUCH_NONE;
		}
		recompute_touch_state();
	}
}

void system3_clear_touch_tracking()
{
	clear_touch_tracking();
}

bool system3_last_key_from_pointer()
{
	return last_key_from_pointer;
}

bool system3_has_active_touch()
{
	return !active_touch_fingers.empty() || pending_touch_tap != TOUCH_NONE;
}

void system3_reset_input_state()
{
	mousex = 0;
	mousey = 0;
	wheel = 0;
	last_key_from_pointer = false;
	clear_touch_tracking();
#ifdef __EMSCRIPTEN__
	system3_set_ctrl_key_held(false);
#endif
}

extern "C" void system3_drain_stale_taps_after_wait(void)
{
	SDL_PumpEvents();
	SDL_FlushEvent(SDL_FINGERDOWN);
	SDL_FlushEvent(SDL_FINGERUP);
	SDL_FlushEvent(SDL_FINGERMOTION);
	SDL_FlushEvent(SDL_MOUSEBUTTONDOWN);
	SDL_FlushEvent(SDL_MOUSEBUTTONUP);
	clear_touch_tracking();
}

extern "C" void alicehub_system3_on_background(bool paused)
{
	clear_touch_tracking();
	ags_set_backgrounded(paused);
	system3_set_audio_paused(paused);
	alicehub_sys3_on_background(paused);
	if (paused) {
		if (g_renderer)
			SDL_RenderFlush(g_renderer);
	} else {
		system3_retry_audio_device();
		ags_request_present();
	}
}

extern "C" void alicehub_system3_retry_audio(void)
{
	system3_retry_audio_device();
}]=]
  "nact_input system3_reset_input_state and orphan-pruning touch tracking")
alicehub_patch_replace(patched_nact_input
  [=[void NACT::handle_event(SDL_Event e)
{
	if (handle_platform_event(e))
		return;]=]
  [=[void NACT::handle_event(SDL_Event e)
{
	if (e.type == SDL_APP_WILLENTERBACKGROUND ||
	    e.type == SDL_APP_DIDENTERBACKGROUND) {
		clear_touch_tracking();
#ifdef __EMSCRIPTEN__
		system3_set_ctrl_key_held(false);
#endif
		ags_set_backgrounded(true);
		system3_set_audio_paused(true);
		if (e.type == SDL_APP_DIDENTERBACKGROUND) {
			alicehub_sys3_on_background(true);
		}
		if (e.type == SDL_APP_WILLENTERBACKGROUND && g_renderer) {
			SDL_RenderFlush(g_renderer);
		}
	} else if (e.type == SDL_APP_WILLENTERFOREGROUND ||
	           e.type == SDL_APP_DIDENTERFOREGROUND) {
		clear_touch_tracking();
		ags_set_backgrounded(false);
		system3_set_audio_paused(false);
		if (e.type == SDL_APP_WILLENTERFOREGROUND) {
			alicehub_sys3_on_background(false);
		}
		system3_retry_audio_device();
		ags_request_present();
	} else if (e.type == SDL_AUDIODEVICEREMOVED) {
		if (!e.adevice.iscapture)
			system3_handle_audio_device_removed(e.adevice.which);
	} else if (e.type == SDL_AUDIODEVICEADDED) {
		if (!e.adevice.iscapture)
			system3_retry_audio_device();
	} else if (e.type == SDL_RENDER_DEVICE_RESET ||
	           e.type == SDL_RENDER_TARGETS_RESET) {
		ags_mark_textures_lost();
		ags_request_present();
	} else if (e.type == SDL_WINDOWEVENT) {
		if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST ||
		    e.window.event == SDL_WINDOWEVENT_MINIMIZED ||
		    e.window.event == SDL_WINDOWEVENT_LEAVE) {
			clear_touch_tracking();
#ifdef __EMSCRIPTEN__
			if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST ||
			    e.window.event == SDL_WINDOWEVENT_MINIMIZED)
				system3_set_ctrl_key_held(false);
#endif
		}
		if (e.window.event == SDL_WINDOWEVENT_EXPOSED ||
		    e.window.event == SDL_WINDOWEVENT_RESIZED ||
		    e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
		    e.window.event == SDL_WINDOWEVENT_RESTORED) {
			ags_request_present();
		}
#ifdef __EMSCRIPTEN__
	} else if (e.type == SDL_KEYDOWN) {
		if (e.key.keysym.scancode == SDL_SCANCODE_LCTRL ||
		    e.key.keysym.scancode == SDL_SCANCODE_RCTRL) {
			system3_set_ctrl_key_held(true);
		}
	} else if (e.type == SDL_KEYUP) {
		if (e.key.keysym.scancode == SDL_SCANCODE_LCTRL ||
		    e.key.keysym.scancode == SDL_SCANCODE_RCTRL) {
			const Uint8* ks = SDL_GetKeyboardState(NULL);
			bool held = ks && (ks[SDL_SCANCODE_LCTRL] || ks[SDL_SCANCODE_RCTRL]);
			system3_set_ctrl_key_held(held);
		}
#endif
	}
	if (handle_platform_event(e))
		return;]=]
  "nact_input lifecycle, background pause/flush, render reset, and touch reset")
alicehub_patch_replace(patched_nact_input
  [=[	case SDL_FINGERDOWN:
	case SDL_FINGERUP:
	case SDL_FINGERMOTION:
		mousex = e.tfinger.x * ags->screen_width;
		mousey = e.tfinger.y * ags->screen_height;
		switch (SDL_GetNumTouchFingers(e.tfinger.touchId)) {
		case 0:
			touch_state = TOUCH_NONE;
			break;
		case 1:
			// A touch outside of the viewport (SDL clamps it to 0.0-1.0) is
			// a right-click.
			if (e.tfinger.x == 0.0f || e.tfinger.x == 1.0f ||
				e.tfinger.y == 0.0f || e.tfinger.y == 1.0f) {
				touch_state = TOUCH_RBUTTON;
			} else {
				touch_state = TOUCH_LBUTTON;
			}
			break;
		case 2:
			// Two-finger touch is a right-click.
			touch_state = TOUCH_RBUTTON;
			break;
		}
		break;]=]
  [=[	case SDL_FINGERDOWN:
	case SDL_FINGERUP:
	case SDL_FINGERMOTION:
		{
			auto it = std::find_if(active_touch_fingers.begin(), active_touch_fingers.end(),
				[&](const ActiveTouchFinger& f) {
					return f.touch_id == e.tfinger.touchId && f.finger_id == e.tfinger.fingerId;
				});
			// After focus loss, stale motion and releases cannot start a new press or move the cursor.
			if (e.type != SDL_FINGERDOWN && it == active_touch_fingers.end())
				break;
			mousex = e.tfinger.x * ags->screen_width;
			mousey = e.tfinger.y * ags->screen_height;
			const bool is_edge = e.tfinger.x <= 0.0f || e.tfinger.x >= 1.0f ||
				e.tfinger.y <= 0.0f || e.tfinger.y >= 1.0f;
			const TouchState single_touch = is_edge ? TOUCH_RBUTTON : TOUCH_LBUTTON;
			const int live_fingers = SDL_GetNumTouchFingers(e.tfinger.touchId);
			const Uint32 now_ticks = SDL_GetTicks();
			Uint32 tap_tick = e.tfinger.timestamp;
			if (tap_tick == 0 || SDL_TICKS_PASSED(tap_tick, now_ticks)) {
				tap_tick = now_ticks;
			}

			if (e.type == SDL_FINGERDOWN) {
				if (it != active_touch_fingers.end()) {
					it->is_edge = is_edge;
				} else if (active_touch_fingers.size() < 16) {
					active_touch_fingers.push_back({e.tfinger.touchId, e.tfinger.fingerId, is_edge});
				}
				int active_count = static_cast<int>(active_touch_fingers.size());
				if (active_count > touch_gesture_max_fingers) {
					touch_gesture_max_fingers = active_count;
				}
				int effective_gesture = std::max(touch_gesture_max_fingers, live_fingers);
				if (effective_gesture == 1) {
					pending_touch_tap = single_touch;
					pending_touch_tap_tick = tap_tick;
				} else if (effective_gesture == 2) {
					pending_touch_tap = TOUCH_RBUTTON;
					pending_touch_tap_tick = tap_tick;
				} else {
					pending_touch_tap = TOUCH_NONE;
				}
			} else if (e.type == SDL_FINGERMOTION) {
				it->is_edge = is_edge;
			} else if (e.type == SDL_FINGERUP) {
				active_touch_fingers.erase(it);
				if (active_touch_fingers.empty()) {
					touch_gesture_max_fingers = 0;
				}
			}

			if (live_fingers >= 3) {
				touch_state = TOUCH_NONE;
				pending_touch_tap = TOUCH_NONE;
				if (live_fingers > touch_gesture_max_fingers) {
					touch_gesture_max_fingers = live_fingers;
				}
			} else if (live_fingers == 0) {
				touch_state = TOUCH_NONE;
				if (active_touch_fingers.empty()) {
					touch_gesture_max_fingers = 0;
				}
			} else {
				recompute_touch_state();
			}
		}
		break;]=]
  "nact_input event-timestamp tap latch and orphan-safe finger tracking")
alicehub_patch_replace(patched_nact_input
  [=[void NACT::pump_events()
{
	SDL_Event e;
	while (SDL_PollEvent(&e)) {
		handle_event(std::move(e));
	}
}]=]
  [=[void NACT::pump_events()
{
	SDL_Event e;
	bool check_previous_fingers = !active_touch_fingers.empty();
	while (SDL_PollEvent(&e)) {
		// Prune stale IDs before a new press, but keep same-batch DOWNs together
		// even when SDL already reports zero live fingers for a quick tap.
		if (check_previous_fingers && e.type == SDL_FINGERDOWN) {
			reconcile_touch_fingers(true);
			check_previous_fingers = false;
		}
		handle_event(std::move(e));
	}
	reconcile_touch_fingers();
}]=]
  "nact_input reconcile orphaned touch fingers after pump_events")
alicehub_patch_replace(patched_nact_input
  [=[	if(key[SDL_SCANCODE_RETURN] || mouse & SDL_BUTTON_LMASK || touch_state == TOUCH_LBUTTON) val |= 0x10;
	if(key[SDL_SCANCODE_SPACE ] || mouse & SDL_BUTTON_RMASK || touch_state == TOUCH_RBUTTON) val |= 0x20;]=]
  [=[	TouchState active_touch = touch_state;
	if (!ignore_pending_touch_tap) {
		if (active_touch == TOUCH_NONE && pending_touch_tap != TOUCH_NONE &&
#ifdef ALICEHUB_VITA
		    static_cast<Uint32>(SDL_GetTicks() - pending_touch_tap_tick) <= 600u) {
#else
		    static_cast<Uint32>(SDL_GetTicks() - pending_touch_tap_tick) <= 250u) {
#endif
			active_touch = pending_touch_tap;
		}
		pending_touch_tap = TOUCH_NONE;
	}
	last_key_from_pointer = ((mouse & (SDL_BUTTON_LMASK | SDL_BUTTON_RMASK)) != 0) || active_touch != TOUCH_NONE;
	if(key[SDL_SCANCODE_RETURN] || mouse & SDL_BUTTON_LMASK || active_touch == TOUCH_LBUTTON) val |= 0x10;
	if(key[SDL_SCANCODE_SPACE ] || mouse & SDL_BUTTON_RMASK || active_touch == TOUCH_RBUTTON) val |= 0x20;]=]
  "nact_input consume pending_touch_tap in get_key unless waiting for release")
alicehub_patch_replace(patched_nact_input
  [=[void NACT::wait_key_release(uint8_t mask) {
	while (!terminate && (get_key() & mask))
		sys_sleep(16);
}]=]
  [=[void NACT::wait_key_release(uint8_t mask) {
	struct ScopedIgnorePendingTap {
		bool prev;
		ScopedIgnorePendingTap() : prev(ignore_pending_touch_tap) { ignore_pending_touch_tap = true; }
		~ScopedIgnorePendingTap() { ignore_pending_touch_tap = prev; }
	};
	pending_touch_tap = TOUCH_NONE;
	ScopedIgnorePendingTap guard;
	while (!terminate && (get_key(false) & mask))
		sys_sleep(16);
}]=]
  "nact_input wait_key_release waits only for held input, never looping on quick taps")
alicehub_patch_replace(patched_nact_input
  [=[	int buttonid = 0;
	if (SDL_ShowMessageBox(&messagebox_data, &buttonid) < 0) {
		WARNING("error displaying message box");
		buttonid = 1;
	}]=]
  [=[	clear_touch_tracking();
	int buttonid = 0;
	if (SDL_ShowMessageBox(&messagebox_data, &buttonid) < 0) {
		WARNING("error displaying message box");
		buttonid = 1;
	}
	clear_touch_tracking();]=]
  "nact_input clear touch tracking around quit dialog")

# --- Patch sdlmain.cpp (mobile SDL hints + VSync renderer; platform branches layer on top below) ---
set(orig_sdlmain_cpp "${src}/sdlmain.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${orig_sdlmain_cpp}")
file(READ "${orig_sdlmain_cpp}" patched_sdlmain_cpp)
alicehub_patch_replace(patched_sdlmain_cpp
  [=[	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");]=]
  [=[	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
	SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");
	SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
	SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE_PAUSEAUDIO, "1");
	SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1");]=]
  "sdlmain.cpp mobile hints and vsync")
alicehub_patch_replace(patched_sdlmain_cpp
  [=[int main(int argc, char *argv[])
{]=]
  [=[#ifdef __ANDROID__
void alicehub_sys3_init_android_logging(int argc, char **argv);
SDL_Renderer *alicehub_sys3_create_android_renderer(SDL_Window *window);
#endif

int main(int argc, char *argv[])
{
#ifdef __ANDROID__
	alicehub_sys3_init_android_logging(argc, argv);
#endif]=]
  "sdlmain.cpp Android developer logging hook")
alicehub_patch_replace(patched_sdlmain_cpp
  [=[	g_renderer = SDL_CreateRenderer(g_window, -1, 0);]=]
  [=[#ifdef __ANDROID__
	g_renderer = alicehub_sys3_create_android_renderer(g_window);
#elif defined(__EMSCRIPTEN__)
	g_renderer = SDL_CreateRenderer(g_window, -1, 0);
#else
	extern bool alicehub_sys3_init_pacing();
	bool sys3_vsync = alicehub_sys3_init_pacing();
	g_renderer = SDL_CreateRenderer(g_window, -1, SDL_RENDERER_ACCELERATED | (sys3_vsync ? SDL_RENDERER_PRESENTVSYNC : 0));
	if (!g_renderer)
		g_renderer = SDL_CreateRenderer(g_window, -1, 0);
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX)
	{
		const char *fs_env = getenv("ALICEHUB_FULLSCREEN");
		if (fs_env && (!strcmp(fs_env, "1") || !strcmp(fs_env, "true") || !strcmp(fs_env, "on"))) {
			SDL_SetWindowFullscreen(g_window, SDL_WINDOW_FULLSCREEN_DESKTOP);
		}
	}
#endif
#endif]=]
  "sdlmain.cpp VSync and Android developer renderer with fallback")
alicehub_patch_replace(patched_sdlmain_cpp
  [=[		FILEIO::set_savedir(path);
	}]=]
  [=[		FILEIO::set_savedir(path);
	} else {
		FILEIO::set_savedir(".");
	}]=]
  "sdlmain.cpp reset FILEIO::savedir when save_dir is empty")
alicehub_patch_replace(patched_sdlmain_cpp
  [=[	EM_ASM_ARGS({ xsystem35.shell.setWindowTitle(UTF8ToString($0), UTF8ToString($1)); }, title.c_str(), game_id.name);]=]
  [=[	EM_ASM({ if (globalThis.xsystem35?.shell?.setWindowTitle) globalThis.xsystem35.shell.setWindowTitle(UTF8ToString($0), UTF8ToString($1)); }, title.c_str(), game_id.name ? game_id.name : "");]=]
  "sdlmain.cpp modernize EM_ASM_ARGS for Emscripten 7.0.5")
alicehub_patch_replace(patched_sdlmain_cpp
  [=[	EM_ASM( xsystem35.shell.windowSizeChanged(); );]=]
  [=[	EM_ASM({ if (globalThis.xsystem35?.shell?.windowSizeChanged) globalThis.xsystem35.shell.windowSizeChanged(); });]=]
  "sdlmain.cpp safe windowSizeChanged call on Emscripten")

alicehub_patch_replace(patched_ags_cpp
  [=[	SDL_RenderPresent(g_renderer);]=]
  [=[	extern void alicehub_sys3_before_present();
	alicehub_sys3_before_present();
	SDL_RenderPresent(g_renderer);
	extern void alicehub_sys3_frame_presented();
	alicehub_sys3_frame_presented();]=]
  "ags.cpp frame pacing and HUD sampling around a dirty present")

if(NOT NINTENDO_SWITCH AND NOT ALICEHUB_LINUX)
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ags.cpp" CONTENT "${patched_ags_cpp}" @ONLY)
  list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/ags.cpp")
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nact_input.cpp" CONTENT "${patched_nact_input}" @ONLY)
  list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/nact_input.cpp")
endif()

if(ANDROID)
  add_library(system3 SHARED)
  target_link_options(system3 PRIVATE "LINKER:-z,max-page-size=16384" "LINKER:--exclude-libs,ALL")
  set(android_nact "${src}/android/nact_android.cpp")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${android_nact}")
  file(READ "${android_nact}" patched_android_nact)
  alicehub_patch_replace(patched_android_nact
    [=[void NACT::text_dialog()
{
	JNILocalFrame jni(16);
	if (!jni.env())
		return;

	std::string oldstr = encoding->toUtf8(tvar[tvar_index - 1]);
	jstring joldstr = jni.env()->NewStringUTF(oldstr.c_str());
	if (!joldstr) {
		WARNING("Failed to allocate a string");
		return;
	}
	jmethodID mid = jni.GetMethodID("inputString", "(" STRING "I)" STRING);
	jstring jnewstr = (jstring)jni.env()->CallObjectMethod(jni.context(), mid, joldstr, tvar_maxlen);
	if (!jnewstr)
		return;
	const char* newstr_utf8 = jni.env()->GetStringUTFChars(jnewstr, NULL);
	tvar[tvar_index - 1] = encoding->fromUtf8(newstr_utf8);
	jni.env()->ReleaseStringUTFChars(jnewstr, newstr_utf8);
}]=]
    [=[#include <vector>

static jstring utf8_to_jstring_safe(JNIEnv* env, const std::string& utf8)
{
	std::vector<jchar> utf16;
	utf16.reserve(utf8.size());
	const unsigned char* p = reinterpret_cast<const unsigned char*>(utf8.data());
	const unsigned char* end = p + utf8.size();
	while (p < end) {
		uint32_t cp = 0xfffd;
		if (*p < 0x80) {
			cp = *p++;
		} else if (*p >= 0xc2 && *p <= 0xdf && p + 2 <= end && (p[1] & 0xc0) == 0x80) {
			cp = ((p[0] & 0x1f) << 6) | (p[1] & 0x3f);
			p += 2;
		} else if (*p >= 0xe0 && *p <= 0xef && p + 3 <= end &&
		           (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80) {
			cp = ((p[0] & 0x0f) << 12) | ((p[1] & 0x3f) << 6) | (p[2] & 0x3f);
			if (cp < 0x800 || (cp >= 0xd800 && cp <= 0xdfff))
				cp = 0xfffd;
			p += 3;
		} else if (*p >= 0xf0 && *p <= 0xf4 && p + 4 <= end &&
		           (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80 && (p[3] & 0xc0) == 0x80) {
			cp = ((p[0] & 0x07) << 18) | ((p[1] & 0x3f) << 12) | ((p[2] & 0x3f) << 6) | (p[3] & 0x3f);
			if (cp < 0x10000 || cp > 0x10ffff)
				cp = 0xfffd;
			p += 4;
		} else {
			p++;
		}
		if (cp <= 0xffff) {
			utf16.push_back(static_cast<jchar>(cp));
		} else {
			cp -= 0x10000;
			utf16.push_back(static_cast<jchar>(0xd800 | (cp >> 10)));
			utf16.push_back(static_cast<jchar>(0xdc00 | (cp & 0x3ff)));
		}
	}
	return env->NewString(utf16.data(), static_cast<jsize>(utf16.size()));
}

void system3_clear_touch_tracking();
void ags_mark_textures_lost();

void NACT::text_dialog()
{
	if (tvar_index < 1 || tvar_index > MAX_STRVAR)
		return;
	JNILocalFrame jni(16);
	if (!jni.env())
		return;

	std::string oldstr = encoding->toUtf8(tvar[tvar_index - 1]);
	jstring joldstr = utf8_to_jstring_safe(jni.env(), oldstr);
	if (!joldstr) {
		WARNING("Failed to allocate a string");
		return;
	}
	system3_clear_touch_tracking();
	jmethodID mid = jni.GetMethodID("inputString", "(" STRING "I)" STRING);
	jstring jnewstr = (jstring)jni.env()->CallObjectMethod(jni.context(), mid, joldstr, tvar_maxlen);
	system3_clear_touch_tracking();
	if (!jnewstr)
		return;
	const char* newstr_utf8 = jni.env()->GetStringUTFChars(jnewstr, NULL);
	if (newstr_utf8) {
		tvar[tvar_index - 1] = encoding->fromUtf8(newstr_utf8);
		jni.env()->ReleaseStringUTFChars(jnewstr, newstr_utf8);
	}
}]=]
    "System 3 Android text_dialog bounds & UTF-16 JNI safety")
  alicehub_patch_replace(patched_android_nact
    [=[bool NACT::handle_platform_event(const SDL_Event& e)
{
	return false;
}]=]
    [=[#include "ags.h"

bool NACT::handle_platform_event(const SDL_Event& e)
{
	if (e.type == SDL_RENDER_DEVICE_RESET || e.type == SDL_RENDER_TARGETS_RESET) {
		ags_mark_textures_lost();
		ags->invalidate_screen(0, 0, ags->screen_width, ags->screen_height);
		return true;
	}
	if (e.type == SDL_APP_DIDENTERFOREGROUND) {
		ags->invalidate_screen(0, 0, ags->screen_width, ags->screen_height);
		return true;
	}
	return false;
}]=]
    "System 3 Android redraw patch")
  file(CONFIGURE OUTPUT nact_android.cpp CONTENT "${patched_android_nact}" @ONLY)
  target_include_directories(system3 PRIVATE "${src}/android")
  target_sources(system3 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/nact_android.cpp")
  target_link_libraries(system3 PRIVATE log)
elseif(ALICEHUB_IOS)
  enable_language(OBJC OBJCXX)
  add_library(system3 STATIC)
  target_compile_definitions(system3 PRIVATE SDL_MAIN_HANDLED ALICEHUB_IOS)
  set(ios_main "${patched_sdlmain_cpp}")
  alicehub_patch_replace(ios_main
    [=[int main(int argc, char *argv[])
{]=]
    [=[int main(int argc, char *argv[])
{
	system3_reset_input_state();
	try {]=]
    "System 3 iOS try wrapper begin")
  alicehub_patch_replace(ios_main
    [=[	SDL_DestroyRenderer(g_renderer);
	SDL_DestroyWindow(g_window);
	SDL_Quit();

#ifdef __SWITCH__
	romfsExit();
#endif

    return exit_code;
}]=]
    [=[	if (g_renderer) {
		SDL_DestroyRenderer(g_renderer);
		g_renderer = nullptr;
	}
	if (g_window) {
		SDL_DestroyWindow(g_window);
		g_window = nullptr;
	}
	SDL_Quit();
	FILEIO::set_savedir(".");
	system3_reset_input_state();
	return exit_code;
	} catch (const System3IosError&) {
		g_nact.reset();
		if (g_renderer) {
			SDL_DestroyRenderer(g_renderer);
			g_renderer = nullptr;
		}
		if (g_window) {
			SDL_DestroyWindow(g_window);
			g_window = nullptr;
		}
		SDL_Quit();
		FILEIO::set_savedir(".");
		system3_reset_input_state();
		return 1;
	}
}]=]
    "System 3 iOS catch wrapper & teardown")
  alicehub_patch_replace(ios_main
    [=[	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "system3", buf, g_window);
	exit(1);]=]
    [=[	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "system3", buf, g_window);
	throw System3IosError{};]=]
    "System 3 iOS sys_error exception throw")
  set(sdlmain_source "${CMAKE_CURRENT_BINARY_DIR}/sdlmain.cpp")
  file(CONFIGURE OUTPUT "${sdlmain_source}" CONTENT "namespace { struct System3IosError {}; }\nvoid system3_reset_input_state();\n${ios_main}" @ONLY)
  set_source_files_properties("${sdlmain_source}" PROPERTIES
    COMPILE_DEFINITIONS "main=system3_entry;SDL_CreateWindow=alicehub_system3_create_window;SDL_CreateRenderer=alicehub_system3_create_renderer;SDL_DestroyRenderer=alicehub_system3_destroy_renderer")
  target_sources(system3 PRIVATE nact.ios.mm window.ios.m)
  set_target_properties(system3 PROPERTIES OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED ON)
  set_source_files_properties(nact.ios.mm window.ios.m PROPERTIES COMPILE_OPTIONS -fobjc-arc)
elseif(NINTENDO_SWITCH)
  add_executable(system3 "${src}/generic/nact_generic.cpp")
  set(switch_input "${patched_nact_input}")
  set(quit_dialog "case SDL_QUIT:\n\t\tshow_quit_dialog();")
  string(FIND "${switch_input}" "${quit_dialog}" quit_offset)
  if(quit_offset EQUAL -1)
    message(FATAL_ERROR "Could not apply System 3 Switch quit patch")
  endif()
  string(REPLACE "${quit_dialog}" "case SDL_QUIT:\n\t\tquit(0);" switch_input "${switch_input}")
  foreach(button A B)
    set(call "SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_${button})")
    string(FIND "${switch_input}" "${call}" button_offset)
    if(button_offset EQUAL -1)
      message(FATAL_ERROR "Could not apply System 3 Switch button ${button} patch")
    endif()
    string(REPLACE "${call}"
      "SDL_GameControllerGetButton(sdl_gamecontroller, alicehub_switch_face_button(sdl_gamecontroller, SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(sdl_gamecontroller)), SDL_CONTROLLER_BUTTON_${button}))"
      switch_input "${switch_input}")
  endforeach()
  set(touch_dispatch "void NACT::handle_event(SDL_Event e)\n{")
  set(controller_poll "\tif(sdl_gamecontroller) {")
  set(return_keys "\treturn val;\n}\n\nvoid NACT::wait_key_release")
  set(finger_count "SDL_GetNumTouchFingers(e.tfinger.touchId)")
  foreach(fragment touch_dispatch controller_poll return_keys finger_count)
    string(FIND "${switch_input}" "${${fragment}}" offset)
    if(offset EQUAL -1)
      message(FATAL_ERROR "Could not apply System 3 Switch profile patch: ${fragment}")
    endif()
  endforeach()
  string(REPLACE "${touch_dispatch}" "${touch_dispatch}\n\tif (switch_controls_touch(&e)) {\n\t\tif (e.type == SDL_FINGERDOWN || e.type == SDL_FINGERUP)\n\t\t\tags_request_present();\n\t\treturn;\n\t}" switch_input "${switch_input}")
  string(REPLACE "${finger_count}" "switch_controls_game_fingers(&e.tfinger)" switch_input "${switch_input}")
  string(REPLACE "${controller_poll}" "\tbool use_profile = switch_controls_remapping();\n${controller_poll}" switch_input "${switch_input}")
  string(REPLACE "if(SDL_GameControllerGetButton(" "if(!use_profile && SDL_GameControllerGetButton(" switch_input "${switch_input}")
  string(REPLACE "if(!use_profile && SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_DPAD_" "if((!use_profile && SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_DPAD_" switch_input "${switch_input}")
  string(REPLACE ") || SDL_GameControllerGetAxis" ")) || SDL_GameControllerGetAxis" switch_input "${switch_input}")
  string(REPLACE "${return_keys}" "\tif (use_profile)\n\t\tval |= switch_controls_buttons(switch_controls_gamecontroller(sdl_gamecontroller)) & 0xff;\n${return_keys}" switch_input "${switch_input}")
  set(input_pump "void NACT::pump_events()\n{\n")
  string(FIND "${switch_input}" "${input_pump}" pump_offset)
  if(pump_offset EQUAL -1)
    message(FATAL_ERROR "Could not apply System 3 Switch runtime menu patch")
  endif()
  string(REPLACE "${input_pump}"
    "${input_pump}\tif (switch_menu_system3_poll(ags, msgskip)) {\n\t\tclear_touch_tracking();\n\t\twheel = 0;\n\t\tags_request_present();\n\t}\n"
    switch_input "${switch_input}")
  file(CONFIGURE OUTPUT nact_input.cpp CONTENT "#include \"controller.h\"\n#include \"hub/controller_runtime.h\"\nclass AGS;\nclass MsgSkip;\nbool switch_menu_system3_poll(AGS *, MsgSkip *);\n${switch_input}" @ONLY)
  list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/nact_input.cpp")
  set(switch_ags "${patched_ags_cpp}")
  set(present "\tSDL_RenderPresent(g_renderer);")
  string(FIND "${switch_ags}" "${present}" offset)
  if(offset EQUAL -1)
    message(FATAL_ERROR "Could not apply System 3 Switch overlay draw patch")
  endif()
  string(REPLACE "${present}" "\tswitch_controls_draw_sdl(g_renderer);\n${present}" switch_ags "${switch_ags}")
  file(CONFIGURE OUTPUT ags.cpp CONTENT "#include \"hub/controller_runtime.h\"\n${switch_ags}" @ONLY)
  list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/ags.cpp")
  set(switch_main "${patched_sdlmain_cpp}")
  set(startup_begin "\tGameId game_id(config);")
  set(startup_end "\n\tg_nact.reset(NACT::create(config, game_id));\n")
  set(fatal_dialog "\tSDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, \"system3\", buf, g_window);")
  foreach(fragment startup_begin startup_end fatal_dialog)
    string(FIND "${switch_main}" "${${fragment}}" offset)
    if(offset EQUAL -1)
      message(FATAL_ERROR "Could not apply System 3 Switch startup patch: ${fragment}")
    endif()
  endforeach()
  string(REPLACE "${startup_begin}" "\tstd::unique_ptr<GameId> game_id_ptr;\n\tswitch_starting = true;\n\ttry {\n\tgame_id_ptr = std::make_unique<GameId>(config);\n\tconst GameId& game_id = *game_id_ptr;" switch_main "${switch_main}")
  string(REPLACE "${startup_end}" "${startup_end}\n\t} catch (const SwitchStartupError&) {\n\t\tswitch_starting = false;\n\t\tg_nact.reset();\n\t\tif (g_renderer) {\n\t\t\tSDL_DestroyRenderer(g_renderer);\n\t\t\tg_renderer = nullptr;\n\t\t}\n\t\tif (g_window) {\n\t\t\tSDL_DestroyWindow(g_window);\n\t\t\tg_window = nullptr;\n\t\t}\n\t\tSDL_Quit();\n\t\tromfsExit();\n\t\treturn 1;\n\t}\n\tswitch_starting = false;\n\tconst GameId& game_id = *game_id_ptr;" switch_main "${switch_main}")
  string(REPLACE "${fatal_dialog}" "\talicehub_switch_set_launch_error(buf);\n\tif (switch_starting) {\n\t\tthrow SwitchStartupError{};\n\t}\n${fatal_dialog}" switch_main "${switch_main}")
  set(sdlmain_source "${CMAKE_CURRENT_BINARY_DIR}/sdlmain.cpp")
  file(CONFIGURE OUTPUT "${sdlmain_source}" CONTENT "#include \"launcher.h\"\nnamespace { struct SwitchStartupError {}; bool switch_starting; }\n${switch_main}" @ONLY)
  set_source_files_properties("${sdlmain_source}" PROPERTIES
    COMPILE_DEFINITIONS "SDL_MAIN_HANDLED;main=system3_switch_entry")
  include(../switch/Packaging.cmake)
  set(romfs "${CMAKE_CURRENT_BINARY_DIR}/romfs")
  file(REMOVE_RECURSE "${romfs}/fonts")
  file(COPY "${system3_source_SOURCE_DIR}/resources/mda" DESTINATION "${romfs}")
  alicehub_switch_package(system3 "${romfs}")
  target_compile_definitions(system3 PRIVATE ALICEHUB_RUNTIME_MENU ALICEHUB_CONTROLS)
  target_sources(system3 PRIVATE ../switch/hub/runtime_menu_system3.cpp)
elseif(ALICEHUB_LINUX)
  add_executable(system3 "${src}/generic/nact_generic.cpp")
  target_compile_definitions(system3 PRIVATE
    _DEFAULT_SOURCE
    ALICEHUB_LINUX
    ALICEHUB_RUNTIME_MENU
    ALICEHUB_CONTROLS
    ALICEHUB_ENGINE="system3")
  if(ALICEHUB_WINDOWS)
    target_compile_definitions(system3 PRIVATE ALICEHUB_WINDOWS SDL_MAIN_HANDLED)
  elseif(ALICEHUB_VITA)
    target_compile_definitions(system3 PRIVATE ALICEHUB_VITA SDL_MAIN_HANDLED)
  endif()
  target_include_directories(system3 PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../switch"
    "${CMAKE_CURRENT_SOURCE_DIR}/../switch/hub")
  set(linux_input "${patched_nact_input}")
  set(touch_dispatch "void NACT::handle_event(SDL_Event e)\n{")
  set(controller_poll "\tif(sdl_gamecontroller) {")
  set(return_keys "\treturn val;\n}\n\nvoid NACT::wait_key_release")
  set(finger_count "SDL_GetNumTouchFingers(e.tfinger.touchId)")
  foreach(fragment touch_dispatch controller_poll return_keys finger_count)
    string(FIND "${linux_input}" "${${fragment}}" offset)
    if(offset EQUAL -1)
      message(FATAL_ERROR "Could not apply System 3 Linux profile patch: ${fragment}")
    endif()
  endforeach()
  string(REPLACE "${touch_dispatch}" "${touch_dispatch}\n\tif (switch_controls_touch(&e)) {\n\t\tif (e.type == SDL_FINGERDOWN || e.type == SDL_FINGERUP)\n\t\t\tags_request_present();\n\t\treturn;\n\t}" linux_input "${linux_input}")
  string(REPLACE "${finger_count}" "switch_controls_game_fingers(&e.tfinger)" linux_input "${linux_input}")
  string(REPLACE "${controller_poll}" "\tbool use_profile = switch_controls_remapping();\n${controller_poll}" linux_input "${linux_input}")
  string(REPLACE "if(SDL_GameControllerGetButton(" "if(!use_profile && SDL_GameControllerGetButton(" linux_input "${linux_input}")
  string(REPLACE "if(!use_profile && SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_DPAD_" "if((!use_profile && SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_DPAD_" linux_input "${linux_input}")
  string(REPLACE ") || SDL_GameControllerGetAxis" ")) || SDL_GameControllerGetAxis" linux_input "${linux_input}")
  string(REPLACE "${return_keys}" "\tif (use_profile)\n\t\tval |= switch_controls_buttons(switch_controls_gamecontroller(sdl_gamecontroller)) & 0xff;\n${return_keys}" linux_input "${linux_input}")
  if(ALICEHUB_WINDOWS)
    string(REPLACE "${controller_poll}" "\tif (!windows_controls_profile() && sdl_gamecontroller) {" linux_input "${linux_input}")
    string(REPLACE "\tif (use_profile)\n\t\tval |= switch_controls_buttons(switch_controls_gamecontroller(sdl_gamecontroller)) & 0xff;"
      [=[	if (use_profile) {
		uint32_t physical = switch_controls_gamecontroller(sdl_gamecontroller);
		if (windows_controls_profile() && sdl_gamecontroller)
			physical |= windows_controls_stick(
				SDL_GameControllerGetAxis(sdl_gamecontroller, SDL_CONTROLLER_AXIS_LEFTX),
				SDL_GameControllerGetAxis(sdl_gamecontroller, SDL_CONTROLLER_AXIS_LEFTY));
		val |= switch_controls_buttons(physical) & 0xff;
	}]=] linux_input "${linux_input}")
    string(REPLACE "${touch_dispatch}"
      [=[void NACT::handle_event(SDL_Event e)
{
	if (e.type == SDL_CONTROLLERDEVICEADDED || e.type == SDL_CONTROLLERDEVICEREMOVED) {
		if (sdl_gamecontroller && !SDL_GameControllerGetAttached(sdl_gamecontroller)) {
			SDL_GameControllerClose(sdl_gamecontroller);
			sdl_gamecontroller = nullptr;
		}
		for (int i = 0; !sdl_gamecontroller && i < SDL_NumJoysticks(); ++i)
			if (SDL_IsGameController(i))
				sdl_gamecontroller = SDL_GameControllerOpen(i);
	}]=] linux_input "${linux_input}")
  elseif(ALICEHUB_VITA)
    set(vita_quit_dialog "case SDL_QUIT:\n\t\tshow_quit_dialog();")
    set(vita_gc_block [=[	bool use_profile = switch_controls_remapping();
	if(sdl_gamecontroller) {
		if((!use_profile && SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_DPAD_UP)) || SDL_GameControllerGetAxis(sdl_gamecontroller, SDL_CONTROLLER_AXIS_LEFTY) <= -8000) val |= 0x01;
		if((!use_profile && SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_DPAD_DOWN)) || SDL_GameControllerGetAxis(sdl_gamecontroller, SDL_CONTROLLER_AXIS_LEFTY) >= 8000) val |= 0x02;
		if((!use_profile && SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_DPAD_LEFT)) || SDL_GameControllerGetAxis(sdl_gamecontroller, SDL_CONTROLLER_AXIS_LEFTX) <= -8000) val |= 0x04;
		if((!use_profile && SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) || SDL_GameControllerGetAxis(sdl_gamecontroller, SDL_CONTROLLER_AXIS_LEFTX) >= 8000) val |= 0x08;
		if(!use_profile && SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_A)) val |= 0x10;
		if(!use_profile && SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_B)) val |= 0x20;
		if(!use_profile && SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_X)) val |= 0x40;
		if(!use_profile && SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_Y)) val |= 0x80;
	}]=])
    set(vita_set_cursor [=[void NACT::set_cursor(int x, int y)
{
	if (!mouse_move_enabled)
		return;
	ags->translate_mouse_coords(&x, &y);
	SDL_WarpMouseInWindow(g_window, x, y);
}]=])
    set(vita_finger_case "\tcase SDL_FINGERDOWN:\n\tcase SDL_FINGERUP:\n\tcase SDL_FINGERMOTION:\n\t\t{")
    foreach(fragment vita_quit_dialog vita_gc_block vita_set_cursor vita_finger_case)
      string(FIND "${linux_input}" "${${fragment}}" offset)
      if(offset EQUAL -1)
        message(FATAL_ERROR "Could not apply System 3 Vita input patch: ${fragment}")
      endif()
    endforeach()
    string(REPLACE "${vita_quit_dialog}" "case SDL_QUIT:\n\t\tquit(0);" linux_input "${linux_input}")
    string(REPLACE "${touch_dispatch}"
      [=[void NACT::handle_event(SDL_Event e)
{
	if (e.type == SDL_CONTROLLERDEVICEADDED || e.type == SDL_CONTROLLERDEVICEREMOVED) {
		if (sdl_gamecontroller && !SDL_GameControllerGetAttached(sdl_gamecontroller)) {
			SDL_GameControllerClose(sdl_gamecontroller);
			sdl_gamecontroller = nullptr;
		}
		for (int i = 0; !sdl_gamecontroller && i < SDL_NumJoysticks(); ++i)
			if (SDL_IsGameController(i))
				sdl_gamecontroller = SDL_GameControllerOpen(i);
	}]=] linux_input "${linux_input}")
    string(REPLACE "${vita_finger_case}"
      [=[	case SDL_FINGERDOWN:
	case SDL_FINGERUP:
	case SDL_FINGERMOTION:
		{
			if (e.tfinger.touchId == 2)
				break;
			if (e.type == SDL_FINGERDOWN)
				vita_sys3_on_touch(static_cast<int>(e.tfinger.x * ags->screen_width), static_cast<int>(e.tfinger.y * ags->screen_height));]=]
      linux_input "${linux_input}")
    string(REPLACE "${vita_gc_block}"
      [=[	bool use_profile = switch_controls_remapping();
	if (sdl_gamecontroller && !use_profile) {
		if (SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_DPAD_UP)) val |= 0x01;
		if (SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_DPAD_DOWN)) val |= 0x02;
		if (SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_DPAD_LEFT)) val |= 0x04;
		if (SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) val |= 0x08;
		SDL_GameControllerButton confirm_btn = hub_vita_confirm_is_circle()
			? SDL_CONTROLLER_BUTTON_B : SDL_CONTROLLER_BUTTON_A;
		SDL_GameControllerButton cancel_btn = hub_vita_confirm_is_circle()
			? SDL_CONTROLLER_BUTTON_A : SDL_CONTROLLER_BUTTON_B;
		if (SDL_GameControllerGetButton(sdl_gamecontroller, confirm_btn)) val |= 0x10;
		if (SDL_GameControllerGetButton(sdl_gamecontroller, cancel_btn)) val |= 0x20;
		if (SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_X) ||
		    SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_START)) val |= 0x40;
		if (SDL_GameControllerGetButton(sdl_gamecontroller, SDL_CONTROLLER_BUTTON_Y)) val |= 0x80;
	}]=] linux_input "${linux_input}")
    string(REPLACE "${vita_set_cursor}"
      [=[void NACT::set_cursor(int x, int y)
{
	if (!mouse_move_enabled)
		return;
	mousex = x;
	mousey = y;
	vita_sys3_sync_cursor(x, y);
	ags->translate_mouse_coords(&x, &y);
	SDL_WarpMouseInWindow(g_window, x, y);
}]=] linux_input "${linux_input}")
    string(REPLACE "\treconcile_touch_fingers();\n}"
      "\treconcile_touch_fingers();\n\tvita_sys3_poll_gamepad(ags, sdl_gamecontroller, mousex, mousey, wheel);\n}"
      linux_input "${linux_input}")
  endif()
  set(input_pump "void NACT::pump_events()\n{\n")
  string(FIND "${linux_input}" "${input_pump}" pump_offset)
  if(pump_offset EQUAL -1)
    message(FATAL_ERROR "Could not apply System 3 Linux runtime menu patch")
  endif()
  string(REPLACE "${input_pump}"
    "${input_pump}\tif (switch_menu_system3_poll(ags, msgskip)) {\n\t\tclear_touch_tracking();\n\t\twheel = 0;\n\t\tags_request_present();\n\t}\n"
    linux_input "${linux_input}")
  if(ALICEHUB_VITA)
    set(vita_cursor_helpers [=[
namespace {
bool g_vita_cur_visible = false;
bool g_vita_cur_init = false;
float g_vita_cur_x = 0.0f;
float g_vita_cur_y = 0.0f;
Uint32 g_vita_cur_last_step = 0;
Uint32 g_vita_cur_last_move = 0;
Uint32 g_vita_cur_last_present = 0;
Uint32 g_vita_wheel_last = 0;
bool g_vita_cur_clicking = false;
bool g_vita_prev_vis = false;
int g_vita_prev_x = -1;
int g_vita_prev_y = -1;
bool g_vita_prev_click = false;

void vita_sys3_sync_cursor(int x, int y)
{
	g_vita_cur_x = static_cast<float>(x);
	g_vita_cur_y = static_cast<float>(y);
	g_vita_cur_init = true;
}

void vita_sys3_on_touch(int x, int y)
{
	vita_sys3_sync_cursor(x, y);
	if (g_vita_cur_visible) {
		g_vita_cur_visible = false;
		ags_request_present();
	}
}

void vita_sys3_poll_gamepad(AGS *ags_ptr, SDL_GameController *&ctrl, int &mx, int &my, int &wheel_val)
{
	if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER))
		SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
	if (ctrl && !SDL_GameControllerGetAttached(ctrl)) {
		SDL_GameControllerClose(ctrl);
		ctrl = nullptr;
	}
	if (!ctrl) {
		for (int i = 0; i < SDL_NumJoysticks(); ++i) {
			if (SDL_IsGameController(i)) {
				ctrl = SDL_GameControllerOpen(i);
				if (ctrl)
					break;
			}
		}
	}
	if (!ctrl || !ags_ptr)
		return;
	SDL_GameControllerUpdate();
	const Uint32 now = SDL_GetTicks();
	const int sw = ags_ptr->screen_width > 0 ? ags_ptr->screen_width : 640;
	const int sh = ags_ptr->screen_height > 0 ? ags_ptr->screen_height : 400;
	if (!g_vita_cur_init) {
		g_vita_cur_x = static_cast<float>(sw) * 0.5f;
		g_vita_cur_y = static_cast<float>(sh) * 0.5f;
		mx = static_cast<int>(g_vita_cur_x);
		my = static_cast<int>(g_vita_cur_y);
		g_vita_cur_init = true;
	}
	float dz = switch_controls_deadzone();
	if (dz < 0.05f) dz = 0.05f;
	if (dz > 0.90f) dz = 0.90f;
	float sens = switch_controls_sensitivity();
	if (sens < 0.25f) sens = 0.25f;
	if (sens > 3.0f) sens = 3.0f;

	float lx = static_cast<float>(SDL_GameControllerGetAxis(ctrl, SDL_CONTROLLER_AXIS_LEFTX)) / 32767.0f;
	float ly = static_cast<float>(SDL_GameControllerGetAxis(ctrl, SDL_CONTROLLER_AXIS_LEFTY)) / 32767.0f;
	float mag = std::sqrt(lx * lx + ly * ly);
	if (mag > dz) {
		float dt = g_vita_cur_last_step ? (static_cast<float>(now - g_vita_cur_last_step) / 1000.0f) : 0.016f;
		if (dt > 0.05f) dt = 0.05f;
		float scale = (mag - dz) / (1.0f - dz);
		if (scale > 1.0f) scale = 1.0f;
		float speed = 420.0f * sens * (static_cast<float>(sw) / 640.0f);
		g_vita_cur_x += (lx / mag) * scale * speed * dt;
		g_vita_cur_y += (ly / mag) * scale * speed * dt;
		if (g_vita_cur_x < 0.0f) g_vita_cur_x = 0.0f;
		if (g_vita_cur_x > static_cast<float>(sw - 1)) g_vita_cur_x = static_cast<float>(sw - 1);
		if (g_vita_cur_y < 0.0f) g_vita_cur_y = 0.0f;
		if (g_vita_cur_y > static_cast<float>(sh - 1)) g_vita_cur_y = static_cast<float>(sh - 1);
		mx = static_cast<int>(g_vita_cur_x);
		my = static_cast<int>(g_vita_cur_y);
		g_vita_cur_visible = true;
		g_vita_cur_last_move = now;
	}
	g_vita_cur_last_step = now;

	float ry = static_cast<float>(SDL_GameControllerGetAxis(ctrl, SDL_CONTROLLER_AXIS_RIGHTY)) / 32767.0f;
	if (std::fabs(ry) > dz && (now - g_vita_wheel_last) >= 110u) {
		wheel_val += (ry < 0.0f ? 1 : -1);
		g_vita_wheel_last = now;
	}

	bool clicking = SDL_GameControllerGetButton(ctrl, SDL_CONTROLLER_BUTTON_A) ||
	                SDL_GameControllerGetButton(ctrl, SDL_CONTROLLER_BUTTON_B);
	if (clicking) {
		g_vita_cur_visible = true;
		g_vita_cur_last_move = now;
	}
	g_vita_cur_clicking = clicking;
	if (g_vita_cur_visible && g_vita_cur_last_move &&
	    (now - g_vita_cur_last_move) > 5000u && !clicking) {
		g_vita_cur_visible = false;
	}
	int cx = static_cast<int>(g_vita_cur_x);
	int cy = static_cast<int>(g_vita_cur_y);
	bool changed = (g_vita_cur_visible != g_vita_prev_vis) ||
		(g_vita_cur_visible && (cx != g_vita_prev_x || cy != g_vita_prev_y || clicking != g_vita_prev_click));
	if (changed) {
		g_vita_prev_vis = g_vita_cur_visible;
		g_vita_prev_x = cx;
		g_vita_prev_y = cy;
		g_vita_prev_click = clicking;
		ags_request_present();
		if (!g_vita_cur_last_present || (now - g_vita_cur_last_present) >= 16u) {
			ags_ptr->update_screen();
			g_vita_cur_last_present = now;
		}
	}
}
} // namespace

extern "C" bool system3_get_vita_cursor(int *x, int *y, bool *clicking)
{
	if (!g_vita_cur_visible)
		return false;
	if (x) *x = static_cast<int>(g_vita_cur_x);
	if (y) *y = static_cast<int>(g_vita_cur_y);
	if (clicking) *clicking = g_vita_cur_clicking;
	return true;
}
]=])
    file(CONFIGURE OUTPUT nact_input.cpp CONTENT "#include <cmath>\n#include \"hub/controller_runtime.h\"\n#include \"hub/platform.h\"\nclass AGS;\nclass MsgSkip;\nbool switch_menu_system3_poll(AGS *, MsgSkip *);\nvoid ags_request_present();\nnamespace {\nvoid vita_sys3_sync_cursor(int x, int y);\nvoid vita_sys3_on_touch(int x, int y);\nvoid vita_sys3_poll_gamepad(AGS *ags_ptr, SDL_GameController *&ctrl, int &mx, int &my, int &wheel_val);\n}\n${linux_input}\n${vita_cursor_helpers}" @ONLY)
  else()
    file(CONFIGURE OUTPUT nact_input.cpp CONTENT "#include \"hub/controller_runtime.h\"\nclass AGS;\nclass MsgSkip;\nbool switch_menu_system3_poll(AGS *, MsgSkip *);\n${linux_input}" @ONLY)
  endif()
  list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/nact_input.cpp")
  set(linux_ags "${patched_ags_cpp}")
  set(present "\tSDL_RenderPresent(g_renderer);")
  string(FIND "${linux_ags}" "${present}" offset)
  if(offset EQUAL -1)
    message(FATAL_ERROR "Could not apply System 3 Linux overlay draw patch")
  endif()
  if(ALICEHUB_VITA)
    string(REPLACE "${present}" "\tswitch_controls_draw_sdl(g_renderer);\n\tvita_sys3_draw_cursor(g_renderer, screen_width, screen_height, window_width, window_height);\n${present}\n\tperf_record_sdl_present(\"system3\", g_renderer);" linux_ags "${linux_ags}")
    string(REPLACE "\t\tif (scanline_texture) {\n\t\t\tSDL_DestroyTexture(scanline_texture);\n\t\t\tscanline_texture = NULL;\n\t\t}"
      "\t\tvita_sys3_invalidate_cursor();\n\t\tif (scanline_texture) {\n\t\t\tSDL_DestroyTexture(scanline_texture);\n\t\t\tscanline_texture = NULL;\n\t\t}"
      linux_ags "${linux_ags}")
    string(REPLACE "\tif (sdlTexture) {\n\t\tSDL_DestroyTexture(sdlTexture);\n\t\tsdlTexture = NULL;\n\t}\n\tg_ags_tex_w = 0;"
      "\tvita_sys3_invalidate_cursor();\n\tif (sdlTexture) {\n\t\tSDL_DestroyTexture(sdlTexture);\n\t\tsdlTexture = NULL;\n\t}\n\tg_ags_tex_w = 0;"
      linux_ags "${linux_ags}")
    set(vita_ags_cursor [=[
#include <cstring>
extern "C" bool system3_get_vita_cursor(int *x, int *y, bool *clicking);
namespace {
SDL_Texture *g_vita_s3_cursor_tex[2] = { nullptr, nullptr };
SDL_Renderer *g_vita_s3_cursor_ren = nullptr;

void vita_sys3_invalidate_cursor()
{
	for (int i = 0; i < 2; ++i) {
		if (g_vita_s3_cursor_tex[i]) {
			SDL_DestroyTexture(g_vita_s3_cursor_tex[i]);
			g_vita_s3_cursor_tex[i] = nullptr;
		}
	}
	g_vita_s3_cursor_ren = nullptr;
}

void vita_sys3_draw_cursor(SDL_Renderer *ren, int sw, int sh, int ww, int wh)
{
	int cx = 0, cy = 0;
	bool clicking = false;
	if (!ren || sw <= 0 || sh <= 0 || ww <= 0 || wh <= 0 || !system3_get_vita_cursor(&cx, &cy, &clicking))
		return;
	if (g_vita_s3_cursor_ren != ren)
		vita_sys3_invalidate_cursor();
	int slot = clicking ? 1 : 0;
	if (!g_vita_s3_cursor_tex[slot]) {
		static const uint16_t outline[16] = {
			0x0001, 0x0003, 0x0007, 0x000f,
			0x001f, 0x003f, 0x007f, 0x00ff,
			0x01ff, 0x03ff, 0x07ff, 0x007f,
			0x00f7, 0x00f3, 0x01e0, 0x00c0,
		};
		static const uint16_t fill[16] = {
			0x0000, 0x0000, 0x0002, 0x0006,
			0x000e, 0x001e, 0x003e, 0x007e,
			0x00fe, 0x01fe, 0x003e, 0x0036,
			0x0062, 0x0060, 0x00c0, 0x0000,
		};
		uint8_t rgba[16 * 16 * 4];
		std::memset(rgba, 0, sizeof(rgba));
		SDL_Color border = { 20, 24, 34, 255 };
		SDL_Color inner = clicking ? SDL_Color{ 127, 206, 255, 255 } : SDL_Color{ 248, 250, 255, 255 };
		for (int row = 0; row < 16; ++row) {
			for (int col = 0; col < 16; ++col) {
				uint8_t *px = &rgba[(row * 16 + col) * 4];
				if (fill[row] & (1u << col)) {
					px[0] = inner.r; px[1] = inner.g; px[2] = inner.b; px[3] = 255;
				} else if (outline[row] & (1u << col)) {
					px[0] = border.r; px[1] = border.g; px[2] = border.b; px[3] = 255;
				}
			}
		}
		SDL_Texture *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 16, 16);
		if (!t)
			return;
		SDL_UpdateTexture(t, nullptr, rgba, 16 * 4);
		SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
#if SDL_VERSION_ATLEAST(2, 0, 12)
		SDL_SetTextureScaleMode(t, SDL_ScaleModeNearest);
#endif
		g_vita_s3_cursor_tex[slot] = t;
		g_vita_s3_cursor_ren = ren;
	}
	int lx = cx * ww / sw;
	int ly = cy * wh / sh;
	int sz = wh / 17;
	if (sz < 16) sz = 16;
	SDL_Rect dst = { lx, ly, sz, sz };
	SDL_RenderCopy(ren, g_vita_s3_cursor_tex[slot], nullptr, &dst);
}
} // namespace
]=])
    file(CONFIGURE OUTPUT ags.cpp CONTENT "#include \"hub/controller_runtime.h\"\n#include \"perf_telemetry.h\"\n${vita_ags_cursor}\n${linux_ags}" @ONLY)
  else()
    file(CONFIGURE OUTPUT ags.cpp CONTENT "#include \"hub/controller_runtime.h\"\n#include \"perf_telemetry.h\"\n${linux_ags}" @ONLY)
  endif()
  list(APPEND vm_sources "${CMAKE_CURRENT_BINARY_DIR}/ags.cpp")
  set(linux_main "${patched_sdlmain_cpp}")
  set(main_entry "int main(int argc, char *argv[])\n{")
  set(fatal_dialog "\tSDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, \"system3\", buf, g_window);")
  foreach(fragment main_entry fatal_dialog)
    string(FIND "${linux_main}" "${${fragment}}" offset)
    if(offset EQUAL -1)
      message(FATAL_ERROR "Could not apply System 3 Linux startup patch: ${fragment}")
    endif()
  endforeach()
  string(REPLACE "${main_entry}" "${main_entry}\n\t{\n\t\tconst char *game_dir = getenv(\"ALICEHUB_GAME_DIR\");\n\t\tif (game_dir && *game_dir)\n\t\t\tswitch_controls_load(\"system3\", game_dir);\n\t}" linux_main "${linux_main}")
  if(ALICEHUB_WINDOWS)
    string(REPLACE "switch_controls_load(\"system3\", game_dir);"
      "switch_controls_load(\"system3\", game_dir);\n\t\tif (windows_controls_profile() && switch_controls_touch_enabled())\n\t\t\tSDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, \"0\");"
      linux_main "${linux_main}")
  endif()
  if(ALICEHUB_VITA)
    string(REPLACE "${fatal_dialog}" "\talicehub_switch_set_launch_error(buf);" linux_main "${linux_main}")
  else()
    string(REPLACE "${fatal_dialog}" "\talicehub_switch_set_launch_error(buf);\n\t{\n\t\tconst char *err_file = getenv(\"ALICEHUB_ERROR_FILE\");\n\t\tif (!err_file || !*err_file)\n\t\t\tSDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, \"system3\", buf, g_window);\n\t}" linux_main "${linux_main}")
  endif()
  set(sdlmain_source "${CMAKE_CURRENT_BINARY_DIR}/sdlmain.cpp")
  file(CONFIGURE OUTPUT "${sdlmain_source}" CONTENT "#include <stdlib.h>\n#include <string.h>\n#include \"launcher.h\"\n#include \"hub/controller_runtime.h\"\n${linux_main}" @ONLY)
  find_package(ZLIB REQUIRED)
  find_package(Threads REQUIRED)
  target_sources(system3 PRIVATE
    ../switch/hub/runtime_menu_system3.cpp
    ../switch/hub/runtime_menu.c
    ../switch/hub/runtime_capture.c
    ../switch/hub/controller_profile.c
    ../switch/hub/controller_runtime.c
    ../switch/hub/model.c)
  if(ALICEHUB_WINDOWS)
    target_sources(system3 PRIVATE ../switch/hub/platform_win32.c)
    target_link_libraries(system3 PRIVATE ZLIB::ZLIB Iconv::Iconv Threads::Threads m shell32 ole32 uuid ws2_32)
  elseif(ALICEHUB_VITA)
    find_package(PNG REQUIRED)
    set_source_files_properties("${sdlmain_source}" PROPERTIES COMPILE_DEFINITIONS "main=system3_vita_entry")
    target_sources(system3 PRIVATE ../switch/hub/platform_vita.c ../vita/vita_engine_entry.c)
    target_compile_options(system3 PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(system3 PRIVATE -Wl,--gc-sections)
    target_link_libraries(system3 PRIVATE ZLIB::ZLIB PNG::PNG bz2 Threads::Threads m)
  else()
    target_sources(system3 PRIVATE ../switch/hub/platform_linux.c)
    target_link_libraries(system3 PRIVATE ZLIB::ZLIB Threads::Threads m)
  endif()
elseif(EMSCRIPTEN)
  option(SYSTEM3_EMIT_TSD "Emit TypeScript declaration file" OFF)
  set(em_nact "${src}/emscripten/nact_emscripten.cpp")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${em_nact}")
  file(READ "${em_nact}" patched_em_nact)
  alicehub_patch_replace(patched_em_nact
    [=[Uint32 custom_event_type = static_cast<Uint32>(-1);

} // namespace]=]
    [=[Uint32 custom_event_type = static_cast<Uint32>(-1);
bool g_ctrl_skip_forced = false;
bool g_ctrl_key_held = false;
bool g_ctrl_skip_applied = false;
unsigned g_ctrl_skip_saved_flags = 0;

void apply_ctrl_skip_state(MsgSkip* ms)
{
	if (!ms)
		return;
	const bool want = g_ctrl_skip_forced || g_ctrl_key_held;
	if (want) {
		if (!g_ctrl_skip_applied) {
			g_ctrl_skip_saved_flags = ms->get_flags();
			g_ctrl_skip_applied = true;
		}
		ms->set_flags(MSGSKIP_SKIP_UNSEEN, MSGSKIP_SKIP_UNSEEN);
		ms->activate(true);
	} else if (g_ctrl_skip_applied) {
		ms->activate(false);
		ms->set_flags(g_ctrl_skip_saved_flags, MSGSKIP_SKIP_UNSEEN);
		g_ctrl_skip_applied = false;
	}
}

} // namespace

void system3_set_ctrl_key_held(bool held)
{
	if (g_ctrl_key_held == held)
		return;
	g_ctrl_key_held = held;
	if (g_nact)
		apply_ctrl_skip_state(g_nact->get_msgskip());
}]=]
    "nact_emscripten.cpp ctrl-skip state and physical Ctrl key helper")
  alicehub_patch_replace(patched_em_nact
    [=[void NACT::text_dialog()
{
	static char buf[256];
	std::string oldstr = encoding->toUtf8(tvar[tvar_index - 1]);
	int ok = EM_ASM_({
			var r = xsystem35.shell.inputString("文字列を入力してください", UTF8ToString($0), $1);
			if (r) {
				stringToUTF8(r, $2, $3);
				return 1;
			}
			return 0;
		}, oldstr.c_str(), tvar_maxlen, buf, sizeof buf);]=]
    [=[void NACT::text_dialog()
{
	if (tvar_index < 1 || tvar_index > MAX_STRVAR)
		return;
	static char buf[256];
	std::string oldstr = encoding->toUtf8(tvar[tvar_index - 1]);
	int ok = EM_ASM_INT({
			var r = globalThis.xsystem35?.shell?.inputString ? globalThis.xsystem35.shell.inputString("文字列を入力してください", UTF8ToString($0), $1) : null;
			if (r) {
				stringToUTF8(r, $2, $3);
				return 1;
			}
			return 0;
		}, oldstr.c_str(), tvar_maxlen, buf, sizeof buf);]=]
    "nact_emscripten.cpp text_dialog bounds check and EM_ASM_INT")
  alicehub_patch_replace(patched_em_nact
    [=[void NACT::platform_initialize()
{
	mouse_move_enabled = false;
	if (custom_event_type == static_cast<Uint32>(-1)) {
		custom_event_type = SDL_RegisterEvents(1);
		EM_ASM({ setInterval(() => _msgskip_syncFile(), 5000); });
	}
}]=]
    [=[void NACT::platform_initialize()
{
	mouse_move_enabled = false;
	g_ctrl_skip_forced = false;
	g_ctrl_key_held = false;
	g_ctrl_skip_applied = false;
	if (custom_event_type == static_cast<Uint32>(-1)) {
		custom_event_type = SDL_RegisterEvents(1);
		EM_ASM({ (globalThis.__alicehubTimers = globalThis.__alicehubTimers || []).push(setInterval(() => { if (typeof Asyncify === 'undefined' || Asyncify.state === 0) _msgskip_syncFile(); }, 30000)); });
	}
}]=]
    "nact_emscripten.cpp track setInterval timer handle and reset ctrl skip")
  alicehub_patch_replace(patched_em_nact
    [=[void NACT::set_skip_menu_state(bool enabled, bool checked)
{
	EM_ASM({ xsystem35.shell.setSkipButtonState($0, $1); }, enabled, checked);
}]=]
    [=[void NACT::set_skip_menu_state(bool enabled, bool checked)
{
	if (!checked && !g_ctrl_key_held && g_ctrl_skip_applied) {
		g_ctrl_skip_forced = false;
		g_ctrl_skip_applied = false;
		if (msgskip)
			msgskip->set_flags(g_ctrl_skip_saved_flags, MSGSKIP_SKIP_UNSEEN);
	}
	EM_ASM({ if (globalThis.xsystem35?.shell?.setSkipButtonState) globalThis.xsystem35.shell.setSkipButtonState($0, $1); }, enabled, checked);
}]=]
    "nact_emscripten.cpp sync ctrl skip state on skip menu state change")
  alicehub_patch_replace(patched_em_nact
    [=[	case SET_MESSAGESKIP_FLAGS:
		msgskip->set_flags(reinterpret_cast<unsigned>(e.user.data1),
						   reinterpret_cast<unsigned>(e.user.data2));
		break;
	case SYNC_MESSAGESKIP_FILE:
		if (msgskip->write_to_file())
			EM_ASM( xsystem35.shell.syncfs(); );
		break;]=]
    [=[	case SET_MESSAGESKIP_FLAGS:
		msgskip->set_flags(static_cast<unsigned>(reinterpret_cast<uintptr_t>(e.user.data1)),
						   static_cast<unsigned>(reinterpret_cast<uintptr_t>(e.user.data2)));
		break;
	case SYNC_MESSAGESKIP_FILE:
		if (msgskip->write_to_file())
			EM_ASM({ if (globalThis.xsystem35?.shell?.syncfs) globalThis.xsystem35.shell.syncfs(); });
		break;]=]
    "nact_emscripten.cpp clean uintptr_t cast and safe syncfs")
  alicehub_patch_replace(patched_em_nact
    [=[} // extern "C"]=]
    [=[EMSCRIPTEN_KEEPALIVE
void system3_set_ctrl_skip(int enabled) {
	g_ctrl_skip_forced = (enabled != 0);
	if (g_nact)
		apply_ctrl_skip_state(g_nact->get_msgskip());
}

EMSCRIPTEN_KEEPALIVE
int system3_get_ctrl_skip(void) {
	if (g_nact)
		return g_nact->is_msgskip_active() ? 1 : 0;
	return g_ctrl_skip_forced ? 1 : 0;
}

} // extern "C"]=]
    "nact_emscripten.cpp export system3_set_ctrl_skip and system3_get_ctrl_skip")
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nact_emscripten.cpp" CONTENT "${patched_em_nact}" @ONLY)
  add_executable(system3 "${CMAKE_CURRENT_BINARY_DIR}/nact_emscripten.cpp")
  target_compile_options(system3 PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>)
  target_link_libraries(system3 PRIVATE idbfs.js)
  # NOTE: Do NOT enable -sASYNCIFY_IGNORE_INDIRECT=1 for system3:
  # LAZYFS unwinds inside wasi_snapshot_preview1.fd_read/fd_pread which are reached via
  # indirect calls (musl fread -> __stdio_read, SDL_ttf/FreeType FT_Stream_ReadAt -> SDL_RWread,
  # and virtual NACT::cmd_* dispatch). Leaving indirect calls uninstrumented crashes with
  # `RuntimeError: unreachable` on streaming / >2 MiB System 3 games (e.g. Rance 4.1).
  target_link_options(system3 PRIVATE
    $<$<CONFIG:Release>:-O3>
    $<$<CONFIG:Debug>:-O1>
    -sASYNCIFY=1
    -sASYNCIFY_STACK_SIZE=131072
    -sSUPPORT_LONGJMP=wasm
    -sASYNCIFY_IMPORTS=wasi_snapshot_preview1.fd_read,wasi_snapshot_preview1.fd_pread
    -sASYNCIFY_REMOVE=SDL_Delay
    -sENVIRONMENT=web
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sALLOW_MEMORY_GROWTH=1
    -sINITIAL_MEMORY=33554432
    -sNO_EXIT_RUNTIME=1
    -sEXPORTED_FUNCTIONS=_main,_malloc,_free
    -sEXPORTED_RUNTIME_METHODS=FS,IDBFS,ENV,Asyncify,callMain,HEAPU8,HEAP16,HEAP32,UTF8ToString,stringToUTF8,stringToUTF8OnStack,getValue,addRunDependency,removeRunDependency,ccall,cwrap
  )
  if(SYSTEM3_EMIT_TSD)
    target_link_options(system3 PRIVATE --emit-tsd=system3.d.ts)
  endif()
elseif(ALICEHUB_OHOS)
  add_library(system3 SHARED "${src}/generic/nact_generic.cpp")
  target_compile_definitions(system3 PRIVATE SDL_MAIN_HANDLED ALICEHUB_OHOS)
  set(ohos_main "${patched_sdlmain_cpp}")
  alicehub_patch_replace(ohos_main
    [=[	SDL_Init(SDL_INIT_VIDEO);]=]
    [=[	SDL_SetMainReady();
	if (SDL_Init(SDL_INIT_VIDEO) < 0) {
		sys_error("SDL_Init(SDL_INIT_VIDEO) failed: %s", SDL_GetError());
	}]=]
    "System 3 OHOS SDL_SetMainReady and SDL_Init error check")
  alicehub_patch_replace(ohos_main
    [=[#else
	Uint32 flags = config.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : SDL_WINDOW_RESIZABLE;
#endif]=]
    [=[#elif defined(ALICEHUB_OHOS)
	Uint32 flags = SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_ALLOW_HIGHDPI;
#else
	Uint32 flags = config.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : SDL_WINDOW_RESIZABLE;
#endif]=]
    "System 3 OHOS fullscreen window flags")
  alicehub_patch_replace(ohos_main
    [=[	g_window = create_window(config, game_id);]=]
    [=[	g_window = create_window(config, game_id);
	if (!g_window) {
		sys_error("SDL_CreateWindow failed: %s", SDL_GetError());
	}]=]
    "System 3 OHOS g_window null check")
  alicehub_patch_replace(ohos_main
    [=[	if (!g_renderer)
		g_renderer = SDL_CreateRenderer(g_window, -1, 0);]=]
    [=[	if (!g_renderer)
		g_renderer = SDL_CreateRenderer(g_window, -1, 0);
	if (!g_renderer) {
		sys_error("SDL_CreateRenderer failed: %s", SDL_GetError());
	}]=]
    "System 3 OHOS g_renderer null check")
  alicehub_patch_replace(ohos_main
    [=[int main(int argc, char *argv[])
{]=]
    [=[int main(int argc, char *argv[])
{
	system3_reset_input_state();
	alicehub_s3_set_last_error("");
	struct System3OhosThreadGuard {
		System3OhosThreadGuard() { g_sys3_ohos_engine_thread = true; }
		~System3OhosThreadGuard() { g_sys3_ohos_engine_thread = false; }
	} ohos_thread_guard;
	try {]=]
    "System 3 OHOS try wrapper begin")
  alicehub_patch_replace(ohos_main
    [=[	SDL_DestroyRenderer(g_renderer);
	SDL_DestroyWindow(g_window);
	SDL_Quit();

#ifdef __SWITCH__
	romfsExit();
#endif

    return exit_code;
}]=]
    [=[	if (g_renderer) {
		SDL_DestroyRenderer(g_renderer);
		g_renderer = nullptr;
	}
	if (g_window) {
		SDL_DestroyWindow(g_window);
		g_window = nullptr;
	}
	alicehub_sys3_remove_idle_event_watch();
	SDL_Quit();
	dri_clear_open_cache();
	FILEIO::set_savedir(".");
	system3_reset_input_state();
	const char *ohos_err = alicehub_s3_get_last_error();
	if (exit_code == 0 && ohos_err && ohos_err[0] != '\0') {
		return 1;
	}
	return exit_code;
	} catch (const System3OhosError&) {
		g_nact.reset();
		if (g_renderer) {
			SDL_DestroyRenderer(g_renderer);
			g_renderer = nullptr;
		}
		if (g_window) {
			SDL_DestroyWindow(g_window);
			g_window = nullptr;
		}
		alicehub_sys3_remove_idle_event_watch();
		SDL_Quit();
		dri_clear_open_cache();
		FILEIO::set_savedir(".");
		system3_reset_input_state();
		return 1;
	}
}]=]
    "System 3 OHOS catch wrapper & teardown")
  alicehub_patch_replace(ohos_main
    [=[	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "system3", buf, g_window);
	exit(1);]=]
    [=[	alicehub_s3_set_last_error(buf);
	if (g_sys3_ohos_engine_thread) {
		throw System3OhosError{};
	}
	SDL_Event quit_ev = {};
	quit_ev.type = SDL_QUIT;
	SDL_PushEvent(&quit_ev);
	pthread_exit(nullptr);]=]
    "System 3 OHOS sys_error exception throw")
  set(sdlmain_source "${CMAKE_CURRENT_BINARY_DIR}/sdlmain.cpp")
  file(CONFIGURE OUTPUT "${sdlmain_source}" CONTENT "#include <pthread.h>\nnamespace { struct System3OhosError {}; thread_local bool g_sys3_ohos_engine_thread = false; }\nvoid dri_clear_open_cache();\nvoid system3_reset_input_state();\nextern \"C\" void alicehub_s3_set_last_error(const char *msg);\nextern \"C\" const char *alicehub_s3_get_last_error(void);\nextern \"C\" void alicehub_sys3_remove_idle_event_watch(void);\n${ohos_main}" @ONLY)
  set_source_files_properties("${sdlmain_source}" PROPERTIES COMPILE_DEFINITIONS "main=system3_entry")
  target_link_libraries(system3 PRIVATE hilog_ndk.z m)
else()
  add_executable(system3 "${src}/generic/nact_generic.cpp")
endif()

if(NOT DEFINED sdlmain_source)
  set(sdlmain_source "${CMAKE_CURRENT_BINARY_DIR}/sdlmain.cpp")
  file(CONFIGURE OUTPUT "${sdlmain_source}" CONTENT "${patched_sdlmain_cpp}" @ONLY)
endif()
file(READ "${src}/texthook.cpp" patched_texthook_cpp)
alicehub_patch_replace(patched_texthook_cpp
  [=[#include "texthook.h"]=]
  [=[#include "texthook.h"
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
extern "C" {
void alicehub_sys3_texthook_char(int page, int c);
void alicehub_sys3_texthook_newline(void);
void alicehub_sys3_texthook_nextpage(void);
void alicehub_sys3_texthook_keywait(void);
}
#endif]=]
  "texthook.cpp Android capture forward declarations")
alicehub_patch_replace(patched_texthook_cpp
  [=[void texthook_character(int page, int c) {
	if (suppression_state == INIT)
		suppression_state = suppression_set.count(page) ? SUPPRESSING : EMITTING;
	if (suppression_state == SUPPRESSING)
		return;
	handler->character(page, c);
}

void texthook_newline(void) {
	handler->newline();
	suppression_state = INIT;
}

void texthook_nextpage(void) {
	handler->nextpage();
	suppression_state = INIT;
}

void texthook_keywait(void) {
	handler->keywait();
	suppression_state = INIT;
}]=]
  [=[void texthook_character(int page, int c) {
	if (suppression_state == INIT)
		suppression_state = suppression_set.count(page) ? SUPPRESSING : EMITTING;
	if (suppression_state == SUPPRESSING)
		return;
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
	alicehub_sys3_texthook_char(page, c);
#endif
	handler->character(page, c);
}

void texthook_newline(void) {
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
	alicehub_sys3_texthook_newline();
#endif
	handler->newline();
	suppression_state = INIT;
}

void texthook_nextpage(void) {
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
	alicehub_sys3_texthook_nextpage();
#endif
	handler->nextpage();
	suppression_state = INIT;
}

void texthook_keywait(void) {
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
	alicehub_sys3_texthook_keywait();
#endif
	handler->keywait();
	suppression_state = INIT;
}]=]
  "texthook.cpp Android AI translation text capture hooks")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/texthook.cpp" CONTENT "${patched_texthook_cpp}" @ONLY)

if(ALICEHUB_IOS)
  target_sources(system3 PRIVATE ../windows/game_modifier_system3_bridge.cpp)
endif()

if(NOT EMSCRIPTEN)
  target_sources(system3 PRIVATE ../sdl_upscaler.c)
endif()

target_sources(system3 PRIVATE
  platform.cpp
  system3_modifier.cpp
  "${sdlmain_source}"
  "${CMAKE_CURRENT_BINARY_DIR}/config.cpp"
  "${CMAKE_CURRENT_BINARY_DIR}/fileio.cpp"
  "${CMAKE_CURRENT_BINARY_DIR}/encoding.cpp"
  "${CMAKE_CURRENT_BINARY_DIR}/texthook.cpp"
  "${CMAKE_CURRENT_BINARY_DIR}/fm/makofm.cpp"
  "${CMAKE_CURRENT_BINARY_DIR}/fm/mako_ymfm.cpp"
  "${CMAKE_CURRENT_BINARY_DIR}/mako.cpp"
  "${ymfm_SOURCE_DIR}/src/ymfm_opn.cpp"
  "${ymfm_SOURCE_DIR}/src/ymfm_adpcm.cpp"
  "${ymfm_SOURCE_DIR}/src/ymfm_ssg.cpp"
  "${sdl2_ttf_SOURCE_DIR}/SDL_ttf.c"
  ${vm_sources})
target_include_directories(system3 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${src}" "${src}/sys"
  "${ymfm_SOURCE_DIR}/src" "${sdl2_ttf_SOURCE_DIR}"
  "${system3_source_SOURCE_DIR}/deps/dr_libs" "${system3_source_SOURCE_DIR}/deps/stb"
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(system3 PRIVATE cxx_std_17)
target_link_libraries(system3 PRIVATE SDL2::SDL2 Freetype::Freetype)
if(ALICEHUB_VITA)
  target_link_libraries(system3 PRIVATE PNG::PNG bz2 ZLIB::ZLIB m)
endif()
if(EMSCRIPTEN)
  target_link_libraries(system3 PRIVATE ZLIB::ZLIB)
elseif(ANDROID)
  find_library(system3_ndk_zlib z)
  target_link_libraries(system3 PRIVATE ${system3_ndk_zlib})
else()
  find_package(ZLIB REQUIRED)
  target_link_libraries(system3 PRIVATE ZLIB::ZLIB)
endif()
if(NOT MSVC)
  set_source_files_properties("${ymfm_SOURCE_DIR}/src/ymfm_opn.cpp" PROPERTIES
    COMPILE_OPTIONS "-Wno-array-bounds")
endif()
if(EMSCRIPTEN)
  set_target_properties(system3 PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
else()
  set_target_properties(system3 PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON
    C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
endif()

if(ALICEHUB_OHOS)
  install(TARGETS system3 LIBRARY DESTINATION lib)
else()
  install(TARGETS system3)
endif()
install(DIRECTORY "${system3_source_SOURCE_DIR}/resources/mda" DESTINATION share/system3)
install(DIRECTORY "${system3_source_SOURCE_DIR}/resources/fonts" DESTINATION share/system3)
install(FILES "${system3_source_SOURCE_DIR}/COPYING.txt" DESTINATION share/system3/licenses RENAME system3-sdl2)
install(FILES "${ymfm_SOURCE_DIR}/LICENSE" DESTINATION share/system3/licenses RENAME ymfm)
install(FILES "${sdl2_ttf_SOURCE_DIR}/LICENSE.txt" DESTINATION share/system3/licenses RENAME SDL2_ttf)
function(alicehub_extract_header_license src_file marker out_file)
  file(READ "${src_file}" _content)
  string(FIND "${_content}" "${marker}" _pos REVERSE)
  if(NOT _pos EQUAL -1)
    string(SUBSTRING "${_content}" ${_pos} -1 _license)
    string(REGEX REPLACE "\\*/[ \t\r\n]*$" "" _license "${_license}")
    file(WRITE "${out_file}" "${_license}\n")
  else()
    configure_file("${src_file}" "${out_file}" COPYONLY)
  endif()
endfunction()
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/licenses")
configure_file("${system3_source_SOURCE_DIR}/COPYING.txt" "${CMAKE_CURRENT_BINARY_DIR}/licenses/system3-sdl2" COPYONLY)
configure_file("${ymfm_SOURCE_DIR}/LICENSE" "${CMAKE_CURRENT_BINARY_DIR}/licenses/ymfm" COPYONLY)
configure_file("${sdl2_ttf_SOURCE_DIR}/LICENSE.txt" "${CMAKE_CURRENT_BINARY_DIR}/licenses/SDL2_ttf" COPYONLY)
alicehub_extract_header_license(
  "${system3_source_SOURCE_DIR}/deps/dr_libs/dr_mp3.h"
  "This software is available as a choice of the following licenses."
  "${CMAKE_CURRENT_BINARY_DIR}/licenses/dr_mp3")
alicehub_extract_header_license(
  "${system3_source_SOURCE_DIR}/deps/stb/stb_vorbis.h"
  "This software is available under 2 licenses"
  "${CMAKE_CURRENT_BINARY_DIR}/licenses/stb_vorbis")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/licenses/dr_mp3" DESTINATION share/system3/licenses)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/licenses/stb_vorbis" DESTINATION share/system3/licenses)
