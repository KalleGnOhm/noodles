-- beatrepeat
-- simple beat repeater (BBCut2)
--
-- K2 hold: repeat
-- K3: start / stop
-- E1: level
-- E2: slice length
-- E3: repeat chance
--
-- pick your own loop in
-- PARAMS > loop file

engine.name = 'BeatRepeat'

local slices = {1, 0.5, 0.25, 0.125, 0.0625}
local slice_names = {"1/4", "1/8", "1/16", "1/32", "1/64"}

local demo
local playing = false
local held = false
local start_clock

local function stop()
  if start_clock then clock.cancel(start_clock); start_clock = nil end
  engine.stop()
  playing = false
end

local function start()
  stop()
  playing = true
  -- begin on a bar of the norns clock
  start_clock = clock.run(function()
    clock.sync(4)
    engine.start()
    start_clock = nil
  end)
end

local function load_loop()
  local file = params:get("file")
  local ext = file and file:lower():match("%.(%a+)$")
  if not (ext == "wav" or ext == "aif" or ext == "aiff" or ext == "flac") then
    file = demo
  end
  engine.loop(file, params:get("beats"))
end

function init()
  util.make_dir(norns.state.data)
  demo = norns.state.data .. "demo.wav"
  engine.demo(demo)

  params:add_separator("beat repeat")
  params:add_file("file", "loop file", _path.audio)
  params:add_number("beats", "beats in loop", 1, 32, 4)
  params:add_control("level", "level", controlspec.new(0, 1, "lin", 0.01, 0.8))
  params:add_option("slice", "slice", slice_names, 3)
  params:add_number("repeats", "repeats", 2, 16, 4)
  params:add_control("chance", "repeat chance", controlspec.new(0, 1, "lin", 0.01, 0.25, "", 0.05))

  params:set_action("level", function(x) engine.amp(x) end)
  params:set_action("slice", function(x) engine.size(slices[x]) end)
  params:set_action("repeats", function(x) engine.repeats(x) end)
  params:set_action("chance", function(x) engine.chance(x) end)

  engine.bpm(clock.get_tempo())
  params:bang()

  -- give the demo loop a moment to be written before loading it
  clock.run(function()
    clock.sleep(1)
    params:set_action("file", load_loop)
    params:set_action("beats", load_loop)
    load_loop()
    clock.sleep(0.5)
    start()
    redraw()
  end)

  -- follow the norns tempo
  clock.run(function()
    local bpm = clock.get_tempo()
    while true do
      clock.sleep(0.2)
      if clock.get_tempo() ~= bpm then
        bpm = clock.get_tempo()
        engine.bpm(bpm)
      end
      redraw()
    end
  end)
end

function key(n, z)
  if n == 2 then
    held = z == 1
    engine.hold(z)
  elseif n == 3 and z == 1 then
    if playing then stop() else start() end
  end
  redraw()
end

function enc(n, d)
  if n == 1 then params:delta("level", d)
  elseif n == 2 then params:delta("slice", d)
  elseif n == 3 then params:delta("chance", d)
  end
  redraw()
end

function redraw()
  screen.clear()
  screen.level(15)
  screen.move(0, 10)
  screen.text("beat repeat")
  screen.move(128, 10)
  screen.text_right(playing and "playing" or "stopped")
  screen.level(8)
  screen.move(0, 28)
  screen.text("slice  " .. params:string("slice"))
  screen.move(0, 38)
  screen.text("chance " .. math.floor(params:get("chance") * 100 + 0.5) .. "%")
  screen.move(0, 48)
  screen.text("level  " .. math.floor(params:get("level") * 100 + 0.5) .. "%")
  screen.level(held and 15 or 3)
  screen.move(128, 62)
  screen.text_right(held and "REPEATING" or "hold K2")
  screen.update()
end

function cleanup()
  stop()
end
