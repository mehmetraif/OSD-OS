-- OSD/OS's channel logo as mpv draws it (scripts/osdos-logo.lua), under a
-- stand-in mp: in a corner of the picture (scripts/mpv-logo.lua), 7% of the
-- output's height tall, 10% of the picture in from its corner; and bouncing
-- over a paused video (scripts/mpv-screensaver.lua), the same mark, as
-- tall, on black. Each in its four colours, in its own shape on square
-- pixels and on a tube's (osd-dimensions' par: that many times wider).
local logo_script = assert(arg[1], "path to mpv-logo.lua required")
local saver_script = assert(arg[2], "path to mpv-screensaver.lua required")

-- mp.assdraw: what is drawn, as text, and each point's place.
local ass = {}
function ass:new_event() self.text = self.text .. "\n" end
function ass:pos(x, y) self.text = self.text .. string.format("{\\pos(%d,%d)}", x, y) end
function ass:append(s) self.text = self.text .. s end
function ass:draw_start() self.text = self.text .. "{\\p1}" end
function ass:draw_stop() self.text = self.text .. "{\\p0}" end
function ass:move_to(x, y) self.text = self.text .. string.format(" m %.3f %.3f", x, y) end
function ass:line_to(x, y) self.text = self.text .. string.format(" l %.3f %.3f", x, y) end
package.preload['mp.assdraw'] = function()
    return { ass_new = function() return setmetatable({ text = "" }, { __index = ass }) end }
end
package.preload['mp.options'] = function()
    return { read_options = function(opts) opts.corner = "tl" end }
end

local dims = { w = 640, h = 480, ml = 0, mr = 0, mt = 0, mb = 0, par = 1 }
local observers, timers, bindings, messages = {}, {}, {}, {}
local paused = false
local osd_ass, overlay_data
local now = 0
mp = {
    get_property_native = function(name)
        if name == "osd-dimensions" then return dims end
        if name == "pause" then return paused end
    end,
    observe_property = function(_, _, fn) observers[#observers + 1] = fn end,
    set_osd_ass = function(_, _, text) osd_ass = text end,
    command_native = function() end,
    get_opt = function(name) return name == "screensaver_timeout" and "2" or nil end,
    get_osd_size = function() return dims.w, dims.h end,
    get_time = function() return now end,
    add_periodic_timer = function(period, fn)
        local t = { period = period, fn = fn, kill = function() end, resume = function() end }
        timers[#timers + 1] = t
        return t
    end,
    create_osd_overlay = function()
        local o = {}
        function o:update() overlay_data = self.data end
        function o:remove() overlay_data = nil end
        return o
    end,
    add_forced_key_binding = function(key, name, fn) bindings[name] = fn end,
    remove_key_binding = function(name) bindings[name] = nil end,
    commandv = function(_, name, value) messages[#messages + 1] = name .. " " .. tostring(value) end,
    register_script_message = function() end,
}

-- The colours, as ASS writes them (BBGGRR): the slash's red, blue and
-- green, and the letters' white.
local COLOURS = { "3D3DFF", "FF6B2F", "63E02F", "FFEEE8" }

-- The logo's points in a drawing, and how far they reach.
local function extent(text)
    local x0, y0, x1, y1 = math.huge, math.huge, -math.huge, -math.huge
    for event in text:gmatch("[^\n]+") do
        if event:find("1c&H") and not event:find("1c&H000000&") then
            for x, y in event:gmatch("[ml] (%-?[%d.]+) (%-?[%d.]+)") do
                x, y = tonumber(x), tonumber(y)
                x0, y0 = math.min(x0, x), math.min(y0, y)
                x1, y1 = math.max(x1, x), math.max(y1, y)
            end
        end
    end
    return x0, y0, x1 - x0, y1 - y0
end
local function near(a, b, what) assert(math.abs(a - b) < 0.5, what .. ": " .. a .. ", not " .. b) end
local SHAPE = 275.82 / 129.114

-- The channel logo, top left: 7% of the height tall, 10% in, every colour.
dofile(logo_script)
assert(#observers == 1, "drawn as the output's size changes")
for _, par in ipairs({ 1, 2.25 }) do
    dims.par = par
    observers[1]()
    for _, colour in ipairs(COLOURS) do
        assert(osd_ass:find("1c&H" .. colour .. "&", 1, true), "the logo's " .. colour)
    end
    local x, y, w, h = extent(osd_ass)
    near(h, 480 * 0.07, "the channel logo's height")
    near(w, 480 * 0.07 * SHAPE * par, "the channel logo's width at a par of " .. par)
    near(x, 640 * 0.1, "10% in across")
    near(y, 480 * 0.1, "10% in down")
end

-- The screen saver: two seconds paused, then black and the same logo, as
-- tall, inside the screen.
dims.par = 1
dofile(saver_script)
local pause_tick, step
for _, t in ipairs(timers) do
    if t.period == 1.0 then pause_tick = t.fn elseif t.period < 0.1 then step = t.fn end
end
assert(pause_tick and step, "the second's tick and the steps")
paused = true
pause_tick()
assert(overlay_data == nil, "not yet")
pause_tick()
assert(overlay_data, "up after the timeout")
assert(overlay_data:find("1c&H000000&", 1, true), "on black")
for _, colour in ipairs(COLOURS) do
    assert(overlay_data:find("1c&H" .. colour .. "&", 1, true), "the saver's logo in " .. colour)
end
local x, y, w, h = extent(overlay_data)
near(h, 480 * 0.07, "the saver's logo's height")
near(w, 480 * 0.07 * SHAPE, "the saver's logo's width")
assert(x >= 0 and y >= 0 and x + w <= 640.5 and y + h <= 480.5, "on the screen")
assert(messages[#messages] == "osdos-screensaver shown", "OSD/OS is told")
-- A step on, it moves, and stays on the screen.
now = 1
step()
now = 1.05
step()
local x2, y2 = extent(overlay_data)
assert(x2 ~= x or y2 ~= y, "it moves")
-- Any key puts it away.
bindings["ss-dismiss-ENTER"]()
assert(overlay_data == nil, "gone at a key")
assert(messages[#messages] == "osdos-screensaver hidden", "OSD/OS is told it went")

-- On a tube's pixels (par 2.25): as tall, that many times wider.
dims.par = 2.25
pause_tick()
pause_tick()
local _, _, tw, th = extent(overlay_data)
near(th, 480 * 0.07, "the saver's logo's height on a tube")
near(tw, 480 * 0.07 * SHAPE * 2.25, "the saver's logo's width on a tube")
print("channel logo: in a corner and bouncing over a paused video, its colours, its size and shape")
