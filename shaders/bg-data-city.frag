#version 440
// Settings → Look → Effects → Background Effect's Data City: through the
// streets of a city of glass towers, turning left or right at every crossing
// as chance has it. Assembly code runs up and down most of the towers, nodes
// of light on the rest and here and there between the code; the floor is a
// board of traces with pulses of light going along them, traffic streaks by,
// and every minute or two the OSD/OS logo pops up at a crossing in dots of
// light, or the code writes some words there.
//
// The line of sight goes from one block of the city to the next, and through
// the tower on it, which lets some of the light through. The city is the same
// again every ROUND blocks, so wherever a turn leads the streets go on.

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
// The code on the towers: seven listings side by side, sixty lines long, sharp
// in red, blurred in green and more so in blue (scripts/make-fx-code.py). Under
// them the words the code writes, twice 53 pixels by 31, one for each
// character, and from the second listing's place on four lines of what they are
// written with.
layout(binding = 1) uniform sampler2D codeMap;

const int BLOCKS = 24;
// Half a tower's side, on a block of 1.
const float HALF = 0.34;
// From one crossing to the next, and the city's round, twice that: a street
// left at one crossing is, a turn either way, the round's other one.
const float LEG = 12.0;
const float ROUND = 24.0;
// How long the way from one crossing to the next takes, its corners cut by a
// quarter of a circle this wide.
const float SECONDS = 7.5;
const float CORNER = 2.5;
// A listing's width on a tower, and a line's height.
const float WIDE = 0.62;
const float LINE = 0.0845;
// The picture's size, and the listings' part of its height.
const vec2 SHEET = vec2(462.0, 612.0);
const float LISTED = 540.0 / 612.0;

// The code at a place of the picture, as sharp as suits a pixel of the
// screen's that takes in `taken` of its own.
float code(vec2 at, float taken)
{
    vec3 ink = texture(codeMap, at).rgb;
    return mix(mix(ink.r, ink.g, smoothstep(0.9, 2.2, taken)), ink.b, smoothstep(2.6, 7.0, taken));
}

float grain(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// Which of a street's two ways leg `n` follows it, as chance has it. The legs
// come round in an hour, as the clock does.
float chance(float n)
{
    return grain(vec2(mod(n, 480.0), 13.0)) < 0.5 ? -1.0 : 1.0;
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

// How high the eye flies.
float height(float t)
{
    return 1.05 + 0.75 * smoothstep(-0.2, 1.0, sin(t * 0.178)) + 0.10 * sin(t * 0.95);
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

    // The leg of the way there is now. Every other one is along the avenues,
    // the others across them, so that every crossing is a turn.
    float leg = floor(time / SECONDS);
    float along = time / SECONDS - leg;
    bool avenue = mod(leg, 2.0) < 0.5;
    vec2 across = avenue ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    vec2 from = across * chance(leg - 1.0);
    vec2 forward = across.yx * chance(leg);
    vec2 onto = across * chance(leg + 1.0);
    // The crossing it sets out from, on the round.
    vec2 crossing = LEG * mod(vec2(floor(leg * 0.5), floor((leg + 1.0) * 0.5)), 2.0);

    const float ARC = 0.785398 * CORNER;
    const float LENGTH = LEG - 2.0 * CORNER + 2.0 * ARC;
    float s = along * LENGTH;
    vec2 place;
    if (s < ARC) {
        float a = s / CORNER + 0.785398;
        place = crossing + CORNER * (forward * (1.0 - cos(a)) - from * (1.0 - sin(a)));
    } else if (s > LENGTH - ARC) {
        float a = (s - LENGTH + ARC) / CORNER;
        place = crossing + forward * (LEG - CORNER + CORNER * sin(a)) + onto * CORNER * (1.0 - cos(a));
    } else {
        place = crossing + forward * (CORNER + s - ARC);
    }
    // It looks into a bend before it is there, and leans into it.
    const float LOOK = 3.1;
    float in0 = smoothstep(-LOOK, LOOK, s + 0.5), in1 = smoothstep(-LOOK, LOOK, s - LENGTH + 0.5);
    float cross0 = from.y * forward.x - from.x * forward.y, cross1 = forward.y * onto.x - forward.x * onto.y;
    float heading = 1.570796 * (cross0 * (in0 - 1.0) + cross1 * in1);
    float lean = cross0 * in0 * (1.0 - in0) + cross1 * in1 * (1.0 - in1);

    vec2 ahead = forward * cos(heading) + vec2(forward.y, -forward.x) * sin(heading);
    vec2 right = vec2(ahead.y, -ahead.x);
    vec3 eye = vec3(place.x, height(time) - 0.9 * abs(lean), place.y);
    eye.xz += right * 0.30 * sin(time * 0.43);
    float yaw = 0.13 * sin(time * 0.29) + 0.07 * cos(time * 0.47);
    float roll = -1.05 * lean + 0.08 * sin(time * 0.31);
    float pitch = -0.09 - 0.20 * smoothstep(1.2, 2.0, eye.y);
    at = vec2(at.x * cos(roll) - at.y * sin(roll), at.x * sin(roll) + at.y * cos(roll));
    vec3 ray = vec3(at, 1.05);
    ray = vec3(ray.x, ray.y * cos(pitch) + ray.z * sin(pitch), ray.z * cos(pitch) - ray.y * sin(pitch));
    ray = vec3(ray.x * cos(yaw) + ray.z * sin(yaw), ray.y, ray.z * cos(yaw) - ray.x * sin(yaw));
    ray.xz = right * ray.x + ahead * ray.z;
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
        // The streets are two blocks wide, with a lane halfway between them.
        vec2 lane = mod(cell + 1.0, LEG);
        if (lane.x > 1.5 && lane.y > 1.5 && lane.x != 7.0 && lane.y != 7.0) {
            vec2 block = mod(cell, ROUND);
            float which = grain(block + 3.0);
            float tall = 0.70 + 3.2 * grain(block * 1.7 + 11.0) * (0.35 + 0.65 * which);
            vec3 middle = vec3(cell.x + 0.5, 0.5 * tall, cell.y + 0.5);
            vec3 half3 = vec3(HALF, 0.5 * tall, HALF);
            vec3 a = (middle - eye) * inverse - abs(inverse) * half3;
            vec3 b = (middle - eye) * inverse + abs(inverse) * half3;
            float enter = max(max(a.x, a.y), a.z), leave = min(min(b.x, b.y), b.z);
            if (enter < leave && enter > 0.02) {
                vec3 q = eye + ray * enter - middle;
                bool top = a.y > a.x && a.y > a.z, flank = a.x > a.z;
                // On the side it meets: across it, left to right as it is
                // seen, and up from the floor.
                vec2 on = top ? q.xz : vec2(flank ? -q.z * way.x : q.x * way.y, q.y + half3.y);
                float away = exp(-enter * 0.125);
                float wide = enter * pixel * 0.95;
                float rim = min(HALF - abs(on.x), top ? HALF - abs(on.y) : tall - on.y);
                float line = max(0.016, wide);
                float edge = smoothstep(line, line * 0.35, rim) + 0.30 * exp(-rim * 26.0);
                float data = 0.0, white = 0.0;
                if (!top) {
                    // The lines of the tower's listing, from the top down,
                    // running up or down at a pace of its own; one line in a
                    // few shines.
                    float pace = grain(block + 29.0) - 0.5;
                    float run = (0.12 + 0.75 * abs(pace)) * sign(pace) * time;
                    vec2 page = vec2(on.x / WIDE + 0.5, (tall - on.y + run) / LINE);
                    float row = floor(page.y);
                    // Nodes in place of code: on some of the towers, and on
                    // the others in a stretch of lines here and there.
                    float nodes = max(step(which * 7.0 - floor(which * 7.0), 0.30),
                                      step(grain(vec2(floor(row / 9.0), block.x + 7.0 * block.y)), 0.24));
                    float own = grain(vec2(row, block.x + block.y * 7.0));
                    float shine = step(0.90, own);
                    // How many of the picture's pixels one of the screen's
                    // takes in, more of them the more it is seen from aside.
                    float taken = wide / (WIDE / 66.0) * max(1.0, 0.55 / abs(flank ? ray.x : ray.z));
                    if (nodes < 0.5) {
                        float inside = step(0.0, page.x) * step(page.x, 1.0);
                        data = code(vec2((floor(grain(block + 41.0) * 7.0) + clamp(page.x, 0.0, 1.0)) / 7.0,
                                         fract(page.y / 60.0) * LISTED), taken);
                        data = inside * data * (1.05 + 0.8 * shine);
                        white = 0.22 + 0.5 * shine;
                    } else {
                        vec2 bits = vec2((on.x + HALF) / (2.0 * HALF) * 11.0, page.y), bit = floor(bits), f = fract(bits) - 0.5;
                        float set = step(0.46, grain(bit + block * 13.0 + floor(time * (0.5 + 3.0 * own)) * step(0.80, own)));
                        set *= step(bit.x, 3.0 + 9.0 * own) * step(0.10, own);
                        float round_ = smoothstep(0.40, 0.26, length(f * vec2(1.0, 1.15)));
                        data = mix(0.15, set * round_ * (1.1 + shine), smoothstep(6.0, 2.0, taken));
                        white = 0.10;
                    }
                }
                vec3 own3 = hue(which);
                vec3 lit = own3 * 0.10 + mix(own3, vec3(1.0), white) * data + mix(own3, vec3(1.0), 0.35) * edge * 0.80;
                // The light of the floor on its foot.
                lit += vec3(0.02, 0.16, 0.30) * exp(-(q.y + half3.y) * 3.0);
                light += left * away * lit;
                first = min(first, enter);
                // What is behind it shows less through what is written on it.
                left *= 0.36 * (1.0 - 0.5 * min(data, 1.0));
                if (left < 0.03)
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
        vec2 off = abs(fract(on + 0.5) - 0.5), street = mod(floor(on + 0.5), ROUND);
        float width = max(0.012, wide * 0.7);
        vec2 trace = smoothstep(vec2(width * 1.6), vec2(width * 0.5), off) * min(1.0, 0.014 / width + 0.25);
        // Two thin ones beside it.
        trace += 0.45 * smoothstep(vec2(width * 1.4), vec2(width * 0.4), abs(off - 0.07)) * min(1.0, 0.010 / width);
        vec2 pace = vec2(grain(vec2(street.x, 5.0)), grain(vec2(street.y, 9.0)));
        vec2 pulse = fract(vec2(on.y, on.x) * 0.125 - time * (0.25 + 0.5 * pace) * sign(pace - 0.5) + pace * 7.0);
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

    // Traffic: beads of light along the street there and the one it crosses
    // next, both ways, on the right of each.
    vec2 near = floor(eye.xz / LEG + 0.5) * LEG;
    for (int i = 0; i < 6; ++i) {
        float n = float(i);
        bool cross_ = i > 2;
        float to = mod(n, 2.0) < 0.5 ? 1.0 : -1.0;
        // As seen along the street: across it, up, and on along it.
        vec3 e = cross_ ? vec3(eye.z - near.y, eye.y, eye.x) : vec3(eye.x - near.x, eye.y, eye.z);
        vec3 r = cross_ ? ray.zyx : ray;
        vec2 track = vec2(to * (cross_ ? -1.0 : 1.0) * (0.55 + 0.12 * n * 0.5), 0.20 + 0.42 * mod(n * 1.7, 1.3)) - e.xy;
        float t = dot(track, r.xy) / max(dot(r.xy, r.xy), 1e-5);
        if (t < 0.05 || t > 24.0)
            continue;
        float far = length(r.xy * t - track);
        float bead = fract((e.z + r.z * t) / 12.0 - to * time * (0.45 + 0.07 * n) + n * 0.37);
        bead = pow(to > 0.0 ? bead : 1.0 - bead, 14.0);
        float wide = max(0.011, t * pixel * 0.6);
        light += (r.z * to > 0.0 ? vec3(1.0, 0.28, 0.32) : vec3(0.75, 0.95, 1.0)) * bead * exp(-far * far / (wide * wide))
               * exp(-t * 0.10) * (t > first ? 0.25 : 1.0) * 1.4;
    }

    // Once in twelve streets, a minute and a half, something pops up ahead at
    // the crossing, on one of the first four as chance has it, so that more
    // than a minute lies between two of them: the logo in dots of light, or
    // words the code writes, each letter made of its characters. The three
    // take turns. The eye comes up to it and turns off to the left or the
    // right, as at every crossing.
    float shown = 0.0;
    float street = mod(leg, 480.0), twelve = floor(street / 12.0);
    bool here = street - twelve * 12.0 == floor(4.0 * grain(vec2(twelve, 268.0)));
    float turn = mod(twelve + floor(3.0 * grain(vec2(floor(twelve / 3.0), 275.0))), 3.0);
    float seconds = along * SECONDS;
    float since = seconds - 1.6 - 1.1 * grain(vec2(street, 91.0));
    float toward = dot(forward, ray.xz);
    // Until the eye has turned away from it.
    float closing = smoothstep(7.15, 6.85, seconds);
    if (here && since > 0.0 && closing > 0.0 && toward > 0.02) {
        bool words = turn < 1.5, curious = turn > 0.5;
        // Over the crossing's far side, clear of the towers.
        float t = dot(crossing + forward * (LEG + 1.0) - eye.xz, forward) / toward;
        vec3 hit = eye + ray * t;
        // It opens as a set's picture does, a line first, and closes so.
        vec2 open = vec2(smoothstep(0.0, 0.14, since), 0.02 + 0.98 * smoothstep(0.12, 0.34, since));
        open.y *= 1.0 + 0.10 * sin(min(max(since - 0.20, 0.0) * 14.0, 6.2832)) * exp(-max(since - 0.20, 0.0) * 5.0);
        open = max(open * vec2(smoothstep(0.0, 0.5, closing), 0.02 + 0.98 * smoothstep(0.4, 1.0, closing)), 0.001);
        vec2 on = vec2(dot(hit.xz - crossing, vec2(forward.y, -forward.x)), hit.y - (words ? 2.15 : 2.0)) / open;
        float there = (t > first ? 0.72 : 1.0) * smoothstep(0.0, 0.08, since);
        float wide = t * pixel * 0.95;
        vec2 room = words ? vec2(2.62, 2.12) : vec2(2.50, 0.62);
        vec2 within = room - abs(on);
        float inside = min(within.x, within.y);
        // The street is a shade darker behind it, with no edge to be seen.
        vec2 past = max(abs(on) - room * vec2(0.80, 0.70), 0.0);
        light *= 1.0 - 0.62 * there * exp(-dot(past, past) * 5.0);
        if (words && inside > 0.0) {
            // A character of the code is this wide and high.
            const vec2 LETTER = vec2(0.0905, 0.1255);
            vec2 dots = on / LETTER * vec2(1.0, -1.0) + vec2(26.5, 15.5);
            vec2 which = floor(dots), f = dots - which;
            bool in_ = which.x >= 0.0 && which.x < 53.0 && which.y >= 0.0 && which.y < 31.0;
            float ink = in_ ? step(0.5, texture(codeMap, (vec2(which.x, (curious ? 578.0 : 542.0) + which.y) + 0.5) / SHEET).r) : 0.0;
            // The letter it is in, counted from the first, and how long ago it was written.
            // A line of an even number of them stands half a letter in.
            float row = floor(which.y / 8.0);
            float place = which.x - 3.0 * (curious ? 1.0 - mod(row, 2.0) : step(0.5, row));
            float letter = row * 9.0 + floor(place / 6.0);
            float ago = since - 0.35 - 0.036 * letter;
            float written = in_ ? step(0.0, ago) : 0.0, now = written * exp(-max(ago, 0.0) * 5.0);
            // The code in the letters: every line runs on at its own pace.
            float own = grain(vec2(which.y, 77.0));
            float character = mod(which.x + 3.0 + floor(own * 60.0) + floor(time * (1.0 + 5.0 * own)) * step(0.55, own), 66.0);
            float text = code(vec2((66.0 + (character + f.x) * 6.0) / SHEET.x, (540.0 + (mod(which.y + 4.0, 4.0) + f.y) * 9.0) / SHEET.y),
                              wide / (LETTER.x / 6.0));
            float lit = ink * written;
            vec3 c = mix(vec3(1.0, 0.14, 0.52), vec3(1.0, 0.62, 0.22), clamp(which.y / 30.0, 0.0, 1.0));
            if (curious)
                c = mix(vec3(0.10, 0.80, 1.0), vec3(0.30, 1.0, 0.45), clamp(which.y / 30.0, 0.0, 1.0));
            c = mix(c, vec3(1.0), 0.75 * now);
            light = mix(light, c * (0.55 + 2.0 * text) * (1.0 + 1.2 * now), there * lit * 0.95);
            shown = there * lit;
            // The block where the next letter goes.
            if (in_ && letter == floor((since - 0.35) / 0.036) + 1.0 && mod(place, 6.0) < 5.0 && mod(which.y, 8.0) < 7.0)
                light = mix(light, vec3(1.6), there * 0.8);
        } else if (inside > 0.0) {
            const float PITCH = 0.112;
            vec2 dots = vec2(on.x / PITCH + 20.5, 3.5 - on.y / PITCH);
            vec2 which = floor(dots);
            float ink = logo(which);
            // They light up one after another.
            float lit0 = smoothstep(0.0, 0.25, since - 0.35 - 0.8 * grain(which));
            float r = length(fract(dots) - 0.5);
            float soft = min(0.5, wide / PITCH);
            vec3 c = ink < 1.5 ? mix(vec3(1.0, 0.16, 0.55), vec3(1.0, 0.72, 0.20), clamp(which.y / 6.0, 0.0, 1.0))
                   : ink < 2.5 ? vec3(1.0, 0.16, 0.12) : ink < 3.5 ? vec3(0.20, 0.36, 1.0) : vec3(0.12, 0.92, 0.32);
            float shine = 0.75 + 0.5 * exp(-pow((which.x - 60.0 * fract(time * 0.35) + 8.0) * 0.35, 2.0));
            float lamp = smoothstep(0.42 + soft, 0.42 - soft, r) * step(0.5, ink) * lit0;
            light = mix(light, c * shine * 2.1 + 0.22 * shine, lamp * there);
            shown = lamp * there;
            // The lit ones' glow in the air.
            vec2 beyond = max(abs(on) - vec2(2.2, 0.34), 0.0);
            light += there * vec3(0.40, 0.07, 0.24) * exp(-length(beyond) * 9.0) * 0.30 * smoothstep(0.35, 1.1, since)
                     * smoothstep(0.0, 0.25, inside);
        }
    }

    light = 1.0 - exp(-light * 1.45);
    float cover = 0.70;
    // The logo stands out more.
    cover += 0.25 * shown;
    fragColor = vec4(light * cover, cover) * qt_Opacity;
}
