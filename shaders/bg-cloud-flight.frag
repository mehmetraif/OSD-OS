#version 440
// Settings → Look → Effects → Background Effect's Cloud Flight: low over a deck
// of clouds that goes on to the horizon, dome after dome, weaving between the
// tall ones, climbing and diving and leaning into the bends.
//
// Marched as the Clouds are (bg-clouds.frag), over the same noise picture and
// in the same big smoothed pixels.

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
layout(binding = 1) uniform sampler2D noiseMap;

const int STEPS = 40;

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

// How much cloud there is at a point: a deck with domes on it, puffs on the
// domes and smaller puffs on those, creased where two of them meet. far is
// how far off it is: what would be smaller than a pixel there is left out.
float cloud(vec3 p, float far)
{
    float hill = texture(noiseMap, p.xz * 0.024).b;
    float dome = texture(noiseMap, p.zx * 0.066 + 0.2).b;
    float top = hill * hill * 3.4 + dome * 1.7 - 1.15;
    float body = (top - p.y) * 1.5;
    if (body < -1.8)
        return body;
    float puff = sqrt(abs(2.0 * noise3(p * 1.35) - 1.0));
    float small = sqrt(abs(2.0 * noise3(p * 3.0 + 7.0) - 1.0));
    float round_ = puff * 0.62 + mix(0.62, small, smoothstep(15.0, 4.0, far)) * 0.30
                 + mix(0.5, noise3(p * 6.8 + 3.0), smoothstep(7.0, 2.0, far)) * 0.13;
    return body + (round_ - 0.62) * 2.9;
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y) * vec2(1.0, -1.0);

    // The way flown: bends and dives that never come round alike.
    float w = time * 0.17;
    vec3 eye = vec3(3.2 * sin(w) + 1.7 * sin(w * 1.71 + 1.0), 2.75 + 0.34 * sin(w * 1.37) + 0.20 * sin(w * 2.63 + 2.0), time * 1.35);
    float veer = 0.17 * (3.2 * cos(w) + 2.9 * cos(w * 1.71 + 1.0)) / 1.35;
    float climb = 0.17 * (0.52 * cos(w * 1.37) + 0.53 * cos(w * 2.63 + 2.0)) / 1.35;
    // It leans the way it is about to go.
    float bank = 0.17 * 0.17 * (3.2 * sin(w) + 5.0 * sin(w * 1.71 + 1.0)) * 1.6;
    at = vec2(at.x * cos(bank) - at.y * sin(bank), at.x * sin(bank) + at.y * cos(bank));
    vec3 ray = normalize(vec3(at.x + veer * 1.5, at.y - 0.26 + climb, 1.5));

    vec3 sun = normalize(vec3(-0.62, 0.42, 0.42));
    vec3 haze = vec3(0.98, 0.90, 0.72);
    vec3 sky = mix(haze, vec3(0.36, 0.66, 0.92), smoothstep(0.02, 0.60, ray.y));
    float toSun = max(0.0, dot(ray, sun));
    sky += vec3(1.0, 0.80, 0.55) * (0.30 * pow(toSun, 6.0) + 0.4 * pow(toSun, 60.0));

    vec3 light = vec3(0.0);
    float left = 1.0;
    float z = 0.8 + 0.25 * texture(noiseMap, p / 128.0 * 1.7).r;
    for (int i = 0; i < STEPS; ++i) {
        vec3 q = eye + ray * z;
        if (q.y > 3.9 && ray.y > 0.0)
            break;
        float thick = cloud(q, z) - 2.5 * smoothstep(2.6, 1.0, z);
        if (thick > 0.0) {
            float open = clamp((thick - cloud(q + sun * 0.42, z)) * 0.62 + 0.36, 0.0, 1.0);
            // Salmon in the shade, pale gold in the sun.
            vec3 colour = open < 0.5 ? mix(vec3(0.50, 0.40, 0.58), vec3(0.98, 0.64, 0.58), open * 2.0) : mix(vec3(0.98, 0.64, 0.58), vec3(1.16, 1.02, 0.58), open * 2.0 - 1.0);
            colour *= 0.68 + 0.32 * clamp(q.y * 0.55 + 0.45, 0.0, 1.0);
            colour = mix(colour, haze, 1.0 - exp(-z * z * 0.0034));
            float taken = clamp(thick * (0.75 + 0.06 * z), 0.0, 1.0);
            light += left * taken * colour;
            left *= 1.0 - taken;
            if (left < 0.04)
                break;
        }
        z += max(0.055 + 0.030 * z, -thick * 0.26);
    }
    light += left * sky;
    float cover = 0.70;
    fragColor = vec4(min(light, 1.0) * cover, cover) * qt_Opacity;
}
