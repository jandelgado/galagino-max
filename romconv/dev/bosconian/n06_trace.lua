-- MAME autoboot script: logs the 06xx bus of the main (7000/7100) and sub (9000/9100)
-- CPU per frame to $OUT/n06.log; coin + start after boot, then the stick circles and
-- fire pulses. Input of dev.bosconian.n06_fixture.
local out = io.open(os.getenv("OUT") .. "/n06.log", "w")
local frame = 0
local taps = {}
local function pc(tag) return manager.machine.devices[tag].state["PC"].value end
local function field(port, name, v)
  local p = manager.machine.ioport.ports[port]
  for n, f in pairs(p.fields) do if n == name then f:set_value(v) end end
end
emu.register_frame_done(function()
  frame = frame + 1
  if frame == 1 then
    local m = manager.machine.devices[":maincpu"].spaces["program"]
    local s = manager.machine.devices[":sub"].spaces["program"]
    taps[1] = m:install_write_tap(0x6820, 0x7100, "mw", function(o, d) out:write(string.format("%d M W %04x %02x pc=%04x t=%.9f\n", frame, o, d, pc(":maincpu"), manager.machine.time:as_double())) end)
    taps[2] = m:install_read_tap(0x7000, 0x7000, "mr", function(o, d) out:write(string.format("%d M R %04x %02x pc=%04x t=%.9f\n", frame, o, d, pc(":maincpu"), manager.machine.time:as_double())) end)
    taps[3] = s:install_write_tap(0x9000, 0x9877, "sw", function(o, d) out:write(string.format("%d S W %04x %02x pc=%04x t=%.9f\n", frame, o, d, pc(":sub"), manager.machine.time:as_double())) end)
    taps[4] = s:install_read_tap(0x9000, 0x9000, "sr", function(o, d) out:write(string.format("%d S R %04x %02x pc=%04x t=%.9f\n", frame, o, d, pc(":sub"), manager.machine.time:as_double())) end)
  end
  if frame == 1100 then field(":IN1", "Coin 1", 1) end
  if frame == 1105 then field(":IN1", "Coin 1", 0) end
  if frame == 1160 then field(":IN1", "1 Player Start", 1) end
  if frame == 1165 then field(":IN1", "1 Player Start", 0) end
  if frame > 1200 then field(":IN1", "P1 Button 1", (frame // 4) % 2); local d = (frame // 90) % 4; field(":IN0", "P1 Up", d == 0 and 1 or 0); field(":IN0", "P1 Right", d == 1 and 1 or 0); field(":IN0", "P1 Down", d == 2 and 1 or 0); field(":IN0", "P1 Left", d == 3 and 1 or 0) end
  if frame >= 4200 then out:close(); manager.machine:exit() end
end)
