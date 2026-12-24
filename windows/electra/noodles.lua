-- Noodles: the Electra One as the Noodles buttons, keys and knobs on page 1, a
-- 16 x 8 grid on page 2 and a four ring arc on page 3, for Noodles (with the electragrid mod).
--
-- grid: a pad sends a note on channel 16, note = row * 16 + column; notes coming
-- in on channel 16 light the pads (velocity = level * 8)
-- arc: notes in on channel 15 (rings 1, 2) and 14 (rings 3, 4) light the rings,
-- note = 64 for the second ring of the pair + LED; the middle four knobs (top row, 2-5) send their turns as
-- CC 21-24 on channel 15, value 64 + steps

local COLS, ROWS, CELL = 16, 8, 64
local HIGH = 60        -- pad height: a little under square, to leave room below
local BAR = 62         -- the menu line
local CHANNEL = 16
local ARC_A, ARC_B = 15, 14

local leds = {}       -- lit from Noodles, 0-15
local held = {}       -- how many fingers are on each pad
local finger = {}     -- the pad under each finger
local names = {}      -- what the script calls each pad
local ringNames = { "", "", "", "" }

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

-- place them here as well, whatever the editor does with the preset's layout
for y = 0, ROWS - 1 do rows[y]:setBounds({ 0, 4 + y * HIGH, COLS * CELL, HIGH }) end
controls.get(ROWS + 1):setBounds({ 0, 4 + ROWS * HIGH, COLS * CELL, BAR })

-- while the menu is open a repaint would draw over it, so none are asked for.
-- the controller paints us again when the menu closes: that is how we know
local menu = nil      -- when the menu was opened

local function repaint(i)
    if not menu then rows[i // COLS]:repaint() end
end

local function repaintAll()
    for y = 0, ROWS - 1 do rows[y]:repaint() end
    for i = ROWS + 1, 37 do
        if i < 25 or i > 32 then controls.get(i):repaint() end     -- 25-32 are bare encoders
    end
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
        if menu and event.type == DOWN then menu = nil; repaintAll() end   -- no menu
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

-- the arc page: four rings of 64
local SIZE, RADIUS, HALF = 224, 85, 4     -- HALF: half the ring's thickness
local LEFT_EDGE = (1024 - 4 * SIZE) // 2     -- the four sit together in the middle
local TOP = ROWS * HIGH          -- the height a page has above the menu line

-- drawn like the on-screen arc in Noodles: a knob with a dot, amber LEDs
local KNOB, CAP, MARK = 65, 36, 5        -- knob, its inner circle, its dot
-- the buttons under each ring: how far the arc goes for one turn of the knob
local SPEEDS = { { "1", 10 }, { "1/2", 5 }, { "1/4", 2.5 } }     -- arc steps per knob step
local speed = { 1, 1, 1, 1 }             -- which one each knob is on
local KEY_Y, KEY_W, KEY_H = 372, 62, 50  -- where the buttons are, under a ring
local KEY_X = (SIZE - 3 * KEY_W) // 2
local FACE, LINE, WHITE = 0x202020, 0x383838, 0xDEDEDE

local AMBER = {}
for level = 0, 15 do
    local r = 0x30 + (0xFF - 0x30) * level // 15
    local g = 0x30 + (0xB0 - 0x30) * level // 15
    local b = 0x30 + (0x40 - 0x30) * level // 15
    AMBER[level] = r * 65536 + g * 256 + b
end

local spare = { 0, 0, 0, 0 }             -- the part of a step not sent yet
local turned = { 0, 0, 0, 0 }            -- where each knob's dot is, in turns
local pushed = {}                        -- the knobs whose middle a finger is on

local ringLeds, rings, spot = {}, {}, {}
for n = 1, 4 do
    ringLeds[n] = {}
    for i = 0, 63 do ringLeds[n][i] = 0 end
    rings[n] = controls.get(ROWS + 1 + n)
    rings[n]:setBounds({ LEFT_EDGE + (n - 1) * SIZE, 4, SIZE, TOP })
end
-- the ring is an unbroken circle. a lit LED is three dots close together along it,
-- LED 1 at the top, and they run clockwise
for i = 0, 63 do
    spot[i] = {}
    for k = -1, 1 do
        local angle = (i + k / 3) / 64 * 2 * math.pi
        table.insert(spot[i], math.floor(SIZE / 2 + RADIUS * math.sin(angle) + 0.5))
        table.insert(spot[i], math.floor(TOP / 2 - RADIUS * math.cos(angle) + 0.5))
    end
end

local function repaintRing(n)
    if not menu then rings[n]:repaint() end
end

for n = 1, 4 do
    rings[n]:setPaintCallback(function(control)
        menuGone()
        local cx, cy = SIZE // 2, TOP // 2
        -- the whole circle first, then what is lit
        graphics.setColor(AMBER[0])
        graphics.fillCircle(cx, cy, RADIUS + HALF)
        graphics.setColor(0x000000)
        graphics.fillCircle(cx, cy, RADIUS - HALF)
        for i = 0, 63 do
            if ringLeds[n][i] > 0 then
                graphics.setColor(AMBER[ringLeds[n][i]])
                local q = spot[i]
                for k = 1, 5, 2 do graphics.fillCircle(q[k], q[k + 1], HALF) end
            end
        end

        graphics.setColor(FACE)
        graphics.fillCircle(cx, cy, KNOB)
        if pushed[n] then -- the knob's push button
            graphics.setColor(0xF49500)
            graphics.fillCircle(cx, cy, CAP)
        else
            graphics.setColor(LINE)
            graphics.drawCircle(cx, cy, CAP)
        end
        for k, choice in ipairs(SPEEDS) do
            local x = KEY_X + (k - 1) * KEY_W
            graphics.setColor(speed[n] == k and 0xF49500 or 0x303030)
            graphics.fillRect(x + 3, KEY_Y, KEY_W - 6, KEY_H)
            graphics.setColor(speed[n] == k and 0x000000 or 0xFFFFFF)
            graphics.print(x, KEY_Y + KEY_H // 2 - 8, choice[1], KEY_W, CENTER)
        end
        graphics.setColor(0x8A8A92)
        graphics.print(0, KEY_Y + KEY_H + 10, "ARC ROTATION SPEED", SIZE, CENTER)

        -- what this knob does in the script, when Noodles knows
        graphics.setColor(0xFFFFFF)
        graphics.print(0, 112, ringNames[n], SIZE, CENTER)

        local angle = turned[n] * 2 * math.pi
        graphics.setColor(WHITE)
        graphics.fillCircle(math.floor(cx + (KNOB - 14) * math.sin(angle) + 0.5),
                            math.floor(cy - (KNOB - 14) * math.cos(angle) + 0.5), MARK)
    end)

    rings[n]:setTouchCallback(function(control, event)
        -- the middle of the knob pushes it, for as long as the finger stays
        if event.type == UP and pushed[n] then
            pushed[n] = nil
            midi.sendControlChange(PORT_1, ARC_A, 24 + n, 0)
            repaintRing(n)
            return
        end
        if event.type ~= DOWN then return end
        local dx, dy = event.x - SIZE // 2, event.y - TOP // 2
        if not menu and dx * dx + dy * dy <= CAP * CAP then
            pushed[n] = true
            midi.sendControlChange(PORT_1, ARC_A, 24 + n, 127)
            repaintRing(n)
            return
        end
        if menu then menu = nil; repaintAll() end
        local x, y = event.x - KEY_X, event.y
        if y >= KEY_Y - 8 and y < KEY_Y + KEY_H + 8 and x >= 0 and x < 3 * KEY_W then
            speed[n] = math.floor(x // KEY_W) + 1
            spare[n] = 0
            control:repaint()
        end
    end)

    rings[n]:setPotCallback(function(control, event)
        local want = spare[n] + math.floor(event.delta) * SPEEDS[speed[n]][2]
        local steps = math.tointeger(want >= 0 and math.floor(want) or math.ceil(want)) or 0
        spare[n] = want - steps
        if steps == 0 then return end
        turned[n] = (turned[n] + steps / 1024) % 1     -- an arc has 1024 steps a turn
        repaintRing(n)
        repeat      -- one message carries 63 steps at most
            local part = math.max(-63, math.min(63, steps))
            midi.sendControlChange(PORT_1, ARC_A, 20 + n, 64 + part)
            steps = steps - part
        until steps == 0
    end)
end

-- the noodles page, laid out and coloured like the Noodles window: the menu
-- buttons and MIC along the top, E1-E3 on knobs 1, 2 and 3 and VOLUME on knob 6,
-- and K1-K3 and MUTE under them. Noodles says which of them are lit
--
-- to Noodles, on channel 15: CC 31-33 E1-E3, 41-43 K1-K3, 61 a button on the
-- top row, 62 VOLUME, 63 MUTE. back: CC 51 the menu page, 52 what MIC hears,
-- 53 the volume, 54 muted, 55 which of GRID ARC KEYS CROW HARD are on
local AMBER_ON, CAP_OFF, EDGE = 0xFFB040, 0x3A3A42, 0x17171A
local RIM, TOPFACE, GREY = 0x3A3A42, 0x26262C, 0x8A8A92
local KNOB_AT = { 85, 256, 427, 939 }    -- where those knobs are, across the screen
local ENC_SPEED = 64 / 102     -- a turn here is a turn in Noodles (64 clicks), 102 knob steps
local shown = { page = 0, input = 0, volume = 100, muted = 0, window = 0 }

local function send(cc, value) midi.sendControlChange(PORT_1, ARC_A, cc, value) end

local function keycap(x, y, w, h, lit, label)
    graphics.setColor(EDGE)
    graphics.fillRect(x, y, w, h)
    graphics.setColor(lit and AMBER_ON or CAP_OFF)
    graphics.fillRect(x + 5, y + 4, w - 10, h - 11)
    graphics.setColor(lit and 0x000000 or 0xDEDEDE)
    graphics.print(x, y + h // 2 - 10, label, w, CENTER)
end

-- a ridged knob with an amber line. turns: 0 is straight up, 1 a whole turn
local function knob(turns, label)
    local cx, cy = 85, 112
    graphics.setColor(RIM)
    graphics.fillCircle(cx, cy, 72)
    graphics.setColor(EDGE)
    for i = 0, 35 do
        local a = i / 36 * 2 * math.pi
        graphics.drawLine(math.floor(cx + 61 * math.sin(a) + 0.5), math.floor(cy - 61 * math.cos(a) + 0.5),
                          math.floor(cx + 72 * math.sin(a) + 0.5), math.floor(cy - 72 * math.cos(a) + 0.5))
    end
    graphics.fillCircle(cx, cy, 60)
    graphics.setColor(TOPFACE)
    graphics.fillCircle(cx, cy, 55)
    local a = turns * 2 * math.pi
    graphics.setColor(AMBER_ON)
    for r = 24, 50, 2 do
        graphics.fillCircle(math.floor(cx + r * math.sin(a) + 0.5), math.floor(cy - r * math.cos(a) + 0.5), 3)
    end
    graphics.setColor(GREY)
    graphics.print(0, 196, label, 170, CENTER)
end

-- turns of the knob into whole steps, keeping what is left over
local function whole(store, delta, rate)
    store.spare = store.spare + math.floor(delta) * rate
    local steps = 0
    while store.spare >= 1 do store.spare, steps = store.spare - 1, steps + 1 end
    while store.spare <= -1 do store.spare, steps = store.spare + 1, steps - 1 end
    return steps
end

local enc = {}
for i = 1, 4 do
    local control = controls.get(i < 4 and ROWS + 6 + i or ROWS + 12)
    control:setBounds({ KNOB_AT[i] - 85, 80, 170, TOP - 76 })
    enc[i] = { control = control, spare = 0, turned = 0, finger = nil }
    local e = enc[i]
    local volume = i == 4

    control:setPaintCallback(function(c)
        menuGone()
        if volume then
            knob((shown.volume / 127 - 0.5) * 0.75, "VOLUME")
            keycap(20, 250, 130, 120, shown.muted == 1 or e.finger, "MUTE")
        else
            knob(e.turned, "E" .. i)
            keycap(20, 250, 130, 120, e.finger, "K" .. i)
        end
    end)

    control:setTouchCallback(function(c, event)
        if event.type == DOWN then
            if menu then menu = nil; repaintAll() end
            if not e.finger and event.y >= 240 then
                e.finger = event.id
                if volume then send(63, 127) else send(40 + i, 127) end
                c:repaint()
            end
        elseif event.type == UP and e.finger == event.id then
            e.finger = nil
            if not volume then send(40 + i, 0) end
            c:repaint()
        end
    end)

    control:setPotCallback(function(c, event)
        local steps = whole(e, event.delta, volume and 1 or ENC_SPEED)
        if steps == 0 then return end
        if volume then
            send(62, 64 + math.max(-63, math.min(63, steps)))
            return                  -- drawn when Noodles says where it is
        end
        -- a norns encoder clicks one step at a time, so send single steps
        for k = 1, math.min(math.abs(steps), 32) do send(30 + i, steps > 0 and 65 or 63) end
        e.turned = (e.turned + steps / 64) % 1
        if not menu then c:repaint() end
    end)
end

-- the whole top row of the Noodles window. each: x, label, its number in
-- Noodles, and for those that stay lit its bit in what CC 55 says
local TOPS = {
    { 6, "MIX", 7 }, { 77, "TAPE", 8 }, { 148, "HOME", 9 }, { 219, "PARAMS", 10 },
    { 300, "OFF", 11 }, { 371, "GRID", 12, 1 }, { 442, "ARC", 13, 2 }, { 513, "XY", 22, 32 },
    { 584, "KEYS", 14, 4 }, { 655, "CROW", 15, 8 },
    { 736, "MAIDEN", 16 }, { 807, "MANUAL", 17 }, { 878, "HARD", 21, 16 }, { 949, "SETUP", 20 },
}
local WIDE = 68
local INPUTS = { [0] = "OFF", "MIC", "SYS", "APP" }
local buttons = controls.get(ROWS + 11)
local pressed = nil
buttons:setBounds({ 0, 4, COLS * CELL, 72 })

buttons:setPaintCallback(function(c)
    menuGone()
    for k, b in ipairs(TOPS) do
        local label, lit = b[2], false
        if b[3] <= 10 then
            lit = shown.page == b[3] - 6
        elseif b[3] == 11 then
            label, lit = INPUTS[shown.input] or "MIC", shown.input > 0
        elseif b[4] then
            lit = shown.window // b[4] % 2 == 1
        end
        keycap(b[1], 6, WIDE, 60, lit or pressed == k, label)
    end
end)

buttons:setTouchCallback(function(c, event)
    if event.type == DOWN and not pressed then
        if menu then menu = nil; repaintAll() end
        for k, b in ipairs(TOPS) do
            if event.x >= b[1] and event.x < b[1] + WIDE then
                pressed = k
                send(61, b[3])
                c:repaint()
            end
        end
    elseif event.type == UP and pressed then
        pressed = nil
        c:repaint()
    end
end)

-- what Noodles says is lit
local function show(cc, value)
    local key = ({ [51] = "page", [52] = "input", [53] = "volume", [54] = "muted", [55] = "window" })[cc]
    if not key or shown[key] == value then return end
    shown[key] = value
    if menu then return end
    if cc <= 52 or cc == 55 then buttons:repaint() else enc[4].control:repaint() end
end

-- the CC page: Noodles' 16 knobs, four rows of four in the middle. a finger drags any of
-- them; the middle encoders turn the upper or lower two rows, whichever was touched last
--
-- to Noodles, on channel 13: CC 1-16 turns of the knobs, 17-18 turns of X and Y
-- (value 64 + steps), 20-21 where a finger put X and Y (0-127). back on channel 13:
-- CC 1-16 where each knob is, 17-18 X and Y. names on channel 12, spelled like a
-- pad's: 1-16 the knobs, 17-22 the X/Y slots
--
-- CC 31-36 both ways: how much the pad moves the parameter in each X/Y slot, 0-100
-- (sent while dragged),
-- shown as a bar from the middle. drag a finger on a slot to set it
local DATA, TEXT = 13, 12
local ROW_H, COL_W, CC_LEFT = 120, 170, 171
local val, label = {}, {}
for i = 1, 18 do val[i] = i > 16 and 64 or 0 end
for i = 1, 22 do label[i] = "" end
local amount = { 100, 100, 100, 100, 100, 100 }
local slotFinger = {}        -- the slot under each finger, and where the finger was
local busy = {}              -- when each was last turned here: the echo lags behind
local bank = 0               -- the two rows the encoders turn: 0 upper, 1 lower
local ccRow, grab = {}, {}

local function clamp(v) return math.max(0, math.min(127, v)) end

-- move one by whole steps, here and in Noodles
local function nudge(i, steps)
    steps = math.max(-63, math.min(63, steps))
    if steps == 0 then return false end
    val[i] = clamp(val[i] + steps)
    busy[i] = controller.uptime()
    midi.sendControlChange(PORT_1, DATA, i, 64 + steps)
    return true
end

local function repaintCC(i)
    if not menu then ccRow[(i - 1) // 4 + 1]:repaint() end
end

local function chooseBank(b)
    if b == bank then return end
    bank = b
    if not menu then for r = 1, 4 do ccRow[r]:repaint() end end
end

local function ccKnob(x, i, live)
    local cx, cy = x + COL_W // 2, 60
    -- the scale: a solid ring, 270 degrees from bottom left, lit up to the value
    local function on(a, size)
        graphics.fillCircle(math.floor(cx + 36 * math.sin(a) + 0.5), math.floor(cy - 36 * math.cos(a) + 0.5), size)
    end
    graphics.setColor(0x3A3A42)
    graphics.fillCircle(cx, cy, 39)
    graphics.setColor(0x000000)
    graphics.fillCircle(cx, cy, 33)
    for k = 0, 8 do on((0.8 + 0.05 * k) * math.pi, 5) end    -- the opening at the bottom
    graphics.setColor(0x3A3A42)
    on(-0.75 * math.pi, 3)
    on(0.75 * math.pi, 3)
    if val[i] > 0 then
        graphics.setColor(0xFFB040)
        local span = 1.5 * math.pi * val[i] / 127
        local n = math.max(1, math.ceil(span * 36 / 2.5))
        for k = 0, n do on(-0.75 * math.pi + span * k / n, 3) end
    end
    graphics.setColor(live and 0x3A3A42 or 0x2A2A30)
    graphics.fillCircle(cx, cy, 28)
    local a = (-0.75 + 1.5 * val[i] / 127) * math.pi
    graphics.setColor(0xFFB040)
    for r = 12, 24, 2 do
        graphics.fillCircle(math.floor(cx + r * math.sin(a) + 0.5), math.floor(cy - r * math.cos(a) + 0.5), 2)
    end
    graphics.setColor(label[i] ~= "" and 0xFFFFFF or 0x8A8A92)
    graphics.print(x, 2, label[i] ~= "" and label[i] or "CC " .. i, COL_W, CENTER)
    graphics.setColor(0x8A8A92)
    graphics.print(x, 98, tostring(val[i]), COL_W, CENTER)
end

for r = 1, 4 do
    ccRow[r] = controls.get(20 + r)
    ccRow[r]:setBounds({ CC_LEFT, 4 + (r - 1) * ROW_H, 4 * COL_W, ROW_H })
    ccRow[r]:setPaintCallback(function(control)
        menuGone()
        local live = (r - 1) // 2 == bank
        for c = 1, 4 do ccKnob((c - 1) * COL_W, (r - 1) * 4 + c, live) end
        if live then           -- these rows are on the encoders
            graphics.setColor(0xF49500)
            graphics.fillRect(0, 4, 5, ROW_H - 8)
            graphics.fillRect(4 * COL_W - 5, 4, 5, ROW_H - 8)
        end
    end)
    ccRow[r]:setTouchCallback(function(control, event)
        if event.type == DOWN then
            if menu then menu = nil; repaintAll() end
            local c = math.floor(event.x // COL_W) + 1
            if c >= 1 and c <= 4 then
                grab[event.id] = { i = (r - 1) * 4 + c, y = event.y, spare = 0 }
                chooseBank((r - 1) // 2)
            end
        elseif event.type == MOVE and grab[event.id] then
            local g = grab[event.id]
            g.spare = g.spare + (g.y - event.y) / 2
            g.y = event.y
            local steps = g.spare >= 0 and math.floor(g.spare) or math.ceil(g.spare)
            g.spare = g.spare - steps
            if nudge(g.i, math.tointeger(steps)) then repaintCC(g.i) end
        elseif event.type == UP then
            grab[event.id] = nil
        end
    end)
end

-- the eight encoders, on controls of their own beside the rows, which draw nothing
for k = 0, 7 do
    local c, half = k % 4 + 1, k // 4
    local pot = controls.get(25 + k)
    pot:setBounds({ c <= 2 and 0 or 854, 4 + (k // 2) * 40, 10, 10 })
    pot:setPaintCallback(function() end)
    pot:setPotCallback(function(control, event)
        local i = bank * 8 + half * 4 + c
        if nudge(i, math.floor(event.delta)) then repaintCC(i) end
    end)
end

-- the XY page: the pad in the middle, X's names and knob left, Y's right
local PAD, PAD_LEFT, DOT = 468, 278, 16
local RUN = PAD - 2 * DOT
local pad = controls.get(33)
local sides = { controls.get(34), controls.get(35) }
pad:setBounds({ PAD_LEFT, 8, PAD, PAD })
-- the dials and slots: in the middle of the black beside the pad, both ways
local SIDE, SLOT, DROP = 270, 230, 38
sides[1]:setBounds({ (PAD_LEFT - SIDE) // 2, 8, SIDE, PAD })
sides[2]:setBounds({ (PAD_LEFT + PAD + 1024 - SIDE) // 2, 8, SIDE, PAD })

local function repaintXY()
    if menu then return end
    pad:repaint()
    sides[1]:repaint()
    sides[2]:repaint()
end

pad:setPaintCallback(function(control)
    menuGone()
    graphics.setColor(0x202024)
    graphics.fillRect(0, 0, PAD, PAD)
    graphics.setColor(0xFFB040)
    graphics.fillCircle(math.floor(DOT + val[17] * RUN / 127 + 0.5),
                        math.floor(DOT + (127 - val[18]) * RUN / 127 + 0.5), DOT)
end)

local padFinger = nil
local function place(event)
    local want = { (event.x - DOT) * 127 / RUN, 127 - (event.y - DOT) * 127 / RUN }
    local moved = false
    for axis = 1, 2 do
        local v = math.tointeger(math.floor(clamp(want[axis]) + 0.5))
        if v ~= val[16 + axis] then
            val[16 + axis] = v
            busy[16 + axis] = controller.uptime()
            midi.sendControlChange(PORT_1, DATA, 19 + axis, v)
            moved = true
        end
    end
    if moved and not menu then pad:repaint() end
end

pad:setTouchCallback(function(control, event)
    if event.type == DOWN and not padFinger then
        if menu then menu = nil; repaintAll() end
        padFinger = event.id
        place(event)
    elseif event.type == MOVE and event.id == padFinger then
        place(event)
    elseif event.type == UP and event.id == padFinger then
        padFinger = nil
        repaintXY()
    end
end)

for axis = 1, 2 do
    local side = sides[axis]
    side:setPaintCallback(function(control)
        menuGone()
        local cx, cy = SIDE // 2, 90 + DROP
        graphics.setColor(0x3A3A42)
        graphics.fillCircle(cx, cy, 56)
        graphics.setColor(0x26262C)
        graphics.fillCircle(cx, cy, 46)
        local a = (-0.75 + 1.5 * val[16 + axis] / 127) * math.pi
        graphics.setColor(0xFFB040)
        for r = 18, 40, 2 do
            graphics.fillCircle(math.floor(cx + r * math.sin(a) + 0.5), math.floor(cy - r * math.cos(a) + 0.5), 3)
        end
        graphics.setColor(0xFFFFFF)
        graphics.print(0, 164 + DROP, axis == 1 and "X" or "Y", SIDE, CENTER)
        for n = 1, 3 do
            local name = label[16 + (axis - 1) * 3 + n]
            graphics.setColor(0x202024)
            local x, y = (SIDE - SLOT) // 2, 200 + DROP + (n - 1) * 56
            graphics.fillRect(x, y, SLOT, 46)
            local slot = (axis - 1) * 3 + n
            local dragging = false
            for _, f in pairs(slotFinger) do dragging = dragging or f.slot == slot end
            if name ~= "" and amount[slot] > 0 then     -- from the middle, all of it at 100
                local w = math.max(2, amount[slot] * SLOT // 100)
                graphics.setColor(0xD07800)
                graphics.fillRect(x + (SLOT - w) // 2, y, w, 46)
            end
            graphics.setColor(name ~= "" and 0xFFFFFF or 0x55555C)
            local shown = dragging and amount[slot] .. "%" or name ~= "" and name or "-"
            graphics.print(x, y + 15, shown, SLOT, CENTER)
        end
    end)
    -- right and up: more. Noodles is told when the finger lifts
    side:setTouchCallback(function(control, event)
        local f = slotFinger[event.id]
        if event.type == DOWN then
            if menu then menu = nil; repaintAll() end
            local n = math.floor((event.y - 200 - DROP) // 56) + 1
            local slot = (axis - 1) * 3 + n
            if n >= 1 and n <= 3 and label[16 + slot] ~= "" then
                slotFinger[event.id] = { slot = slot, at = event.x - event.y, value = amount[slot], sent = 0 }
                control:repaint()
            end
        elseif event.type == MOVE and f then
            local at = event.x - event.y
            f.value = math.max(0, math.min(100, f.value + (at - f.at) * 100 / SLOT))
            f.at = at
            local now = math.tointeger(math.floor(f.value + 0.5))
            if now ~= amount[f.slot] then
                amount[f.slot] = now
                control:repaint()
                if controller.uptime() - f.sent >= 50 then   -- heard while dragged
                    f.sent = controller.uptime()
                    midi.sendControlChange(PORT_1, DATA, 30 + f.slot, now)
                end
            end
        elseif event.type == UP and f then
            slotFinger[event.id] = nil
            busy[30 + f.slot] = controller.uptime()
            midi.sendControlChange(PORT_1, DATA, 30 + f.slot, amount[f.slot])
            control:repaint()
        end
    end)
    side:setPotCallback(function(control, event)
        if nudge(16 + axis, math.floor(event.delta)) then repaintXY() end
    end)
end

local function redrawFor(i)
    if menu then return end
    if i <= 16 then repaintCC(i) else repaintXY() end
end

-- where Noodles says a knob or the dot is, and the names
local function told(i, value)
    if i >= 31 and i <= 36 then            -- a slot's amount
        local slot = i - 30
        for _, f in pairs(slotFinger) do
            if f.slot == slot then return end
        end
        if amount[slot] == value or busy[i] and controller.uptime() - busy[i] < 1500 then return end
        amount[slot] = value
        redrawFor(17)
        return
    end
    if i < 1 or i > 18 or val[i] == value then return end
    if busy[i] and controller.uptime() - busy[i] < 500 then return end
    val[i] = value
    redrawFor(i)
end

local function spell(i, value)
    if i < 1 or i > 22 then return end
    if value == 0 then
        label[i] = ""
    elseif #label[i] < 14 then
        label[i] = label[i] .. string.char(value)
    end
    redrawFor(i <= 16 and i or 17)
end

-- the lower bar: a button for each page, and the rest opens the main menu (a
-- swipe cannot start on the pads)
local PAGES = { "NOODLES", "GRID", "ARC", "CC", "XY" }
local BUTTON = 150
local MENU = #PAGES * BUTTON
local bars = { controls.get(ROWS + 10), controls.get(ROWS + 1), controls.get(ROWS + 6),
               controls.get(36), controls.get(37) }
for i = 1, #PAGES do bars[i]:setBounds({ 0, 4 + TOP, COLS * CELL, BAR }) end

for page, bar in ipairs(bars) do
    local touched = nil          -- a page number, or "menu", under a finger

    bar:setPaintCallback(function(control)
        menuGone()
        graphics.setColor(0x000000)
        graphics.fillRect(0, 0, COLS * CELL, BAR)
        for i, name in ipairs(PAGES) do
            local x = (i - 1) * BUTTON
            local lit = touched == i or (not touched and i == page)
            graphics.setColor(lit and 0xF49500 or 0x303030)
            graphics.fillRect(x + 3, 3, BUTTON - 6, BAR - 5)
            graphics.setColor(lit and 0x000000 or 0xFFFFFF)
            graphics.print(x, 22, name, BUTTON, CENTER)
        end
        graphics.setColor(touched == "menu" and 0xF49500 or 0x303030)
        graphics.fillRect(MENU + 3, 3, COLS * CELL - MENU - 6, BAR - 5)
        graphics.setColor(touched == "menu" and 0x000000 or 0xFFFFFF)
        graphics.print(MENU, 22, "Electra One Main Menu", COLS * CELL - MENU, CENTER)
    end)

    bar:setTouchCallback(function(control, event)
        if event.type == DOWN and not touched then
            menu = nil
            touched = event.x < MENU and math.floor(event.x // BUTTON) + 1 or "menu"
            control:repaint()
        elseif event.type == UP and touched then
            local what = touched
            touched = nil          -- drawn when the menu closes, not now
            if what == "menu" then
                menu = controller.uptime()
                commands.run("openMenu")
            else
                control:repaint()
                if what ~= page then pages.display(what) end
            end
        end
    end)
end

local function light(channel, note, velocity)
    if channel == ARC_A or channel == ARC_B then
        local n = (channel == ARC_A and 1 or 3) + note // 64
        local level = velocity // 8
        if ringLeds[n][note % 64] ~= level then
            ringLeds[n][note % 64] = level
            repaintRing(n)
        end
        return
    end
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
    if channel == DATA then told(pad, value) return end
    if channel == TEXT then spell(pad, value) return end
    if channel == ARC_A then show(pad, value) return end
    if channel == ARC_B then          -- a ring's name, spelled like a pad's
        if pad >= 11 and pad <= 14 then   -- where Noodles has this knob's dot
            turned[pad - 10] = value / 128
            repaintRing(pad - 10)
            return
        end
        if pad < 1 or pad > 4 then return end
        if value == 0 then
            ringNames[pad] = ""
        elseif #ringNames[pad] < 14 then
            ringNames[pad] = ringNames[pad] .. string.char(value)
        end
        repaintRing(pad)
        return
    end
    if channel ~= CHANNEL or pad >= COLS * ROWS then return end
    if value == 0 then
        names[pad] = ""
    elseif #names[pad] < 4 then
        names[pad] = names[pad] .. string.char(value)
    end
    repaint(pad)
end

pages.setControlSetIndicatorVisible(false)     -- its lines show beside the rings
-- a touch low on the screen would switch the knobs to another control set, where
-- there is nothing to turn: both pages stay on the first
for page = 1, #PAGES do pages.get(page):setControlSets({ 1 }) end
repaintAll()
-- ask Noodles to send all its lights
midi.sendControlChange(PORT_1, CHANNEL, 119, 1)
