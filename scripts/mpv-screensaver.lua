-- Screen saver for OSD/OS: bounces OSD/OS's channel logo across a solid
-- black background when the video has been paused longer than the
-- configured timeout.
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
-- OSD/OS's channel logo, the one in a corner of a video (osdos-logo.lua,
-- from this file's own folder): the same mark the QML screen saver bounces,
-- in its own colours, as tall as it stands there, 7% of the screen's height.
local logo = dofile((debug.getinfo(1, "S").source:match("^@(.*[/\\])") or "") .. "osdos-logo.lua")
local LOGO_HEIGHT = 0.07

-- ─── state ───────────────────────────────────────────────────────────────────
local ss_active   = false
local paused_sec  = 0
local x, y   = 20, 20
local vx, vy = 0, 0
-- When the last step was taken (mp.get_time()), nil before the first.
local last_step = nil
-- Set at activation: the logo's size on the OSD, and an art unit of it in
-- the OSD's pixels across and down.
local logo_w, logo_h = 0, 0
local logo_sx, logo_sy = 1, 1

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
    logo.draw(a, math.floor(tx), math.floor(ty), logo_sx, logo_sy)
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
    -- across make one down), and the logo is that many times more pixels
    -- wide for its shape, as the channel logo is.
    local dims = mp.get_property_native("osd-dimensions") or {}
    local par = (dims.par and dims.par > 0) and dims.par or 1
    logo_h = wh * LOGO_HEIGHT
    logo_sy = logo_h / logo.ART.h
    logo_sx = logo_sy * par
    logo_w = logo.ART.w * logo_sx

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
