-- Screen saver for OSD/OS: bounces the OSD/OS logo across a solid black
-- background when the video has been paused longer than the configured timeout.
--
-- Loaded by --script= only when screensaver_timeout is a number of seconds,
-- not "OFF".
-- Uses the same ASS-overlay technique as mpv-media-keys.lua's volume bar.
-- Dismiss keys are consumed, matching the app-shell overlay: the first press
-- only wakes the screen saver, the next press acts normally.

local assdraw = require("mp.assdraw")
-- The key flushing the OSD/OS scripts share, from this file's own folder
-- (see osdos-osd.lua for why so).
local osd = dofile((debug.getinfo(1, "S").source:match("^@(.*[/\\])") or "") .. "osdos-osd.lua")

-- Raw script-opts key (same convention as mpv-osc.lua's transcode-offset);
-- mp.options.read_options would instead expect a "screensaver-" prefix.
local timeout_sec = tonumber(mp.get_opt("screensaver_timeout") or "60") or 60
-- The logo's speed, in screen heights a second, across as down (a quarter:
-- two pixels a 60th of a second on 480 lines). It moves by the time each
-- step took, so it goes as fast on a slower machine, or one whose timer
-- fires less often, as on a faster one, and at any number of lines.
local SPEED = 0.25

-- ─── logo ─────────────────────────────────────────────────────────────────────
-- Vector copy of assets/images/logo.svg (44x24 units, straight segments only,
-- filled white) so the mpv screen saver bounces the same mark as the QML one.
-- Subpath windings alternate, so the mask cutout and the shape inside it render
-- as hole / fill under both the even-odd and nonzero fill rules.
local LOGO_UNITS_W, LOGO_UNITS_H = 44, 24
local LOGO_SUBPATHS = {
    { 44,0, 44,24, 0,24, 0,0 },
    { 8,15.5, 8,17.5, 10,17.5, 10,19.5, 34,19.5, 34,17.5, 36,17.5, 36,15.5,
      38,15.5, 38,8.5, 36,8.5, 36,6.5, 34,6.5, 34,4.5, 28,4.5, 28,6.5,
      26,6.5, 26,8.5, 24,8.5, 24,15.5, 26,15.5, 26,17.5, 18,17.5, 18,15.5,
      20,15.5, 20,8.5, 18,8.5, 18,6.5, 16,6.5, 16,4.5, 10,4.5, 10,6.5,
      8,6.5, 8,8.5, 6,8.5, 6,15.5 },
    { 27,13.535, 26,13.535, 26,10.035, 27,10.035, 27,9.035, 28,9.035,
      28,8.035, 29,8.035, 29,7.035, 33,7.035, 33,8.035, 34,8.035,
      34,9.035, 35,9.035, 35,10.035, 36,10.035, 36,13.535, 35,13.535,
      35,14.536, 34,14.536, 34,15.535, 33,15.535, 33,16.535, 29,16.535,
      29,15.535, 28,15.535, 28,14.536, 27,14.536 },
}

-- Build the ASS drawing string at a pixel scale across and down, origin 0,0
-- (\pos moves it)
local function logo_drawing(sx, sy)
    local parts = {}
    for _, sp in ipairs(LOGO_SUBPATHS) do
        for i = 1, #sp, 2 do
            parts[#parts + 1] = string.format("%s%.1f %.1f",
                i == 1 and "m " or "l ", sp[i] * sx, sp[i + 1] * sy)
        end
    end
    return table.concat(parts, " ")
end

-- ─── state ───────────────────────────────────────────────────────────────────
local ss_active   = false
local paused_sec  = 0
local x, y   = 20, 20
local vx, vy = 0, 0
-- When the last step was taken (mp.get_time()), nil before the first.
local last_step = nil
-- Set at activation: logo sized to a tenth of the OSD's width, drawing
-- pre-scaled to pixels.
local logo_w, logo_h = 0, 0
local logo_path = ""

-- ─── forward declarations ─────────────────────────────────────────────────────
local activate, dismiss, anim_timer

-- ─── ASS overlay ──────────────────────────────────────────────────────────────
local overlay = mp.create_osd_overlay("ass-events")

-- ─── draw full frame ─────────────────────────────────────────────────────────
local function draw_frame(w, h, tx, ty)
    local a = assdraw.ass_new()
    -- Solid black background covering the entire OSD area
    a:new_event()
    a:pos(0, 0)
    a:append(string.format(
        "{\\bord0\\shad0\\1c&H000000&\\1a&H00&\\p1}m 0 0 l %d 0 l %d %d l 0 %d{\\p0}",
        w, w, h, h
    ))
    -- Bouncing logo on top
    a:new_event()
    a:append(string.format(
        "{\\an7\\pos(%.2f,%.2f)\\bord0\\shad0\\1c&HFFFFFF&\\p1}%s{\\p0}",
        math.floor(tx), math.floor(ty), logo_path
    ))
    overlay.res_x = w
    overlay.res_y = h
    overlay.data  = a.text
    overlay:update()
end

-- ─── key bindings ─────────────────────────────────────────────────────────────
-- Any key a user would press while interacting with mpv playback should wake
-- the screen saver, matching the menu-side overlay's "any key dismisses"
-- behavior (Main.qml). Includes both navigation keys and the HID media-key
-- names mpv-media-keys.lua binds (PLAYPAUSE etc.) — otherwise e.g. a hardware
-- Play press falls straight through to mpv-media-keys.lua and resumes playback
-- behind the still-active screen saver. Every key OSD/OS forwards to mpv is
-- here: BS is back on a keyboard or remote whose back key is Backspace (the
-- players send it as the pads' ESC), and without it the key fell through to
-- input.conf's osdos-menu, which ended or detached the video under the black
-- frame; CHANNEL_UP / CHANNEL_DOWN step a playlist (mpv-media-keys.lua).
local DISMISS_KEYS = {
    "SPACE", "ENTER", "KP_ENTER", "ESC", "BS",
    "LEFT", "RIGHT", "UP", "DOWN", "PGUP", "PGDWN",
    "HOME", "END",
    "MBTN_LEFT", "MBTN_RIGHT",
    "PLAYPAUSE", "STOP", "FORWARD", "REWIND", "NEXT", "PREV",
    "CHANNEL_UP", "CHANNEL_DOWN",
    "VOLUME_UP", "VOLUME_DOWN", "MUTE",
}

-- OSD/OS is told the saver is up only once the keys are the saver's, and
-- down only once they are given back (osd.flush_keybindings).
local flush_keybindings = osd.flush_keybindings

activate = function()
    if ss_active then return end
    ss_active = true

    local ww, wh = mp.get_osd_size()
    if ww == 0 then ww = 640 end
    if wh == 0 then wh = 480 end

    -- A tube's pixels aren't square (720×240 shown 4:3): mpv gives the
    -- output's pixel aspect (osd-dimensions' par, how many of its pixels
    -- across make one down), and the logo is that many times fewer pixels
    -- tall for its shape.
    local dims = mp.get_property_native("osd-dimensions") or {}
    local par = (dims.par and dims.par > 0) and dims.par or 1
    local scale = (ww * 0.1) / LOGO_UNITS_W
    logo_w = LOGO_UNITS_W * scale
    logo_h = LOGO_UNITS_H * scale / par
    logo_path = logo_drawing(scale, scale / par)

    x = math.floor(math.random() * math.max(1, ww - logo_w))
    y = math.floor(math.random() * math.max(1, wh - logo_h))
    -- In pixels a second: as many lines down, and par times as many
    -- pixels across, so that it goes as fast either way on the glass.
    vx = SPEED * wh * par
    vy = SPEED * wh
    last_step = nil

    for _, k in ipairs(DISMISS_KEYS) do
        mp.add_forced_key_binding(k, "ss-dismiss-" .. k, dismiss)
    end
    flush_keybindings()
    -- OSD/OS is told (osdos-screensaver shown / hidden): while the saver is
    -- up, back wakes the screen here, as any key does, rather than leaving
    -- the video. Told once the keys are the saver's (above).
    mp.commandv("script-message", "osdos-screensaver", "shown")

    draw_frame(ww, wh, x, y)
    anim_timer:resume()
end

dismiss = function()
    if not ss_active then return end
    ss_active = false
    paused_sec = 0

    overlay:remove()
    anim_timer:kill()

    for _, k in ipairs(DISMISS_KEYS) do
        pcall(mp.remove_key_binding, "ss-dismiss-" .. k)
    end
    flush_keybindings()
    -- Told once the keys are given back (above).
    mp.commandv("script-message", "osdos-screensaver", "hidden")
end

-- ─── 1-second tick: count up while paused ────────────────────────────────────
local pause_monitor = mp.add_periodic_timer(1.0, function()
    if ss_active then return end
    local is_paused = mp.get_property_native("pause")
    if is_paused then
        paused_sec = paused_sec + 1
        if paused_sec >= timeout_sec then
            activate()
        end
    else
        paused_sec = 0
    end
end)

-- ─── ~60 steps a second, each as long as the time since the last ──────────────
anim_timer = mp.add_periodic_timer(0.016, function()
    if not ss_active then return end

    local ww, wh = mp.get_osd_size()
    if ww == 0 or wh == 0 then return end

    -- (a long one, after a stall, counted as a tenth of a second)
    local now = mp.get_time()
    local dt = last_step and math.min(now - last_step, 0.1) or 0
    last_step = now
    x = x + vx * dt
    y = y + vy * dt

    if x + logo_w > ww then
        x = ww - logo_w
        vx = -math.abs(vx)
    elseif x < 0 then
        x = 0
        vx = math.abs(vx)
    end

    if y + logo_h > wh then
        y = wh - logo_h
        vy = -math.abs(vy)
    elseif y < 0 then
        y = 0
        vy = math.abs(vy)
    end

    draw_frame(ww, wh, x, y)
end)
anim_timer:kill()
