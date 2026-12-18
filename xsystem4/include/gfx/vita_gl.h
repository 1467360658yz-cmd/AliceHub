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

#ifndef SYSTEM4_GFX_VITA_GL_H
#define SYSTEM4_GFX_VITA_GL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __vita__
#include <vitaGL.h>

/* GLES3 / GL3 enums absent from vitaGL.h */
#ifndef GL_TEXTURE_BASE_LEVEL
#define GL_TEXTURE_BASE_LEVEL 0x813C
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif
#ifndef GL_TEXTURE_WRAP_R
#define GL_TEXTURE_WRAP_R 0x8072
#endif
#ifndef GL_RGBA32F
#define GL_RGBA32F GL_RGBA
#endif
#ifndef GL_CONSTANT_COLOR
#define GL_CONSTANT_COLOR 0x8001
#endif
#ifndef GL_CONSTANT_ALPHA
#define GL_CONSTANT_ALPHA 0x8003
#endif
#ifndef GL_ONE_MINUS_CONSTANT_ALPHA
#define GL_ONE_MINUS_CONSTANT_ALPHA 0x8004
#endif
#ifndef GL_COLOR
#define GL_COLOR 0x1800
#endif

/* Lightweight compatibility shims for functions absent from libvitaGL.a */
static inline void vita_glDetachShader(GLuint program, GLuint shader)
{
	(void)program;
	(void)shader;
}
#define glDetachShader vita_glDetachShader

static inline void vita_glInvalidateFramebuffer(GLenum target, GLsizei numAttachments, const GLenum *attachments)
{
	(void)target;
	(void)numAttachments;
	(void)attachments;
}
#define glInvalidateFramebuffer vita_glInvalidateFramebuffer

static inline GLboolean vita_glIsVertexArray(GLuint array)
{
	return array != 0 ? GL_TRUE : GL_FALSE;
}
#define glIsVertexArray vita_glIsVertexArray

static inline void vita_glDrawBuffers(GLsizei n, const GLenum *bufs)
{
	(void)n;
	(void)bufs;
}
#define glDrawBuffers vita_glDrawBuffers

static inline void vita_glClearBufferuiv(GLenum buffer, GLint drawbuffer, const GLuint *value)
{
	(void)buffer;
	(void)drawbuffer;
	(void)value;
}
#define glClearBufferuiv vita_glClearBufferuiv

static inline void vita_glBlendColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
	(void)r;
	(void)g;
	(void)b;
	(void)a;
}
#define glBlendColor vita_glBlendColor

/* Texture parameter shadow table: vitaGL has no glGetTexParameteriv and does not
 * accept GL_TEXTURE_BASE_LEVEL / GL_TEXTURE_MAX_LEVEL / GL_TEXTURE_WRAP_R. */
void vita_glActiveTexture(GLenum texture);
void vita_glBindTexture(GLenum target, GLuint texture);
void vita_glTexParameteri(GLenum target, GLenum pname, GLint param);
void vita_glGetTexParameteriv(GLenum target, GLenum pname, GLint *params);
void vita_glDeleteTextures(GLsizei n, const GLuint *textures);

#ifndef VITA_GL_NO_WRAPPERS
#define glActiveTexture vita_glActiveTexture
#define glBindTexture vita_glBindTexture
#define glTexParameteri vita_glTexParameteri
#define glGetTexParameteriv vita_glGetTexParameteriv
#define glDeleteTextures vita_glDeleteTextures
#endif

/* Ensure libshacccg.suprx runtime shader compiler exists before initializing vitaGL. */
bool vita_has_runtime_shader_compiler(void);
void vita_configure_vgl_before_context(void);

#endif /* __vita__ */

/* Pure-C GLSL ES 3.00 -> vitaGL GLSL ES 1.00 translator.
 * shader_type: 0x8B31 (GL_VERTEX_SHADER) or 0x8B30 (GL_FRAGMENT_SHADER).
 * Returns heap-allocated NUL-terminated string (free with free()), or NULL on OOM. */
char *vita_glsl_translate(const char *label, unsigned shader_type,
		const char *defines, const char *body);

#endif /* SYSTEM4_GFX_VITA_GL_H */
