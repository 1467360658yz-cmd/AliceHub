/* Copyright (C) 2019 Nunuhara Cabbage <nunuhara@haniwa.technology>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */

#define VM_PRIVATE

#include <stdlib.h>
#include <string.h>
#if defined(__EMSCRIPTEN__) || defined(__vita__)
#define XSYS4_STATIC_HLL_DISPATCH 1
#include "wasm_hll_dispatch.inc"
#else
#include <ffi.h>
#endif
#include "system4/ain.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "vm.h"
#include "vm/heap.h"
#include "vm/page.h"
#include "vm/v12.h"
#include "xsystem4.h"

#define HLL_MAX_ARGS 64

#ifndef likely
#if defined(__GNUC__) || defined(__clang__)
#define likely(x) __builtin_expect(!!(x), 1)
#else
#define likely(x) (x)
#endif
#endif

/*
 * Direct-dispatch fast-path signature classification for common scalar/string
 * HLL functions (no ref/out/struct/array/delegate/wrap/long_int params).
 *
 * ABI notes (ARM64 AAPCS64, x86_64 SysV, x86_64 Win64):
 * - AIN_INT, AIN_FUNC_TYPE, AIN_ENUM, AIN_ENUM2 pass/return as int32_t.
 * - AIN_BOOL parameters may be declared as either C `bool` or C `int` in HLL
 *   implementations. Normalizing AIN_BOOL args to 0 or 1 in int32_t guarantees
 *   exact ABI compatibility for both C `bool` (bits [7:1] == 0 in reg/slot)
 *   and C `int` (bits [31:8] == 0) for up to 6 register/8-byte-slot args.
 * - AIN_BOOL returns may be declared as C `bool` (upper 24 bits of w0/eax
 *   undefined!) or C `int` (possibly returning non-0/1 truthy values). Calling
 *   through `uint8_t (*)(...)` and normalizing `(int32_t)(r != 0)` masks upper
 *   garbage bits AND normalizes non-0/1 truthy returns (unlike `bool (*)(...)`
 *   where GCC/Clang -O2 assumes return is already 0/1 and elides normalization).
 */
enum hll_fast_sig {
	HLL_FAST_NONE = 0,
	/* void returns */
	HLL_FAST_V_0,
	HLL_FAST_V_I,
	HLL_FAST_V_II,
	HLL_FAST_V_III,
	HLL_FAST_V_IIII,
	HLL_FAST_V_IIIII,
	HLL_FAST_V_IIIIII,
	HLL_FAST_V_F,
	HLL_FAST_V_IF,
	HLL_FAST_V_IIF,
	HLL_FAST_V_IFF,
	HLL_FAST_V_FF,
	HLL_FAST_V_S,
	HLL_FAST_V_IS,
	HLL_FAST_V_ISI,
	/* int32_t returns */
	HLL_FAST_I_0,
	HLL_FAST_I_I,
	HLL_FAST_I_II,
	HLL_FAST_I_III,
	HLL_FAST_I_IIII,
	HLL_FAST_I_IIIII,
	HLL_FAST_I_F,
	HLL_FAST_I_IF,
	HLL_FAST_I_S,
	HLL_FAST_I_SI,
	HLL_FAST_I_IS,
	HLL_FAST_I_ISI,
	/* bool returns (via uint8_t ABI + != 0 normalization) */
	HLL_FAST_B_0,
	HLL_FAST_B_I,
	HLL_FAST_B_II,
	HLL_FAST_B_III,
	HLL_FAST_B_IIII,
	HLL_FAST_B_IIIII,
	HLL_FAST_B_IIIIII,
	HLL_FAST_B_F,
	HLL_FAST_B_IF,
	HLL_FAST_B_IIF,
	HLL_FAST_B_IFF,
	HLL_FAST_B_IFFI,
	HLL_FAST_B_S,
	HLL_FAST_B_SS,
	HLL_FAST_B_SI,
	HLL_FAST_B_IS,
	HLL_FAST_B_ISI,
	HLL_FAST_B_IIS,
	HLL_FAST_B_ISII,
	/* float returns */
	HLL_FAST_F_0,
	HLL_FAST_F_I,
	HLL_FAST_F_II,
	HLL_FAST_F_III,
	HLL_FAST_F_F,
	HLL_FAST_F_FF,
	HLL_FAST_F_FFF,
	/* struct string * returns */
	HLL_FAST_S_0,
	HLL_FAST_S_I,
	HLL_FAST_S_II,
	HLL_FAST_S_S,
};

#ifdef XSYS4_STATIC_HLL_DISPATCH
enum wasm_ffi_type {
	WASM_TYPE_VOID = 0,
	WASM_TYPE_I32,
	WASM_TYPE_I64,
	WASM_TYPE_F32,
	WASM_TYPE_PTR,
};
typedef enum wasm_ffi_type wasm_type_t;
/* Compatibility alias for native test harnesses that slice ain_to_ffi_type(). */
typedef wasm_type_t ffi_type;
static wasm_type_t wasm_ffi_type_void = WASM_TYPE_VOID;
static wasm_type_t wasm_ffi_type_i32  = WASM_TYPE_I32;
static wasm_type_t wasm_ffi_type_i64  = WASM_TYPE_I64;
static wasm_type_t wasm_ffi_type_f32  = WASM_TYPE_F32;
static wasm_type_t wasm_ffi_type_ptr  = WASM_TYPE_PTR;
#endif

struct hll_function {
	void *fun;
#ifdef XSYS4_STATIC_HLL_DISPATCH
	unsigned int nr_args;
	wasm_type_t *args;
	wasm_type_t return_type;
	uint32_t c_wasm_sig;
	uint32_t ain_wasm_sig;
#else
	ffi_cif cif;
	unsigned int nr_args;
	ffi_type **args;
	ffi_type *return_type;
#endif
	uint8_t fast_sig;
	uint8_t fast_bool_mask;
	bool warned_unimplemented;
};

static struct hll_function **libraries = NULL;
static volatile int current_hll_libno = -1;
static volatile int current_hll_fno = -1;
static volatile int last_hll_libno = -1;
static volatile int last_hll_fno = -1;

void vm_get_last_hll_call(const char **lib_name, const char **func_name)
{
	int libno = current_hll_libno >= 0 ? current_hll_libno : last_hll_libno;
	int fno = current_hll_libno >= 0 ? current_hll_fno : last_hll_fno;
	if (ain && libno >= 0 && libno < ain->nr_libraries) {
		*lib_name = ain->libraries[libno].name;
		if (fno >= 0 && fno < ain->libraries[libno].nr_functions) {
			*func_name = ain->libraries[libno].functions[fno].name;
			return;
		}
		*func_name = NULL;
		return;
	}
	*lib_name = NULL;
	*func_name = NULL;
}

bool library_exists(int libno)
{
	if (!ain || libno < 0 || libno >= ain->nr_libraries)
		return false;
	if (v12_builtin_library(ain->libraries[libno].name))
		return true;
	return libraries && libraries[libno];
}

bool library_function_exists(int libno, int fno)
{
	if (!ain || libno < 0 || libno >= ain->nr_libraries ||
	    fno < 0 || fno >= ain->libraries[libno].nr_functions)
		return false;
	if (v12_builtin_library(ain->libraries[libno].name))
		return true;
	return libraries && libraries[libno] && libraries[libno][fno].fun;
}

/*
 * Primitive HLL function tracing facility.
 */
//#define TRACE_HLL
#if defined(TRACE_HLL) && !defined(XSYS4_STATIC_HLL_DISPATCH)
#include "system4/string.h"

struct traced_library {
	const char *name;
	bool (*should_trace)(struct ain_hll_function *f, union vm_value **args);
};

static bool chipmunk_should_trace(struct ain_hll_function *f, union vm_value **args)
{
	const char *no_trace[] = {
		"SYSTEM_SetReadMessageSkipping",
		"Update",
		"KeepPreviousView",
		"Sleep",
	};
	for (unsigned i = 0; i < sizeof(no_trace) / sizeof(*no_trace); i++) {
		if (!strcmp(f->name, no_trace[i]))
			return false;
	}
	return true;
}

#include "parts.h"
#include "parts/parts_internal.h"
static bool gui_engine_should_trace(struct ain_hll_function *f, union vm_value **args)
{
	const char *no_trace[] = {
		"Parts_UpdateMotionTime",
		"UpdateInputState",
		"UpdateComponent",
		"UpdateParts",
		"GetMessageType",
		"ReleaseMessage",
		"Parts_SetPartsPixelDecide",
		"Parts_GetPartsShow",
		"Parts_IsCursorIn",
		"Parts_GetPartsAlpha",
	};
	for (unsigned i = 0; i < sizeof(no_trace) / sizeof(*no_trace); i++) {
		if (!strcmp(f->name, no_trace[i]))
			return false;
	}
	if (!strcmp(f->name, "Parts_SetPartsCG")) {
		static char *u = NULL;
		if (!u)
			u = utf2sjis("システム／ボタン／メニュー／通常", 0);
		struct string ***strs = (void*)args;
		struct string *s = *strs[1];
		return strcmp(s->text, u);
	}
	if (!strcmp(f->name, "Parts_SetPos")) {
		if (args[1]->i < 0 || args[2]->i < 0)
			return false;
		return PE_GetPartsX(args[0]->i) != args[1]->i || PE_GetPartsY(args[0]->i) != args[2]->i;
	}
	if (!strcmp(f->name, "Parts_SetZ"))
		return PE_GetPartsZ(args[0]->i) != args[1]->i;
	if (!strcmp(f->name, "Parts_SetShow"))
		return PE_GetPartsShow(args[0]->i) != args[1]->i;
	if (!strcmp(f->name, "Parts_SetAlpha"))
		return PE_GetPartsAlpha(args[0]->i) != args[1]->i;
	if (!strcmp(f->name, "Parts_SetPartsCGSurfaceArea")) {
		return false;
		struct parts *p = parts_try_get(args[0]->i);
		if (!p)
			return true;
		Rectangle *r = &p->states[args[5]->i].common.surface_area;
		return args[1]->i != r->x || args[2]->i != r->y
			|| args[3]->i != r->w || args[4]->i != r->h;
	}
	if (!strcmp(f->name, "Parts_SetAddColor")) {
		struct parts *p = parts_try_get(args[0]->i);
		if (!p)
			return true;
		SDL_Color *c = &p->local.add_color;
		return args[1]->i != c->r || args[2]->i != c->g || args[3]->i != c->b;
	}
	if (!strcmp(f->name, "Parts_GetPartsX"))
		return false;
	return true;
}

static bool parts_engine_should_trace(struct ain_hll_function *f, union vm_value **args)
{
	if (!strcmp(f->name, "Update"))
		return false;
	if (!strcmp(f->name, "SetAddColor"))
		return false;
	if (!strcmp(f->name, "SetAlpha"))
		return PE_GetPartsAlpha(args[0]->i) != args[1]->i;
	if (!strcmp(f->name, "SetPartsCGSurfaceArea"))
		return args[1]->i >= 0 && args[2]->i >= 0;
	if (!strcmp(f->name, "SetPartsConstructionSurfaceArea"))
		return args[1]->i >= 0 && args[2]->i >= 0;
	if (!strcmp(f->name, "SetPartsMagX"))
		return args[1]->f > 1.001 || args[1]->f < -1.001;
	if (!strcmp(f->name, "SetPartsMagY"))
		return args[1]->f > 1.001 || args[1]->f < -1.001;
	if (!strcmp(f->name, "SetPartsOriginPosMode"))
		return PE_GetPartsOriginPosMode(args[0]->i) != args[1]->i;
	if (!strcmp(f->name, "SetPartsRotateZ"))
		return args[1]->f > 0.001 || args[1]->f < -0.001;
	if (!strcmp(f->name, "SetPos"))
		return PE_GetPartsX(args[0]->i) != args[1]->i || PE_GetPartsX(args[0]->i) != args[2]->i;
	if (!strcmp(f->name, "SetShow")) {
		if (args[0]->i == 0)
			return false; // ???
		return PE_GetPartsShow(args[0]->i) != args[1]->i;
	}
	if (!strcmp(f->name, "SetZ"))
		return PE_GetPartsZ(args[0]->i) != args[1]->i;
	return true;
}

static bool sact_should_trace(struct ain_hll_function *f, union vm_value **args)
{
	const char *no_trace[] = {
		"Key_IsDown",
		"Mouse_ClearWheel",
		"Mouse_GetPos",
		"Mouse_GetWheel",
		"SP_GetWidth",
		"SP_GetHeight",
		"SP_ExistAlpha",
		"Update",
	};
	for (unsigned i = 0; i < sizeof(no_trace) / sizeof(*no_trace); i++) {
		if (!strcmp(f->name, no_trace[i]))
			return false;
	}
	return true;
}

struct traced_library traced_libraries[] = {
	{ "ChipmunkSpriteEngine", chipmunk_should_trace },
	{ "GUIEngine", gui_engine_should_trace },
	{ "PartsEngine", parts_engine_should_trace },
	{ "SACTDX", sact_should_trace },
};

static void print_hll_trace(struct ain_library *lib, struct ain_hll_function *f,
		      struct hll_function *fun, union vm_value *r, void *_args)
{
	sys_message("(%s) ", display_sjis0(ain->functions[call_stack[call_stack_ptr-1].fno].name));
	sys_message("%s.%s(", lib->name, f->name);
	union vm_value **args = _args;
	for (int i = 0; i < f->nr_arguments; i++) {
		if (i > 0) {
			sys_message(", ");
		}
		sys_message("%s=", display_sjis0(f->arguments[i].name));
		switch (f->arguments[i].type.data) {
		case AIN_INT:
			sys_message("%d", args[i]->i);
			break;
		case AIN_LONG_INT:
			sys_message("%lld", (long long)*(int64_t*)args[i]);
			break;
		case AIN_FLOAT:
			sys_message("%f", args[i]->f);
			break;
		case AIN_STRING: {
			struct string ***strs = _args;
			struct string *s = *strs[i];
			sys_message("\"%s\"", display_sjis0(s->text));
			break;
		}
		case AIN_BOOL:
			sys_message("%s", args[i]->i ? "true" : "false");
			break;
		case AIN_STRUCT:
			sys_message("<struct>");
			break;
		case AIN_ARRAY_TYPE:
			sys_message("<array>");
			break;
		case AIN_REF_TYPE:
			sys_message("<ref>");
			break;
		default:
			sys_message("<%d>", f->arguments[i].type.data);
			break;
		}
	}
	sys_message(")");

	ffi_call(&fun->cif, (void*)fun->fun, r, _args);

	switch (f->return_type.data) {
	case AIN_VOID:
		break;
	case AIN_INT:
		sys_message(" -> %d", r->i);
		break;
	case AIN_FLOAT:
		sys_message(" -> %f", r->f);
		break;
	case AIN_STRING:
		sys_message(" -> \"%s\"", display_sjis0(((struct string*)r->ref)->text));
		break;
	case AIN_BOOL:
		sys_message(" -> %s", r->i ? "true" : "false");
		break;
	default:
		sys_message(" -> <%d>", f->return_type.data);
		break;
	}
	for (int i = 0; i < f->nr_arguments; i++) {
		union vm_value ***args = _args;
		switch (f->arguments[i].type.data) {
		case AIN_REF_INT:
			sys_message(" (%s=%d)", display_sjis0(f->arguments[i].name), (*args[i])->i);
			break;
		case AIN_REF_FLOAT:
			sys_message(" (%s=%f)", display_sjis0(f->arguments[i].name), (*args[i])->f);
			break;
		default:
			break;
		}
	}
	sys_message("\n");
}

static void trace_hll_call(struct ain_library *lib, struct ain_hll_function *f,
		      struct hll_function *fun, union vm_value *r, void *_args)
{
	for (unsigned i = 0; i < sizeof(traced_libraries)/sizeof(*traced_libraries); i++) {
		struct traced_library *l = &traced_libraries[i];
		if (!strcmp(lib->name, l->name)) {
			if (!l->should_trace || l->should_trace(f, _args)) {
				print_hll_trace(lib, f, fun, r, _args);
				return;
			}
			break;
		}
	}

	ffi_call(&fun->cif, (void*)fun->fun, r, _args);
}
#endif /* TRACE_HLL */

#ifndef XSYS4_STATIC_HLL_DISPATCH
#define HLL_SIG_KEY(ret, n, a0, a1, a2, a3, a4, a5) \
	(((uint32_t)(ret) << 16) | ((uint32_t)(n) << 12) | \
	 ((uint32_t)(a0) << 10) | ((uint32_t)(a1) << 8) | ((uint32_t)(a2) << 6) | \
	 ((uint32_t)(a3) << 4) | ((uint32_t)(a4) << 2) | (uint32_t)(a5))

static uint8_t classify_hll_fast_sig(const struct ain_hll_function *src, uint8_t *out_bool_mask)
{
	enum { R_V = 0, R_I = 1, R_B = 2, R_F = 3, R_S = 4 };
	enum { A_NONE = 0, A_I = 1, A_F = 2, A_S = 3 };

	*out_bool_mask = 0;
	if (!src || src->nr_arguments < 0 || src->nr_arguments > 6)
		return HLL_FAST_NONE;

	uint32_t rkind;
	switch (src->return_type.data) {
	case AIN_VOID:      rkind = R_V; break;
	case AIN_INT:
	case AIN_FUNC_TYPE:
	case AIN_ENUM:
	case AIN_ENUM2:     rkind = R_I; break;
	case AIN_BOOL:      rkind = R_B; break;
	case AIN_FLOAT:     rkind = R_F; break;
	case AIN_STRING:    rkind = R_S; break;
	default:            return HLL_FAST_NONE;
	}

	uint32_t ak[6] = { 0, 0, 0, 0, 0, 0 };
	uint8_t bmask = 0;
	for (int i = 0; i < src->nr_arguments; i++) {
		switch (src->arguments[i].type.data) {
		case AIN_INT:
		case AIN_FUNC_TYPE:
		case AIN_ENUM:
		case AIN_ENUM2:
			ak[i] = A_I;
			break;
		case AIN_BOOL:
			ak[i] = A_I;
			bmask |= (uint8_t)(1u << i);
			break;
		case AIN_FLOAT:
			ak[i] = A_F;
			break;
		case AIN_STRING:
			ak[i] = A_S;
			break;
		default:
			return HLL_FAST_NONE;
		}
	}

	uint32_t key = HLL_SIG_KEY(rkind, src->nr_arguments, ak[0], ak[1], ak[2], ak[3], ak[4], ak[5]);
	uint8_t sig = HLL_FAST_NONE;
	switch (key) {
	case HLL_SIG_KEY(R_V, 0, 0,0,0,0,0,0):               sig = HLL_FAST_V_0; break;
	case HLL_SIG_KEY(R_V, 1, A_I,0,0,0,0,0):             sig = HLL_FAST_V_I; break;
	case HLL_SIG_KEY(R_V, 2, A_I,A_I,0,0,0,0):           sig = HLL_FAST_V_II; break;
	case HLL_SIG_KEY(R_V, 3, A_I,A_I,A_I,0,0,0):         sig = HLL_FAST_V_III; break;
	case HLL_SIG_KEY(R_V, 4, A_I,A_I,A_I,A_I,0,0):       sig = HLL_FAST_V_IIII; break;
	case HLL_SIG_KEY(R_V, 5, A_I,A_I,A_I,A_I,A_I,0):     sig = HLL_FAST_V_IIIII; break;
	case HLL_SIG_KEY(R_V, 6, A_I,A_I,A_I,A_I,A_I,A_I):   sig = HLL_FAST_V_IIIIII; break;
	case HLL_SIG_KEY(R_V, 1, A_F,0,0,0,0,0):             sig = HLL_FAST_V_F; break;
	case HLL_SIG_KEY(R_V, 2, A_I,A_F,0,0,0,0):           sig = HLL_FAST_V_IF; break;
	case HLL_SIG_KEY(R_V, 3, A_I,A_I,A_F,0,0,0):         sig = HLL_FAST_V_IIF; break;
	case HLL_SIG_KEY(R_V, 3, A_I,A_F,A_F,0,0,0):         sig = HLL_FAST_V_IFF; break;
	case HLL_SIG_KEY(R_V, 2, A_F,A_F,0,0,0,0):           sig = HLL_FAST_V_FF; break;
	case HLL_SIG_KEY(R_V, 1, A_S,0,0,0,0,0):             sig = HLL_FAST_V_S; break;
	case HLL_SIG_KEY(R_V, 2, A_I,A_S,0,0,0,0):           sig = HLL_FAST_V_IS; break;
	case HLL_SIG_KEY(R_V, 3, A_I,A_S,A_I,0,0,0):         sig = HLL_FAST_V_ISI; break;

	case HLL_SIG_KEY(R_I, 0, 0,0,0,0,0,0):               sig = HLL_FAST_I_0; break;
	case HLL_SIG_KEY(R_I, 1, A_I,0,0,0,0,0):             sig = HLL_FAST_I_I; break;
	case HLL_SIG_KEY(R_I, 2, A_I,A_I,0,0,0,0):           sig = HLL_FAST_I_II; break;
	case HLL_SIG_KEY(R_I, 3, A_I,A_I,A_I,0,0,0):         sig = HLL_FAST_I_III; break;
	case HLL_SIG_KEY(R_I, 4, A_I,A_I,A_I,A_I,0,0):       sig = HLL_FAST_I_IIII; break;
	case HLL_SIG_KEY(R_I, 5, A_I,A_I,A_I,A_I,A_I,0):     sig = HLL_FAST_I_IIIII; break;
	case HLL_SIG_KEY(R_I, 1, A_F,0,0,0,0,0):             sig = HLL_FAST_I_F; break;
	case HLL_SIG_KEY(R_I, 2, A_I,A_F,0,0,0,0):           sig = HLL_FAST_I_IF; break;
	case HLL_SIG_KEY(R_I, 1, A_S,0,0,0,0,0):             sig = HLL_FAST_I_S; break;
	case HLL_SIG_KEY(R_I, 2, A_S,A_I,0,0,0,0):           sig = HLL_FAST_I_SI; break;
	case HLL_SIG_KEY(R_I, 2, A_I,A_S,0,0,0,0):           sig = HLL_FAST_I_IS; break;
	case HLL_SIG_KEY(R_I, 3, A_I,A_S,A_I,0,0,0):         sig = HLL_FAST_I_ISI; break;

	case HLL_SIG_KEY(R_B, 0, 0,0,0,0,0,0):               sig = HLL_FAST_B_0; break;
	case HLL_SIG_KEY(R_B, 1, A_I,0,0,0,0,0):             sig = HLL_FAST_B_I; break;
	case HLL_SIG_KEY(R_B, 2, A_I,A_I,0,0,0,0):           sig = HLL_FAST_B_II; break;
	case HLL_SIG_KEY(R_B, 3, A_I,A_I,A_I,0,0,0):         sig = HLL_FAST_B_III; break;
	case HLL_SIG_KEY(R_B, 4, A_I,A_I,A_I,A_I,0,0):       sig = HLL_FAST_B_IIII; break;
	case HLL_SIG_KEY(R_B, 5, A_I,A_I,A_I,A_I,A_I,0):     sig = HLL_FAST_B_IIIII; break;
	case HLL_SIG_KEY(R_B, 6, A_I,A_I,A_I,A_I,A_I,A_I):   sig = HLL_FAST_B_IIIIII; break;
	case HLL_SIG_KEY(R_B, 1, A_F,0,0,0,0,0):             sig = HLL_FAST_B_F; break;
	case HLL_SIG_KEY(R_B, 2, A_I,A_F,0,0,0,0):           sig = HLL_FAST_B_IF; break;
	case HLL_SIG_KEY(R_B, 3, A_I,A_I,A_F,0,0,0):         sig = HLL_FAST_B_IIF; break;
	case HLL_SIG_KEY(R_B, 3, A_I,A_F,A_F,0,0,0):         sig = HLL_FAST_B_IFF; break;
	case HLL_SIG_KEY(R_B, 4, A_I,A_F,A_F,A_I,0,0):       sig = HLL_FAST_B_IFFI; break;
	case HLL_SIG_KEY(R_B, 1, A_S,0,0,0,0,0):             sig = HLL_FAST_B_S; break;
	case HLL_SIG_KEY(R_B, 2, A_S,A_S,0,0,0,0):           sig = HLL_FAST_B_SS; break;
	case HLL_SIG_KEY(R_B, 2, A_S,A_I,0,0,0,0):           sig = HLL_FAST_B_SI; break;
	case HLL_SIG_KEY(R_B, 2, A_I,A_S,0,0,0,0):           sig = HLL_FAST_B_IS; break;
	case HLL_SIG_KEY(R_B, 3, A_I,A_S,A_I,0,0,0):         sig = HLL_FAST_B_ISI; break;
	case HLL_SIG_KEY(R_B, 3, A_I,A_I,A_S,0,0,0):         sig = HLL_FAST_B_IIS; break;
	case HLL_SIG_KEY(R_B, 4, A_I,A_S,A_I,A_I,0,0):       sig = HLL_FAST_B_ISII; break;

	case HLL_SIG_KEY(R_F, 0, 0,0,0,0,0,0):               sig = HLL_FAST_F_0; break;
	case HLL_SIG_KEY(R_F, 1, A_I,0,0,0,0,0):             sig = HLL_FAST_F_I; break;
	case HLL_SIG_KEY(R_F, 2, A_I,A_I,0,0,0,0):           sig = HLL_FAST_F_II; break;
	case HLL_SIG_KEY(R_F, 3, A_I,A_I,A_I,0,0,0):         sig = HLL_FAST_F_III; break;
	case HLL_SIG_KEY(R_F, 1, A_F,0,0,0,0,0):             sig = HLL_FAST_F_F; break;
	case HLL_SIG_KEY(R_F, 2, A_F,A_F,0,0,0,0):           sig = HLL_FAST_F_FF; break;
	case HLL_SIG_KEY(R_F, 3, A_F,A_F,A_F,0,0,0):         sig = HLL_FAST_F_FFF; break;

	case HLL_SIG_KEY(R_S, 0, 0,0,0,0,0,0):               sig = HLL_FAST_S_0; break;
	case HLL_SIG_KEY(R_S, 1, A_I,0,0,0,0,0):             sig = HLL_FAST_S_I; break;
	case HLL_SIG_KEY(R_S, 2, A_I,A_I,0,0,0,0):           sig = HLL_FAST_S_II; break;
	case HLL_SIG_KEY(R_S, 1, A_S,0,0,0,0,0):             sig = HLL_FAST_S_S; break;

	default:
		return HLL_FAST_NONE;
	}
	*out_bool_mask = bmask;
	return sig;
}

#ifndef TRACE_HLL
static inline struct string *hll_fast_get_string(int32_t slot, int32_t *out_unref_slot)
{
	if (string_index_valid(slot) && heap[slot].s) {
		*out_unref_slot = slot;
		return heap[slot].s;
	}
	*out_unref_slot = -1;
	return &EMPTY_STRING;
}

static inline void hll_fast_unref_string(int32_t slot)
{
	if (slot >= 0)
		exit_unref(slot);
}

static inline void hll_fast_push_string(struct string *s)
{
	int32_t slot = heap_alloc_slot(VM_STRING);
	heap[slot].s = s ? s : string_ref(&EMPTY_STRING);
	stack_push(slot);
}

static inline int32_t hll_norm_b(int32_t v, uint8_t mask, uint8_t bit)
{
	return (mask & bit) ? (v != 0) : v;
}

static void hll_call_fast(const struct hll_function *fun)
{
	void *fn = fun->fun;
	uint8_t bm = fun->fast_bool_mask;

	switch ((enum hll_fast_sig)fun->fast_sig) {
	/* --- void returns --- */
	case HLL_FAST_V_0:
		((void (*)(void))fn)();
		return;
	case HLL_FAST_V_I: {
		stack_ptr -= 1;
		int32_t a0 = stack[stack_ptr].i;
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		((void (*)(int32_t))fn)(a0);
		return;
	}
	case HLL_FAST_V_II: {
		stack_ptr -= 2;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		if (unlikely(bm)) { a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u); }
		((void (*)(int32_t, int32_t))fn)(a0, a1);
		return;
	}
	case HLL_FAST_V_III: {
		stack_ptr -= 3;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t a2 = stack[stack_ptr + 2].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u); a2 = hll_norm_b(a2, bm, 4u);
		}
		((void (*)(int32_t, int32_t, int32_t))fn)(a0, a1, a2);
		return;
	}
	case HLL_FAST_V_IIII: {
		stack_ptr -= 4;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t a2 = stack[stack_ptr + 2].i;
		int32_t a3 = stack[stack_ptr + 3].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u);
			a2 = hll_norm_b(a2, bm, 4u); a3 = hll_norm_b(a3, bm, 8u);
		}
		((void (*)(int32_t, int32_t, int32_t, int32_t))fn)(a0, a1, a2, a3);
		return;
	}
	case HLL_FAST_V_IIIII: {
		stack_ptr -= 5;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t a2 = stack[stack_ptr + 2].i;
		int32_t a3 = stack[stack_ptr + 3].i;
		int32_t a4 = stack[stack_ptr + 4].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u);
			a2 = hll_norm_b(a2, bm, 4u); a3 = hll_norm_b(a3, bm, 8u);
			a4 = hll_norm_b(a4, bm, 16u);
		}
		((void (*)(int32_t, int32_t, int32_t, int32_t, int32_t))fn)(a0, a1, a2, a3, a4);
		return;
	}
	case HLL_FAST_V_IIIIII: {
		stack_ptr -= 6;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t a2 = stack[stack_ptr + 2].i;
		int32_t a3 = stack[stack_ptr + 3].i;
		int32_t a4 = stack[stack_ptr + 4].i;
		int32_t a5 = stack[stack_ptr + 5].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u);
			a2 = hll_norm_b(a2, bm, 4u); a3 = hll_norm_b(a3, bm, 8u);
			a4 = hll_norm_b(a4, bm, 16u); a5 = hll_norm_b(a5, bm, 32u);
		}
		((void (*)(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t))fn)(a0, a1, a2, a3, a4, a5);
		return;
	}
	case HLL_FAST_V_F: {
		stack_ptr -= 1;
		float a0 = stack[stack_ptr].f;
		((void (*)(float))fn)(a0);
		return;
	}
	case HLL_FAST_V_IF: {
		stack_ptr -= 2;
		int32_t a0 = stack[stack_ptr].i;
		float a1 = stack[stack_ptr + 1].f;
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		((void (*)(int32_t, float))fn)(a0, a1);
		return;
	}
	case HLL_FAST_V_IIF: {
		stack_ptr -= 3;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		float a2 = stack[stack_ptr + 2].f;
		if (unlikely(bm)) { a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u); }
		((void (*)(int32_t, int32_t, float))fn)(a0, a1, a2);
		return;
	}
	case HLL_FAST_V_IFF: {
		stack_ptr -= 3;
		int32_t a0 = stack[stack_ptr].i;
		float a1 = stack[stack_ptr + 1].f;
		float a2 = stack[stack_ptr + 2].f;
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		((void (*)(int32_t, float, float))fn)(a0, a1, a2);
		return;
	}
	case HLL_FAST_V_FF: {
		stack_ptr -= 2;
		float a0 = stack[stack_ptr].f;
		float a1 = stack[stack_ptr + 1].f;
		((void (*)(float, float))fn)(a0, a1);
		return;
	}
	case HLL_FAST_V_S: {
		stack_ptr -= 1;
		int32_t s0_slot;
		struct string *s0 = hll_fast_get_string(stack[stack_ptr].i, &s0_slot);
		((void (*)(struct string *))fn)(s0);
		hll_fast_unref_string(s0_slot);
		return;
	}
	case HLL_FAST_V_IS: {
		stack_ptr -= 2;
		int32_t a0 = stack[stack_ptr].i;
		int32_t s1_slot;
		struct string *s1 = hll_fast_get_string(stack[stack_ptr + 1].i, &s1_slot);
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		((void (*)(int32_t, struct string *))fn)(a0, s1);
		hll_fast_unref_string(s1_slot);
		return;
	}
	case HLL_FAST_V_ISI: {
		stack_ptr -= 3;
		int32_t a0 = stack[stack_ptr].i;
		int32_t s1_slot;
		struct string *s1 = hll_fast_get_string(stack[stack_ptr + 1].i, &s1_slot);
		int32_t a2 = stack[stack_ptr + 2].i;
		if (unlikely(bm)) { a0 = hll_norm_b(a0, bm, 1u); a2 = hll_norm_b(a2, bm, 4u); }
		((void (*)(int32_t, struct string *, int32_t))fn)(a0, s1, a2);
		hll_fast_unref_string(s1_slot);
		return;
	}

	/* --- int32_t returns --- */
	case HLL_FAST_I_0:
		stack_push(((int32_t (*)(void))fn)());
		return;
	case HLL_FAST_I_I: {
		stack_ptr -= 1;
		int32_t a0 = stack[stack_ptr].i;
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		stack_push(((int32_t (*)(int32_t))fn)(a0));
		return;
	}
	case HLL_FAST_I_II: {
		stack_ptr -= 2;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		if (unlikely(bm)) { a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u); }
		stack_push(((int32_t (*)(int32_t, int32_t))fn)(a0, a1));
		return;
	}
	case HLL_FAST_I_III: {
		stack_ptr -= 3;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t a2 = stack[stack_ptr + 2].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u); a2 = hll_norm_b(a2, bm, 4u);
		}
		stack_push(((int32_t (*)(int32_t, int32_t, int32_t))fn)(a0, a1, a2));
		return;
	}
	case HLL_FAST_I_IIII: {
		stack_ptr -= 4;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t a2 = stack[stack_ptr + 2].i;
		int32_t a3 = stack[stack_ptr + 3].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u);
			a2 = hll_norm_b(a2, bm, 4u); a3 = hll_norm_b(a3, bm, 8u);
		}
		stack_push(((int32_t (*)(int32_t, int32_t, int32_t, int32_t))fn)(a0, a1, a2, a3));
		return;
	}
	case HLL_FAST_I_IIIII: {
		stack_ptr -= 5;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t a2 = stack[stack_ptr + 2].i;
		int32_t a3 = stack[stack_ptr + 3].i;
		int32_t a4 = stack[stack_ptr + 4].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u);
			a2 = hll_norm_b(a2, bm, 4u); a3 = hll_norm_b(a3, bm, 8u);
			a4 = hll_norm_b(a4, bm, 16u);
		}
		stack_push(((int32_t (*)(int32_t, int32_t, int32_t, int32_t, int32_t))fn)(a0, a1, a2, a3, a4));
		return;
	}
	case HLL_FAST_I_F: {
		stack_ptr -= 1;
		float a0 = stack[stack_ptr].f;
		stack_push(((int32_t (*)(float))fn)(a0));
		return;
	}
	case HLL_FAST_I_IF: {
		stack_ptr -= 2;
		int32_t a0 = stack[stack_ptr].i;
		float a1 = stack[stack_ptr + 1].f;
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		stack_push(((int32_t (*)(int32_t, float))fn)(a0, a1));
		return;
	}
	case HLL_FAST_I_S: {
		stack_ptr -= 1;
		int32_t s0_slot;
		struct string *s0 = hll_fast_get_string(stack[stack_ptr].i, &s0_slot);
		int32_t ret = ((int32_t (*)(struct string *))fn)(s0);
		hll_fast_unref_string(s0_slot);
		stack_push(ret);
		return;
	}
	case HLL_FAST_I_SI: {
		stack_ptr -= 2;
		int32_t s0_slot;
		struct string *s0 = hll_fast_get_string(stack[stack_ptr].i, &s0_slot);
		int32_t a1 = stack[stack_ptr + 1].i;
		if (unlikely(bm)) a1 = hll_norm_b(a1, bm, 2u);
		int32_t ret = ((int32_t (*)(struct string *, int32_t))fn)(s0, a1);
		hll_fast_unref_string(s0_slot);
		stack_push(ret);
		return;
	}
	case HLL_FAST_I_IS: {
		stack_ptr -= 2;
		int32_t a0 = stack[stack_ptr].i;
		int32_t s1_slot;
		struct string *s1 = hll_fast_get_string(stack[stack_ptr + 1].i, &s1_slot);
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		int32_t ret = ((int32_t (*)(int32_t, struct string *))fn)(a0, s1);
		hll_fast_unref_string(s1_slot);
		stack_push(ret);
		return;
	}
	case HLL_FAST_I_ISI: {
		stack_ptr -= 3;
		int32_t a0 = stack[stack_ptr].i;
		int32_t s1_slot;
		struct string *s1 = hll_fast_get_string(stack[stack_ptr + 1].i, &s1_slot);
		int32_t a2 = stack[stack_ptr + 2].i;
		if (unlikely(bm)) { a0 = hll_norm_b(a0, bm, 1u); a2 = hll_norm_b(a2, bm, 4u); }
		int32_t ret = ((int32_t (*)(int32_t, struct string *, int32_t))fn)(a0, s1, a2);
		hll_fast_unref_string(s1_slot);
		stack_push(ret);
		return;
	}

	/* --- bool returns (uint8_t low-byte read + != 0 normalization) --- */
	case HLL_FAST_B_0: {
		uint8_t r = ((uint8_t (*)(void))fn)();
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_I: {
		stack_ptr -= 1;
		int32_t a0 = stack[stack_ptr].i;
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		uint8_t r = ((uint8_t (*)(int32_t))fn)(a0);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_II: {
		stack_ptr -= 2;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		if (unlikely(bm)) { a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u); }
		uint8_t r = ((uint8_t (*)(int32_t, int32_t))fn)(a0, a1);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_III: {
		stack_ptr -= 3;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t a2 = stack[stack_ptr + 2].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u); a2 = hll_norm_b(a2, bm, 4u);
		}
		uint8_t r = ((uint8_t (*)(int32_t, int32_t, int32_t))fn)(a0, a1, a2);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_IIII: {
		stack_ptr -= 4;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t a2 = stack[stack_ptr + 2].i;
		int32_t a3 = stack[stack_ptr + 3].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u);
			a2 = hll_norm_b(a2, bm, 4u); a3 = hll_norm_b(a3, bm, 8u);
		}
		uint8_t r = ((uint8_t (*)(int32_t, int32_t, int32_t, int32_t))fn)(a0, a1, a2, a3);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_IIIII: {
		stack_ptr -= 5;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t a2 = stack[stack_ptr + 2].i;
		int32_t a3 = stack[stack_ptr + 3].i;
		int32_t a4 = stack[stack_ptr + 4].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u);
			a2 = hll_norm_b(a2, bm, 4u); a3 = hll_norm_b(a3, bm, 8u);
			a4 = hll_norm_b(a4, bm, 16u);
		}
		uint8_t r = ((uint8_t (*)(int32_t, int32_t, int32_t, int32_t, int32_t))fn)(a0, a1, a2, a3, a4);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_IIIIII: {
		stack_ptr -= 6;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t a2 = stack[stack_ptr + 2].i;
		int32_t a3 = stack[stack_ptr + 3].i;
		int32_t a4 = stack[stack_ptr + 4].i;
		int32_t a5 = stack[stack_ptr + 5].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u);
			a2 = hll_norm_b(a2, bm, 4u); a3 = hll_norm_b(a3, bm, 8u);
			a4 = hll_norm_b(a4, bm, 16u); a5 = hll_norm_b(a5, bm, 32u);
		}
		uint8_t r = ((uint8_t (*)(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t))fn)(a0, a1, a2, a3, a4, a5);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_F: {
		stack_ptr -= 1;
		float a0 = stack[stack_ptr].f;
		uint8_t r = ((uint8_t (*)(float))fn)(a0);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_IF: {
		stack_ptr -= 2;
		int32_t a0 = stack[stack_ptr].i;
		float a1 = stack[stack_ptr + 1].f;
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		uint8_t r = ((uint8_t (*)(int32_t, float))fn)(a0, a1);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_IIF: {
		stack_ptr -= 3;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		float a2 = stack[stack_ptr + 2].f;
		if (unlikely(bm)) { a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u); }
		uint8_t r = ((uint8_t (*)(int32_t, int32_t, float))fn)(a0, a1, a2);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_IFF: {
		stack_ptr -= 3;
		int32_t a0 = stack[stack_ptr].i;
		float a1 = stack[stack_ptr + 1].f;
		float a2 = stack[stack_ptr + 2].f;
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		uint8_t r = ((uint8_t (*)(int32_t, float, float))fn)(a0, a1, a2);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_IFFI: {
		stack_ptr -= 4;
		int32_t a0 = stack[stack_ptr].i;
		float a1 = stack[stack_ptr + 1].f;
		float a2 = stack[stack_ptr + 2].f;
		int32_t a3 = stack[stack_ptr + 3].i;
		if (unlikely(bm)) { a0 = hll_norm_b(a0, bm, 1u); a3 = hll_norm_b(a3, bm, 8u); }
		uint8_t r = ((uint8_t (*)(int32_t, float, float, int32_t))fn)(a0, a1, a2, a3);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_S: {
		stack_ptr -= 1;
		int32_t s0_slot;
		struct string *s0 = hll_fast_get_string(stack[stack_ptr].i, &s0_slot);
		uint8_t r = ((uint8_t (*)(struct string *))fn)(s0);
		hll_fast_unref_string(s0_slot);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_SS: {
		stack_ptr -= 2;
		int32_t s0_slot, s1_slot;
		struct string *s0 = hll_fast_get_string(stack[stack_ptr].i, &s0_slot);
		struct string *s1 = hll_fast_get_string(stack[stack_ptr + 1].i, &s1_slot);
		uint8_t r = ((uint8_t (*)(struct string *, struct string *))fn)(s0, s1);
		hll_fast_unref_string(s0_slot);
		hll_fast_unref_string(s1_slot);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_SI: {
		stack_ptr -= 2;
		int32_t s0_slot;
		struct string *s0 = hll_fast_get_string(stack[stack_ptr].i, &s0_slot);
		int32_t a1 = stack[stack_ptr + 1].i;
		if (unlikely(bm)) a1 = hll_norm_b(a1, bm, 2u);
		uint8_t r = ((uint8_t (*)(struct string *, int32_t))fn)(s0, a1);
		hll_fast_unref_string(s0_slot);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_IS: {
		stack_ptr -= 2;
		int32_t a0 = stack[stack_ptr].i;
		int32_t s1_slot;
		struct string *s1 = hll_fast_get_string(stack[stack_ptr + 1].i, &s1_slot);
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		uint8_t r = ((uint8_t (*)(int32_t, struct string *))fn)(a0, s1);
		hll_fast_unref_string(s1_slot);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_ISI: {
		stack_ptr -= 3;
		int32_t a0 = stack[stack_ptr].i;
		int32_t s1_slot;
		struct string *s1 = hll_fast_get_string(stack[stack_ptr + 1].i, &s1_slot);
		int32_t a2 = stack[stack_ptr + 2].i;
		if (unlikely(bm)) { a0 = hll_norm_b(a0, bm, 1u); a2 = hll_norm_b(a2, bm, 4u); }
		uint8_t r = ((uint8_t (*)(int32_t, struct string *, int32_t))fn)(a0, s1, a2);
		hll_fast_unref_string(s1_slot);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_IIS: {
		stack_ptr -= 3;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t s2_slot;
		struct string *s2 = hll_fast_get_string(stack[stack_ptr + 2].i, &s2_slot);
		if (unlikely(bm)) { a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u); }
		uint8_t r = ((uint8_t (*)(int32_t, int32_t, struct string *))fn)(a0, a1, s2);
		hll_fast_unref_string(s2_slot);
		stack_push((int32_t)(r != 0));
		return;
	}
	case HLL_FAST_B_ISII: {
		stack_ptr -= 4;
		int32_t a0 = stack[stack_ptr].i;
		int32_t s1_slot;
		struct string *s1 = hll_fast_get_string(stack[stack_ptr + 1].i, &s1_slot);
		int32_t a2 = stack[stack_ptr + 2].i;
		int32_t a3 = stack[stack_ptr + 3].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a2 = hll_norm_b(a2, bm, 4u); a3 = hll_norm_b(a3, bm, 8u);
		}
		uint8_t r = ((uint8_t (*)(int32_t, struct string *, int32_t, int32_t))fn)(a0, s1, a2, a3);
		hll_fast_unref_string(s1_slot);
		stack_push((int32_t)(r != 0));
		return;
	}

	/* --- float returns --- */
	case HLL_FAST_F_0:
		stack_push(((float (*)(void))fn)());
		return;
	case HLL_FAST_F_I: {
		stack_ptr -= 1;
		int32_t a0 = stack[stack_ptr].i;
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		stack_push(((float (*)(int32_t))fn)(a0));
		return;
	}
	case HLL_FAST_F_II: {
		stack_ptr -= 2;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		if (unlikely(bm)) { a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u); }
		stack_push(((float (*)(int32_t, int32_t))fn)(a0, a1));
		return;
	}
	case HLL_FAST_F_III: {
		stack_ptr -= 3;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		int32_t a2 = stack[stack_ptr + 2].i;
		if (unlikely(bm)) {
			a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u); a2 = hll_norm_b(a2, bm, 4u);
		}
		stack_push(((float (*)(int32_t, int32_t, int32_t))fn)(a0, a1, a2));
		return;
	}
	case HLL_FAST_F_F: {
		stack_ptr -= 1;
		float a0 = stack[stack_ptr].f;
		stack_push(((float (*)(float))fn)(a0));
		return;
	}
	case HLL_FAST_F_FF: {
		stack_ptr -= 2;
		float a0 = stack[stack_ptr].f;
		float a1 = stack[stack_ptr + 1].f;
		stack_push(((float (*)(float, float))fn)(a0, a1));
		return;
	}
	case HLL_FAST_F_FFF: {
		stack_ptr -= 3;
		float a0 = stack[stack_ptr].f;
		float a1 = stack[stack_ptr + 1].f;
		float a2 = stack[stack_ptr + 2].f;
		stack_push(((float (*)(float, float, float))fn)(a0, a1, a2));
		return;
	}

	/* --- struct string * returns --- */
	case HLL_FAST_S_0:
		hll_fast_push_string(((struct string *(*)(void))fn)());
		return;
	case HLL_FAST_S_I: {
		stack_ptr -= 1;
		int32_t a0 = stack[stack_ptr].i;
		if (unlikely(bm)) a0 = hll_norm_b(a0, bm, 1u);
		hll_fast_push_string(((struct string *(*)(int32_t))fn)(a0));
		return;
	}
	case HLL_FAST_S_II: {
		stack_ptr -= 2;
		int32_t a0 = stack[stack_ptr].i;
		int32_t a1 = stack[stack_ptr + 1].i;
		if (unlikely(bm)) { a0 = hll_norm_b(a0, bm, 1u); a1 = hll_norm_b(a1, bm, 2u); }
		hll_fast_push_string(((struct string *(*)(int32_t, int32_t))fn)(a0, a1));
		return;
	}
	case HLL_FAST_S_S: {
		stack_ptr -= 1;
		int32_t s0_slot;
		struct string *s0 = hll_fast_get_string(stack[stack_ptr].i, &s0_slot);
		struct string *ret = ((struct string *(*)(struct string *))fn)(s0);
		hll_fast_unref_string(s0_slot);
		hll_fast_push_string(ret);
		return;
	}

	case HLL_FAST_NONE:
	default:
		return;
	}
}
#endif /* !TRACE_HLL */
#endif /* !XSYS4_STATIC_HLL_DISPATCH */

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static void hll_call_ffi(int libno, int fno, struct ain_hll_function *f, struct hll_function *fun)
{
	bool unimplemented = !fun || !fun->fun;

#ifdef XSYS4_STATIC_HLL_DISPATCH
	uint32_t wargs[HLL_MAX_ARGS];
	memset(wargs, 0, sizeof(wargs));
#else
	void *args[HLL_MAX_ARGS];
#endif
	void *ptrs[HLL_MAX_ARGS];
	// A native function may call back into AIN. Its popped arguments must
	// survive reuse (or reallocation) of the VM stack until finalization.
	union vm_value argument_values[HLL_MAX_ARGS];
	int64_t long_vals[HLL_MAX_ARGS];
	uint64_t dummy_vals[HLL_MAX_ARGS];
	// Copy reference arguments to the stack to protect against heap
	// reallocation during HLL calls.
	void *heap_ptrs[HLL_MAX_ARGS];
	int heap_slots[HLL_MAX_ARGS];

	for (int i = 0; i < f->nr_arguments; i++) {
		heap_slots[i] = -1;
		heap_ptrs[i] = NULL;
		dummy_vals[i] = 0;
	}

	for (int i = f->nr_arguments - 1; i >= 0; i--) {
		switch (f->arguments[i].type.data) {
		case AIN_REF_INT:
		case AIN_REF_LONG_INT:
		case AIN_REF_BOOL:
		case AIN_REF_FLOAT:
		case AIN_REF_ENUM:
		case AIN_REF_FUNC_TYPE: {
			// need to create pointer for immediate ref types
			stack_ptr -= 2;
			int pageno = stack[stack_ptr].i;
			int varno  = stack[stack_ptr+1].i;
			if (page_index_valid(pageno) && heap[pageno].page &&
			    varno >= 0 && varno < heap[pageno].page->nr_vars) {
				ptrs[i] = &heap[pageno].page->values[varno];
			} else {
				ptrs[i] = &dummy_vals[i];
			}
#ifdef XSYS4_STATIC_HLL_DISPATCH
			wargs[i] = (uint32_t)(uintptr_t)ptrs[i];
#else
			args[i] = &ptrs[i];
#endif
			break;
		}
		case AIN_STRING: {
			stack_ptr--;
			int s_slot = stack[stack_ptr].i;
			if (string_index_valid(s_slot) && heap[s_slot].s) {
#ifdef XSYS4_STATIC_HLL_DISPATCH
				wargs[i] = (uint32_t)(uintptr_t)heap[s_slot].s;
#else
				args[i] = &heap[s_slot].s;
#endif
			} else {
				stack[stack_ptr].i = -1;
				heap_ptrs[i] = &EMPTY_STRING;
#ifdef XSYS4_STATIC_HLL_DISPATCH
				wargs[i] = (uint32_t)(uintptr_t)heap_ptrs[i];
#else
				args[i] = &heap_ptrs[i];
#endif
			}
			break;
		}
		case AIN_REF_STRING: {
			stack_ptr--;
			int s_slot = stack[stack_ptr].i;
			heap_slots[i] = s_slot;
			heap_ptrs[i] = string_index_valid(s_slot) ? heap[s_slot].s : NULL;
			ptrs[i] = &heap_ptrs[i];
#ifdef XSYS4_STATIC_HLL_DISPATCH
			wargs[i] = (uint32_t)(uintptr_t)ptrs[i];
#else
			args[i] = &ptrs[i];
#endif
			break;
		}
		case AIN_STRUCT:
		case AIN_DELEGATE:
		case AIN_ARRAY_TYPE:
		case AIN_ARRAY: {
			stack_ptr--;
			int p_slot = stack[stack_ptr].i;
			if (page_index_valid(p_slot)) {
#ifdef XSYS4_STATIC_HLL_DISPATCH
				wargs[i] = (uint32_t)(uintptr_t)heap[p_slot].page;
#else
				args[i] = &heap[p_slot].page;
#endif
			} else {
				stack[stack_ptr].i = -1;
				heap_ptrs[i] = NULL;
#ifdef XSYS4_STATIC_HLL_DISPATCH
				wargs[i] = 0;
#else
				args[i] = &heap_ptrs[i];
#endif
			}
			break;
		}
		case AIN_REF_STRUCT:
		case AIN_REF_DELEGATE:
		case AIN_REF_ARRAY_TYPE:
		case AIN_REF_ARRAY: {
			stack_ptr--;
			int p_slot = stack[stack_ptr].i;
			heap_slots[i] = p_slot;
			heap_ptrs[i] = page_index_valid(p_slot) ? heap[p_slot].page : NULL;
			ptrs[i] = &heap_ptrs[i];
#ifdef XSYS4_STATIC_HLL_DISPATCH
			wargs[i] = (uint32_t)(uintptr_t)ptrs[i];
#else
			args[i] = &ptrs[i];
#endif
			break;
		}
		case AIN_WRAP: {
			enum ain_data_type inner = f->arguments[i].type.array_type
				? f->arguments[i].type.array_type->data : AIN_INT;
			switch (inner) {
			case AIN_STRING: {
				stack_ptr--;
				int s_slot = stack[stack_ptr].i;
				heap_slots[i] = s_slot;
				heap_ptrs[i] = string_index_valid(s_slot) ? heap[s_slot].s : NULL;
				ptrs[i] = &heap_ptrs[i];
#ifdef XSYS4_STATIC_HLL_DISPATCH
				wargs[i] = (uint32_t)(uintptr_t)ptrs[i];
#else
				args[i] = &ptrs[i];
#endif
				break;
			}
			case AIN_STRUCT:
			case AIN_ARRAY:
			case AIN_DELEGATE:
			case AIN_ARRAY_TYPE: {
				stack_ptr--;
				int p_slot = stack[stack_ptr].i;
				heap_slots[i] = p_slot;
				heap_ptrs[i] = page_index_valid(p_slot) ? heap[p_slot].page : NULL;
				ptrs[i] = &heap_ptrs[i];
#ifdef XSYS4_STATIC_HLL_DISPATCH
				wargs[i] = (uint32_t)(uintptr_t)ptrs[i];
#else
				args[i] = &ptrs[i];
#endif
				break;
			}
			default: {
				stack_ptr -= 2;
				int pageno = stack[stack_ptr].i;
				int varno  = stack[stack_ptr+1].i;
				if (page_index_valid(pageno) && heap[pageno].page &&
				    varno >= 0 && varno < heap[pageno].page->nr_vars) {
					ptrs[i] = &heap[pageno].page->values[varno];
				} else {
					ptrs[i] = &dummy_vals[i];
				}
#ifdef XSYS4_STATIC_HLL_DISPATCH
				wargs[i] = (uint32_t)(uintptr_t)ptrs[i];
#else
				args[i] = &ptrs[i];
#endif
				break;
			}
			}
			break;
		}
		case AIN_LONG_INT:
			stack_ptr--;
			long_vals[i] = (int64_t)stack[stack_ptr].i;
#ifdef XSYS4_STATIC_HLL_DISPATCH
			wargs[i] = (uint32_t)stack[stack_ptr].i;
#else
			args[i] = &long_vals[i];
#endif
			break;
#ifdef XSYS4_STATIC_HLL_DISPATCH
		case AIN_BOOL:
			stack_ptr--;
			wargs[i] = (uint32_t)(stack[stack_ptr].i != 0);
			break;
		case AIN_FLOAT:
			stack_ptr--;
			memcpy(&wargs[i], &stack[stack_ptr].f, sizeof(uint32_t));
			break;
#endif
		default:
			stack_ptr--;
#ifdef XSYS4_STATIC_HLL_DISPATCH
			wargs[i] = (uint32_t)stack[stack_ptr].i;
#else
			args[i] = &argument_values[i];
#endif
			break;
		}
		argument_values[i] = stack[stack_ptr];
	}

	union {
		union vm_value v;
		int64_t i64;
#ifndef XSYS4_STATIC_HLL_DISPATCH
		ffi_arg arg;
#endif
	} r_buf = { .i64 = 0 };
	union vm_value r = { .i = 0 };
	if (unimplemented) {
		bool should_warn = false;
		if (fun) {
			if (!fun->warned_unimplemented) {
				fun->warned_unimplemented = true;
				should_warn = true;
			}
		} else {
			static uint64_t warned_null_pairs[128];
			static size_t nr_warned_null_pairs = 0;
			uint64_t key = ((uint64_t)(uint32_t)libno << 32) | (uint32_t)fno;
			bool seen = false;
			for (size_t i = 0; i < nr_warned_null_pairs; i++) {
				if (warned_null_pairs[i] == key) {
					seen = true;
					break;
				}
			}
			if (!seen && nr_warned_null_pairs < sizeof(warned_null_pairs) / sizeof(warned_null_pairs[0])) {
				warned_null_pairs[nr_warned_null_pairs++] = key;
				should_warn = true;
			}
		}
		if (should_warn) {
			WARNING("Unimplemented HLL function: %s.%s", ain->libraries[libno].name, f->name);
		}
		switch (f->return_type.data) {
		case AIN_STRING:
			r.ref = string_ref(&EMPTY_STRING);
			break;
		case AIN_ARRAY:
			r.ref = (ain->version >= 11 && f->return_type.array_type)
				? v12_array_new(f->return_type.array_type, 0, false) : NULL;
			break;
		case AIN_ARRAY_TYPE:
			r.ref = NULL;
			break;
		case AIN_STRUCT:
			r.i = alloc_struct(f->return_type.struc);
			break;
		case AIN_WRAP:
		case AIN_REF_TYPE:
			r.i = -1;
			break;
		case AIN_FLOAT:
			r.f = 0.0f;
			break;
		default:
			r.i = 0;
			break;
		}
	} else {
#ifdef XSYS4_STATIC_HLL_DISPATCH
		uint32_t ain_ret_kind = WASM_HLL_SIG_RET(fun->ain_wasm_sig);
		if (!wasm_hll_invoke(fun->fun, fun->c_wasm_sig, ain_ret_kind, wargs, &r_buf)) {
			VM_ERROR("Unsupported WASM HLL signature 0x%08x for %s.%s (ain=0x%08x)",
				fun->c_wasm_sig, ain->libraries[libno].name, f->name, fun->ain_wasm_sig);
		}
#elif defined(TRACE_HLL)
		trace_hll_call(&ain->libraries[libno], f, fun, &r_buf.v, args);
#else
		ffi_call(&fun->cif, (void*)fun->fun, &r_buf, args);
#endif
		r = r_buf.v;
	}

	for (int i = 0; i < f->nr_arguments; i++) {
		// XXX: We don't increase the ref count when passing ref arguments to HLL
		//      functions, so we need to avoid decreasing it via variable_fini
		switch (f->arguments[i].type.data) {
		case AIN_REF_INT:
		case AIN_REF_LONG_INT:
		case AIN_REF_BOOL:
		case AIN_REF_FLOAT:
		case AIN_REF_ENUM:
			break;
		case AIN_REF_STRING:
			if (string_index_valid(heap_slots[i])) {
				heap[heap_slots[i]].s = heap_ptrs[i] ? heap_ptrs[i] : string_ref(&EMPTY_STRING);
			} else if (heap_ptrs[i]) {
				free_string(heap_ptrs[i]);
			}
			break;
		case AIN_REF_STRUCT:
		case AIN_REF_DELEGATE:
		case AIN_REF_ARRAY_TYPE:
		case AIN_REF_ARRAY:
			if (page_index_valid(heap_slots[i])) {
				heap_set_page(heap_slots[i], heap_ptrs[i]);
			} else if (heap_ptrs[i]) {
				delete_page_vars(heap_ptrs[i]);
				free_page(heap_ptrs[i]);
			}
			break;
		case AIN_WRAP: {
			enum ain_data_type inner = f->arguments[i].type.array_type
				? f->arguments[i].type.array_type->data : AIN_INT;
			switch (inner) {
			case AIN_STRING:
				if (string_index_valid(heap_slots[i])) {
					heap[heap_slots[i]].s = heap_ptrs[i] ? heap_ptrs[i] : string_ref(&EMPTY_STRING);
				} else if (heap_ptrs[i]) {
					free_string(heap_ptrs[i]);
				}
				break;
			case AIN_STRUCT:
			case AIN_ARRAY:
			case AIN_DELEGATE:
			case AIN_ARRAY_TYPE:
				if (page_index_valid(heap_slots[i])) {
					heap_set_page(heap_slots[i], heap_ptrs[i]);
				} else if (heap_ptrs[i]) {
					delete_page_vars(heap_ptrs[i]);
					free_page(heap_ptrs[i]);
				}
				break;
			default:
				break;
			}
			break;
		}
		case AIN_REF_FUNC_TYPE:
			break;
		case AIN_ARRAY_TYPE:
			// Sys41VM doesn't make a copy when passing an array by value.
			if (ain->version <= 1)
				break;
			// fallthrough
		default:
			variable_fini(argument_values[i], f->arguments[i].type.data, false);
			break;
		}
	}

	int slot;
	switch (f->return_type.data) {
	case AIN_VOID:
		break;
	case AIN_STRING:
		slot = heap_alloc_slot(VM_STRING);
		heap[slot].s = r.ref ? r.ref : string_ref(&EMPTY_STRING);
		stack_push(slot);
		break;
	case AIN_ARRAY:
	case AIN_ARRAY_TYPE:
		stack_push(heap_alloc_page(r.ref));
		break;
	case AIN_LONG_INT:
		stack_push((int32_t)r_buf.i64);
		break;
	case AIN_BOOL: {
#ifdef XSYS4_STATIC_HLL_DISPATCH
		stack_push(r.i != 0);
#else
		uint8_t b = 0;
		memcpy(&b, &r, sizeof(b));
		stack_push(b != 0);
#endif
		break;
	}
	default:
		stack_push(r);
		break;
	}
}

#define FFI_HAS_FAST_DISPATCH 1

void hll_call(int libno, int fno)
{
	if (unlikely(!ain || libno < 0 || libno >= ain->nr_libraries ||
	             fno < 0 || fno >= ain->libraries[libno].nr_functions)) {
		VM_ERROR("Invalid HLL call index: %d.%d", libno, fno);
	}
	int prev_hll_libno = current_hll_libno;
	int prev_hll_fno = current_hll_fno;
	current_hll_libno = libno;
	current_hll_fno = fno;
	last_hll_libno = libno;
	last_hll_fno = fno;
	static bool test_crash_checked = false;
	static const char *test_crash = NULL;
	if (unlikely(!test_crash_checked)) {
		test_crash = getenv("XSYSTEM4_TEST_CRASH");
		test_crash_checked = true;
	}
	if (unlikely(test_crash && *test_crash)) {
		if (!strcmp(test_crash, "vm_error")) {
			VM_ERROR("Synthetic VM_ERROR crash test in %s.%s", ain->libraries[libno].name, ain->libraries[libno].functions[fno].name);
		} else if (!strcmp(test_crash, "sigsegv")) {
			volatile int *bad_ptr = (volatile int *)0xdead0000ULL;
			*bad_ptr = 42;
		}
	}

	struct ain_hll_function *f = &ain->libraries[libno].functions[fno];
	if (unlikely(f->nr_arguments < 0 || f->nr_arguments > HLL_MAX_ARGS)) {
		VM_ERROR("Too many arguments to HLL function %s.%s: %d",
			ain->libraries[libno].name, f->name, f->nr_arguments);
	}
	struct hll_function *fun = (libraries && libraries[libno]) ? &libraries[libno][fno] : NULL;

#ifdef FFI_HAS_FAST_DISPATCH
#if !defined(TRACE_HLL) && !defined(XSYS4_STATIC_HLL_DISPATCH)
	if (likely(fun && fun->fun && fun->fast_sig != HLL_FAST_NONE)) {
		hll_call_fast(fun);
		current_hll_libno = prev_hll_libno;
		current_hll_fno = prev_hll_fno;
		return;
	}
#endif
	hll_call_ffi(libno, fno, f, fun);
	current_hll_libno = prev_hll_libno;
	current_hll_fno = prev_hll_fno;
	return;
#else
	/* Standalone extraction fallback (e.g. unit tests extracting hll_call() in isolation). */
	bool unimplemented = !fun || !fun->fun;

	void *args[HLL_MAX_ARGS];
	void *ptrs[HLL_MAX_ARGS];
	// A native function may call back into AIN. Its popped arguments must
	// survive reuse (or reallocation) of the VM stack until finalization.
	union vm_value argument_values[HLL_MAX_ARGS];
	int64_t long_vals[HLL_MAX_ARGS];
	uint64_t dummy_vals[HLL_MAX_ARGS];
	// Copy reference arguments to the stack to protect against heap
	// reallocation during HLL calls.
	void *heap_ptrs[HLL_MAX_ARGS];
	int heap_slots[HLL_MAX_ARGS];

	for (int i = 0; i < f->nr_arguments; i++) {
		heap_slots[i] = -1;
		heap_ptrs[i] = NULL;
		dummy_vals[i] = 0;
	}

	for (int i = f->nr_arguments - 1; i >= 0; i--) {
		switch (f->arguments[i].type.data) {
		case AIN_REF_INT:
		case AIN_REF_LONG_INT:
		case AIN_REF_BOOL:
		case AIN_REF_FLOAT:
		case AIN_REF_ENUM:
		case AIN_REF_FUNC_TYPE: {
			// need to create pointer for immediate ref types
			stack_ptr -= 2;
			int pageno = stack[stack_ptr].i;
			int varno  = stack[stack_ptr+1].i;
			if (page_index_valid(pageno) && heap[pageno].page &&
			    varno >= 0 && varno < heap[pageno].page->nr_vars) {
				ptrs[i] = &heap[pageno].page->values[varno];
			} else {
				ptrs[i] = &dummy_vals[i];
			}
			args[i] = &ptrs[i];
			break;
		}
		case AIN_STRING: {
			stack_ptr--;
			int s_slot = stack[stack_ptr].i;
			if (string_index_valid(s_slot) && heap[s_slot].s) {
				args[i] = &heap[s_slot].s;
			} else {
				stack[stack_ptr].i = -1;
				heap_ptrs[i] = &EMPTY_STRING;
				args[i] = &heap_ptrs[i];
			}
			break;
		}
		case AIN_REF_STRING: {
			stack_ptr--;
			int s_slot = stack[stack_ptr].i;
			heap_slots[i] = s_slot;
			heap_ptrs[i] = string_index_valid(s_slot) ? heap[s_slot].s : NULL;
			ptrs[i] = &heap_ptrs[i];
			args[i] = &ptrs[i];
			break;
		}
		case AIN_STRUCT:
		case AIN_DELEGATE:
		case AIN_ARRAY_TYPE:
		case AIN_ARRAY: {
			stack_ptr--;
			int p_slot = stack[stack_ptr].i;
			if (page_index_valid(p_slot)) {
				args[i] = &heap[p_slot].page;
			} else {
				stack[stack_ptr].i = -1;
				heap_ptrs[i] = NULL;
				args[i] = &heap_ptrs[i];
			}
			break;
		}
		case AIN_REF_STRUCT:
		case AIN_REF_DELEGATE:
		case AIN_REF_ARRAY_TYPE:
		case AIN_REF_ARRAY: {
			stack_ptr--;
			int p_slot = stack[stack_ptr].i;
			heap_slots[i] = p_slot;
			heap_ptrs[i] = page_index_valid(p_slot) ? heap[p_slot].page : NULL;
			ptrs[i] = &heap_ptrs[i];
			args[i] = &ptrs[i];
			break;
		}
		case AIN_WRAP: {
			enum ain_data_type inner = f->arguments[i].type.array_type
				? f->arguments[i].type.array_type->data : AIN_INT;
			switch (inner) {
			case AIN_STRING: {
				stack_ptr--;
				int s_slot = stack[stack_ptr].i;
				heap_slots[i] = s_slot;
				heap_ptrs[i] = string_index_valid(s_slot) ? heap[s_slot].s : NULL;
				ptrs[i] = &heap_ptrs[i];
				args[i] = &ptrs[i];
				break;
			}
			case AIN_STRUCT:
			case AIN_ARRAY:
			case AIN_DELEGATE:
			case AIN_ARRAY_TYPE: {
				stack_ptr--;
				int p_slot = stack[stack_ptr].i;
				heap_slots[i] = p_slot;
				heap_ptrs[i] = page_index_valid(p_slot) ? heap[p_slot].page : NULL;
				ptrs[i] = &heap_ptrs[i];
				args[i] = &ptrs[i];
				break;
			}
			default: {
				stack_ptr -= 2;
				int pageno = stack[stack_ptr].i;
				int varno  = stack[stack_ptr+1].i;
				if (page_index_valid(pageno) && heap[pageno].page &&
				    varno >= 0 && varno < heap[pageno].page->nr_vars) {
					ptrs[i] = &heap[pageno].page->values[varno];
				} else {
					ptrs[i] = &dummy_vals[i];
				}
				args[i] = &ptrs[i];
				break;
			}
			}
			break;
		}
		case AIN_LONG_INT:
			stack_ptr--;
			long_vals[i] = (int64_t)stack[stack_ptr].i;
			args[i] = &long_vals[i];
			break;
		default:
			stack_ptr--;
			args[i] = &argument_values[i];
			break;
		}
		argument_values[i] = stack[stack_ptr];
	}

	union {
		union vm_value v;
		int64_t i64;
		ffi_arg arg;
	} r_buf = { .i64 = 0 };
	union vm_value r = { .i = 0 };
	if (unimplemented) {
		bool should_warn = false;
		if (fun) {
			if (!fun->warned_unimplemented) {
				fun->warned_unimplemented = true;
				should_warn = true;
			}
		} else {
			static uint64_t warned_null_pairs[128];
			static size_t nr_warned_null_pairs = 0;
			uint64_t key = ((uint64_t)(uint32_t)libno << 32) | (uint32_t)fno;
			bool seen = false;
			for (size_t i = 0; i < nr_warned_null_pairs; i++) {
				if (warned_null_pairs[i] == key) {
					seen = true;
					break;
				}
			}
			if (!seen && nr_warned_null_pairs < sizeof(warned_null_pairs) / sizeof(warned_null_pairs[0])) {
				warned_null_pairs[nr_warned_null_pairs++] = key;
				should_warn = true;
			}
		}
		if (should_warn) {
			WARNING("Unimplemented HLL function: %s.%s", ain->libraries[libno].name, f->name);
		}
		switch (f->return_type.data) {
		case AIN_STRING:
			r.ref = string_ref(&EMPTY_STRING);
			break;
		case AIN_ARRAY:
			r.ref = (ain->version >= 11 && f->return_type.array_type)
				? v12_array_new(f->return_type.array_type, 0, false) : NULL;
			break;
		case AIN_ARRAY_TYPE:
			r.ref = NULL;
			break;
		case AIN_STRUCT:
			r.i = alloc_struct(f->return_type.struc);
			break;
		case AIN_WRAP:
		case AIN_REF_TYPE:
			r.i = -1;
			break;
		case AIN_FLOAT:
			r.f = 0.0f;
			break;
		default:
			r.i = 0;
			break;
		}
	} else {
#ifdef TRACE_HLL
		trace_hll_call(&ain->libraries[libno], f, fun, &r_buf.v, args);
#else
		ffi_call(&fun->cif, (void*)fun->fun, &r_buf, args);
#endif
		r = r_buf.v;
	}


	for (int i = 0; i < f->nr_arguments; i++) {
		// XXX: We don't increase the ref count when passing ref arguments to HLL
		//      functions, so we need to avoid decreasing it via variable_fini
		switch (f->arguments[i].type.data) {
		case AIN_REF_INT:
		case AIN_REF_LONG_INT:
		case AIN_REF_BOOL:
		case AIN_REF_FLOAT:
		case AIN_REF_ENUM:
			break;
		case AIN_REF_STRING:
			if (string_index_valid(heap_slots[i])) {
				heap[heap_slots[i]].s = heap_ptrs[i] ? heap_ptrs[i] : string_ref(&EMPTY_STRING);
			} else if (heap_ptrs[i]) {
				free_string(heap_ptrs[i]);
			}
			break;
		case AIN_REF_STRUCT:
		case AIN_REF_DELEGATE:
		case AIN_REF_ARRAY_TYPE:
		case AIN_REF_ARRAY:
			if (page_index_valid(heap_slots[i])) {
				heap_set_page(heap_slots[i], heap_ptrs[i]);
			} else if (heap_ptrs[i]) {
				delete_page_vars(heap_ptrs[i]);
				free_page(heap_ptrs[i]);
			}
			break;
		case AIN_WRAP: {
			enum ain_data_type inner = f->arguments[i].type.array_type
				? f->arguments[i].type.array_type->data : AIN_INT;
			switch (inner) {
			case AIN_STRING:
				if (string_index_valid(heap_slots[i])) {
					heap[heap_slots[i]].s = heap_ptrs[i] ? heap_ptrs[i] : string_ref(&EMPTY_STRING);
				} else if (heap_ptrs[i]) {
					free_string(heap_ptrs[i]);
				}
				break;
			case AIN_STRUCT:
			case AIN_ARRAY:
			case AIN_DELEGATE:
			case AIN_ARRAY_TYPE:
				if (page_index_valid(heap_slots[i])) {
					heap_set_page(heap_slots[i], heap_ptrs[i]);
				} else if (heap_ptrs[i]) {
					delete_page_vars(heap_ptrs[i]);
					free_page(heap_ptrs[i]);
				}
				break;
			default:
				break;
			}
			break;
		}
		case AIN_REF_FUNC_TYPE:
			break;
		case AIN_ARRAY_TYPE:
			// Sys41VM doesn't make a copy when passing an array by value.
			if (ain->version <= 1)
				break;
			// fallthrough
		default:
			variable_fini(argument_values[i], f->arguments[i].type.data, false);
			break;
		}
	}

	int slot;
	switch (f->return_type.data) {
	case AIN_VOID:
		break;
	case AIN_STRING:
		slot = heap_alloc_slot(VM_STRING);
		heap[slot].s = r.ref ? r.ref : string_ref(&EMPTY_STRING);
		stack_push(slot);
		break;
	case AIN_ARRAY:
	case AIN_ARRAY_TYPE:
		stack_push(heap_alloc_page(r.ref));
		break;
	case AIN_LONG_INT:
		stack_push((int32_t)r_buf.i64);
		break;
	case AIN_BOOL: {
		uint8_t b = 0;
		memcpy(&b, &r, sizeof(b));
		stack_push(b != 0);
		break;
	}
	default:
		stack_push(r);
		break;
	}
	current_hll_libno = prev_hll_libno;
	current_hll_fno = prev_hll_fno;
#endif /* FFI_HAS_FAST_DISPATCH */
}

extern struct static_library lib_ACXLoader;
extern struct static_library lib_ACXLoaderP2;
extern struct static_library lib_ADVSYS;
extern struct static_library lib_AFAFactory;
extern struct static_library lib_AliceLogo;
extern struct static_library lib_AliceLogo2;
extern struct static_library lib_AliceLogo3;
extern struct static_library lib_AliceLogo4;
extern struct static_library lib_AliceLogo5;
extern struct static_library lib_AnteaterADVEngine;
extern struct static_library lib_AnteaterADVLogList;
extern struct static_library lib_Array;
extern struct static_library lib_BanMisc;
extern struct static_library lib_Bitarray;
extern struct static_library lib_CalcTable;
extern struct static_library lib_CGManager;
extern struct static_library lib_ChipmunkSpriteEngine;
extern struct static_library lib_ChrLoader;
extern struct static_library lib_CommonSystemData;
extern struct static_library lib_Confirm;
extern struct static_library lib_Confirm2;
extern struct static_library lib_Confirm3;
extern struct static_library lib_CrayfishLogViewer;
extern struct static_library lib_Cursor;
extern struct static_library lib_DALKDemo;
extern struct static_library lib_DALKEDemo;
extern struct static_library lib_Data;
extern struct static_library lib_DataFile;
extern struct static_library lib_Dialog;
extern struct static_library lib_Discord;
extern struct static_library lib_DrawDungeon;
extern struct static_library lib_DrawDungeon2;
extern struct static_library lib_DrawDungeon14;
extern struct static_library lib_DrawEffect;
extern struct static_library lib_DrawField;
extern struct static_library lib_DrawGraph;
extern struct static_library lib_DrawMovie;
extern struct static_library lib_DrawMovie2;
extern struct static_library lib_DrawMovie3;
extern struct static_library lib_DrawNumeral;
extern struct static_library lib_DrawPluginManager;
extern struct static_library lib_DrawRain;
extern struct static_library lib_DrawRipple;
extern struct static_library lib_DrawSimpleText;
extern struct static_library lib_DrawSnow;
extern struct static_library lib_File;
extern struct static_library lib_File2;
extern struct static_library lib_ADVEngine;
extern struct static_library lib_FileDialog;
extern struct static_library lib_FileOperation;
extern struct static_library lib_Clipboard;
extern struct static_library lib_EXWriter;
extern struct static_library lib_TextFile;
extern struct static_library lib_TextFileWriter;
extern struct static_library lib_FillAngle;
extern struct static_library lib_GoatGUIEngine;
extern struct static_library lib_Gpx2Plus;
extern struct static_library lib_GUIEngine;
extern struct static_library lib_HashMap;
extern struct static_library lib_HTTPDownloader;
extern struct static_library lib_IbisInputEngine;
extern struct static_library lib_InputDevice;
extern struct static_library lib_InputString;
extern struct static_library lib_InstallInfo;
extern struct static_library lib_KiwiSoundEngine;
extern struct static_library lib_KiwiSoundEngine_v12;
extern struct static_library lib_LoadCG;
extern struct static_library lib_MADLoader;
extern struct static_library lib_MainEXFile;
extern struct static_library lib_MainSurface;
extern struct static_library lib_MamanyoDemo;
extern struct static_library lib_MamanyoSDemo;
extern struct static_library lib_MarmotModelEngine;
extern struct static_library lib_Math;
extern struct static_library lib_MapLoader;
extern struct static_library lib_MenuMsg;
extern struct static_library lib_MonsterInfo;
extern struct static_library lib_MsgLogManager;
extern struct static_library lib_MsgLogViewer;
extern struct static_library lib_MsgSkip;
extern struct static_library lib_MusicSystem;
extern struct static_library lib_NewFont;
extern struct static_library lib_OutputLog;
extern struct static_library lib_P3MapSprite;
extern struct static_library lib_P3SquareSprite;
extern struct static_library lib_PassRegister;
extern struct static_library lib_PastelChime2;
extern struct static_library lib_PartsEngine;
extern struct static_library lib_PCInfo;
extern struct static_library lib_PixelRestore;
extern struct static_library lib_PlayDemo;
extern struct static_library lib_PlayMovie;
extern struct static_library lib_ReignEngine;
extern struct static_library lib_SACT2;
extern struct static_library lib_SACTDX;
extern struct static_library lib_SealEngine;
extern struct static_library lib_SengokuRanceFont;
extern struct static_library lib_Sound2ex;
extern struct static_library lib_SoundFilePlayer;
extern struct static_library lib_StoatSpriteEngine;
extern struct static_library lib_StretchHelper;
extern struct static_library lib_SystemService;
extern struct static_library lib_Sys43VM;
extern struct static_library lib_SystemServiceEx;
extern struct static_library lib_TapirEngine;
extern struct static_library lib_TextSurfaceManager;
extern struct static_library lib_Timer;
extern struct static_library lib_Toushin3Loader;
extern struct static_library lib_vmAnime;
extern struct static_library lib_vmArray;
extern struct static_library lib_vmCG;
extern struct static_library lib_vmChrLoader;
extern struct static_library lib_vmCursor;
extern struct static_library lib_vmDalkGaiden;
extern struct static_library lib_vmData;
extern struct static_library lib_vmDialog;
extern struct static_library lib_vmDrawGauge;
extern struct static_library lib_vmDrawMsg;
extern struct static_library lib_vmDrawNumber;
extern struct static_library lib_vmFile;
extern struct static_library lib_vmGraph;
extern struct static_library lib_vmGraphQuake;
extern struct static_library lib_vmKey;
extern struct static_library lib_vmMapLoader;
extern struct static_library lib_vmMsgLog;
extern struct static_library lib_vmMsgSkip;
extern struct static_library lib_vmMusic;
extern struct static_library lib_vmSound;
extern struct static_library lib_vmSprite;
extern struct static_library lib_vmString;
extern struct static_library lib_vmSurface;
extern struct static_library lib_vmSystem;
extern struct static_library lib_vmTimer;
extern struct static_library lib_ValueEncryption;
extern struct static_library lib_VSFile;

static struct static_library *static_libraries[] = {
	&lib_ACXLoader,
	&lib_ACXLoaderP2,
	&lib_ADVSYS,
	&lib_AFAFactory,
	&lib_AliceLogo,
	&lib_AliceLogo2,
	&lib_AliceLogo3,
	&lib_AliceLogo4,
	&lib_AliceLogo5,
	&lib_AnteaterADVEngine,
	&lib_AnteaterADVLogList,
	&lib_Array,
	&lib_BanMisc,
	&lib_Bitarray,
	&lib_CalcTable,
	&lib_CGManager,
	&lib_ChipmunkSpriteEngine,
	&lib_ChrLoader,
	&lib_CommonSystemData,
	&lib_Confirm,
	&lib_Confirm2,
	&lib_Confirm3,
	&lib_CrayfishLogViewer,
	&lib_Cursor,
	&lib_DALKDemo,
	&lib_DALKEDemo,
	&lib_Data,
	&lib_DataFile,
	&lib_Dialog,
	&lib_Discord,
	&lib_DrawDungeon,
	&lib_DrawDungeon2,
	&lib_DrawDungeon14,
	&lib_DrawEffect,
	&lib_DrawField,
	&lib_DrawGraph,
	&lib_DrawMovie,
	&lib_DrawMovie2,
	&lib_DrawMovie3,
	&lib_DrawNumeral,
	&lib_DrawPluginManager,
	&lib_DrawRain,
	&lib_DrawRipple,
	&lib_DrawSimpleText,
	&lib_DrawSnow,
	&lib_File,
	&lib_File2,
	&lib_ADVEngine,
	&lib_FileDialog,
	&lib_FileOperation,
	&lib_Clipboard,
	&lib_EXWriter,
	&lib_TextFile,
	&lib_TextFileWriter,
	&lib_FillAngle,
	&lib_GoatGUIEngine,
	&lib_Gpx2Plus,
	&lib_GUIEngine,
	&lib_HashMap,
	&lib_HTTPDownloader,
	&lib_IbisInputEngine,
	&lib_InputDevice,
	&lib_InputString,
	&lib_InstallInfo,
	&lib_KiwiSoundEngine,
	&lib_LoadCG,
	&lib_MADLoader,
	&lib_MainEXFile,
	&lib_MainSurface,
	&lib_MamanyoDemo,
	&lib_MamanyoSDemo,
	&lib_MarmotModelEngine,
	&lib_Math,
	&lib_MapLoader,
	&lib_MenuMsg,
	&lib_MonsterInfo,
	&lib_MsgLogManager,
	&lib_MsgLogViewer,
	&lib_MsgSkip,
	&lib_MusicSystem,
	&lib_NewFont,
	&lib_OutputLog,
	&lib_P3MapSprite,
	&lib_P3SquareSprite,
	&lib_PassRegister,
	&lib_PastelChime2,
	&lib_PartsEngine,
	&lib_PCInfo,
	&lib_PixelRestore,
	&lib_PlayDemo,
	&lib_PlayMovie,
	&lib_ReignEngine,
	&lib_SACT2,
	&lib_SACTDX,
	&lib_SealEngine,
	&lib_SengokuRanceFont,
	&lib_Sound2ex,
	&lib_SoundFilePlayer,
	&lib_StoatSpriteEngine,
	&lib_StretchHelper,
	&lib_SystemService,
	&lib_Sys43VM,
	&lib_SystemServiceEx,
	&lib_TapirEngine,
	&lib_TextSurfaceManager,
	&lib_Timer,
	&lib_Toushin3Loader,
	&lib_vmAnime,
	&lib_vmArray,
	&lib_vmCG,
	&lib_vmChrLoader,
	&lib_vmCursor,
	&lib_vmDalkGaiden,
	&lib_vmData,
	&lib_vmDialog,
	&lib_vmDrawGauge,
	&lib_vmDrawMsg,
	&lib_vmDrawNumber,
	&lib_vmFile,
	&lib_vmGraph,
	&lib_vmGraphQuake,
	&lib_vmKey,
	&lib_vmMapLoader,
	&lib_vmMsgLog,
	&lib_vmMsgSkip,
	&lib_vmMusic,
	&lib_vmSound,
	&lib_vmSprite,
	&lib_vmString,
	&lib_vmSurface,
	&lib_vmSystem,
	&lib_vmTimer,
	&lib_ValueEncryption,
	&lib_VSFile,
	NULL
};

static struct static_library *find_static_library(const char *name)
{
	if (!strcmp(name, "KiwiSoundEngine")) {
		if (ain->version >= 12)
			return &lib_KiwiSoundEngine_v12;
		int libno = ain_get_library(ain, "KiwiSoundEngine");
		if (libno >= 0 && ain_get_library_function(ain, libno, "Prepare") >= 0)
			return &lib_KiwiSoundEngine_v12;
	}
	for (int j = 0; static_libraries[j]; j++)
		if (!strcmp(name, static_libraries[j]->name)) return static_libraries[j];
	return NULL;
}

static ffi_type *ain_to_ffi_type(enum ain_data_type type)
{
	switch (type) {
	case AIN_VOID:
#ifdef XSYS4_STATIC_HLL_DISPATCH
		return &wasm_ffi_type_void;
#else
		return &ffi_type_void;
#endif
	case AIN_INT:
	case AIN_BOOL:
	case AIN_FUNC_TYPE:
	case AIN_ENUM:
	case AIN_ENUM2:
#ifdef XSYS4_STATIC_HLL_DISPATCH
		return &wasm_ffi_type_i32;
#else
		return &ffi_type_sint32;
#endif
	case AIN_LONG_INT:
#ifdef XSYS4_STATIC_HLL_DISPATCH
		return &wasm_ffi_type_i64;
#else
		return &ffi_type_sint64;
#endif
	case AIN_FLOAT:
#ifdef XSYS4_STATIC_HLL_DISPATCH
		return &wasm_ffi_type_f32;
#else
		return &ffi_type_float;
#endif
	case AIN_STRING:
	case AIN_STRUCT:
	case AIN_DELEGATE:
	case AIN_ARRAY_TYPE:
	case AIN_ARRAY:
	case AIN_REF_TYPE:
	case AIN_WRAP:
	case AIN_IMAIN_SYSTEM: // ???
#ifdef XSYS4_STATIC_HLL_DISPATCH
		return &wasm_ffi_type_ptr;
#else
		return &ffi_type_pointer;
#endif
	default:
		ERROR("Unhandled type in HLL function: %d", type);
	}
}

static void link_static_library_function(struct hll_function *dst, struct ain_hll_function *src, void *funcptr)
{
	dst->fun = funcptr;
	dst->nr_args = src->nr_arguments;
#ifdef XSYS4_STATIC_HLL_DISPATCH
	dst->args = dst->nr_args ? xcalloc(dst->nr_args, sizeof(wasm_type_t)) : NULL;
	uint32_t fmask = 0;
	for (unsigned int i = 0; i < dst->nr_args; i++) {
		dst->args[i] = *ain_to_ffi_type(src->arguments[i].type.data);
		if (dst->args[i] == WASM_TYPE_F32 && i < 25)
			fmask |= (1u << i);
	}
	dst->return_type = *ain_to_ffi_type(src->return_type.data);
	uint32_t ret_kind;
	switch (dst->return_type) {
	case WASM_TYPE_VOID: ret_kind = WASM_RET_VOID; break;
	case WASM_TYPE_F32:  ret_kind = WASM_RET_F32;  break;
	case WASM_TYPE_I64:  ret_kind = WASM_RET_I64;  break;
	default:             ret_kind = WASM_RET_I32;  break;
	}
	dst->ain_wasm_sig = WASM_HLL_SIG(ret_kind, dst->nr_args, fmask);
	dst->c_wasm_sig = dst->ain_wasm_sig;
	dst->fast_sig = HLL_FAST_NONE;
	dst->fast_bool_mask = 0;
#else
	dst->args = xcalloc(dst->nr_args, sizeof(ffi_type*));

	for (unsigned int i = 0; i < dst->nr_args; i++) {
		dst->args[i] = ain_to_ffi_type(src->arguments[i].type.data);
	}
	dst->return_type = ain_to_ffi_type(src->return_type.data);

	if (ffi_prep_cif(&dst->cif, FFI_DEFAULT_ABI, dst->nr_args, dst->return_type, dst->args) != FFI_OK)
		ERROR("Failed to link HLL function");

	dst->fast_sig = classify_hll_fast_sig(src, &dst->fast_bool_mask);
#endif
}

/*
 * "Link" a library that has been compiled into the xsystem4 executable.
 */
static struct hll_function *link_static_library(struct ain_library *ainlib, struct static_library *lib)
{
	struct hll_function *dst = xcalloc(ainlib->nr_functions, sizeof(struct hll_function));

	for (int i = 0; i < ainlib->nr_functions; i++) {
		if (ainlib->functions[i].nr_arguments < 0 || ainlib->functions[i].nr_arguments > HLL_MAX_ARGS)
			ERROR("Too many arguments to library function: %s", ainlib->functions[i].name);
		for (int j = 0; lib->functions[j].name; j++) {
			if (!strcmp(ainlib->functions[i].name, lib->functions[j].name)) {
				struct static_hll_function *entry = &lib->functions[j];
				void *function = entry->resolve ? entry->resolve(&ainlib->functions[i]) : entry->fun;
				if (function) {
					link_static_library_function(&dst[i], &ainlib->functions[i], function);
#ifdef XSYS4_STATIC_HLL_DISPATCH
					const char *sig_lib = (lib == &lib_KiwiSoundEngine_v12)
						? "KiwiSoundEngine_v12" : lib->name;
					dst[i].c_wasm_sig = wasm_hll_resolve_c_sig(
						sig_lib, entry->name, dst[i].ain_wasm_sig, entry->resolve != NULL);
#endif
				}
				break;
			}
		}
	}

	return dst;
}

static void library_run(struct static_library *lib, const char *name)
{
	for (int i = 0; lib->functions[i].name; i++) {
		if (!strcmp(lib->functions[i].name, name)) {
			((void(*)(void))lib->functions[i].fun)();
			break;
		}
	}
}

static void library_run_all(const char *name)
{
	for (int i = 0; i < ain->nr_libraries; i++) {
		// These signatures contain generic and callback types handled directly
		// by the VM, not by the C FFI.
		if (v12_builtin_library(ain->libraries[i].name))
			continue;
		struct static_library *library = find_static_library(ain->libraries[i].name);
		if (library) library_run(library, name);
	}
}

static void link_libraries(void)
{
	if (libraries)
		return;

	libraries = xcalloc(ain->nr_libraries, sizeof(struct hll_function*));

	for (int i = 0; i < ain->nr_libraries; i++) {
		if (v12_builtin_library(ain->libraries[i].name))
			continue;
		struct static_library *library = find_static_library(ain->libraries[i].name);
		if (library) libraries[i] = link_static_library(&ain->libraries[i], library);
		if (!libraries[i])
			WARNING("Unimplemented library: %s", ain->libraries[i].name);
	}
}

bool libraries_initialized = false;
static int libraries_init_count = 0;

#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
struct hll_replacement {
	struct static_hll_function *entry;
	struct static_hll_function original;
	struct hll_replacement *next;
};
static struct hll_replacement *replacements;

void unlink_libraries(void)
{
	if (libraries) {
		if (ain) {
			for (int i = 0; i < ain->nr_libraries; i++) {
				if (!libraries[i])
					continue;
				for (int j = 0; j < ain->libraries[i].nr_functions; j++)
					free(libraries[i][j].args);
				free(libraries[i]);
			}
		}
		free(libraries);
		libraries = NULL;
	}
	while (replacements) {
		struct hll_replacement *replacement = replacements;
		replacements = replacement->next;
		*replacement->entry = replacement->original;
		free(replacement);
	}
	libraries_initialized = false;
	libraries_init_count = 0;
	current_hll_libno = -1;
	current_hll_fno = -1;
	last_hll_libno = -1;
	last_hll_fno = -1;
}
#endif

void link_libraries_for_audit(void)
{
	library_run_all("_PreLink");
	link_libraries();
}

void init_libraries(void)
{
	library_run_all("_PreLink");
	link_libraries();
	libraries_init_count = 0;
	libraries_initialized = true;
	for (int i = 0; i < ain->nr_libraries; i++) {
		if (v12_builtin_library(ain->libraries[i].name))
			continue;
		struct static_library *library = find_static_library(ain->libraries[i].name);
		if (library) {
			libraries_init_count = i + 1;
			library_run(library, "_ModuleInit");
		}
	}
}

void exit_libraries(void)
{
	if (libraries_initialized && ain) {
		int limit = libraries_init_count > 0 ? libraries_init_count : ain->nr_libraries;
		if (limit > ain->nr_libraries)
			limit = ain->nr_libraries;
		for (int i = 0; i < limit; i++) {
			if (v12_builtin_library(ain->libraries[i].name))
				continue;
			struct static_library *library = find_static_library(ain->libraries[i].name);
			if (library)
				library_run(library, "_ModuleFini");
		}
	}
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	libraries_initialized = false;
	libraries_init_count = 0;
#endif
}

void static_library_replace(struct static_library *lib, const char *name, void *fun)
{
	for (int i = 0; lib->functions[i].name; i++) {
		if (!strcmp(lib->functions[i].name, name)) {
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
			struct hll_replacement *replacement = xmalloc(sizeof(*replacement));
			*replacement = (struct hll_replacement){ &lib->functions[i], lib->functions[i], replacements };
			replacements = replacement;
#endif
			lib->functions[i].fun = fun;
			lib->functions[i].resolve = NULL;
			return;
		}
	}
	ERROR("No library function '%s.%s'", lib->name, name);
}
