uniform sampler2D tex;
in vec2 tex_coord;
out vec4 frag_color;

#ifdef LANCZOS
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
    for (int y = 0; y < 4; ++y) {
        vec4 row = vec4(0.0);
        for (int x = 0; x < 4; ++x)
            row += wx[x] * texelFetch(tex, clamp(origin + ivec2(x, y), ivec2(0), size - 1), 0);
        color += wy[y] * row;
    }
    frag_color = clamp(color, 0.0, 1.0);
#else
    ivec2 pos = ivec2(floor(tex_coord * vec2(size)));
    frag_color = texelFetch(tex, clamp(pos, ivec2(0), size - 1), 0);
#endif
}
