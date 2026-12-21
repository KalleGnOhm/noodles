-- SoftNorns test
-- v1.0.0
--
-- one page per thing to check
--
-- E1 page
-- K2 send a note
-- K3 sequencer on/off
-- E2/E3 change values

engine.name = "PolyPerc"

local musicutil = require "musicutil"

local PAGES = {"keys + knobs", "grid", "arc", "midi", "crow", "clock", "audio"}
local SCALE = {0, 2, 4, 7, 9, 12, 14, 16}

local page = 1
local keys = {0, 0, 0}
local turns = {0, 0, 0}

local g, a
local lit = {}
local last_grid = "press a pad"
local arc_value = {16, 32, 48, 0}
local arc_down = {false, false, false, false}
local last_arc = "turn or push"

local midis = {}
local virtual_port
local last_in = "nothing yet"
local last_out = "nothing yet"

local crow_in1, crow_gates = 0, 0

local running = false
local step = 0
local seq_clock, redraw_clock
local amp = {0, 0}
local polls = {}

local function play(note, velocity)
  engine.amp(params:get("level") * (velocity or 100) / 127)
  engine.hz(musicutil.note_num_to_freq(note))
  if norns.crow.connected() then
    crow.output[1].volts = (note - 60) / 12
    crow.output[2].action = "pulse(0.05, 8)"
    crow.output[2]()
  end
end

-- a note here and on the "virtual" MIDI device (VCV Rack's FROM NORNS jacks)
local function send_note(note)
  play(note)
  if virtual_port then
    local m = midis[virtual_port]
    m:note_on(note, 100, 1)
    clock.run(function()
      clock.sleep(0.15)
      m:note_off(note, 0, 1)
    end)
    last_out = "virtual " .. musicutil.note_num_to_name(note, true)
  else
    last_out = "no virtual port"
  end
end

local function grid_redraw()
  if not g.device then return end
  g:all(0)
  for k in pairs(lit) do
    local x, y = k:match("(%d+),(%d+)")
    g:led(tonumber(x), tonumber(y), 12)
  end
  for x = 1, 8 do g:led(x, 8, 4) end
  if running then g:led((step - 1) % g.cols + 1, 7, 15) end
  g:refresh()
end

local function arc_redraw()
  if not a.device then return end
  a:all(0)
  for n = 1, 4 do
    local v = math.floor(arc_value[n])
    for i = 1, v do a:led(n, i, arc_down[n] and 15 or 6) end
    a:led(n, v + 1, 15)
  end
  a:refresh()
end

local function setup_crow()
  if not norns.crow.connected() then return end
  crow.input[1].stream = function(v) crow_in1 = v end
  crow.input[1].mode("stream", 0.1)
  crow.input[2].change = function(high) if high then crow_gates = crow_gates + 1 end end
  crow.input[2].mode("change", 1, 0.1, "rising")
  crow.output[3].action = "lfo(2, 5)"
  crow.output[3]()
end

local function setup_midi()
  virtual_port = nil
  for i = 1, #midi.vports do
    midis[i] = midi.connect(i)
    local name = midi.vports[i].name
    if name == "virtual" then virtual_port = i end
    midis[i].event = function(data)
      local msg = midi.to_msg(data)
      if msg.type == "note_on" and msg.vel > 0 then
        last_in = midi.vports[i].name .. " " .. musicutil.note_num_to_name(msg.note, true)
        play(msg.note, msg.vel)
      elseif msg.type == "cc" then
        last_in = midi.vports[i].name .. " cc" .. msg.cc .. " " .. msg.val
      end
    end
  end
end

local function sequence()
  while true do
    clock.sync(1 / 4)
    if running then
      step = step + 1
      local note = params:get("root") + SCALE[(step - 1) % #SCALE + 1]
      if step % 2 == 1 then send_note(note) end
      grid_redraw()
    end
  end
end

function init()
  params:add_separator("SoftNorns test")
  params:add_number("root", "root note", 36, 84, 60)
  params:add_control("release", "release", controlspec.new(0.05, 3, "exp", 0, 0.5, "s"))
  params:set_action("release", function(x) engine.release(x) end)
  params:add_control("cutoff", "cutoff", controlspec.new(100, 10000, "exp", 0, 2000, "Hz"))
  params:set_action("cutoff", function(x) engine.cutoff(x) end)
  params:add_control("level", "level", controlspec.new(0, 1, "lin", 0.01, 0.5))
  params:bang()

  g = grid.connect()
  g.key = function(x, y, z)
    last_grid = "x " .. x .. "  y " .. y .. (z == 1 and "  down" or "  up")
    if z == 1 then
      if y == 8 and x <= 8 then
        send_note(params:get("root") + SCALE[x])
      else
        local k = x .. "," .. y
        if lit[k] then lit[k] = nil else lit[k] = true end
      end
      grid_redraw()
    end
  end

  a = arc.connect()
  a.delta = function(n, d)
    arc_value[n] = util.clamp(arc_value[n] + d / 8, 0, 63)
    last_arc = "knob " .. n .. " turn " .. d
    if n == 2 then params:delta("release", d / 8) end
    if n == 3 then params:delta("cutoff", d / 8) end
    arc_redraw()
  end
  a.key = function(n, z)
    arc_down[n] = z == 1
    last_arc = "knob " .. n .. (z == 1 and " pushed" or " released")
    arc_redraw()
  end

  setup_midi()
  midi.add = function() setup_midi() end
  grid.add = function() grid_redraw() end
  arc.add = function() arc_redraw() end
  norns.crow.add = function() crow.reset(); setup_crow() end
  setup_crow()

  for i, name in ipairs({"amp_in_l", "amp_in_r"}) do
    polls[i] = poll.set(name, function(v) amp[i] = v end)
    polls[i].time = 0.1
    polls[i]:start()
  end

  seq_clock = clock.run(sequence)
  redraw_clock = clock.run(function()
    while true do
      clock.sleep(1 / 15)
      grid_redraw()
      arc_redraw()
      redraw()
    end
  end)
end

function key(n, z)
  keys[n] = z
  if z == 1 and n == 2 then send_note(params:get("root")) end
  if z == 1 and n == 3 then
    running = not running
    step = 0
  end
end

function enc(n, d)
  turns[n] = turns[n] + d
  if n == 1 then
    page = util.clamp(page + d, 1, #PAGES)
  elseif n == 2 then
    params:delta("root", d)
  else
    params:delta("cutoff", d)
  end
end

local function line(y, text, level)
  screen.level(level or 15)
  screen.move(0, y)
  screen.text(text)
end

function redraw()
  screen.clear()
  line(7, PAGES[page], 15)
  screen.level(4)
  screen.move(127, 7)
  screen.text_right(page .. "/" .. #PAGES)
  local name = PAGES[page]
  if name == "keys + knobs" then
    line(22, "K1 " .. keys[1] .. "  K2 " .. keys[2] .. "  K3 " .. keys[3])
    line(34, "E1 " .. turns[1] .. "  E2 " .. turns[2] .. "  E3 " .. turns[3])
    line(50, "root " .. musicutil.note_num_to_name(params:get("root"), true), 8)
    line(60, "cutoff " .. math.floor(params:get("cutoff")), 8)
  elseif name == "grid" then
    line(22, g.device and g.name or "no grid (press GRID)")
    line(34, last_grid)
    line(50, "bottom row plays notes", 4)
  elseif name == "arc" then
    line(22, a.device and "arc connected" or "no arc (press ARC)")
    line(34, last_arc)
    line(50, "knob 2 release, 3 cutoff", 4)
  elseif name == "midi" then
    line(22, "in:  " .. last_in)
    line(34, "out: " .. last_out)
    line(50, "KEYS button or VCV gate in", 4)
    line(60, "K2 sends to 'virtual'", 4)
  elseif name == "crow" then
    if norns.crow.connected() then
      line(22, string.format("in 1: %.2f V", crow_in1))
      line(34, "in 2 gates: " .. crow_gates)
      line(50, "out 1 pitch, 2 pulse", 4)
      line(60, "out 3 LFO", 4)
    else
      line(22, "no crow (press CROW)")
    end
  elseif name == "clock" then
    line(22, "source: " .. params:string("clock_source"))
    line(34, string.format("tempo: %.1f", clock.get_tempo()))
    line(46, "sequencer: " .. (running and "step " .. step or "off (K3)"))
    line(60, "for DAW / VCV pick 'host'", 4)
  elseif name == "audio" then
    for i, label in ipairs({"in L", "in R"}) do
      local y = 12 + i * 14
      line(y, label, 8)
      screen.level(15)
      screen.rect(24, y - 5, util.clamp(math.sqrt(amp[i]) * 100, 0, 100), 5)
      screen.fill()
    end
    line(58, "K2 plays a test tone", 4)
  end
  screen.update()
end

function cleanup()
  running = false
  if seq_clock then clock.cancel(seq_clock) end
  if redraw_clock then clock.cancel(redraw_clock) end
  for _, p in ipairs(polls) do p:stop() end
  -- nothing left hanging on the other end
  if virtual_port then midis[virtual_port]:cc(123, 0, 1) end
end
