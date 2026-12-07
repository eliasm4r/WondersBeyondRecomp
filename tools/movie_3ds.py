import re
import struct
import subprocess
import sys
from pathlib import Path

FPS = 30


def main():
    log, dump, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    out.mkdir(parents=True, exist_ok=True)
    rate = struct.unpack("<I", (dump / "audio.wav").read_bytes()[24:28])[0]
    text = log.read_text(errors="replace")
    pattern = r"movie dump (\S+) (\d+)x(\d+) starts at audio frame (\d+)\n.*?movie dump ends at audio frame (\d+) after (\d+) pictures"
    for name, width, height, first, last, pictures in re.findall(pattern, text, re.S):
        audio_seconds = (int(last) - int(first)) / rate
        video_seconds = int(pictures) / FPS
        subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
                        "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{width}x{height}", "-r", str(FPS), "-i", str(dump / f"{name}.yuv"),
                        "-ss", str(int(first) / rate), "-t", str(audio_seconds), "-i", str(dump / "audio.wav"),
                        "-map", "0:v", "-map", "1:a", "-vf", f"scale={int(width) // 2}:{int(height) // 2}",
                        "-c:v", "mpeg1video", "-b:v", "1500k", "-maxrate", "2500k", "-bufsize", "1835k", "-bf", "0", "-g", str(FPS),
                        "-af", f"asetrate={round(rate * audio_seconds / video_seconds)},aresample={rate}",
                        "-c:a", "mp2", "-b:a", "128k", "-f", "mpeg", str(out / f"{name}.mpg")], check=True)
        print(f"{name}: {pictures} pictures, {audio_seconds:.2f} s of sound fitted to {video_seconds:.2f} s")


if __name__ == "__main__":
    main()
