import http.server
import sys
import tempfile
import threading
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "installer"))

import steps
from texts import TEXTS


class CutConnection(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Length", "100")
        self.end_headers()
        self.wfile.write(b"x" * 10)

    def log_message(self, *arguments):
        pass


class StepsTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.install = steps.Install(self.root, "", self.root, False, TEXTS, lambda kind, value: None, menu=False)

    def write(self, name, text="x"):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        return path

    def bundle(self, files):
        self.write(steps.SOURCES)
        with zipfile.ZipFile(self.root / steps.SOURCES, "w") as archive:
            for name, text in files.items():
                archive.writestr(name, text)

    def test_a_cut_download_is_an_error_that_is_tried_again(self):
        server = http.server.HTTPServer(("127.0.0.1", 0), CutConnection)
        self.addCleanup(server.server_close)
        threading.Thread(target=server.handle_request, daemon=True).start()
        tool = {"url": f"http://127.0.0.1:{server.server_port}/tool", "megabytes": 1}
        with self.assertRaises(OSError):
            self.install.fetch(tool, self.root / "tool.part", lambda part: None, None)

    def test_the_disc_decides_the_version_of_the_game(self):
        for disc, version in (("S2LP01", "eur"), ("S2LE01", "usa")):
            self.write("game/extracted/sys/boot.bin", disc)
            self.install.identify_disc(None)
            self.assertEqual(self.install.environment["WP_GAME_VERSION"], version)

    def test_another_disc_is_refused_and_removed(self):
        self.write("game/extracted/sys/boot.bin", "S2LJ01")
        with self.assertRaises(steps.Failure):
            self.install.identify_disc(None)
        self.assertFalse((self.root / "game" / "extracted").exists())

    def test_an_update_leaves_unchanged_sources_alone(self):
        self.bundle({"same.h": "same", "changed.h": "new"})
        same = self.write("same.h", "same")
        changed = self.write("changed.h", "old")
        before = same.stat().st_mtime_ns
        self.install.copy_sources(lambda part: None)
        self.assertEqual(same.stat().st_mtime_ns, before)
        self.assertEqual(changed.read_text(), "new")

    def test_an_interrupted_extraction_does_not_count(self):
        self.write("game/extracted/sys/main.dol")
        self.assertTrue(steps.game_extracted(self.root))
        self.write(steps.EXTRACTING)
        self.assertFalse(steps.game_extracted(self.root))

    def test_built_needs_the_same_sources_and_every_program(self):
        self.bundle({"a": "a"})
        self.write(steps.BUILT_FROM, steps.sources_digest(self.root))
        self.assertFalse(steps.built_from_these(self.root))
        for name in steps.BUILT_FILES:
            self.write(name)
        self.assertTrue(steps.built_from_these(self.root))
        self.bundle({"a": "b"})
        self.assertFalse(steps.built_from_these(self.root))


if __name__ == "__main__":
    unittest.main()
