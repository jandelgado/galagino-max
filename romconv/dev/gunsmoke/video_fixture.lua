-- Gun.Smoke video reference: every STEP frames from FIRST to LAST, a snapshot plus the
-- render input MAME used for it (frame_done = after the screen update): char RAM, scroll,
-- sprite bytes 0-3 and the last c804 / d806 writes. The sprite RAM is the one of the frame
-- before: frame_done runs after the vblank IRQ handler has moved the sprites on. Attract, then coin + start and a
-- scripted player (stick and the three fire buttons).
--   OUT=<dir> mame gunsmoke -snapshot_directory <dir>/snap -autoboot_script video_fixture.lua
-- video_fixture.py turns <dir>/state.txt + snapshots into mame_frames.h.
local dir = os.getenv("OUT")
local FIRST, STEP, LAST = 100, 20, 4000
local out = io.open(dir .. "/state.txt", "w")
local f = 0
local REGS = {0xc804, 0xd806}
local regs = {0, 0}
local taps = nil
local prev_spr = ""
local io_ = manager.machine.ioport

local function hex(mem, first, n)
  local t = {}
  for i = first, first + n - 1 do t[#t + 1] = string.format("%02x", mem:read_u8(i)) end
  return table.concat(t)
end

local function press(port, field, from, to)
  if f == from then io_.ports[port].fields[field]:set_value(1) end
  if f == to then io_.ports[port].fields[field]:set_value(0) end
end

emu.register_frame_done(function()
  f = f + 1
  local prog = manager.machine.devices[":maincpu"].spaces["program"]
  if not taps then
    taps = {}
    for k, a in ipairs(REGS) do
      taps[k] = prog:install_write_tap(a, a, "r" .. k, function(offset, data, mask) regs[k] = data end)
    end
  end

  press(":SYSTEM", "Coin 1", 700, 705)
  press(":SYSTEM", "1 Player Start", 760, 765)
  press(":P1", "P1 Up", 1400, 2400)
  press(":P1", "P1 Button 2", 1500, 1560)
  press(":P1", "P1 Button 1", 1600, 1660)
  press(":P1", "P1 Right", 1700, 1800)
  press(":P1", "P1 Button 3", 1750, 1850)
  press(":P1", "P1 Left", 1900, 2000)
  press(":P1", "P1 Button 2", 2000, 2300)
  press(":P1", "P1 Button 1", 2600, 2700)
  press(":P1", "P1 Button 2", 2800, 3500)

  local sp = manager.machine.memory.shares[":spriteram"]
  local spr = {}
  for s = 0, 127 do spr[#spr + 1] = hex(sp, 32 * s, 4) end
  local cur = table.concat(spr)

  if f >= FIRST and (f - FIRST) % STEP == 0 then
    out:write(string.format("%d %02x %02x %s %s %s\n", f, regs[1], regs[2], hex(prog, 0xd800, 3),
      hex(prog, 0xd000, 0x800), prev_spr))
    manager.machine.video:snapshot()
  end
  prev_spr = cur
  if f == LAST then
    out:close()
    manager.machine:exit()
  end
end)
