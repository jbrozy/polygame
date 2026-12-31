-- gen_ui_assets.lua - draws the UI pixel art in Aseprite.
--
--   Aseprite --batch --script-param out=F:/Polygame/assets/ui --script tools/gen_ui_assets.lua
--
-- Writes <out>/<name>.png for the game and <out>/src/<name>.aseprite as the
-- editable source. Running it again overwrites both, so hand edits to a
-- source file should be saved under another name.

local OUT = app.params.out
if not OUT then print("ERROR:pass --script-param out=DIR") return end
app.fs.makeAllDirectories(app.fs.joinPath(OUT, "src"))

------------------------------------------------------------------- palette

local function hex(s, a)
  return { tonumber(s:sub(1, 2), 16), tonumber(s:sub(3, 4), 16), tonumber(s:sub(5, 6), 16), a or 255 }
end
local function ramp(...)
  local r = {}
  for _, s in ipairs({ ... }) do r[#r + 1] = hex(s) end
  return r
end

local INK    = hex("0a080c")
local VOID   = hex("120e15")
local WOOD   = ramp("1c1310", "2e2018", "433023", "5c4330", "7a5c40", "9a7a56")
local IRON   = ramp("17161a", "29272c", "3f3c42", "5d5960", "857f84")
local STONE  = ramp("1d1c20", "302e33", "454248", "5e5a5f", "7b767a")
local BONE   = ramp("4a4032", "7d6f55", "b3a684", "d8cda9", "efe6c8")
local GREEN  = ramp("0d2417", "17492a", "2f8a45", "78ff8c", "dcffdf")
local PURPLE = ramp("170d1e", "28173a", "41265a", "65408a", "9468c0")
local BLOOD  = ramp("24080d", "4f0f17", "8a1c22", "bf3830", "ee7a5c")
local AMBER  = ramp("2c1408", "6a2f10", "b5591a", "f0a03c", "ffe09a")
local BLUE   = ramp("0f1630", "1f3263", "3a5fae", "5a8ceb", "b9d2ff")
local VIOLET = ramp("1e0f2c", "43205f", "7d3fae", "b464eb", "e6c2ff")
local PALE   = ramp("1a2230", "3a4a60", "7890ac", "bcd0e6", "f2f8ff")

------------------------------------------------------------------- drawing

local pc = app.pixelColor

local function put(img, x, y, c)
  x, y = math.floor(x + 0.5), math.floor(y + 0.5)
  if x < 0 or y < 0 or x >= img.width or y >= img.height then return end
  img:drawPixel(x, y, pc.rgba(c[1], c[2], c[3], c[4]))
end
local function solid(img, x, y)
  if x < 0 or y < 0 or x >= img.width or y >= img.height then return false end
  return pc.rgbaA(img:getPixel(x, y)) > 0
end
local function rect(img, x, y, w, h, c)
  for j = y, y + h - 1 do for i = x, x + w - 1 do put(img, i, j, c) end end
end
local function clear(img, x, y, w, h) rect(img, x, y, w, h, { 0, 0, 0, 0 }) end
local function frame(img, x, y, w, h, c)
  rect(img, x, y, w, 1, c) rect(img, x, y + h - 1, w, 1, c)
  rect(img, x, y, 1, h, c) rect(img, x + w - 1, y, 1, h, c)
end
local function line(img, x0, y0, x1, y1, c, thick)
  local n = math.max(math.abs(x1 - x0), math.abs(y1 - y0), 1)
  for i = 0, n do
    local x, y = x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n
    for a = 0, (thick or 1) - 1 do for b = 0, (thick or 1) - 1 do put(img, x + a, y + b, c) end end
  end
end
local function rows(img, x, y, legend, art)
  for j, r in ipairs(art) do
    for i = 1, #r do
      local c = legend[r:sub(i, i)]
      if c then put(img, x + i - 1, y + j - 1, c) end
    end
  end
end
-- 1 px outline on the outside of everything drawn so far
local function outline(img, c)
  local add = {}
  for y = 0, img.height - 1 do for x = 0, img.width - 1 do
    if not solid(img, x, y) and (solid(img, x - 1, y) or solid(img, x + 1, y) or solid(img, x, y - 1) or solid(img, x, y + 1)) then
      add[#add + 1] = { x, y }
    end
  end end
  for _, p in ipairs(add) do put(img, p[1], p[2], c or INK) end
end
-- shaded ball, light from the top left
local function ball(img, cx, cy, r, rmp)
  for y = math.floor(cy - r), math.ceil(cy + r) do for x = math.floor(cx - r), math.ceil(cx + r) do
    local dx, dy = (x - cx) / r, (y - cy) / r
    if dx * dx + dy * dy <= 1 then
      local l = math.sqrt((dx + 0.4) ^ 2 + (dy + 0.45) ^ 2)
      local k = l < 0.28 and 5 or l < 0.62 and 4 or l < 1.0 and 3 or l < 1.3 and 2 or 1
      put(img, x, y, rmp[math.min(k, #rmp)])
    end
  end end
end
-- filled polygon shaded across its own width at each row
local function poly(img, pts, rmp, lo, hi)
  for y = 0, img.height - 1 do
    local xs = {}
    for i = 1, #pts do
      local a, b = pts[i], pts[i % #pts + 1]
      if (a[2] <= y) ~= (b[2] <= y) then xs[#xs + 1] = a[1] + (y - a[2]) * (b[1] - a[1]) / (b[2] - a[2]) end
    end
    table.sort(xs)
    for i = 1, #xs - 1, 2 do
      local x0, x1 = math.floor(xs[i] + 0.5), math.floor(xs[i + 1] + 0.5)
      for x = x0, x1 do
        local k = (x - x0) / math.max(x1 - x0, 1)
        put(img, x, y, rmp[math.floor(hi - (hi - lo) * k + 0.5)])
      end
    end
  end
end
-- soft light in three flat steps, so it still reads as pixel art
local function halo(img, cx, cy, r, c, strength)
  for y = math.floor(cy - r), math.ceil(cy + r) do for x = math.floor(cx - r), math.ceil(cx + r) do
    local d = math.sqrt((x - cx) ^ 2 + (y - cy) ^ 2) / r
    local a = d < 0.4 and 70 or d < 0.7 and 38 or d <= 1 and 16 or 0
    if a > 0 then put(img, x, y, { c[1], c[2], c[3], math.floor(a * (strength or 1)) }) end
  end end
end

local rng = 1
local function seed(s) rng = s end
local function rnd(n) rng = (rng * 1103515245 + 12345) % 2147483648 return math.floor(rng / 65536) % n end

-- horizontal plank with grain streaks and an occasional knot
local function plank(img, x, y, w, h, knots)
  for j = 0, h - 1 do
    local base = 3
    if j == 0 then base = 5 elseif j == 1 then base = 4 elseif j >= h - 2 then base = 2 end
    rect(img, x, y + j, w, 1, WOOD[base])
    if j > 1 and j < h - 2 then
      local i = rnd(8)
      while i < w do
        local len = 3 + rnd(9)
        local tone = rnd(3) == 0 and 4 or 2
        rect(img, x + i, y + j, math.min(len, w - i), 1, WOOD[tone])
        i = i + len + 3 + rnd(12)
      end
    end
  end
  for _ = 1, knots or 0 do
    local kx, ky = x + 3 + rnd(math.max(w - 6, 1)), y + 4 + rnd(math.max(h - 8, 1))
    rect(img, kx - 1, ky, 3, 1, WOOD[1]) put(img, kx, ky - 1, WOOD[2]) put(img, kx, ky + 1, WOOD[2])
    put(img, kx, ky, INK)
  end
end
local function rivet(img, x, y)
  rect(img, x, y, 2, 2, IRON[3]) put(img, x, y, IRON[5]) put(img, x + 1, y + 1, IRON[1])
end
-- sunken 24x24 well with a 1 px rim, outer size 26x26
local function well(img, x, y, rim_hi, rim_lo)
  frame(img, x - 1, y - 1, 28, 28, INK)
  frame(img, x, y, 26, 26, rim_hi)
  rect(img, x, y + 25, 26, 1, rim_lo) rect(img, x + 25, y, 1, 26, rim_lo)
  rect(img, x + 1, y + 1, 24, 24, VOID)
  rect(img, x + 1, y + 1, 24, 2, INK) rect(img, x + 1, y + 1, 2, 24, INK)
end

------------------------------------------------------------------- assets

local made = {}
-- draw(layer, f): layer(name) gives the image to paint for frame f
local function asset(name, w, h, frames, draw, nine)
  local spr = Sprite(w, h, ColorMode.RGB)
  for _ = 2, frames do spr:newEmptyFrame() end
  local layers, order = {}, {}
  for f = 1, frames do
    local imgs = {}
    draw(function(lname)
      if not layers[lname] then
        if #order == 0 then layers[lname] = spr.layers[1] else layers[lname] = spr:newLayer() end
        layers[lname].name = lname
        order[#order + 1] = lname
      end
      if not imgs[lname] then imgs[lname] = Image(w, h, ColorMode.RGB) end
      return imgs[lname]
    end, f)
    for lname, img in pairs(imgs) do spr:newCel(layers[lname], f, img, Point(0, 0)) end
  end
  for _, fr in ipairs(spr.frames) do fr.duration = 0.14 end
  if nine then
    local s = spr:newSlice(Rectangle(0, 0, w, h))
    s.name = name
    s.center = Rectangle(nine, nine, w - 2 * nine, h - 2 * nine)
  end
  local sheet = Image(w * frames, h, ColorMode.RGB)
  for f = 1, frames do
    local flat = Image(w, h, ColorMode.RGB)
    flat:drawSprite(spr, f)
    sheet:drawImage(flat, Point(w * (f - 1), 0))
  end
  sheet:saveAs(app.fs.joinPath(OUT, name .. ".png"))
  spr:saveAs(app.fs.joinPath(OUT, "src", name .. ".aseprite"))
  spr:close()
  made[#made + 1] = string.format("%s %dx%d frames=%d", name, w, h, frames)
end

------------------------------------------------------------ shared pieces

local SKULL = {
  "....HHHHHHH....",
  "..HHLLLLLLLBB..",
  ".HLLLLLLLLLLBB.",
  ".HLLLLLLLLLLBB.",
  "HLLLLLLLLLLLBBD",
  "LLKKKLLLKKKLBBD",
  "LKKKKKLKKKKKBBD",
  "LKKGKKLKKGKKBDD",
  "LBKKKBLBKKKBBDD",
  ".LBBBLKLBBBBDD.",
  "..DLBKKKBBBDD..",
  "...BLLLLBBBD...",
  "...LKLKLKBKD...",
  "...BKBKBKDKD...",
}
local SKULL_KEY = { H = BONE[5], L = BONE[4], B = BONE[3], D = BONE[2], K = INK, G = GREEN[4] }

local FLAMES = {
  { "...G...", "...G...", "..GG...", "..GGG..", ".GGWG..", ".GWWGG.", ".GWWWG.", ".gGWGg.", "..ggg.." },
  { "..G....", "..GG...", "...G...", "..GGG..", "..GWGG.", ".GGWWG.", ".GWWWG.", ".gGWGg.", "..ggg.." },
  { ".......", "...G...", "...GG..", "..GGG..", "..GWGG.", ".GGWWG.", ".GWWWG.", ".gGWGg.", "..ggg.." },
  { "....G..", "...G...", "..GG...", ".GGGG..", ".GGWG..", ".GWWGG.", ".GWWWG.", ".gGWGg.", "..ggg.." },
}
local FLAME_KEY = { G = GREEN[4], W = GREEN[5], g = GREEN[3] }

-- candle standing on (x, base), 5 px wide
local function candle(img, x, base, h)
  rect(img, x, base - h, 5, h, BONE[3])
  rect(img, x, base - h, 1, h, BONE[4]) rect(img, x + 4, base - h, 1, h, BONE[2])
  rect(img, x, base - h, 5, 1, BONE[5])
  put(img, x - 1, base - h + 1, BONE[4]) put(img, x - 1, base - h + 2, BONE[3])
  put(img, x + 5, base - h + 1, BONE[3]) put(img, x + 5, base - h + 2, BONE[2]) put(img, x + 5, base - h + 3, BONE[2])
end
local function flame(layer, f, x, base)
  halo(layer("glow"), x + 2, base - 5, 13, GREEN[4], (f % 2 == 0) and 1.0 or 0.8)
  put(layer("flame"), x + 2, base - 1, INK)
  rows(layer("flame"), x - 1, base - 10, FLAME_KEY, FLAMES[f])
end

local GLYPHS = {
  ember  = { { 5, 0, 8, 4 }, { 8, 4, 8, 7 }, { 8, 7, 5, 10 }, { 5, 10, 2, 7 }, { 2, 7, 2, 5 }, { 2, 5, 5, 0 }, { 5, 5, 5, 7 } },
  bone   = { { 2, 2, 8, 8 }, { 2, 2, 0, 3 }, { 2, 2, 3, 0 }, { 8, 8, 10, 7 }, { 8, 8, 7, 10 } },
  hollow = { { 5, 0, 10, 5 }, { 10, 5, 7, 8 }, { 3, 8, 0, 5 }, { 0, 5, 5, 0 }, { 5, 5, 5, 10 } },
  wolf   = { { 0, 1, 2, 9 }, { 2, 9, 5, 4 }, { 5, 4, 8, 9 }, { 8, 9, 10, 1 } },
  raven  = { { 5, 10, 5, 2 }, { 5, 4, 1, 0 }, { 5, 4, 9, 0 }, { 5, 8, 1, 4 }, { 5, 8, 9, 4 } },
  witch  = { { 5, 0, 2, 7 }, { 5, 0, 8, 7 }, { 0, 8, 10, 8 }, { 5, 8, 5, 10 } },
  hearth = { { 5, 0, 0, 5 }, { 5, 0, 10, 5 }, { 1, 5, 1, 10 }, { 9, 5, 9, 10 }, { 5, 6, 3, 10 }, { 5, 6, 7, 10 } },
  moon   = { { 7, 0, 3, 2 }, { 3, 2, 1, 5 }, { 1, 5, 3, 8 }, { 3, 8, 7, 10 }, { 7, 10, 5, 7 }, { 5, 7, 5, 3 }, { 5, 3, 7, 0 } },
}
local function glyph(img, x, y, g, c)
  for _, s in ipairs(GLYPHS[g]) do line(img, x + s[1], y + s[2], x + s[3], y + s[4], c) end
end

-------------------------------------------------------------- health bar
-- A staff lying on its side. Its crook holds a soul orb, its split shaft
-- holds a glass tube: 118x8 cavity at (40, 17).

local TUBE_X, TUBE_Y, TUBE_W, TUBE_H = 40, 17, 118, 8

asset("healthbar_frame", 176, 42, 1, function(layer)
  local img = layer("staff")
  seed(7)
  plank(img, 34, 11, 130, 20, 2)
  -- shaft tapers to a splintered tip
  for i = 0, 11 do
    local h = math.max(12 - i, 1)
    local y = 21 - math.floor(h / 2)
    rect(img, 163 + i, y, 1, h, WOOD[3]) put(img, 163 + i, y, WOOD[5]) put(img, 163 + i, y + h - 1, WOOD[2])
  end
  -- crook: thick branch around the orb, open at the top
  for a = -60, 250, 2 do
    local t = math.rad(a)
    local thick = a < -20 and 2.2 or 3.4
    ball(img, 20 + math.cos(t) * 15.5, 21 + math.sin(t) * 15.5, thick, { WOOD[1], WOOD[2], WOOD[3], WOOD[4], WOOD[5] })
  end
  line(img, 28, 5, 32, 1, WOOD[4], 2) line(img, 9, 8, 5, 3, WOOD[4], 2) line(img, 5, 34, 2, 38, WOOD[3], 2)
  ball(img, 36, 14, 3.4, WOOD) ball(img, 36, 28, 3.4, WOOD)
  for y = 0, 41 do for x = 0, 40 do
    if (x - 20) ^ 2 + (y - 21) ^ 2 < 12.4 ^ 2 then clear(img, x, y, 1, 1) end
  end end
  clear(img, TUBE_X, TUBE_Y, TUBE_W, TUBE_H)
  outline(img)
  -- the orb sits behind the frame, so drop the inner outline spill there
  local iron = layer("iron")
  for _, x in ipairs({ 37, 158 }) do
    rect(iron, x, 9, 4, 24, IRON[3]) rect(iron, x, 9, 1, 24, IRON[5]) rect(iron, x + 3, 9, 1, 24, IRON[1])
    rect(iron, x, 9, 4, 1, IRON[4]) rect(iron, x, 32, 4, 1, IRON[1])
    put(iron, x + 1, 12, IRON[5]) put(iron, x + 1, 29, IRON[5])
  end
  clear(iron, TUBE_X, TUBE_Y, TUBE_W, TUBE_H)
  outline(iron)
  clear(iron, TUBE_X, TUBE_Y, TUBE_W, TUBE_H)
  -- carved runes on the lower rail, glass shine on the tube
  local glow = layer("runes")
  for i = 0, 9 do
    local x = 50 + i * 10
    local s = i % 5
    rect(glow, x, 27, 1, 3, GREEN[3])
    if s == 0 then put(glow, x + 1, 27, GREEN[3]) put(glow, x + 2, 28, GREEN[3])
    elseif s == 1 then put(glow, x - 1, 28, GREEN[3]) put(glow, x + 1, 28, GREEN[3])
    elseif s == 2 then rect(glow, x + 2, 27, 1, 3, GREEN[3]) put(glow, x + 1, 28, GREEN[3])
    elseif s == 3 then put(glow, x + 1, 29, GREEN[3]) put(glow, x - 1, 27, GREEN[3])
    else put(glow, x + 1, 28, GREEN[3]) put(glow, x + 2, 27, GREEN[3]) put(glow, x + 2, 29, GREEN[3]) end
    put(glow, x, 28, GREEN[4])
  end
  -- twine with a hanging bone charm
  local charm = layer("charm")
  for _, x in ipairs({ 146, 149, 152 }) do line(charm, x, 10, x - 2, 15, BONE[2]) line(charm, x - 1, 26, x - 3, 31, BONE[2]) end
  rect(charm, 148, 32, 1, 2, BONE[2])
  rect(charm, 147, 34, 3, 5, BONE[4]) rect(charm, 149, 34, 1, 5, BONE[2])
  put(charm, 146, 34, BONE[4]) put(charm, 150, 34, BONE[3]) put(charm, 146, 38, BONE[4]) put(charm, 150, 38, BONE[3])
  outline(charm)
end)

asset("healthbar_back", TUBE_W, TUBE_H, 1, function(layer)
  local img = layer("glass")
  rect(img, 0, 0, TUBE_W, TUBE_H, BLOOD[1])
  rect(img, 0, 0, TUBE_W, 2, INK) rect(img, 0, TUBE_H - 1, TUBE_W, 1, hex("3a161a"))
  for x = 12, TUBE_W - 1, 12 do rect(img, x, 2, 1, 2, INK) end
end)

asset("healthbar_fill", TUBE_W, TUBE_H, 4, function(layer, f)
  local img = layer("blood")
  local tone = { 3, 4, 4, 3, 3, 3, 2, 2 }
  for y = 0, TUBE_H - 1 do rect(img, 0, y, TUBE_W, 1, BLOOD[tone[y + 1]]) end
  rect(img, 0, 1, TUBE_W, 1, hex("d9574a"))
  seed(21)
  for _ = 1, 16 do -- slow currents and bubbles drifting right
    local x, y, len = rnd(TUBE_W), 3 + rnd(4), 3 + rnd(6)
    for i = 0, len - 1 do put(img, (x + i + f * 2) % TUBE_W, y, BLOOD[rnd(3) == 0 and 2 or 4]) end
  end
  for i = 0, 5 do put(img, (i * 21 + 9 + f) % TUBE_W, 2 + (i * 5 + f) % 4, BLOOD[5]) end
end)

-- bright lip drawn at the right end of the filled part
asset("healthbar_edge", 3, TUBE_H, 1, function(layer)
  local img = layer("edge")
  rect(img, 0, 0, 1, TUBE_H, BLOOD[4]) rect(img, 1, 0, 1, TUBE_H, BLOOD[5]) rect(img, 2, 1, 1, TUBE_H - 2, BLOOD[4])
end)

-- soul orb for the crook, 26x26 at (7, 8). Calm centre: the age fits on it.
asset("healthbar_orb", 26, 26, 4, function(layer, f)
  local img = layer("orb")
  for y = 0, 25 do for x = 0, 25 do
    local dx, dy = (x - 13) / 12.6, (y - 13) / 12.6
    local d = math.sqrt(dx * dx + dy * dy)
    if d <= 1 then
      local swirl = math.sin(math.atan(dy, dx) * 3 + d * 7 - f * math.pi / 2)
      local c = GREEN[1]
      if d > 0.9 then c = GREEN[2]
      elseif d > 0.55 and swirl > 0.55 then c = GREEN[3]
      elseif d > 0.42 and swirl > -0.1 then c = GREEN[2] end
      put(img, x, y, c)
    end
  end end
  local shine = layer("shine")
  line(shine, 6, 7, 9, 4, GREEN[5]) put(shine, 5, 9, GREEN[4]) put(shine, 11, 3, GREEN[4])
  put(shine, 20, 19, GREEN[3]) put(shine, 19, 20, GREEN[3])
end)

-------------------------------------------------------------- action bar
-- left cap + one segment per ability + right cap. Segment: 34x44,
-- icon well 24x24 at (5, 6), key plate 24x8 at (5, 34).

asset("actionbar_slot", 34, 44, 1, function(layer)
  local img = layer("wood")
  seed(3)
  plank(img, 0, 1, 34, 42, 2)
  rect(img, 0, 0, 34, 1, INK) rect(img, 0, 43, 34, 1, INK)
  local iron = layer("iron")
  rect(iron, 0, 1, 2, 42, IRON[2]) rect(iron, 0, 1, 1, 42, IRON[3])
  rect(iron, 32, 1, 2, 42, IRON[2]) rect(iron, 33, 1, 1, 42, IRON[1])
  for _, y in ipairs({ 3, 21, 39 }) do rivet(iron, 0, y) rivet(iron, 32, y) end
  well(iron, 4, 5, IRON[4], IRON[2])
  for _, p in ipairs({ { 4, 5 }, { 28, 5 }, { 4, 29 }, { 28, 29 } }) do rivet(iron, p[1], p[2]) end
  local plate = layer("key plate")
  rect(plate, 4, 33, 26, 10, INK)
  rect(plate, 5, 34, 24, 8, BONE[1]) rect(plate, 5, 34, 24, 1, BONE[2]) rect(plate, 5, 41, 24, 1, WOOD[1])
end)

-- laid over a segment when its spell is ready
asset("actionbar_ready", 34, 44, 4, function(layer, f)
  local img = layer("glow")
  local a = ({ 255, 215, 170, 215 })[f]
  frame(img, 3, 4, 28, 28, { GREEN[3][1], GREEN[3][2], GREEN[3][3], math.floor(a * 0.45) })
  frame(img, 4, 5, 26, 26, { GREEN[4][1], GREEN[4][2], GREEN[4][3], a })
  for _, p in ipairs({ { 4, 5 }, { 29, 5 }, { 4, 30 }, { 29, 30 } }) do put(img, p[1], p[2], GREEN[5]) end
end)

-- Caps are 44x68; their plank lines up with the segments from y = 24 down.
asset("actionbar_left", 44, 68, 4, function(layer, f)
  local img = layer("wood")
  seed(11)
  plank(img, 14, 25, 30, 42, 1)
  for y = 25, 66 do clear(img, 14, y, rnd(5) + (y % 7 == 0 and 3 or 0), 1) end
  outline(img)
  rect(img, 43, 25, 1, 42, WOOD[2])
  local roots = layer("roots")
  line(roots, 43, 60, 26, 64, WOOD[4], 2) line(roots, 26, 64, 8, 62, WOOD[4], 2) line(roots, 8, 62, 2, 66, WOOD[3], 2)
  line(roots, 20, 63, 12, 67, WOOD[3], 1)
  outline(roots)
  local s = layer("skull")
  candle(s, 18, 33, 11)
  rows(s, 13, 33, SKULL_KEY, SKULL)
  put(s, 18, 33, BONE[5]) put(s, 18, 34, BONE[5]) put(s, 22, 33, BONE[4]) put(s, 22, 34, BONE[4]) put(s, 22, 35, BONE[3])
  outline(s)
  if f % 2 == 0 then put(s, 16, 40, GREEN[5]) put(s, 22, 40, GREEN[5]) end
  glyph(layer("runes"), 30, 47, "witch", GREEN[3])
  flame(layer, f, 18, 23)
end)

asset("actionbar_right", 44, 68, 4, function(layer, f)
  local img = layer("wood")
  seed(29)
  plank(img, 0, 25, 30, 42, 1)
  for y = 25, 66 do local n = rnd(5) + (y % 6 == 0 and 3 or 0) clear(img, 30 - n, y, n, 1) end
  outline(img)
  rect(img, 0, 25, 1, 42, WOOD[2])
  -- three old spell books
  local b = layer("books")
  local function book(x, y, w, h, rmp)
    rect(b, x, y, w, h, rmp[3]) rect(b, x, y, w, 1, rmp[4]) rect(b, x, y + h - 1, w, 1, rmp[2])
    rect(b, x + w - 3, y + 1, 3, h - 2, BONE[3])
    for j = y + 2, y + h - 2, 2 do rect(b, x + w - 3, j, 3, 1, BONE[2]) end
    rect(b, x + 3, y, 1, h, AMBER[3]) rect(b, x + w - 7, y, 1, h, AMBER[3])
    put(b, x, y, rmp[2]) put(b, x, y + h - 1, rmp[1])
  end
  book(10, 57, 31, 9, PURPLE)
  book(13, 49, 27, 8, BLOOD)
  book(11, 42, 26, 7, GREEN)
  candle(b, 22, 42, 13)
  outline(b)
  glyph(layer("runes"), 2, 30, "moon", GREEN[3])
  flame(layer, f, 22, 29)
end)

------------------------------------------------------------- spell icons

asset("icon_grave_bolt", 24, 24, 1, function(layer)
  local img = layer("icon")
  rect(img, 0, 0, 24, 24, PURPLE[1])
  for i = 0, 13 do -- tail, thickest behind the skull
    local r = 1 + i * 0.36
    ball(img, 2 + i * 0.95, 21 - i * 0.95, r, { GREEN[1], GREEN[2], GREEN[2], GREEN[3], GREEN[3] })
  end
  line(img, 1, 15, 7, 9, GREEN[2]) line(img, 9, 22, 15, 17, GREEN[2]) line(img, 4, 18, 9, 13, GREEN[4])
  ball(img, 15, 8, 7.2, { GREEN[2], GREEN[3], GREEN[4], GREEN[4], GREEN[5] })
  rows(img, 11, 5, { K = GREEN[1] }, { "KK...KK", "KK...KK", "KK...KK", "...K...", ".......", ".K.K.K.", ".K.K.K." })
end)

asset("icon_hex_slam", 24, 24, 1, function(layer)
  local img = layer("icon")
  rect(img, 0, 0, 24, 24, PURPLE[1])
  -- shockwave ring on the ground, then cracks and the staff driven down
  for a = 0, 359, 3 do
    local t = math.rad(a)
    put(img, 11.5 + math.cos(t) * 10.5, 17 + math.sin(t) * 4.6, GREEN[3])
    put(img, 11.5 + math.cos(t) * 6.5, 17 + math.sin(t) * 2.6, GREEN[4])
  end
  for _, p in ipairs({ { 2, 8 }, { 5, 4 }, { 18, 4 }, { 21, 8 } }) do line(img, 11 + (p[1] - 11) * 0.45, 14 + (p[2] - 14) * 0.45, p[1], p[2], GREEN[3]) end
  line(img, 11, 1, 11, 16, WOOD[5], 2) line(img, 12, 1, 12, 16, WOOD[3])
  rect(img, 9, 2, 6, 2, IRON[4]) rect(img, 9, 4, 6, 1, IRON[2])
  ball(img, 11.5, 16, 3.2, { GREEN[3], GREEN[4], GREEN[4], GREEN[5], GREEN[5] })
end)

asset("icon_dash", 24, 24, 1, function(layer)
  local img = layer("icon")
  rect(img, 0, 0, 24, 24, PURPLE[1])
  -- the mage lunging right, one green echo behind
  local function mage(x, body, hat, flat)
    poly(img, { { x + 13, 11 }, { x + 19, 11 }, { x + 16, 22 }, { x + 6, 22 } }, body, flat or 2, flat or 4)
    poly(img, { { x + 10, 2 }, { x + 12, 2 }, { x + 19, 9 }, { x + 13, 9 } }, hat, flat or 3, flat or 5)
    line(img, x + 9, 9, x + 22, 9, hat[flat or 4]) line(img, x + 10, 10, x + 21, 10, hat[flat or 2])
  end
  mage(-6, GREEN, GREEN, 2)
  mage(0, PURPLE, PURPLE)
  rect(img, 16, 11, 4, 2, BONE[4]) put(img, 18, 11, INK)
  line(img, 0, 13, 9, 13, GREEN[4]) line(img, 1, 17, 6, 17, GREEN[4]) line(img, 0, 5, 7, 5, GREEN[3])
end)

--------------------------------------------------------------- rune stones

for name, rmp in pairs({ ember = AMBER, bone = BONE, hollow = VIOLET, wolf = PALE, raven = BLUE, witch = GREEN, hearth = BLOOD, moon = PALE }) do
  asset("rune_" .. name, 24, 24, 1, function(layer)
    local img = layer("stone")
    seed(#name * 37 + name:byte(1))
    local cut = {}
    for i = 1, 4 do cut[i] = 3 + rnd(3) end
    for y = 1, 22 do for x = 2, 21 do
      local l, r, t, b = x - 2, 21 - x, y - 1, 22 - y
      if l + t >= cut[1] and r + t >= cut[2] and l + b >= cut[3] and r + b >= cut[4] then
        local k = 3
        if l + t <= cut[1] + 1 or t == 0 or l == 0 then k = 5 elseif t == 1 or l == 1 then k = 4
        elseif r + b <= cut[4] + 1 or b == 0 or r == 0 then k = 1 elseif b == 1 or r == 1 then k = 2
        elseif rnd(9) == 0 then k = 2 elseif rnd(14) == 0 then k = 4 end
        put(img, x, y, STONE[k])
      end
    end end
    outline(img)
    local g = layer("glyph")
    glyph(g, 7, 8, name, INK)
    glyph(g, 7, 7, name, rmp[4])
    for _, s in ipairs({ GLYPHS[name][1] }) do put(g, 7 + s[1], 7 + s[2], rmp[5]) end
  end)
end

---------------------------------------------------------------- gear icons

asset("item_staff", 24, 24, 1, function(layer)
  local img = layer("icon")
  line(img, 3, 20, 13, 9, WOOD[4], 2) line(img, 4, 21, 14, 10, WOOD[2])
  for a = 100, 350, 8 do
    local t = math.rad(a)
    ball(img, 16.5 + math.cos(t) * 5, 7 + math.sin(t) * 5, 1.2, WOOD)
  end
  ball(img, 17, 7, 2.8, GREEN)
  line(img, 7, 15, 9, 17, IRON[5]) line(img, 6, 16, 8, 18, IRON[3])
  outline(img)
end)
asset("item_hood", 24, 24, 1, function(layer)
  local img = layer("icon")
  poly(img, { { 15, 1 }, { 17, 3 }, { 15, 6 }, { 19, 17 }, { 5, 17 }, { 10, 6 } }, PURPLE, 2, 4)
  for a = 0, 359, 4 do
    local t = math.rad(a)
    for r = 0, 1, 0.12 do put(img, 12 + math.cos(t) * 10 * r, 18 + math.sin(t) * 3 * r, PURPLE[math.sin(t) < 0 and 2 or 3]) end
  end
  line(img, 6, 15, 18, 15, AMBER[3]) line(img, 6, 16, 18, 16, AMBER[2]) rect(img, 11, 14, 3, 3, AMBER[4]) put(img, 12, 15, INK)
  line(img, 3, 17, 8, 19, PURPLE[4])
  outline(img)
end)
asset("item_robe", 24, 24, 1, function(layer)
  local img = layer("icon")
  poly(img, { { 9, 3 }, { 6, 4 }, { 1, 13 }, { 5, 16 }, { 9, 9 } }, PURPLE, 3, 4)
  poly(img, { { 14, 3 }, { 17, 4 }, { 22, 13 }, { 18, 16 }, { 14, 9 } }, PURPLE, 2, 3)
  poly(img, { { 8, 2 }, { 15, 2 }, { 15, 11 }, { 18, 22 }, { 5, 22 }, { 8, 11 } }, PURPLE, 3, 5)
  line(img, 7, 6, 7, 11, PURPLE[1]) line(img, 16, 6, 16, 11, PURPLE[1])
  line(img, 9, 2, 11, 6, INK) line(img, 14, 2, 12, 6, INK) rect(img, 10, 2, 4, 2, INK)
  line(img, 11, 14, 11, 20, PURPLE[2]) line(img, 8, 15, 7, 20, PURPLE[3])
  rect(img, 8, 11, 8, 2, WOOD[5]) rect(img, 11, 11, 2, 2, AMBER[4])
  line(img, 5, 21, 18, 21, GREEN[4]) line(img, 1, 13, 5, 16, GREEN[3]) line(img, 22, 13, 18, 16, GREEN[3])
  outline(img)
end)
asset("item_boots", 24, 24, 1, function(layer)
  local img = layer("icon")
  poly(img, { { 6, 3 }, { 13, 3 }, { 13, 12 }, { 20, 15 }, { 21, 20 }, { 5, 20 } }, WOOD, 3, 5)
  rect(img, 5, 2, 10, 3, WOOD[6]) rect(img, 5, 4, 10, 1, WOOD[3])
  rect(img, 5, 20, 17, 2, WOOD[1]) rect(img, 5, 20, 5, 3, WOOD[1])
  for _, y in ipairs({ 8, 13 }) do
    rect(img, 6, y, 8, 2, WOOD[2]) rect(img, 11, y, 2, 2, AMBER[4])
  end
  put(img, 18, 16, WOOD[6]) put(img, 17, 16, WOOD[6])
  outline(img)
end)
asset("item_ring", 24, 24, 1, function(layer)
  local img = layer("icon")
  for a = 0, 359, 3 do
    local t = math.rad(a)
    for r = 5.6, 7.6, 0.5 do
      local lit = math.cos(t - math.rad(225))
      put(img, 11.5 + math.cos(t) * r, 14 + math.sin(t) * r, AMBER[lit > 0.5 and 4 or lit > -0.4 and 3 or 2])
    end
  end
  poly(img, { { 11, 1 }, { 13, 1 }, { 16, 5 }, { 12, 10 }, { 11, 10 }, { 7, 5 } }, GREEN, 2, 4)
  line(img, 10, 3, 9, 5, GREEN[5])
  outline(img)
end)
asset("item_amulet", 24, 24, 1, function(layer)
  local img = layer("icon")
  for a = 180, 360, 6 do
    local t = math.rad(a)
    if a % 12 == 0 then put(img, 11.5 + math.cos(t) * 8, 9 + math.sin(t) * 7.5, IRON[5]) else put(img, 11.5 + math.cos(t) * 8, 9 + math.sin(t) * 7.5, IRON[4]) end
  end
  line(img, 3, 9, 9, 14, IRON[4]) line(img, 20, 9, 14, 14, IRON[3])
  poly(img, { { 11, 12 }, { 13, 12 }, { 17, 17 }, { 12, 23 }, { 11, 23 }, { 6, 17 } }, AMBER, 2, 3)
  poly(img, { { 11, 14 }, { 12, 14 }, { 15, 17 }, { 12, 21 }, { 11, 21 }, { 8, 17 } }, GREEN, 2, 4)
  put(img, 10, 16, GREEN[5])
  outline(img)
end)

------------------------------------------------------- slots and sockets

local function item_slot(name, rmp)
  asset(name, 28, 28, 1, function(layer)
    local img = layer("slot")
    well(img, 1, 1, rmp and rmp[4] or IRON[3], rmp and rmp[3] or IRON[2])
    if rmp then
      rect(img, 3, 3, 22, 22, rmp[1])
      for _, p in ipairs({ { 1, 1 }, { 25, 1 }, { 1, 25 }, { 25, 25 } }) do rect(img, p[1], p[2], 2, 2, rmp[5]) end
    end
  end)
end
item_slot("slot_empty", nil)
item_slot("slot_green", GREEN)
item_slot("slot_blue", BLUE)
item_slot("slot_violet", VIOLET)

local function socket(name, state)
  asset(name, 28, 28, 1, function(layer)
    local img = layer("stone")
    ball(img, 13.5, 13.5, 13, { STONE[1], STONE[2], STONE[3], STONE[3], STONE[4] })
    for y = 0, 27 do for x = 0, 27 do
      if (x - 13.5) ^ 2 + (y - 13.5) ^ 2 < 10 ^ 2 then put(img, x, y, VOID) end
    end end
    outline(img)
    for a = 0, 359, 4 do
      local t = math.rad(a)
      put(img, 13.5 + math.cos(t) * 10, 13.5 + math.sin(t) * 10, math.sin(t) < 0.2 and INK or STONE[4])
    end
    local tick = state == "hover" and GREEN[4] or state == "locked" and STONE[1] or GREEN[3]
    for a = 0, 315, 45 do
      local t = math.rad(a)
      rect(img, math.floor(13.5 + math.cos(t) * 11.5), math.floor(13.5 + math.sin(t) * 11.5), 2, 2, tick)
    end
    if state == "hover" then halo(layer("glow"), 13.5, 13.5, 10, GREEN[4], 1) end
    if state == "locked" then
      local c = layer("chains")
      for i = 0, 10 do
        local a, b = 4 + i * 2, 23 - i * 2
        put(c, a, a, IRON[4]) put(c, a + 1, a, IRON[5]) put(c, a, a + 1, IRON[3])
        put(c, b, a, IRON[4]) put(c, b - 1, a, IRON[5]) put(c, b, a + 1, IRON[3])
      end
      rect(c, 10, 13, 8, 7, IRON[4]) rect(c, 10, 13, 8, 1, IRON[5]) rect(c, 10, 19, 8, 1, IRON[2])
      frame(c, 11, 9, 6, 5, IRON[4]) rect(c, 13, 15, 2, 3, INK)
      outline(c)
    end
  end)
end
socket("socket_empty", "empty")
socket("socket_hover", "hover")
socket("socket_locked", "locked")

------------------------------------------------------------------- menus
-- Nine-patch edges only vary across the edge, never along it, so they
-- stretch without smearing.

asset("panel", 64, 64, 1, function(layer)
  local img = layer("fill")
  rect(img, 0, 0, 64, 64, { VOID[1], VOID[2], VOID[3], 244 })
  local wood = layer("wood")
  local tone = { 5, 4, 3, 3, 2, 3, 2, 1 }
  for i = 0, 7 do
    frame(wood, 1 + i, 1 + i, 62 - 2 * i, 62 - 2 * i, WOOD[tone[i + 1]])
    rect(wood, 1 + i, 62 - i, 62 - 2 * i, 1, WOOD[tone[8 - i]]) rect(wood, 62 - i, 1 + i, 1, 62 - 2 * i, WOOD[tone[8 - i]])
  end
  frame(wood, 0, 0, 64, 64, INK) frame(wood, 9, 9, 46, 46, INK)
  frame(wood, 10, 10, 44, 44, PURPLE[2])
  local iron = layer("iron")
  for _, c in ipairs({ { 0, 0, 1, 1 }, { 63, 0, -1, 1 }, { 0, 63, 1, -1 }, { 63, 63, -1, -1 } }) do
    local function at(x, y, col) put(iron, c[1] + x * c[3], c[2] + y * c[4], col) end
    for y = 0, 18 do for x = 0, 18 do
      if (x <= 10 or y <= 10) and not (x > 10 and y > 10) and x + y < 27 then
        local edge = x == 0 or y == 0 or x + y == 26 or (x == 10 and y >= 10) or (y == 10 and x >= 10)
        local k = (c[4] > 0 and y or 10 - y) <= 2 and 4 or 3
        at(x, y, edge and INK or IRON[k])
      end
    end end
    for _, p in ipairs({ { 14, 5 }, { 5, 14 } }) do at(p[1], p[2], IRON[5]) at(p[1] + 1, p[2], IRON[2]) at(p[1], p[2] + 1, IRON[2]) at(p[1] + 1, p[2] + 1, IRON[1]) end
    for d = -2, 2 do for e = -2, 2 do if math.abs(d) + math.abs(e) <= 2 then at(6 + d, 6 + e, math.abs(d) + math.abs(e) == 2 and GREEN[2] or GREEN[3]) end end end
    at(6, 6, GREEN[5])
  end
end, 20)

asset("panel_crest", 64, 34, 1, function(layer)
  local img = layer("horns")
  for i = 0, 18 do -- ram horns curling out of the skull
    local t = i / 18
    local x, y = 8 + t * 19, 10 * math.sin(t * math.pi) + 7 * t
    ball(img, 25 - t * 20, 17 - y * 0.9 + t * 9, 3.4 - t * 2.2, { BONE[1], BONE[1], BONE[2], BONE[2], BONE[3] })
    ball(img, 38 + t * 20, 17 - y * 0.9 + t * 9, 3.4 - t * 2.2, { BONE[1], BONE[1], BONE[1], BONE[2], BONE[2] })
  end
  outline(img)
  local s = layer("skull")
  rows(s, 24, 14, SKULL_KEY, SKULL)
  outline(s)
  halo(layer("glow"), 27, 21, 4, GREEN[4], 1) halo(layer("glow"), 33, 21, 4, GREEN[4], 1)
end)

local function button(name, state)
  asset(name, 48, 20, 1, function(layer)
    local img = layer("wood")
    local lit = state == "hover"
    local off = state == "pressed" and -1 or 0
    local tone = { 5, 4, 3, 3, 3, 4, 3, 3, 3, 3, 2, 3, 3, 3, 2, 2 }
    for i = 1, 16 do
      local c = WOOD[math.max(tone[i] + off, 1)]
      if state == "disabled" then c = STONE[math.max(tone[i] - 2, 1)] end
      rect(img, 2, 1 + i, 44, 1, c)
    end
    if state == "pressed" then rect(img, 2, 2, 44, 2, WOOD[1]) end
    frame(img, 1, 1, 46, 18, lit and GREEN[4] or state == "pressed" and GREEN[3] or state == "disabled" and STONE[2] or IRON[4])
    frame(img, 0, 0, 48, 20, INK)
    for _, x in ipairs({ 0, 42 }) do
      rect(img, x, 0, 6, 20, INK) rect(img, x + 1, 1, 4, 18, lit and GREEN[2] or IRON[2])
      rect(img, x + 1, 1, 1, 18, lit and GREEN[3] or IRON[4])
      rivet(img, x + 2, 4) rivet(img, x + 2, 14)
      put(img, x + 2, 9, lit and GREEN[5] or GREEN[state == "disabled" and 1 or 3]) put(img, x + 3, 10, lit and GREEN[4] or GREEN[state == "disabled" and 1 or 2])
    end
  end, 7)
end
button("button_normal", "normal")
button("button_hover", "hover")
button("button_pressed", "pressed")
button("button_disabled", "disabled")

asset("tooltip", 24, 24, 1, function(layer)
  local img = layer("box")
  rect(img, 1, 1, 22, 22, { 10, 8, 12, 248 })
  frame(img, 0, 0, 24, 24, INK) frame(img, 1, 1, 22, 22, BONE[1]) frame(img, 2, 2, 20, 20, INK)
  for _, p in ipairs({ { 0, 0 }, { 20, 0 }, { 0, 20 }, { 20, 20 } }) do
    rect(img, p[1], p[2], 4, 4, INK) rect(img, p[1] + 1, p[2] + 1, 2, 2, BONE[3])
  end
end, 6)

asset("row_hover", 24, 11, 1, function(layer)
  local img = layer("row")
  rect(img, 0, 0, 24, 11, { PURPLE[3][1], PURPLE[3][2], PURPLE[3][3], 150 })
  rect(img, 0, 0, 2, 11, GREEN[3]) rect(img, 0, 3, 2, 5, GREEN[4])
end)

asset("divider", 120, 9, 1, function(layer)
  local img = layer("line")
  for x = 4, 115 do
    local d = math.abs(x - 59.5)
    put(img, x, 4, d > 48 and WOOD[2] or d > 30 and WOOD[3] or WOOD[5])
    if d < 44 then put(img, x, 5, WOOD[1]) end
  end
  for _, x in ipairs({ 36, 83 }) do rect(img, x - 1, 3, 3, 3, BONE[2]) put(img, x, 4, BONE[4]) end
  for d = -4, 4 do for e = -4, 4 do
    local m = math.abs(d) + math.abs(e)
    if m <= 4 then put(img, 60 + d, 4 + e, m == 4 and INK or m == 3 and IRON[4] or m == 0 and GREEN[5] or GREEN[3]) end
  end end
end)

asset("crosshair", 15, 15, 1, function(layer)
  local img = layer("mark")
  for _, p in ipairs({ { 7, 0, 0, 1 }, { 7, 14, 0, -1 }, { 0, 7, 1, 0 }, { 14, 7, -1, 0 } }) do
    for i = 0, 3 do put(img, p[1] + p[3] * i, p[2] + p[4] * i, i == 3 and GREEN[4] or BONE[4]) end
  end
  outline(img, { 10, 8, 12, 150 })
  put(img, 7, 7, GREEN[5])
end)

-- wand pointer, hot spot at (0, 0)
asset("cursor", 18, 18, 1, function(layer)
  local img = layer("wand")
  line(img, 5, 5, 15, 15, WOOD[5], 2) line(img, 6, 5, 16, 15, WOOD[3])
  rect(img, 12, 12, 3, 3, IRON[4])
  outline(img)
  rows(img, 0, 0, { W = GREEN[5], G = GREEN[4], g = GREEN[3] }, { "WWGGg", "WWGg.", "GGWG.", "Gg.Gg", "g..g." })
end)

--------------------------------------------------------------- menu: logo
-- Letters are pulled with a slanted broad nib, which gives the blackletter
-- thick and thin by itself. Change TITLE when the game gets its real name
-- and add any missing letters here.

local TITLE = "POLYGAME"
local LETTERS = { -- advance, then strokes as point lists
  P = { 26, { { 3, 0 }, { 3, 33 } }, { { 3, 3 }, { 13, 1 }, { 17, 6 }, { 16, 14 }, { 4, 18 } } },
  O = { 28, { { 9, 0 }, { 1, 8 }, { 1, 25 }, { 9, 33 }, { 17, 25 }, { 17, 8 }, { 9, 0 } } },
  L = { 25, { { 4, 0 }, { 4, 31 }, { 8, 33 }, { 16, 29 } } },
  G = { 28, { { 16, 5 }, { 9, 0 }, { 1, 8 }, { 1, 25 }, { 9, 33 }, { 17, 27 }, { 17, 18 }, { 10, 18 } } },
  A = { 28, { { 10, 0 }, { 1, 33 } }, { { 10, 0 }, { 18, 33 } }, { { 4, 22 }, { 15, 22 } } },
  M = { 33, { { 2, 33 }, { 2, 2 }, { 11, 19 }, { 21, 2 }, { 21, 33 } } },
  E = { 25, { { 15, 1 }, { 3, 3 }, { 3, 31 }, { 8, 33 }, { 16, 30 } }, { { 3, 17 }, { 12, 16 } } },
}
asset("menu_logo", 244, 84, 4, function(layer, f)
  local img = layer("letters")
  local mark = { 255, 0, 255, 255 }
  local x, top, staff_x = 8, 30, nil
  for i = 1, #TITLE do
    local ch = TITLE:sub(i, i)
    if ch == "Y" then staff_x = x + 11 x = x + 30
    else
      local l = LETTERS[ch]
      for s = 2, #l do for p = 1, #l[s] - 1 do
        local a, b = l[s][p], l[s][p + 1]
        for n = 0, 6 do
          line(img, x + a[1] + n, top + a[2] - n * 0.6, x + b[1] + n, top + b[2] - n * 0.6, mark)
          line(img, x + a[1] + n, top + 1 + a[2] - n * 0.6, x + b[1] + n, top + 1 + b[2] - n * 0.6, mark)
        end
      end end
      x = x + l[1]
    end
  end
  -- bone face, lit from above, with green light soaking up from below
  local paint = {}
  seed(5)
  for yy = 0, 83 do for xx = 0, 243 do
    if solid(img, xx, yy) then
      local d = yy - top
      local c = BONE[4]
      if d > 25 then c = GREEN[3] elseif d > 21 then c = (xx + yy) % 2 == 0 and GREEN[3] or BONE[2]
      elseif d > 15 then c = BONE[2] elseif d > 11 then c = (xx + yy) % 2 == 0 and BONE[2] or BONE[3] elseif d > 3 then c = BONE[3] end
      if not solid(img, xx - 1, yy) or not solid(img, xx, yy - 1) then c = d > 22 and GREEN[4] or BONE[5]
      elseif not solid(img, xx + 1, yy) or not solid(img, xx, yy + 1) then c = d > 22 and GREEN[2] or BONE[1]
      elseif rnd(23) == 0 then c = d > 22 and GREEN[2] or BONE[2] end
      paint[#paint + 1] = { xx, yy, c }
    end
  end end
  for _, p in ipairs(paint) do put(img, p[1], p[2], p[3]) end
  outline(img) outline(img)
  if staff_x then -- the Y is a forked staff with the soul orb in its crook
    local s = layer("staff")
    line(s, staff_x - 10, 22, staff_x - 2, 44, WOOD[5], 4) line(s, staff_x + 10, 22, staff_x + 1, 44, WOOD[3], 4)
    line(s, staff_x - 13, 16, staff_x - 10, 22, WOOD[5], 3) line(s, staff_x + 14, 15, staff_x + 11, 22, WOOD[3], 3)
    rect(s, staff_x - 2, 42, 6, 34, WOOD[3]) rect(s, staff_x - 2, 42, 2, 34, WOOD[5]) rect(s, staff_x + 3, 42, 1, 34, WOOD[2])
    rect(s, staff_x - 1, 76, 4, 3, WOOD[3]) rect(s, staff_x, 79, 2, 3, WOOD[2])
    rect(s, staff_x - 3, 47, 8, 3, IRON[3]) rect(s, staff_x - 3, 47, 8, 1, IRON[5])
    rect(s, staff_x - 3, 68, 8, 3, IRON[3]) rect(s, staff_x - 3, 68, 8, 1, IRON[5])
    put(s, staff_x, 56, GREEN[4]) put(s, staff_x, 59, GREEN[4]) line(s, staff_x, 61, staff_x, 64, GREEN[3])
    outline(s) outline(s)
    halo(layer("glow"), staff_x + 1, 24, 19, GREEN[4], ({ 1, 0.8, 0.65, 0.85 })[f])
    local o = layer("orb")
    ball(o, staff_x + 1, 24, 7, GREEN)
    local a = f * math.pi / 2
    put(o, staff_x + 1 + math.cos(a) * 4, 24 + math.sin(a) * 4, GREEN[5]) put(o, staff_x + 1 - math.cos(a) * 4, 24 - math.sin(a) * 4, GREEN[2])
    outline(o)
  end
end)

--------------------------------------------------------- menu: background
-- 640x360, layered so the game can drift the layers against each other.

local BAYER = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } }
local function dither(x, y) return (BAYER[y % 4 + 1][x % 4 + 1] + 0.5) / 16 end
local BW, BH = 640, 360

asset("menu_bg_sky", BW, BH, 1, function(layer)
  local img = layer("sky")
  local band = ramp("08070f", "0c0a16", "11101f", "151828", "192430", "1d3236")
  for y = 0, BH - 1 do
    local v = math.min(y / 235, 1) * (#band - 1)
    local i = math.floor(v)
    for x = 0, BW - 1 do put(img, x, y, band[math.min(i + ((v - i) > dither(x, y) and 2 or 1), #band)]) end
  end
  seed(99)
  for _ = 1, 150 do local x, y, t = rnd(BW), rnd(190), rnd(5) put(img, x, y, t == 0 and PALE[4] or t < 3 and PALE[3] or PALE[2]) end
  local mx, my, r = 468, 104, 46
  local g = layer("moon glow")
  for y = my - 110, my + 110 do for x = mx - 110, mx + 110 do
    local d = math.sqrt((x - mx) ^ 2 + (y - my) ^ 2)
    local a = (1 - (d - r) / 64) * 0.55
    if d > r and a > dither(x, y) * 0.9 then put(g, x, y, { 120, 160, 150, 34 }) end
  end end
  local m = layer("moon")
  for y = my - r, my + r do for x = mx - r, mx + r do
    local dx, dy = (x - mx) / r, (y - my) / r
    if dx * dx + dy * dy <= 1 then
      local l = 1.05 - math.sqrt((dx + 0.35) ^ 2 + (dy + 0.35) ^ 2) * 0.55
      for _, c in ipairs({ { -0.3, -0.2, 0.22 }, { 0.25, 0.3, 0.28 }, { 0.35, -0.35, 0.14 }, { -0.35, 0.45, 0.16 }, { 0.02, 0.02, 0.1 } }) do
        if (dx - c[1]) ^ 2 + (dy - c[2]) ^ 2 < c[3] ^ 2 then l = l - 0.2 end
      end
      local k = l * 4 + dither(x, y) - 0.5
      put(m, x, y, ({ hex("5a6a68"), hex("8a9c90"), hex("b9c6ae"), hex("dde3c6") })[math.max(1, math.min(4, math.floor(k + 0.5)))])
    end
  end end
  local c = layer("clouds")
  for _, b in ipairs({ { 400, 122, 120 }, { 470, 130, 90 }, { 420, 86, 60 }, { 90, 70, 140 }, { 200, 78, 90 } }) do
    for i = 0, b[3] do
      local h = math.floor(3 * math.sin(i / b[3] * math.pi) + dither(i, 1) * 1.4)
      rect(c, b[1] + i, b[2] - math.floor(h / 2), 1, h, hex("141a28"))
    end
  end
end)

local function branch(img, x, y, ang, len, thick, depth, c, rim)
  local x1, y1 = x + math.cos(ang) * len, y + math.sin(ang) * len
  local n = math.ceil(len)
  for i = 0, n do
    local t = thick * (1 - 0.35 * i / n)
    local px, py = x + (x1 - x) * i / n, y + (y1 - y) * i / n
    rect(img, math.floor(px - t / 2), math.floor(py), math.max(math.floor(t + 0.5), 1), 1, c)
    if rim and t >= 2 then put(img, math.floor(px - t / 2) + math.max(math.floor(t + 0.5), 1) - 1, math.floor(py), rim) end
  end
  if depth == 0 then return end
  local kids = 2 + (rnd(3) == 0 and 1 or 0)
  for k = 1, kids do
    local side = (k - (kids + 1) / 2) * 0.85
    branch(img, x1, y1, ang + side + (rnd(50) - 25) / 100, len * (0.6 + rnd(22) / 100), thick * 0.62, depth - 1, c, rim)
  end
end
local function fir(img, x, base, h, c, rim)
  for j = 0, h do
    local tier = (j % 9) / 9
    local w = math.floor((j / h) * h * 0.2 + tier * 5)
    rect(img, x - w, base - h + j, 2 * w + 1, 1, c)
    if rim and j % 9 > 5 then put(img, x + w, base - h + j, rim) end
  end
end
local function hill(img, f, c, rim)
  for x = 0, BW - 1 do local y = math.floor(f(x)) rect(img, x, y, 1, BH - y, c) if rim then put(img, x, y, rim) end end
end
local function knoll(x) return 262 - 34 * math.exp(-((x - 470) / 78) ^ 2) + 5 * math.sin(x / 37) + 2 * math.sin(x / 11) end

asset("menu_bg_far", BW, BH, 1, function(layer)
  local img = layer("ridge")
  local back, front = hex("16232b"), hex("111a21")
  seed(17)
  hill(img, function(x) return 236 + 8 * math.sin(x / 70) end, back)
  for i = 0, 45 do fir(img, i * 14 + rnd(10), 246 + rnd(6), 40 + rnd(34), back) end
  hill(img, function(x) return 258 + 6 * math.sin(x / 50 + 2) end, front)
  for i = 0, 28 do fir(img, i * 23 + rnd(14), 266 + rnd(8), 50 + rnd(44), front, hex("1b2b31")) end
end)

asset("menu_bg_mid", BW, BH, 1, function(layer)
  local img = layer("hill")
  local c, rim = hex("0d1014"), hex("22363a")
  hill(img, knoll, c, rim)
  seed(41)
  for _, t in ipairs({ { 262, 44 }, { 330, 32 }, { 572, 46 }, { 616, 36 } }) do
    branch(img, t[1], knoll(t[1]) + 4, -math.pi / 2 + (rnd(20) - 10) / 100, t[2], t[2] / 5, 5, c, rim)
  end
  local s = layer("stones") -- a small stone circle on the knoll
  for _, p in ipairs({ { 398, 20, 9 }, { 420, 27, 10 }, { 520, 25, 10 }, { 544, 18, 9 } }) do
    local y = math.floor(knoll(p[1])) + 3
    rect(s, p[1], y - p[2], p[3], p[2], hex("171a1f")) rect(s, p[1] + 1, y - p[2] - 1, p[3] - 3, 1, hex("2b3f42"))
    rect(s, p[1] + p[3] - 1, y - p[2], 1, p[2], hex("2b3f42"))
    local gx, gy = p[1] + 3, y - p[2] + 5
    line(s, gx, gy, gx, gy + 6, GREEN[3]) put(s, gx + 1, gy + 1, GREEN[4]) put(s, gx + 2, gy + 2, GREEN[3]) put(s, gx + 1, gy + 4, GREEN[3])
  end
  for x = 0, BW - 1, 3 do if rnd(3) > 0 then local y = knoll(x) line(img, x, y, x + rnd(3) - 1, y - 2 - rnd(4), c) end end
end)

-- the mage on the knoll, feet at (24, 63); place the feet at (474, 229)
asset("menu_mage", 56, 66, 4, function(layer, f)
  local img = layer("mage")
  local sway = ({ 0, 1, 1, 0 })[f]
  local c = { hex("08070b"), hex("0f0c14"), hex("191322"), hex("2c2140"), hex("3f5a58") }
  poly(img, { { 20, 25 }, { 28, 25 }, { 33, 63 }, { 12 - sway * 2, 63 } }, c, 3, 1)
  poly(img, { { 12 - sway * 2, 58 }, { 15, 46 }, { 18, 63 }, { 9 - sway * 2, 63 } }, c, 2, 2)
  poly(img, { { 27, 27 }, { 38, 35 }, { 38, 39 }, { 27, 35 } }, c, 3, 2) -- arm to the staff
  poly(img, { { 13, 1 }, { 16, 3 }, { 29, 18 }, { 18, 18 } }, c, 3, 2)
  line(img, 11, 18, 35, 18, c[3]) line(img, 13, 19, 33, 19, c[1]) line(img, 12, 17, 34, 17, c[4])
  rect(img, 21, 20, 6, 5, c[1]) put(img, 25, 21, GREEN[4]) put(img, 23, 21, GREEN[4])
  line(img, 28, 26, 33, 62, c[5]) line(img, 17, 3, 29, 17, c[5])
  line(img, 39, 17, 39, 63, hex("1c1512"), 2) line(img, 40, 17, 40, 63, hex("3a4a40"))
  line(img, 36, 15, 38, 18, hex("1c1512"), 2) line(img, 43, 14, 41, 18, hex("1c1512"), 2)
  halo(layer("glow"), 40, 12, 14, GREEN[4], ({ 1, 0.8, 0.65, 0.85 })[f])
  ball(layer("orb"), 40, 12, 3.4, { GREEN[3], GREEN[4], GREEN[4], GREEN[5], GREEN[5] })
end)

asset("menu_bg_near", BW, BH, 1, function(layer)
  local img = layer("trees")
  local c, rim = hex("050407"), hex("131c1e")
  seed(8)
  branch(img, 6, 366, -math.pi / 2 + 0.05, 170, 46, 5, c, rim)
  seed(23)
  branch(img, 634, 366, -math.pi / 2 - 0.06, 160, 50, 5, c, rim)
  for y = 220, 345 do
    local w = math.floor(((y - 220) / 125) ^ 3 * 46)
    rect(img, 0, y, 28 + w, 1, c) put(img, 28 + w, y, rim) rect(img, BW - 32 - w, y, 32 + w, 1, c)
  end
  hill(img, function(x) return 338 - 26 * (math.abs(x - 320) / 320) ^ 2 + 3 * math.sin(x / 23) end, c, rim)
  for x = 0, BW - 1, 2 do
    local y = 338 - 26 * (math.abs(x - 320) / 320) ^ 2 + 3 * math.sin(x / 23)
    line(img, x, y, x + rnd(7) - 3, y - 2 - rnd(9), c)
  end
  local s = layer("mushrooms")
  local g = layer("glow")
  for _, m in ipairs({ { 66, 318, 4 }, { 78, 323, 3 }, { 566, 320, 4 }, { 579, 316, 5 }, { 590, 322, 3 }, { 352, 337, 3 } }) do
    rect(s, m[1], m[2], 2, 7, hex("2c4a3c"))
    for i = 0, m[3] do rect(s, m[1] - i, m[2] - m[3] + i, 2 * i + 2, 1, i < m[3] and GREEN[3] or GREEN[2]) end
    put(s, m[1], m[2] - m[3] + 2, GREEN[5]) put(s, m[1] + 2, m[2] - 1, GREEN[4])
    halo(g, m[1] + 1, m[2], 12, GREEN[4], 0.7)
  end
end)

-- repeats sideways; scroll it slowly, twice at different speeds and heights
asset("menu_bg_mist", BW, 72, 1, function(layer)
  local img = layer("mist")
  local w = 2 * math.pi / BW
  for y = 0, 71 do for x = 0, BW - 1 do
    local n = math.sin(x * w * 3 + y * 0.07) + 0.6 * math.sin(x * w * 7 - y * 0.12 + 1) + 0.35 * math.sin(x * w * 13 + y * 0.2 + 2)
    local d = (n / 1.95 * 0.5 + 0.5) * math.sin(y / 71 * math.pi)
    if d > 0.3 + dither(x, y) * 0.14 then put(img, x, y, { 96, 134, 126, 30 }) end
    if d > 0.55 + dither(x, y) * 0.14 then put(img, x, y, { 110, 150, 138, 52 }) end
  end end
end)

local THORN = hex("140a0e")
local function overlay(name, rgb, reach, thorns)
  asset(name, BW, BH, 1, function(layer)
    local img = layer("shade")
    for y = 0, BH - 1 do for x = 0, BW - 1 do
      local dx, dy = (x - 319.5) / 320, (y - 179.5) / 180
      local v = (dx * dx * 0.75 + dy * dy * 0.75) / reach
      local step = math.max(0, math.min(5, math.floor(v * 5 + dither(x, y))))
      put(img, x, y, { rgb[1], rgb[2], rgb[3], 96 + step * 28 })
    end end
    if not thorns then return end
    local t = layer("thorns")
    seed(61)
    for _, v in ipairs({ { 0, 60, 0.5 }, { 0, 300, -0.4 }, { 639, 50, math.pi - 0.5 }, { 639, 310, math.pi + 0.4 },
                         { 90, 0, 1.0 }, { 540, 0, math.pi - 1.0 }, { 110, 359, -0.9 }, { 520, 359, math.pi + 0.9 } }) do
      local x, y, a = v[1], v[2], v[3]
      for i = 1, 130 do
        a = a + (rnd(21) - 10) / 75
        x, y = x + math.cos(a), y + math.sin(a)
        ball(t, x, y, 2.6 * (1 - i / 140) + 0.4, { THORN, THORN, hex("24121a"), hex("351a24") })
        if i % 11 == 0 then
          local s = (i % 22 == 0) and 1 or -1
          line(t, x, y, x + math.cos(a + s * 1.2) * 6, y + math.sin(a + s * 1.2) * 6, hex("351a24"))
        end
      end
    end
  end)
end
overlay("overlay_pause", { 8, 6, 12 }, 1.1, false)
overlay("overlay_death", { 26, 4, 8 }, 1.0, true)

------------------------------------------------------- menu: hanging sign

asset("menu_beam", 160, 30, 1, function(layer)
  local img = layer("beam")
  seed(13)
  plank(img, 4, 16, 152, 11, 2)
  for y = 16, 26 do clear(img, 4, y, rnd(3), 1) local n = rnd(3) clear(img, 156 - n, y, n, 1) end
  outline(img)
  local iron = layer("iron")
  for _, x in ipairs({ 22, 132 }) do
    rect(iron, x, 15, 6, 13, IRON[3]) rect(iron, x, 15, 1, 13, IRON[5]) rect(iron, x + 5, 15, 1, 13, IRON[1]) rivet(iron, x + 2, 20)
  end
  outline(iron)
  local r = layer("raven")
  rows(r, 96, 2, { K = hex("2a2438"), H = hex("54497a"), P = hex("7a6ca6"), G = GREEN[4], B = IRON[5] }, {
    "......HHHK......", ".....HKKKKK.....", ".....HKGKKBBB...", "......KKKKB.....", "....HHKKKK......", "..HHPHKKKKK.....",
    ".HPHHKKKKKK.....", "HPHHKKKKKK......", "HHKKKKKKK.......", "KKK..KKK........", "KK...B.B........", "K....B.B........", "....BB.BB.......",
  })
end)
-- link from one button down to the next; repeats every 8 px
asset("menu_chain", 7, 8, 1, function(layer)
  local img = layer("chain")
  frame(img, 1, 0, 5, 5, IRON[4]) put(img, 1, 0, INK) put(img, 5, 0, INK) rect(img, 1, 1, 1, 3, IRON[5]) rect(img, 2, 1, 3, 3, INK)
  rect(img, 3, 4, 1, 4, IRON[5]) rect(img, 2, 5, 1, 3, INK) rect(img, 4, 5, 1, 3, IRON[2])
  rect(img, 0, 1, 1, 3, INK) rect(img, 6, 1, 1, 3, INK)
end)
asset("menu_marker", 16, 16, 4, function(layer, f)
  halo(layer("glow"), 8, 9, 7, GREEN[4], (f % 2 == 0) and 1 or 0.8)
  rows(layer("wisp"), 5, 3, FLAME_KEY, FLAMES[f])
end)

-------------------------------------------------------- menu: form pieces

asset("title_plate", 64, 30, 1, function(layer)
  local img = layer("plate")
  for y = 3, 26 do
    local tone = y == 3 and 5 or y == 4 and 4 or y > 24 and 1 or y > 22 and 2 or (y % 7 == 2 and 2 or y % 5 == 0 and 4 or 3)
    rect(img, 4, y, 56, 1, WOOD[tone])
  end
  rect(img, 4, 2, 56, 1, INK) rect(img, 4, 27, 56, 1, INK)
  for s = 0, 1 do
    local function at(x, y, c) put(img, s == 0 and x or 63 - x, y, c) end
    for y = 0, 29 do for x = 0, 13 do
      local cut = math.max(math.abs(y - 14.5) - 11, 0)
      if x >= cut then
        local edge = x - 1 < cut or y == 0 or y == 29 or x == 13
        at(x, y, edge and INK or y < 4 and IRON[5] or y < 15 and IRON[3] or IRON[2])
      end
    end end
    for d = -4, 4 do for e = -4, 4 do
      local m = math.abs(d) + math.abs(e)
      if m <= 4 then at(7 + d, 14 + e, m == 4 and INK or m == 0 and GREEN[5] or m < 3 and GREEN[4] or GREEN[3]) end
    end end
  end
end, 14)
local function field(name, focus)
  asset(name, 32, 20, 1, function(layer)
    local img = layer("field")
    frame(img, 0, 0, 32, 20, INK) frame(img, 1, 1, 30, 18, focus and GREEN[4] or IRON[4]) frame(img, 2, 2, 28, 16, focus and GREEN[2] or IRON[2])
    rect(img, 3, 3, 26, 14, VOID) rect(img, 3, 3, 26, 2, INK)
    for _, p in ipairs({ { 1, 1 }, { 30, 1 }, { 1, 18 }, { 30, 18 } }) do put(img, p[1], p[2], focus and GREEN[5] or IRON[5]) end
  end, 6)
end
field("field_normal", false) field("field_focus", true)

local function list_row(name, fill, edge, gem)
  asset(name, 32, 22, 1, function(layer)
    local img = layer("row")
    frame(img, 0, 0, 32, 22, INK) rect(img, 1, 1, 30, 20, fill) frame(img, 1, 1, 30, 20, edge)
    for y = 7, 14 do put(img, 3, y, gem) end
  end, 5)
end
list_row("list_row", hex("1a141c"), hex("2c2430"), IRON[3])
list_row("list_row_hover", hex("281c34"), PURPLE[4], GREEN[3])
list_row("list_row_selected", GREEN[1], GREEN[3], GREEN[4])

asset("scroll_track", 10, 24, 1, function(layer)
  local img = layer("track")
  rect(img, 2, 0, 6, 24, INK) rect(img, 3, 1, 4, 22, VOID) rect(img, 3, 1, 1, 22, IRON[2])
end, 3)
asset("scroll_thumb", 10, 16, 1, function(layer)
  local img = layer("thumb")
  rect(img, 1, 0, 8, 16, INK) rect(img, 2, 1, 6, 14, BONE[3]) rect(img, 2, 1, 1, 14, BONE[4]) rect(img, 7, 1, 1, 14, BONE[2])
  rect(img, 0, 1, 10, 3, BONE[3]) rect(img, 0, 12, 10, 3, BONE[2]) rect(img, 0, 1, 10, 1, BONE[4])
  outline(img)
end, 5)

-- a rune stone sliding in a stone groove
local function toggle(name, on, hover)
  asset(name, 34, 18, 1, function(layer)
    local img = layer("groove")
    rect(img, 1, 3, 32, 12, INK) rect(img, 2, 2, 30, 14, INK)
    rect(img, 2, 4, 30, 10, on and GREEN[2] or VOID) rect(img, 2, 4, 30, 2, on and GREEN[1] or INK)
    frame(img, 1, 2, 32, 14, hover and GREEN[4] or IRON[3])
    if on then for x = 5, 14, 3 do put(img, x, 9, GREEN[4]) put(img, x + 1, 10, GREEN[3]) end end
    local s = layer("stone")
    local x = on and 18 or 2
    rect(s, x, 2, 14, 14, STONE[3]) rect(s, x, 2, 14, 1, STONE[5]) rect(s, x, 2, 1, 14, STONE[5])
    rect(s, x + 13, 3, 1, 13, STONE[1]) rect(s, x, 15, 14, 1, STONE[1]) rect(s, x + 1, 3, 12, 1, STONE[4])
    for _, p in ipairs({ { 0, 0 }, { 13, 0 }, { 0, 13 }, { 13, 13 } }) do put(s, x + p[1], 2 + p[2], INK) end
    local c = on and GREEN[4] or STONE[1]
    line(s, x + 7, 5, x + 4, 8, c) line(s, x + 4, 8, x + 7, 12, c) line(s, x + 7, 5, x + 10, 8, c) line(s, x + 10, 8, x + 7, 12, c)
    put(s, x + 7, 8, on and GREEN[5] or STONE[2])
    outline(s)
  end)
end
toggle("toggle_off", false, false) toggle("toggle_off_hover", false, true)
toggle("toggle_on", true, false) toggle("toggle_on_hover", true, true)

asset("slider_track", 24, 10, 1, function(layer)
  local img = layer("track")
  rect(img, 0, 1, 24, 8, INK) frame(img, 1, 2, 22, 6, IRON[3]) rect(img, 2, 3, 20, 4, VOID)
  for _, x in ipairs({ 0, 21 }) do rect(img, x, 0, 3, 10, IRON[2]) rect(img, x, 0, 3, 1, IRON[4]) rect(img, x, 9, 3, 1, IRON[1]) end
end, 4)
asset("slider_fill", 8, 4, 1, function(layer)
  local img = layer("fill")
  rect(img, 0, 0, 8, 1, GREEN[4]) rect(img, 0, 1, 8, 2, GREEN[3]) rect(img, 0, 3, 8, 1, GREEN[2])
end)
for _, h in ipairs({ false, true }) do
  asset(h and "slider_knob_hover" or "slider_knob", 14, 18, 1, function(layer)
    local img = layer("knob") -- a small skull on the rod
    rows(img, 1, 2, { H = BONE[5], L = BONE[4], B = BONE[3], D = BONE[2], K = INK, G = GREEN[h and 5 or 3] }, {
      "...HHHHHH...", "..HLLLLLBB..", ".HLLLLLLLBB.", ".HLLLLLLLBB.", ".LKKLLKKLBD.", ".LKGLLKGLBD.", ".LKKLLKKBBD.",
      ".BLLKKLLBDD.", "..BLLLLBDD..", "...LKLKLD...", "...BKBKBD...",
    })
    outline(img, h and GREEN[4] or INK)
  end)
end

local function tab(name, active)
  asset(name, 40, 22, 1, function(layer)
    local img = layer("tab")
    local tone = active and { 6, 5, 4, 4, 3, 4, 4, 3, 4 } or { 3, 2, 2, 2, 1, 2, 2, 1, 2 }
    local top = active and 1 or 4
    for y = top, 21 do rect(img, 1, y, 38, 1, WOOD[tone[math.min(y - top + 1, 3 + (y * 5) % 7)]]) end
    rect(img, 0, top - 1, 40, 1, INK) rect(img, 0, top, 1, 22 - top, INK) rect(img, 39, top, 1, 22 - top, INK)
    rect(img, 1, top, 1, 22 - top, IRON[active and 5 or 3]) rect(img, 38, top, 1, 22 - top, IRON[2])
    if active then rect(img, 2, 19, 36, 1, GREEN[2]) rect(img, 2, 20, 36, 2, GREEN[4]) else rect(img, 0, 21, 40, 1, INK) end
  end, 6)
end
tab("tab_normal", false) tab("tab_active", true)

for _, side in ipairs({ "left", "right" }) do for _, h in ipairs({ false, true }) do
  asset("arrow_" .. side .. (h and "_hover" or ""), 14, 16, 1, function(layer)
    local img = layer("arrow")
    for i = 0, 8 do
      local x = side == "left" and 2 + i or 11 - i
      local half = math.floor(i * 0.7)
      rect(img, x, 8 - half, 1, 2 * half + 1, h and GREEN[4] or BONE[3])
      put(img, x, 8 - half, h and GREEN[5] or BONE[4]) put(img, x, 8 + half, h and GREEN[3] or BONE[2])
    end
    outline(img)
  end)
end end

asset("keycap", 20, 20, 1, function(layer)
  local img = layer("key")
  rect(img, 1, 0, 18, 20, INK) rect(img, 0, 1, 20, 18, INK)
  rect(img, 1, 1, 18, 18, BONE[1]) rect(img, 2, 1, 16, 14, BONE[2]) rect(img, 2, 1, 16, 1, BONE[4]) rect(img, 2, 2, 1, 12, BONE[3])
  rect(img, 3, 3, 14, 11, hex("5f5341"))
end, 6)
for _, m in ipairs({ "move", "left", "right" }) do
  asset("mouse_" .. m, 18, 20, 1, function(layer)
    local img = layer("mouse")
    ball(img, 8.5, 7, 6, { BONE[2], BONE[2], BONE[3], BONE[3], BONE[4] }) rect(img, 3, 7, 12, 6, BONE[3]) rect(img, 13, 7, 2, 6, BONE[2]) rect(img, 3, 7, 1, 6, BONE[4])
    ball(img, 8.5, 12, 6, { BONE[2], BONE[2], BONE[3], BONE[3], BONE[3] })
    line(img, 3, 9, 14, 9, BONE[1]) line(img, 8, 1, 8, 9, BONE[1]) rect(img, 8, 4, 2, 3, INK)
    if m == "left" then for y = 1, 8 do for x = 3, 7 do if solid(img, x, y) then put(img, x, y, GREEN[y < 4 and 4 or 3]) end end end end
    if m == "right" then for y = 1, 8 do for x = 10, 14 do if solid(img, x, y) then put(img, x, y, GREEN[y < 4 and 4 or 3]) end end end end
    outline(img)
    if m == "move" then
      for _, p in ipairs({ { 0, 10, 1 }, { 17, 10, -1 } }) do put(img, p[1], p[2], GREEN[4]) put(img, p[1] + p[3], p[2] - 1, GREEN[4]) put(img, p[1] + p[3], p[2] + 1, GREEN[4]) end
    end
  end)
end

------------------------------------------------------------- menu: icons

local function icon(name, draw)
  asset("menu_icon_" .. name, 18, 18, 1, function(layer) local img = layer("icon") draw(img) outline(img) end)
end
local function ring(img, cx, cy, r, c, from, to)
  for a = from or 0, to or 359, 4 do local t = math.rad(a) put(img, cx + math.cos(t) * r, cy + math.sin(t) * r, c) end
end
icon("continue", function(i) for k = 0, 9 do local h = 5 - math.floor(k / 2) rect(i, 5 + k, 9 - h, 1, 2 * h, GREEN[k < 3 and 4 or 3]) end line(i, 5, 4, 13, 8, GREEN[5]) end)
icon("new_run", function(i) -- a sprig with a spark
  line(i, 8, 16, 8, 7, WOOD[5]) line(i, 9, 16, 9, 9, WOOD[3])
  ball(i, 5, 9, 2.4, GREEN) ball(i, 13, 7, 2.6, GREEN) line(i, 8, 12, 6, 10, WOOD[5]) line(i, 9, 10, 12, 8, WOOD[4])
  rect(i, 8, 1, 2, 5, GREEN[5]) rect(i, 6, 3, 6, 1, GREEN[5])
end)
icon("seed", function(i) -- acorn
  ball(i, 8.5, 11, 4.6, AMBER) rect(i, 8, 15, 2, 2, AMBER[2])
  for y = 4, 8 do rect(i, 3 + (y == 4 and 2 or 0), y, 12 - (y == 4 and 4 or 0), 1, WOOD[y == 4 and 6 or y == 8 and 2 or 4]) end
  for x = 4, 13, 3 do put(i, x, 6, WOOD[2]) end line(i, 9, 3, 11, 1, WOOD[5])
end)
local function hourglass(i, sand)
  rect(i, 3, 1, 12, 2, WOOD[5]) rect(i, 3, 15, 12, 2, WOOD[3])
  for y = 3, 14 do
    local w = math.floor(math.abs(y - 8.5) * 0.8 + 1)
    rect(i, 9 - w, y, 2 * w, 1, PALE[1])
    if (y > 5 and y < 9) or y > 11 then rect(i, 9 - math.max(w - 1, 1), y, 2 * math.max(w - 1, 1), 1, sand) end
    put(i, 9 - w, y, PALE[3]) put(i, 8 + w, y, PALE[2])
  end
end
icon("time", function(i) hourglass(i, AMBER[4]) end)
icon("replays", function(i) -- scrying mirror
  ring(i, 8, 7, 6, AMBER[3]) ring(i, 8, 7, 5.4, AMBER[2]) ball(i, 8, 7, 4.8, { PURPLE[2], PURPLE[3], PURPLE[4], GREEN[3], GREEN[5] })
  rect(i, 7, 5, 1, 5, GREEN[5]) rect(i, 8, 6, 1, 3, GREEN[5]) put(i, 9, 7, GREEN[5])
  line(i, 12, 12, 15, 15, WOOD[4], 2)
end)
icon("options", function(i)
  for a = 0, 315, 45 do local t = math.rad(a) rect(i, math.floor(8 + math.cos(t) * 6), math.floor(8 + math.sin(t) * 6), 3, 3, IRON[4]) end
  ball(i, 9, 9, 5.5, { IRON[2], IRON[3], IRON[4], IRON[4], IRON[5] }) ball(i, 9, 9, 2, { INK })
  put(i, 9, 9, GREEN[4])
end)
icon("quit", function(i) -- door left ajar
  rect(i, 3, 2, 11, 14, STONE[4]) rect(i, 5, 4, 7, 12, INK) rect(i, 5, 4, 4, 12, WOOD[4]) rect(i, 5, 4, 1, 12, WOOD[6]) rect(i, 8, 5, 1, 11, WOOD[2])
  put(i, 7, 10, AMBER[4]) rect(i, 10, 8, 1, 6, GREEN[2]) rect(i, 3, 16, 11, 1, STONE[2]) rect(i, 3, 2, 11, 1, STONE[5])
end)
icon("restart", function(i)
  ring(i, 8, 10, 6, GREEN[4], 0, 270) ring(i, 8, 10, 5, GREEN[3], 0, 270)
  for k = 0, 4 do rect(i, 9 + k, 1 + k, 1, 9 - 2 * k, k < 2 and GREEN[5] or GREEN[4]) end
end)
icon("save", function(i) -- scroll
  rect(i, 4, 3, 10, 12, BONE[4]) rect(i, 2, 2, 12, 2, BONE[5]) rect(i, 4, 14, 12, 2, BONE[3]) rect(i, 13, 4, 1, 10, BONE[3])
  for y = 6, 11, 2 do rect(i, 6, y, y == 10 and 4 or 6, 1, BONE[1]) end ball(i, 12, 13, 1.6, BLOOD)
end)
icon("main_menu", function(i) -- tower
  rect(i, 5, 7, 8, 10, STONE[4]) rect(i, 5, 7, 2, 10, STONE[5]) rect(i, 11, 7, 2, 10, STONE[2])
  poly(i, { { 8, 0 }, { 10, 0 }, { 15, 7 }, { 3, 7 } }, PURPLE, 2, 4) rect(i, 8, 13, 2, 4, INK) rect(i, 8, 9, 2, 2, GREEN[4])
end)
icon("graphics", function(i) -- eye
  for x = 1, 16 do local h = math.floor(5 * math.sin((x - 0.5) / 16 * math.pi) + 0.5) rect(i, x, 9 - h, 1, 2 * h, BONE[4]) put(i, x, 9 - h, BONE[2]) end
  ball(i, 8.5, 8.5, 3.6, GREEN) rect(i, 8, 7, 2, 4, INK) put(i, 7, 6, GREEN[5])
end)
icon("audio", function(i) -- chapel bell
  for y = 2, 12 do
    local w = y < 4 and 2 or y < 10 and 4 or y == 10 and 5 or 6
    rect(i, 9 - w, y, 2 * w, 1, AMBER[3]) rect(i, 9 - w, y, 2, 1, AMBER[4]) rect(i, 7 + w, y, 2, 1, AMBER[2])
  end
  rect(i, 3, 12, 12, 1, AMBER[2]) rect(i, 5, 9, 8, 1, AMBER[2]) rect(i, 8, 13, 2, 2, IRON[5]) rect(i, 8, 0, 2, 2, IRON[4])
  put(i, 1, 6, GREEN[4]) put(i, 1, 7, GREEN[4]) put(i, 1, 8, GREEN[4]) put(i, 16, 6, GREEN[4]) put(i, 16, 7, GREEN[4]) put(i, 16, 8, GREEN[4])
end)
icon("controls", function(i)
  rect(i, 6, 2, 6, 6, BONE[3]) rect(i, 6, 2, 6, 1, BONE[5])
  for k = 0, 2 do rect(i, 1 + k * 6, 10, 4, 6, BONE[k == 1 and 4 or 3]) rect(i, 1 + k * 6, 10, 4, 1, BONE[5]) rect(i, 1 + k * 6, 15, 4, 1, BONE[2]) end
  rect(i, 6, 7, 6, 1, BONE[2]) put(i, 8, 4, GREEN[2]) put(i, 9, 4, GREEN[2])
end)
icon("age", function(i) rect(i, 6, 8, 6, 8, BONE[3]) rect(i, 6, 8, 1, 8, BONE[5]) rect(i, 11, 8, 1, 8, BONE[2]) put(i, 5, 10, BONE[4]) put(i, 5, 11, BONE[3])
  rect(i, 4, 15, 10, 2, IRON[4]) rect(i, 8, 2, 2, 5, GREEN[4]) put(i, 8, 1, GREEN[4]) rect(i, 8, 4, 2, 2, GREEN[5]) put(i, 7, 5, GREEN[3]) put(i, 10, 5, GREEN[3]) end)
icon("damage", function(i) rows(i, 1, 2, SKULL_KEY, SKULL) end)
icon("dps", function(i) poly(i, { { 10, 1 }, { 14, 1 }, { 11, 7 }, { 14, 7 }, { 5, 17 }, { 8, 10 }, { 4, 10 } }, GREEN, 3, 5) end)
icon("gear", function(i) -- chest
  rect(i, 2, 5, 14, 11, WOOD[4]) rect(i, 2, 5, 14, 1, WOOD[6]) rect(i, 2, 9, 14, 1, INK) rect(i, 2, 15, 14, 1, WOOD[2])
  for _, x in ipairs({ 4, 12 }) do rect(i, x, 5, 2, 11, IRON[4]) end rect(i, 8, 8, 2, 4, AMBER[4]) rect(i, 3, 4, 12, 1, WOOD[5])
end)
icon("runes", function(i)
  rect(i, 3, 3, 12, 13, STONE[3]) rect(i, 4, 2, 10, 1, STONE[5]) rect(i, 3, 3, 1, 12, STONE[5]) rect(i, 14, 4, 1, 12, STONE[1]) rect(i, 4, 15, 10, 1, STONE[1])
  line(i, 8, 4, 8, 13, GREEN[4]) line(i, 8, 5, 11, 8, GREEN[4]) line(i, 11, 8, 8, 10, GREEN[4])
end)
icon("dice", function(i)
  rect(i, 3, 3, 12, 12, BONE[4]) rect(i, 3, 3, 12, 1, BONE[5]) rect(i, 14, 3, 1, 12, BONE[2]) rect(i, 3, 14, 12, 1, BONE[2])
  for _, p in ipairs({ { 5, 5 }, { 11, 5 }, { 8, 8 }, { 5, 11 }, { 11, 11 } }) do rect(i, p[1], p[2], 2, 2, INK) end
end)
icon("delete", function(i) line(i, 4, 4, 13, 13, BLOOD[4], 2) line(i, 13, 4, 4, 13, BLOOD[4], 2) line(i, 4, 4, 13, 13, BLOOD[5]) end)

------------------------------------------------------ menu: end of a run

-- Headstone. Blank face for text: 54x34 at (22, 30).
asset("summary_headstone", 100, 100, 4, function(layer, f)
  local img = layer("stone")
  seed(77)
  for y = 8, 91 do for x = 16, 83 do
    local dx = math.abs(x - 49.5)
    local top = y >= 34 or dx * dx + (y - 41) ^ 2 * 1.05 <= 34 ^ 2
    if top and dx <= 33.5 then
      local k = 3
      if dx > 31 then k = x < 50 and 5 or 1 elseif dx > 29 then k = x < 50 and 4 or 2
      elseif rnd(13) == 0 then k = 2 elseif rnd(19) == 0 then k = 4 end
      put(img, x, y, STONE[k])
    end
  end end
  for x = 17, 82 do for y = 7, 40 do if solid(img, x, y) and not solid(img, x, y - 1) then put(img, x, y, STONE[5]) put(img, x, y + 1, STONE[4]) break end end end
  line(img, 70, 12, 64, 22, STONE[1]) line(img, 64, 22, 67, 29, STONE[1]) line(img, 30, 91, 27, 78, STONE[1]) line(img, 27, 78, 31, 72, STONE[1])
  outline(img)
  glyph(img, 45, 14, "moon", STONE[1]) line(img, 30, 66, 69, 66, STONE[1]) line(img, 30, 67, 69, 67, STONE[4])
  for i = 0, 3 do glyph(img, 25 + i * 13, 72, ({ "witch", "raven", "hollow", "wolf" })[i + 1], STONE[2]) end
  local h = layer("hat") -- the mage's hat left on the corner
  poly(h, { { 88, 1 }, { 90, 3 }, { 91, 19 }, { 74, 14 }, { 82, 6 } }, PURPLE, 2, 4)
  line(h, 67, 13, 95, 22, PURPLE[4]) line(h, 67, 14, 95, 23, PURPLE[3], 2) line(h, 75, 13, 91, 18, AMBER[3])
  outline(h)
  local s = layer("staff") -- snapped, its orb gone dark
  line(s, 4, 92, 16, 56, WOOD[4], 2) line(s, 5, 92, 17, 56, WOOD[2]) put(s, 16, 54, WOOD[6]) put(s, 18, 55, WOOD[5])
  line(s, 1, 95, 20, 93, WOOD[3], 2) ball(s, 22, 92, 3, { STONE[1], STONE[2], STONE[2], STONE[3], STONE[5] })
  outline(s)
  local g = layer("ground")
  for x = 2, 97 do
    local y = 91 + math.floor(2 * math.sin(x / 9))
    rect(g, x, y, 1, 100 - y, hex("141a12")) put(g, x, y, hex("2c3a20"))
    if x % 3 == 0 then line(g, x, y, x + rnd(5) - 2, y - 2 - rnd(5), hex(rnd(2) == 0 and "2c3a20" or "3c4e2a")) end
  end
  local c = layer("candle")
  candle(c, 80, 94, 10) outline(c)
  flame(layer, f, 80, 84)
end)

local function seal(name, rmp, ok)
  asset(name, 28, 34, 1, function(layer)
    local img = layer("seal")
    poly(img, { { 7, 18 }, { 13, 18 }, { 11, 33 }, { 8, 29 }, { 4, 32 } }, rmp, 1, 2) poly(img, { { 15, 18 }, { 21, 18 }, { 24, 32 }, { 20, 29 }, { 17, 33 } }, rmp, 1, 2)
    for a = 0, 330, 30 do local t = math.rad(a) ball(img, 13.5 + math.cos(t) * 10, 12.5 + math.sin(t) * 10, 2.4, { rmp[2], rmp[2], rmp[3], rmp[3], rmp[4] }) end
    ball(img, 13.5, 12.5, 10.5, { rmp[2], rmp[2], rmp[3], rmp[3], rmp[4] }) ring(img, 13.5, 12.5, 7.5, rmp[2])
    if ok then line(img, 9, 12, 12, 16, rmp[5], 2) line(img, 12, 16, 18, 8, rmp[5], 2)
    else line(img, 10, 9, 16, 15, rmp[5], 2) line(img, 16, 9, 10, 15, rmp[5], 2) end
    outline(img)
  end)
end
seal("seal_valid", GREEN, true) seal("seal_desync", BLOOD, false)

print(#made .. " assets")
for _, m in ipairs(made) do print(m) end
