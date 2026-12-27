#version 440
// Settings → Look → Effects → Background Effect's Data City: down an avenue
// between towers of glass with data running up and down their sides, over a
// floor of traces with pulses of light going along them, streaks of traffic
// passing, and now and then the OSD/OS logo in dots of light over the avenue.
//
// The line of sight goes from one block of the city to the next, and through
// the tower on it, which lets some of the light through.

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

const int BLOCKS = 26;
// Half a tower's side, on a block of 1.
const float HALF = 0.34;
// How far apart the logos are along the avenue.
const float SIGNS = 26.0;

float grain(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float box(vec2 p, float ax, float ay, float bx, float by)
{
    return step(ax, p.x) * step(p.x, bx) * step(ay, p.y) * step(p.y, by);
}

// The logo in dots, 41 by 7 of them, `p` the dot from its top left: 1 in a
// letter; 2, 3 and 4 in the slash's red, blue and green.
float logo(vec2 p)
{
    if (p.y < 0.0 || p.y > 6.0)
        return 0.0;
    float ink = 0.0;
    // O, S and D, then O and S again.
    for (int i = 0; i < 5; ++i) {
        float left = float(i) * 7.0 + (i > 2 ? 8.0 : 0.0);
        vec2 q = p - vec2(left, 0.0);
        if (q.x < 0.0 || q.x > 4.0)
            continue;
        bool side = q.x == 0.0 || q.x == 4.0, end = q.y == 0.0 || q.y == 6.0;
        bool on;
        if (i == 1 || i == 4)
            on = (end || q.y == 3.0) ? (q.x > 0.0 && q.x < 4.0) || (q.x == 4.0 && q.y == 0.0) || (q.x == 0.0 && q.y == 6.0)
                                     : (q.y < 3.0 ? q.x == 0.0 : q.x == 4.0);
        else if (i == 2)
            on = q.x == 0.0 || (end && q.x < 4.0) || (q.x == 4.0 && !end);
        else
            on = side != end;
        ink = on ? 1.0 : ink;
    }
    // The slash, two dots to a colour's band.
    float across = p.x - 24.0 + floor(p.y * 0.5 + 0.5);
    if (across >= 0.0 && across < 3.0)
        ink = 2.0 + across;
    return ink;
}

// Where the eye is along the avenue, and how high it flies there.
float height(float z)
{
    return 1.15 + 0.85 * smoothstep(-0.2, 1.0, sin(z * 0.115)) + 0.10 * sin(z * 0.61);
}

// A tower's light: the scheme of its block.
vec3 hue(float which)
{
    vec3 c = mix(vec3(0.05, 0.62, 1.0), vec3(0.10, 1.0, 0.72), step(0.42, which));
    c = mix(c, vec3(0.52, 0.22, 1.0), step(0.62, which));
    return mix(c, vec3(1.0, 0.12, 0.58), step(0.84, which));
}

void main()
{
    vec2 p = floor(qt_TexCoord0 * size) + origin + 0.5;
    vec2 at = (p - 0.5 * stage) / (0.5 * stage.y) * vec2(1.0, -1.0);
    float pixel = 2.0 / stage.y;

    // The flight: along the avenue, leaning and looking into its bends.
    float go = time * 1.55;
    vec3 eye = vec3(0.42 * sin(go * 0.19), height(go), go);
    float roll = 0.20 * sin(go * 0.19 + 0.9), yaw = 0.26 * sin(go * 0.071) + 0.10 * cos(go * 0.19);
    float pitch = -0.10 - 0.20 * smoothstep(1.2, 2.0, eye.y);
    at = vec2(at.x * cos(roll) - at.y * sin(roll), at.x * sin(roll) + at.y * cos(roll));
    vec3 ray = vec3(at, 1.05);
    ray = vec3(ray.x, ray.y * cos(pitch) + ray.z * sin(pitch), ray.z * cos(pitch) - ray.y * sin(pitch));
    ray = vec3(ray.x * cos(yaw) + ray.z * sin(yaw), ray.y, ray.z * cos(yaw) - ray.x * sin(yaw));
    ray = normalize(ray) + vec3(0.00013, 0.00017, 0.00011);

    vec3 light = vec3(0.0);
    float left = 1.0;
    float first = 1e3;

    vec3 inverse = 1.0 / ray;
    vec2 cell = floor(eye.xz);
    vec2 way = sign(ray.xz);
    vec2 step2 = abs(inverse.xz);
    vec2 next = (cell + 0.5 + 0.5 * way - eye.xz) * inverse.xz;
    for (int i = 0; i < BLOCKS; ++i) {
        // The avenue is two blocks wide, and every eighth street a wide one.
        float lane = mod(cell.x + 1.0, 9.0);
        if (lane > 1.5 && mod(cell.y, 8.0) > 0.5) {
            float which = grain(cell + 3.0);
            float tall = 0.55 + 2.9 * grain(cell * 1.7 + 11.0) * (0.35 + 0.65 * which);
            vec3 middle = vec3(cell.x + 0.5, 0.5 * tall, cell.y + 0.5);
            vec3 half3 = vec3(HALF, 0.5 * tall, HALF);
            vec3 a = (middle - eye) * inverse - abs(inverse) * half3;
            vec3 b = (middle - eye) * inverse + abs(inverse) * half3;
            float enter = max(max(a.x, a.y), a.z), leave = min(min(b.x, b.y), b.z);
            if (enter < leave && enter > 0.02) {
                vec3 q = eye + ray * enter - middle;
                bool top = a.y > a.x && a.y > a.z;
                // On the side it meets: across it, and up from the floor.
                vec2 on = top ? q.xz : vec2(a.x > a.z ? q.z : q.x, q.y + half3.y);
                float away = exp(-enter * 0.125);
                float wide = enter * pixel * 0.95;
                float rim = min(HALF - abs(on.x), top ? HALF - abs(on.y) : tall - on.y);
                float line = max(0.016, wide);
                float edge = smoothstep(line, line * 0.35, rim) + 0.30 * exp(-rim * 26.0);
                float data = 0.0;
                if (!top) {
                    // Lines of data, each cell of them on or off, running up
                    // or down at the tower's own pace.
                    float run = (which - 0.5) * 2.6 * time;
                    vec2 bits = vec2((on.x + HALF) / (2.0 * HALF) * 11.0, on.y * 15.0 + run);
                    vec2 bit = floor(bits), f = fract(bits);
                    float row = grain(vec2(bit.y, cell.x + cell.y * 7.0));
                    float set = step(0.50, grain(bit + cell * 13.0 + floor(time * (0.5 + 3.0 * row)) * step(0.86, row)));
                    set *= step(bit.x, 3.0 + 9.0 * row) * step(0.18, row);
                    float ink = set * step(0.16, f.x) * step(f.x, 0.84) * step(0.22, f.y) * step(f.y, 0.80);
                    // Too far to tell one from the next: their average.
                    float fine = smoothstep(0.05, 0.016, wide);
                    data = mix(0.15, ink * (row > 0.93 ? 2.0 : 1.0), fine);
                }
                vec3 own = hue(which);
                vec3 lit = own * (0.10 + 0.95 * data) + mix(own, vec3(1.0), 0.35) * edge * 0.85;
                // The light of the floor on its foot.
                lit += vec3(0.02, 0.16, 0.30) * exp(-(q.y + half3.y) * 3.0);
                light += left * away * lit;
                first = min(first, enter);
                left *= 0.40;
                if (left < 0.04)
                    break;
            }
        }
        if (next.x < next.y) {
            next.x += step2.x;
            cell.x += way.x;
        } else {
            next.y += step2.y;
            cell.y += way.y;
        }
    }

    // The floor: a trace down the middle of every street, a pad where two
    // meet, and pulses running along them.
    if (ray.y < 0.0) {
        float t = -eye.y * inverse.y;
        vec2 on = eye.xz + ray.xz * t;
        float wide = t * pixel * 0.95 * max(1.0, 0.35 * abs(inverse.y));
        vec2 off = abs(fract(on + 0.5) - 0.5), street = floor(on + 0.5);
        float width = max(0.012, wide * 0.7);
        vec2 trace = smoothstep(vec2(width * 1.6), vec2(width * 0.5), off) * min(1.0, 0.014 / width + 0.25);
        // Two thin ones beside it.
        trace += 0.45 * smoothstep(vec2(width * 1.4), vec2(width * 0.4), abs(off - 0.07)) * min(1.0, 0.010 / width);
        vec2 pace = vec2(grain(vec2(street.x, 5.0)), grain(vec2(street.y, 9.0)));
        vec2 pulse = fract(vec2(on.y, on.x) * 0.11 - time * (0.25 + 0.5 * pace) * sign(pace - 0.5) + pace * 7.0);
        pulse = pow(pulse, vec2(9.0));
        float pad = smoothstep(0.075, 0.055, length(off)) - smoothstep(0.045, 0.030, length(off));
        vec3 lit = vec3(0.03, 0.30, 0.55) * (trace.x + trace.y) + vec3(1.0, 0.45, 0.10) * dot(trace, pulse) * 2.2
                 + vec3(0.10, 0.70, 0.90) * pad * smoothstep(0.05, 0.015, wide);
        // It goes over into the sky's own light far off.
        light += left * mix(vec3(0.30, 0.03, 0.34) * 0.75, lit + vec3(0.006, 0.018, 0.045), exp(-t * 0.085));
    }

    // The sky over the last towers, brightest at the horizon.
    float up = max(ray.y, 0.0);
    light += left * (vec3(0.30, 0.03, 0.34) * exp(-up * 9.0) + vec3(0.02, 0.05, 0.20) * exp(-up * 2.2)) * 0.75 * step(0.0, ray.y);

    // Traffic: beads of light along the avenue, both ways.
    for (int i = 0; i < 4; ++i) {
        float n = float(i);
        vec2 lane = vec2((n < 2.0 ? -0.62 : 0.62) + 0.16 * mod(n, 2.0), 0.20 + 0.42 * mod(n * 1.7, 1.3)) - eye.xy;
        float t = dot(lane, ray.xy) / max(dot(ray.xy, ray.xy), 1e-5);
        if (t < 0.05 || t > 26.0)
            continue;
        float far = length(ray.xy * t - lane);
        float along = eye.z + ray.z * t;
        float bead = fract(along * 0.085 + (n < 2.0 ? 1.0 : -1.0) * time * (0.55 + 0.13 * n) + n * 0.37);
        bead = pow(n < 2.0 ? 1.0 - bead : bead, 14.0);
        float wide = max(0.011, t * pixel * 0.6);
        light += (n < 2.0 ? vec3(1.0, 0.28, 0.32) : vec3(0.75, 0.95, 1.0)) * bead * exp(-far * far / (wide * wide))
               * exp(-t * 0.10) * (t > first ? 0.25 : 1.0) * 1.4;
    }

    // The logo, in dots, standing over the avenue where the flight comes by.
    float shown = 0.0;
    float sign_ = (floor(eye.z / SIGNS) + 1.0) * SIGNS;
    float t = (sign_ - eye.z) * inverse.z;
    if (t > 0.0 && t < 24.0) {
        vec2 on = (eye + ray * t).xy - vec2(0.42 * sin(sign_ * 0.19), height(sign_) + 0.10);
        const float pitch2 = 0.050;
        vec2 dot2 = vec2(on.x / pitch2 + 20.5, 3.5 - on.y / pitch2);
        vec2 which = floor(dot2);
        float ink = logo(which);
        // They light up one after another as it comes near, and go out as it
        // is passed.
        float there = smoothstep(22.0, 13.0, t + 6.0 * grain(which)) * smoothstep(0.25, 1.4, t);
        float r = length(fract(dot2) - 0.5);
        float soft = min(0.5, t * pixel / pitch2);
        vec3 c = ink < 1.5 ? mix(vec3(1.0, 0.16, 0.55), vec3(1.0, 0.72, 0.20), clamp(which.y / 6.0, 0.0, 1.0))
               : ink < 2.5 ? vec3(1.0, 0.16, 0.12) : ink < 3.5 ? vec3(0.20, 0.36, 1.0) : vec3(0.12, 0.92, 0.32);
        float shine = 0.75 + 0.5 * exp(-pow((which.x - 60.0 * fract(time * 0.35) + 8.0) * 0.35, 2.0));
        float lamp = smoothstep(0.40 + soft, 0.40 - soft, r) * step(0.5, ink);
        light = mix(light, c * shine * 2.1 + 0.22 * shine, lamp * there * (t > first ? 0.45 : 1.0));
        shown = lamp * there * (t > first ? 0.3 : 1.0);
        // The dots that are out, and the lit ones' glow in the air.
        vec2 past = max(abs(on) - vec2(1.0, 0.16), 0.0);
        light += there * (vec3(0.07, 0.03, 0.10) * smoothstep(0.36 + soft, 0.36 - soft, r) * step(ink, 0.5) * step(past.x + past.y, 0.03)
                        + vec3(0.40, 0.07, 0.24) * exp(-length(past) * 9.0) * (t > first ? 0.4 : 1.0));
    }

    light = 1.0 - exp(-light * 1.45);
    float cover = 0.70;
    // The logo stands out more.
    cover += 0.25 * shown;
    fragColor = vec4(light * cover, cover) * qt_Opacity;
}
