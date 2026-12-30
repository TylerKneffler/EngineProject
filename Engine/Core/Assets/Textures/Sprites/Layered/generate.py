"""Draws the images of Scenes/Showcases/layered_sprites_showcase.scene: Pip.psd (a layered character, as a drawing program saves
one; import it to get the prefab), and the masks, irises and pictures of the scene's other cells. Run it from this folder."""
import math, struct, zlib
from PIL import Image, ImageDraw, ImageFilter

FINE = 4            # drawn this much larger, then made smaller: smooth edges
WIDTH, HEIGHT = 640, 800


# ---- A drawing with layers ----
class Pen:
    """Draws on one layer. Places are pixels of the canvas."""
    def __init__(self, width=WIDTH, height=HEIGHT):
        self.size = (width, height)
        self.image = Image.new("RGBA", (width * FINE, height * FINE), (0, 0, 0, 0))
        self.draw = ImageDraw.Draw(self.image)

    def oval(self, x, y, across, down, color):
        self.draw.ellipse([(x - across) * FINE, (y - down) * FINE, (x + across) * FINE, (y + down) * FINE], fill=color)

    def shape(self, points, color):
        """A closed curve through the points."""
        self.draw.polygon([(x * FINE, y * FINE) for x, y in curve(points, True)], fill=color)

    def line(self, points, thick, color):
        """A stroke through the points that ends thin."""
        path = curve(points, False)
        for index, (x, y) in enumerate(path):
            half = thick * (.35 + .65 * math.sin(math.pi * index / (len(path) - 1))) / 2
            self.oval(x, y, half, half, color)

    def soft(self, by):
        self.image = self.image.filter(ImageFilter.GaussianBlur(by * FINE))
        self.draw = ImageDraw.Draw(self.image)

    def done(self):
        small = self.image.convert("RGBa").resize(self.size, Image.BOX).convert("RGBA")
        return small


def curve(points, closed):
    result, count = [], len(points)
    for index in range(count if closed else count - 1):
        a, b, c, d = (points[(index + step) % count] if closed else points[min(max(index + step, 0), count - 1)] for step in (-1, 0, 1, 2))
        for part in range(24):
            t = part / 24
            result.append(tuple(.5 * (2 * b[i] + (c[i] - a[i]) * t + (2 * a[i] - 5 * b[i] + 4 * c[i] - d[i]) * t * t + (3 * b[i] - a[i] - 3 * c[i] + d[i]) * t ** 3) for i in (0, 1)))
    if not closed:
        result.append(points[-1])
    return result


def mirrored(points):
    return [(WIDTH - x, y) for x, y in points]


SKIN, SHADE, INK = (246, 205, 176, 255), (222, 160, 138, 255), (54, 34, 48, 255)
HAIR, DARK = (38, 132, 140, 255), (22, 88, 104, 255)


def layers():
    """(group, name, image, blend, opacity, clipped), from the lowest up."""
    made = []

    def add(group, name, paint, blend="norm", opacity=255, clipped=False):
        pen = Pen()
        paint(pen)
        made.append((group, name, pen.done(), blend, opacity, clipped))

    add("Hair Behind", "Hair Back", lambda p: p.shape([(320, 70), (470, 120), (522, 280), (520, 430), (548, 540), (470, 520), (400, 560), (320, 530), (240, 560), (170, 520), (92, 540), (120, 430), (118, 280), (170, 120)], DARK))
    add("Body", "Neck", lambda p: p.shape([(280, 430), (360, 430), (366, 520), (392, 560), (320, 600), (248, 560), (274, 520)], SHADE))
    add("Body", "Shirt", lambda p: (p.shape([(250, 540), (320, 590), (390, 540), (500, 580), (560, 680), (572, 798), (68, 798), (80, 680), (140, 580)], (236, 120, 84, 255)),
                                     p.line([(250, 542), (320, 594), (390, 542)], 16, (250, 232, 208, 255))))
    add("Body", "Shirt Shade", lambda p: (p.shape([(110, 640), (180, 700), (190, 810), (40, 810), (50, 690)], (150, 120, 190, 255)), p.shape([(530, 640), (460, 700), (450, 810), (600, 810), (590, 690)], (150, 120, 190, 255)), p.soft(6)), "mul ", 200, True)
    ear = [(474, 300), (512, 282), (520, 330), (494, 376), (468, 368)]
    add("Head", "Ear R", lambda p: p.shape(mirrored(ear), SHADE))
    add("Head", "Ear L", lambda p: p.shape(ear, SHADE))
    add("Head", "Face", lambda p: p.shape([(320, 130), (440, 170), (482, 290), (464, 400), (396, 474), (320, 498), (244, 474), (176, 400), (158, 290), (200, 170)], SKIN))
    add("Head", "Face Blush", lambda p: (p.oval(222, 376, 34, 20, (255, 96, 96, 255)), p.oval(418, 376, 34, 20, (255, 96, 96, 255)), p.soft(9)), "sLit", 230, True)
    add("Head", "Nose", lambda p: p.line([(322, 334), (334, 362), (314, 368)], 7, SHADE))
    white = [(352, 318), (376, 286), (416, 280), (446, 306), (440, 334), (408, 350), (370, 344)]
    for side, points, at in (("R", mirrored(white), 238), ("L", white, 402)):
        add("Head", "Eye White " + side, lambda p: p.shape(points, (252, 250, 246, 255)))
        add("Head", "Iris " + side, lambda p: (p.oval(at, 314, 30, 35, (120, 66, 28, 255)), p.oval(at, 324, 22, 22, (206, 130, 52, 255)), p.oval(at, 314, 13, 16, (32, 16, 20, 255)), p.oval(at + 10, 300, 8, 9, (255, 255, 255, 255))))
        lash = [(346, 324), (374, 284), (416, 274), (448, 300), (456, 318)]
        add("Head", "Lash " + side, lambda p: p.line(lash if side == "L" else mirrored(lash), 13, INK))
        brow = [(362, 246), (400, 226), (446, 240)]
        add("Head", "Brow " + side, lambda p: p.line(brow if side == "L" else mirrored(brow), 14, DARK))
    add("Head", "Mouth Inside", lambda p: p.shape([(276, 408), (320, 400), (364, 408), (356, 452), (320, 470), (284, 452)], (112, 28, 44, 255)))
    add("Head", "Tongue", lambda p: p.oval(320, 452, 28, 16, (232, 104, 112, 255)))
    add("Head", "Teeth Top", lambda p: p.shape([(284, 404), (320, 398), (356, 404), (350, 420), (320, 424), (290, 420)], (255, 252, 246, 255)))
    add("Head", "Lip Bottom", lambda p: p.shape([(272, 412), (298, 415), (320, 416), (342, 415), (368, 412), (346, 428), (320, 433), (294, 428)], (214, 104, 104, 255)))
    add("Head", "Lip Top", lambda p: p.shape([(270, 411), (298, 402), (313, 401), (320, 404), (327, 401), (342, 402), (370, 411), (342, 415), (320, 416), (298, 415)], (188, 80, 88, 255)))
    add("Head", "Hair Front", lambda p: p.shape([(320, 74), (440, 100), (506, 210), (504, 330), (476, 372), (470, 262), (424, 176), (398, 222), (352, 168), (316, 222), (274, 172), (218, 224), (180, 250), (166, 372), (136, 330), (134, 210), (200, 100)], HAIR))
    add("Head", "Hair Shine", lambda p: (p.line([(176, 190), (240, 134), (330, 122), (420, 142), (470, 200)], 34, (190, 255, 236, 255)), p.soft(4)), "over", 220, True)
    return made


# ---- The file (Adobe Photoshop File Formats Specification) ----
def pack(row):
    """PackBits."""
    out, start = bytearray(), 0
    while start < len(row):
        same = 1
        while start + same < len(row) and same < 128 and row[start + same] == row[start]:
            same += 1
        if same > 1:
            out += bytes((257 - same, row[start]))
            start += same
            continue
        end = start + 1
        while end < len(row) and end - start < 128 and (end + 1 >= len(row) or row[end] != row[end + 1]):
            end += 1
        out += bytes((end - start - 1,)) + row[start:end]
        start = end
    return bytes(out)


def plane(image):
    width, height = image.size
    data = image.tobytes()
    rows = [pack(data[y * width:(y + 1) * width]) for y in range(height)]
    return b"".join(struct.pack(">H", len(row)) for row in rows), b"".join(rows)


def tagged(key, data):
    return b"8BIM" + key + struct.pack(">I", len(data)) + data + b"\0" * (-len(data) % 4)


def save_psd(path, made, width=WIDTH, height=HEIGHT):
    entries = []    # as the file has them: from the lowest up, a group's end below its layers

    def record(name, image, blend="norm", opacity=255, clipped=False, section=None):
        # A layer keeps its number whatever is drawn beside it: Import Again knows it by that.
        number = zlib.crc32(f"{group}/{name}/{section}".encode()) & 0x7FFFFFFF
        box = image.getbbox() if image else None
        box = box or (0, 0, 0, 0)
        channels, pixels = b"", b""
        for index, channel in ((-1, 3), (0, 0), (1, 1), (2, 2)):
            if image and image.getbbox():
                sizes, data = plane(image.crop(box).getchannel(channel))
                data = struct.pack(">H", 1) + sizes + data
            else:
                data = struct.pack(">H", 0)
            channels += struct.pack(">hI", index, len(data))
            pixels += data
        raw = name.encode("ascii")
        title = bytes((len(raw),)) + raw
        title += b"\0" * (-len(title) % 4)
        extra = struct.pack(">II", 0, 0) + title + tagged(b"luni", struct.pack(">I", len(name)) + name.encode("utf-16-be")) + tagged(b"lyid", struct.pack(">I", number))
        if section is not None:
            extra += tagged(b"lsct", struct.pack(">I", section))
        entries.append((struct.pack(">4iH", box[1], box[0], box[3], box[2], 4) + channels + b"8BIM" + blend.encode() +
                        struct.pack(">BBBB", opacity, 1 if clipped else 0, 0, 0) + struct.pack(">I", len(extra)) + extra, pixels))

    group = None
    for own, name, image, blend, opacity, clipped in made + [(None, "", None, "", 0, False)]:
        if own != group:
            if group is not None:
                record(group, None, "pass", section=1)
            if own is not None:
                record("</Layer group>", None, section=3)
            group = own
        if own is not None:
            record(name, image, blend, opacity, clipped)

    whole = Image.new("RGBA", (width, height), (255, 255, 255, 255))
    for _, _, image, blend, _, _ in made:
        if blend == "norm":
            whole.alpha_composite(image)
    info = struct.pack(">h", len(entries)) + b"".join(entry for entry, _ in entries) + b"".join(pixels for _, pixels in entries)
    info += b"\0" * (len(info) % 2)
    planes = [plane(whole.getchannel(channel)) for channel in range(3)]
    with open(path, "wb") as file:
        file.write(struct.pack(">4sH6xHIIHH", b"8BPS", 1, 3, height, width, 8, 3) + struct.pack(">II", 0, 0))
        file.write(struct.pack(">I", len(info) + 8) + struct.pack(">I", len(info)) + info + struct.pack(">I", 0))
        file.write(struct.pack(">H", 1) + b"".join(sizes for sizes, _ in planes) + b"".join(data for _, data in planes))


# ---- The other cells ----
def single(name, width, height, paint):
    pen = Pen(width, height)
    paint(pen)
    pen.done().save(name + ".png")


def picture():
    """What the blend modes are laid over: sky, sun and hills, from bright to dark."""
    image = Image.new("RGBA", (256, 192))
    for y in range(192):
        t = y / 191
        for x in range(256):
            image.putpixel((x, y), (int(70 + 175 * t), int(120 + 80 * t), int(200 - 60 * t), 255))
    draw = ImageDraw.Draw(image)
    draw.ellipse((164, 34, 212, 82), fill=(255, 244, 200, 255))
    for color, base, height, wave in (((104, 122, 128), 116, 18, 38), ((58, 96, 78), 140, 14, 26), ((24, 48, 44), 166, 10, 17)):
        draw.polygon([(0, 192)] + [(x, base + height * math.sin(x / wave + base)) for x in range(257)] + [(256, 192)], fill=color + (255,))
    image.save("picture.png")


def light():
    """What is laid over it: half of it bright and warm, half dark and cold, on a clear edge."""
    pen = Pen(160, 160)
    pen.oval(80, 80, 74, 74, (255, 255, 255, 255))
    image = pen.done()
    for y in range(160):
        for x in range(160):
            alpha = image.getpixel((x, y))[3]
            t = x / 159
            image.putpixel((x, y), (int(60 + 195 * t), int(70 + 110 * t), int(150 - 70 * t), alpha))
    image.save("disc.png")
    # The same with its colour multiplied by its alpha already, for that blend mode.
    whole = image.convert("RGBa")
    Image.frombytes("RGBA", whole.size, whole.tobytes()).save("disc_premultiplied.png")


if __name__ == "__main__":
    save_psd("Pip.psd", layers())
    single("eye", 192, 128, lambda p: p.shape([(6, 66), (60, 16), (130, 14), (186, 58), (140, 108), (60, 112)], (252, 250, 246, 255)))
    single("iris", 96, 96, lambda p: (p.oval(48, 48, 46, 46, (52, 110, 190, 255)), p.oval(48, 60, 30, 28, (104, 178, 232, 255)), p.oval(48, 48, 18, 18, (22, 20, 40, 255)), p.oval(62, 32, 9, 9, (255, 255, 255, 255))))
    single("star", 160, 160, lambda p: p.draw.polygon([((80 + r * math.sin(a * math.pi / 5)) * FINE, (84 - r * math.cos(a * math.pi / 5)) * FINE) for a in range(10) for r in ((76, 34)[a % 2],)], fill=(250, 200, 70, 255)))
    single("heart", 160, 160, lambda p: p.shape([(80, 150), (14, 82), (14, 36), (48, 12), (80, 36), (112, 12), (146, 36), (146, 82)], (232, 84, 104, 255)))
    single("stripes", 160, 160, lambda p: [p.draw.polygon([(x * FINE, 0), ((x + 14) * FINE, 0), ((x - 66) * FINE, 160 * FINE), ((x - 80) * FINE, 160 * FINE)], fill=(60, 170, 150, 255)) for x in range(0, 260, 28)])
    picture()
    light()
