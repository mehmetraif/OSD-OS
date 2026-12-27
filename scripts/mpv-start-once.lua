-- Where a video resumes (--start) is meant for the first thing asked for, but
-- mpv takes it for whatever it loads next. The app clears it once a picture is
-- there; a playlist's entry that ends before that (a deleted file, a stream
-- that doesn't open) would leave the next one to start in the middle. The app
-- can't tell mpv so in time: the next entry loads within a millisecond or two
-- of the last one's end, and what the app says comes over a socket.
-- Loaded only with a --start.
mp.register_event("end-file", function(event)
    -- An .m3u that opened into its entries has only now come to the first.
    if event.reason ~= "redirect" then
        mp.set_property("start", "none")
    end
end)

-- mpv waits for this before it loads an entry, and it comes behind the last
-- one's end, which is thereby heard first.
mp.add_hook("on_load", 50, function() end)
