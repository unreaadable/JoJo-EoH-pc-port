"""Draws the Xbox button icons that replace the PlayStation ones in the game's UI.

Writes BC3 blocks to src/resources/button_icons/. The rectangles must match
src/video_core/texture_cache/button_icons.cpp. Needs Pillow 11.2 or newer.
"""
import io
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
FONT = str(ROOT / "src/imgui/renderer/fonts/NotoSans-Regular.ttf")
OUT = ROOT / "src/resources/button_icons"
S = 8  # supersampling
DARK, EDGE, WHITE = (34, 34, 36, 255), (70, 70, 74, 255), (255, 255, 255, 255)


def text(d, center, label, size, fill, bold, outline=None):
    font = ImageFont.truetype(FONT, size * S)
    if outline:
        d.text(center, label, font=font, fill=outline, anchor="mm", stroke_width=(bold + 3) * S,
               stroke_fill=outline)
    d.text(center, label, font=font, fill=fill, anchor="mm", stroke_width=int(bold * S),
           stroke_fill=fill)


def canvas(w, h):
    image = Image.new("RGBA", (w * S, h * S), (255, 255, 255, 0))
    return image, ImageDraw.Draw(image)


def finish(image, name):
    w, h = image.width // S, image.height // S
    image = image.convert("RGBa").resize((w, h), Image.LANCZOS).convert("RGBA")
    # Keep white under transparent pixels so edges don't get a dark fringe
    alpha = image.getchannel("A")
    base = Image.new("RGBA", image.size, (255, 255, 255, 0))
    base.paste(image, mask=alpha.point(lambda a: 255 if a else 0))
    data = io.BytesIO()
    base.save(data, "DDS", pixel_format="DXT5")
    blocks = data.getvalue()[128:]
    assert len(blocks) == w * h
    (OUT / f"{name}.bc3").write_bytes(blocks)
    return base


def face():
    image, d = canvas(368, 92)
    for i, (label, color) in enumerate([("B", (232, 72, 60, 255)), ("A", (110, 200, 70, 255)),
                                        ("Y", (250, 196, 50, 255)), ("X", (70, 150, 240, 255))]):
        x, y = (45 + 92 * i) * S, 46 * S
        for radius, fill in ((43, WHITE), (40, DARK), (37, EDGE), (35, DARK)):
            d.ellipse([x - radius * S, y - radius * S, x + radius * S, y + radius * S], fill=fill)
        text(d, (x, y), label, 54, color, 2.5)
    return finish(image, "face")


def shoulders():
    image, d = canvas(396, 72)
    for x, label in ((3, "LB"), (103, "RB")):
        for inset, fill in ((0, WHITE), (3, DARK)):
            d.rounded_rectangle([(x + inset) * S, (12 + inset) * S, (x + 94 - inset) * S,
                                 (58 - inset) * S], (16 - inset) * S, fill=fill)
        text(d, ((x + 47) * S, 35 * S), label, 34, WHITE, 1.5)
    for x, label in ((208, "LT"), (308, "RT")):
        for inset, fill in ((0, WHITE), (3, DARK)):
            d.rounded_rectangle([(x + inset) * S, (3 + inset) * S, (x + 84 - inset) * S,
                                 (69 - inset) * S], (30 - inset) * S, fill=fill,
                                corners=(True, True, False, False))
        text(d, ((x + 42) * S, 42 * S), label, 34, WHITE, 1.5)
    return finish(image, "shoulders")


def menu():
    image, d = canvas(188, 60)
    for x, label in ((48, "MENU"), (149, "VIEW")):
        text(d, (x * S, 13 * S), label, 18, WHITE, 0.6, (0, 0, 0, 255))
        for radius, fill in ((17, WHITE), (15, DARK)):
            d.ellipse([(x - radius) * S, (42 - radius) * S, (x + radius) * S, (42 + radius) * S],
                      fill=fill)
    for y in (36, 42, 48):
        d.line([41 * S, y * S, 55 * S, y * S], fill=WHITE, width=2 * S)
    d.rectangle([141 * S, 35 * S, 152 * S, 44 * S], outline=WHITE, width=2 * S)
    d.rectangle([146 * S, 40 * S, 157 * S, 49 * S], fill=DARK, outline=WHITE, width=2 * S)
    return finish(image, "menu")


def stick():
    image, d = canvas(40, 32)
    for inset, fill in ((0, WHITE), (2, (0, 0, 0, 255))):
        d.rounded_rectangle([(1 + inset) * S, (3 + inset) * S, (37 - inset) * S, (27 - inset) * S],
                            (7 - inset) * S, fill=fill)
    text(d, (19 * S, 15 * S), "RS", 18, WHITE, 0.8)
    return finish(image, "stick")


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    for draw in (face, shoulders, menu, stick):
        print(draw.__name__, draw().size)
