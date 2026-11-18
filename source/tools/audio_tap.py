"""Record the DAC bytes an AUDIO_TAP build streams over UART into a WAV.

Frames: "AuD" + sequence byte + 64 DAC bytes (audio_dac.cpp). Console text
between frames is printed. The port opens with DTR/RTS low: they reset the
ESP32.

usage: uv run --with pyserial python tools/audio_tap.py OUT.wav [SECONDS] [PORT]
"""

import sys
import time
import wave

import serial

_BAUD = 921600
_RATE = 24000
_CHUNK = 64
_MAGIC = b"AuD"


def _parse(data):
    """DAC bytes, lost chunks, console text of a raw capture."""
    samples = bytearray()
    text = bytearray()
    lost = 0
    seq = None
    i = 0
    while True:
        j = data.find(_MAGIC, i)
        if j < 0 or j + 4 + _CHUNK > len(data):
            text += data[i:]
            break
        text += data[i:j]
        s = data[j + 3]
        if seq is not None and s != (seq + 1) & 0xFF:
            lost += (s - seq - 1) & 0xFF
        seq = s
        samples += data[j + 4 : j + 4 + _CHUNK]
        i = j + 4 + _CHUNK
    return bytes(samples), lost, text.decode("ascii", "replace")


def main():
    out = sys.argv[1]
    seconds = float(sys.argv[2]) if len(sys.argv) > 2 else 20
    port = sys.argv[3] if len(sys.argv) > 3 else "/dev/ttyUSB0"

    s = serial.Serial()
    s.port = port
    s.baudrate = _BAUD
    s.dtr = False
    s.rts = False
    s.timeout = 0.1
    s.open()

    data = bytearray()
    end = time.time() + seconds
    while time.time() < end:
        data += s.read(65536)
    s.close()

    samples, lost, text = _parse(bytes(data))
    with wave.open(out, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(1)  # 8 bit WAV is unsigned, as the DAC
        w.setframerate(_RATE)
        w.writeframes(samples)

    print(text.strip())
    print(f"{len(samples) / _RATE:.1f} s of {seconds:.0f} s, {lost} chunks lost -> {out}")


if __name__ == "__main__":
    main()
