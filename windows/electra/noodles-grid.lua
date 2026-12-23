-- Noodles grid: the Electra One as a 16 x 8 grid for Noodles (with the
-- electragrid mod). Each row is its own control, so a light redraws one row.
--
-- touch a pad: it sends a note on channel 16, note = row * 16 + column
-- notes coming in on channel 16 light the pads (velocity = level * 8)

local COLS, ROWS, CELL = 16, 8, 64
local HIGH = 60        -- pad height: a little under square, to leave room below
local BAR = 62         -- the menu line
local CHANNEL = 16

local leds = {}       -- lit from Noodles, 0-15
local held = {}       -- how many fingers are on each pad
local finger = {}     -- the pad under each finger
local names = {}      -- what the script calls each pad

for i = 0, COLS * ROWS - 1 do
    leds[i] = 0
    held[i] = 0
    names[i] = ""
end

local COLOURS = {}
for level = 0, 15 do
    local r = 0x18 + (0xF4 - 0x18) * level // 15
    local g = 0x18 + (0x95 - 0x18) * level // 15
    local b = 0x18 - 0x18 * level // 15
    COLOURS[level] = r * 65536 + g * 256 + b
end
local HELD = 0xFFFFFF

local rows = {}
for y = 0, ROWS - 1 do rows[y] = controls.get(y + 1) end
local status = controls.get(ROWS + 1)

-- place them here as well, whatever the editor does with the preset's layout
for y = 0, ROWS - 1 do rows[y]:setBounds({ 0, 4 + y * HIGH, COLS * CELL, HIGH }) end
status:setBounds({ 0, 4 + ROWS * HIGH, COLS * CELL, BAR })

-- while the menu is open a repaint would draw over it, so none are asked for.
-- the controller paints us again when the menu closes: that is how we know
local menu = nil      -- when the menu was opened

local function repaint(i)
    if not menu then rows[i // COLS]:repaint() end
end

local function repaintAll()
    for y = 0, ROWS - 1 do rows[y]:repaint() end
    status:repaint()
end

local function menuGone()
    if menu and controller.uptime() - menu > 500 then
        menu = nil
        repaintAll()
    end
end

local function press(i)
    held[i] = held[i] + 1
    if held[i] == 1 then
        midi.sendNoteOn(PORT_1, CHANNEL, i, 127)
        repaint(i)
    end
end

local function release(i)
    held[i] = math.max(0, held[i] - 1)
    if held[i] == 0 then
        midi.sendNoteOff(PORT_1, CHANNEL, i, 0)
        repaint(i)
    end
end

for y = 0, ROWS - 1 do
    rows[y]:setPaintCallback(function(control)
        menuGone()
        for x = 0, COLS - 1 do
            local i = y * COLS + x
            graphics.setColor(held[i] > 0 and HELD or COLOURS[leds[i]])
            graphics.fillRect(x * CELL + 3, 3, CELL - 6, HIGH - 6)
            if names[i] ~= "" then
                -- dark letters on a bright pad, light ones on a dim pad
                local bright = held[i] > 0 or leds[i] >= 8
                graphics.setColor(bright and 0x000000 or 0xFFFFFF)
                graphics.print(x * CELL + 3, 22, names[i], CELL - 6, CENTER)
            end
        end
    end)

    -- a finger can slide out of the row it started in, so work out the pad
    -- from its position on the whole grid
    rows[y]:setTouchCallback(function(control, event)
        if menu then menu = nil; repaintAll() end   -- a pad was touched: no menu
        local was = finger[event.id]
        if event.type == DOWN or event.type == MOVE then
            local px = math.floor(event.x)
            local py = y * HIGH + math.floor(event.y)
            local now = nil
            if px >= 0 and py >= 0 and px < COLS * CELL and py < ROWS * HIGH then
                now = (py // HIGH) * COLS + px // CELL
            end
            if now ~= was then
                if was then release(was) end
                if now then press(now) end
                finger[event.id] = now
            end
        elseif event.type == UP then
            if was then
                release(was)
                finger[event.id] = nil
            end
        end
    end)
end

local touched = false

status:setPaintCallback(function(control)
    menuGone()
    graphics.setColor(touched and 0xF49500 or 0x303030)
    graphics.fillRect(0, 2, COLS * CELL, BAR - 2)
    graphics.setColor(touched and 0x000000 or 0xFFFFFF)
    graphics.print(8, 22, "Noodles grid", COLS * CELL - 16, LEFT)
    graphics.print(0, 22, "tap here for the menu", COLS * CELL, CENTER)
end)

-- a swipe cannot start on the pads, so this line opens the main menu
status:setTouchCallback(function(control, event)
    if event.type == UP then
        touched = false          -- drawn when the menu closes, not now
        menu = controller.uptime()
        commands.run("openMenu")
    elseif not touched then
        menu = nil
        touched = true
        control:repaint()
    end
end)

local function light(channel, note, velocity)
    if channel ~= CHANNEL or note >= COLS * ROWS then return end
    local level = velocity // 8
    if leds[note] ~= level then
        leds[note] = level
        repaint(note)
    end
end

function midi.onNoteOn(midiInput, channel, note, velocity)
    light(channel, note, velocity)
end

function midi.onNoteOff(midiInput, channel, note, velocity)
    light(channel, note, 0)
end

-- names from Noodles: CC number = pad, 0 empties it, then one letter at a time
function midi.onControlChange(midiInput, channel, pad, value)
    if channel ~= CHANNEL or pad >= COLS * ROWS then return end
    if value == 0 then
        names[pad] = ""
    elseif #names[pad] < 4 then
        names[pad] = names[pad] .. string.char(value)
    end
    repaint(pad)
end

for y = 0, ROWS - 1 do rows[y]:repaint() end
status:repaint()
-- ask Noodles to send all its lights
midi.sendControlChange(PORT_1, CHANNEL, 119, 1)
