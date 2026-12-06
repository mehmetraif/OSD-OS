-- OSD/OS's logo in a corner of the picture, the way a channel's sits in a
-- corner of a broadcast: the slash in its three colours, and OSD over OS. The
-- artwork is assets/images/logo-bug.svg, redrawn as ASS vector shapes
-- (osdos-logo.lua, which the screen saver bounces too), so it goes through
-- mpv's OSD like a subtitle: in the picture, in both of the
-- app's modes, and under whatever the app draws over the picture.
-- MpvController loads it for every session while Settings' CHANNEL LOGO is
-- on, with the corner in script-opts (logo-corner=tl|tr|bl|br, or all for
-- one in each of the four). With Settings' LOGO IMAGE, a picture of the
-- user's own stands there instead: MpvController reads it into mpv's raw
-- overlay format at the size it is shown (logo-image, logo-width and
-- logo-height), and it is laid over the picture with overlay-add. It stands 7%
-- of the output's height tall and 10% of the picture's width and height in
-- from the picture's corner (the letterbox bars are outside it), inside a
-- CRT's safe area, and follows the output's size. On a tube's pixels, which
-- aren't square, it keeps its shape.
local assdraw = require 'mp.assdraw'
local options = require 'mp.options'

local opts = { corner = "tr", image = "", width = 0, height = 0 }
options.read_options(opts, "logo")

-- The logo's artwork and its drawing, shared with the screen saver.
local logo = dofile((debug.getinfo(1, "S").source:match("^@(.*[/\\])") or "") .. "osdos-logo.lua")

local function draw()
    local dims = mp.get_property_native("osd-dimensions")
    if not dims or not dims.w or dims.w <= 0 or dims.h <= 0 then
        return
    end
    local W, H = dims.w, dims.h
    -- The picture's own rectangle within the output (a cropped picture runs
    -- past the edges: then the edges).
    local vx0 = math.max(0, dims.ml or 0)
    local vy0 = math.max(0, dims.mt or 0)
    local vx1 = math.min(W, W - (dims.mr or 0))
    local vy1 = math.min(H, H - (dims.mb or 0))
    local vw, vh = vx1 - vx0, vy1 - vy0
    if vw <= 0 or vh <= 0 then
        return
    end

    local mx, my = vw * 0.10, vh * 0.10
    local corners = opts.corner == "all" and { "tl", "tr", "bl", "br" } or { opts.corner }

    -- A picture of the user's own: an overlay in each corner, at its size.
    if opts.image ~= "" and opts.width > 0 and opts.height > 0 then
        for i, corner in ipairs(corners) do
            local left = corner == "tl" or corner == "bl"
            local top = corner == "tl" or corner == "tr"
            local x = left and (vx0 + mx) or (vx1 - mx - opts.width)
            local y = top and (vy0 + my) or (vy1 - my - opts.height)
            mp.command_native({ name = "overlay-add", id = i - 1,
                                x = math.max(0, math.floor(x)), y = math.max(0, math.floor(y)),
                                file = opts.image, offset = 0, fmt = "bgra",
                                w = opts.width, h = opts.height, stride = opts.width * 4 })
        end
        return
    end

    -- A tube's pixels aren't square (720×240 shown 4:3): mpv gives the
    -- output's pixel aspect (osd-dimensions' par, how many of its pixels
    -- across make one down) and shapes text for it, not drawings, so the
    -- drawing is made that much wider.
    local par = (dims.par and dims.par > 0) and dims.par or 1
    local h = H * 0.07
    local s = h / logo.ART.h
    local sx = s * par
    local w = logo.ART.w * sx

    local ass = assdraw.ass_new()
    for _, corner in ipairs(corners) do
        local left = corner == "tl" or corner == "bl"
        local top = corner == "tl" or corner == "tr"
        local x0 = left and (vx0 + mx) or (vx1 - mx - w)
        local y0 = top and (vy0 + my) or (vy1 - my - h)
        logo.draw(ass, x0, y0, sx, s)
    end
    mp.set_osd_ass(W, H, ass.text)
end

-- Drawn as the output takes shape, and again whenever its size changes.
mp.observe_property("osd-dimensions", "native", draw)
