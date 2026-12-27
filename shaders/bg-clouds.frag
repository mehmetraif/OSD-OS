#version 440
// Settings → Look → Effects → Background Effect's Clouds: slowly through a sky
// of big heaped clouds, their tops in the sun and their feet in the shade.
// `look` is the hour: 0 the sunset, 1 the golden hour before it.
//
// The clouds are marched through, a few dozen steps for a pixel, over noise
// read from a picture (assets/images/fx-noise.png), and are drawn in bigger
// pixels than the menus and smoothed (root.backgroundPresets' `coarse`): soft
// as clouds are, and light enough for a Raspberry Pi 4.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 size;
    vec2 origin;
    vec2 stage;
    float time;
    float look;
};
layout(binding = 1) uniform sampler2D noiseMap;

const int STEPS = 44;

// Noise in space, 0 to 1: the picture's red and green are two slices of it,
// one above the other (scripts/make-fx-noise.py).
float noise3(vec3 p)
{
    vec3 cell = floor(p);
    vec3 f = p - cell;
    f = f * f * (3.0 - 2.0 * f);
    vec2 slices = texture(noiseMap, (cell.xy + vec2(37.0, 17.0) * cell.z + f.xy + 0.5) / 128.0).rg;
    return mix(slices.x, slices.y, f.z);
}

// How much cloud there is at a point: heaps where the slow noise is high,
// flat at their feet, and billowing at their edges.
float cloud(vec3 p, bool fine)
{
    float heap = max(texture(noiseMap, p.xz * 0.021).b, texture(noiseMap, p.zx * 0.057 + 0.4).b * 0.86);
    float up = p.y;
    // The higher the slow noise, the taller the heap.
    float body = (heap - 0.50) * 9.5 - (up > 0.0 ? up * 1.05 : -up * 7.0);
    if (body < -1.6)
        return body;
    float billow = noise3(p * 1.15) * 0.55 + noise3(p * 2.7 + 5.0) * 0.28;
    billow += fine ? noise3(p * 6.1 + 9.0) * 0.17 : 0.085;
    return body + (billow - 0.5) * 3.6;
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y) * vec2(1.0, -1.0);

    // The hour's colours.
    float rose = 1.0 - step(0.5, look);
    vec3 zenith = mix(vec3(0.36, 0.27, 0.24), vec3(0.60, 0.46, 0.68), rose);
    vec3 horizon = mix(vec3(1.00, 0.72, 0.34), vec3(0.76, 0.46, 0.62), rose);
    vec3 lit = mix(vec3(1.30, 1.10, 0.66), vec3(1.18, 0.60, 0.66), rose);
    vec3 shade = mix(vec3(0.60, 0.40, 0.30), vec3(0.44, 0.40, 0.60), rose);
    vec3 glare = mix(vec3(1.00, 0.46, 0.10), vec3(1.00, 0.46, 0.56), rose);
    vec3 sun = normalize(mix(vec3(0.10, 0.34, 1.00), vec3(-0.26, 0.055, 1.00), rose));

    // At sunset lower, among the heaps, the sun behind them.
    vec3 eye = vec3(time * 0.10, 2.3 - 0.45 * rose, time * 0.34);
    vec3 ray = normalize(vec3(at.x, at.y + 0.02 + 0.06 * rose, 1.7 + 0.35 * rose));

    float toSun = max(0.0, dot(ray, sun));
    vec3 sky = mix(horizon, zenith, smoothstep(0.0, 0.62, ray.y));
    // Under the sky's foot, the haze over what lies far below.
    sky = mix(sky, mix(shade, horizon, 0.45), smoothstep(0.02, -0.35, ray.y));
    // The sun: a glare that fills the sky round it, and its disc, which at
    // sunset is lost in the glare.
    sky = mix(sky, glare, 0.75 * pow(toSun, 7.0));
    float disc = mix(smoothstep(0.9975, 0.9990, toSun), 0.75 * pow(toSun, 260.0), rose);
    sky += lit * (0.30 * pow(toSun, 40.0) + disc);

    vec3 light = vec3(0.0);
    float left = 1.0;
    // A little apart from one pixel to the next, so the steps don't show.
    float z = 3.2 + 0.40 * texture(noiseMap, p / 128.0 * 1.7).r;
    for (int i = 0; i < STEPS; ++i) {
        vec3 q = eye + ray * z;
        // One that comes too near dissolves: the way through stays clear.
        float thick = cloud(q, true) - 5.0 * smoothstep(7.5, 3.0, z);
        if (thick > 0.0) {
            float open = clamp((thick - cloud(q + sun * 0.40, false)) * 0.55 + 0.26, 0.0, 1.0);
            vec3 colour = mix(shade, lit, open) * (0.70 + 0.30 * clamp(q.y * 0.6, 0.0, 1.0));
            // Thin before the sun, it glows through.
            colour += glare * pow(toSun, 6.0 + 14.0 * rose) * (0.55 + 0.75 * rose) * exp(-thick * 1.5);
            // The far ones fade into the sky's foot.
            colour = mix(colour, horizon, 1.0 - exp(-z * z * 0.0011));
            float taken = clamp(thick * (0.45 + 0.05 * z), 0.0, 1.0);
            light += left * taken * colour;
            left *= 1.0 - taken;
            if (left < 0.04)
                break;
        }
        z += max(0.10 + 0.020 * z, -thick * 0.36);
    }
    light += left * sky;
    // The scheme's ground shows a little through: the menus stay readable.
    float cover = 0.68;
    fragColor = vec4(min(light, 1.0) * cover, cover) * qt_Opacity;
}
