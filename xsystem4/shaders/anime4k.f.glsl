// MIT License
// Copyright (c) 2019-2021 bloc97
// All rights reserved.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

// Anime4K v3.2 Upscale DoG x2 with configurable strength, deblur, edge threshold,
// softness, anti-ringing, vibrance and gamma, adapted to the game's output size.
// https://github.com/bloc97/Anime4K/blob/4029bf701ecaa15f163cdc49cffe5501c1acf410/glsl/Upscale/Anime4K_Upscale_DoG_x2.glsl

uniform sampler2D tex;
in vec2 tex_coord;
out vec4 frag_color;

float luma(vec3 color)
{
    return dot(color, vec3(0.299, 0.587, 0.114));
}

#if defined(ANIME4K_HORIZONTAL) || defined(ANIME4K_VERTICAL)
vec3 sample_at(ivec2 pixel, ivec2 size)
{
    return texelFetch(tex, clamp(pixel, ivec2(0), size - 1), 0).rgb;
}

float gaussian(float a, float b, float c, float d, float e)
{
    return (a + e) * 0.06136 + (b + d) * 0.24477 + c * 0.38774;
}

void main()
{
    // The intermediate buffers share the source's texel coordinates.
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    ivec2 size = textureSize(tex, 0);
#ifdef ANIME4K_HORIZONTAL
    ivec2 axis = ivec2(1, 0);
    float a = luma(sample_at(pixel - 2 * axis, size));
    float b = luma(sample_at(pixel - axis, size));
    float c = luma(sample_at(pixel, size));
    float d = luma(sample_at(pixel + axis, size));
    float e = luma(sample_at(pixel + 2 * axis, size));
    frag_color = vec4(gaussian(a, b, c, d, e), min(min(b, c), d), max(max(b, c), d), 1.0);
#else
    ivec2 axis = ivec2(0, 1);
    vec3 a = sample_at(pixel - 2 * axis, size);
    vec3 b = sample_at(pixel - axis, size);
    vec3 c = sample_at(pixel, size);
    vec3 d = sample_at(pixel + axis, size);
    vec3 e = sample_at(pixel + 2 * axis, size);
    frag_color = vec4(gaussian(a.x, b.x, c.x, d.x, e.x), min(min(b.y, c.y), d.y), max(max(b.z, c.z), d.z), 1.0);
#endif
}
#else
uniform sampler2D gauss;
uniform float u_strength;
uniform float u_deblur;
uniform float u_edge_threshold;
uniform float u_softness;
uniform float u_anti_ring;
uniform float u_vibrance;
uniform float u_gamma;

vec3 apply_tone(vec3 rgb)
{
    vec3 c = clamp(rgb, 0.0, 1.0);
    if (abs(u_vibrance) > 0.001) {
        float y = luma(c);
        float mx = max(c.r, max(c.g, c.b));
        float mn = min(c.r, min(c.g, c.b));
        float sat = mx - mn;
        float amt = u_vibrance * (1.0 - sat * (u_vibrance > 0.0 ? 0.65 : 0.25));
        c = clamp(mix(vec3(y), c, 1.0 + amt), 0.0, 1.0);
    }
    if (abs(u_gamma - 1.0) > 0.001) {
        c = pow(max(c, vec3(0.00001)), vec3(1.0 / max(u_gamma, 0.1)));
    }
    return clamp(c, 0.0, 1.0);
}

void main()
{
    vec4 color = texture(tex, tex_coord);
    vec3 stats = texture(gauss, tex_coord).rgb;
    float y = luma(color.rgb);
    float span = max(stats.z - stats.y, 0.0001);
    float thr = u_edge_threshold * 0.20;
    float detail_gate = thr > 0.001 ? smoothstep(thr * 0.35, thr + 0.04, span) : 1.0;
    float enhanced = y + u_strength * detail_gate * (y - stats.x);
    if (u_deblur > 0.001) {
        float mid = 0.5 * (stats.y + stats.z);
        float edge_weight = smoothstep(max(0.03, thr), max(0.16, thr + 0.12), span);
        float target = enhanced < mid ? stats.y : stats.z;
        enhanced = mix(enhanced, target, u_deblur * 0.45 * edge_weight);
    }
    float final_y = u_anti_ring > 0.5
        ? clamp(enhanced, stats.y, stats.z)
        : clamp(enhanced, 0.0, 1.0);
    float detail = final_y - y;
    vec3 out_rgb = clamp(color.rgb + detail, 0.0, 1.0);
    if (u_softness > 0.001) {
        out_rgb = mix(out_rgb, color.rgb, clamp(u_softness * 0.65, 0.0, 0.85));
    }
    frag_color = vec4(apply_tone(out_rgb), color.a);
}
#endif
