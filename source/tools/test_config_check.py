"""Build combination checks (src/hal/config_check.h, src/boards/): each rule
rejects a bad combination, every board profile passes.

  python3 -m unittest tools.test_config_check     (from source/)

Runs on a copy of the config headers: the developer's config_local.h stays
out.
"""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

_REAL_SRC = Path(__file__).resolve().parent.parent / "src"
_tmp = tempfile.TemporaryDirectory()
_SRC = Path(_tmp.name)
_CHECK = _SRC / "hal" / "config_check.h"
_CONFIG = _SRC / "config.h"
# every build gets these from its env's layout (firmware.toml)
_ARENA = ["ARENA_A_SIZE=1", "ARENA_B_SIZE=1"]
# a DVI env's Arena layout
_DVI_ARENA = ["ARENA_LAYOUT_RP2350_DVI"]
# a DVI build's HSTX pins and placement (board profiles set them)
_HSTX = _DVI_ARENA + ["HSTX_CK_PIN=14", "HSTX_D0_PIN=18", "HSTX_D1_PIN=16", "HSTX_D2_PIN=12", "DVI_SCALE=2"]
# a PIO DVI build's pins and placement (RP2350-PiZero profile)
_DVI_PIO = _DVI_ARENA + ["DVI_PIO_CK_PIN=38", "DVI_PIO_D0_PIN=36", "DVI_PIO_D1_PIN=34", "DVI_PIO_D2_PIN=32",
                         "DVI_SCALE=2"]


def setUpModule():
    shutil.copy(_REAL_SRC / "config.h", _CONFIG)
    shutil.copytree(_REAL_SRC / "boards", _SRC / "boards")
    (_SRC / "hal").mkdir()
    shutil.copy(_REAL_SRC / "hal" / "config_check.h", _CHECK)


def tearDownModule():
    _tmp.cleanup()


def _macros(defines):
    args = ["g++", "-dM", "-E", "-x", "c++"] + ["-D" + d for d in defines] + [str(_CONFIG)]
    return subprocess.run(args, capture_output=True, text=True)


def _preprocess(header, defines):
    args = ["g++", "-E", "-x", "c++", "-o", "/dev/null"] + ["-D" + d for d in defines] + [str(header)]
    return subprocess.run(args, capture_output=True, text=True)


class Rules(unittest.TestCase):
    def _rejects(self, defines, message):
        r = _preprocess(_CHECK, defines + _ARENA)
        self.assertNotEqual(r.returncode, 0, defines)
        self.assertIn(message, r.stderr)

    def test_arena_layout_needed(self):
        r = _preprocess(_CHECK, ["HAL_ESP"])
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("build an env of [envs]", r.stderr)

    def test_one_platform(self):
        self._rejects(["HAL_ESP", "HAL_RP2350"], "only one of HAL_ESP")

    def test_one_board(self):
        self._rejects(["HAL_ESP", "BOARD_FNK0103F", "BOARD_FNK0103B"], "only one BOARD_")

    def test_pico_needs_rp2350(self):
        self._rejects(["HAL_ESP", "BOARD_PICO2"], "BOARD_PICO2 needs HAL_RP2350")

    def test_esp_board_needs_esp(self):
        self._rejects(["HAL_RP2350", "BOARD_FNK0104"], "ESP32 board profiles need HAL_ESP")

    def test_profile_needs_esp(self):
        self._rejects(["HAL_RP2350", "DEBUG_PROFILE"], "DEBUG_PROFILE (PC sampling) has an ESP backend only")

    def test_one_video(self):
        self._rejects(["HAL_ESP", "HAL_VIDEO_NULL", "HAL_VIDEO_SPI_TFT", "TFT_CS=1", "TFT_DC=2"],
                      "only one HAL_VIDEO_")

    def test_dvi_needs_rp2350(self):
        self._rejects(["HAL_ESP", "HAL_VIDEO_DVI_HSTX"], "HAL_VIDEO_DVI_HSTX needs HAL_RP2350")

    def test_spi_tft_needs_pins(self):
        self._rejects(["HAL_ESP", "HAL_VIDEO_SPI_TFT", "TFT_CS=5"], "needs TFT_CS and TFT_DC")

    def test_menu_focus_needs_native_video(self):
        for video in (_DVI_PIO + ["HAL_VIDEO_DVI_PIO", "HAL_AUDIO_DVI"],
                      _HSTX + ["HAL_VIDEO_DVI_HSTX", "HAL_AUDIO_DVI", "DVI_ROTATE=90"]):
            self._rejects(["HAL_RP2350", "MENU_FOCUS"] + video, "MENU_FOCUS needs the 640x480 native mode")

    def test_one_menu_style(self):
        for styles in (["MENU_FOCUS", "MENU_CYLINDER"], ["MENU_FOCUS", "MENU_FOCUS_HALF"],
                       ["MENU_CYLINDER", "MENU_FOCUS_HALF"], ["MENU_FLAT", "MENU_FOCUS"]):
            self._rejects(["HAL_RP2350"] + styles + _HSTX + ["HAL_VIDEO_DVI_HSTX"],
                          "only one of MENU_FLAT, MENU_CYLINDER, MENU_FOCUS, MENU_FOCUS_HALF")

    def test_one_audio(self):
        self._rejects(["HAL_ESP", "HAL_AUDIO_ESP_DAC", "HAL_AUDIO_ES8311"], "only one HAL_AUDIO_")

    def test_esp_dac_needs_esp(self):
        self._rejects(["HAL_RP2350", "HAL_AUDIO_ESP_DAC"], "HAL_AUDIO_ESP_DAC needs HAL_ESP")

    def test_es8311_needs_esp(self):
        self._rejects(["HAL_RP2350", "HAL_AUDIO_ES8311"], "HAL_AUDIO_ES8311 needs HAL_ESP")

    def test_es8311_needs_pins(self):
        self._rejects(["HAL_ESP", "HAL_AUDIO_ES8311", "ES8311_I2C_SDA=1"], "HAL_AUDIO_ES8311 needs ES8311_")

    def test_dvi_video_takes_dvi_or_no_audio(self):
        self._rejects(["HAL_RP2350", "HAL_VIDEO_DVI_HSTX", "HAL_AUDIO_ESP_DAC"] + _HSTX,
                      "HAL_VIDEO_DVI_HSTX needs HAL_AUDIO_DVI or HAL_AUDIO_NULL")

    def test_dvi_silent_passes(self):
        r = _preprocess(_CHECK, ["HAL_RP2350", "HAL_VIDEO_DVI_HSTX", "HAL_AUDIO_NULL"] + _HSTX + _ARENA)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_dvi_remote_layout_passes(self):
        remote = ["ARENA_LAYOUT_RP2350_DVI_REMOTE"] + _HSTX[1:]
        r = _preprocess(_CHECK, ["HAL_RP2350", "HAL_VIDEO_DVI_HSTX", "HAL_AUDIO_NULL"] + remote + _ARENA)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_dvi_bt_layout_passes(self):
        bt = ["ARENA_LAYOUT_RP2350_DVI_BT"] + _HSTX[1:]
        r = _preprocess(_CHECK, ["HAL_RP2350", "HAL_VIDEO_DVI_HSTX", "HAL_AUDIO_NULL"] + bt + _ARENA)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_dvi_needs_hstx_pins(self):
        pins = [d for d in _HSTX if not d.startswith("HSTX_CK_PIN")]
        self._rejects(["HAL_RP2350", "HAL_VIDEO_DVI_HSTX", "HAL_AUDIO_NULL"] + pins,
                      "HAL_VIDEO_DVI_HSTX needs HSTX_CK_PIN")

    def test_dvi_scale_is_1_or_2(self):
        self._rejects(["HAL_RP2350", "HAL_VIDEO_DVI_HSTX", "HAL_AUDIO_NULL", "DVI_SCALE=3"] +
                      _HSTX[:-1], "DVI_SCALE must be 1 or 2")

    def test_dvi_needs_dvi_arena_layout(self):
        # the framebuffer takes part of block B: rp2350_dvi in [arena]
        self._rejects(["HAL_RP2350", "HAL_VIDEO_DVI_HSTX", "HAL_AUDIO_NULL"] + _HSTX[1:],
                      "HAL_VIDEO_DVI_HSTX needs the rp2350_dvi Arena layout")

    def test_one_dvi_video(self):
        self._rejects(["HAL_RP2350", "HAL_VIDEO_DVI_HSTX", "HAL_VIDEO_DVI_PIO", "HAL_AUDIO_NULL"] + _HSTX + _DVI_PIO,
                      "define only one HAL_VIDEO_* backend")

    def test_dvi_pio_needs_rp2350(self):
        self._rejects(["HAL_ESP", "HAL_VIDEO_DVI_PIO", "HAL_AUDIO_NULL"] + _DVI_PIO,
                      "HAL_VIDEO_DVI_PIO needs HAL_RP2350")

    def test_dvi_pio_needs_pins(self):
        pins = [d for d in _DVI_PIO if not d.startswith("DVI_PIO_CK_PIN")]
        self._rejects(["HAL_RP2350", "HAL_VIDEO_DVI_PIO", "HAL_AUDIO_NULL"] + pins,
                      "HAL_VIDEO_DVI_PIO needs DVI_PIO_CK_PIN")

    def test_dvi_pio_scale_is_2(self):
        self._rejects(["HAL_RP2350", "HAL_VIDEO_DVI_PIO", "HAL_AUDIO_NULL", "DVI_SCALE=1"] + _DVI_PIO[:-1],
                      "HAL_VIDEO_DVI_PIO needs DVI_SCALE 2")

    def test_dvi_pio_needs_dvi_arena_layout(self):
        self._rejects(["HAL_RP2350", "HAL_VIDEO_DVI_PIO", "HAL_AUDIO_NULL"] + _DVI_PIO[1:],
                      "HAL_VIDEO_DVI_PIO needs the rp2350_dvi Arena layout")

    def test_dvi_pio_takes_dvi_or_no_audio(self):
        self._rejects(["HAL_RP2350", "HAL_VIDEO_DVI_PIO", "HAL_AUDIO_ESP_DAC"] + _DVI_PIO,
                      "HAL_VIDEO_DVI_PIO needs HAL_AUDIO_DVI or HAL_AUDIO_NULL")

    def test_dvi_pio_with_hdmi_audio_passes(self):
        r = _preprocess(_CHECK, ["HAL_RP2350", "HAL_VIDEO_DVI_PIO", "HAL_AUDIO_DVI"] + _DVI_PIO + _ARENA)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_dvi_rotate_values(self):
        self._rejects(["HAL_RP2350", "HAL_VIDEO_DVI_HSTX", "HAL_AUDIO_NULL", "DVI_ROTATE=180"] + _HSTX,
                      "DVI_ROTATE must be 0, 90 or 270")

    def test_dvi_rotate_needs_dvi_video(self):
        self._rejects(["HAL_RP2350", "HAL_VIDEO_NULL", "DVI_ROTATE=90"],
                      "DVI_ROTATE needs HAL_VIDEO_DVI_HSTX or HAL_VIDEO_DVI_PIO")

    def test_dvi_rotate_needs_scale_2(self):
        self._rejects(["HAL_RP2350", "HAL_VIDEO_DVI_HSTX", "HAL_AUDIO_NULL", "DVI_ROTATE=90", "DVI_SCALE=1"]
                      + _HSTX[:-1], "DVI_ROTATE needs DVI_SCALE 2")

    def test_dvi_rotate_passes(self):
        for turn in ("90", "270"):
            r = _preprocess(_CHECK, ["HAL_RP2350", "HAL_VIDEO_DVI_HSTX", "HAL_AUDIO_NULL",
                                     "DVI_ROTATE=" + turn] + _HSTX + _ARENA)
            self.assertEqual(r.returncode, 0, r.stderr)

    def test_dvi_board_needs_rp2350(self):
        self._rejects(["HAL_ESP", "BOARD_FEATHER_RP2350"], "RP2350 board profiles need HAL_RP2350")

    def test_one_i2c_input(self):
        self._rejects(["HAL_ESP", "NUNCHUCK_INPUT", "GALAGINO_CONTROLLER", "NUNCHUCK_SDA=1",
                       "NUNCHUCK_SCL=2", "NUNCHUCK_MOVE_THRESHOLD=30"],
                      "only one of NUNCHUCK_INPUT, GALAGINO_CONTROLLER")

    def test_nunchuk_needs_pins(self):
        self._rejects(["HAL_ESP", "NUNCHUCK_INPUT", "NUNCHUCK_SDA=1"], "NUNCHUCK_INPUT needs NUNCHUCK_")

    def test_dvi_audio_needs_dvi_video(self):
        self._rejects(["HAL_RP2350", "HAL_VIDEO_NULL", "HAL_AUDIO_DVI"], "HAL_AUDIO_DVI needs HAL_VIDEO_DVI_HSTX")

    def test_gamepad_bt_is_the_only_input(self):
        nunchuk = ["NUNCHUCK_INPUT", "NUNCHUCK_SDA=1", "NUNCHUCK_SCL=2", "NUNCHUCK_MOVE_THRESHOLD=30"]
        self._rejects(["HAL_HOST", "HAL_GAMEPAD_BT"] + nunchuk, "HAL_GAMEPAD_BT is the only input")
        self._rejects(["HAL_HOST", "HAL_GAMEPAD_BT", "GALAGINO_CONTROLLER"], "HAL_GAMEPAD_BT is the only input")

    def test_gamepad_bt_needs_cyw43_board(self):
        self._rejects(["HAL_ESP", "HAL_GAMEPAD_BT"], "HAL_GAMEPAD_BT needs a CYW43 board")
        self._rejects(["HAL_RP2350", "BOARD_PICO2", "HAL_GAMEPAD_BT"], "HAL_GAMEPAD_BT needs a CYW43 board")

    def test_gamepad_bt_on_host_passes(self):
        r = _preprocess(_CHECK, ["HAL_HOST", "HAL_GAMEPAD_BT"] + _ARENA)
        self.assertEqual(r.returncode, 0, r.stderr)


class Profiles(unittest.TestCase):
    def test_every_profile_passes(self):
        boards = {"BOARD_AZDELIVERY": "HAL_ESP", "BOARD_CYDMANUAL": "HAL_ESP",
                  "BOARD_CYD2432S028R": "HAL_ESP", "BOARD_FNK0103F": "HAL_ESP",
                  "BOARD_FNK0103B": "HAL_ESP", "BOARD_FNK0104": "HAL_ESP",
                  "BOARD_PICO2": "HAL_RP2350", "BOARD_FEATHER_RP2350": "HAL_RP2350",
                  "BOARD_PICO2W_DVI": "HAL_RP2350", "BOARD_WAVESHARE_RP2350_PIZERO": "HAL_RP2350"}
        dvi = ("BOARD_FEATHER_RP2350", "BOARD_PICO2W_DVI", "BOARD_WAVESHARE_RP2350_PIZERO")
        for board, platform in boards.items():
            with self.subTest(board=board):
                layout = _DVI_ARENA if board in dvi else []
                r = _preprocess(_CONFIG, [platform, board] + _ARENA + layout)
                self.assertEqual(r.returncode, 0, r.stderr)

    def test_every_profile_file_parses(self):
        # also the profiles no env selects (cyd_manual, galagino_default)
        for header in sorted((_SRC / "boards").glob("*.h")):
            with self.subTest(header=header.name):
                r = _preprocess(header, ["HAL_ESP"])
                self.assertEqual(r.returncode, 0, r.stderr)

    def test_cydmanual_selects_cyd_manual_at_80_mhz(self):
        r = _macros(["HAL_ESP", "BOARD_CYDMANUAL"] + _ARENA)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("#define CHEAP_YELLOW_DISPLAY_CONF", r.stdout)
        self.assertIn("#define TFT_SPICLK 80000000L", r.stdout)

    def test_old_spi_host_name_is_rejected(self):
        r = _preprocess(_CONFIG, ["HAL_ESP", "BOARD_FNK0103F", "TFT_SPI_HOST=SPI3_HOST"] + _ARENA)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("TFT_SPI_HOST is now TFT_SPI_PORT", r.stderr)

    def test_build_flag_overrides_profile(self):
        # a pin and a backend of the profile, replaced by build flags
        r = _macros(["HAL_ESP", "BOARD_CYD2432S028R", "TFT_CS=7", "HAL_AUDIO_NULL"] + _ARENA)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("#define TFT_CS 7\n", r.stdout)
        self.assertIn("#define HAL_AUDIO_NULL", r.stdout)
        self.assertNotIn("HAL_AUDIO_ESP_DAC", r.stdout)

    def test_menu_style_default(self):
        styles = ("MENU_FLAT", "MENU_CYLINDER", "MENU_FOCUS", "MENU_FOCUS_HALF")
        hstx = ["HAL_RP2350", "BOARD_PICO2W_DVI"] + _DVI_ARENA
        for defines, style in ((hstx, "MENU_FOCUS"),
                               (["HAL_RP2350", "BOARD_FEATHER_RP2350"] + _DVI_ARENA, "MENU_FOCUS"),
                               (hstx + ["DVI_ROTATE=90"], "MENU_FLAT"),
                               (hstx + ["MENU_FLAT"], "MENU_FLAT"),
                               (hstx + ["MENU_CYLINDER"], "MENU_CYLINDER"),
                               (["HAL_RP2350", "BOARD_WAVESHARE_RP2350_PIZERO"] + _DVI_ARENA, "MENU_FLAT"),
                               (["HAL_ESP", "BOARD_FNK0103B"], "MENU_FLAT"),
                               (["HAL_ESP", "BOARD_FNK0103F"], "MENU_CYLINDER"),
                               (["HAL_ESP", "BOARD_FNK0103F", "MENU_FOCUS_HALF"], "MENU_FOCUS_HALF")):
            with self.subTest(defines=defines):
                r = _macros(defines + _ARENA)
                self.assertEqual(r.returncode, 0, r.stderr)
                defined = [s for s in styles if "#define %s " % s in r.stdout or "#define %s\n" % s in r.stdout]
                self.assertEqual(defined, [style])

    def test_default_backend_is_checked(self):
        # no profile (pins from config_local.h): the platform default
        # HAL_VIDEO_SPI_TFT still needs its pins
        r = _preprocess(_CONFIG, ["HAL_ESP", "USE_PIO_CONFIG"] + _ARENA)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("needs TFT_CS and TFT_DC", r.stderr)

    def test_cyd_nunchuk_replaces_the_controller(self):
        r = _macros(["HAL_ESP", "BOARD_CYD2432S028R", "NUNCHUCK_INPUT"] + _ARENA)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn("GALAGINO_CONTROLLER ", r.stdout)
        self.assertNotIn("#define GALAGINO_CONTROLLER\n", r.stdout)
        self.assertIn("#define NUNCHUCK_SDA 22\n", r.stdout)
        self.assertIn("#define NUNCHUCK_SCL 27\n", r.stdout)

    def test_fnk0104_nunchuk_shares_the_codec_bus(self):
        r = _macros(["HAL_ESP", "BOARD_FNK0104", "NUNCHUCK_INPUT"] + _ARENA)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn("#define GALAGINO_CONTROLLER\n", r.stdout)
        self.assertIn("#define NUNCHUCK_SDA 16\n", r.stdout)
        self.assertIn("#define NUNCHUCK_SCL 15\n", r.stdout)

    def test_dvi_profiles_pick_dvi_and_252_mhz(self):
        for board in ("BOARD_FEATHER_RP2350", "BOARD_PICO2W_DVI"):
            with self.subTest(board=board):
                r = _macros(["HAL_RP2350", board] + _ARENA + _DVI_ARENA)
                self.assertEqual(r.returncode, 0, r.stderr)
                self.assertIn("#define HAL_VIDEO_DVI_HSTX", r.stdout)
                self.assertIn("#define HAL_AUDIO_DVI", r.stdout)
                self.assertIn("#define GALAGINO_CLOCK_KHZ 252000\n", r.stdout)
                self.assertIn("#define DVI_SCALE 2\n", r.stdout)

    def test_pizero_picks_pio_dvi(self):
        r = _macros(["HAL_RP2350", "BOARD_WAVESHARE_RP2350_PIZERO"] + _ARENA + _DVI_ARENA)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("#define HAL_VIDEO_DVI_PIO", r.stdout)
        self.assertNotIn("#define HAL_VIDEO_DVI_HSTX", r.stdout)
        self.assertIn("#define HAL_AUDIO_DVI", r.stdout)
        self.assertIn("#define GALAGINO_CLOCK_KHZ 252000\n", r.stdout)
        self.assertIn("#define DVI_SCALE 2\n", r.stdout)

    def test_dvi_profile_falls_back_to_plain_dvi(self):
        # sinks that reject HDMI data islands: -D HAL_AUDIO_NULL, silent DVI
        r = _macros(["HAL_RP2350", "BOARD_PICO2W_DVI", "HAL_AUDIO_NULL"] + _ARENA + _DVI_ARENA)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn("#define HAL_AUDIO_DVI", r.stdout)

    def test_pico2w_dvi_nunchuk_on_gpio_20_21(self):
        base = ["HAL_RP2350", "BOARD_PICO2W_DVI"] + _ARENA + _DVI_ARENA
        r = _macros(base + ["NUNCHUCK_INPUT"])
        self.assertEqual(r.returncode, 0, r.stderr)
        # every frame: the default 100 ms adds 100-200 ms of lag
        self.assertIn("#define NUNCHUCK_UPDATE_MS 16\n", r.stdout)
        self.assertIn("#define NUNCHUCK_SDA 20\n", r.stdout)
        self.assertIn("#define NUNCHUCK_SCL 21\n", r.stdout)

        r = _macros(base + ["GALAGINO_CONTROLLER"])
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn("#define NUNCHUCK_INPUT", r.stdout)
        self.assertIn("#define GALAGINO_CONTROLLER_SDA 20\n", r.stdout)
        self.assertIn("#define GALAGINO_CONTROLLER_SCL 21\n", r.stdout)

        r = _macros(base + ["GPIO_BUTTONS"])
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertNotIn("#define NUNCHUCK_INPUT", r.stdout)
        self.assertNotIn("#define GALAGINO_CONTROLLER\n", r.stdout)

    def test_pico2w_dvi_bluetooth_pad_by_default(self):
        base = ["HAL_RP2350", "BOARD_PICO2W_DVI"] + _ARENA + _DVI_ARENA
        r = _macros(base)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("#define HAL_GAMEPAD_BT", r.stdout)
        self.assertNotIn("#define NUNCHUCK_INPUT", r.stdout)

        # a wired source replaces the pad
        for wired in ("NUNCHUCK_INPUT", "GALAGINO_CONTROLLER", "GPIO_BUTTONS"):
            r = _macros(base + [wired])
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertNotIn("#define HAL_GAMEPAD_BT", r.stdout)

    def test_usbup_flips_the_panel(self):
        r = _macros(["HAL_ESP", "BOARD_FNK0103B", "BOARD_USBUP"] + _ARENA)
        self.assertNotIn("#define TFT_VFLIP", r.stdout)


if __name__ == "__main__":
    unittest.main()
