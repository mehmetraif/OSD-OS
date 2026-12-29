// The Arcade module's Original screen in the preview: the games as a
// horizontal tree, as modules/arcade/views/Games.qml has them in
// Components/TreeBrowser. The open folders run left to right along a line
// through the middle of the tree (the spine), each one's rows above and below
// the one that leads on; every folder in the open one branches off to the
// right on a dotted line to a few of its own rows, and the folder under the
// cursor once more, from each folder in it. ▲ ▼ move, ► or select open a
// folder, ◄ or back close it. The sizes, the timings and the way the branches
// are laid out are TreeBrowser's own (placeColumns(), placeStrip(),
// blockFor(), branchLevel(), layoutBranches()).
import { SW, SH, measure, lineHeight, drawText, fillRect, elided, clipped, scrolled, screenMoving, drawAppBar,
         drawHelpLine, drawHintBar, drawSelection } from "./screens.mjs";

// TreeBrowser's layout.
const FONT_SIZE = SH * 0.0375;
export const ROW = SH * 0.05;
const LINE = Math.max(2, Math.round(SH * 0.0041667));
const GAP = SW * 0.046875, PAD = SW * 0.009375, MAX_COLUMN = SW * 0.34375;
const TREE_BOTTOM = SH * 0.8333333;
const BRANCH_GAP = SW * 0.0625, LANE_STEP = 2 * LINE, MIN_BRANCH = SW * 0.1, BLOCK_GAP = Math.round(ROW / 2);
const ANCHOR_ROWS = 5, BRANCH_ROWS = 3;
const FAINT = 0.45;
// How long the cursor rests before the branches grow, how long they take to
// come in, a row to slide and the strip.
const REST = 180, FADE = 120, SLIDE = 140, STRIP = 160;
const outCubic = t => 1 - (1 - Math.min(1, t)) ** 3;

// The tree's folders, as ArcadeBackend::requestEntries() lists them for a
// folder of these games: what is played online and on the local network while
// their settings are on, the lists, Search, and the games by players, by
// decade and by maker. null: not worth listing for a glance (All Games').
// Nobody hosts a game; a few have been played and a few are favorites, so that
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
    return (path, glance = false) => {
        if (path === "top")
            return [...(online ? [folder("Online Games", "online")] : []), ...(lan ? [folder("LAN Games", "lan")] : []),
                    folder("Recently Played", "recent"), folder("Favorites", "favorites"),
                    { name: "Search", path: "search", kind: "search" }, folder("All Games", "all"),
                    folder("Players", "players"), folder("Years", "years"), folder("Makers", "makers")];
        if (path === "all")
            return glance ? null : byName.map(game);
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
    // fetch(path, glance): a folder's rows. measure(text): a row's width.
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

    listing(path, glance = false) {
        const known = this.listings[path];
        if (known && !(known.glanced && !glance))
            return known;
        const items = this.fetch(path, glance);
        const widest = items === null ? this.width("loading…") : items.length ? Math.max(...items.map(i => this.width(i.name)))
                                                                              : this.width("(empty)");
        return this.listings[path] = { items: items || [], glanced: items === null, leaf: !(items || []).some(i => i.isFolder),
                                       width: Math.min(MAX_COLUMN, widest), full: widest };
    }

    // The columns side by side: the last, when nothing in it branches, takes
    // the room up to the right edge for long names.
    placeColumns() {
        this.xs = [];
        this.ws = [];
        let x = 0;
        this.trail.forEach((at, i) => {
            const l = this.listing(at.path);
            let w = l.width;
            if (i === this.active && l.leaf) {
                const room = this.pane.right - this.pane.left - PAD - (i > 0 ? this.ws[i - 1] + GAP : 0);
                w = Math.max(w, Math.min(l.full, room));
            }
            this.xs.push(x);
            this.ws.push(w);
            x += w + GAP;
        });
    }

    // The strip slid so that the folder before the open one starts at the
    // left edge, or the open one where that would push the branches off the
    // right.
    placeStrip(now) {
        const { left, right } = this.pane, i = this.active;
        const reach = Math.max(this.xs[i] + this.ws[i], this.branchRight);
        const parentAtEdge = left - (i > 0 ? this.xs[i - 1] : 0);
        const x = reach + parentAtEdge <= right ? parentAtEdge : left - this.xs[i];
        if (this.stripX !== null && x !== this.stripX)
            this.stripMove = { from: this.stripAt(now), since: now };
        this.stripX = x;
        this.firstShown = i > 0 && x !== parentAtEdge ? i : Math.max(0, i - 1);
    }
    stripAt(now) {
        const move = this.stripMove;
        return move && now - move.since < STRIP ? move.from + (this.stripX - move.from) * outCubic((now - move.since) / STRIP)
                                                : this.stripX;
    }

    // A block of a folder's rows for a branch: five round the row it was left
    // on, or with around < 0 its first few, the last of them "…" where there
    // are more; null for an empty folder off the spine.
    blockFor(path, around) {
        const l = this.listing(path, true), items = l.items;
        let rows, offset = 0;
        if (!items.length) {
            if (around < 0)
                return null;
            rows = [{ label: l.glanced ? "…" : "(empty)" }];
        } else if (around >= 0) {
            const at = Math.min(around, items.length - 1);
            const first = Math.max(0, Math.min(at - Math.floor(ANCHOR_ROWS / 2), items.length - ANCHOR_ROWS));
            rows = items.slice(first, first + ANCHOR_ROWS).map(item => ({ label: item.name, item }));
            offset = at - first;
        } else {
            rows = items.slice(0, items.length > BRANCH_ROWS ? BRANCH_ROWS - 1 : items.length).map(item => ({ label: item.name, item }));
            if (items.length > BRANCH_ROWS)
                rows.push({ label: "…" });
        }
        const widest = Math.max(l.glanced ? MAX_COLUMN : 0, ...rows.map(row => this.width(row.label)));
        return { rows, offset, width: Math.min(MAX_COLUMN, widest) };
    }

    // One level of branches from `parents` ({ path, y, end }, top to
    // bottom): the one on the spine keeps its row there, every other grows
    // away from it from its folder's row, its line turning in a lane of its
    // own.
    branchLevel(parents, laneLeft, x, room) {
        const level = { blocks: [], wires: [], width: 0, anchor: null, spine: null };
        let top = -ROW / 2, bottom = ROW / 2;
        const above = [], below = [];
        for (const p of parents) {
            if (Math.abs(p.y) >= 1) {
                if (p.y < 0) above.unshift(p); else below.push(p);
                continue;
            }
            const block = this.blockFor(p.path, this.remembered[p.path] || 0);
            block.top = top = -(block.offset + 0.5) * ROW;
            bottom = top + block.rows.length * ROW;
            level.anchor = block;
            level.blocks.push(block);
            level.spine = { x0: p.end, y0: 0, x1: x - PAD, y1: 0, lane: -1 };
            level.wires.push(level.spine);
        }
        for (const [list, up] of [[above, true], [below, false]]) {
            let limit = up ? top - BLOCK_GAP : bottom + BLOCK_GAP;
            const turning = [];
            for (const p of list) {
                const block = this.blockFor(p.path, -1);
                if (!block)
                    continue;
                const h = block.rows.length * ROW;
                block.top = up ? Math.min(p.y + ROW / 2, limit) - h : Math.max(p.y - ROW / 2, limit);
                let target = up ? block.top + h - ROW / 2 : block.top + ROW / 2;
                // A line that would end on another row's height ends half a
                // row further out.
                const phase = ((target % ROW) + ROW) % ROW;
                if (Math.abs(target - p.y) >= 1 && (phase < 1 || phase > ROW - 1)) {
                    const shift = up ? -ROW / 2 : ROW / 2;
                    block.top += shift;
                    target += shift;
                }
                if (block.top < this.bandTop || block.top + h > this.bandBottom)
                    break;
                limit = up ? block.top - BLOCK_GAP : block.top + h + BLOCK_GAP;
                level.blocks.push(block);
                const wire = { x0: p.end, y0: p.y, x1: x - PAD, y1: target, lane: -1 };
                level.wires.push(wire);
                if (Math.abs(target - p.y) >= 1)
                    turning.push(wire);
            }
            const lastLane = Math.max(0, Math.floor((x - laneLeft - 2 * PAD) / LANE_STEP) - 1);
            turning.forEach((wire, i) => { wire.lane = laneLeft + PAD + Math.min(turning.length - 1 - i, lastLane) * LANE_STEP; });
        }
        for (const block of level.blocks) {
            block.x = x;
            block.width = Math.min(block.width, room);
            level.width = Math.max(level.width, block.width);
        }
        return level;
    }

    // The branches off the open folder, a level from each folder near enough
    // to show and a second from the folder under the cursor's. stripFixed:
    // the strip stays where it is.
    layoutBranches(stripFixed) {
        const { left, right } = this.pane;
        const { path, sel } = this.trail[this.active];
        const items = this.listing(path).items;
        const colX = this.xs[this.active], colW = this.ws[this.active];
        const reach = Math.ceil(this.pane.spine / ROW) + 1;
        let parents = [];
        for (let i = Math.max(0, sel - reach); i < Math.min(items.length, sel + reach + 1); ++i) {
            if (items[i].isFolder)
                parents.push({ path: items[i].path, y: (i - sel) * ROW,
                               end: colX + Math.min(colW, this.width(items[i].name)) + (i === sel ? 2 : 1) * PAD });
        }
        const reachRight = stripFixed ? right - this.stripX : colX + right - left;
        const x1 = colX + colW + BRANCH_GAP;
        if (reachRight - x1 < MIN_BRANCH)
            parents = [];
        const first = this.branchLevel(parents, colX + colW, x1, reachRight - x1);
        this.blocks = [...first.blocks];
        this.wires = [...first.wires];
        this.branchRight = first.blocks.length ? x1 + first.width : 0;
        const x2 = x1 + first.width + BRANCH_GAP, a = first.anchor;
        if (a && reachRight - x2 >= MIN_BRANCH) {
            const next = a.rows.flatMap((row, k) => !row.item || !row.item.isFolder ? [] : [{
                path: row.item.path, y: a.top + (k + 0.5) * ROW, end: x1 + Math.min(a.width, this.width(row.label)) + PAD }]);
            const second = this.branchLevel(next, x1 + first.width, x2, reachRight - x2);
            this.blocks.push(...second.blocks);
            this.wires.push(...second.wires);
            if (second.blocks.length)
                this.branchRight = x2 + second.width;
        }
        for (const block of this.blocks)
            block.faint = block !== first.anchor;
        for (const wire of this.wires)
            wire.faint = wire !== first.spine;
    }

    relayout(now) {
        this.placeColumns();
        this.layoutBranches(false);
        this.placeStrip(now);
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
            this.branched = true;
            this.grownAt = now;
        }
        if (held)
            this.grownAt = -Infinity;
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
                 moving: !this.branched || grown < 1 || Math.abs(slide) > 0.001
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
        // The branches, as far as they have come in.
        ctx.globalAlpha = view.grown;
        ctx.fillStyle = look.primary;
        eachDot(view.wires, spine, tree.height, (x, y, size) => ctx.fillRect(Math.round(view.x + x), top + y, size, size));
        for (const block of view.blocks) {
            ctx.globalAlpha = view.grown * (block.faint ? FAINT : 1);
            block.rows.forEach((row, i) => {
                const y = spine + block.top + i * ROW;
                if (y >= 0 && y + ROW <= tree.height)
                    letters(elided(ctx, FONT_SIZE, row.label.toUpperCase(), block.width), view.x + block.x, top + y, look.primary);
            });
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
