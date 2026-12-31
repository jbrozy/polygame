-- gen_settlement_textures.lua - draws the settlement texture atlas in Aseprite.
--
--   Aseprite --batch --script-param out=F:/Polygame/assets/textures --script tools/gen_settlement_textures.lua
--
-- Writes <out>/settlement.png (128 x 128: 4 x 4 tiles of 32 px, row by row)
-- and <out>/src/settlement.aseprite, one layer per tile, as the editable
-- source. Every tile repeats seamlessly, except windows and the door, which
-- are stretched over their face once. The tile order is the one in
-- tools/gen_settlement_assets.py. Running it again overwrites both files.
--
-- The game multiplies these colours with baked light and grades them grey
-- and cold, so they are drawn a little brighter and warmer than they show.

local OUT = app.params.out
if not OUT then print("ERROR:pass --script-param out=DIR") return end
app.fs.makeAllDirectories(app.fs.joinPath(OUT, "src"))

local T = 32
local pc = app.pixelColor

local function hex(s)
  return { tonumber(s:sub(1, 2), 16), tonumber(s:sub(3, 4), 16), tonumber(s:sub(5, 6), 16) }
end
local function ramp(...)
  local r = {}
  for _, s in ipairs({ ... }) do r[#r + 1] = hex(s) end
  return r
end

-- palettes: one ramp per material, dark to light
local PLASTER = ramp("6f6656", "8d8370", "a89d86", "c1b79e", "d6cdb4")
local OAK     = ramp("1f1511", "2f2119", "433024", "5a4231", "6f5440")
local STRAW   = ramp("4a3a22", "6b5530", "8c7040", "a88b52", "c4a76a")
local SLATE   = ramp("23222a", "34333c", "47454f", "5d5a63", "75717a")
local BOARD   = ramp("3a2a1c", "523c28", "6b4f35", "856545", "9c7a55")
local FIELD   = ramp("3b3834", "55514b", "6f6a62", "8a847a", "a59e92")
local ASHLAR  = ramp("4d4a47", "66625d", "7e7973", "97918a", "aea89f")
local MOSS    = ramp("27301d", "36422a", "4a5a35", "5f7243", "758a52")
local AMBER   = ramp("2a1408", "6a3410", "b8661c", "eea442", "ffe0a0")
local CLOTH   = ramp("3b1a18", "5c2622", "7d3a2c", "9b5a3a", "b07c54")
local OCHRE   = ramp("5a4a2a", "7d6838", "9c8448", "b49c5a")
local CHAR    = ramp("0e0c0c", "1a1716", "282322", "3a3330", "4d4541")
local IRON    = ramp("1b1a1d", "2b292d", "3e3b40", "55514f", "6f665c")
local CLAY    = ramp("3c1c16", "57281e", "723627", "8b4733", "a05c42")
local GLASS   = ramp("0c0e12", "171b22", "232a33", "323b46", "46525e")

-- a small, repeatable random stream
local seed = 1
local function rnd() seed = (seed * 1103515245 + 12345) % 2147483648; return seed / 2147483648 end
local function irnd(a, b) return a + math.floor(rnd() * (b - a + 1)) end

local spr = Sprite(T * 4, T * 4, ColorMode.RGB)
local layers = {}

-- every tile is painted on its own image; put() wraps inside the tile
local function tile(index, name, draw)
  seed = 7 + index * 977
  local img = Image(T, T, ColorMode.RGB)
  local function put(x, y, c)
    x, y = math.floor(x) % T, math.floor(y) % T
    img:drawPixel(x, y, pc.rgba(c[1], c[2], c[3], 255))
  end
  local function get(x, y)
    local v = img:getPixel(math.floor(x) % T, math.floor(y) % T)
    return { pc.rgbaR(v), pc.rgbaG(v), pc.rgbaB(v) }
  end
  local function rect(x, y, w, h, c) for j = y, y + h - 1 do for i = x, x + w - 1 do put(i, j, c) end end end
  draw(put, rect, get)
  local layer = #layers == 0 and spr.layers[1] or spr:newLayer()
  layer.name = string.format("%02d %s", index, name)
  layers[#layers + 1] = layer
  spr:newCel(layer, 1, img, Point((index % 4) * T, math.floor(index / 4) * T))
end

-- noise of a few shades over a base ramp step
local function speckle(put, rmp, base, amount)
  for y = 0, T - 1 do for x = 0, T - 1 do
    local r = rnd()
    local k = base
    if r < amount then k = base - 1 elseif r > 1 - amount then k = base + 1 end
    put(x, y, rmp[math.max(1, math.min(#rmp, k))])
  end end
end

-------------------------------------------------------------------- tiles

tile(0, "plaster", function(put, rect, get)
  speckle(put, PLASTER, 3, 0.18)
  for _ = 1, 5 do   -- damp blotches
    local cx, cy, r = irnd(0, 31), irnd(0, 31), irnd(3, 6)
    for y = -r, r do for x = -r, r do
      if x * x + y * y <= r * r and rnd() < 0.7 then put(cx + x, cy + y, PLASTER[2]) end
    end end
  end
  for _ = 1, 3 do   -- hairline cracks
    local x, y = irnd(0, 31), irnd(0, 31)
    for _ = 1, irnd(5, 10) do put(x, y, PLASTER[1]); x = x + irnd(-1, 1); y = y + 1 end
  end
  for x = 0, T - 1 do if rnd() < 0.5 then put(x, 31, PLASTER[2]) end end   -- grime at the seam
end)

tile(1, "timber", function(put)
  for y = 0, T - 1 do for x = 0, T - 1 do
    local grain = math.floor((x * 0.9 + math.sin(y * 0.35 + x * 0.2) * 2.2) % 6)
    local k = grain == 0 and 2 or grain == 3 and 4 or 3
    if rnd() < 0.08 then k = k - 1 end
    put(x, y, OAK[k])
  end end
  for _ = 1, 2 do   -- knots
    local cx, cy = irnd(2, 29), irnd(2, 29)
    put(cx, cy, OAK[1]); put(cx + 1, cy, OAK[1]); put(cx, cy + 1, OAK[2]); put(cx - 1, cy, OAK[2])
  end
end)

tile(2, "thatch", function(put)
  speckle(put, STRAW, 2, 0.1)
  for _ = 1, 260 do   -- straws hanging down
    local x, y, len = irnd(0, 31), irnd(0, 31), irnd(3, 8)
    local c = STRAW[irnd(2, 5)]
    for i = 0, len - 1 do put(x + (i > 4 and 1 or 0), y + i, c) end
  end
  for x = 0, T - 1 do put(x, 15, STRAW[1]); put(x, 31, STRAW[1]) end   -- tied courses
  for _ = 1, 30 do put(irnd(0, 31), irnd(0, 31), MOSS[irnd(2, 4)]) end
end)

tile(3, "shingle", function(put)
  for row = 0, 3 do
    local y0, shift = row * 8, (row % 2) * 4
    for x = 0, T - 1 do for y = 0, 7 do
      local k = y == 7 and 1 or y < 2 and 4 or 3
      if (x + shift) % 8 == 0 then k = 1 end
      if rnd() < 0.08 then k = math.max(1, k - 1) end
      put(x, y0 + y, SLATE[k])
    end end
    for s = 0, 3 do   -- one shingle in four has its own shade
      if rnd() < 0.35 then
        local x0 = s * 8 + shift
        for x = 1, 7 do for y = 0, 6 do put(x0 + x, y0 + y, SLATE[y < 2 and 3 or 2]) end end
      end
    end
  end
  for _ = 1, 20 do put(irnd(0, 31), irnd(0, 31), MOSS[irnd(2, 3)]) end
end)

tile(4, "planks", function(put)
  for x = 0, T - 1 do
    local plank = math.floor(x / 8)
    local shade = ({ 3, 4, 3, 2 })[plank + 1]
    for y = 0, T - 1 do
      local k = shade
      if x % 8 == 0 then k = 1 elseif rnd() < 0.12 then k = shade - 1 end
      if (y + plank * 11) % 32 == 0 then k = 1 end    -- butt joints
      put(x, y, BOARD[math.max(1, k)])
    end
  end
  for p = 0, 3 do put(p * 8 + 3, (p * 13 + 6) % 32, IRON[2]); put(p * 8 + 5, (p * 13 + 6) % 32, IRON[2]) end   -- nails
end)

tile(5, "fieldstone", function(put)
  for y = 0, T - 1 do for x = 0, T - 1 do put(x, y, FIELD[1]) end end   -- mortar
  local stones = { {4,4,5,4}, {14,3,6,4}, {25,4,5,3}, {9,11,6,4}, {20,11,5,4}, {30,12,4,4},
                   {3,19,6,4}, {13,19,5,3}, {23,20,6,4}, {7,27,5,4}, {18,27,6,4}, {28,28,4,3} }
  for _, s in ipairs(stones) do
    local cx, cy, rx, ry = s[1], s[2], s[3], s[4]
    local base = irnd(3, 4)
    for y = -ry, ry do for x = -rx, rx do
      local d = (x / rx) ^ 2 + (y / ry) ^ 2
      if d <= 1 then
        local k = base
        if y < -ry * 0.4 then k = base + 1 elseif y > ry * 0.5 then k = base - 1 end
        if rnd() < 0.1 then k = k - 1 end
        put(cx + x, cy + y, FIELD[math.max(2, math.min(5, k))])
      end
    end end
  end
  for _ = 1, 25 do put(irnd(0, 31), irnd(0, 31), MOSS[irnd(1, 3)]) end
end)

tile(6, "ashlar", function(put)
  for row = 0, 3 do
    local y0, shift = row * 8, (row % 2) * 8
    for b = 0, 1 do
      local base = irnd(2, 4)
      for y = 0, 7 do for x = 0, 15 do
        local xx = x + b * 16 + shift
        local k = base
        if y == 7 or x == 15 then k = 1
        elseif y == 0 then k = base + 1
        elseif rnd() < 0.1 then k = base - 1 end
        put(xx, y0 + y, ASHLAR[math.max(1, math.min(5, k))])
      end end
    end
  end
  for _ = 1, 3 do   -- chips and cracks
    local x, y = irnd(0, 31), irnd(0, 31)
    for _ = 1, irnd(3, 6) do put(x, y, ASHLAR[1]); x = x + irnd(0, 1); y = y + irnd(0, 1) end
  end
end)

local function window(put, rect, lit)
  rect(0, 0, T, T, OAK[2])                        -- frame
  rect(2, 2, T - 4, T - 4, lit and AMBER[3] or GLASS[2])
  for y = 2, T - 3 do for x = 2, T - 3 do         -- leaded diamond panes
    local d = ((x + y) % 8 == 0) or ((x - y) % 8 == 0)
    if d then put(x, y, lit and AMBER[2] or GLASS[1])
    elseif lit then
      local glow = (math.abs(x - 15.5) + math.abs(y - 18)) / 30
      put(x, y, AMBER[glow < 0.3 and 5 or glow < 0.55 and 4 or 3])
    elseif rnd() < 0.15 then put(x, y, GLASS[3]) end
  end end
  rect(15, 2, 2, T - 4, OAK[2])                   -- mullion and transom
  rect(2, 13, T - 4, 2, OAK[2])
  rect(0, 0, T, 1, OAK[1]); rect(0, T - 1, T, 1, OAK[1])
  rect(0, 0, 1, T, OAK[1]); rect(T - 1, 0, 1, T, OAK[1])
  if not lit then                                  -- a broken pane and a board across
    for i = 0, 6 do put(4 + i, 4 + i % 3, CHAR[1]) end
    for x = 0, T - 1 do for y = 20, 24 do put(x, y - math.floor(x / 6), BOARD[y == 20 and 4 or 3]) end end
  end
end
tile(7, "window lit", function(put, rect) window(put, rect, true) end)
tile(8, "window dark", function(put, rect) window(put, rect, false) end)

tile(9, "door", function(put, rect)
  for x = 0, T - 1 do
    local plank = math.floor((x - 2) / 7)
    for y = 0, T - 1 do
      local k = (x - 2) % 7 == 0 and 1 or ({ 3, 2, 3, 2, 3 })[plank + 1] or 2
      if rnd() < 0.1 then k = math.max(1, k - 1) end
      put(x, y, BOARD[k])
    end
  end
  rect(0, 0, 2, T, OAK[1]); rect(T - 2, 0, 2, T, OAK[1]); rect(0, 0, T, 2, OAK[1])   -- the frame
  for _, y in ipairs({ 7, 23 }) do                 -- iron bands with nails
    rect(2, y, T - 4, 2, IRON[3])
    for x = 4, T - 5, 5 do put(x, y, IRON[5]) end
  end
  rect(22, 14, 3, 3, IRON[2]); put(23, 15, IRON[5])  -- ring handle
end)

tile(10, "cloth", function(put)
  for y = 0, T - 1 do for x = 0, T - 1 do
    local stripe = math.floor(x / 8) % 2 == 0
    local rmp = stripe and CLOTH or OCHRE
    local k = 3
    if y % 4 == 0 then k = 2 end
    if rnd() < 0.12 then k = 2 elseif rnd() < 0.05 then k = 4 end
    put(x, y, rmp[math.min(#rmp, k)])
  end end
  for _ = 1, 4 do   -- stains
    local cx, cy = irnd(0, 31), irnd(0, 31)
    for y = -2, 2 do for x = -3, 3 do if rnd() < 0.6 then put(cx + x, cy + y, CLOTH[1]) end end end
  end
end)

tile(11, "hay", function(put)
  speckle(put, STRAW, 3, 0.15)
  for _ = 1, 220 do
    local x, y, len = irnd(0, 31), irnd(0, 31), irnd(3, 7)
    local c = STRAW[irnd(2, 5)]
    for i = 0, len - 1 do put(x + i, y + (i > 3 and 1 or 0), c) end
  end
  for x = 0, T - 1 do put(x, 10, OAK[3]); put(x, 26, OAK[3]) end   -- twine
end)

tile(12, "char", function(put)
  for y = 0, T - 1 do for x = 0, T - 1 do
    local k = (x % 6 == 0 or (y + x) % 11 == 0) and 1 or 3   -- cracked like alligator skin
    if rnd() < 0.2 then k = 2 elseif rnd() < 0.05 then k = 4 end
    put(x, y, CHAR[k])
  end end
  for _ = 1, 6 do put(irnd(0, 31), irnd(0, 31), AMBER[2]) end   -- the last embers
end)

tile(13, "iron", function(put)
  speckle(put, IRON, 3, 0.2)
  for _ = 1, 8 do   -- rust
    local cx, cy = irnd(0, 31), irnd(0, 31)
    for y = -2, 2 do for x = -2, 2 do if rnd() < 0.5 then put(cx + x, cy + y, CLAY[irnd(2, 4)]) end end end
  end
end)

tile(14, "roof tiles", function(put)
  for row = 0, 3 do
    local y0, shift = row * 8, (row % 2) * 4
    for x = 0, T - 1 do for y = 0, 7 do
      local u = (x + shift) % 8
      local k = (u == 0 or u == 7) and 2 or (u >= 2 and u <= 4) and 4 or 3   -- rounded pantiles
      if y == 7 then k = 1 end
      if rnd() < 0.08 then k = k - 1 end
      put(x, y0 + y, CLAY[math.max(1, k)])
    end end
  end
  for _ = 1, 26 do put(irnd(0, 31), irnd(0, 31), MOSS[irnd(2, 4)]) end
end)

tile(15, "moss", function(put)
  speckle(put, MOSS, 3, 0.25)
  for _ = 1, 40 do
    local x, y = irnd(0, 31), irnd(0, 31)
    put(x, y, MOSS[5]); put(x + 1, y, MOSS[4])
  end
  for _ = 1, 30 do put(irnd(0, 31), irnd(0, 31), FIELD[irnd(2, 3)]) end
end)

-------------------------------------------------------------------- save

local flat = Image(T * 4, T * 4, ColorMode.RGB)
flat:drawSprite(spr, 1)
flat:saveAs(app.fs.joinPath(OUT, "settlement.png"))
spr:saveAs(app.fs.joinPath(OUT, "src", "settlement.aseprite"))
spr:close()
print("settlement.png 128x128, 16 tiles")
