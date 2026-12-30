"""Writes white.png (a mask, or a plain square to tint) and the images of sprite_showcase.scene: panel.png (24x24, 8 pixel borders, for Sliced and Tiled)
and atlas.png (four 16x16 frames with no gap between them: any bleeding shows as a wrong colour at an edge).
Run it from this folder."""
from PIL import Image, ImageDraw

Image.new("RGBA", (4, 4), (255, 255, 255, 255)).save("white.png")

panel = Image.new("RGBA", (24, 24), (0, 0, 0, 0))
draw = ImageDraw.Draw(panel)
draw.rounded_rectangle((0, 0, 23, 23), 5, fill=(58, 74, 122, 255), outline=(240, 210, 120, 255), width=2)
draw.rectangle((8, 8, 15, 15), fill=(70, 90, 148, 255))
draw.point([(11, 10), (12, 10), (10, 11), (13, 11), (10, 12), (13, 12), (11, 13), (12, 13)], (130, 160, 225, 255))
for x, y, color in ((3, 3, (235, 80, 80)), (20, 3, (90, 210, 110)), (3, 20, (90, 150, 250)), (20, 20, (250, 250, 250))):
    draw.rectangle((x - 1, y - 1, x + 1, y + 1), fill=color + (255,))
panel.save("panel.png")

atlas = Image.new("RGBA", (64, 16))
draw = ImageDraw.Draw(atlas)
for index, color in enumerate(((220, 50, 50), (50, 190, 80), (60, 110, 230), (240, 200, 60))):
    x = index * 16
    draw.rectangle((x, 0, x + 15, 15), fill=color + (255,))
    draw.polygon([(x + 4, 3), (x + 4, 12), (x + 12, 8)], fill=(255, 255, 255, 255))
atlas.save("atlas.png")
