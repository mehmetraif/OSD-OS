-- OSD/OS's channel logo, the one that stands in a corner of a video: the
-- slash in its three colours, and OSD over OS. The artwork is
-- assets/images/logo-bug.svg, redrawn here as ASS vector shapes, an event
-- per colour. mpv-logo.lua draws it in a corner of the picture, and
-- mpv-screensaver.lua bounces it over a paused video; each loads it from its
-- own folder (dofile). It is not a script of its own, and is never given to
-- --script=.
local logo = {}

-- The artwork's frame, in its own units.
logo.ART = { x = 6, y = 31.856, w = 275.82, h = 129.114 }

-- Each shape: its colour as ASS writes one (BBGGRR) and its contours, each a
-- run of points; a hole runs the other way round, as nonzero filling needs.
logo.SHAPES = {
    { colour = "3D3DFF",  -- #ff3d3d
      contours = {
            { {59.75, 31.86}, {78.42, 31.86}, {24.67, 160.97}, {6, 160.97} },
      } },
    { colour = "FF6B2F",  -- #2f6bff
      contours = {
            { {78.42, 31.86}, {97.08, 31.86}, {43.33, 160.97}, {24.67, 160.97} },
      } },
    { colour = "63E02F",  -- #2fe063
      contours = {
            { {97.08, 31.86}, {115.75, 31.86}, {62, 160.97}, {43.33, 160.97} },
      } },
    { colour = "FFEEE8",  -- #e8eeff
      contours = {
            { {141.112, 88.968}, {141.112, 81.488}, {133.368, 81.488}, {133.368, 39.424}, {141.112, 39.424}, {141.112, 31.856}, {167.864, 31.856}, {167.864, 39.424}, {175.696, 39.424}, {175.696, 81.488}, {167.864, 81.488}, {167.864, 88.968} },
            { {144.544, 77}, {164.432, 77}, {164.432, 43.912}, {144.544, 43.912} },
            { {194.176, 88.968}, {194.176, 81.488}, {186.432, 81.488}, {186.432, 69.432}, {197.608, 69.432}, {197.608, 77}, {217.496, 77}, {217.496, 66.352}, {194.176, 66.352}, {194.176, 58.872}, {186.432, 58.872}, {186.432, 39.424}, {194.176, 39.424}, {194.176, 31.856}, {220.928, 31.856}, {220.928, 39.424}, {228.76, 39.424}, {228.76, 51.392}, {217.496, 51.392}, {217.496, 43.912}, {197.608, 43.912}, {197.608, 54.472}, {220.928, 54.472}, {220.928, 61.864}, {228.76, 61.864}, {228.76, 81.488}, {220.928, 81.488}, {220.928, 88.968} },
            { {239.496, 88.968}, {239.496, 31.856}, {266.248, 31.856}, {266.248, 39.424}, {273.992, 39.424}, {273.992, 46.904}, {281.824, 46.904}, {281.824, 73.92}, {273.992, 73.92}, {273.992, 81.488}, {266.248, 81.488}, {266.248, 88.968} },
            { {250.672, 77}, {262.816, 77}, {262.816, 69.432}, {270.56, 69.432}, {270.56, 51.392}, {262.816, 51.392}, {262.816, 43.912}, {250.672, 43.912} },
            { {141.112, 160.968}, {141.112, 153.488}, {133.368, 153.488}, {133.368, 111.424}, {141.112, 111.424}, {141.112, 103.856}, {167.864, 103.856}, {167.864, 111.424}, {175.696, 111.424}, {175.696, 153.488}, {167.864, 153.488}, {167.864, 160.968} },
            { {144.544, 149}, {164.432, 149}, {164.432, 115.912}, {144.544, 115.912} },
            { {194.176, 160.968}, {194.176, 153.488}, {186.432, 153.488}, {186.432, 141.432}, {197.608, 141.432}, {197.608, 149}, {217.496, 149}, {217.496, 138.352}, {194.176, 138.352}, {194.176, 130.872}, {186.432, 130.872}, {186.432, 111.424}, {194.176, 111.424}, {194.176, 103.856}, {220.928, 103.856}, {220.928, 111.424}, {228.76, 111.424}, {228.76, 123.392}, {217.496, 123.392}, {217.496, 115.912}, {197.608, 115.912}, {197.608, 126.472}, {220.928, 126.472}, {220.928, 133.864}, {228.76, 133.864}, {228.76, 153.488}, {220.928, 153.488}, {220.928, 160.968} },
      } },
}

-- The logo drawn on `ass` (mp.assdraw's), its top left at x0, y0, an art
-- unit `sx` of the output's pixels across and `sy` down (on a tube, whose
-- pixels aren't square, they differ: osd-dimensions' par).
function logo.draw(ass, x0, y0, sx, sy)
    for _, shape in ipairs(logo.SHAPES) do
        ass:new_event()
        ass:append(string.format("{\\an7\\pos(0,0)\\bord0\\shad0\\blur0\\1c&H%s&\\1a&H00&}", shape.colour))
        ass:draw_start()
        for _, contour in ipairs(shape.contours) do
            for i, p in ipairs(contour) do
                local x = x0 + (p[1] - logo.ART.x) * sx
                local y = y0 + (p[2] - logo.ART.y) * sy
                if i == 1 then
                    ass:move_to(x, y)
                else
                    ass:line_to(x, y)
                end
            end
        end
        ass:draw_stop()
    end
end

return logo
