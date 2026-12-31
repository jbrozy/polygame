-- gen_spellcircle_assets.lua - draws the spell circle (altar puzzle) art in Aseprite.
--
--   Aseprite --batch --script-param out=F:/Polygame/assets/ui --script tools/gen_spellcircle_assets.lua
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

local function rivet(img, x, y)
  rect(img, x, y, 2, 2, IRON[3]) put(img, x, y, IRON[5]) put(img, x + 1, y + 1, IRON[1])
end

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

---------------------------------------------------------- circle geometry
-- Must match src/ui/altar_ui.c (CIRCLE_* art constants) and the slot order
-- of src/sim/spellcraft.h: 0 core, 1-3 Ring I, 4-6 Ring II, 7-12 Ring III.

local SIZE = 224
local CX, CY = 112, 112
local CORE_R = 22
local BANDS = { { 27, 51 }, { 55, 77 }, { 81, 101 } }   -- inner, outer radius of rings I-III
local RIM0, RIM1 = 104, 111

local BRONZE = ramp("24170c", "4f3417", "84592a", "b48544", "dcc07a")
local SLATE  = ramp("121014", "1b191e", "25222a", "312d36", "403b45")
local PIECE  = ramp("120f0d", "2a2520", "403930", "585043", "766b59", "9b8f76")
local MOSS   = ramp("0f1a0f", "1d2e17", "2f4520")

local function polar(x, y)
  local dx, dy = x + 0.5 - CX, y + 0.5 - CY
  local r = math.sqrt(dx * dx + dy * dy)
  local a = math.deg(math.atan(dx, -dy)) % 360       -- clockwise from up
  return r, a, dx, dy
end
-- signed degrees from a to b, in -180..180
local function adiff(a, b) return (b - a + 540) % 360 - 180 end

local function slot_arc(slot)
  if slot == 0 then return 0, 360, 0, CORE_R end
  if slot <= 3 then local i = slot - 1 return i * 120 - 60, 120, BANDS[1][1], BANDS[1][2] end
  if slot <= 6 then local j = slot - 4 return j * 120, 120, BANDS[2][1], BANDS[2][2] end
  local k = slot - 7 return k * 60, 60, BANDS[3][1], BANDS[3][2]
end

-- where a pixel sits inside a slot's piece: nil outside, else the distances
-- to the inner arc, outer arc, left side and right side (in pixels)
local GAP = 1.3
local function in_piece(slot, x, y)
  local r, a = polar(x, y)
  local start, span, r0, r1 = slot_arc(slot)
  if slot == 0 then
    if r > r1 - 0.5 then return nil end
    return { inner = 99, outer = r1 - r, left = 99, right = 99, r = r, a = a }
  end
  if r < r0 + 0.5 or r > r1 - 0.5 then return nil end
  local off = (a - start) % 360
  if off > span then return nil end
  local dl, dr = math.rad(off) * r, math.rad(span - off) * r
  if dl < GAP or dr < GAP then return nil end
  return { inner = r - r0, outer = r1 - r, left = dl - GAP, right = dr - GAP, r = r, a = a }
end

------------------------------------------------------------------- plate

local function plate_pixel(img, x, y, f)
  local r, a, dx, dy = polar(x, y)
  if r > RIM1 + 0.5 then return end
  local ux, uy = dx / math.max(r, 0.001), dy / math.max(r, 0.001)
  local lit = -(ux + uy) * 0.707                       -- >0 where the surface faces the light
  if r >= RIM0 then                                  -- the bronze rim
    local d = math.min(r - RIM0, RIM1 + 0.5 - r)
    local k = d < 1 and (lit > 0.2 and 3 or 1) or (lit > 0.35 and 5 or lit > -0.3 and 4 or 3)
    if r > RIM1 - 0.5 then k = lit > 0 and 2 or 1 end
    put(img, x, y, BRONZE[k])
    return
  end
  if r >= RIM0 - 1 then put(img, x, y, INK) return end
  -- slate, a little darker toward the core, broken up by grain
  local n = (x * 7 + y * 13 + (x * y) % 11) % 9
  local k = 4
  if r < 60 then k = 3 end
  if n == 0 then k = k - 1 elseif n == 5 then k = math.min(k + 1, 5) end
  put(img, x, y, SLATE[k])
  -- the grooves where pieces lie: sunk, lit on the far side
  for ring, b in ipairs(BANDS) do
    if r >= b[1] - 0.5 and r <= b[2] + 0.5 then
      local edge = math.min(r - (b[1] - 0.5), (b[2] + 0.5) - r)
      local c = VOID
      if edge < 1 then c = (r < (b[1] + b[2]) / 2) == (lit > 0) and INK or SLATE[2] end
      put(img, x, y, c)
      -- faint carved guide runes in the bottom of the groove
      local mid = (b[1] + b[2]) / 2
      if math.abs(r - mid) < 0.6 and math.floor(a * (ring + 1) / 6) % 3 == 0 then put(img, x, y, SLATE[2]) end
    end
  end
  if r <= CORE_R + 1.5 then                          -- the core well
    local edge = CORE_R + 1.5 - r
    put(img, x, y, edge < 1 and (lit < 0 and SLATE[5] or INK) or VOID)
  end
end

-- bronze seams between the segments of each ring
local function seams(img)
  local function seam(deg, r0, r1)
    for r = r0, r1, 0.5 do
      local x = CX + math.sin(math.rad(deg)) * r - 0.5
      local y = CY - math.cos(math.rad(deg)) * r - 0.5
      put(img, x, y, BRONZE[3])
    end
  end
  for i = 0, 2 do seam(i * 120 - 60, BANDS[1][1] - 1, BANDS[1][2] + 1) end
  for j = 0, 2 do seam(j * 120, BANDS[2][1] - 1, BANDS[2][2] + 1) end
  for k = 0, 5 do seam(k * 60, BANDS[3][1] - 1, BANDS[3][2] + 1) end
  -- the core's three ports: bronze notches the first ring must answer
  for i = 0, 2 do
    local deg = i * 120
    for r = CORE_R + 1, CORE_R + 4 do
      for w = -1, 1 do
        local x = CX + math.sin(math.rad(deg)) * r + math.cos(math.rad(deg)) * w - 0.5
        local y = CY - math.cos(math.rad(deg)) * r + math.sin(math.rad(deg)) * w - 0.5
        put(img, x, y, w == 0 and BRONZE[5] or BRONZE[2])
      end
    end
  end
end

local function rivets(img, glow_deg)
  for i = 0, 11 do
    local deg = i * 30 + 15
    local x = math.floor(CX + math.sin(math.rad(deg)) * 107.5)
    local y = math.floor(CY - math.cos(math.rad(deg)) * 107.5)
    rect(img, x - 1, y - 1, 3, 3, BRONZE[2])
    put(img, x - 1, y - 1, BRONZE[5]) put(img, x, y - 1, BRONZE[4]) put(img, x - 1, y, BRONZE[4])
    put(img, x, y, BRONZE[3]) put(img, x + 1, y + 1, INK)
    if glow_deg and math.abs(adiff(deg, glow_deg)) < 16 then
      put(img, x, y, GREEN[5]) put(img, x - 1, y, GREEN[4]) put(img, x + 1, y, GREEN[4])
      put(img, x, y - 1, GREEN[4]) put(img, x, y + 1, GREEN[3])
    end
  end
end

-- carved runes on the rim between the rivets
local RIM_GLYPHS = {
  { "x.x", ".x.", "x.x" }, { "xxx", "x..", "xxx" }, { ".x.", "xxx", ".x." }, { "x..", "xx.", "x.x" },
  { "xx.", "x.x", ".xx" }, { ".x.", "x.x", "x.x" },
}
local function rim_runes(img)
  for i = 0, 11 do
    local deg = i * 30
    local x = math.floor(CX + math.sin(math.rad(deg)) * 107.5) - 1
    local y = math.floor(CY - math.cos(math.rad(deg)) * 107.5) - 1
    rows(img, x, y, { x = BRONZE[1] }, RIM_GLYPHS[i % #RIM_GLYPHS + 1])
  end
end

local function cracks_and_moss(img)
  seed(9)
  for _ = 1, 7 do                                    -- hairline cracks in the slate
    local deg, r = rnd(360), 30 + rnd(70)
    local x, y = CX + math.sin(math.rad(deg)) * r, CY - math.cos(math.rad(deg)) * r
    for _ = 1, 6 + rnd(8) do
      local px, py = math.floor(x), math.floor(y)
      local pr = polar(px, py)
      local inside_groove = false
      for _, b in ipairs(BANDS) do if pr >= b[1] - 1 and pr <= b[2] + 1 then inside_groove = true end end
      if not inside_groove and pr < RIM0 - 1 and pr > CORE_R + 2 then put(img, px, py, SLATE[1]) end
      x, y = x + rnd(3) - 1, y + rnd(3) - 1
    end
  end
  for _ = 1, 22 do                                   -- moss creeping over the lower rim
    local deg = 120 + rnd(120)
    local r = RIM0 - 2 + rnd(9)
    local x = math.floor(CX + math.sin(math.rad(deg)) * r)
    local y = math.floor(CY - math.cos(math.rad(deg)) * r)
    put(img, x, y, MOSS[1 + rnd(3)])
    if rnd(2) == 0 then put(img, x + 1, y, MOSS[2]) end
  end
end

asset("circle_plate", SIZE, SIZE, 8, function(layer, f)
  local base = layer("slate")
  for y = 0, SIZE - 1 do for x = 0, SIZE - 1 do plate_pixel(base, x, y, f) end end
  seams(base)
  rim_runes(base)
  cracks_and_moss(base)
  local glow = layer("glow")
  local glow_deg = (f - 1) * 45
  rivets(glow, glow_deg)
  -- a green glint that runs once around the rim, and the core breathing
  for y = 0, SIZE - 1 do for x = 0, SIZE - 1 do
    local r, a = polar(x, y)
    local d = math.abs(adiff(a, glow_deg))
    if r >= RIM0 + 1 and r <= RIM1 - 1 and d < 10 then
      put(glow, x, y, d < 4 and GREEN[4] or GREEN[3])
    end
    if r <= CORE_R and r > CORE_R - 3 then
      local pulse = (f % 4 == 1) and 46 or (f % 2 == 0 and 28 or 14)
      put(glow, x, y, { GREEN[3][1], GREEN[3][2], GREEN[3][3], pulse })
    end
  end end
end)

------------------------------------------------------------------- pieces

-- one weathered stone fragment per slot, neutral so the game can tint
-- nothing and draw the coloured inlay on top
local function piece_pixel(img, slot, x, y)
  local p = in_piece(slot, x, y)
  if not p then return end
  local _, _, dx, dy = polar(x, y)
  local r = math.max(p.r, 0.001)
  local ux, uy = dx / r, dy / r
  local tx, ty = -uy, ux                              -- clockwise tangent
  local nearest, nx, ny = p.outer, ux, uy
  if p.inner < nearest then nearest, nx, ny = p.inner, -ux, -uy end
  if p.left < nearest then nearest, nx, ny = p.left, -tx, -ty end
  if p.right < nearest then nearest, nx, ny = p.right, tx, ty end
  local lit = -(nx + ny) * 0.707
  local k
  if nearest < 1 then k = lit > 0.3 and 5 or lit < -0.3 and 1 or 3
  elseif nearest < 2 then k = lit > 0.3 and 6 or lit < -0.3 and 2 or 4
  else
    k = 4
    local n = (x * 31 + y * 17 + x * y) % 13
    if n == 0 then k = 3 elseif n == 7 then k = 5 end
  end
  put(img, x, y, PIECE[k])
end

local function piece_cracks(img, slot)
  seed(100 + slot * 7)
  local start, span, r0, r1 = slot_arc(slot)
  for _ = 1, (slot == 0 and 1 or 2) do
    local deg = start + 8 + rnd(math.max(span - 16, 1))
    local r = r0 + 3 + rnd(math.max(r1 - r0 - 6, 1))
    if slot == 0 then r = 4 + rnd(12) end
    local x, y = CX + math.sin(math.rad(deg)) * r, CY - math.cos(math.rad(deg)) * r
    for _ = 1, 4 + rnd(5) do
      local px, py = math.floor(x), math.floor(y)
      local p = in_piece(slot, px, py)
      if p and math.min(p.inner, p.outer, p.left, p.right) > 2 then put(img, px, py, PIECE[2]) end
      x, y = x + rnd(3) - 1, y + rnd(3) - 1
    end
  end
end

-- the channel the power runs in: white, the game tints it per group
local function inlay_pixel(img, slot, x, y)
  local p = in_piece(slot, x, y)
  if not p then return end
  local start, span, r0, r1 = slot_arc(slot)
  local mid = slot == 0 and 13 or (r0 + r1) / 2
  local d = math.abs(p.r - mid)
  local side = math.min(p.left, p.right)
  if slot == 0 then
    if d < 0.7 then put(img, x, y, { 255, 255, 255, 255 })
    elseif d < 1.7 then put(img, x, y, { 255, 255, 255, 90 }) end
    -- three spokes to the ports
    for i = 0, 2 do
      local ad = math.abs(adiff(p.a, i * 120))
      if ad * p.r * math.pi / 180 < 0.7 and p.r > 5 and p.r < CORE_R - 2 then put(img, x, y, { 255, 255, 255, 255 }) end
    end
    if p.r < 3.2 then put(img, x, y, { 255, 255, 255, 200 }) end
    return
  end
  if side < 3 then return end
  if d < 0.7 then put(img, x, y, { 255, 255, 255, 255 })
  elseif d < 1.7 then put(img, x, y, { 255, 255, 255, 80 }) end
  -- runic ticks across the channel, a few per segment
  local off = (p.a - start) % 360
  local step = span / (span >= 120 and 6 or 3)
  local t = (off % step) - step / 2
  if math.abs(math.rad(t) * p.r) < 0.6 and d < 3.5 then put(img, x, y, { 255, 255, 255, 230 }) end
end

for slot = 0, 12 do
  local name = string.format("circle_piece_%02d", slot)
  asset(name, SIZE, SIZE, 1, function(layer)
    local img = layer("stone")
    for y = 0, SIZE - 1 do for x = 0, SIZE - 1 do piece_pixel(img, slot, x, y) end end
    piece_cracks(img, slot)
  end)
  asset(string.format("circle_inlay_%02d", slot), SIZE, SIZE, 1, function(layer)
    local img = layer("inlay")
    for y = 0, SIZE - 1 do for x = 0, SIZE - 1 do inlay_pixel(img, slot, x, y) end end
  end)
end

------------------------------------------------------------- edge glyphs
-- The puzzle tabs: none, thorn, arc, tooth, wave, star. 11x11, light bone
-- on a dark coin so they read on stone and on the empty groove alike.

local EDGE_ART = {
  { "...........", "...........", "...........", "...........", "....DDD....", "....DLD....", "....DDD....", "...........", "...........", "...........", "..........." },
  { "...........", ".....L.....", ".....L.....", "....LLL....", "....LLB....", "...LLLLB...", "...LLLLB...", "..LLLLLLB..", "..LLLLLBB..", ".BBBBBBBBB.", "..........." },
  { "...........", "...........", "....LLL....", "...LLLLB...", "..LLLLLLB..", "..LLLLLLB..", "..LLLLLBB..", "..LLLLLBB..", ".BBBBBBBBB.", "...........", "..........." },
  { "...........", "...........", "..LLLLLLB..", "..LLLLLLB..", "..LLLLLLB..", "..LLLLLLB..", "..LLLLLBB..", "..LBBBBBB..", ".BBBBBBBBB.", "...........", "..........." },
  { "...........", "...........", "..L........", ".LLL.....L.", "LL.LL...LL.", "L...LL.LL..", ".....LLL...", "......L....", "...........", "...........", "..........." },
  { ".....L.....", ".....L.....", "....LLL....", "..L.LLL.L..", "...LLLLL...", "LLLLLLLLLLL", "...LLLLL...", "..L.LLL.L..", "....LLL....", ".....L.....", ".....L....." },
}
asset("circle_edges", 11 * #EDGE_ART, 11, 1, function(layer)
  local img = layer("edges")
  for i, art in ipairs(EDGE_ART) do
    rows(img, (i - 1) * 11, 0, { L = BONE[5], B = BONE[3], D = BONE[2] }, art)
  end
  outline(img, INK)
end)

------------------------------------------------------------------ effects

-- a piece locking in: a flash ring and eight sparks thrown outward (white,
-- the game tints it with the piece's group colour)
asset("circle_fx_snap", 48, 48, 8, function(layer, f)
  local img = layer("snap")
  local t = (f - 1) / 7
  local rr = 4 + 17 * t
  for y = 0, 47 do for x = 0, 47 do
    local d = math.sqrt((x + 0.5 - 24) ^ 2 + (y + 0.5 - 24) ^ 2)
    if math.abs(d - rr) < (f < 4 and 1.4 or 0.8) then
      if f < 7 or (x + y) % 2 == 0 then put(img, x, y, { 255, 255, 255, 255 - f * 22 }) end
    end
    if f <= 2 and d < 6 - f * 2 then put(img, x, y, { 255, 255, 255, 255 }) end
  end end
  for i = 0, 7 do
    local ang = math.rad(i * 45 + 22)
    local r0, r1 = rr * 0.6 + 2, rr * 0.6 + 2 + (f < 5 and 4 or 2)
    if f < 8 then
      line(img, 24 + math.cos(ang) * r0, 24 + math.sin(ang) * r0, 24 + math.cos(ang) * r1, 24 + math.sin(ang) * r1,
           { 255, 255, 255, 230 - f * 20 })
    end
  end
end)

-- a piece that does not hold: red crackle and a puff of dark smoke
asset("circle_fx_fizzle", 32, 32, 6, function(layer, f)
  local smoke, sparks = layer("smoke"), layer("sparks")
  seed(30 + f)
  local puff = 3 + f * 1.6
  for y = 0, 31 do for x = 0, 31 do
    local d = math.sqrt((x + 0.5 - 16) ^ 2 + (y + 0.5 - 17 + f) ^ 2)
    if d < puff and ((x * 3 + y * 5 + f) % 4 ~= 0) then
      local a = math.floor(150 * (1 - d / puff) * (1 - f / 7))
      if a > 10 then put(smoke, x, y, { PURPLE[2][1], PURPLE[2][2], PURPLE[2][3], a }) end
    end
  end end
  if f <= 4 then
    for _ = 1, 4 - math.floor(f / 2) do
      local x, y = 16, 16
      local ang = rnd(360)
      for s = 1, 5 + rnd(4) do
        local nx = x + math.cos(math.rad(ang)) * 2 + rnd(3) - 1
        local ny = y + math.sin(math.rad(ang)) * 2 + rnd(3) - 1
        line(sparks, x, y, nx, ny, s < 3 and BLOOD[5] or BLOOD[4])
        x, y = nx, ny
      end
    end
  end
end)

-- the core's essence: three arms of light turning (white, tinted per element)
asset("circle_fx_core", 64, 64, 8, function(layer, f)
  local img = layer("core")
  for y = 0, 63 do for x = 0, 63 do
    local dx, dy = x + 0.5 - 32, y + 0.5 - 32
    local d = math.sqrt(dx * dx + dy * dy)
    if d < 28 and d > 2 then
      local a = math.atan(dy, dx) + (f - 1) * math.pi / 12
      local arm = math.sin(3 * a + d * 0.32)
      if arm > 0.72 then
        local alpha = math.floor(230 * (1 - d / 28))
        put(img, x, y, { 255, 255, 255, alpha })
      end
    end
    if d <= 4 then put(img, x, y, { 255, 255, 255, 220 }) end
  end end
end)

-- a star blinking where a closed ring starts to hum
asset("circle_fx_twinkle", 16, 16, 6, function(layer, f)
  local img = layer("star")
  local len = ({ 1, 3, 5, 6, 4, 2 })[f]
  for i = -len, len do
    local a = 255 - math.abs(i) * 30
    put(img, 8 + i, 8, { 255, 255, 255, a })
    put(img, 8, 8 + i, { 255, 255, 255, a })
  end
  if f >= 3 and f <= 4 then
    for i = -2, 2 do put(img, 8 + i, 8 + i, { 255, 255, 255, 120 }) put(img, 8 + i, 8 - i, { 255, 255, 255, 120 }) end
  end
end)

----------------------------------------------------------- scrying mirror
-- The preview window: a black mirror in an iron frame with bone corners.

asset("scry_frame", 200, 150, 1, function(layer)
  local img = layer("frame")
  for y = 0, 149 do for x = 0, 199 do
    local bx, by = math.min(x, 199 - x), math.min(y, 149 - y)
    local b = math.min(bx, by)
    if b < 10 then
      local k = b < 1 and 1 or b < 2 and ((x + y) % 7 == 0 and 3 or 2) or b < 8 and 3 or b < 9 and 4 or 1
      if b >= 2 and b < 8 and ((x * 5 + y * 3) % 11 == 0) then k = 2 end
      local c = IRON[k]
      if b >= 3 and b <= 6 and (by == b or bx == b) and ((x + y) % 2 == 0) then c = IRON[4] end
      put(img, x, y, c)
    else
      -- black glass with a cold sheen and drifting fog bands
      local dx, dy = (x - 100) / 90, (y - 75) / 65
      local v = math.sqrt(dx * dx + dy * dy)
      local c = v > 0.95 and { 6, 6, 10 } or v > 0.7 and { 10, 11, 16 } or { 14, 16, 22 }
      if (y == 40 or y == 41 or y == 96) and (x + y) % 3 ~= 0 then c = { 22, 26, 32 } end
      if x - y > 120 and x - y < 124 and v < 0.9 then c = { 26, 30, 38 } end   -- a glint on the glass
      put(img, x, y, { c[1], c[2], c[3], 255 })
    end
  end end
  -- bone knobs on the corners, rivets along the sides
  for _, p in ipairs({ { 1, 1 }, { 189, 1 }, { 1, 139 }, { 189, 139 } }) do
    ball(img, p[1] + 4.5, p[2] + 4.5, 4.2, BONE)
    put(img, p[1] + 3, p[2] + 4, INK) put(img, p[1] + 6, p[2] + 4, INK)
  end
  for x = 24, 176, 19 do rivet(img, x, 4) rivet(img, x, 144) end
  for y = 26, 124, 25 do rivet(img, 4, y) rivet(img, 194, y) end
end)

-- the little cast of the mirror: mage, foe, risen skeleton, particles
asset("scry_mage", 16, 24, 2, function(layer, f)
  local img = layer("mage")
  local legend = { P = PURPLE[4], p = PURPLE[3], d = PURPLE[2], s = BONE[3], W = WOOD[4], w = WOOD[2], G = GREEN[4], g = GREEN[3] }
  local art = f == 1 and {
    "......d.........", ".....dP.........", "....dPPd........", "...dPPPPd.......", "..dPPPPPPd......",
    "...dsssPd....G..", "...dsKsPd...gGg.", "....dssd.....W..", "...dPPPPd....W..", "..dPPPPPPdd..W..",
    "..dPPPPPPPdssW..", "..dPPpPPPPd..W..", "..dPPpPPPPd..W..", "..dPPpPPPPd..W..", "..dPPpPPPPd..W..",
    "..dPPpPPPPd..W..", "..dPPPpPPPd..W..", ".dPPPPpPPPPd.W..", ".dPPPPpPPPPd.W..", ".dPPPPPpPPPd.W..",
    "dPPPPPPpPPPPdw..", "dPPPPPPpPPPPdw..", "dddddddddddddw..", "................",
  } or {
    "......d......G..", ".....dP......gGg", "....dPPd......W.", "...dPPPPd.....W.", "..dPPPPPPd...W..",
    "...dsssPd..sW...", "...dsKsPd.sW....", "....dssd.dPW....", "...dPPPPdPPd....", "..dPPPPPPPd.....",
    "..dPPPPPPPd.....", "..dPPpPPPPd.....", "..dPPpPPPPd.....", "..dPPpPPPPd.....", "..dPPpPPPPd.....",
    "..dPPpPPPPd.....", "..dPPPpPPPd.....", ".dPPPPpPPPPd....", ".dPPPPpPPPPd....", ".dPPPPPpPPPd....",
    "dPPPPPPpPPPPd...", "dPPPPPPpPPPPd...", "ddddddddddddd...", "................",
  }
  legend.K = INK
  rows(img, 0, 0, legend, art)
end)

asset("scry_foe", 14, 22, 2, function(layer, f)
  local img = layer("foe")
  local legend = { H = PALE[3], h = PALE[2], d = PALE[1], E = GREEN[4], K = INK, r = BLOOD[3] }
  local art = {
    "....hhhh......", "...hHHHHh.....", "..hHEHHEHh....", "..hHHHHHHh....", "...hHKKHh.....",
    "....hrrh......", "..hhHHHHhh....", ".hHHHHHHHHh...", "hH.hHHHHh.Hh..", "H..hHHHHh..H..",
    "h..hHHHHh..h..", "...hHHHHh.....", "...hHddHh.....", "...hH..Hh.....", "...hH..Hh.....",
    "..hH....Hh....", "..hH....Hh....", "..hH....Hh....", ".hH......Hh...", ".hH......Hh...",
    "dddd....dddd..", "..............",
  }
  rows(img, f == 2 and 2 or 0, f == 2 and 1 or 0, legend, art)
end)

asset("scry_skeleton", 14, 20, 4, function(layer, f)
  local img = layer("skeleton")
  local legend = { B = BONE[4], b = BONE[3], d = BONE[2], K = INK, G = GREEN[4] }
  local art = {
    "....bbbb......", "...bBBBBb.....", "...bGBBGb.....", "...bBKKBb.....", "....bddb......",
    ".....bb.......", "..bbBBBBbb....", ".b..BdBd..b...", "b...BBBB...b..", "....bdbd......",
    "....BBBB......", "....b..b......", "...bb..bb.....", "...b....b.....", "...b....b.....",
    "...b....b.....", "..bb....bb....", "..b......b....", ".dd......dd...", "..............",
  }
  local show = ({ 6, 11, 16, 20 })[f]
  local part = {}
  for i = 1, show do part[i] = art[i] end
  rows(img, 0, 20 - show, legend, part)
  -- dirt thrown up while it rises
  if f < 4 then for i = 0, 5 do put(img, 2 + i * 2, 19 - (i + f) % 3, WOOD[2]) end end
end)

-- 6 kinds x 4 frames, 8x8 each: spark, ember, frost, grave wisp, shadow, shard
local PARTICLES = {
  { { "...W....", "...W....", ".WWWWW..", "...W....", "...W....", "........", "........", "........" },
    { "........", ".W...W..", "..W.W...", "...W....", "..W.W...", ".W...W..", "........", "........" },
    { "........", "........", "...W....", "..WWW...", "...W....", "........", "........", "........" },
    { "........", "........", "........", "...W....", "........", "........", "........", "........" } },
  { { "...O....", "..OYO...", "..OYO...", ".OYWYO..", ".OYYYO..", "..OOO...", "........", "........" },
    { "........", "...O....", "..OYO...", "..YWY...", "..OYO...", "...O....", "........", "........" },
    { "........", "........", "...O....", "..OYO...", "...O....", "........", "........", "........" },
    { "........", "........", "........", "...r....", "........", "........", "........", "........" } },
  { { "...C....", ".C.C.C..", "..CWC...", "CCWWWCC.", "..CWC...", ".C.C.C..", "...C....", "........" },
    { "........", "...C....", "..CWC...", ".CWWWC..", "..CWC...", "...C....", "........", "........" },
    { "........", "........", "...C....", "..CWC...", "...C....", "........", "........", "........" },
    { "........", "........", "........", "...C....", "........", "........", "........", "........" } },
  { { "..GGG...", ".GLGLG..", ".GGGGG..", "..GgG...", "..G.G...", "...G....", "...g....", "........" },
    { "........", "..GGG...", ".GLGLG..", ".GGGGG..", "..GgG...", "...G....", "....g...", "........" },
    { "........", "........", "..GGG...", ".GgGgG..", "..GGG...", "...g....", "........", "........" },
    { "........", "........", "........", "..gGg...", "...g....", "........", "........", "........" } },
  { { "..ssss..", ".sSSSSs.", "sSSssSSs", "sSssssSs", ".sSSSSs.", "..ssss..", "........", "........" },
    { "........", "..sss...", ".sSSSs..", ".sSsSs..", "..sss...", "........", "........", "........" },
    { "........", "........", "..ss....", ".sSSs...", "..ss....", "........", "........", "........" },
    { "........", "........", "........", "..s.....", "........", "........", "........", "........" } },
  { { "........", "....I...", "...II...", "..IIi...", ".IIi....", ".Ii.....", "........", "........" },
    { "........", "........", "...I....", "..IIi...", "..Ii....", "........", "........", "........" },
    { "........", "........", "........", "...I....", "...i....", "........", "........", "........" },
    { "........", "........", "........", "...i....", "........", "........", "........", "........" } },
}
asset("scry_particles", 8 * 24, 8, 1, function(layer)
  local img = layer("particles")
  local legend = {
    W = { 255, 255, 255, 255 }, O = AMBER[3], Y = AMBER[4], r = BLOOD[3], C = BLUE[4], G = GREEN[4], g = GREEN[3],
    L = GREEN[5], s = { 40, 30, 52, 200 }, S = PURPLE[2], I = IRON[5], i = IRON[3],
  }
  for k, frames in ipairs(PARTICLES) do
    for f, art in ipairs(frames) do rows(img, ((k - 1) * 4 + f - 1) * 8, 0, legend, art) end
  end
end)

print(#made .. " assets")
for _, m in ipairs(made) do print(m) end
