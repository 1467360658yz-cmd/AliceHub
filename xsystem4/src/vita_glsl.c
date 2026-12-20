/* Copyright (C) 2026 AliceHub Contributors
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

#define VITA_GL_NO_WRAPPERS
#include "gfx/vita_gl.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __vita__
#include <psp2/io/stat.h>
#endif

#define VITA_GL_VERTEX_SHADER   0x8B31u
#define VITA_GL_FRAGMENT_SHADER 0x8B30u

/* =========================================================================
 * Dynamic string builder for shader translation
 * ========================================================================= */

typedef struct {
	char *data;
	size_t len;
	size_t cap;
	bool oom;
} StrBuf;

static bool sb_reserve(StrBuf *sb, size_t extra)
{
	if (sb->oom)
		return false;
	if (extra > (size_t)-1 - sb->len - 1) {
		sb->oom = true;
		return false;
	}
	size_t need = sb->len + extra + 1;
	if (need <= sb->cap)
		return true;
	size_t ncap = sb->cap ? sb->cap : 1024;
	while (ncap < need)
		ncap *= 2;
	char *p = realloc(sb->data, ncap);
	if (!p) {
		sb->oom = true;
		return false;
	}
	sb->data = p;
	sb->cap = ncap;
	return true;
}

static void sb_append_n(StrBuf *sb, const char *s, size_t n)
{
	if (!n || !sb_reserve(sb, n))
		return;
	memcpy(sb->data + sb->len, s, n);
	sb->len += n;
	sb->data[sb->len] = '\0';
}

static void sb_append(StrBuf *sb, const char *s)
{
	if (s && *s)
		sb_append_n(sb, s, strlen(s));
}

static void sb_append_ch(StrBuf *sb, char c)
{
	if (!sb_reserve(sb, 1))
		return;
	sb->data[sb->len++] = c;
	sb->data[sb->len] = '\0';
}

/* =========================================================================
 * Balanced-argument call rewriter helpers
 * ========================================================================= */

static bool is_ident_char(unsigned char c)
{
	return isalnum(c) || c == '_';
}

/* Parse `func(arg0, arg1, ...)` starting at `p` pointing at the '(' after `func`.
 * On success, fills up to max_args slices (trimmed) and returns pointer past ')'. */
static const char *parse_call_args(const char *lparen, const char **arg_start,
		size_t *arg_len, int max_args, int *out_argc)
{
	if (*lparen != '(')
		return NULL;
	const char *p = lparen + 1;
	int depth = 1;
	int argc = 0;
	const char *cur = p;

	while (*p && depth > 0) {
		char c = *p;
		if (c == '(' || c == '[' || c == '{') {
			depth++;
		} else if (c == ')' || c == ']' || c == '}') {
			depth--;
			if (depth == 0)
				break;
		} else if (c == ',' && depth == 1) {
			if (argc >= max_args)
				return NULL;
			const char *s = cur;
			const char *e = p;
			while (s < e && isspace((unsigned char)*s)) s++;
			while (e > s && isspace((unsigned char)e[-1])) e--;
			arg_start[argc] = s;
			arg_len[argc] = (size_t)(e - s);
			argc++;
			cur = p + 1;
		}
		p++;
	}
	if (depth != 0 || *p != ')')
		return NULL;

	const char *s = cur;
	const char *e = p;
	while (s < e && isspace((unsigned char)*s)) s++;
	while (e > s && isspace((unsigned char)e[-1])) e--;
	if (e > s || argc > 0) {
		if (argc >= max_args)
			return NULL;
		arg_start[argc] = s;
		arg_len[argc] = (size_t)(e - s);
		argc++;
	}
	*out_argc = argc;
	return p + 1;
}

static bool slice_eq(const char *s, size_t n, const char *lit)
{
	return strlen(lit) == n && memcmp(s, lit, n) == 0;
}

static bool slice_has_ident(const char *start, const char *end, const char *ident)
{
	size_t len = strlen(ident);
	if (end <= start || (size_t)(end - start) < len)
		return false;
	for (const char *p = start; p + len <= end; p++) {
		if (memcmp(p, ident, len) == 0 &&
		    (p == start || !is_ident_char((unsigned char)p[-1])) &&
		    (p + len == end || !is_ident_char((unsigned char)p[len])))
			return true;
	}
	return false;
}

/* Rewrite textureSize(sampler, lod) and texelFetch(sampler, coord, lod) calls,
 * plus `int idx = vertex_bone_index[i];` and `reign_shadow` uvec4 packing. */
static char *rewrite_es3_expressions(const char *src, bool *need_tex_size,
		bool *need_dst_size, bool *need_transpose)
{
	StrBuf out = {0};
	const char *p = src;
	bool in_block_comment = false;
	bool in_line_comment = false;

	while (*p) {
		if (in_line_comment) {
			if (*p == '\n')
				in_line_comment = false;
			sb_append_ch(&out, *p++);
			continue;
		}
		if (in_block_comment) {
			if (p[0] == '*' && p[1] == '/') {
				sb_append_n(&out, p, 2);
				p += 2;
				in_block_comment = false;
			} else {
				sb_append_ch(&out, *p++);
			}
			continue;
		}
		if (p[0] == '/' && p[1] == '/') {
			in_line_comment = true;
			sb_append_n(&out, p, 2);
			p += 2;
			continue;
		}
		if (p[0] == '/' && p[1] == '*') {
			in_block_comment = true;
			sb_append_n(&out, p, 2);
			p += 2;
			continue;
		}

		/* reign_shadow.f.glsl: pack 16-bit depth into RGBA8 RG channels */
		static const char shadow_uvec[] =
			"frag_color = uvec4(uint(clamp(gl_FragCoord.z, 0.0, 1.0) * 65535.0), 0u, 0u, 1u);";
		if (strncmp(p, shadow_uvec, sizeof(shadow_uvec) - 1) == 0) {
			sb_append(&out,
				"float vita_z16 = floor(clamp(gl_FragCoord.z, 0.0, 1.0) * 65535.0 + 0.5);\n"
				"\tfloat vita_hi = floor(vita_z16 / 256.0);\n"
				"\tfloat vita_lo = vita_z16 - vita_hi * 256.0;\n"
				"\tgl_FragColor = vec4(vita_hi / 255.0, vita_lo / 255.0, 0.0, 1.0);");
			p += sizeof(shadow_uvec) - 1;
			continue;
		}

		/* reign*.v.glsl: float bone attribute -> int index */
		static const char bone_idx_stmt[] = "int idx = vertex_bone_index[i];";
		if (strncmp(p, bone_idx_stmt, sizeof(bone_idx_stmt) - 1) == 0) {
			sb_append(&out, "int idx = int(floor(vertex_bone_index[i] + 0.5));");
			p += sizeof(bone_idx_stmt) - 1;
			continue;
		}

		bool at_ident_start = (p == src || !is_ident_char((unsigned char)p[-1]));
		if (at_ident_start && strncmp(p, "transpose", 9) == 0 && !is_ident_char((unsigned char)p[9])) {
			const char *q = p + 9;
			while (*q == ' ' || *q == '\t') q++;
			if (*q == '(')
				*need_transpose = true;
		}

		if (at_ident_start && strncmp(p, "textureSize", 11) == 0 && !is_ident_char((unsigned char)p[11])) {
			const char *q = p + 11;
			while (*q == ' ' || *q == '\t') q++;
			const char *as[4];
			size_t al[4];
			int argc = 0;
			const char *end = parse_call_args(q, as, al, 4, &argc);
			if (end && argc == 2) {
				if (slice_eq(as[0], al[0], "shadow_texture")) {
					sb_append(&out, "ivec2(512, 512)");
				} else if (slice_eq(as[0], al[0], "dst_tex")) {
					*need_dst_size = true;
					sb_append(&out, "ivec2(vita_dst_size)");
				} else {
					*need_tex_size = true;
					sb_append(&out, "ivec2(vita_tex_size)");
				}
				p = end;
				continue;
			}
		}

		if (at_ident_start && strncmp(p, "texelFetch", 10) == 0 && !is_ident_char((unsigned char)p[10])) {
			const char *q = p + 10;
			while (*q == ' ' || *q == '\t') q++;
			const char *as[4];
			size_t al[4];
			int argc = 0;
			const char *end = parse_call_args(q, as, al, 4, &argc);
			if (end && argc == 3) {
				if (slice_eq(as[0], al[0], "bone_texture")) {
					/* MAX_BONES = 308 -> 308 * 3 = 924 texels wide, 1 texel high */
					sb_append(&out, "texture2DLod(bone_texture, (vec2(");
					sb_append_n(&out, as[1], al[1]);
					sb_append(&out, ") + vec2(0.5)) / vec2(924.0, 1.0), 0.0)");
				} else if (slice_eq(as[0], al[0], "dst_tex")) {
					*need_dst_size = true;
					sb_append(&out, "texture2D(dst_tex, (vec2(");
					sb_append_n(&out, as[1], al[1]);
					sb_append(&out, ") + vec2(0.5)) / vita_dst_size)");
				} else {
					*need_tex_size = true;
					sb_append(&out, "texture2D(");
					sb_append_n(&out, as[0], al[0]);
					sb_append(&out, ", (vec2(");
					sb_append_n(&out, as[1], al[1]);
					sb_append(&out, ") + vec2(0.5)) / vita_tex_size)");
				}
				p = end;
				continue;
			}
		}

		sb_append_ch(&out, *p++);
	}

	if (out.oom) {
		free(out.data);
		return NULL;
	}
	return out.data ? out.data : calloc(1, 1);
}

/* Strip #version / precision lines and rewrite top-level ES 3.00 qualifiers to ES 1.00. */
static char *rewrite_es3_declarations(const char *src, bool is_vertex, bool *has_frag_color_out)
{
	StrBuf out = {0};
	const char *p = src;
	int brace_depth = 0;
	int paren_depth = 0;
	bool in_block_comment = false;

	while (*p) {
		const char *line = p;
		const char *nl = strchr(p, '\n');
		size_t line_len = nl ? (size_t)(nl - p + 1) : strlen(p);
		p += line_len;

		/* Skip leading horizontal whitespace on the line */
		const char *t = line;
		const char *line_end = line + line_len;
		while (t < line_end && (*t == ' ' || *t == '\t'))
			t++;

		if (!in_block_comment && brace_depth == 0 && paren_depth == 0) {
			/* Strip #version lines */
			if ((size_t)(line_end - t) >= 8 && strncmp(t, "#version", 8) == 0 &&
					(t + 8 == line_end || isspace((unsigned char)t[8]))) {
				continue;
			}
			/* Strip precision qualifiers (vitaGL defines lowp/mediump/highp to empty) */
			if ((size_t)(line_end - t) >= 10 && strncmp(t, "precision ", 10) == 0) {
				continue;
			}

			/* Handle `flat in` / `flat out` / `in` / `out` at top level */
			const char *q = t;
			bool stripped_flat = false;
			if ((size_t)(line_end - q) >= 5 && strncmp(q, "flat ", 5) == 0) {
				q += 5;
				while (q < line_end && (*q == ' ' || *q == '\t'))
					q++;
				stripped_flat = true;
			}

			bool is_in = ((size_t)(line_end - q) >= 3 && strncmp(q, "in ", 3) == 0);
			bool is_out = ((size_t)(line_end - q) >= 4 && strncmp(q, "out ", 4) == 0);

			if (is_in || is_out) {
				/* Keep indentation */
				sb_append_n(&out, line, (size_t)(t - line));
				if (is_vertex) {
					if (is_in) {
						const char *rest = q + 3;
						while (rest < line_end && (*rest == ' ' || *rest == '\t'))
							rest++;
						if ((size_t)(line_end - rest) >= 23 &&
								strncmp(rest, "ivec4 vertex_bone_index", 23) == 0 &&
								(rest + 23 == line_end || !is_ident_char((unsigned char)rest[23]))) {
							sb_append(&out, "attribute vec4 ");
							sb_append_n(&out, rest + 6, (size_t)(line_end - (rest + 6)));
						} else {
							sb_append(&out, "attribute ");
							sb_append_n(&out, rest, (size_t)(line_end - rest));
						}
					} else {
						sb_append(&out, "varying ");
						sb_append_n(&out, q + 4, (size_t)(line_end - (q + 4)));
					}
				} else {
					if (is_in) {
						sb_append(&out, "varying ");
						sb_append_n(&out, q + 3, (size_t)(line_end - (q + 3)));
					} else {
						const char *rest = q + 4;
						while (rest < line_end && (*rest == ' ' || *rest == '\t'))
							rest++;
						const char *code_end = line_end;
						for (const char *c = rest; c + 1 < line_end; c++) {
							if (c[0] == '/' && c[1] == '/') {
								code_end = c;
								break;
							}
						}
						bool is_vec4 = ((size_t)(code_end - rest) >= 5 && strncmp(rest, "vec4 ", 5) == 0);
						bool is_uvec4 = ((size_t)(code_end - rest) >= 6 && strncmp(rest, "uvec4 ", 6) == 0);
						if ((is_vec4 || is_uvec4) && slice_has_ident(rest, code_end, "frag_color")) {
							*has_frag_color_out = true;
							sb_append(&out, "/* frag_color mapped to gl_FragColor */\n");
						} else {
							sb_append(&out, "varying ");
							sb_append_n(&out, rest, (size_t)(line_end - rest));
						}
					}
				}
				/* Still track braces/parens on this line (normally 0) */
				goto track_depth;
			}
			(void)stripped_flat;
		}

		sb_append_n(&out, line, line_len);

track_depth:
		for (const char *c = line; c < line_end; c++) {
			if (in_block_comment) {
				if (c + 1 < line_end && c[0] == '*' && c[1] == '/') {
					in_block_comment = false;
					c++;
				}
				continue;
			}
			if (c + 1 < line_end && c[0] == '/' && c[1] == '/')
				break;
			if (c + 1 < line_end && c[0] == '/' && c[1] == '*') {
				in_block_comment = true;
				c++;
				continue;
			}
			if (*c == '{') brace_depth++;
			else if (*c == '}' && brace_depth > 0) brace_depth--;
			else if (*c == '(') paren_depth++;
			else if (*c == ')' && paren_depth > 0) paren_depth--;
		}
	}

	if (out.oom) {
		free(out.data);
		return NULL;
	}
	return out.data ? out.data : calloc(1, 1);
}

char *vita_glsl_translate(const char *label, unsigned shader_type,
		const char *defines, const char *body)
{
	(void)label;
	if (!body)
		return NULL;

	bool is_vertex = (shader_type == VITA_GL_VERTEX_SHADER);
	bool need_tex_size = false;
	bool need_dst_size = false;
	bool need_transpose = false;
	bool has_frag_color_out = false;

	char *pass1 = rewrite_es3_expressions(body, &need_tex_size, &need_dst_size, &need_transpose);
	if (!pass1)
		return NULL;
	char *pass2 = rewrite_es3_declarations(pass1, is_vertex, &has_frag_color_out);
	free(pass1);
	if (!pass2)
		return NULL;

	StrBuf final = {0};
	/* Guard against vitaGL's built-in `#define s x` / `#define t y` Cg swizzle macros
	 * clobbering shader local variables named s/t/st/ts/ss/tt. */
	sb_append(&final,
		"#undef s\n"
		"#undef t\n"
		"#undef st\n"
		"#undef ts\n"
		"#undef ss\n"
		"#undef tt\n"
		"#define ALICEHUB_VITA 1\n"
		"#define texture(smp, uv) texture2D((smp), (uv))\n"
		"#define mat3x4 float3x4\n"
		"#define mat4x3 float4x3\n");
	if (!is_vertex && has_frag_color_out)
		sb_append(&final, "#define frag_color gl_FragColor\n");
	if (need_transpose) {
		sb_append(&final,
			"mat3 vita_transpose_mat3(mat3 m) {\n"
			"\treturn mat3(\n"
			"\t\tm[0][0], m[1][0], m[2][0],\n"
			"\t\tm[0][1], m[1][1], m[2][1],\n"
			"\t\tm[0][2], m[1][2], m[2][2]);\n"
			"}\n"
			"#define transpose(m) vita_transpose_mat3(m)\n");
	}
	if (need_tex_size)
		sb_append(&final, "uniform vec2 vita_tex_size;\n");
	if (need_dst_size)
		sb_append(&final, "uniform vec2 vita_dst_size;\n");
	if (defines && *defines) {
		sb_append(&final, defines);
		if (defines[strlen(defines) - 1] != '\n')
			sb_append_ch(&final, '\n');
	}
	sb_append(&final, pass2);
	free(pass2);

	if (final.oom) {
		free(final.data);
		return NULL;
	}
	return final.data;
}

/* =========================================================================
 * vitaGL texture parameter shadow cache & runtime initialization (PS Vita)
 * ========================================================================= */
#ifdef __vita__

enum { VITA_TEX_CACHE_SLOTS = 2048, VITA_MAX_TEX_UNITS = 8 };

typedef struct {
	GLuint id;
	GLint min_filter;
	GLint mag_filter;
	GLint wrap_s;
	GLint wrap_t;
} VitaTexParams;

static VitaTexParams vita_tex_cache[VITA_TEX_CACHE_SLOTS];
static GLuint vita_bound_tex_2d[VITA_MAX_TEX_UNITS];
static unsigned vita_active_tex_unit = 0;

static VitaTexParams *vita_tex_slot(GLuint id, bool create)
{
	if (!id)
		return NULL;
	size_t idx = (size_t)id % VITA_TEX_CACHE_SLOTS;
	VitaTexParams *first_free = NULL;
	for (size_t probe = 0; probe < 16; probe++) {
		size_t slot = (idx + probe) % VITA_TEX_CACHE_SLOTS;
		if (vita_tex_cache[slot].id == id)
			return &vita_tex_cache[slot];
		if (!first_free && vita_tex_cache[slot].id == 0)
			first_free = &vita_tex_cache[slot];
	}
	if (!create)
		return NULL;
	/* Insert into first free slot in probe window, or overwrite primary slot on heavy collision. */
	VitaTexParams *dst = first_free ? first_free : &vita_tex_cache[idx];
	dst->id = id;
	dst->min_filter = GL_LINEAR;
	dst->mag_filter = GL_LINEAR;
	dst->wrap_s = GL_CLAMP_TO_EDGE;
	dst->wrap_t = GL_CLAMP_TO_EDGE;
	return dst;
}

void vita_glActiveTexture(GLenum texture)
{
	if (texture >= GL_TEXTURE0)
		vita_active_tex_unit = (unsigned)(texture - GL_TEXTURE0);
	else
		vita_active_tex_unit = VITA_MAX_TEX_UNITS;
	glActiveTexture(texture);
}

void vita_glBindTexture(GLenum target, GLuint texture)
{
	if (target == GL_TEXTURE_2D && vita_active_tex_unit < VITA_MAX_TEX_UNITS)
		vita_bound_tex_2d[vita_active_tex_unit] = texture;
	glBindTexture(target, texture);
}

void vita_glTexParameteri(GLenum target, GLenum pname, GLint param)
{
	if (pname == GL_TEXTURE_BASE_LEVEL ||
	    pname == GL_TEXTURE_MAX_LEVEL ||
	    pname == GL_TEXTURE_WRAP_R) {
		return;
	}
	GLuint bound = (vita_active_tex_unit < VITA_MAX_TEX_UNITS)
		? vita_bound_tex_2d[vita_active_tex_unit] : 0;
	if (target == GL_TEXTURE_2D && bound != 0) {
		VitaTexParams *tp = vita_tex_slot(bound, true);
		if (tp) {
			switch (pname) {
			case GL_TEXTURE_MIN_FILTER: tp->min_filter = param; break;
			case GL_TEXTURE_MAG_FILTER: tp->mag_filter = param; break;
			case GL_TEXTURE_WRAP_S:     tp->wrap_s = param; break;
			case GL_TEXTURE_WRAP_T:     tp->wrap_t = param; break;
			default: break;
			}
		}
	}
	glTexParameteri(target, pname, param);
}

void vita_glGetTexParameteriv(GLenum target, GLenum pname, GLint *params)
{
	if (!params)
		return;
	GLuint bound = (vita_active_tex_unit < VITA_MAX_TEX_UNITS)
		? vita_bound_tex_2d[vita_active_tex_unit] : 0;
	VitaTexParams *tp = (target == GL_TEXTURE_2D) ? vita_tex_slot(bound, false) : NULL;
	switch (pname) {
	case GL_TEXTURE_MIN_FILTER:
		*params = tp ? tp->min_filter : GL_LINEAR;
		break;
	case GL_TEXTURE_MAG_FILTER:
		*params = tp ? tp->mag_filter : GL_LINEAR;
		break;
	case GL_TEXTURE_WRAP_S:
		*params = tp ? tp->wrap_s : GL_CLAMP_TO_EDGE;
		break;
	case GL_TEXTURE_WRAP_T:
		*params = tp ? tp->wrap_t : GL_CLAMP_TO_EDGE;
		break;
	default:
		*params = 0;
		break;
	}
}

void vita_glDeleteTextures(GLsizei n, const GLuint *textures)
{
	if (textures && n > 0) {
		for (GLsizei i = 0; i < n; i++) {
			for (unsigned u = 0; u < VITA_MAX_TEX_UNITS; u++) {
				if (vita_bound_tex_2d[u] == textures[i])
					vita_bound_tex_2d[u] = 0;
			}
			VitaTexParams *tp = vita_tex_slot(textures[i], false);
			if (tp)
				tp->id = 0;
		}
	}
	glDeleteTextures(n, textures);
}

bool vita_has_runtime_shader_compiler(void)
{
	SceIoStat st;
	return sceIoGetstat("ur0:/data/libshacccg.suprx", &st) >= 0 ||
	       sceIoGetstat("ux0:/data/libshacccg.suprx", &st) >= 0;
}

static bool vita_shader_cache_disabled_by_env(void)
{
	const char *val = getenv("ALICEHUB_SHADER_CACHE");
	if (!val || !*val)
		return false;
	char low[16];
	size_t n = 0;
	while (val[n] && n + 1 < sizeof(low)) {
		low[n] = (char)tolower((unsigned char)val[n]);
		n++;
	}
	low[n] = '\0';
	return !strcmp(low, "0") || !strcmp(low, "off") || !strcmp(low, "false");
}

void vita_configure_vgl_before_context(void)
{
	bool shader_cache_disabled = vita_shader_cache_disabled_by_env();
	sceIoMkdir("ux0:data", 0777);
	sceIoMkdir("ux0:data/AliceHub", 0777);
	if (!shader_cache_disabled)
		sceIoMkdir("ux0:data/shader_cache", 0777);
	vglUseCachedMem(GL_TRUE);
	vglSetSemanticBindingMode(VGL_MODE_POSTPONED);
	if (!shader_cache_disabled)
		vglSetShaderCachePath("ux0:data/shader_cache");
}

#endif /* __vita__ */
