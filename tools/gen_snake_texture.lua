-- gen_snake_texture.lua - draws the Drowned Wyrm's texture atlas in Aseprite.
--
--   Aseprite --batch --script-param out=F:/Polygame/assets/textures --script tools/gen_snake_texture.lua
--
-- Writes <out>/snake_scales.png for the game and <out>/src/snake_scales.aseprite
-- as the editable source, one layer per tile. Running it again overwrites both.
--
-- Without Aseprite, `lua tools/gen_snake_texture.lua out.ppm` writes the same
-- pixels as a PPM (handy for checks on a machine without Aseprite).
--
-- 64x64, four 32x32 tiles, each tiling with itself. The model's vertex colours
-- carry the hue and the light, the game multiplies them by this (x1.22), so
-- the tiles are near-grey and average about 0.8:
--
--   +--------+--------+
--   | scales | belly  |    scales: keeled, overlapping; the free edge points
--   +--------+--------+            down the image = towards the tail
--   | bone   | flesh  |    belly:  two ventral plates; bone: cracked and
--   +--------+--------+            pitted; flesh: wet fibres and veins

local SIZE, TILE = 64, 32

-- grey ramp, dark to light, a little cold in the shadows and warm in the lights
local RAMP = {
  { 46, 48, 54 }, { 64, 66, 72 }, { 84, 86, 90 }, { 104, 105, 108 }, { 124, 124, 125 },
  { 144, 143, 142 }, { 164, 162, 158 }, { 182, 180, 174 }, { 198, 196, 188 },
  { 214, 211, 202 }, { 230, 226, 216 }, { 246, 242, 230 },
}

-- small deterministic generator, so every run draws the same pixels
local seed = 1347
local function rnd()
  seed = (seed * 1103515245 + 12345) % 2147483648
  return seed / 2147483648
end

local function clamp(v, a, b) return v < a and a or (v > b and b or v) end

-- each tile is a 32x32 grid of ramp indices; wrap() makes every stroke tile
local function new_tile(fill)
  local t = {}
  for y = 0, TILE - 1 do
    t[y] = {}
    for x = 0, TILE - 1 do t[y][x] = fill end
  end
  return t
end
local function put(t, x, y, v) t[y % TILE][x % TILE] = clamp(v, 1, #RAMP) end
local function get(t, x, y) return t[y % TILE][x % TILE] end
local function add(t, x, y, d) put(t, x, y, get(t, x, y) + d) end

------------------------------------------------------------------ scales
-- Rounded scales in offset rows (4 across, rows 8 px apart). Each pixel
-- belongs to the highest scale that covers it, because a scale overlaps the
-- one behind it (below in the image). Each scale has a light keel, a lit
-- right flank, and a dark rim under its free edge.
local function draw_scales()
  local t = new_tile(4)
  local tones = {}
  for row = 0, 3 do
    tones[row] = {}
    for col = 0, 3 do tones[row][col] = (rnd() < 0.25) and 8 or 9 end
  end
  local R = 5.6
  for y = 0, TILE - 1 do
    for x = 0, TILE - 1 do
      -- rows from the top: the first scale that covers the pixel wins
      for k = -1, 4 do
        local row = k % 4
        local cy = k * 8 + 1
        local best
        for col = -1, 4 do
          local cx = col * 8 + (row % 2) * 4 + 4
          local dx, dy = x - cx, y - cy
          local ddx = dx - math.floor(dx / TILE + 0.5) * TILE  -- wrap sideways
          if ddx * ddx + dy * dy * 0.85 <= R * R and dy > -3 then best = { ddx, dy, col % 4 } break end
        end
        if best then
          local dx, dy = best[1], best[2]
          local d = math.sqrt(dx * dx + dy * dy * 0.85)
          local v = tones[row][best[3]]
          if dx > 1.5 then v = v + 1 elseif dx < -1.5 then v = v - 1 end   -- light from the right
          if dx >= -0.5 and dx <= 0.5 and dy > -1 and dy < 4 then v = v + 2 end  -- keel
          if dy < 0 then v = v - 2 end                                    -- tucked under the row above
          if d > R - 1.3 and dy > 0 then v = 3 end                        -- dark free edge
          put(t, x, y, v)
          break
        end
      end
    end
  end
  -- grime: pits and algae flecks
  for _ = 1, 22 do add(t, math.floor(rnd() * TILE), math.floor(rnd() * TILE), rnd() < 0.7 and -2 or 1) end
  return t
end

------------------------------------------------------------------ belly
-- Two broad ventral plates per tile, lit edge on top, darker and wetter
-- towards the overlap, curving away at both sides.
local function draw_belly()
  local t = new_tile(8)
  for plate = 0, 1 do
    local y0 = plate * 16
    for dy = 0, 15 do
      for x = 0, TILE - 1 do
        local edge = math.abs(x - 15.5) / 15.5           -- 1 at the plate's sides
        local v = 10 - math.floor(dy / 5) - math.floor(edge * edge * 3)
        if dy == 0 then v = 11 end                        -- lit leading edge
        if dy == 14 then v = v - 2 end
        if dy == 15 then v = 2 end                        -- overlap gap
        put(t, x, y0 + dy, v)
      end
    end
    -- cracks across the plate, and blotches of rot
    local x = math.floor(rnd() * TILE)
    for dy = 2, 12 do
      x = x + (rnd() < 0.5 and -1 or 1)
      if rnd() < 0.8 then put(t, x, y0 + dy, 4) end
    end
    for _ = 1, 3 do
      local bx, by = math.floor(rnd() * TILE), y0 + 3 + math.floor(rnd() * 9)
      for oy = -1, 1 do for ox = -2, 2 do
        if rnd() < 0.7 then add(t, bx + ox, by + oy, -2) end
      end end
    end
  end
  return t
end

------------------------------------------------------------------ bone
-- Pale mottled bone, pitted, with a few long cracks.
local function draw_bone()
  local t = new_tile(10)
  for y = 0, TILE - 1 do
    for x = 0, TILE - 1 do
      local r = rnd()
      if r < 0.18 then put(t, x, y, 9) elseif r > 0.93 then put(t, x, y, 11) end
    end
  end
  for _ = 1, 3 do
    local x, y = math.floor(rnd() * TILE), math.floor(rnd() * TILE)
    local dx = rnd() < 0.5 and 1 or -1
    for _ = 1, 22 do
      put(t, x, y, 4)
      add(t, x + 1, y, -1)
      y = y + 1
      if rnd() < 0.45 then x = x + dx end
      if rnd() < 0.15 then dx = -dx end
    end
  end
  for _ = 1, 14 do                                        -- pits
    local x, y = math.floor(rnd() * TILE), math.floor(rnd() * TILE)
    put(t, x, y, 5)
    add(t, x + 1, y + 1, 1)
  end
  return t
end

------------------------------------------------------------------ flesh
-- Raw wet muscle: fibres running down the tile, dark veins, wet glints.
local function draw_flesh()
  local t = new_tile(7)
  for x = 0, TILE - 1 do
    local band = (x % 4 == 0) and -2 or ((x % 4 == 2) and 1 or 0)
    for y = 0, TILE - 1 do
      local wob = math.floor(math.sin((y + x * 3) * 0.4) * 1.2)
      put(t, x, y, 7 + band + wob)
    end
  end
  for _ = 1, 4 do                                         -- veins
    local x, y = math.floor(rnd() * TILE), math.floor(rnd() * TILE)
    for _ = 1, 18 do
      put(t, x, y, 2)
      x = x + (rnd() < 0.5 and -1 or 1)
      y = y + (rnd() < 0.7 and 1 or 0)
    end
  end
  for _ = 1, 16 do put(t, math.floor(rnd() * TILE), math.floor(rnd() * TILE), 12) end  -- wet glints
  return t
end

------------------------------------------------------------------ output
local TILES = {
  { name = "scales", x = 0,  y = 0,  draw = draw_scales },
  { name = "belly",  x = 32, y = 0,  draw = draw_belly },
  { name = "bone",   x = 0,  y = 32, draw = draw_bone },
  { name = "flesh",  x = 32, y = 32, draw = draw_flesh },
}
for _, tile in ipairs(TILES) do tile.pixels = tile.draw() end

if app then
  local OUT = app.params.out
  if not OUT then print("ERROR:pass --script-param out=DIR") return end
  app.fs.makeAllDirectories(app.fs.joinPath(OUT, "src"))
  local spr = Sprite(SIZE, SIZE, ColorMode.RGB)
  spr.filename = "snake_scales"
  local first = spr.layers[1]
  for i, tile in ipairs(TILES) do
    local layer = i == 1 and first or spr:newLayer()
    layer.name = tile.name
    local img = Image(SIZE, SIZE, ColorMode.RGB)
    for y = 0, TILE - 1 do
      for x = 0, TILE - 1 do
        local c = RAMP[tile.pixels[y][x]]
        img:drawPixel(tile.x + x, tile.y + y, app.pixelColor.rgba(c[1], c[2], c[3], 255))
      end
    end
    spr:newCel(layer, spr.frames[1], img, Point(0, 0))
  end
  spr:saveAs(app.fs.joinPath(OUT, "src", "snake_scales.aseprite"))
  spr:saveCopyAs(app.fs.joinPath(OUT, "snake_scales.png"))
  spr:close()
  print("OK snake_scales.png")
else
  local path = arg and arg[1] or "snake_scales.ppm"
  local grid = {}
  for _, tile in ipairs(TILES) do
    for y = 0, TILE - 1 do
      for x = 0, TILE - 1 do grid[(tile.y + y) * SIZE + tile.x + x] = RAMP[tile.pixels[y][x]] end
    end
  end
  local f = assert(io.open(path, "wb"))
  f:write(string.format("P6\n%d %d\n255\n", SIZE, SIZE))
  for i = 0, SIZE * SIZE - 1 do
    local c = grid[i]
    f:write(string.char(c[1], c[2], c[3]))
  end
  f:close()
  print("OK " .. path)
end
