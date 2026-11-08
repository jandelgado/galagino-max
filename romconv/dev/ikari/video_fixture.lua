-- Ikari Warriors (ikarijpb) video reference: every STEP frames from FIRST
-- to LAST, a snapshot plus the render input MAME used for it (frame_done =
-- after the screen update): bg RAM, sprite RAM (sp32 at 0, sp16 at 0x800),
-- text RAM, the last scroll register writes of CPU A and the last text bank
-- write (either CPU). Attract mode only.
--   OUT=<dir> mame ikarijpb -snapshot_directory <dir>/snap -autoboot_script ...
-- video_fixture.py turns <dir>/state.txt + snapshots into ikari_frames.h.
local dir = os.getenv("OUT")
local FIRST, STEP, LAST = 100, 20, 4000
local out = io.open(dir .. "/state.txt", "w")
local f = 0
-- c800 bg y, c880 bg x, c900 bg msb, ca00 sp16 y, ca80 sp16 x, cb00 sp32 y,
-- cb80 sp32 x, cd00 sprite msb
local REGS = {0xc800, 0xc880, 0xc900, 0xca00, 0xca80, 0xcb00, 0xcb80, 0xcd00}
local regs = {}
local TX_BANK = #REGS + 1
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
    regs[TX_BANK] = 0
    for _, cpu in ipairs({":maincpu", ":sub"}) do
      local space = manager.machine.devices[cpu].spaces["program"]
      taps[#taps + 1] = space:install_write_tap(0xc980, 0xc980, "tx" .. cpu,
        function(offset, data, mask) regs[TX_BANK] = data end)
    end
  end
  if f >= FIRST and (f - FIRST) % STEP == 0 then
    local sh = manager.machine.memory.shares
    local r = {}
    for k = 1, TX_BANK do r[k] = string.format("%02x", regs[k]) end
    out:write(string.format("%d %s %s %s %s\n", f, table.concat(r),
      hex(sh[":bg_videoram"], 0, 0x800), hex(sh[":spriteram"], 0, 0x1000), hex(sh[":tx_videoram"], 0, 0x800)))
    manager.machine.video:snapshot()
  end
  if f == LAST then
    out:close()
    manager.machine:exit()
  end
end)
