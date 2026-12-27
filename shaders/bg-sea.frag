#version 440
// Settings → Look → Effects → Background Effect's Sea: slow swells coming in
// under a wide sky. `look` 0 is the sunset, the sun low over the water and
// its light broken up on the waves; 1 the night, no sun and no moon, the
// water lit from within.
//
// The waves are a height for every place on the water, walked along the
// pixel's line of sight until it is under them. Drawn in bigger pixels than
// the menus and smoothed, as the clouds are (bg-clouds.frag).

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

// The water's height at a place: long swells with smaller waves on them, each
// running its own way, round in the trough and higher at the crest; `small`
// how much of the smallest there is, close by.
float swell(vec2 p, float small)
{
    // The swells aren't straight: the slow noise bends them.
    vec2 bent = p + 2.6 * (texture(noiseMap, p * 0.0065 + time * 0.0006).rb * vec2(0.0, 1.0) + texture(noiseMap, p.yx * 0.0065).bb - 0.75);
    float h = 0.0;
    float a = 0.44;
    float f = 0.62;
    vec2 way = vec2(0.22, 0.975);
    for (int i = 0; i < 6; ++i) {
        float wave = exp(sin(dot(bent, way) * f + time * (0.55 + 0.21 * float(i)) + float(i) * 2.1) - 1.0);
        h += a * wave * (i < 4 ? 1.0 : small);
        // On by 2.1 radians: no two run along with each other.
        way = vec2(way.x * -0.505 - way.y * 0.863, way.x * 0.863 - way.y * 0.505);
        f *= 1.48;
        a *= 0.56;
    }
    return h * 0.95 + small * 0.05 * texture(noiseMap, p * 0.075 + vec2(time * 0.012, time * 0.020)).b;
}

// The evening sky: dark over it, gold and red at its foot, streaked with thin
// high cloud that the sun lights from under.
vec3 sky(vec3 ray, vec3 sun)
{
    float up = max(ray.y, 0.0);
    float to = max(0.0, dot(ray, sun));
    vec3 c = mix(vec3(0.62, 0.17, 0.02), vec3(0.30, 0.17, 0.04), smoothstep(0.0, 0.20, up));
    c = mix(c, vec3(0.085, 0.080, 0.050), smoothstep(0.14, 0.62, up));
    // Drawn out along the horizon, and curled by another reading of itself.
    vec2 q = vec2(ray.x / (up + 0.30) * 0.055 + time * 0.0011, up * 0.50);
    float curl = texture(noiseMap, q * vec2(1.3, 2.0) + 0.3).b - 0.5;
    float silk = texture(noiseMap, q * vec2(0.9, 2.6) + vec2(curl * 0.10, curl * 0.24)).b;
    silk = pow(1.0 - abs(2.0 * silk - 1.0), 3.0) + 0.55 * smoothstep(0.55, 0.9, silk);
    c += vec3(0.95, 0.62, 0.10) * silk * (0.10 + 0.95 * pow(to, 5.0)) * smoothstep(0.03, 0.16, up);
    c += vec3(1.0, 0.36, 0.02) * 0.55 * pow(to, 5.0) + vec3(1.0, 0.78, 0.04) * 0.95 * pow(to, 26.0) + vec3(1.0, 0.95, 0.55) * pow(to, 190.0);
    return c;
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y) * vec2(1.0, -1.0);
    float night = step(0.5, look);
    vec3 eye = vec3(0.0, 1.70 + 0.08 * sin(time * 0.4), time * 0.35);
    vec3 ray = normalize(vec3(at.x, at.y - mix(0.02, 0.18, night), 1.55));
    vec3 sun = normalize(vec3(0.02, 0.155, 1.0));

    vec3 light;
    float far = 1.0;
    if (ray.y > -0.004) {
        far = 1.0;
        light = mix(sky(ray, sun), vec3(0.0), night);
        // The sun itself, its edge soft.
        light += (1.0 - night) * vec3(1.0) * smoothstep(0.9968, 0.9980, dot(ray, sun));
    } else {
        // From where the line of sight reaches the highest crest, down to
        // the water, each step as long as it is high above it.
        float z = (eye.y - 0.80) / -ray.y;
        float low = z, high = 0.0;
        for (int i = 0; i < 14; ++i) {
            vec3 q = eye + ray * z;
            float over = q.y - swell(q.xz, 0.0);
            if (over < 0.0) {
                high = z;
                break;
            }
            low = z;
            z += max(0.03, over * 0.55 / (-ray.y + 0.18));
        }
        if (high > 0.0) {
            for (int i = 0; i < 4; ++i) {
                float mid = 0.5 * (low + high);
                vec3 q = eye + ray * mid;
                if (q.y < swell(q.xz, 0.0)) high = mid; else low = mid;
            }
            z = high;
        }
        vec3 hit = eye + ray * z;
        float e = 0.02 + 0.006 * z;
        float fine = 1.0 / (1.0 + 0.04 * z);
        float h = swell(hit.xz, fine);
        vec3 normal = normalize(vec3(h - swell(hit.xz + vec2(e, 0.0), fine), e, h - swell(hit.xz + vec2(0.0, e), fine)));
        // Far waves lie too close together to be drawn: flatter.
        normal = normalize(mix(normal, vec3(0.0, 1.0, 0.0), smoothstep(4.0, 60.0, z) * 0.80));
        float glance = pow(1.0 - max(0.0, dot(normal, -ray)), 4.0);
        far = smoothstep(14.0, 90.0, z);
        // Sunset: the sky in the water, the sun's light broken up on it.
        vec3 back = reflect(ray, normal);
        back.y = abs(back.y);
        vec3 deep = vec3(0.055, 0.032, 0.012) + vec3(0.16, 0.07, 0.01) * smoothstep(0.25, 0.8, h);
        vec3 red = mix(deep, sky(back, sun), 0.16 + 0.80 * glance);
        red += vec3(1.0, 0.82, 0.30) * 1.5 * pow(max(0.0, dot(back, sun)), 130.0);
        red = mix(red, vec3(0.70, 0.20, 0.02), far * 0.70);
        // Night: the light in the water, strongest a little way out, and
        // folds in it like a silk sheet's.
        float band = exp(-pow((log(z) - 1.75) * 0.78, 2.0));
        float crest = smoothstep(0.18, 0.80, h);
        vec2 s = hit.xz * vec2(0.034, 0.060) + vec2(time * 0.0035, time * 0.009);
        float bend = texture(noiseMap, s * 0.6).b - 0.5;
        float fold = 1.0 - abs(2.0 * texture(noiseMap, s + bend * 0.30).b - 1.0);
        float fine2 = 1.0 - abs(2.0 * texture(noiseMap, s * 2.7 + bend * 0.55 + 0.4).b - 1.0);
        float silk = pow(fold, 3.5) * 0.75 + pow(fine2, 4.0) * 0.45;
        float lit = (0.16 + 0.70 * crest + 0.80 * silk + 0.55 * glance) * (0.16 + 1.05 * band);
        vec3 blue = vec3(0.012, 0.035, 0.085) + vec3(0.13, 0.34, 0.80) * lit + vec3(0.62, 0.82, 0.62) * lit * lit * 0.45;
        blue = mix(blue, vec3(0.015, 0.04, 0.10) + vec3(0.10, 0.20, 0.42) * crest * 0.5, far);
        light = mix(red, blue, night);
    }
    float cover = 0.78;
    fragColor = vec4(min(light, 1.0) * cover, cover) * qt_Opacity;
}
