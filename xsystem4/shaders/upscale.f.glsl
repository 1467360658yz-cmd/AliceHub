uniform sampler2D tex;
in vec2 tex_coord;
out vec4 frag_color;

uniform float u_strength;
uniform float u_edge_threshold;
uniform float u_softness;
uniform float u_anti_ring;
uniform float u_vibrance;
uniform float u_gamma;

float luma3(vec3 c)
{
    return dot(c, vec3(0.299, 0.587, 0.114));
}

vec3 apply_tone(vec3 rgb)
{
    vec3 c = clamp(rgb, 0.0, 1.0);
    if (abs(u_vibrance) > 0.001) {
        float y = luma3(c);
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

#ifdef LANCZOS
// Lanczos with radius 2. Compute the separable weights before sampling the 4x4 neighborhood.
// Uses exact trig identities with s = sin(pi/2 * f), c = cos(pi/2 * f) so each axis needs
// only 1 sin + 1 cos (4 trig ops per pixel instead of 16 sin() calls).
vec4 weights(float f)
{
    if (f < 1e-6)
        return vec4(0.0, 1.0, 0.0, 0.0);
    if (f > 1.0 - 1e-6)
        return vec4(0.0, 0.0, 1.0, 0.0);
    const float half_pi = 1.5707963267948966;
    float a = half_pi * f;
    float sa = sin(a);
    float c = cos(a);
    vec4 x = vec4(f + 1.0, f, f - 1.0, f - 2.0);
    vec4 w = vec4(-c, sa, c, -sa) / (x * x);
    return w / dot(w, vec4(1.0));
}
#elif defined(CATMULL_ROM)
vec4 catmull_weights(float f)
{
    float f2 = f * f;
    float f3 = f2 * f;
    return vec4(
        -0.5 * f + f2 - 0.5 * f3,
        1.0 - 2.5 * f2 + 1.5 * f3,
        0.5 * f + 2.0 * f2 - 1.5 * f3,
        -0.5 * f2 + 0.5 * f3
    );
}
#elif defined(FSR)
vec3 fetch_clamped(ivec2 p, ivec2 size)
{
    return texelFetch(tex, clamp(p, ivec2(0), size - 1), 0).rgb;
}

void easu_dir_set(inout vec2 dir, inout float len, vec2 pp, bool biS, bool biT, bool biU, bool biV,
                  float lA, float lB, float lC, float lD, float lE)
{
    float w = 0.0;
    if (biS) w = (1.0 - pp.x) * (1.0 - pp.y);
    if (biT) w = pp.x * (1.0 - pp.y);
    if (biU) w = (1.0 - pp.x) * pp.y;
    if (biV) w = pp.x * pp.y;

    float dc = lD - lC;
    float cb = lC - lB;
    float lenX = max(abs(dc), abs(cb));
    lenX = lenX > 0.0001 ? 1.0 / lenX : 0.0;
    float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = clamp(abs(dirX) * lenX, 0.0, 1.0);
    lenX *= lenX;
    len += lenX * w;

    float ec = lE - lC;
    float ca = lC - lA;
    float lenY = max(abs(ec), abs(ca));
    lenY = lenY > 0.0001 ? 1.0 / lenY : 0.0;
    float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = clamp(abs(dirY) * lenY, 0.0, 1.0);
    lenY *= lenY;
    len += lenY * w;
}

void easu_tap(inout vec3 aC, inout float aW, vec2 off, vec2 dir, vec2 len, float lob, float clp, vec3 c)
{
    vec2 v;
    v.x = (off.x * dir.x) + (off.y * dir.y);
    v.y = (off.x * (-dir.y)) + (off.y * dir.x);
    v *= len;
    float d2 = min(dot(v, v), clp);
    float wB = 0.4 * d2 - 1.0;
    float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = 1.5625 * wB - 0.5625;
    float w = wB * wA;
    aC += c * w;
    aW += w;
}
#elif defined(XBRZ)
vec3 fetch_clamped(ivec2 p, ivec2 size)
{
    return texelFetch(tex, clamp(p, ivec2(0), size - 1), 0).rgb;
}

float yuv_dist(vec3 a, vec3 b)
{
    vec3 d = abs(a - b);
    float dy = dot(d, vec3(0.299, 0.587, 0.114));
    float du = abs((a.b - a.g) - (b.b - b.g)) * 0.5;
    float dv = abs((a.r - a.g) - (b.r - b.g)) * 0.5;
    return 4.0 * dy + 0.7 * du + 0.6 * dv;
}
#endif

void main()
{
    ivec2 size = textureSize(tex, 0);
#ifdef LANCZOS
    vec2 pos = tex_coord * vec2(size) - 0.5;
    ivec2 origin = ivec2(floor(pos)) - 1;
    vec4 wx = weights(fract(pos.x));
    vec4 wy = weights(fract(pos.y));
    vec4 color = vec4(0.0);
    vec3 min_inner = vec3(1.0);
    vec3 max_inner = vec3(0.0);
    vec3 avg_inner = vec3(0.0);
    for (int y = 0; y < 4; ++y) {
        vec4 row = vec4(0.0);
        for (int x = 0; x < 4; ++x) {
            vec4 sample_col = texelFetch(tex, clamp(origin + ivec2(x, y), ivec2(0), size - 1), 0);
            if ((x == 1 || x == 2) && (y == 1 || y == 2)) {
                min_inner = min(min_inner, sample_col.rgb);
                max_inner = max(max_inner, sample_col.rgb);
                avg_inner += sample_col.rgb * 0.25;
            }
            row += wx[x] * sample_col;
        }
        color += wy[y] * row;
    }
    vec3 rgb = color.rgb;
    if (u_strength > 0.001) {
        rgb += u_strength * 0.45 * (rgb - avg_inner);
    }
    if (u_anti_ring > 0.5) {
        rgb = clamp(rgb, min_inner, max_inner);
    }
    if (u_softness > 0.001) {
        rgb = mix(rgb, texture(tex, tex_coord).rgb, clamp(u_softness * 0.65, 0.0, 0.85));
    }
    frag_color = vec4(apply_tone(rgb), clamp(color.a, 0.0, 1.0));
#elif defined(CATMULL_ROM)
    vec2 pos = tex_coord * vec2(size) - 0.5;
    ivec2 origin = ivec2(floor(pos)) - 1;
    vec4 wx = catmull_weights(fract(pos.x));
    vec4 wy = catmull_weights(fract(pos.y));
    vec4 color = vec4(0.0);
    vec3 min_inner = vec3(1.0);
    vec3 max_inner = vec3(0.0);
    vec3 avg_inner = vec3(0.0);
    for (int y = 0; y < 4; ++y) {
        vec4 row = vec4(0.0);
        for (int x = 0; x < 4; ++x) {
            vec4 sample_col = texelFetch(tex, clamp(origin + ivec2(x, y), ivec2(0), size - 1), 0);
            if ((x == 1 || x == 2) && (y == 1 || y == 2)) {
                min_inner = min(min_inner, sample_col.rgb);
                max_inner = max(max_inner, sample_col.rgb);
                avg_inner += sample_col.rgb * 0.25;
            }
            row += wx[x] * sample_col;
        }
        color += wy[y] * row;
    }
    vec3 rgb = color.rgb;
    if (u_strength > 0.001) {
        rgb += u_strength * 0.40 * (rgb - avg_inner);
    }
    if (u_anti_ring > 0.5) {
        rgb = clamp(rgb, min_inner, max_inner);
    }
    if (u_softness > 0.001) {
        rgb = mix(rgb, texture(tex, tex_coord).rgb, clamp(u_softness * 0.65, 0.0, 0.85));
    }
    frag_color = vec4(apply_tone(rgb), clamp(color.a, 0.0, 1.0));
#elif defined(FSR)
    // AMD FSR 1.0 inspired 12-tap Edge Adaptive Spatial Upsampling (EASU) + RCAS sharpening.
    vec2 pos = tex_coord * vec2(size) - 0.5;
    ivec2 base_i = ivec2(floor(pos));
    vec2 f = fract(pos);

    vec3 b = fetch_clamped(base_i + ivec2(0, -1), size);
    vec3 c = fetch_clamped(base_i + ivec2(1, -1), size);
    vec3 e = fetch_clamped(base_i + ivec2(-1, 0), size);
    vec3 f0 = fetch_clamped(base_i + ivec2(0, 0), size);
    vec3 g = fetch_clamped(base_i + ivec2(1, 0), size);
    vec3 h = fetch_clamped(base_i + ivec2(2, 0), size);
    vec3 i0 = fetch_clamped(base_i + ivec2(-1, 1), size);
    vec3 j = fetch_clamped(base_i + ivec2(0, 1), size);
    vec3 k = fetch_clamped(base_i + ivec2(1, 1), size);
    vec3 l = fetch_clamped(base_i + ivec2(2, 1), size);
    vec3 n = fetch_clamped(base_i + ivec2(0, 2), size);
    vec3 o = fetch_clamped(base_i + ivec2(1, 2), size);

    float bL = luma3(b);  float cL = luma3(c);
    float eL = luma3(e);  float fL = luma3(f0); float gL = luma3(g); float hL = luma3(h);
    float iL = luma3(i0); float jL = luma3(j);  float kL = luma3(k); float lL = luma3(l);
    float nL = luma3(n);  float oL = luma3(o);

    vec2 dir = vec2(0.0);
    float len = 0.0;
    easu_dir_set(dir, len, f, true, false, false, false, bL, eL, fL, gL, jL);
    easu_dir_set(dir, len, f, false, true, false, false, cL, fL, gL, hL, kL);
    easu_dir_set(dir, len, f, false, false, true, false, fL, iL, jL, kL, nL);
    easu_dir_set(dir, len, f, false, false, false, true, gL, jL, kL, lL, oL);

    float dir2 = dot(dir, dir);
    bool zro = dir2 < 0.00003;
    dir = zro ? vec2(1.0, 0.0) : dir * inversesqrt(dir2);
    len = len * 0.5;
    len *= len;

    float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));
    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lob = 0.5 - 0.29 * len;
    float clp = 1.0 / lob;

    vec3 aC = vec3(0.0);
    float aW = 0.0;
    easu_tap(aC, aW, vec2(0.0, -1.0) - f, dir, len2, lob, clp, b);
    easu_tap(aC, aW, vec2(1.0, -1.0) - f, dir, len2, lob, clp, c);
    easu_tap(aC, aW, vec2(-1.0, 0.0) - f, dir, len2, lob, clp, e);
    easu_tap(aC, aW, vec2(0.0, 0.0) - f, dir, len2, lob, clp, f0);
    easu_tap(aC, aW, vec2(1.0, 0.0) - f, dir, len2, lob, clp, g);
    easu_tap(aC, aW, vec2(2.0, 0.0) - f, dir, len2, lob, clp, h);
    easu_tap(aC, aW, vec2(-1.0, 1.0) - f, dir, len2, lob, clp, i0);
    easu_tap(aC, aW, vec2(0.0, 1.0) - f, dir, len2, lob, clp, j);
    easu_tap(aC, aW, vec2(1.0, 1.0) - f, dir, len2, lob, clp, k);
    easu_tap(aC, aW, vec2(2.0, 1.0) - f, dir, len2, lob, clp, l);
    easu_tap(aC, aW, vec2(0.0, 2.0) - f, dir, len2, lob, clp, n);
    easu_tap(aC, aW, vec2(1.0, 2.0) - f, dir, len2, lob, clp, o);

    vec3 rgb = aW > 0.0001 ? aC / aW : texture(tex, tex_coord).rgb;
    vec3 min4 = min(min(f0, g), min(j, k));
    vec3 max4 = max(max(f0, g), max(j, k));
    if (u_anti_ring > 0.5) {
        rgb = clamp(rgb, min4, max4);
    }

    // Integrated RCAS sharpening pass gated by edge threshold.
    if (u_strength > 0.001) {
        vec3 avg4 = 0.25 * (f0 + g + j + k);
        vec3 span3 = max4 - min4;
        float span = max(span3.r, max(span3.g, span3.b));
        float thr = u_edge_threshold * 0.25;
        float gate = thr > 0.001 ? smoothstep(thr * 0.35, thr + 0.04, span) : 1.0;
        vec3 amp = sqrt(clamp(min(min4, 1.0 - max4) / max(max4, vec3(0.0001)), 0.0, 1.0));
        float boost = clamp(u_strength * 0.55, 0.0, 1.2) * gate;
        rgb = rgb + (rgb - avg4) * amp * boost;
        if (u_anti_ring > 0.5) {
            rgb = clamp(rgb, min4, max4);
        }
    }

    float out_alpha = 1.0;
    if (u_softness > 0.001) {
        vec4 base = texture(tex, tex_coord);
        rgb = mix(rgb, base.rgb, clamp(u_softness * 0.65, 0.0, 0.85));
        out_alpha = base.a;
    }
    frag_color = vec4(apply_tone(rgb), out_alpha);
#elif defined(CAS)
    // Contrast Adaptive Sharpening (5-tap cross filter on bilinear base) with edge threshold.
    vec2 inv_size = 1.0 / vec2(size);
    vec4 base = texture(tex, tex_coord);
    vec3 n = texture(tex, tex_coord + vec2(0.0, -inv_size.y)).rgb;
    vec3 south = texture(tex, tex_coord + vec2(0.0,  inv_size.y)).rgb;
    vec3 w = texture(tex, tex_coord + vec2(-inv_size.x, 0.0)).rgb;
    vec3 e = texture(tex, tex_coord + vec2( inv_size.x, 0.0)).rgb;
    vec3 c = base.rgb;

    vec3 mn = min(c, min(min(n, south), min(w, e)));
    vec3 mx = max(c, max(max(n, south), max(w, e)));
    vec3 span3 = mx - mn;
    float span = max(span3.r, max(span3.g, span3.b));
    float thr = u_edge_threshold * 0.25;
    float gate = thr > 0.001 ? smoothstep(thr * 0.35, thr + 0.04, span) : 1.0;

    vec3 amp = clamp(min(mn, 1.0 - mx) / max(mx, vec3(0.0001)), 0.0, 1.0);
    amp = sqrt(amp);

    float peak = mix(0.0, -0.20, clamp(u_strength * 0.5, 0.0, 1.0)) * gate;
    vec3 weight = amp * peak;
    vec3 out_rgb = (c + (n + south + w + e) * weight) / (1.0 + 4.0 * weight);
    if (u_softness > 0.001) {
        out_rgb = mix(out_rgb, c, clamp(u_softness * 0.65, 0.0, 0.85));
    }
    frag_color = vec4(apply_tone(out_rgb), base.a);
#elif defined(XBRZ)
    // Edge-directed diagonal vectorization for pixel art and low-resolution CGs.
    vec2 texel = tex_coord * vec2(size);
    ivec2 p = ivec2(floor(texel));
    vec2 fp = fract(texel);

    // Select active quadrant corner (h = horizontal neighbor, v = vertical neighbor, d = corner).
    vec2 q = fp - 0.5;
    bool right_half = q.x >= 0.0;
    bool bottom_half = q.y >= 0.0;

    vec4 mc4 = texelFetch(tex, clamp(p, ivec2(0), size - 1), 0);
    vec3 mc = mc4.rgb;
    vec3 tc = fetch_clamped(p + ivec2( 0, -1), size);
    vec3 ml = fetch_clamped(p + ivec2(-1,  0), size);
    vec3 mr = fetch_clamped(p + ivec2( 1,  0), size);
    vec3 bc = fetch_clamped(p + ivec2( 0,  1), size);
    ivec2 diag_off = ivec2(right_half ? 1 : -1, bottom_half ? 1 : -1);
    vec3 diag_near = fetch_clamped(p + diag_off, size);

    vec3 h_nb = right_half ? mr : ml;
    vec3 v_nb = bottom_half ? bc : tc;
    vec3 opp_h = right_half ? ml : mr;
    vec3 opp_v = bottom_half ? tc : bc;

    float d_hv = yuv_dist(h_nb, v_nb);
    float d_center_h = yuv_dist(mc, h_nb);
    float d_center_v = yuv_dist(mc, v_nb);
    float d_diag = yuv_dist(mc, diag_near);
    float d_opp = yuv_dist(mc, opp_h) + yuv_dist(mc, opp_v);

    // Corner qualifies as a diagonal edge when h_nb and v_nb match closely and differ from center.
    float match_tol = mix(0.25, 1.35, 1.0 - clamp(u_edge_threshold, 0.0, 1.0));
    float diag_strength = clamp((min(d_center_h, d_center_v) - d_hv) / max(match_tol, 0.05), 0.0, 1.0);
    // Avoid rounding isolated 1px dots symmetrically if center matches the opposite sides strongly.
    float line_weight = clamp((d_diag + d_opp * 0.25) / max(d_hv + 0.12, 0.12), 0.0, 1.0);

    vec2 local_corner = vec2(right_half ? fp.x : (1.0 - fp.x), bottom_half ? fp.y : (1.0 - fp.y));
    float diag_coord = local_corner.x + local_corner.y;
    float edge_width = mix(0.06, 0.34, clamp(u_softness, 0.0, 1.0));
    float cutoff = mix(1.55, 1.38, clamp(u_strength * 0.5, 0.0, 1.0));
    float corner_mask = smoothstep(cutoff - edge_width, cutoff + edge_width, diag_coord);

    float blend_amt = corner_mask * diag_strength * line_weight * clamp(u_strength, 0.0, 1.5);
    vec3 edge_color = 0.5 * (h_nb + v_nb);
    vec3 out_rgb = mix(mc, edge_color, clamp(blend_amt, 0.0, 1.0));
    if (u_softness > 0.001) {
        out_rgb = mix(out_rgb, texture(tex, tex_coord).rgb, clamp(u_softness * 0.35, 0.0, 0.5));
    }
    frag_color = vec4(apply_tone(out_rgb), mc4.a);
#elif defined(SHARP_BILINEAR)
    // Subpixel-aware sharp bilinear: preserves uniform pixel geometry without shimmer.
    vec2 texel = tex_coord * vec2(size);
    vec2 pixel_center = floor(texel) + 0.5;
    vec2 frac = fract(texel) - 0.5;
    vec2 fw = max(fwidth(texel), vec2(0.0001));
    float width_scale = mix(0.65, 2.55, clamp(u_softness, 0.0, 1.0));
    vec2 sharp_frac = clamp(frac / (fw * width_scale), -0.5, 0.5);
    vec2 uv = (pixel_center + sharp_frac) / vec2(size);
    vec4 sample_col = texture(tex, uv);
    frag_color = vec4(apply_tone(sample_col.rgb), sample_col.a);
#else
    ivec2 pos = ivec2(floor(tex_coord * vec2(size)));
    vec4 sample_col = texelFetch(tex, clamp(pos, ivec2(0), size - 1), 0);
    frag_color = vec4(apply_tone(sample_col.rgb), sample_col.a);
#endif
}
