-- menu.lua
-- norns screen-based navigation module

local tab = require 'tabutil'
local util = require 'util'
local fileselect = require 'fileselect'
local listselect = require 'listselect'
local textentry = require 'textentry'
local gamepad = require 'gamepad'
local hook = require 'core/hook'

_menu = {}

-- global functions for scripts
key = norns.none
enc = norns.none
redraw = norns.blank
cleanup = norns.none
refresh = norns.none

-- tuning
local KEY1_HOLD_TIME = 0.25

_menu.mode = false
_menu.page = "HOME"
_menu.panel = 3
_menu.panels = {"MIX", "TAPE", "HOME", "PARAMS"}
_menu.alt = false
_menu.scripterror = false
_menu.locked = false
_menu.errormsg = ""
_menu.shownav = false
_menu.showstats = false
_menu.previewfile = ""
_menu.binarystates = {triggered = {}, on = {}}

-- menu pages
local m = {}
_menu.m = m

-- METROS
local pending = false
-- metro for key hold detection
local metro = require 'core/metro'
local t = metro[31]
t.time = KEY1_HOLD_TIME
t.count = 1
t.event = function(_)
  _menu.key(1,1)
  pending = false
  if _menu.mode == true then _menu.redraw() end
end
-- metro for page status updates
_menu.timer = metro[32]
-- metro for nav vanish
local nav_vanish = metro[35]
nav_vanish.time = 1
nav_vanish.event = function()
  _menu.shownav = false
  if _menu.mode == true then _menu.redraw() end
  nav_vanish:stop()
end
-- screen.lua has metro[36] for screensaver

-- FIXME: get rid of norns.menu -- just put stuff in _menu
-- assigns key/enc/screen handlers after user script has loaded
norns.menu = {}
norns.menu.init = function() _menu.set_mode(_menu.mode) end -- used by fileselect.lua
norns.menu.status = function() return _menu.mode end
norns.menu.set = function(new_enc, new_key, new_redraw, new_refresh)
  _menu.penc = new_enc
  _menu.key = new_key
  _menu.redraw = new_redraw
  _menu.refresh = new_refresh
end
norns.menu.get_enc = function() return _menu.penc end
norns.menu.get_key = function() return _menu.key end
norns.menu.get_redraw = function() return _menu.redraw end
norns.menu.get_refresh = function() return _menu.refresh end
norns.menu.toggle = function(status) _menu.set_mode(status) end

norns.scripterror = function(msg)
  if msg == nil then msg = "" end
  print("### SCRIPT ERROR: "..msg)
  if util.string_starts(msg,"missing") then
    print("### try 'SYSTEM > RESTART'")
  elseif util.string_starts(msg,"version") then
    print("### try 'SYSTEM > UPDATE'")
    print("### or check for new disk image")
  end
  _menu.errormsg = msg
  _menu.scripterror = true
  _menu.locked = true
  _menu.set_page("HOME")
  _menu.set_mode(true)
end

norns.init_done = function(status)
  _menu.set_page("HOME")
  _menu.panel = 3
  if status == true then
    _menu.scripterror = false
    m["PARAMS"].pos = 0
    _menu.locked = false
    _menu.set_mode(false)
  end
  m["PARAMS"].reset()
end




-- input redirection

-- the next menu page for E1 / L1 R1. on a computer the encoders are endless knobs
-- without stops, so the pages go round (PARAMS -> MIX); on the device they stop at the ends
local wrap_panels = os.getenv("NORNS_PLATFORM") ~= nil
local function next_panel(delta)
  if wrap_panels then
    return (_menu.panel - 1 + delta) % #_menu.panels + 1
  end
  return util.clamp(_menu.panel+delta,1,4)
end

_menu.enc = function(n, delta)
  if n==1 and _menu.alt == false then
    --mix:delta("output",delta)
    local c = next_panel(delta)
    if c ~= _menu.panel then
      _menu.shownav = true
      _menu.panel = c
      _menu.set_page(_menu.panels[_menu.panel])
      nav_vanish:start()
    end
  else _menu.penc(n, delta) end
end


_norns.key = function(n, z)
  -- key 1 detect for short press
  if n == 1 then
    if z == 1 then
      _menu.alt = true
      pending = true
      t:start()
    elseif z == 0 and pending == true then
      _menu.alt = false
      if _menu.mode == true and _menu.locked == false then
        _menu.set_mode(false)
      else _menu.set_mode(true) end
      t:stop()
      pending = false
    elseif z == 0 then
      _menu.alt = false
      _menu.key(n,z) -- always 1,0
      if _menu.mode == true then _menu.redraw() end
    else
      _menu.key(n,z) -- always 1,1
    end
    -- key 2/3 pass
  else
    _menu.key(n,z)
  end
  screen.ping()
end

-- _menu.set mode
--- macOS window (matron/src/platform/macos/sdl_bridge.cc): the device has a button row
-- with the four pages, GRID, MAIDEN and MANUAL; the page buttons light up
local function show_page()
  if _norns.show_control then
    local p = 0
    if _menu.mode then p = tab.key(_menu.panels, _menu.page) or _menu.panel end
    _norns.show_control(3, p, 0)
  end
end

-- MIC: what norns' input hears. "mic": the Mac's own input (microphone or interface,
-- system:capture -> crone:input_1/2), "system": every other app's sound (a video in a
-- browser ...), "app": one app (Devices > Audio Input), "off": nothing. the Mac's input is
-- unplugged and plugged back in, so loud speakers cannot feed back into the microphone; the
-- apps are tapped by the window (_norns.app_input), and still play directly: their monitor
-- goes to TAPE only (_norns.monitor_out). the button goes MIC > SYS > OFF.
-- A missing setting used to mean MIC, even on first launch. Require an explicit
-- choice in ~/.norns-input. Keep ~/.mic-off for older builds.
_menu.input = "off"
_menu.mic_live = false
local MIC_OFF = "/home/we/.mic-off"
local INPUT_KEPT = "/home/we/.norns-input"
local mic_checked = false
local INPUT_SHOWN = {off = 0, mic = 1, system = 2, app = 3}
local INPUT_LABEL = {off = "off", mic = "mic / interface", system = "all apps (system audio)"}

local function show_input()
  if _norns.show_control then _norns.show_control(4, INPUT_SHOWN[_menu.input] or 0, 0) end
end

-- mode "mic", "system", "app" (bundle id and name of the app) or "off"; quiet: no note on
-- the device
function _menu.set_input(mode, bundle, name, quiet)
  if (mode == "system" or mode == "app") and not _norns.app_input then mode = "off" end
  if mode == "app" and not bundle then mode = "off" end
  if mode == "mic" then audio.connect_capture() else audio.disconnect_capture() end
  _menu.mic_live = mode == "mic"
  -- other apps keep playing: the monitor of them goes to TAPE only, not heard a second time
  if _norns.monitor_out then _norns.monitor_out(mode ~= "system" and mode ~= "app") end
  if _norns.app_input then
    local label = not quiet and (INPUT_LABEL[mode] or name or bundle) or nil
    if mode == "system" then
      _norns.app_input("system", label)
    elseif mode == "app" then
      _norns.app_input(bundle, label)
    else
      _norns.app_input(nil, label)
    end
  end
  _menu.input = mode
  if mode == "mic" then
    os.remove(MIC_OFF)
  else
    local f = io.open(MIC_OFF, "w")
    if f then f:close() end
  end
  if mode == "mic" or mode == "system" or mode == "app" then
    local f = io.open(INPUT_KEPT, "w")
    if f then
      f:write(mode, "\n", bundle or "", "\n", name or "", "\n")
      f:close()
    end
  else
    os.remove(INPUT_KEPT)
  end
  show_input()
end

-- the Mac's own input on or off (as before there were apps to hear)
function _menu.set_mic(live)
  _menu.set_input(live and "mic" or "off")
end

-- Devices > Audio Input chose (platform/macos/mac_menu.m)
_norns.input_chosen = function(mode, bundle, name)
  _menu.set_input(mode, bundle ~= "" and bundle or nil, name ~= "" and name or nil)
end

-- the tap stopped on its own (the window said why)
_norns.input_ended = function()
  if _menu.input == "system" or _menu.input == "app" then _menu.set_input("off", nil, nil, true) end
end

-- the MIC button
local INPUT_NEXT = {mic = "system", system = "off", off = "mic", app = "off"}
function _menu.next_input()
  local mode = INPUT_NEXT[_menu.input] or "mic"
  if mode == "system" and not _norns.app_input then mode = "off" end
  _menu.set_input(mode)
end

-- Crone starts disconnected. Never briefly enable MIC while restoring another source.
function _menu.check_mic()
  if mic_checked or not _norns.show_control then return end
  mic_checked = true
  local f = io.open(INPUT_KEPT)
  if f then
    local mode, bundle, name = f:read("l"), f:read("l"), f:read("l")
    f:close()
    if mode == "mic" and not util.file_exists(MIC_OFF) then
      _menu.set_input("mic", nil, nil, true)
      return
    end
    -- not on Windows: the plugin and the module have no button to switch it off again
    if (mode == "system" and not _norns.show_controller) or (mode == "app" and bundle and bundle ~= "") then
      -- said on the device
      _menu.set_input(mode, bundle ~= "" and bundle or nil, name ~= "" and name or nil)
      return
    end
  end
  _menu.set_input("off", nil, nil, true)
end
hook.system_post_startup:register("menu-mic", _menu.check_mic)

-- the OUT fader and MUTE right of E3 on the window: output_level, as on the MIX page.
-- MUTE keeps the level it had and gives it back; the level saved for the next start is that
-- one, not silence
local out_unmuted = nil

local function show_output()
  if _norns.show_control and params.lookup["output_level"] then
    _norns.show_control(5, math.floor(params:get_raw("output_level") * 1000 + 0.5), out_unmuted and 1 or 0)
  end
end

-- output_level changed (its action, lua/core/audio.lua)
function _menu.output_changed(db)
  if out_unmuted then
    if db == -math.huge then
      norns.state.mix.output = out_unmuted
    else
      -- turned up while muted: no longer muted
      out_unmuted = nil
    end
  end
  show_output()
end

_norns.output_fader = function(raw)
  out_unmuted = nil
  params:set_raw("output_level", tonumber(raw) or 0)
end

-- double click on the fader: 0 dB
_norns.output_reset = function()
  out_unmuted = nil
  params:set("output_level", 0)
end

_norns.output_step = function(d)
  params:delta("output_level", tonumber(d) or 0)
end

_norns.output_mute = function()
  if out_unmuted then
    local db = out_unmuted
    out_unmuted = nil
    params:set("output_level", db)
  else
    out_unmuted = params:get("output_level")
    params:set("output_level", -math.huge)
  end
  show_output()
end

hook.system_post_startup:register("menu-out", show_output)

-- the mouse on the oled (x 0-127, y 0-63; kind "down", "drag", "up", "wheel" with its
-- steps), for the menu page that takes it (MIX)
_norns.screen_mouse = function(x, y, kind, value)
  local page = _menu.mode and m[_menu.page]
  if page and page.mouse then
    page.mouse(tonumber(x), tonumber(y), kind, tonumber(value) or 0)
  end
end

-- 1-4: menu page (clicking the page that is up goes back to the script), 5: the manual of
-- Verdandi (the macOS app), 6: the next audio input (MIC > SYS > OFF)
-- Windows, SETUP > MIDI controller: the device goes to port 1, which most scripts listen to
-- SETUP > "send this script to norns" (Windows): the loaded script's folder under dust/code
_norns.send_loaded_script = function()
  local path = norns.state.script or ""
  local folder = ""
  if path:sub(1, #_path.code) == _path.code then
    folder = path:sub(#_path.code + 1):match("^([^/]+)/") or ""
  end
  _norns.send_script(folder)
end

-- a file dropped on Noodles (windows/vst3/drop_sample.h) goes into the running script, if it
-- has a parameter for a file: the first one still empty, else the first
_norns.load_dropped = function()
  local f = io.open(_path.audio .. "dropped/.last")
  if not f then return end
  local name = f:read("*l")
  f:close()
  if not name or name == "" or norns.state.script == "" then return end
  local first, empty
  for i, p in ipairs(params.params) do
    if p.t == params.tFILE then
      first = first or i
      local v = p:get()
      if not empty and (v == nil or v == "" or v == "-" or v == _path.audio) then empty = i end
    end
  end
  if empty or first then params:set(empty or first, _path.audio .. "dropped/" .. name) end
end

-- the DAW plugin's 16 knobs send CC 1-16 on channel 1. a right click on one gives it a
-- parameter of the script: an ordinary PMAP, saved with the script. the list and the knobs'
-- names go to a file the plugin reads (windows/vst3/knob_params.h)
local own_params = math.huge -- the script's parameters come after this many of norns' own
local knob_channel = 1       -- the Rack module's knobs can be set to another

local function knob_port()
  for _, d in pairs(midi.devices) do
    if d.name == "virtual" then return d.port or 1 end
  end
  return 1
end

local function knob_of(id, port)
  local m = norns.pmap.data[id]
  if m and m.dev == port and m.ch == knob_channel and m.cc >= 1 and m.cc <= 16 then return m.cc end
  return 0
end

--
-- HARD: the list is the hardware script's, the knobs' parameters are kept here (by the id, per
-- script) and a turned knob is sent there as lua. nothing is installed on that norns
local hw = {script = "", list = {}, knobs = {}, coarse = {}}

-- the loaded script's parameters come after norns' own, which end with the CLOCK group
local HW_LIST = [[do local o,base,g,l={norns.state.shortname or ""},0,"",0 ]]
  .. [[for i,p in ipairs(params.params) do if p.t==params.tGROUP and p.name=="CLOCK" and base==0 then base=i+p.n end end ]]
  .. [[for i,p in ipairs(params.params) do local inside=l>0 if inside then l=l-1 end ]]
  .. [[if p.t==params.tGROUP then g,l=p.name,p.n elseif i>base and (p.t==1 or p.t==2 or p.t==3 or p.t==5 or p.t==9) and params:visible(i) then ]]
  .. [[local v="" pcall(function() if p.t==3 or p.t==5 then v=params:get_raw(i) else local r=params:get_range(i) v=(params:get(i)-r[1])/(r[2]-r[1]) end v=string.format("%.3f",v) end) ]]
  .. [[o[#o+1]=params:get_id(i).."\t"..(inside and g or "").."\t"..p.name.."\t"..v end end ]]
  .. [[print("NOODLESP:"..table.concat(o,"\30").."\29") end]]

local function hw_file()
  return _path.data .. "noodles_hw_knobs/" .. hw.script .. ".txt"
end

-- the X/Y pad in Noodles' window: slots 1-3 follow X, 4-6 follow Y. each script keeps its own
-- a slot's amount (0-100) is how much of the parameter's range the pad moves it over: 100
-- the whole of it, 10 a tenth, around where the parameter was
local xy = {file = nil, ids = {}, amount = {}}

local function xy_load()
  local hard = _norns.hw_on and _norns.hw_on()
  local name = hard and hw.script or norns.state.shortname
  local file = name and name ~= "" and _path.data .. (hard and "noodles_hw_xy/" or "noodles_xy/") .. name .. ".txt"
  if file == xy.file then return end
  xy.file, xy.ids, xy.amount = file, {}, {}
  noodles_xy = nil
  local f = file and io.open(file)
  -- on HARD, a script with none of its own starts with what it has here
  if not f and file and hard then f = io.open(_path.data .. "noodles_xy/" .. name .. ".txt") end
  if not f then return end
  for line in f:lines() do
    local slot, id, amount = line:match("^(%d+)\t([^\t]*)\t?(%d*)$")
    if slot then xy.ids[tonumber(slot)], xy.amount[tonumber(slot)] = id, tonumber(amount) end
  end
  f:close()
end

local function xy_save(hard)
  util.make_dir(_path.data .. (hard and "noodles_hw_xy" or "noodles_xy"))
  local f = io.open(xy.file, "w")
  if not f then return end
  for k, id in pairs(xy.ids) do f:write(k, "\t", id, "\t", xy.amount[k] or 100, "\n") end
  f:close()
end

-- one slot's parameter goes to v (0-1). below the full amount: around the value it had,
-- which is looked at again when something else has moved it since. also run on the
-- hardware norns (HARD), so it uses nothing from here
local XY_APPLY = [[local i,v,d,k=... if not params.lookup[i] then return end
local t=params:t(i) local c=t==params.tCONTROL or t==params.tTAPER
local r=not c and params:get_range(i)
local function get() if c then return params:get_raw(i) end return (params:get(i)-r[1])/(r[2]-r[1]) end
noodles_xy=noodles_xy or {}
local s=nil
if d<1 then
  s=noodles_xy[k]
  if not s or s.i~=i or s.d~=d or math.abs(get()-s.w)>0.002 then s={i=i,d=d,b=get()} end
  v=s.b+(v-s.b)*d
end
noodles_xy[k]=s
if c then params:set_raw(i,v) else params:set(i,util.round(util.linlin(0,1,r[1],r[2],v))) end
if s then s.w=get() end]]
local xy_apply = load(XY_APPLY)

-- the slots that have a parameter, for the window: its place in the list and its name
local function xy_lines(out)
  xy_load()
  local hard = _norns.hw_on and _norns.hw_on()
  for slot = 1, 6 do
    local id = xy.ids[slot]
    if id then
      local index, name
      if hard then
        for i, p in ipairs(hw.list) do
          if p.id == id then index, name = i, p.name end
        end
      else
        index = params.lookup[id]
        name = index and params.params[index].name
      end
      if name then
        out[#out + 1] = table.concat({"X", slot, index, (tostring(name):gsub("[\t\r\n]", " "))}, "\t")
        out[#out + 1] = table.concat({"A", slot, xy.amount[slot] or 100}, "\t")
      end
    end
  end
end

local function write_list(out)
  xy_lines(out)
  local f = io.open(_path.data .. "noodles_params.txt", "w")
  if not f then return end
  f:write(table.concat(out, "\n"), "\n")
  f:close()
end

local function write_hw()
  local out = {}
  for i, p in ipairs(hw.list) do
    local knob = 0
    for k, id in pairs(hw.knobs) do
      if id == p.id then
        knob, out[#out + 1] = k, table.concat({"N", k, p.name}, "\t")
        if p.value then out[#out + 1] = table.concat({"V", k, p.value}, "\t") end -- where it is
      end
    end
    out[#out + 1] = table.concat({"P", i, knob, p.group, p.name}, "\t")
  end
  write_list(out)
end

_norns.hw_params = function(text)
  if text == hw.text then return end -- asked every few seconds (hw_poll)
  hw.text = text
  local records = {}
  for record in (text .. "\30"):gmatch("([^\30]*)\30") do records[#records + 1] = record end
  local script = records[1] or ""
  hw.list = {}
  for i = 2, #records do
    local id, group, name, value = records[i]:match("^([^\t]*)\t([^\t]*)\t([^\t]*)\t?([%d%.%-]*)$")
    if id then hw.list[#hw.list + 1] = {id = id, group = group, name = name, value = tonumber(value)} end
  end
  if script ~= hw.script then
    hw.script, hw.knobs, hw.coarse = script, {}, {}
    local f = io.open(hw_file())
    if f then
      for line in f:lines() do
        local k, id = line:match("^(%d+)\t(.*)$")
        if k then hw.knobs[tonumber(k)] = id end
      end
      f:close()
    elseif norns.state.shortname == script then
      -- no knobs of its own yet: the ones this script has here
      local port = knob_port()
      for i = 1, #params.params do
        local id = params:get_id(i)
        local k = id and knob_of(id, port) or 0
        if k > 0 then hw.knobs[k] = id end
      end
    end
  end
  write_hw()
end

-- the script there, its parameters and their values may change at any time (windows/sdl_window.cc)
_norns.hw_poll = function()
  if _norns.hw_on and _norns.hw_on() then _norns.hw_ask(HW_LIST) end
end

local function hw_assign(knob, index)
  local p = hw.list[index]
  hw.knobs[knob] = nil
  if p then
    for k, id in pairs(hw.knobs) do
      if id == p.id then hw.knobs[k] = nil end
    end
    hw.knobs[knob] = p.id
  end
  util.make_dir(_path.data .. "noodles_hw_knobs")
  local f = io.open(hw_file(), "w")
  if f then
    for k, id in pairs(hw.knobs) do f:write(k, "\t", id, "\n") end
    f:close()
  end
  write_hw()
end

-- true: the CC was a knob's and is the hardware's
_norns.hw_midi = function(data)
  if not (_norns.hw_on and _norns.hw_on()) or data[1] ~= 175 + knob_channel then return false end
  local cc, v = data[2], data[3]
  local knob, s
  if cc >= 1 and cc <= 16 then
    knob, s = cc, v / 127
    hw.coarse[knob] = v
  elseif cc >= 33 and cc <= 48 then
    knob = cc - 32
    s = ((hw.coarse[knob] or 0) * 128 + v) / 16383
  else
    return false
  end
  local id = hw.knobs[knob]
  if id then
    _norns.hw_knob(knob - 1, string.format(
      'do local i,v=%q,%.5f if params.lookup[i] then local t=params:t(i) if t==params.tCONTROL or t==params.tTAPER then params:set_raw(i,v) else local r=params:get_range(i) params:set(i,util.round(util.linlin(0,1,r[1],r[2],v))) end end end',
      id, s))
  end
  return true
end

-- with HARD on, what is played here (KEYS, the DAW or module, the picked controller) plays the
-- hardware's script instead. a note ends where it began
local hw_sounding = {}
_norns.hw_play = function(d, data)
  if not (d.name == "virtual" or d.name == "Noodles keys" or d.port == 1) then return false end
  if data[1] < 128 or data[1] >= 240 then return false end
  local kind, key = data[1] & 0xf0, d.id * 2048 + (data[1] & 0x0f) * 128 + (data[2] or 0)
  if kind == 0x80 or (kind == 0x90 and data[3] == 0) then
    if not hw_sounding[key] then return false end
    hw_sounding[key] = nil
  else
    local on = _norns.hw_on and _norns.hw_on() or false
    if kind == 0x90 then hw_sounding[key] = on or nil end
    if not on then return false end
  end
  _norns.hw_note(data[1], data[2], data[3] or 0)
  return true
end

-- HARD went on or off: the knobs' names and list follow
_norns.hw_changed = function()
  hw.coarse, hw.text = {}, nil
  _norns.knob_params()
end

_norns.knob_params = function(channel)
  knob_channel = channel or knob_channel
  if _norns.hw_on and _norns.hw_on() then
    _norns.hw_ask(HW_LIST)
    return
  end
  local function plain(s) return (tostring(s or ""):gsub("[\t\r\n]", " ")) end
  local port, out, names = knob_port(), {}, {}
  local kinds = {[params.tNUMBER] = true, [params.tOPTION] = true, [params.tCONTROL] = true,
                 [params.tTAPER] = true, [params.tBINARY] = true}
  local group, left = "", 0
  for i, p in ipairs(params.params) do
    local inside = left > 0
    if inside then left = left - 1 end
    if p.t == params.tGROUP then
      group, left = p.name, p.n
    else
      local id = params:get_id(i)
      local knob = knob_of(id, port)
      if knob > 0 then names[knob] = plain(p.name) end
      if i > own_params and kinds[p.t] and params:visible(i) and params:get_allow_pmap(i) then
        out[#out + 1] = table.concat({"P", i, knob, inside and plain(group) or "", plain(p.name)}, "\t")
      end
    end
  end
  for knob, name in pairs(names) do out[#out + 1] = table.concat({"N", knob, name}, "\t") end
  write_list(out)
end

-- a knob in Noodles' own window (v: 0-16383): the MIDI the plugin's sends, coarse first
_norns.window_knob = function(knob, v)
  if _norns.window_arc_follow then _norns.window_arc_follow() end
  for id, d in pairs(midi.devices) do
    if d.name == "virtual" then
      local status = 175 + knob_channel
      _norns.midi.event(id, {status, knob, v >> 7})
      _norns.midi.event(id, {status, knob + 32, v & 127})
      return
    end
  end
end

-- the virtual arc's rings from a MIDI controller: CC 17-20 turn (endless knobs, two's
-- complement) and 21-24 push, unless others were learned. only while that arc is there, so
-- scripts keep those CCs otherwise. kept in dust/data/noodles_arc_midi.txt
local arc_map, arc_learning, arc_last = nil, nil, {}
local ARC_TICKS, ARC_STEP = 4, 8 -- arc ticks for one step of an endless and of a normal knob

local function arc_defaults()
  local map = {}
  for n = 1, 4 do
    map[n] = {turn = {0xb0, 16 + n}, endless = true, push = {0xb0, 20 + n}}
  end
  return map
end

local function arc_file()
  return _path.data .. "noodles_arc_midi.txt"
end

local function arc_load()
  if arc_map then return arc_map end
  arc_map = arc_defaults()
  local f = io.open(arc_file())
  if f then
    for line in f:lines() do
      local n, ts, tc, e, ps, pc = line:match("^(%d) (%d+) (%d+) (%d) (%d+) (%d+)$")
      if n then
        arc_map[tonumber(n)] = {turn = {tonumber(ts), tonumber(tc)}, endless = e == "1", push = {tonumber(ps), tonumber(pc)}}
      end
    end
    f:close()
  end
  return arc_map
end

local function arc_save()
  local f = io.open(arc_file(), "w")
  if not f then return end
  for n, m in ipairs(arc_map) do
    f:write(n, " ", m.turn[1], " ", m.turn[2], " ", m.endless and 1 or 0, " ", m.push[1], " ", m.push[2], "\n")
  end
  f:close()
end

-- what: 1 an endless knob, 2 a normal one, 3 the push button
_norns.arc_learn = function(ring, what)
  arc_load()
  arc_learning = {ring = ring, what = what}
end

_norns.arc_midi_reset = function()
  arc_map, arc_learning, arc_last = arc_defaults(), nil, {}
  arc_save()
end

local function arc_there()
  for _, d in pairs(arc.devices) do
    if d.name:find("monome arc virtual", 1, true) then return true end
  end
  return false
end

-- true: the message was one of the arc's
_norns.arc_midi = function(data)
  local status, cc, v = data[1], data[2], data[3]
  if not _norns.window_arc_turn or not status or status & 0xf0 ~= 0xb0 or not arc_there() then
    return false
  end
  arc_load()
  if arc_learning then
    local m = arc_map[arc_learning.ring]
    if arc_learning.what == 3 then
      m.push = {status, cc}
    else
      m.turn, m.endless = {status, cc}, arc_learning.what == 1
    end
    arc_last[arc_learning.ring] = nil
    arc_learning = nil
    arc_save()
    return true
  end
  for n, m in ipairs(arc_map) do
    if status == m.turn[1] and cc == m.turn[2] then
      local ticks = 0
      if m.endless then
        ticks = (v < 64 and v or v - 128) * ARC_TICKS
      else
        if arc_last[n] then ticks = (v - arc_last[n]) * ARC_STEP end
        arc_last[n] = v
      end
      if ticks ~= 0 then _norns.window_arc_turn(n, ticks) end
      return true
    end
    if status == m.push[1] and cc == m.push[2] then
      _norns.window_arc_push(n, v >= 64 and 1 or 0)
      return true
    end
  end
  return false
end

-- index 0 takes the slot's parameter away
_norns.xy_assign = function(slot, index)
  xy_load()
  if not xy.file then return end
  local hard = _norns.hw_on and _norns.hw_on()
  if hard then
    xy.ids[slot] = hw.list[index] and hw.list[index].id
  else
    xy.ids[slot] = index > 0 and params:get_id(index) or nil
  end
  xy.amount[slot] = 100
  xy_save(hard)
  if hard then write_hw() else _norns.knob_params() end
end

-- how much the pad moves a slot's parameter, 0-100
_norns.xy_amount = function(slot, amount)
  xy_load()
  if not xy.file or not xy.ids[slot] then return end
  xy.amount[slot] = util.clamp(math.floor(amount), 0, 100)
  -- a mod's controller shows it too, without waiting for the list
  if _norns.xy_amount_moved then _norns.xy_amount_moved(slot, xy.amount[slot]) end
  local hard = _norns.hw_on and _norns.hw_on()
  xy_save(hard)
  if hard then write_hw() else _norns.knob_params() end
end

-- the pad moved (0-1; nil: that way did not)
_norns.xy = function(x, y)
  if _norns.window_arc_follow then _norns.window_arc_follow() end
  xy_load()
  local hard = _norns.hw_on and _norns.hw_on()
  for slot = 1, 6 do
    local v
    if slot <= 3 then v = x else v = y end
    local id = xy.ids[slot]
    local d = (xy.amount[slot] or 100) / 100
    if v and id then
      if hard then
        _norns.hw_knob(15 + slot, string.format(
          'do local f=function(...) %s end f(%q,%.5f,%.2f,%d) end', XY_APPLY:gsub("\n", " "), id, v, d, slot))
      else
        xy_apply(id, v, d, slot)
      end
    end
  end
  if _menu.mode then _menu.redraw() end
end

-- index 0 takes the knob's parameter away
_norns.knob_assign = function(knob, index)
  if _norns.hw_on and _norns.hw_on() then return hw_assign(knob, index) end
  local port = knob_port()
  local taken = {}
  for id in pairs(norns.pmap.data) do
    if knob_of(id, port) == knob then taken[#taken + 1] = id end
  end
  for _, id in ipairs(taken) do norns.pmap.remove(id) end
  local id = index > 0 and params:get_id(index)
  if id then
    local m = norns.pmap.data[id]
    if not m then
      norns.pmap.new(id)
      m = norns.pmap.data[id]
      local t = params:t(index)
      if t == params.tNUMBER or t == params.tOPTION or t == params.tBINARY then
        local r = params:get_range(index)
        m.out_lo, m.out_hi = r[1], r[2]
      end
      m.dev, m.ch, m.cc = port, knob_channel, knob
    end
    norns.pmap.assign(id, port, knob_channel, knob)
  end
  if norns.state.script ~= "" then norns.pmap.write() else _norns.knob_params() end
  if _menu.mode then _menu.redraw() end
end

if _norns.show_controller then -- Windows
  hook.script_pre_init:register("noodles-knobs", function() own_params = params.count end)
  hook.script_post_init:register("noodles-knobs", function() _norns.knob_params() end)
  hook.script_post_cleanup:register("noodles-knobs", function() own_params = math.huge end)
  hook.system_post_startup:register("noodles-knobs", function()
    -- the list follows the PMAP however it changes
    for _, name in ipairs{"read", "write"} do
      local plain = norns.pmap[name]
      norns.pmap[name] = function(...)
        plain(...)
        _norns.knob_params()
      end
    end
    _norns.knob_params()
  end)
end

_norns.midi_controller = function(name)
  -- the plugin's and module's "virtual" needs no port: it goes along with port 1 (core/midi.lua)
  for i = 1, 16 do
    if midi.vports[i].name == "virtual" then midi.vports[i].name = "none" end
  end
  local old = midi.vports[1].name
  if name == old then return midi.update_devices() end
  local from
  for i = 2, 16 do
    if midi.vports[i].name == name then from = i end
  end
  -- what was on port 1 changes places with it, or moves to a free port
  if not from and old ~= "none" then
    for i = 16, 2, -1 do
      if midi.vports[i].name == "none" then from = i end
    end
  end
  if from then midi.vports[from].name = old end
  midi.vports[1].name = name
  midi.update_devices()
  norns.state.save()
end

_norns.window_button = function(n)
  if n >= 1 and n <= 4 then
    if _menu.mode and _menu.page == _menu.panels[n] and not _menu.locked then
      _menu.set_mode(false)
    else
      if not _menu.mode then _menu.set_mode(true) end
      _menu.goto_panel(n)
    end
  elseif n == 5 and _norns.open_url then
    local manual = os.getenv("NORNS_MANUAL")
    if manual then _norns.open_url(manual) end
  elseif n == 6 then
    _menu.next_input()
  elseif n == 7 then
    _menu.set_input("off")
  elseif n > 10 then
    -- picked in the input menu (Windows, sdl_window.cc), one byte: 10 + k is the k-th
    -- stereo pair, 100 + i is input i on both sides
    local spec = n > 100 and tostring(n - 100) or ((n - 10) * 2 - 1) .. "," .. (n - 10) * 2
    audio.set_capture_choice(spec)
    audio.disconnect_capture()
    _menu.set_input("mic")
  end
end

_menu.set_mode = function(mode)
  if mode == false then -- ACTIVATE PLAY MODE
    if _menu.mode == true then _norns.screen_restore() end
    _menu.mode = false
    m[_menu.page].deinit()
    screen.clear()
    screen.update()
    redraw = norns.script.redraw
    refresh = norns.script.refresh
    _menu.key = key
    norns.encoders.callback = enc
    norns.enc.resume()
    redraw()
  elseif mode == true then -- ACTIVATE MENU MODE
    if _menu.mode == false then _norns.screen_save() end
    _menu.mode = true
    _menu.alt = false
    redraw = norns.none
    refresh = norns.none
    screen.font_face(1)
    screen.font_size(8)
    screen.line_width(1)
    norns.encoders.callback = _menu.enc
    norns.encoders.set_accel(1,false)
    norns.encoders.set_sens(1,8)
    norns.encoders.set_accel(2,false)
    norns.encoders.set_sens(2,2)
    norns.encoders.set_accel(3,true)
    norns.encoders.set_sens(3,2)
    _menu.set_page(_menu.page)
  end
  show_page()
end

-- set page
_menu.set_page = function(page)
  m[_menu.page].deinit()
  _menu.page = page
  _menu.key = m[page].key
  _menu.penc = m[page].enc
  _menu.redraw = m[page].redraw
  _menu.refresh = m[page].refresh
  _menu.keyboardcode = m[page].keycode
  _menu.keyboardchar = m[page].keychar
  _menu.custom_gamepad_axis = m[page].gamepad_axis
  _menu.custom_gamepad_dpad = m[page].gamepad_dpad
  _menu.custom_gamepad_button = m[page].gamepad_button
  _menu.custom_gamepad_analog = m[page].gamepad_analog
  m[page].init()
  _menu.redraw()
  show_page()
end

-- go to one of the four pages (MIX TAPE HOME PARAMS), keeping E1 in step
function _menu.goto_panel(n)
  _menu.panel = n
  _menu.set_page(_menu.panels[n])
end

-- draw panel indicator
function _menu.draw_panel()
  if _menu.shownav then
    screen.aa(1)
    screen.line_width(1)
    for i = 1,4 do
      screen.level(i == _menu.panel and 8 or 2)
      screen.move((i-1)*33,0)
      screen.line_rel(30,0)
      screen.stroke()
    end
  end
end

-- global menu keys
function _menu.keycode(c,value)
  -- those are globals and can't be overriden by a sub-menu
  if value>0 then
    if c=="F1" then
      _menu.goto_panel(1)
      return
    elseif c=="F2" then
      _menu.goto_panel(2)
      return
    elseif c=="F3" then
      _menu.goto_panel(3)
      return
    elseif c=="F4" then
      _menu.goto_panel(4)
      return
    end
  end

  -- if a sub-menu defines its own handler, it takes precedence...
  if _menu.keyboardcode then
    _menu.keyboardcode(c,value)
    return
  end

  -- ... otherwise we use those default bindings in most places

  -- E2 emu (scolling)
  if value>0 then
    if c=="DOWN" then
      _menu.penc(2,1)
    elseif c=="UP" then
      _menu.penc(2,-1)
    elseif c=="PAGEDOWN" then
      _menu.penc(2,6)
    elseif c=="PAGEUP" then
      _menu.penc(2,-6)
    end
  end

  -- K2/K3 emu
  if value==1 or value==0 then
    if c=="LEFT" then
      _menu.key(2,value)
    elseif c=="RIGHT" then
      _menu.key(3,value)
    end
  end

  -- parameter change with +/-
  if c=="MINUS" then
    _menu.penc(3,value*-1)
  elseif c=="EQUAL" then
    _menu.penc(3,value)
  end
end

function _menu.keychar(c)
  if _menu.keyboardchar then _menu.keyboardchar(c) end
end

function _menu.gamepad_axis(_sensor_axis,_value)

  -- if a sub-menu defines its own handler, it takes precedence...
  if _menu.custom_gamepad_axis then
    _menu.custom_gamepad_axis(_sensor_axis,_value)
    return
  end

  if gamepad.down() then
    _menu.penc(2,1)
  elseif gamepad.up() then
    _menu.penc(2,-1)
  elseif gamepad.left() then
    _menu.key(2,1)
  elseif gamepad.right() then
    _menu.key(3,1)
  end
end

function _menu.gamepad_button(b,value)

  if value == 1 and (b == "L1" or b == "R1") then
    local delta = b == "R1" and 1 or -1
    local c = next_panel(delta)
    if c ~= _menu.panel then
      _menu.shownav = true
      _menu.panel = c
      _menu.set_page(_menu.panels[_menu.panel])
      nav_vanish:start()
    end
  end

  -- if a sub-menu defines its own handler, it takes precedence...
  if _menu.custom_gamepad_button then
    _menu.custom_gamepad_button(b,value)
    return
  end

  if value==1 or value==0 then
    if b == "B" then
      _menu.key(2,value)
    elseif b == "A" then
      _menu.key(3,value)
    end
  end
end

-- interfaces

m["HOME"] = require 'core/menu/home'
m["SELECT"] = require 'core/menu/select'
m["PREVIEW"] = require 'core/menu/preview'
m["PARAMS"] = require 'core/menu/params'
m["SYSTEM"] = require 'core/menu/system'
m["DISPLAY"] = require 'core/menu/display'
m["DEVICES"] = require 'core/menu/devices'
m["WIFI"] = require 'core/menu/wifi'
m["SETTINGS"] = require 'core/menu/settings'
m["RESTART"] = require 'core/menu/restart'
m["RESET"] = require 'core/menu/reset'
m["AUDIO"] = require 'core/menu/audio'
m["UPDATE"] = require 'core/menu/update'
m["SLEEP"] = require 'core/menu/sleep'
m["MIX"] = require 'core/menu/mix'
m["TAPE"] = require 'core/menu/tape'
m["MODS"] = require 'core/menu/mods'
