"""UTA-0537: two developer scripts refuse bad input with their own message
instead of misbehaving. Run: python3 -I -B tests/scripts/input_checks_test.py"""

import contextlib
import importlib.util
import io
import sys
import tempfile
import types
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True


def load(name, path, extra_path=None):
    if extra_path:
        sys.path.insert(0, str(extra_path))
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


# tile-questions draws with Pillow; the decoder under test does not. A stub
# keeps this test runnable where Pillow is not installed.
sys.modules.setdefault("PIL", types.SimpleNamespace(Image=None))
tiles = load("tile_questions", ROOT / "scripts" / "tile-questions.py")
record = load("ut_record", ROOT / "tools" / "ut-record" / "ut-record.py", ROOT / "tools" / "ut-record")

# Sixty-four zeros as one LZ4 block: tests/unit/BundleTextureTest.cpp's
# LZ4_ZEROS_64, the same bytes.
ZEROS_64 = bytes([0x1F, 0x00, 0x01, 0x00, 0x27, 0x50, 0x00, 0x00, 0x00, 0x00, 0x00])


class Lz4Block(unittest.TestCase):
    def test_a_good_block_decodes(self):
        self.assertEqual(tiles.lz4_block(ZEROS_64, 64), bytes(64))

    def test_truncated_input_is_a_value_error(self):
        for cut in range(1, len(ZEROS_64)):
            with self.subTest(cut=cut), self.assertRaises(ValueError):
                tiles.lz4_block(ZEROS_64[:cut], 64)

    def test_a_block_that_overruns_its_size_stops_there(self):
        # A match of 4 + 15 + 255 * 4000 bytes from five input bytes and a few
        # thousand 255s: refused once it passes the size, not after growing.
        long_match = bytes([0x1F, 0x00, 0x01, 0x00]) + bytes([255]) * 4000 + bytes([0])
        with self.assertRaisesRegex(ValueError, "more than"):
            tiles.lz4_block(long_match, 64)


class RunNames(unittest.TestCase):
    def runs(self, text):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "runs.txt"
            path.write_text(text)
            return record.read_runs(path)

    def refused(self, text):
        with self.assertRaises(SystemExit):
            self.runs(text)

    def test_a_plain_run_reads(self):
        runs = self.runs("run walk DM-Deck16][ 1 2 3 0\n0 W\nend 1\n")
        self.assertEqual([run.name for run in runs], ["walk"])

    def test_a_run_name_that_is_a_path_is_refused(self):
        for name in ("../walk", "a/b", "..", "a\\b"):
            with self.subTest(name=name):
                self.refused(f"run {name} DM-Deck16 1 2 3 0\n0 W\nend 1\n")

    def test_a_semicolon_or_query_in_a_map_name_is_refused(self):
        for map_name in ("DM-A;B", "DM-A?game=x"):
            with self.subTest(map_name=map_name):
                self.refused(f"run walk {map_name} 1 2 3 0\n0 W\nend 1\n")

    def test_a_semicolon_in_a_directive_is_refused(self):
        self.refused("run walk DM-Deck16 1 2 3 0\nweapon a;b\n0 W\nend 1\n")

    def test_a_directive_without_what_it_acts_on_is_refused(self):
        for directive in ("switch Botpack.ripper", "give Botpack.Enforcer", "incoming Botpack.rocketmk2", "side 40"):
            with self.subTest(directive=directive):
                self.refused(f"run walk DM-Deck16 1 2 3 0\n{directive}\n0 W\nend 1\n")

    def test_a_directive_with_what_it_acts_on_is_read(self):
        text = "run walk DM-Deck16 1 2 3 0\nswitch a\nweapon b\nside 40\ntarget 400\n0 W\nend 1\n"
        self.assertEqual(len(self.runs(text)), 1)

    def test_a_malformed_number_is_refused_naming_its_line(self):
        # UTA-0556: a message with the file and line, not a traceback.
        for text in ("run walk DM-A 1 x 3 0\n0 W\nend 1\n", "run walk DM-A 1 2 3 0\naim up\n0 W\nend 1\n",
                     "run walk DM-A 1 2 3 0\nnow W\nend 1\n", "run walk DM-A 1 2 3 0\n0 W\nend soon\n",
                     "run walk DM-A 1 2 3 0\n0 W\nend\n"):
            with self.subTest(text=text):
                err = io.StringIO()
                with contextlib.redirect_stderr(err):
                    try:
                        self.runs(text)
                    except SystemExit:
                        pass
                    except Exception as e:  # noqa: BLE001 - the defect is any traceback
                        self.fail(f"a traceback, not a message: {e!r}")
                    else:
                        self.fail("not refused")
                self.assertIn("runs.txt:", err.getvalue())


if __name__ == "__main__":
    unittest.main()
