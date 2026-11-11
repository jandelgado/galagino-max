-- Vanguard II video reference: every STEP frames from FIRST to LAST, a
-- snapshot plus the render input MAME used for it (frame_done = after the
-- screen update): sprite, bg, fg and text RAM and the last video register
-- writes of CPU A (f8xx-ffxx, any low byte: the game writes xxF1) and B
-- (d800-df00). Attract mode only.
--   OUT=<dir> mame vangrd2 -snapshot_directory <dir>/snap -autoboot_script ...
-- video_fixture.py turns <dir>/state.txt + snapshots into vangrd2_frames.h.
local dir = os.getenv("OUT")
local FIRST, STEP, LAST = 100, 20, tonumber(os.getenv("LAST") or "6000")
local out = io.open(dir .. "/state.txt", "w")
local f = 0
-- regs[1] c8xx palette bank, regs[2..9] = f8 bg y, f9 bg x, fa split,
-- fb scroll msb, fc sp y, fd sp x, fe fg y, ff fg x
local regs = {0, 0, 0, 0, 0, 0, 0, 0, 0}
local taps = nil

local function hex(share, first, n)
  local t = {}
  for i = first, first + n - 1 do t[#t + 1] = string.format("%02x", share:read_u8(i)) end
  return table.concat(t)
end

emu.register_frame_done(function()
  f = f + 1
  if not taps then
    local a = manager.machine.devices[":maincpu"].spaces["program"]
    local b = manager.machine.devices[":sub"].spaces["program"]
    taps = {
      a:install_write_tap(0xc800, 0xc8ff, "pal", function(offset, data, mask) regs[1] = data end),
      a:install_write_tap(0xf800, 0xffff, "va", function(offset, data, mask) regs[2 + ((offset >> 8) & 7)] = data end),
      b:install_write_tap(0xd800, 0xdfff, "vb", function(offset, data, mask) regs[2 + ((offset >> 8) & 7)] = data end),
    }
  end
  if f >= FIRST and (f - FIRST) % STEP == 0 then
    local sh = manager.machine.memory.shares
    local r = {}
    for k = 1, #regs do r[k] = string.format("%02x", regs[k]) end
    out:write(string.format("%d %s %s %s %s %s\n", f, table.concat(r),
      hex(sh[":spriteram"], 0, 0x800), hex(sh[":bg_videoram"], 0, 0x800),
      hex(sh[":fg_videoram"], 0, 0x800), hex(sh[":tx_videoram"], 0, 0x800)))
    manager.machine.video:snapshot()
  end
  if f == LAST then
    out:close()
    manager.machine:exit()
  end
end)
