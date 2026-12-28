import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "installer"))

import switch
from texts import TEXTS


class SwitchCard(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        for name in ("sys/boot.bin", "files/data.arc"):
            file = self.root / "game" / "extracted" / name
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(name.encode())
        self.build = switch.SwitchBuild(self.root, "", self.root, 1, TEXTS, lambda kind, value: None)
        self.build.program_file = self.root / "new.nro"
        self.build.program_file.write_bytes(b"new")
        self.card = switch.card_folder(self.root, 1) / "switch" / "WBrecomp"

    def tearDown(self):
        self.temporary.cleanup()

    def test_card_holds_program_and_data(self):
        self.build.fill_card(None)
        self.assertEqual((self.card / "new.nro").read_bytes(), b"new")
        self.assertEqual((self.card / "game" / "extracted" / "files" / "data.arc").read_bytes(), b"files/data.arc")

    def test_new_build_keeps_saves_and_pc_data(self):
        self.build.fill_card(None)
        save = self.card / "game" / "nand" / "save"
        save.parent.mkdir()
        save.write_bytes(b"save")
        (self.card / "old.nro").write_bytes(b"old")
        self.build.fill_card(None)
        self.assertEqual(save.read_bytes(), b"save")
        self.assertEqual([file.name for file in self.card.glob("*.nro")], ["new.nro"])
        self.assertTrue((self.root / "game" / "extracted" / "sys" / "boot.bin").is_file())


if __name__ == "__main__":
    unittest.main()
