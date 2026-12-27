#version 440
// Settings → Look → Effects → Background Effect's Honeycomb: a dome of
// hexagons seen from close by and lit from behind, electric blue, the light
// streaming out between them in long shafts as they go by.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 size;
    vec2 origin;
    vec2 stage;
    float time;
};

float grain(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// The hexagon a point is in: its middle's place, and how far the point is
// from its edge (0 at the edge, 0.5 at the middle).
vec3 hexagon(vec2 p)
{
    const vec2 step2 = vec2(1.0, 1.7320508);
    vec2 a = mod(p, step2) - 0.5 * step2;
    vec2 b = mod(p + 0.5 * step2, step2) - 0.5 * step2;
    vec2 in2 = dot(a, a) < dot(b, b) ? a : b;
    vec2 q = abs(in2);
    return vec3(p - in2, 0.5 - max(q.x, dot(q, vec2(0.5, 0.8660254))));
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y);
    float far = length(at);
    vec3 light = vec3(0.0);
    // The light between the cells, all the way out from the middle: what
    // shines there is seen on every place farther out on the same line. Each
    // pixel starts a little apart, so the steps don't show.
    const int TAPS = 20;
    float jitter = grain(p);
    float shafts = 0.0;
    for (int i = 0; i < TAPS; ++i) {
        float k = (float(i) + jitter) / float(TAPS);
        k = 0.12 + 0.88 * k;
        vec2 q = at * k;
        // The dome: near and big in the middle, small and steep at its rim.
        float round_ = max(0.0, 1.0 - 0.36 * dot(q, q));
        q = q * 2.35 / (0.36 + 0.64 * sqrt(round_));
        // The cells go by, and up and down, column by column.
        q += vec2(time * 0.17, 0.35 * sin(time * 0.21));
        vec3 cell = hexagon(q);
        float beat = grain(floor(cell.xy * 4.0 + 0.5));
        float edge = 0.020 / (0.012 + cell.z * cell.z * 2.0 + cell.z * 0.06);
        edge *= 0.45 + 0.85 * smoothstep(0.2, 1.0, sin(time * (0.5 + beat) + beat * 40.0));
        shafts += edge * round_ * k * k;
    }
    shafts /= float(TAPS);
    // The cells themselves, sharp.
    float round_ = max(0.0, 1.0 - 0.36 * far * far);
    vec2 q = at * 2.35 / (0.36 + 0.64 * sqrt(round_)) + vec2(time * 0.17, 0.35 * sin(time * 0.21));
    vec3 cell = hexagon(q);
    float line = smoothstep(0.045, 0.0, cell.z);
    float inside = smoothstep(0.42, 0.0, cell.z);
    light = vec3(0.03, 0.22, 1.00) * shafts * 2.7 + vec3(0.12, 0.80, 1.00) * shafts * shafts * 6.5;
    light += (vec3(0.05, 0.42, 1.0) * line * 0.75 + vec3(0.01, 0.06, 0.30) * inside) * (0.35 + shafts) * round_;
    light = min(light, 1.0);
    float cover = 0.88;
    fragColor = vec4(light * cover, cover) * qt_Opacity;
}
