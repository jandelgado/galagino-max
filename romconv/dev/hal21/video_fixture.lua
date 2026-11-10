-- HAL21 video reference: every STEP frames from FIRST to LAST, a snapshot
-- plus the render input MAME used for it (frame_done = after the screen
-- update): sprite RAM, bg RAM, text RAM and the last bg attribute / scroll
-- writes of CPU A. Attract mode only.
--   OUT=<dir> mame hal21 -snapshot_directory <dir>/snap -autoboot_script ...
-- video_fixture.py turns <dir>/state.txt + snapshots into hal21_frames.h.
local dir = os.getenv("OUT")
local FIRST, STEP, LAST = 100, 20, 6000
local out = io.open(dir .. "/state.txt", "w")
local f = 0
-- c600 bg bank/color, d300 scroll bit 8, d400 sp y, d500 sp x, d600 bg y,
-- d700 bg x
local REGS = {0xc600, 0xd300, 0xd400, 0xd500, 0xd600, 0xd700}
local regs = {}
local taps = nil

local function hex(share, first, n)
  local t = {}
  for i = first, first + n - 1 do t[#t + 1] = string.format("%02x", share:read_u8(i)) end
  return table.concat(t)
end

emu.register_frame_done(function()
  f = f + 1
  if not taps then
    local prog = manager.machine.devices[":maincpu"].spaces["program"]
    taps = {}
    for k, a in ipairs(REGS) do
      regs[k] = 0
      taps[k] = prog:install_write_tap(a, a, "r" .. k, function(offset, data, mask) regs[k] = data end)
    end
  end
  if f >= FIRST and (f - FIRST) % STEP == 0 then
    local sh = manager.machine.memory.shares
    local r = {}
    for k = 1, #REGS do r[k] = string.format("%02x", regs[k]) end
    out:write(string.format("%d %s %s %s %s\n", f, table.concat(r),
      hex(sh[":spriteram"], 0, 0x800), hex(sh[":bg_videoram"], 0, 0x1000), hex(sh[":tx_videoram"], 0, 0x800)))
    manager.machine.video:snapshot()
  end
  if f == LAST then
    out:close()
    manager.machine:exit()
  end
end)
