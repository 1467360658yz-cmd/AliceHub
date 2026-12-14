uniform sampler2D tex;
in vec2 tex_coord;
out vec4 frag_color;

#ifdef LANCZOS
uniform float u_strength;
uniform float u_anti_ring;

// Lanczos with radius 2. Compute the separable weights before sampling the 4x4 neighborhood.
float sinc(float x)
{
    const float pi = 3.141592653589793;
    float angle = pi * x;
    return abs(angle) < 0.0001 ? 1.0 : sin(angle) / angle;
}

float lanczos(float x)
{
    return sinc(x) * sinc(x * 0.5);
}

vec4 weights(float f)
{
    vec4 w = vec4(lanczos(f + 1.0), lanczos(f), lanczos(f - 1.0), lanczos(f - 2.0));
    return w / dot(w, vec4(1.0));
}
#elif defined(CAS)
uniform float u_strength;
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
    frag_color = vec4(clamp(rgb, 0.0, 1.0), clamp(color.a, 0.0, 1.0));
#elif defined(CAS)
    // Contrast Adaptive Sharpening (5-tap cross filter on bilinear base).
    vec2 inv_size = 1.0 / vec2(size);
    vec4 base = texture(tex, tex_coord);
    vec3 n = texture(tex, tex_coord + vec2(0.0, -inv_size.y)).rgb;
    vec3 s = texture(tex, tex_coord + vec2(0.0,  inv_size.y)).rgb;
    vec3 w = texture(tex, tex_coord + vec2(-inv_size.x, 0.0)).rgb;
    vec3 e = texture(tex, tex_coord + vec2( inv_size.x, 0.0)).rgb;
    vec3 c = base.rgb;

    vec3 mn = min(c, min(min(n, s), min(w, e)));
    vec3 mx = max(c, max(max(n, s), max(w, e)));
    vec3 amp = clamp(min(mn, 1.0 - mx) / max(mx, vec3(0.0001)), 0.0, 1.0);
    amp = sqrt(amp);

    float peak = mix(0.0, -0.20, clamp(u_strength * 0.5, 0.0, 1.0));
    vec3 weight = amp * peak;
    vec3 out_rgb = (c + (n + s + w + e) * weight) / (1.0 + 4.0 * weight);
    frag_color = vec4(clamp(out_rgb, 0.0, 1.0), base.a);
#else
    ivec2 pos = ivec2(floor(tex_coord * vec2(size)));
    frag_color = texelFetch(tex, clamp(pos, ivec2(0), size - 1), 0);
#endif
}
