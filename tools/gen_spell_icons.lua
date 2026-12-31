-- gen_spell_icons.lua - the icons of the six newer spells, drawn in Aseprite.
--
--   Aseprite --batch --script-param out=F:/Polygame/assets/spells --script tools/gen_spell_icons.lua
--
-- Writes <out>/<name>.png for the game and <out>/src/<name>.aseprite as the
-- editable source. The palette and helpers are copied from gen_ui_assets.lua
-- so the icons sit with the rest of the action bar.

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

local made = {}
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

-------------------------------------------------------------- the six icons
-- Same frame as the other spell icons: a 24x24 plate on PURPLE[1], the
-- motif lit from the top left, INK outline only where a form needs one.

local function ring_px(img, cx, cy, rx, ry, c, step)
  for a = 0, 359, step or 4 do
    local t = math.rad(a)
    put(img, cx + math.cos(t) * rx, cy + math.sin(t) * ry, c)
  end
end

-- Umbral Rift: a tear in the dark with a violet rim, the mage's shadow
-- stepping out of it, an echo of them left behind.
asset("icon_umbral_rift", 24, 24, 1, function(layer)
  local img = layer("icon")
  rect(img, 0, 0, 24, 24, PURPLE[1])
  -- the tear: a tall lens, black inside, violet edges
  for y = 2, 21 do
    local k = math.sin(math.pi * (y - 1.5) / 20.5)
    local hw = 4.2 * k
    for x = math.floor(14 - hw), math.ceil(14 + hw) do
      local d = math.abs(x - 14) / math.max(hw, 0.5)
      put(img, x, y, d > 0.8 and VIOLET[4] or d > 0.55 and VIOLET[2] or INK)
    end
  end
  line(img, 14, 1, 14, 3, VIOLET[5]) line(img, 14, 20, 14, 22, VIOLET[5])
  put(img, 11, 6, VIOLET[5]) put(img, 17, 15, VIOLET[5])
  -- the echo left behind: a dim hooded shape on the left
  rows(img, 1, 8, { A = PURPLE[3], B = PURPLE[2] }, {
    ".AA..", "AAAA.", "ABBA.", ".AA..", "AAAA.", "AAAAA", "AAAA.", "AAAA.", ".A.A.", ".A.A."
  })
  -- smear of shadow between them
  for i = 0, 4 do put(img, 6 + i, 13 + (i % 2), PURPLE[4]) put(img, 6 + i, 15, PURPLE[3]) end
  -- the mage arriving out of the tear, hood up, eyes lit
  rows(img, 12, 7, { H = PURPLE[4], h = PURPLE[3], E = GREEN[4], R = VIOLET[3] }, {
    ".HHH.", "HhhhH", "hEhEh", ".hhh.", "HHHHH", "HhhhHH", "HhhhH.", "HhhhH.", ".h.h.", "Hh.hH"
  })
  -- sparks spat out of the rim
  for _, p in ipairs({ { 20, 4 }, { 21, 9 }, { 20, 18 }, { 8, 3 } }) do put(img, p[1], p[2], VIOLET[5]) end
end)

-- Rime Nova: a burst of frost around a point, a ring of ice shards on the
-- ground and the cold light in the middle.
asset("icon_rime_nova", 24, 24, 1, function(layer)
  local img = layer("icon")
  rect(img, 0, 0, 24, 24, PURPLE[1])
  halo(img, 12, 13, 11, PALE[4], 1.2)
  ring_px(img, 12, 15, 10, 5, BLUE[3], 3)
  ring_px(img, 12, 15, 7.5, 3.6, PALE[4], 3)
  -- shards thrown up round the ring, tall at the front
  for i = 0, 9 do
    local t = math.rad(i * 36 + 10)
    local x, y = 12 + math.cos(t) * 9, 15 + math.sin(t) * 4.4
    local h = 2 + math.floor((math.sin(t) + 1) * 1.6)
    line(img, x, y, x, y - h, PALE[4])
    put(img, x, y - h, PALE[5])
    put(img, x + 1, y, BLUE[2])
  end
  -- the frost star in the middle
  line(img, 12, 5, 12, 17, PALE[4]) line(img, 6, 11, 18, 11, PALE[4])
  line(img, 8, 7, 16, 15, BLUE[4]) line(img, 16, 7, 8, 15, BLUE[4])
  for _, p in ipairs({ { 12, 5 }, { 12, 17 }, { 6, 11 }, { 18, 11 } }) do put(img, p[1], p[2], PALE[5]) end
  ball(img, 12, 11, 2.4, { BLUE[3], BLUE[4], PALE[4], PALE[5], PALE[5] })
end)

-- Hollow Maw: a pit in the ground with a violet lip, fangs of rock around
-- it, and motes spiralling down into the dark.
asset("icon_hollow_maw", 24, 24, 1, function(layer)
  local img = layer("icon")
  rect(img, 0, 0, 24, 24, PURPLE[1])
  -- the spiral of motes being swallowed
  for i = 0, 60 do
    local t = i * 0.23
    local r = 10.5 - i * 0.15
    local x, y = 12 + math.cos(t) * r, 13 + math.sin(t) * r * 0.55
    put(img, x, y, i % 3 == 0 and VIOLET[5] or VIOLET[3])
  end
  -- the pit: dark ellipse, deeper towards the centre
  for y = 8, 19 do for x = 3, 21 do
    local dx, dy = (x - 12) / 7.8, (y - 13.5) / 4.4
    local d = dx * dx + dy * dy
    if d <= 1 then put(img, x, y, d > 0.75 and VIOLET[2] or d > 0.4 and PURPLE[2] or INK) end
  end end
  ring_px(img, 12, 13.5, 8.2, 4.7, VIOLET[4], 4)
  -- fangs of broken rock on the lip
  for _, f in ipairs({ { 5, 11, 3 }, { 9, 9, 3 }, { 15, 9, 3 }, { 19, 11, 3 }, { 7, 17, -3 }, { 12, 18, -3 }, { 17, 17, -3 } }) do
    local x, y, h = f[1], f[2], f[3]
    local dir = h > 0 and -1 or 1
    for k = 0, math.abs(h) - 1 do
      put(img, x, y + k * dir, STONE[4 - math.min(k, 2)])
      if k == 0 then put(img, x + 1, y, STONE[2]) end
    end
  end
  put(img, 12, 13, VIOLET[5])   -- the last glint before it is gone
end)

-- Soul Siphon: a beam of soul-light from the staff's crystal, through a
-- ghostly face, motes drifting back up the beam.
asset("icon_soul_siphon", 24, 24, 1, function(layer)
  local img = layer("icon")
  rect(img, 0, 0, 24, 24, PURPLE[1])
  -- staff from the bottom left
  line(img, 1, 22, 6, 17, WOOD[4], 2) line(img, 2, 22, 7, 17, WOOD[2])
  ball(img, 7.5, 15.5, 2.6, { GREEN[2], GREEN[3], GREEN[4], GREEN[5], GREEN[5] })
  -- the beam to the top right: wide dim glow, bright core
  for i = 0, 15 do
    local x, y = 9 + i, 14 - i * 0.7
    put(img, x, y - 1, GREEN[2]) put(img, x, y + 1, GREEN[2])
    put(img, x, y, i % 4 == 1 and GREEN[5] or GREEN[4])
  end
  -- the soul being drawn out: a pale wailing face
  rows(img, 14, 2, { W = GREEN[5], w = GREEN[4], K = GREEN[1] }, {
    ".www.", "wWWWw", "WKWKW", "WWWWW", "wWKWw", ".wKw.", "..w..",
  })
  -- motes flowing back
  for _, p in ipairs({ { 12, 10 }, { 15, 10 }, { 11, 14 }, { 19, 9 } }) do put(img, p[1], p[2], GREEN[5]) end
end)

-- Ember Mantle: the mage wreathed in a column of fire, embers lifting.
asset("icon_ember_mantle", 24, 24, 1, function(layer)
  local img = layer("icon")
  rect(img, 0, 0, 24, 24, PURPLE[1])
  halo(img, 12, 14, 11, AMBER[4], 1.1)
  -- flames: tongues rising from a ring at the feet
  for i = 0, 11 do
    local x = 3 + i * 1.6
    local h = 7 + math.floor(math.abs(math.sin(i * 1.9)) * 9)
    for k = 0, h do
      local y = 21 - k
      local c = k < h * 0.35 and AMBER[3] or k < h * 0.75 and AMBER[4] or AMBER[5]
      put(img, x + math.sin(k * 0.7 + i) * 0.8, y, c)
    end
  end
  -- the mage in the middle, dark against the fire
  rows(img, 9, 7, { H = BLOOD[2], h = BLOOD[1], E = AMBER[5] }, {
    "..HH..", ".HhhH.", ".hEhE.", "..hh..", ".HHHH.", "HhhhhH", "HhhhhH", ".hhhh.", ".hhhh.", "hhhhhh", "hh..hh",
  })
  ring_px(img, 12, 21, 9, 2, AMBER[5], 6)
  for _, p in ipairs({ { 4, 3 }, { 19, 2 }, { 7, 1 }, { 21, 6 } }) do put(img, p[1], p[2], AMBER[5]) end
end)

-- Storm Totem: a leaning standing stone with a glowing rune band and a
-- crystal crown, lightning jumping off it.
asset("icon_storm_totem", 24, 24, 1, function(layer)
  local img = layer("icon")
  rect(img, 0, 0, 24, 24, PURPLE[1])
  -- ground
  rect(img, 2, 21, 20, 2, STONE[2]) rect(img, 5, 20, 12, 1, STONE[3])
  -- the stone, lit from the left
  poly(img, { { 7, 21 }, { 8, 8 }, { 10, 6 }, { 13, 6 }, { 15, 8 }, { 15, 21 } }, STONE, 2, 5)
  line(img, 9, 12, 11, 15, STONE[1]) line(img, 13, 17, 14, 19, STONE[1])   -- weathered cracks
  -- rune band
  rect(img, 8, 13, 7, 2, BLUE[4]) put(img, 9, 13, BLUE[5]) put(img, 12, 14, BLUE[5])
  -- crystal crown
  rows(img, 10, 1, { C = PALE[5], c = BLUE[4], d = BLUE[3] }, { "..C..", ".CCc.", "CCccd", ".ccd.", "..d.." })
  -- lightning jumping to the right
  line(img, 15, 3, 18, 6, PALE[5]) line(img, 18, 6, 17, 8, PALE[5]) line(img, 17, 8, 21, 12, PALE[5])
  line(img, 21, 12, 20, 14, BLUE[4]) line(img, 20, 14, 22, 17, BLUE[4])
  line(img, 9, 3, 6, 6, BLUE[4]) line(img, 6, 6, 4, 5, BLUE[4])
end)

print("made:")
for _, m in ipairs(made) do print("  " .. m) end
