#version 440
// Settings → Look → Effects → Background Effect's Aurora: a layer of light
// seen from its edge, streaming along the horizon and folded all through:
// white in the middle, cyan to one side and yellow, orange and red to the
// other, blue and violet veils above and below, dark hollows between them.
//
// The layer is marched through; drawn in bigger pixels than the menus and
// smoothed, as the clouds are (bg-clouds.frag).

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

const int STEPS = 26;

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y) * vec2(1.0, -1.0);
    vec3 ray = normalize(vec3(at.x, at.y + 0.10, 0.95));
    float t = time * 0.26;
    vec3 light = vec3(0.0);
    float z = 0.25 + 0.05 * grain(p);
    for (int i = 0; i < STEPS; ++i) {
        vec3 q = ray * z + vec3(0.0, 0.05, t * 0.6);
        // Stirred, each time half as wide and twice as fast; long along the
        // horizon, short across it.
        vec3 w = q;
        w += 0.130 * sin(w.yzx * vec3(5.0, 3.1, 3.7) - t * vec3(1.0, 1.3, 0.8));
        w += 0.085 * sin(w.yzx * vec3(10.4, 6.3, 7.9) + t * 1.4);
        w += 0.048 * sin(w.zxy * vec3(19.0, 13.0, 17.0) - t * 1.9);
        w += 0.026 * sin(w.yzx * vec3(41.0, 27.0, 33.0) + t * 2.3);
        // How deep in the layer: over 0 in it.
        float deep = 0.20 - abs(w.y);
        float thin = 0.012 + 0.34 * max(deep, -0.28 * deep);
        // Its colours lie in beds, and drift along it.
        float bed = deep * 9.0 + w.x * 0.85 + time * 0.10;
        float warm = smoothstep(-0.55, 0.75, at.x + 0.55 * sin(bed));
        vec3 colour = mix(vec3(0.05, 0.55, 1.0), vec3(1.0, 0.50, 0.08), warm);
        colour = mix(colour, vec3(0.30, 0.16, 1.0), 0.55 * smoothstep(0.05, -0.35, deep));
        colour = mix(colour, vec3(1.0, 0.10, 0.22), 0.55 * warm * (0.5 + 0.5 * sin(bed * 1.7 + 2.0)));
        light += colour * (0.52 + 0.48 * sin(bed * 3.1)) * exp(min(deep, 0.12) * 7.5) / (thin * 40.0 + 0.5);
        z += 0.030 + thin * 0.95;
    }
    light *= 0.215;
    light = light * light * 0.70 + light * 0.05;
    // The brightest of it burns white.
    float bright = dot(light, vec3(0.34));
    light = mix(light, vec3(1.0, 0.97, 0.92) * min(bright, 1.1), smoothstep(0.75, 2.6, bright) * 0.85);
    light = min(light, 1.0);
    float cover = 0.82;
    fragColor = vec4(light * cover, cover) * qt_Opacity;
}
