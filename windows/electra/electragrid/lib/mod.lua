-- electragrid: an Electra One mk2 running the "Noodles" preset is Noodles' buttons,
-- keys and knobs, a 16 x 8 grid, a four ring arc, 16 CC knobs and an X/Y pad.
--
-- works on grid slot 1. the script's lights are copied to the Electra, and the
-- Electra's pads are key presses. a real or virtual grid in the slot keeps
-- working alongside it.
--
-- channel 16 both ways: note = row * 16 + column, velocity = level * 8.
-- CC 119 from the Electra means "I have just started, send me everything".
--
-- pad names: a script may define electragrid_names(), returning a table from
-- note number to a name of up to 4 letters. to the Electra, CC number = pad:
-- value 0 empties its name, each value after that adds a letter.
--
-- arc (slot 1): channel 15 is rings 1 and 2, channel 14 rings 3 and 4, note = 64
-- for the second ring of the pair + LED, velocity = level * 8. its knobs come
-- back as CC 21-24 on channel 15, value 64 + steps, and their push buttons as CC
-- 25-28, 127 down and 0 up.
--
-- the CC and XY pages, channel 13: from the Electra CC 1-16 turn Noodles' knobs and
-- 17-18 turn X and Y (value 64 + steps), 20-21 put X and Y (0-127). to it, CC 1-16
-- say where the knobs are and 17-18 X and Y. channel 12 spells their names: 1-16 the
-- knobs, 17-22 the X/Y slots. the parameters are picked in Noodles. CC 31-36 both ways
-- is how much the pad moves each slot's parameter, 0-100
--
-- where the dot of each arc knob is: channel 14, CC 11-14, 0-127 for one turn. it is
-- Noodles' own while the on-screen arc is there, so the Electra, the window, the
-- plugin and Rack agree
--
-- ring names: channel 14, CC number = ring 1-4, spelled like the pad names. they
-- come from the script's electraarc_names(), returning four names, or from the
-- list of known scripts below.

local mod = require 'core/mods'

local COLS, ROWS = 16, 8
local PADS = COLS * ROWS

local level, sent = {}, {}
local named = {}         -- the names the Electra has
local down = {}          -- pads held on the Electra
local RINGS = 256        -- 4 rings of 64
local ring, ring_sent = {}, {}

local function clear()
  for i = 0, PADS - 1 do level[i] = 0 end
  for i = 0, RINGS - 1 do ring[i] = 0 end
end

local ring_named = {}    -- the ring names the Electra has
local lit, lit_sent = {}, {}   -- the NORNS page's lights, see send_lit

local knob = {}          -- the 16 knobs, 0-16383, as Noodles' own strip has them
local knob_param = {}    -- the script parameter each turns
local at = {0.5, 0.5}    -- the X/Y pad
local coarse = {}        -- the first half of a software knob's high resolution CC
local moved = {}         -- when the Electra last turned each knob: views send it back, late
local text = {}          -- the names the Electra should have: knobs, then X/Y slots
local told, told_text = {}, {}
local amount, told_amount = {}, {}
for k = 1, 16 do knob[k] = 0 end

local dot, dot_sent = { 0, 0, 0, 0 }, {}   -- where each arc knob's dot is, in turns
local dot_end = { -1, -1, -1, -1 }         -- where its ring's lights pointed
local turned_at, wandered_at = {}, {}      -- the last turn; lights moving by themselves
local pad_at                               -- the last move of the X/Y pad or a CC knob

local function lately(at, seconds) return at and util.time() - at < seconds end
local fresh = true                         -- the Electra may still show the last session

local function forget()
  for n = 1, 4 do dot_sent[n] = nil end
  for i = 1, 22 do told[i], told_text[i] = nil, nil end
  for i = 1, 6 do told_amount[i] = nil end
  for i = 0, PADS - 1 do
    sent[i] = -1
    named[i] = nil
  end
  for i = 0, RINGS - 1 do ring_sent[i] = -1 end
  for n = 1, 4 do ring_named[n] = nil end
  for cc = 51, 55 do lit_sent[cc] = nil end
end

clear()
forget()

-- the Electra's second USB port: editors and DAWs tend to hold the first
local function output()
  local first
  for _, d in pairs(midi.devices) do
    if d.name == "Electra Controller 2" then return d end
    if d.name == "Electra Controller" then first = d end
  end
  return first
end

-- the NORNS page's lights, from what Noodles tells its own window: CC 51 the menu
-- page, 52 what MIC hears, 53 the volume, 54 muted, 55 which of GRID ARC KEYS
-- CROW HARD are on

local function send_lit(out)
  for cc = 51, 55 do
    if lit[cc] and lit[cc] ~= lit_sent[cc] then
      lit_sent[cc] = lit[cc]
      out:send({ 0xBE, cc, lit[cc] })
    end
  end
end

local function note_lit(kind, n, value)
  if kind == 3 then lit[51] = n
  elseif kind == 4 then lit[52] = n
  elseif kind == 5 then
    lit[53] = math.floor(util.clamp(n, 0, 1000) * 127 / 1000 + 0.5)
    lit[54] = value
  else return end
  local out = output()
  if out then send_lit(out) end
end

local function note_window(mask)
  lit[55] = mask
  local out = output()
  if out then send_lit(out) end
end

local function send_names(out)
  local names = electragrid_names and electragrid_names() or {}
  for i = 0, PADS - 1 do
    local name = (names[i] or ""):sub(1, 4)
    if name ~= named[i] then
      named[i] = name
      out:send({ 0xBF, i, 0 })
      for c = 1, #name do out:send({ 0xBF, i, name:byte(c) & 127 }) end
    end
  end
end

-- what the four rings do in scripts that do not say. a script's own locals are
-- read from its knob function
local function reach(name)
  local turned = arc.vports[1].delta
  if not turned then return nil end
  local i = 1
  while true do
    local n, v = debug.getupvalue(turned, i)
    if not n then return nil end
    if n == name then return v end
    i = i + 1
  end
end

local known = {
  easygrain = function()
    if arcMode == 1 then return { "MODE", "JITTER", "DENSITY", "SPREAD" } end
    return { "MODE", "SPEED", "SIZE", "PITCH" }
  end,
  rangl = function()
    local what = ({ "SPEED", "PITCH", "RECORD", "VOLUME", "FRICTION" })[mode]
    if not what then return {} end
    return { what .. " 1", what .. " 2", what .. " 3", what .. " 4" }
  end,
  mangl = function()
    local track = reach("track") or ""
    local names = reach("alt") and { "SCRUB", "PITCH", "SPREAD", "JITTER" }
      or { "SPEED", "PITCH", "SIZE", "DENSITY" }
    for i = 1, 4 do names[i] = names[i] .. " " .. track end
    return names
  end,
  silos = function()
    local silos, names = reach("silos"), {}
    for i = 1, 4 do
      -- "1jitter" is jitter of voice 1
      local voice, what = tostring(silos.arc_choices[i]):match("^(%d*)(.*)$")
      names[i] = what:upper():gsub("_", " ") .. (voice ~= "" and " " .. voice or "")
    end
    return names
  end,
}

local quiet = false      -- between scripts

local function send_ring_names(out)
  local names
  if not quiet then
    local read = electraarc_names or known[norns.state.shortname]
    if read and arc.vports[1].delta then
      local ok, result = pcall(read)
      if ok then names = result end
    end
  end
  for n = 1, 4 do
    local name = tostring(names and names[n] or ""):sub(1, 14)
    if name ~= (ring_named[n] or "") then
      ring_named[n] = name
      out:send({ 0xBD, n, 0 })
      for c = 1, #name do out:send({ 0xBD, n, name:byte(c) & 127 }) end
    end
  end
end

-- which parameters the knobs and slots have, from the list Noodles writes for the plugin
local function read_list()
  local f = io.open(_path.data .. "noodles_params.txt")
  if not f then return end
  for i = 1, 22 do text[i] = "" end
  knob_param = {}
  for i = 1, 6 do amount[i] = 100 end
  for line in f:lines() do
    local a, percent = line:match("^A\t(%d)\t(%d+)$")
    if a then amount[tonumber(a)] = tonumber(percent) end
    -- HARD: where the hardware norns has a knob's parameter (a few seconds old)
    local vk, value = line:match("^V\t(%d+)\t([%d%.]+)$")
    vk = tonumber(vk)
    if vk and knob[vk] and not (moved[vk] and util.time() - moved[vk] < 4) then
      knob[vk] = math.floor(util.clamp(tonumber(value), 0, 1) * 16383 + 0.5)
    end
    local k, name = line:match("^N\t(%d+)\t(.*)$")
    if k then text[tonumber(k)] = name end
    local index, on = line:match("^P\t(%d+)\t(%d+)\t")
    if index and tonumber(on) > 0 then knob_param[tonumber(on)] = tonumber(index) end
    local slot, _, xy_name = line:match("^X\t(%d)\t(%d+)\t(.*)$")
    if slot then text[16 + tonumber(slot)] = xy_name end
  end
  f:close()
end

-- a knob with a parameter is where the parameter is, however it got there
local function follow(k)
  local i = knob_param[k]
  if not i or not params.params[i] or (_norns.hw_on and _norns.hw_on()) then return end
  local ok, now, step = pcall(function()
    local t = params:t(i)
    if t == params.tCONTROL or t == params.tTAPER then return params:get_raw(i), 0.01 end
    local r = params:get_range(i)
    local span = r[2] - r[1]
    return (params:get(i) - r[1]) / span, 0.51 / span
  end)
  if ok and now and math.abs(knob[k] / 16383 - now) > step then
    knob[k] = math.floor(util.clamp(now, 0, 1) * 16383 + 0.5)
  end
end

local function send_knobs(out)
  for i = 1, 22 do
    local name = (text[i] or ""):sub(1, 14)
    if name ~= (told_text[i] or "") then
      told_text[i] = name
      out:send({ 0xBB, i, 0 })
      for c = 1, #name do out:send({ 0xBB, i, name:byte(c) & 127 }) end
    end
  end
  for i = 1, 6 do
    if amount[i] and amount[i] ~= told_amount[i] then
      told_amount[i] = amount[i]
      out:send({ 0xBC, 30 + i, amount[i] })
    end
  end
  for i = 1, 18 do
    local v
    if i <= 16 then
      follow(i)
      v = knob[i] >> 7
    else
      v = math.floor(at[i - 16] * 127 + 0.5)
    end
    if v ~= told[i] then
      told[i] = v
      out:send({ 0xBC, i, v })
    end
  end
end

-- an amount changed in Noodles, the plugin or Rack: on the Electra at once
local function amount_moved(slot, percent)
  amount[slot] = percent
  local out = output()
  if out and told_amount[slot] ~= percent then
    told_amount[slot] = percent
    out:send({ 0xBC, 30 + slot, percent })
  end
end

local function turn_knob(k, steps)
  pad_at = util.time()
  follow(k)
  knob[k] = math.floor(util.clamp(knob[k] + steps * 128, 0, 16383))
  moved[k] = util.time()
  if _norns.window_knob then _norns.window_knob(k, knob[k]) end
  -- and Noodles', the plugin's and Rack's knobs go along
  if _norns.window_remote then _norns.window_remote(18, k, knob[k]) end
end

local function move_xy(axis, v)
  pad_at = util.time()
  at[axis] = util.clamp(v, 0, 1)
  if _norns.window_remote then _norns.window_remote(18, 16 + axis, math.floor(at[axis] * 16383 + 0.5)) end
  if _norns.xy then
    if axis == 1 then _norns.xy(at[1], nil) else _norns.xy(nil, at[2]) end
  end
end

-- with the on-screen arc open, the arc's turns go through it (see turn below)
local function on_screen_arc()
  local device = arc.vports[1].device
  return device and device.name:find("monome arc virtual", 1, true)
end

-- as sn_arc_end in remote_protocol.h: the clockwise end of the brightest run of
-- lights, in turns from the top. -1: dark, all alike, or several runs
local function lit_end(n)
  local base, most, ends, at_led = (n - 1) * 64, 0, 0, 0
  for i = 0, 63 do most = math.max(most, ring[base + i]) end
  if most == 0 then return -1 end
  for i = 0, 63 do
    if ring[base + i] == most and ring[base + (i + 1) % 64] ~= most then
      ends, at_led = ends + 1, i
    end
  end
  return ends == 1 and at_led / 64 or -1
end

local function send_dots(out)
  for n = 1, 4 do
    -- the lights move the dot only while the pad or a CC knob does, and never a ring
    -- whose lights wander by themselves (sn_arc_follow in remote_protocol.h)
    local e, turning = lit_end(n), lately(turned_at[n], 0.6)
    if e ~= dot_end[n] and not turning then
      if not lately(pad_at, 0.6) then wandered_at[n] = util.time()
      elseif e >= 0 and not lately(wandered_at[n], 1.5) then dot[n] = e end
    end
    dot_end[n] = e
    if _norns.window_arc_dot and on_screen_arc() then dot[n] = _norns.window_arc_dot(n) end
    local v = math.floor(dot[n] % 1 * 128 + 0.5) % 128
    -- not to a knob being turned: the Electra is ahead of what it would hear
    if v ~= dot_sent[n] and not turning then
      dot_sent[n] = v
      out:send({ 0xBD, 10 + n, v })
    end
  end
end

-- the values change from the menu, the script and other controllers too: looked at ten
-- times a second. a script's end frees every metro (after the hook below, which forgets
-- ours: freeing it again later could take one the next script has), so it is made anew
local watcher, ticks = nil, 0
local flush
local function watch()
  if watcher then return end
  watcher = metro.init(function()
    local out = output()
    if not out then return end
    if ticks % 5 == 0 then read_list() end
    ticks = ticks + 1
    if fresh then -- clear what the Electra kept from last time
      fresh = false
      flush()
    end
    send_knobs(out)
    send_dots(out)
  end, 0.1)
  if watcher then watcher:start() end
end

function flush()
  local out = output()
  if not out then return end
  send_names(out)
  send_ring_names(out)
  send_lit(out)
  for i = 0, PADS - 1 do
    if level[i] ~= sent[i] then
      sent[i] = level[i]
      out:send({ 0x9F, i, level[i] * 8 })
    end
  end
  for i = 0, RINGS - 1 do
    if ring[i] ~= ring_sent[i] then
      ring_sent[i] = ring[i]
      out:send({ i < 128 and 0x9E or 0x9D, i % 128, ring[i] * 8 })
    end
  end
  send_dots(out)
end

local function set(x, y, val, rel)
  if x < 1 or x > COLS or y < 1 or y > ROWS then return end
  local i = (y - 1) * COLS + (x - 1)
  if rel then val = level[i] + val end
  level[i] = math.floor(util.clamp(val, 0, 15))
end

local function set_ring(n, x, val, rel)
  if n < 1 or n > 4 then return end
  local i = (n - 1) * 64 + (math.floor(x) - 1) % 64
  if rel then val = ring[i] + val end
  ring[i] = math.floor(util.clamp(val, 0, 15))
end

-- scripts ask whether there is a grid device, so give them one to see. its
-- functions do nothing: the lights are picked up from the slot itself
local function nothing() end

local stand_in = {
  name = "electra grid", cols = COLS, rows = ROWS,
  led = nothing, all = nothing, refresh = nothing,
  rotation = nothing, intensity = nothing, tilt_enable = nothing,
}

local stand_in_arc = {
  name = "electra arc",
  led = nothing, all = nothing, refresh = nothing,
  segment = nothing, intensity = nothing,
}

-- with no other grid in the slot, tell scripts there is a 16 x 8 one
local function announce()
  local port = grid.vports[1]
  if not port.device and output() then
    port.device = stand_in
    port.cols, port.rows = COLS, ROWS
  end
  if not arc.vports[1].device and output() then
    arc.vports[1].device = stand_in_arc
  end
end

-- with the on-screen arc open, turn its knob: the knob moves and the script hears
-- it as the arc's own turn. without it, tell the script directly
local function turn(n, ticks)
  turned_at[n], dot_sent[n] = util.time(), nil
  if _norns.window_arc_turn and on_screen_arc() then
    _norns.window_arc_turn(n, ticks)
  else
    dot[n] = (dot[n] + ticks / 1024) % 1
    local key = arc.vports[1].delta
    if key then key(n, ticks) end
  end
end

-- a knob's push button, as turn does its turns
local function push(n, z)
  if _norns.window_arc_push and on_screen_arc() then
    _norns.window_arc_push(n, z)
  else
    local key = arc.vports[1].key
    if key then key(n, z) end
  end
end

local function wire_arc()
  local port = arc.vports[1]
  local led, all, refresh, segment = port.led, port.all, port.refresh, port.segment

  port.led = function(self, n, x, val, rel)
    set_ring(n, x, val, rel)
    led(self, n, x, val, rel)
  end

  port.all = function(self, val, rel)
    for n = 1, 4 do
      for x = 1, 64 do set_ring(n, x, val, rel) end
    end
    all(self, val, rel)
  end

  -- a segment goes straight to the device's own led, so work it out here too
  port.segment = function(self, n, from, to, val, rel)
    arc.segment({ led = function(_, ...) set_ring(...) end }, n, from, to, val, rel)
    segment(self, n, from, to, val, rel)
  end

  port.refresh = function(self)
    flush()
    refresh(self)
  end

  local update = arc.update_devices
  arc.update_devices = function(...)
    update(...)
    announce()
  end
end

local function wire()
  local port = grid.vports[1]
  local led, all, refresh = port.led, port.all, port.refresh

  port.led = function(self, x, y, val, rel)
    set(x, y, val, rel)
    led(self, x, y, val, rel)
  end

  port.all = function(self, val, rel)
    for y = 1, ROWS do
      for x = 1, COLS do set(x, y, val, rel) end
    end
    all(self, val, rel)
  end

  port.refresh = function(self)
    flush()
    refresh(self)
  end

  local update = grid.update_devices
  grid.update_devices = function(...)
    update(...)
    announce()
  end

  _norns.xy_amount_moved = amount_moved
  local event = _norns.midi.event
  _norns.midi.event = function(id, data)
    local d = midi.devices[id]
    -- the knobs of Noodles' window, the DAW plugin and the Rack module all arrive on
    -- "virtual": CC 1-16, with the fine part as CC 33-48
    if d and d.name == "virtual" and data[1] and data[1] & 0xF0 == 0xB0 then
      local cc, v = data[2], data[3]
      local k = cc > 32 and cc - 32 or cc
      if moved[k] and util.time() - moved[k] < 0.4 then -- the Electra has it just now
      elseif cc >= 1 and cc <= 16 then
        coarse[cc], knob[cc] = v, v << 7
      elseif cc >= 33 and cc <= 48 then
        knob[cc - 32] = (coarse[cc - 32] or knob[cc - 32] >> 7) << 7 | v
      end
    end
    if d and d.name:find("^Electra Controller") then
      local status = data[1]
      if (status == 0x9F or status == 0x8F) and data[2] < PADS then
        local i = data[2]
        local s = (status == 0x9F and data[3] > 0) and 1 or 0
        if (down[i] or 0) ~= s then
          down[i] = s
          local key = grid.vports[1].key
          if key then key(i % COLS + 1, i // COLS + 1, s) end
        end
        return      -- pads are not notes for the script to play
      end
      -- the NORNS page: CC 31-33 turn E1-E3, 41-43 are K1-K3, 61 a button of the
      -- top row (its number in device_skin.h), 62 VOLUME, 63 MUTE. window_remote
      -- does what the Noodles window would, HARD and all
      if status == 0xBE and data[2] >= 31 and data[2] <= 63 then
        local cc, v = data[2], data[3]
        local window = _norns.window_remote
        if cc <= 33 then
          if window then window(2, cc - 30, v - 64) else _norns.enc(cc - 30, v - 64) end
        elseif cc >= 41 and cc <= 43 then
          local z = v > 0 and 1 or 0
          if window then window(1, cc - 40, z) else _norns.key(cc - 40, z) end
        elseif cc == 61 then
          if window then window(3, v, 0) end
        elseif cc == 62 then
          if _norns.output_step then _norns.output_step(v - 64) end
        elseif cc == 63 then
          if _norns.output_mute then _norns.output_mute() end
        end
        return
      end
      if status == 0xBE and data[2] >= 21 and data[2] <= 24 then
        turn(data[2] - 20, data[3] - 64)
        return
      end
      if status == 0xBE and data[2] >= 25 and data[2] <= 28 then
        push(data[2] - 24, data[3] > 0 and 1 or 0)
        return
      end
      if status == 0xBC then
        local cc, v = data[2], data[3]
        if cc >= 1 and cc <= 16 then turn_knob(cc, v - 64)
        elseif cc == 17 or cc == 18 then move_xy(cc - 16, at[cc - 16] + (v - 64) / 127)
        elseif cc == 20 or cc == 21 then move_xy(cc - 19, v / 127)
        elseif cc >= 31 and cc <= 36 and _norns.xy_amount then
          local slot, percent = cc - 30, util.clamp(v, 0, 100)
          amount[slot], told_amount[slot] = percent, percent
          _norns.xy_amount(slot, percent)
          if _norns.window_remote then _norns.window_remote(18, 18 + slot, percent) end
        end
        return
      end
      if status == 0xBF and data[2] == 119 then
        forget()
        flush()
        if _norns.window_remote then _norns.window_remote(3, 0, 0) end
        return
      end
    end
    return event(id, data)
  end

  -- every X/Y pad (Noodles', the plugin's, Rack's) moves through here
  local pad = _norns.xy
  if pad then
    _norns.xy = function(x, y)
      pad_at = util.time()
      if x then at[1] = x end
      if y then at[2] = y end
      return pad(x, y)
    end
  end

  _norns.window_lit = note_window

  local show = _norns.show_control
  if show then
    _norns.show_control = function(kind, n, value)
      note_lit(kind, n, value)
      return show(kind, n, value)
    end
    if params.lookup["output_level"] then
      note_lit(5, math.floor(params:get_raw("output_level") * 1000 + 0.5), 0)
    end
  end

  wire_arc()
  announce()
  watch()

  -- clearing a script frees every metro, ours with them. make it anew right after, or
  -- with no script loaded (HARD, mostly) the Electra would not hear anything more
  local free_all = metro.free_all
  metro.free_all = function(...)
    free_all(...)
    watcher = nil
    watch()
  end
end

mod.hook.register("system_post_startup", "electragrid", wire)

mod.hook.register("script_pre_init", "electragrid", function()
  quiet = false
  announce()
  watch()
end)

mod.hook.register("script_post_cleanup", "electragrid", function()
  electragrid_names, electraarc_names = nil, nil
  quiet = true
  clear()
  flush()
  watcher = nil
end)
