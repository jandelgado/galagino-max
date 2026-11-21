-- MAME autoboot script: render input and snapshots of bosco for
-- dev.bosconian.video_fixture. Per captured frame: video RAM (8000-8fff),
-- the write-only video registers (last writes), the 05xx starfield state
-- and a snapshot. With -video none MAME draws (and runs the 05xx LFSR)
-- only for a snapshot: m_lfsr read before it is the draw's start state. Coin + start after boot, then the stick circles and fire
-- pulses (as n06_trace.lua). From frame 1000 on: the boot test before
-- shows a flipped screen.
local out = os.getenv("OUT")
local FRAMES = { [1000] = true, [1120] = true, [1300] = true, [1500] = true,
                 [1800] = true, [2100] = true, [2500] = true, [3000] = true, [3500] = true }
local LAST = 3500
local frame = 0
local taps = {}
local regs = {}   -- address -> last byte written (9800-9877)

local function field(port, name, v)
  manager.machine.ioport.ports[port].fields[name]:set_value(v)
end

local function star_item(name)
  local dev = manager.machine.devices[":starfield"]
  return emu.item(dev.items["0/" .. name]):read(0)
end

emu.register_frame_done(function()
  frame = frame + 1
  if frame == 1 then
    for i, tag in ipairs({ ":maincpu", ":sub", ":sub2" }) do
      local s = manager.machine.devices[tag].spaces["program"]
      taps[i] = s:install_write_tap(0x9800, 0x9877, "regs", function(o, d) regs[o] = d end)
    end
  end
  if frame == 1100 then field(":IN1", "Coin 1", 1) end
  if frame == 1105 then field(":IN1", "Coin 1", 0) end
  if frame == 1160 then field(":IN1", "1 Player Start", 1) end
  if frame == 1165 then field(":IN1", "1 Player Start", 0) end
  if frame > 1200 then
    field(":IN1", "P1 Button 1", (frame // 4) % 2)
    local d = (frame // 90) % 4
    field(":IN0", "P1 Up", d == 0 and 1 or 0)
    field(":IN0", "P1 Right", d == 1 and 1 or 0)
    field(":IN0", "P1 Down", d == 2 and 1 or 0)
    field(":IN0", "P1 Left", d == 3 and 1 or 0)
  end
  if FRAMES[frame] then
    local sp = manager.machine.devices[":maincpu"].spaces["program"]
    local f = io.open(string.format("%s/frame_%04d.txt", out, frame), "w")
    local v = {}
    for a = 0x8000, 0x8fff do v[#v + 1] = string.format("%02x", sp:read_u8(a)) end
    f:write("vram " .. table.concat(v) .. "\n")
    local r = {}
    for a = 0x9800, 0x9877 do r[#r + 1] = string.format("%02x", regs[a] or 0) end
    f:write("regs " .. table.concat(r) .. "\n")
    for _, n in ipairs({ "m_lfsr", "m_enable", "m_set_a", "m_set_b", "m_pre_vis_cycle_count",
                         "m_post_vis_cycle_count" }) do
      f:write(string.format("%s %d\n", n, star_item(n)))
    end
    f:close()
    manager.machine.video:snapshot()
  end
  if frame >= LAST then manager.machine:exit() end
end)
