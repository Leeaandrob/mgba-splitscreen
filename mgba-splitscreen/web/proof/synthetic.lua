frame_counter = 0
sandbox_ok = (io == nil and os == nil and package == nil and
              debug == nil and require == nil and socket == nil) and 1 or 0

local packed = string.pack(">I4", frame_counter)
local values = table.concat({ "a", "b" })
local co = coroutine.create(function() return 7 end)
local resumed, result = coroutine.resume(co)
libs_ok = (#packed == 4 and values == "ab" and
           math.floor(2.9) == 2 and resumed and result == 7) and 1 or 0

callbacks:add("frame", function()
    frame_counter = frame_counter + 1
end)
