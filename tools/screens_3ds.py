import math
import random
import re
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "recompiler"))
import disc_pictures as disc
import lz11

FONT = ROOT / "third_party" / "fonts" / "nunito" / "Nunito-Black.ttf"
SCALE = 4
WIDTH, HEIGHT = 320 * SCALE, 240 * SCALE
SMOOTH = Image.LANCZOS
OPAQUE, MASKED, SHAPE = 0, 1, 2
INK = (92, 52, 24)
RED = (206, 44, 28)
SHADOW = (26, 18, 52)
LANGUAGES = {"en": "En", "fr": "Fr", "de": "Ge", "it": "It", "es": "Sp"}
WORDS = {
    "en": ("Press", "Skip", "Loading...", "Berries", "Friends", "Next goal", "Pad", "Photo"),
    "fr": ("Appuie sur", "Passer", "Chargement...", "Baies", "Amis", "Prochain objectif", "Carnet", "Photo"),
    "de": ("Drücke", "Weiter", "Lädt...", "Beeren", "Freunde", "Nächstes Ziel", "Pad", "Foto"),
    "it": ("Premi", "Salta", "Caricamento...", "Bacche", "Amici", "Obiettivo", "Pad", "Foto"),
    "es": ("Pulsa", "Saltar", "Cargando...", "Bayas", "Amigos", "Objetivo", "Pad", "Foto"),
}
HEROES = (("tepig", "03", "13", 252.7, 165.3, 150.0), ("snivy", "02", "12", 65.1, 176.9, 125.2),
          ("pikachu", "00", "10", 108.2, 168.4, 142.8), ("oshawott", "01", "11", 197.2, 175.1, 133.7))
RUNNERS = (("pika", "Pika", 8, 75, 6), ("miju", "Miju", 7, 51, 0), ("tsuta", "Tsuta", 0, 41, 0), ("poka", "Poka", 1, 62, 0))


class Disc:
    def __init__(self, files):
        self.files = files
        self.archives = {}

    def archive(self, name):
        if name not in self.archives:
            self.archives[name] = disc.archive_files(self.files / name)
        return self.archives[name]

    def picture(self, archive, name):
        return disc.picture(self.archive(f"Archive/{archive}.dac")[name + ".tpl"])

    def scenery(self, archive, name):
        data = (self.files / archive).read_bytes()
        data = lz11.decompress(data) if data[0] == 0x11 else data
        at = data.find(b"TEX0")
        while at >= 0:
            start, label = struct.unpack_from(">2I", data, at + 0x10)
            width, height, kind = struct.unpack_from(">HHI", data, at + 0x1C)
            text = at + label
            if data[text:data.index(b"\0", text)].decode("latin1") == name:
                head = struct.pack(">5I", disc.PICTURE_MAGIC, 1, 12, 20, 0) + struct.pack(">HHII", height, width, kind, 32)
                return disc.picture(head + data[at + start:at + start + width * height * 2])
            at = data.find(b"TEX0", at + 4)
        raise KeyError(name)

    def messages(self, code, name):
        data = self.archive(f"Archive/ResidentMessage_{code}.dac")[name + ".msbt"]
        sections, at = {}, 32
        while at < len(data):
            size = struct.unpack_from(">I", data, at + 4)[0]
            sections[data[at:at + 4]] = data[at + 16:at + 16 + size]
            at += 16 + (size + 15) // 16 * 16
        texts, labels = sections[b"TXT2"], sections[b"LBL1"]
        count = struct.unpack_from(">I", texts)[0]
        starts = struct.unpack_from(f">{count}I", texts, 4) + (len(texts),)
        found = {}
        for i in range(struct.unpack_from(">I", labels)[0]):
            entries, at = struct.unpack_from(">2I", labels, 4 + 8 * i)
            for _ in range(entries):
                size = labels[at]
                index = struct.unpack_from(">I", labels, at + 1 + size)[0]
                found[labels[at + 1:at + 1 + size].decode()] = text_parts(texts[starts[index]:starts[index + 1]])
                at += 5 + size
        return found


def text_parts(raw):
    parts, colored, at = [], False, 0
    while at + 1 < len(raw):
        unit = struct.unpack_from(">H", raw, at)[0]
        at += 2
        if unit == 0:
            break
        if unit == 0x0E:
            group, kind, size = struct.unpack_from(">3H", raw, at)
            if (group, kind) == (0, 3):
                colored = raw[at + 6:at + 6 + size] != b"\0\0"
            at += 6 + size
            continue
        parts.append((chr(unit), colored))
    return parts


def font(size):
    return ImageFont.truetype(str(FONT), round(size))


def fit(image, width=None, height=None):
    k = width / image.width if width else height / image.height
    return image.resize((max(1, round(image.width * k)), max(1, round(image.height * k))), SMOOTH)


def gradient(width, height, stops):
    rows = np.linspace(0, 1, height)
    band = np.stack([np.interp(rows, [s[0] for s in stops], [s[1][c] for s in stops]) for c in range(3)], 1)
    return Image.fromarray(np.repeat(band[:, None], width, 1).astype(np.uint8))


def drop(canvas, image, x, y, down=0, blur=0, strength=110):
    if blur:
        pad = blur * 3
        shade = Image.new("L", (image.width + 2 * pad, image.height + 2 * pad))
        shade.paste(image.getchannel("A").point(lambda v: v * strength // 255), (pad, pad))
        canvas.paste((20, 12, 40), (round(x - pad), round(y - pad + down)), shade.filter(ImageFilter.GaussianBlur(blur)))
    canvas.paste(image, (round(x), round(y)), image)


def centered(canvas, image, x, y, **shade):
    drop(canvas, image, x - image.width / 2, y - image.height / 2, **shade)


def word(text, size, bottom=(255, 240, 200), edge=(92, 44, 14), stroke=12, top=(255, 255, 255)):
    face = font(size)
    box = ImageDraw.Draw(Image.new("L", (1, 1))).textbbox((0, 0), text, font=face, stroke_width=stroke)
    width, height = round(box[2] - box[0]) + 8, round(box[3] - box[1]) + 8
    result = Image.new("RGBA", (width, height), edge + (0,))
    ImageDraw.Draw(result).text((4 - box[0], 4 - box[1]), text, font=face, fill=edge + (255,), stroke_width=stroke, stroke_fill=edge + (255,))
    ink = Image.new("L", (width, height))
    ImageDraw.Draw(ink).text((4 - box[0], 4 - box[1]), text, font=face, fill=255)
    result.paste(gradient(width, height, [(0, top), (0.35, top), (1, bottom)]), (0, 0), ink)
    return result


def narrow(text, size, limit, **style):
    result = word(text, size, **style)
    while result.width > limit and size > 20:
        size -= 1
        result = word(text, size, **style)
    return result


def beside(images, gap):
    result = Image.new("RGBA", (sum(i.width for i in images) + gap * (len(images) - 1), max(i.height for i in images)))
    x = 0
    for image in images:
        result.paste(image, (x, (result.height - image.height) // 2), image)
        x += image.width + gap
    return result


class Painter:
    def __init__(self, files):
        self.disc = Disc(files)
        button = self.disc.picture("MenuAttraction", "AtAButton00")
        plate = Image.new("RGBA", button.size)
        ImageDraw.Draw(plate).ellipse((2, 2, button.width - 3, button.height - 3), fill=(240, 240, 244, 255))
        self.button = Image.alpha_composite(plate, button)

    def hero(self, color, mask):
        image = self.disc.picture("MenuColosseum", "CmChara" + color)
        shape = self.disc.picture("MenuColosseum", "CmChara" + mask).convert("L")
        image = image.resize((image.width * SCALE, image.height * SCALE), SMOOTH)
        image.putalpha(shape.resize(image.size, SMOOTH).filter(ImageFilter.MinFilter(3)))
        return fit(image.crop(image.getbbox()), height=800)

    def title_scene(self):
        sky = fit(self.disc.scenery("Field/Fd0801Res.dac", "Fd0101SkyA").convert("RGB"), height=980)
        canvas = Image.new("RGB", (WIDTH, HEIGHT), (70, 170, 220))
        canvas.paste(sky.crop((1330, 0, 1330 + WIDTH, 980)), (0, -190))
        rainbow = fit(self.disc.picture("MenuStartMenu", "TitleRainbow"), width=1180)
        rainbow.putalpha(rainbow.getchannel("A").point(lambda v: int(v * 0.85)))
        canvas.paste(rainbow, (50, 551 - rainbow.height // 2), rainbow)
        self.meadow(canvas)
        shade = Image.new("L", (WIDTH, HEIGHT))
        ImageDraw.Draw(shade).ellipse((800, 872, 1240, 924), fill=120)
        canvas.paste((24, 84, 34), (0, 0), shade.filter(ImageFilter.GaussianBlur(12)))
        art = {name: self.hero(color, mask) for name, color, mask, *_ in HEROES}
        body = art["pikachu"]
        cut = Image.new("L", body.size)
        ImageDraw.Draw(cut).polygon([(0, 200), (399, 200), (401, 500), (411, 504), (386, 560), (352, 622), (334, 690), (0, 720)], fill=255)
        tail = body.copy()
        tail.putalpha(ImageChops.multiply(body.getchannel("A"), cut.filter(ImageFilter.MaxFilter(5))))
        body = body.copy()
        body.putalpha(ImageChops.multiply(body.getchannel("A"), ImageChops.invert(cut)))
        places = {name: place for name, _, _, *place in HEROES}
        for name, image in (("tepig", art["tepig"]), ("pikachu", tail), ("snivy", art["snivy"]), ("pikachu", body), ("oshawott", art["oshawott"])):
            x, y, height = places[name]
            centered(canvas, fit(image, height=height * SCALE), x * SCALE, y * SCALE)
        return canvas

    def meadow(self, canvas):
        random.seed(3)
        draw = ImageDraw.Draw(canvas)

        def ridge(x, base, swell, waves):
            return base + swell * math.sin(x / WIDTH * waves + 1)

        def ground(base, swell, waves, shift):
            shape = Image.new("L", (WIDTH, HEIGHT))
            line = [(x, ridge(x + shift, base, swell, waves)) for x in range(0, WIDTH + 9, 8)]
            ImageDraw.Draw(shape).polygon([(0, HEIGHT)] + line + [(WIDTH, HEIGHT)], fill=255)
            return shape

        canvas.paste((86, 170, 130), (0, 0), ground(735, 34, 7, 0))
        for x in range(-20, WIDTH + 40, 46):
            y, r = ridge(x, 735, 34, 7), random.randint(26, 44)
            draw.ellipse((x - r, y - r * 1.3, x + r, y + r), fill=(62, 148, 104))
            draw.ellipse((x - r * 0.75, y - r * 1.25, x + r * 0.45, y + r * 0.2), fill=(92, 178, 120))
        canvas.paste(gradient(WIDTH, HEIGHT, [(0, (128, 206, 84)), (0.8, (128, 206, 84)), (1, (96, 186, 70))]), (0, 0), ground(800, 26, 4, 300))
        canvas.paste(gradient(WIDTH, HEIGHT, [(0, (92, 190, 66)), (0.88, (92, 190, 66)), (1, (52, 150, 52))]), (0, 0), ground(868, 20, 5, 0))
        flower = self.disc.picture("MenuField", "PauseKeyObj00").crop((136, 0, 174, 41))
        for x, y, size in ((26, 842, 44), (596, 846, 40), (1236, 850, 46), (1130, 930, 56), (1000, 905, 40), (18, 925, 58), (1262, 925, 50)):
            centered(canvas, fit(flower, height=size), x, y, down=4, blur=4, strength=70)

    def title(self, scene, words):
        canvas = scene.copy()
        prompt = beside([word(words[0], 104, edge=(16, 56, 150)), fit(self.button, height=150)], 22)
        centered(canvas, fit(prompt, height=150), 640, 130, down=8, blur=8)
        return canvas

    def night(self):
        canvas = gradient(WIDTH, HEIGHT, [(0, (33, 58, 122)), (0.74, (33, 58, 122)), (0.76, (12, 18, 54)), (1, (12, 18, 54))])
        draw = ImageDraw.Draw(canvas)
        random.seed(4)
        for _ in range(46):
            x, y, r = random.randrange(WIDTH), random.randrange(680), random.choice((3, 4, 6))
            draw.ellipse((x - r, y - r, x + r, y + r), fill=(150, 190, 255))
        return canvas

    def book(self, words):
        leather = gradient(WIDTH, HEIGHT, [(0, (126, 74, 40)), (1, (92, 50, 26))])
        grain = Image.fromarray(np.random.default_rng(3).integers(0, 255, (240, 320), np.uint8)).resize((WIDTH, HEIGHT), Image.BICUBIC)
        canvas = Image.fromarray(np.clip(np.asarray(leather).astype(int) + ((np.asarray(grain).astype(int) - 128) // 14)[:, :, None], 0, 255).astype(np.uint8))
        draw = ImageDraw.Draw(canvas)
        draw.rectangle((0, 0, WIDTH - 1, HEIGHT - 1), outline=(40, 128, 56), width=18)
        draw.rectangle((18, 18, WIDTH - 19, HEIGHT - 19), outline=(24, 84, 38), width=5)
        for x in range(44, WIDTH - 44, 34):
            for y in (36, HEIGHT - 37):
                draw.line((x, y, x + 18, y), fill=(214, 164, 104), width=5)
        for y in range(44, HEIGHT - 44, 34):
            for x in (36, WIDTH - 37):
                draw.line((x, y, x, y + 18), fill=(214, 164, 104), width=5)
        page = self.disc.picture("MenuField", "PauseTopBg")
        drop(canvas, page.resize((560, 850), SMOOTH), 62, 56, down=10, blur=8)
        drop(canvas, page.resize((580, 560), SMOOTH), 642, 56, down=10, blur=8)
        draw = ImageDraw.Draw(canvas)
        for y, icon, label in ((86, self.disc.picture("MenuCommon", "NutIcon"), words[3]), (176, self.disc.picture("MenuField", "FriendIcon00"), words[4])):
            draw.rounded_rectangle((672, y, 1192, y + 76), 20, fill=(238, 218, 184))
            icon = fit(icon.crop(icon.getbbox()), height=62)
            drop(canvas, icon, 716 - icon.width / 2, y + 7)
            size = 44
            while font(size).getlength(label) > 220:
                size -= 1
            draw.text((764, y + 38), label, font=font(size), fill=INK, anchor="lm")
        draw.text((676, 296), words[5], font=font(46), fill=(200, 60, 30), anchor="lm")
        for y, plate, icon, label, edge in ((640, "ListBg03", "PauseTopListIcon00", words[6], (96, 30, 10)), (776, "ListBg04", "PauseTopListIcon04", words[7], (30, 84, 20))):
            drop(canvas, self.disc.picture("MenuStartMenu", plate).resize((574, 126), SMOOTH), 646, y, down=6, blur=5)
            image = fit(self.disc.picture("MenuField", icon), height=83)
            drop(canvas, image, 676, y + 63 - image.height / 2 - 2)
            text = narrow(label, 56, 400, edge=edge, stroke=6)
            drop(canvas, text, 692 + image.width, y + 60 - text.height / 2)
        corner = fit(self.disc.picture("MenuField", "PauseTopBookKanagu"), width=120)
        for turn, (x, y) in enumerate(((0, 0), (0, HEIGHT - corner.height), (WIDTH - 120, HEIGHT - corner.height), (WIDTH - 120, 0))):
            drop(canvas, corner.rotate(90 * turn, expand=True), x, y, down=3, blur=4)
        return canvas

    def zone(self, book, name):
        canvas = book.copy()
        centered(canvas, fit(self.disc.picture("MenuStartMenu", "Bg04"), width=530), 342, 128, down=5, blur=5)
        centered(canvas, narrow(name, 44, 420, bottom=(225, 238, 255), edge=(10, 50, 150), stroke=6), 342, 125)
        return canvas

    def goal(self, book, parts):
        canvas = book.copy()
        draw = ImageDraw.Draw(canvas)
        words, current = [], []
        for char, colored in parts + [(" ", False)]:
            if char.isspace():
                if current:
                    words.append(current)
                current = []
            else:
                current.append((char, colored))
        size = 48
        while size > 24:
            face, step = font(size), size * 1.2
            lines, used = [[]], 0
            for item in words:
                width = face.getlength("".join(c for c, _ in item))
                if used and used + width > 520:
                    lines.append([])
                    used = 0
                lines[-1].append(item)
                used += width + face.getlength(" ")
            if len(lines) * step <= 260 and all(face.getlength("".join(c for c, _ in w)) <= 520 for w in words):
                break
            size -= 1
        y = 338 + size / 2
        for line in lines:
            x = 676
            for item in line:
                for colored, run in runs(item):
                    draw.text((x, y), run, font=face, fill=RED if colored else INK, anchor="lm")
                    x += face.getlength(run)
                x += face.getlength(" ")
            y += step
        return canvas

    def dusk(self, words):
        canvas = gradient(WIDTH, HEIGHT, [(0, (22, 26, 78)), (0.4, (84, 62, 138)), (0.68, (226, 120, 120)), (0.85, (255, 196, 128)), (1, (255, 214, 150))])
        draw = ImageDraw.Draw(canvas)
        random.seed(8)
        for _ in range(60):
            x, y, r = random.randrange(WIDTH), random.randrange(430), random.choice((2, 3, 4))
            draw.ellipse((x - r, y - r, x + r, y + r), fill=(236, 232, 255))
        glow = Image.new("L", (WIDTH, HEIGHT))
        ImageDraw.Draw(glow).ellipse((340, 250, 940, 850), fill=200)
        canvas.paste((255, 236, 180), (0, 0), glow.filter(ImageFilter.GaussianBlur(75)))
        draw = ImageDraw.Draw(canvas)
        draw.ellipse((480, 390, 800, 710), fill=(255, 244, 206))
        for j, (color, base) in enumerate((((120, 64, 110), 650), ((58, 34, 82), 705), (SHADOW, 770))):
            line = [(x, base + 26 * math.sin(x / WIDTH * 5.2 + j * 2.1)) for x in range(0, WIDTH + 9, 8)]
            draw.polygon([(0, HEIGHT)] + line + [(WIDTH, HEIGHT)], fill=color)
        plain = canvas.copy()
        prompt = beside([word(words[1], 64, bottom=(255, 255, 255), edge=SHADOW, stroke=8), fit(self.button, height=96)], 22)
        centered(canvas, prompt, 640, 885)
        return plain, canvas


    def runners(self):
        files = self.disc.archive("Archive/MenuCheckData.dac")
        kinds = []
        for key, name, model, height, nearer in RUNNERS:
            steps = [self.disc.picture("MenuCheckData", n[:-4]) for n in sorted(files) if re.fullmatch(rf"Run{name}\d\d\.tpl", n)]
            boxes = [step.getchannel("A").getbbox() for step in steps]
            box = min(b[0] for b in boxes), min(b[1] for b in boxes), max(b[2] for b in boxes), max(b[3] for b in boxes)
            k = height / (boxes[model][3] - boxes[model][1])
            size = round((box[2] - box[0]) * k), round((box[3] - box[1]) * k)
            kinds.append((key, [step.crop(box).resize(size, SMOOTH) for step in steps], size, nearer))
        gap = (WIDTH / SCALE - 12 - sum(size[0] for _, _, size, _ in kinds)) / (len(kinds) - 1)
        found, x = {}, 6
        for key, steps, (width, height), nearer in kinds:
            ground = 770 / SCALE + 6.5 * math.sin((x + width / 2) / (WIDTH / SCALE) * 5.2 + 4.2) + 2.5 + nearer
            for i, step in enumerate(steps):
                found[f"run_{key}{i:02}"] = (round(x), round(ground - height), step, SHAPE)
            x += width + gap
        return found


def runs(item):
    result = []
    for char, colored in item:
        if result and result[-1][0] == colored:
            result[-1][1] += char
        else:
            result.append([colored, char])
    return result


def packed_colors(image):
    p = np.asarray(image.convert("RGB")).astype(np.uint16)
    return ((p[..., 0] >> 3) << 11 | (p[..., 1] >> 2) << 5 | p[..., 2] >> 3).astype("<u2").tobytes()


def indexed_colors(image):
    """The picture as the game keeps small ones: 8x8 tiles of 4-bit indices, then 16 RGB5A3 colors."""
    image = image.quantize(16, Image.Quantize.FASTOCTREE)
    p = np.asarray(image)
    tiles = p.reshape(p.shape[0] // 8, 8, p.shape[1] // 8, 8).swapaxes(1, 2).reshape(-1)
    colors = np.reshape(image.getpalette("RGBA"), (-1, 4)).tolist()
    colors += [(0, 0, 0, 0)] * (16 - len(colors))
    words = [0x8000 | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3 if a > 0xEF else (a >> 5) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | b >> 4 for r, g, b, a in colors]
    return (tiles[::2] << 4 | tiles[1::2]).astype(np.uint8).tobytes() + struct.pack(">16H", *words)


def write_pack(path, entries):
    head, body = [], b""
    start = 8 + 32 * len(entries)
    for name, (x, y, image, kind) in entries.items():
        data = b"" if kind == SHAPE else packed_colors(image)
        if kind != OPAQUE:
            data += image.getchannel("A").tobytes()
        data += b"\0" * (-len(data) % 4)
        head.append(struct.pack("<16s4hII", name.encode(), x, y, image.width, image.height, kind, start + len(body)))
        body += data
    path.write_bytes(b"PP2S" + struct.pack("<I", len(entries)) + b"".join(head) + body)


def small(image):
    return image.resize((image.width // SCALE, image.height // SCALE), SMOOTH)


def make(painter, scene, language, out):
    words = WORDS[language]
    entries = {}
    whole = lambda image: (0, 0, small(image).convert("RGB"), OPAQUE)
    entries["title"] = whole(painter.title(scene, words))
    entries["night"] = whole(painter.night())
    book = painter.book(words)
    entries["book"] = whole(book)
    plain, skip = painter.dusk(words)
    entries["dusk"], entries["dusk_skip"] = whole(plain), whole(skip)
    for name, parts in sorted(painter.disc.messages(LANGUAGES[language], "PlaceName").items()):
        text = "".join(c for c, _ in parts).replace("\n", " ").strip()
        if text:
            entries[name] = (18, 19, small(painter.zone(book, text)).crop((18, 19, 153, 46)).convert("RGB"), OPAQUE)
    for name, parts in sorted(painter.disc.messages(LANGUAGES[language], "Guide").items()):
        entries[name] = (166, 82, small(painter.goal(book, parts)).crop((166, 82, 303, 151)).convert("RGB"), OPAQUE)
    for digit in "0123456789":
        image = word(digit, 48, bottom=(255, 186, 20), edge=(110, 60, 10), stroke=6, top=(255, 226, 70))
        entries["digit" + digit] = (0, 0, image.resize((round(image.width / SCALE), 14), SMOOTH), MASKED)
    text = word(words[2], 104, bottom=(255, 255, 255), edge=(70, 34, 24))
    text = text.resize((text.width // SCALE, text.height // SCALE), SMOOTH)
    entries["loading"] = (160 - text.width // 2, 100 - text.height // 2, text, MASKED)
    entries.update(painter.runners())
    for i, name in enumerate(("Pika", "Miju", "Tsuta", "Poka")):
        data = Image.frombytes("L", (32, 17), indexed_colors(painter.disc.picture("MenuAchievement", "PauseFriendIcon" + name)))
        entries[f"head{i}"] = (0, 0, Image.merge("LA", (data, data)), SHAPE)
    write_pack(out / f"{language}.pak", entries)
    return entries


def main():
    files, out = Path(sys.argv[1]), Path(sys.argv[2])
    wanted = sys.argv[3:] or list(LANGUAGES)
    out.mkdir(parents=True, exist_ok=True)
    painter = Painter(files)
    scene = painter.title_scene()
    for language in wanted:
        entries = make(painter, scene, language, out)
        print(f"{language}: {len(entries)} pictures, {(out / f'{language}.pak').stat().st_size >> 10} KB")


if __name__ == "__main__":
    main()
