// The screen saver (views/Components/ScreenSaver.qml): black over everything,
// OSD/OS's channel logo going round it, off its edges, as on a DVD player.
import { SW, SH } from "./screens.mjs";

// The logo and its height, 7% of the screen's; and how fast it goes at its
// slowest, across and down, in pixels a second: an eighth of the height.
export const LOGO = "img/logo-bug.svg", LOGO_HEIGHT = Math.round(SH * 0.07);
const SPEED = SH / 8;

export class Saver {
    // From a place and in a direction of its own each time, at 1 to 2.5
    // times that speed each way.
    constructor(random = Math.random) {
        this.at = [random(), random()];
        const speed = () => (random() > 0.5 ? 1 : -1) * (1 + random() * 1.5) * SPEED;
        this.v = [speed(), speed()];
        this.x = this.y = null;
        this.last = null;
    }

    // Moved on to `now` by the time since the last frame, a long one counted
    // as a tenth of a second; the logo `width` wide.
    step(now, width) {
        const room = [SW - width, SH - LOGO_HEIGHT];
        if (this.x === null)
            [this.x, this.y] = this.at.map((part, i) => part * room[i]);
        const dt = this.last === null ? 0 : Math.max(0, Math.min((now - this.last) / 1000, 0.1));
        this.last = now;
        const place = [this.x, this.y].map((from, i) => {
            const to = from + this.v[i] * dt;
            if (to > room[i])
                this.v[i] = -Math.abs(this.v[i]);
            else if (to < 0)
                this.v[i] = Math.abs(this.v[i]);
            return Math.max(0, Math.min(room[i], to));
        });
        [this.x, this.y] = place;
    }
}
