#version 440
// Settings → Look → Effects → Background Effect's Cloud Tower: past huge dark
// towers of cloud, the sun behind them burning along their edges, over a deck
// of small lit puffs that goes on to the horizon.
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

const int STEPS = 42;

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

// How much cloud there is at a point: a deck of small puffs, and here and
// there a tower standing on it, as tall as the slow noise is high. far is how
// far off it is: what would be smaller than a pixel there is left out.
float cloud(vec3 p, float far)
{
    float heaps = texture(noiseMap, p.xz * 0.050).b;
    float puffs = (heaps - 0.40) * 6.0 - abs(p.y + 1.25 - 0.9 * heaps) * 2.2;
    // The towers: they spread as they rise, and hang over the way between
    // them, which is kept clear.
    float up = p.y + 1.2;
    float heap = texture(noiseMap, vec2(p.x * 0.021 + 0.12, p.z * 0.0165 + 0.31)).b;
    float way = p.x - 1.1 * sin(p.z * 0.16);
    float tower = min((heap - 0.47) * 15.0, 2.8) + 1.0 * sin(up * 0.95 + heap * 9.0)
                - max(up - 6.0, 0.0) * 1.5 - 5.5 * exp(-way * way * 0.30 / (1.0 + 0.10 * up));
    float body = max(puffs, tower);
    if (body < -2.2)
        return body;
    float fine = smoothstep(26.0, 6.0, far);
    float billow = noise3(p * 0.85) * 0.52 + noise3(p * 1.9 + 5.0) * 0.30
                 + mix(0.5, noise3(p * 4.3 + 9.0), fine) * 0.18;
    return body + (billow - 0.5) * 4.6;
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y) * vec2(1.0, -1.0);
    vec3 eye = vec3(0.0, 0.95, time * 0.55);
    eye.x = 1.1 * sin(eye.z * 0.16);
    vec3 ray = normalize(vec3(at.x + 0.10 * sin(time * 0.09), at.y + 0.10, 1.45));

    vec3 sun = normalize(vec3(0.42 * sin(time * 0.045), 0.34, 1.0));
    vec3 peach = vec3(1.00, 0.76, 0.62);
    vec3 sky = mix(peach, vec3(0.34, 0.42, 0.82), smoothstep(-0.02, 0.66, ray.y));
    float toSun = max(0.0, dot(ray, sun));
    sky += vec3(1.0, 0.88, 0.70) * (0.30 * pow(toSun, 12.0) + 0.55 * pow(toSun, 420.0));
    sky = mix(sky, vec3(0.62, 0.50, 0.62), smoothstep(0.0, -0.5, ray.y));

    vec3 light = vec3(0.0);
    float left = 1.0;
    float z = 1.2 + 0.40 * texture(noiseMap, p / 128.0 * 1.7).r;
    for (int i = 0; i < STEPS; ++i) {
        vec3 q = eye + ray * z;
        float thick = cloud(q, z) - 4.0 * smoothstep(3.2, 1.2, z);
        if (thick > 0.0) {
            // How little cloud there is between here and the sun.
            float open = exp(-max(0.0, cloud(q + sun * 0.70, z + 9.0)) * 0.80);
            float high = smoothstep(-0.5, 0.7, q.y);
            vec3 dark = mix(vec3(0.52, 0.41, 0.52), vec3(0.24, 0.24, 0.37), high);
            vec3 bright = mix(vec3(1.25, 1.02, 0.86), vec3(1.30, 1.10, 0.96), high);
            vec3 colour = mix(dark, bright, open * mix(0.85, 0.20 + 0.72 * pow(toSun, 5.0), high));
            // The thin of it before the sun burns white.
            colour += vec3(1.0, 0.80, 0.62) * pow(toSun, 6.0) * exp(-thick * 1.9) * 1.1;
            colour = mix(colour, peach, 1.0 - exp(-z * z * 0.0008));
            float taken = clamp(thick * (0.40 + 0.04 * z), 0.0, 1.0);
            light += left * taken * colour;
            left *= 1.0 - taken;
            if (left < 0.04)
                break;
        }
        z += max(0.14 + 0.024 * z, -thick * 0.34);
    }
    light += left * sky;
    float cover = 0.70;
    fragColor = vec4(min(light, 1.0) * cover, cover) * qt_Opacity;
}
