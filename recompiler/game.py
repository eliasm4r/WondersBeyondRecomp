import os
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_GAME = "pokepark2"
# The versions of the game this project is for. Everything about the European one is in the usual places; what another one has of its own is
# in a folder with its name in game/, and its translated code in build/<game>-<version>.
VERSIONS = ("eur", "usa")


def id_of_folder(folder):
    """The six letters of the disc whose data is in the folder, or None."""
    try:
        with open(folder / "sys" / "boot.bin", "rb") as file:
            found = file.read(6).decode("ascii", "replace")
    except OSError:
        return None
    return found if (folder / "sys" / "main.dol").is_file() and (folder / "files").is_dir() else None


class Game:
    def __init__(self, key, version="eur"):
        if version not in VERSIONS:
            raise SystemExit(f"There is no version {version} of the game here, only {' and '.join(VERSIONS)}")
        self.key = key
        self.version = version
        self.folder = ROOT / "game"
        own = self.folder if version == "eur" else self.folder / version
        config = tomllib.loads((own / "game.toml").read_text(encoding="utf-8"))
        self.name = config["name"]
        self.id = config["id"]
        self.executable = config["executable"]
        self.sdk = config.get("sdk", {})
        self.disc = self.folder / config["disc"]
        # Where the game data of this version belongs. Data of the right disc is also used from "extracted", the only folder up to 1.0.
        self.own_extracted = self.folder / ("extracted" if version == "eur" else f"extracted-{version}")
        places = (self.own_extracted, self.folder / "extracted", self.folder / f"extracted-{version}")
        self.extracted = next((folder for folder in places if id_of_folder(folder) == self.id), self.own_extracted)
        self.dol = self.extracted / "sys" / "main.dol"
        self.compressed_modules = self.extracted / "files" / "rel"
        self.analysis = own / "analysis"
        self.resources = self.folder / "res"
        self.symbol_map = ROOT / "reference" / "symbols" / f"{self.id}.map"
        self.build = ROOT / "build" / (key if version == "eur" else f"{key}-{version}")
        self.modules = self.build / "rel"
        self.elf = self.build / "elf"
        self.dolphin_symbols = self.build / "symbols" / "dolphin_symbols.csv"
        self.module_targets = self.build / "symbols" / "module_targets.csv"
        self.dol_code = self.build / "generated" / "dol"
        self.module_code = self.build / "generated" / "modules"
        self.dsp_code = self.build / "generated" / "dsp"


def load():
    return Game(os.environ.get("WP_GAME", DEFAULT_GAME), os.environ.get("WP_GAME_VERSION", "eur"))
