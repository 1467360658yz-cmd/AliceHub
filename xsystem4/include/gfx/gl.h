/* Copyright (C) 2021 kichikuou <KichikuouChrome@gmail.com>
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

#ifndef SYSTEM4_GFX_GL_H
#define SYSTEM4_GFX_GL_H

#ifdef __vita__
#include "gfx/vita_gl.h"
/* vitaGL's glGetUniformLocation() returns -((int32_t)uniform_ptr) for active
 * uniforms (negative when heap addr < 0x80000000) and -1 when not found. */
#define GFX_UNIFORM_VALID(loc) ((loc) != -1 && (loc) != 0)
#else
#ifdef USE_GLES
#ifdef ALICEHUB_IOS
#include <OpenGLES/ES3/gl.h>
#else
#include <GLES3/gl3.h>
#endif
#else
#ifdef ALICEHUB_MACOS
#include <OpenGL/gl3.h>
#else
#include <GL/glew.h>
#endif
#endif
#define GFX_UNIFORM_VALID(loc) ((loc) >= 0)
#endif

#endif /* SYSTEM4_GFX_GL_H */
