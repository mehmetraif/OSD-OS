// The Arcade module's Original screen in the preview: the games as a
// horizontal tree, as modules/arcade/views/Games.qml has them in
// Components/TreeBrowser. The open folders run left to right along a line
// through the middle of the tree (the spine), each one's rows above and below
// the one that leads on; every folder in the open one that is on the screen
// branches off to the right on a dotted line to as many of its own rows as
// there is room for, and the folder under the cursor once more, from each
// folder in it. Opening one leaves the others' branches where there is room
// for them, over and under its rows.
// ▲ ▼ move, ► or select open a folder, ◄ or back close it. The
// sizes, the timings and the way the branches are laid out are TreeBrowser's
// own (placeColumns(), placeStrip(), blockFor(), placeSide(), fillSide(),
// growSide(), fitLevel(), branchLevel(), besideLevel(), layoutBranches()).
import { SW, SH, measure, lineHeight, drawText, fillRect, elided, clipped, scrolled, screenMoving, drawAppBar,
         drawHelpLine, drawHintBar, drawSelection } from "./screens.mjs";

// TreeBrowser's layout.
const FONT_SIZE = SH * 0.0375;
export const ROW = SH * 0.05;
const LINE = Math.max(2, Math.round(SH * 0.0041667));
const PAD = SW * 0.009375, MAX_COLUMN = SW * 0.34375;
const TREE_BOTTOM = SH * 0.8333333;
const BRANCH_GAP = SW * 0.0625, GAP = BRANCH_GAP, LANE_STEP = 2 * LINE, MIN_BRANCH = SW * 0.1;
const ANCHOR_ROWS = 5, BRANCH_ROWS = 3, TIGHT_ROW = Math.round(ROW * 0.75);
const FAINT = 0.45;
// How long the cursor rests before the branches grow, how long they take to
// come in, a row to slide and the strip.
const REST = 180, FADE = 120, SLIDE = 140, STRIP = 160;
const outCubic = t => 1 - (1 - Math.min(1, t)) ** 3;

// The tree's folders, as ArcadeBackend::requestEntries() lists them for a
// folder of these games: what is played online and on the local network while
// their settings are on, the lists, Search, and the games by players, by
// decade and by maker. Nobody hosts a game; a few have been played and a few are favorites, so that
// the tree branches as it does on a device in use.
const RECENT = ["sf2", "pacman", "tmnt", "outrun"], FAVORITES = ["galaga", "dkong", "sf2"];
export function gamesTree(games, { online, lan }) {
    const folder = (name, path) => ({ name, path, isFolder: true });
    const game = g => ({
        name: g.description, path: `game:${g.set}`, game: g.set,
        detail: [g.year, g.maker, g.players === 1 ? "1 player" : `${g.players} players`, `${g.set}.zip`].join("\n"),
    });
    const byName = [...games].sort((a, b) => a.name.toLowerCase() < b.name.toLowerCase() ? -1 : 1);
    const places = {
        players: g => [g.players, g.players === 1 ? "1 Player" : `${g.players} Players`],
        years: g => [g.year.slice(0, 3) + "0s", g.year.slice(0, 3) + "0s"],
        makers: g => [g.maker, g.maker],
    };
    return path => {
        if (path === "top")
            return [...(online ? [folder("Online Games", "online")] : []), ...(lan ? [folder("LAN Games", "lan")] : []),
                    folder("Recently Played", "recent"), folder("Favorites", "favorites"),
                    { name: "Search", path: "search", kind: "search" }, folder("All Games", "all"),
                    folder("Players", "players"), folder("Years", "years"), folder("Makers", "makers")];
        if (path === "all")
            return byName.map(game);
        if (path === "recent" || path === "favorites")
            return (path === "recent" ? RECENT : FAVORITES).map(set => game(games.find(g => g.set === set)));
        if (path === "online")
            return [{ name: "No Games Online", path: "online/none", kind: "message",
                      detail: "No one in RetroArch's lobby hosts a game you have: host one from a game's options" },
                    { name: "RetroArch Lobby", path: "lobby", kind: "lobby",
                      detail: "Every game hosted in RetroArch's lobby, of every core, and what the lobby says of each" }];
        if (path === "lan")
            return [{ name: "No LAN Games", path: "lan/none", kind: "message",
                      detail: "No one on this network hosts a game you have: host one from a game's options" }];
        const [kind, place] = path.split("/");
        if (!places[kind])
            return [];
        if (place !== undefined)
            return byName.filter(g => String(places[kind](g)[0]) === place).map(game);
        const found = new Map(byName.map(places[kind]));
        return [...found].sort(([a], [b]) => a < b ? -1 : a > b ? 1 : 0).map(([id, name]) => folder(name, `${kind}/${id}`));
    };
}

export class Tree {
    // fetch(path): a folder's rows. measure(text): a row's width.
    // pane: where it has its place, { left, right, bottom, reserved }: the
    // columns' sides, the foot of its area and the room kept there.
    constructor(fetch, measure, pane) {
        this.trail = [{ path: "top", sel: 0, name: "" }];
        this.remembered = {};
        this.stripX = null;
        this.stripMove = null;
        this.slide = null;
        this.since = 0;
        this.fit(fetch, measure, pane, 0);
    }

    // Laid out again: other folders, letters or room. The folders open stay
    // open as far as they are still there.
    fit(fetch, measure, pane, now) {
        Object.assign(this, { fetch, measure, pane });
        this.listings = {};
        for (let i = 0; i < this.trail.length; ++i) {
            const at = this.trail[i], items = this.listing(at.path).items, next = this.trail[i + 1];
            const row = next ? items.findIndex(item => item.path === next.path) : -1;
            at.sel = row >= 0 ? row : Math.max(0, Math.min(at.sel, items.length - 1));
            if (next && row < 0)
                this.trail.length = i + 1;
        }
        this.relayout(now);
        this.stripMove = null;
    }

    get active() { return this.trail.length - 1; }
    get bandTop() { return -this.pane.spine; }
    get height() { return this.pane.bottom - this.pane.top - this.pane.reserved; }
    get bandBottom() { return this.height - this.pane.spine; }
    get folderName() { return this.active > 0 ? this.trail[this.active].name : ""; }
    get current() { return this.items()[this.trail[this.active].sel] || null; }
    items() { return this.listing(this.trail[this.active].path).items; }
    width(text) { return Math.ceil(this.measure(text.toUpperCase())); }

    listing(path) {
        const known = this.listings[path];
        if (known)
            return known;
        const items = this.fetch(path);
        const widest = items.length ? Math.max(...items.map(i => this.width(i.name))) : this.width("(empty)");
        return this.listings[path] = { items, leaf: !items.some(i => i.isFolder), width: Math.min(MAX_COLUMN, widest), full: widest };
    }

    // The columns side by side: a folder's keeps to two fifths of the room,
    // but the one beside a last one of games has what those leave it; the
    // last, when nothing in it branches, takes the room up to the right edge
    // for long names.
    placeColumns() {
        this.xs = [];
        this.ws = [];
        const whole = this.pane.right - this.pane.left, most = whole * 0.4;
        const last = this.listing(this.trail[this.active].path);
        let x = 0;
        this.trail.forEach((at, i) => {
            const l = this.listing(at.path);
            let w = l.width;
            if (!l.leaf)
                w = Math.min(w, i === this.active - 1 && last.leaf ? Math.max(most, whole - PAD - GAP - Math.min(last.full, whole)) : most);
            if (i === this.active && l.leaf) {
                const room = whole - PAD - (i > 0 ? this.ws[i - 1] + GAP : 0);
                w = Math.max(w, Math.min(l.full, room));
            }
            this.xs.push(x);
            this.ws.push(w);
            x += w + GAP;
        });
    }

    // The strip slid left as far as the branches need to be on the screen, at
    // the most until the open folder starts at the left edge. A folder left of
    // that edge isn't named.
    placeStrip(now) {
        const { left, right } = this.pane, i = this.active;
        const reach = Math.max(this.xs[i] + this.ws[i], this.branchRight);
        const x = Math.min(left, Math.max(left - this.xs[i], right - reach));
        if (this.stripX !== null && x !== this.stripX)
            this.stripMove = { from: this.stripAt(now), since: now };
        this.stripX = x;
        this.firstShown = this.xs.findIndex((from, k) => k === i || from + x >= left);
    }
    stripAt(now) {
        const move = this.stripMove;
        return move && now - move.since < STRIP ? move.from + (this.stripX - move.from) * outCubic((now - move.since) / STRIP)
                                                : this.stripX;
    }

    // The first of the `most` rows shown round row `at` of `count`.
    static windowStart(at, count, most) {
        return Math.max(0, Math.min(at - Math.floor(most / 2), count - most));
    }
    rememberedRow(path) {
        return Math.max(0, Math.min(this.remembered[path] || 0, this.listing(path).items.length - 1));
    }

    // A block of a folder's rows for a branch, `most` of them: with side 0, on
    // the spine, those round the row it was left on, at `offset`; above the
    // spine (-1) its last few, below it (1) its first, the one farthest from
    // the spine "…" where the list goes on.
    blockFor(path, side, most, widest = MAX_COLUMN) {
        const { items } = this.listing(path);
        if (!items.length)
            return { path, rows: [{ label: "(empty)" }], offset: 0, width: this.width("(empty)"), full: this.width("(empty)") };
        const at = side ? 0 : this.rememberedRow(path);
        const first = side ? (side < 0 ? Math.max(0, items.length - most) : 0) : Tree.windowStart(at, items.length, most);
        const rows = items.slice(first, first + most).map(item => ({ label: item.name, item }));
        if (side && most > 2 && items.length > most)
            rows[side < 0 ? 0 : most - 1] = { label: "…" };
        const full = Math.max(...rows.map(row => this.width(row.label)));
        return { path, rows, offset: at - first, width: Math.min(widest, full), full };
    }

    // Where a side's branches begin, in distances from the spine, nearest
    // first: each at its folder's row or as near to it as the one before
    // allows, past `edge` and up to `band`; and how many are off their
    // folder's row. null where they don't all fit.
    static placeSide(folders, edge, band, pitch, step) {
        const from = [];
        let moved = 0, limit = edge;
        for (const [i, { y, shown }] of folders.entries()) {
            const apart = i > 0 && folders[i - 1].shown > 1 ? pitch / 2 : 0;
            let at = Math.abs(y) - pitch / 2;
            if (at < limit + apart - 0.5) {
                ++moved;
                at = limit + (i === 0 ? pitch / 2 : apart);
                // A line that would end on another folder's row ends half a
                // row further out.
                const phase = (at + pitch / 2) % step;
                if (pitch === step && (phase < 1 || phase > step - 1))
                    at += step / 2;
            }
            limit = at + shown * pitch;
            if (limit > band + 0.5)
                return null;
            from.push(at);
        }
        return { from, moved };
    }

    // A side's branches with BRANCH_ROWS rows each where they fit, else one.
    static fillSide(folders, edge, band, pitch, step) {
        for (const most of [BRANCH_ROWS, 1]) {
            for (const folder of folders)
                folder.shown = Math.min(folder.count, most);
            const placed = Tree.placeSide(folders, edge, band, pitch, step);
            if (placed)
                return placed;
        }
        return null;
    }

    // The room left on a side to more rows of its folders, as long as that
    // moves none off its folder's row.
    static growSide(folders, placed, edge, band, pitch, step) {
        for (let grew = true; grew;) {
            grew = false;
            for (const folder of folders) {
                if (folder.shown >= folder.count)
                    continue;
                ++folder.shown;
                const next = Tree.placeSide(folders, edge, band, pitch, step);
                if (next && next.moved <= placed.moved) {
                    placed = next;
                    grew = true;
                } else {
                    --folder.shown;
                }
            }
        }
        return placed;
    }

    // How much each branch of a level shows: ANCHOR_ROWS of the folder on the
    // spine and at least one of every other, with the rows closer together,
    // and then fewer, where that doesn't fit; the room left filled.
    fitLevel(onSpine, above, below, step) {
        const count = onSpine ? Math.max(1, onSpine.count) : 1, at = onSpine ? this.rememberedRow(onSpine.path) : 0;
        const fitted = (most, pitch) => {
            const offset = at - Tree.windowStart(at, count, most);
            const up = (offset + 0.5) * pitch, down = (most - offset - 0.5) * pitch;
            if (up > 0.5 - this.bandTop || down > this.bandBottom + 0.5)
                return null;
            const fit = { most, pitch, up, down, above: Tree.fillSide(above, up, -this.bandTop, pitch, step),
                          below: Tree.fillSide(below, down, this.bandBottom, pitch, step) };
            return fit.above && fit.below ? fit : null;
        };
        let most = Math.min(count, ANCHOR_ROWS);
        let fit = fitted(most, ROW);
        while (!fit && most > 0)
            fit = fitted(most--, Math.min(TIGHT_ROW, step));
        const rows = () => [...above, ...below].reduce((sum, folder) => sum + folder.shown, 0);
        for (const kept = rows(); fit.most < count;) {
            const next = fitted(fit.most + 1, fit.pitch);
            if (!next || rows() < kept || next.above.moved + next.below.moved > fit.above.moved + fit.below.moved)
                break;
            fit = next;
        }
        fit = fitted(fit.most, fit.pitch);
        fit.above = Tree.growSide(above, fit.above, fit.up, -this.bandTop, fit.pitch, step);
        fit.below = Tree.growSide(below, fit.below, fit.down, this.bandBottom, fit.pitch, step);
        return fit;
    }

    // One level of branches from `parents` ({ path, y, end }, top to bottom,
    // step apart): the one on the spine keeps its row there, every other grows
    // away from it from its folder's row, its line turning in a lane of its
    // own. None for an empty folder off the spine.
    branchLevel(parents, laneLeft, x, room, step) {
        const level = { blocks: [], wires: [], width: 0, anchor: null, spine: null };
        const above = [], below = [];
        let onSpine = null;
        for (const p of parents) {
            p.count = this.listing(p.path).items.length;
            if (Math.abs(p.y) < 1) onSpine = p;
            else if (p.count && p.y < 0) above.unshift(p);
            else if (p.count) below.push(p);
        }
        const fit = this.fitLevel(onSpine, above, below, step), { pitch } = fit;
        if (onSpine) {
            const block = this.blockFor(onSpine.path, 0, fit.most);
            block.pitch = pitch;
            block.top = -(block.offset + 0.5) * pitch;
            level.anchor = block;
            level.blocks.push(block);
            level.spine = { x0: onSpine.end, y0: 0, x1: x - PAD, y1: 0, lane: -1 };
            level.wires.push(level.spine);
        }
        this.addSides(level, above, below, fit, laneLeft, x, MAX_COLUMN);
        for (const block of level.blocks) {
            block.x = x;
            block.width = Math.min(block.width, room);
            level.width = Math.max(level.width, block.width);
        }
        return level;
    }

    // A level's blocks over and under the spine, and the lines to them.
    addSides(level, above, below, fit, laneLeft, x, widest) {
        const { pitch } = fit;
        for (const [list, { from }, side] of [[above, fit.above, -1], [below, fit.below, 1]]) {
            const turning = [];
            list.forEach((p, i) => {
                const block = this.blockFor(p.path, side, p.shown, widest);
                block.pitch = pitch;
                block.top = side < 0 ? -from[i] - block.rows.length * pitch : from[i];
                level.blocks.push(block);
                const target = side * (from[i] + pitch / 2);
                const wire = { x0: p.end, y0: p.y, x1: x - PAD, y1: target, lane: -1 };
                level.wires.push(wire);
                if (Math.abs(target - p.y) >= 1)
                    turning.push(wire);
            });
            const lastLane = Math.max(0, Math.floor((x - laneLeft - 2 * PAD) / LANE_STEP) - 1);
            turning.forEach((wire, i) => { wire.lane = laneLeft + PAD + Math.min(turning.length - 1 - i, lastLane) * LANE_STEP; });
        }
    }

    // The folders of an open folder's column whose rows show, top to bottom.
    foldersShown(index) {
        const { path, sel } = this.trail[index], items = this.listing(path).items;
        const reach = Math.ceil(this.pane.spine / ROW) + 1, folders = [];
        for (let i = Math.max(0, sel - reach); i < Math.min(items.length, sel + reach + 1); ++i) {
            const y = (i - sel) * ROW;
            if (items[i].isFolder && y - ROW / 2 >= this.bandTop && y + ROW / 2 <= this.bandBottom)
                folders.push({ path: items[i].path, y,
                               end: this.xs[index] + Math.min(this.ws[index], this.width(items[i].name)) + (i === sel ? 2 : 1) * PAD });
        }
        return folders;
    }

    // The branches off the folders beside the open one of a column, over and
    // under the rows the next column shows: those there is room for, nearest
    // first. Their lines run in from the left where the column is off there.
    besideLevel(index) {
        const level = { blocks: [], wires: [] }, next = this.trail[index + 1], l = this.listing(next.path);
        const up = (next.sel + 0.5) * ROW, down = (Math.max(1, l.items.length) - next.sel - 0.5) * ROW;
        const above = [], below = [];
        for (const folder of this.foldersShown(index)) {
            folder.count = this.listing(folder.path).items.length;
            if (Math.abs(folder.y) >= 1 && folder.count)
                folder.y < 0 ? above.unshift(folder) : below.push(folder);
        }
        const over = pitch => Tree.fillSide(above, up, -this.bandTop, pitch, ROW);
        const under = pitch => Tree.fillSide(below, down, this.bandBottom, pitch, ROW);
        const fitted = pitch => {
            const a = over(pitch), b = under(pitch);
            return a && b ? { pitch, above: a, below: b } : null;
        };
        let fit = fitted(ROW) || fitted(TIGHT_ROW);
        while (!fit) {
            if (!over(TIGHT_ROW)) above.pop();
            if (!under(TIGHT_ROW)) below.pop();
            fit = fitted(TIGHT_ROW);
        }
        fit.above = Tree.growSide(above, fit.above, up, -this.bandTop, fit.pitch, ROW);
        fit.below = Tree.growSide(below, fit.below, down, this.bandBottom, fit.pitch, ROW);
        const x = this.xs[index + 1];
        this.addSides(level, above, below, fit, this.xs[index] + this.ws[index], x, this.ws[index + 1]);
        for (const block of level.blocks)
            Object.assign(block, { x, faint: true });
        for (const wire of level.wires) {
            wire.faint = true;
            if (index < this.firstShown)
                Object.assign(wire, { x0: Math.min(this.xs[index], -this.stripX), y0: wire.y1, lane: -1 });
        }
        return level;
    }

    // besideLevel() for the open folders but the last. moved: the cursor
    // moved, and a block that makes way for the rows goes with them.
    layoutBeside(moved, now) {
        const levels = this.trail.slice(1).map((_, i) => i >= this.firstShown - 1 ? this.besideLevel(i) : { blocks: [], wires: [] });
        const near = block => block.top < 0 ? block.top + block.rows.length * block.pitch : block.top;
        const before = moved ? this.beside.blocks : [];
        this.beside = { blocks: levels.flatMap(level => level.blocks), wires: levels.flatMap(level => level.wires), since: now };
        for (const block of this.beside.blocks) {
            const was = before.find(b => b.path === block.path && b.x === block.x), shift = was ? near(was) - near(block) : 0;
            block.shift = Math.abs(shift) < 2 * ROW ? shift : 0;
        }
        this.widenBeside(moved ? before : null);
    }

    // Those in the room there is for each: as wide as the column they are in,
    // and on past it where nothing is to the right of them. were: those before
    // the cursor moved, whose widths hold until its new place's branches come.
    widenBeside(were) {
        const growing = were && !this.listing(this.trail[this.active].path).leaf;
        const others = [...this.beside.blocks, ...(growing ? [] : this.blocks)], lines = [...this.beside.wires, ...(growing ? [] : this.wires)];
        for (const block of this.beside.blocks) {
            const least = this.ws[this.xs.indexOf(block.x)];
            let most = Math.max(least, this.freeRight(block, others, lines) - block.x);
            if (growing) {
                const was = were.find(b => b.path === block.path && b.x === block.x);
                most = Math.min(most, was ? Math.max(least, was.width) : least);
            }
            block.width = Math.min(block.full, most);
        }
    }
    // How far right a block's rows can go: to the first row, block or line
    // there is at their height.
    freeRight(block, others, lines) {
        const { top } = block, foot = top + block.rows.length * block.pitch;
        const within = (a, b, by) => Math.max(a, b) > top - by && Math.min(a, b) < foot + by;
        let right = this.pane.right - this.stripX;
        this.trail.forEach(({ path, sel }, k) => {
            if (this.xs[k] > block.x && within(-(sel + 0.5) * ROW, (this.listing(path).items.length - sel - 0.5) * ROW, -1))
                right = Math.min(right, this.xs[k] - 2 * PAD);
        });
        for (const other of others) {
            if (other.x > block.x && within(other.top, other.top + other.rows.length * other.pitch, -1))
                right = Math.min(right, other.x - 2 * PAD);
        }
        for (const wire of lines) {
            if (wire.x1 > block.x && within(wire.y0, wire.y1, LINE))
                right = Math.min(right, (wire.lane >= 0 && !within(wire.y0, wire.y0, LINE) ? wire.lane : wire.x0) - PAD);
        }
        return right;
    }

    // The branches off the open folder, a level from each folder whose row
    // shows and a second from the folder under the cursor's. stripFixed:
    // the strip stays where it is.
    layoutBranches(stripFixed, now) {
        const { left, right } = this.pane;
        const { path, sel } = this.trail[this.active];
        const items = this.listing(path).items;
        const colX = this.xs[this.active], colW = this.ws[this.active];
        let parents = this.foldersShown(this.active);
        const reachRight = stripFixed ? right - this.stripX : colX + right - left;
        const x1 = colX + colW + BRANCH_GAP;
        if (reachRight - x1 < MIN_BRANCH)
            parents = [];
        // The room halved where the folder under the cursor branches on.
        const twoLevels = items[sel] && items[sel].isFolder && !this.listing(items[sel].path).leaf;
        const first = this.branchLevel(parents, colX + colW, x1,
                                       twoLevels ? (reachRight - x1 - BRANCH_GAP) / 2 : reachRight - x1, ROW);
        this.blocks = [...first.blocks];
        this.wires = [...first.wires];
        this.branchRight = first.blocks.length ? x1 + first.width : 0;
        const x2 = x1 + first.width + BRANCH_GAP, a = first.anchor;
        if (a && reachRight - x2 >= MIN_BRANCH) {
            const next = a.rows.flatMap((row, k) => !row.item || !row.item.isFolder ? [] : [{
                path: row.item.path, y: a.top + (k + 0.5) * a.pitch, end: x1 + Math.min(a.width, this.width(row.label)) + PAD }]);
            const second = this.branchLevel(next, x1 + first.width, x2, reachRight - x2, a.pitch);
            this.blocks.push(...second.blocks);
            this.wires.push(...second.wires);
            if (second.blocks.length)
                this.branchRight = x2 + second.width;
        }
        for (const block of this.blocks)
            block.faint = block !== first.anchor;
        if (!stripFixed)
            this.placeStrip(now);
        // One whose right is free goes on there.
        for (const block of first.blocks) {
            if (block !== a)
                block.width = Math.min(block.full, Math.max(block.width, this.freeRight(block, this.blocks, this.wires) - block.x));
        }
        for (const wire of this.wires)
            wire.faint = wire !== first.spine;
    }

    relayout(now) {
        this.placeColumns();
        this.layoutBranches(false, now);
        this.layoutBeside(false, now);
        this.slide = null;
        this.since = now;
        this.restedAt = null;
        if (!this.branched)
            this.grownAt = now;
        this.branched = true;
    }

    // A key: whether it is the tree's; "leave" for back at its top.
    key(name, now) {
        const at = this.trail[this.active], items = this.items();
        if (name === "ArrowUp" || name === "ArrowDown") {
            if (!items.length)
                return true;
            const delta = name === "ArrowUp" ? -1 : 1, sel = (at.sel + delta + items.length) % items.length;
            // A row at a time slides; round the end it jumps.
            this.slide = Math.abs(sel - at.sel) === 1 ? { from: sel - at.sel, since: now } : null;
            at.sel = this.remembered[at.path] = sel;
            this.since = now;
            // New branches once the cursor rests.
            this.branched = false;
            this.restedAt = now;
            // Those beside the folder open stay, over and under its rows.
            this.layoutBeside(true, now);
            return true;
        }
        const item = this.current;
        if (name === "ArrowRight" || name === "Enter") {
            if (item && item.isFolder) {
                this.trail.push({ path: item.path, sel: this.remembered[item.path] || 0, name: item.name });
                this.relayout(now);
            }
            return true;
        }
        if (name === "ArrowLeft" || name === "Escape" || name === "Backspace") {
            if (this.active === 0)
                return name === "ArrowLeft" ? true : "leave";
            this.trail.pop();
            this.relayout(now);
            return true;
        }
        return false;
    }

    // What there is to draw at `now`: the strip's place, the columns' rows,
    // the spine on from each, the branches and how far they have come in;
    // moving while any of it is on its way. In the tree's own coordinates,
    // y from its top. held: all of it where it comes to rest, at once.
    at(now, held = false) {
        if (held)
            this.slide = this.stripMove = null;
        if (!this.branched && (held || now - this.restedAt >= REST)) {
            this.layoutBranches(true);
            this.widenBeside(null);
            this.branched = true;
            this.grownAt = now;
        }
        if (held)
            this.grownAt = -Infinity;
        const along = held ? 1 : Math.min(1, (now - this.beside.since) / SLIDE);
        const slide = this.slide ? this.slide.from * (1 - outCubic((now - this.slide.since) / SLIDE)) : 0;
        const grown = this.branched ? Math.min(1, (now - this.grownAt) / FADE) : 0;
        const reach = Math.ceil(this.pane.spine / ROW) + 1;
        const columns = this.trail.map((at, i) => {
            const items = this.listing(at.path).items, active = i === this.active, collapsed = i < this.firstShown;
            const rows = [];
            for (let r = -reach; r <= reach && !collapsed; ++r) {
                const rest = this.pane.spine - ROW / 2 + r * ROW;
                if (items[at.sel + r] && rest >= 0 && rest + ROW <= this.height)
                    rows.push({ label: items[at.sel + r].name, y: rest + (active ? slide * ROW : 0), cursor: active && r === 0 });
            }
            const start = collapsed ? 0 : Math.min(this.ws[i], this.width(items[at.sel] ? items[at.sel].name : "")) + PAD;
            return { x: this.xs[i], width: this.ws[i], rows, empty: active && !items.length,
                     // The spine on to the next column, short of its cursor.
                     line: active || !items.length ? null
                         : { x: start, joins: i + 1 < this.firstShown, to: this.ws[i] + GAP } };
        });
        return { x: this.stripAt(now), columns, blocks: grown > 0 ? this.blocks : [], wires: grown > 0 ? this.wires : [], grown,
                 beside: this.beside.blocks.map(block => ({ ...block, top: block.top + block.shift * (1 - outCubic(along)) })),
                 besideWires: this.beside.wires,
                 moving: !this.branched || grown < 1 || (along < 1 && this.beside.blocks.some(block => block.shift)) || Math.abs(slide) > 0.001
                         || (!!this.stripMove && now - this.stripMove.since < STRIP) };
    }
}

// The branches' dotted lines, on a checkerboard of the line's width: `dot` is
// called with each dot's place, its middle row the spine's.
export function eachDot(wires, spine, height, dot) {
    const c = LINE, oy = spine - c / 2;
    const dots = (gx0, gx1, gy0, gy1, every) => {
        for (let gx = Math.min(gx0, gx1); gx <= Math.max(gx0, gx1); ++gx)
            for (let gy = Math.max(Math.min(gy0, gy1), Math.floor(-oy / c));
                 gy <= Math.min(Math.max(gy0, gy1), Math.ceil((height - oy) / c)); ++gy)
                if ((gx + gy) % every === 0)
                    dot(gx * c, gy * c + oy, c);
    };
    for (const w of wires) {
        const gy0 = Math.round(w.y0 / c), gy1 = Math.round(w.y1 / c);
        const gx0 = Math.ceil(w.x0 / c), gx1 = Math.floor(w.x1 / c) - 1;
        // A faint branch's line: half its dots.
        const every = w.faint ? 4 : 2;
        if (w.lane < 0) {
            dots(gx0, gx1, gy0, gy0, every);
            continue;
        }
        let lane = Math.round(w.lane / c);
        if ((lane + gy0) % 2 !== 0)
            lane += 1;
        dots(gx0, lane, gy0, gy0, every);
        dots(lane, lane, gy0, gy1, every);
        dots(lane, gx1, gy1, gy1, every);
    }
}

// The tree's place in the view: between the title bar and the hint bar, or
// with the Title Bar off from the content box's top and with the Hint Bar off
// down to its foot, short of the help line while it shows; and its spine, the
// line through its middle with both bars at the foot, from its top.
const helpY = look => SH - SH * 0.0583333 - (look.hintBar ? SH * 0.1583333 : SH * 0.1041667);
export function treePane(look) {
    const bottom = look.hintBar ? TREE_BOTTOM : SH * 0.8958333;
    const top = look.titleBar ? SH * 0.2083333 : SH * 0.11875;
    return { left: SW * 0.115625 + PAD, right: SW * 0.884375 - PAD, top, bottom, spine: Math.round((TREE_BOTTOM - top) / 2),
             reserved: look.helpLine ? bottom - helpY(look) : 0 };
}
export const rowWidth = ctx => text => measure(ctx, FONT_SIZE, text);

// The Original screen: the title bar with the open folder's name, the tree,
// what the row under the cursor is, and what the keys do there. Whether the
// tree is on its way somewhere, and the selected row's box.
export function drawTree(ctx, look, assets, tree, now, held) {
    screenMoving(false);
    if (look.titleBar)
        drawAppBar(ctx, look, assets, SW * 0.125, SH * 0.125, "Arcade", tree.folderName, "img/arcade.svg");
    const { top, spine } = tree.pane;
    const view = tree.at(now, held);
    const elapsed = now - tree.since;
    const letters = (text, x, y, color) => drawText(ctx, text, x, y + (ROW - lineHeight(FONT_SIZE)) / 2, FONT_SIZE, color);
    let box = null;
    clipped(ctx, 0, top, SW, tree.height, () => {
        for (const column of view.columns) {
            const x = view.x + column.x;
            for (const row of column.rows) {
                const y = top + row.y, label = row.label.toUpperCase(), full = tree.width(row.label);
                if (!row.cursor) {
                    letters(elided(ctx, FONT_SIZE, label, column.width, true), x, y, look.primary);
                    continue;
                }
                box = { x: x - PAD, y, w: Math.min(full, column.width) + 2 * PAD, h: ROW };
                drawSelection(ctx, look, assets, box.x, box.y, box.w, box.h);
                // The cursor's name whole, scrolled through where it is too
                // long for its column.
                const over = column.width - full;
                clipped(ctx, x, y, column.width, ROW, () => letters(label, x + (over < 0 ? scrolled(elapsed, over) : 0), y, look.surface));
            }
            if (column.empty)
                letters("(EMPTY)", x, top + spine - ROW / 2, look.primary);
            if (column.line) {
                const { x: start, to, joins } = column.line;
                fillRect(ctx, x + start, top + spine - LINE / 2, Math.max(0, to - (joins ? 0 : PAD) - start), LINE, look.primary);
            }
        }
        // The branches off the folders beside the open ones, and those off the
        // folder open, as far as they have come in.
        for (const [wires, blocks, grown] of [[view.besideWires, view.beside, 1], [view.wires, view.blocks, view.grown]]) {
            ctx.globalAlpha = grown;
            ctx.fillStyle = look.primary;
            eachDot(wires, spine, tree.height, (x, y, size) => ctx.fillRect(Math.round(view.x + x), top + y, size, size));
            for (const block of blocks) {
                ctx.globalAlpha = grown * (block.faint ? FAINT : 1);
                block.rows.forEach((row, i) => {
                    // Its rows may be closer together than the columns'.
                    const y = spine + block.top + i * block.pitch + (block.pitch - ROW) / 2;
                    letters(elided(ctx, FONT_SIZE, row.label.toUpperCase(), block.width), view.x + block.x, top + y, look.primary);
                });
            }
        }
        ctx.globalAlpha = 1;
    });
    const entry = tree.current || {};
    if (look.helpLine) {
        drawHelpLine(ctx, look, entry.detail || (entry.kind === "search" ? "Find a game by its name"
                                                                         : "Games folder: /media/OSD-OS/Games/Arcade"),
                     SW * 0.125, helpY(look), SW * 0.75, elapsed);
    }
    if (look.hintBar) {
        const select = { message: "", search: " [ENTER]:SEARCH" }[entry.kind] ?? (entry.game ? " [ENTER]:PLAY" : " [ENTER]:OPEN");
        drawHintBar(ctx, look, assets, "[ESC]:BACK " + (entry.game ? "[▲▼◄]:NAVIGATE [►]:OPTIONS" : "[▲▼◄►]:NAVIGATE") + select);
    }
    return { box, sliding: view.moving };
}
