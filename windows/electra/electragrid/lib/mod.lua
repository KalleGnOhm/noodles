-- electragrid: an Electra One running the "Noodles grid" preset is a 16 x 8 grid.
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

local mod = require 'core/mods'

local COLS, ROWS = 16, 8
local PADS = COLS * ROWS

local level, sent = {}, {}
local named = {}         -- the names the Electra has
local down = {}          -- pads held on the Electra

local function clear()
  for i = 0, PADS - 1 do level[i] = 0 end
end

local function forget()
  for i = 0, PADS - 1 do
    sent[i] = -1
    named[i] = nil
  end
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

local function flush()
  local out = output()
  if not out then return end
  send_names(out)
  for i = 0, PADS - 1 do
    if level[i] ~= sent[i] then
      sent[i] = level[i]
      out:send({ 0x9F, i, level[i] * 8 })
    end
  end
end

local function set(x, y, val, rel)
  if x < 1 or x > COLS or y < 1 or y > ROWS then return end
  local i = (y - 1) * COLS + (x - 1)
  if rel then val = level[i] + val end
  level[i] = math.floor(util.clamp(val, 0, 15))
end

-- scripts ask whether there is a grid device, so give them one to see. its
-- functions do nothing: the lights are picked up from the slot itself
local function nothing() end

local stand_in = {
  name = "electra grid", cols = COLS, rows = ROWS,
  led = nothing, all = nothing, refresh = nothing,
  rotation = nothing, intensity = nothing, tilt_enable = nothing,
}

-- with no other grid in the slot, tell scripts there is a 16 x 8 one
local function announce()
  local port = grid.vports[1]
  if not port.device and output() then
    port.device = stand_in
    port.cols, port.rows = COLS, ROWS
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

  local event = _norns.midi.event
  _norns.midi.event = function(id, data)
    local d = midi.devices[id]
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
      if status == 0xBF and data[2] == 119 then
        forget()
        flush()
        return
      end
    end
    return event(id, data)
  end

  announce()
end

mod.hook.register("system_post_startup", "electragrid", wire)

mod.hook.register("script_pre_init", "electragrid", announce)

mod.hook.register("script_post_cleanup", "electragrid", function()
  electragrid_names = nil
  clear()
  flush()
end)
