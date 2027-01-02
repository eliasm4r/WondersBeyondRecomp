"""The Vulkan shaders in compiled form, so that a Switch 2 or Linux build does not need a shader compiler.

After a change to the shaders, build once with WP_GLSLC and pack the result again:
    python3 tools/ready_shaders.py <build folder>/engine/vk_shaders
switch_build.py refuses an archive that was made from other shaders than the ones in the source.
"""
import hashlib
import io
import sys
import tarfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCES = ROOT / "engine" / "src" / "gpu" / "vk_shaders"
LIST = ROOT / "engine" / "cmake" / "vulkan.cmake"
EFFECTS = ROOT / "engine" / "src" / "gpu" / "gx_effects_shader.h"
ARCHIVE = SOURCES / "ready.tar.xz"
STAMP = "made-from.sha256"


def made_from():
    """Stands for the shader sources and the way they are compiled; the same with Windows line endings."""
    value = hashlib.sha256()
    for file in [LIST, EFFECTS] + sorted(file for file in SOURCES.iterdir() if file != ARCHIVE):
        value.update(file.name.encode() + b"\0" + hashlib.sha256(file.read_bytes().replace(b"\r\n", b"\n")).digest())
    return value.hexdigest()


def pack(folder):
    files = {file.name: file.read_bytes() for file in sorted(Path(folder).glob("vk_*.inc")) if file.name != "vk_sized_shaders.inc"}
    if not files:
        sys.exit(f"No compiled shaders in {folder}")
    files[STAMP] = made_from().encode()
    with tarfile.open(ARCHIVE, "w:xz", preset=9) as archive:
        for name, content in files.items():
            entry = tarfile.TarInfo(name)
            entry.size = len(content)
            archive.addfile(entry, io.BytesIO(content))
    print(f"{len(files) - 1} shaders, {ARCHIVE.stat().st_size / 1e6:.1f} MB: {ARCHIVE}")


def unpack(folder):
    """Puts the shaders into the folder. False when they do not belong to the shaders in the source."""
    folder = Path(folder)
    state = made_from()
    stamp = folder / STAMP
    if stamp.is_file() and stamp.read_text() == state:
        return True
    if not ARCHIVE.is_file():
        return False
    with tarfile.open(ARCHIVE, "r:xz") as archive:
        content = {entry.name: archive.extractfile(entry).read() for entry in archive if entry.isfile()}
    if content.pop(STAMP, b"").decode() != state:
        return False
    folder.mkdir(parents=True, exist_ok=True)
    for name, data in content.items():
        (folder / Path(name).name).write_bytes(data)
    stamp.write_text(state)
    return True


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    pack(sys.argv[1])
