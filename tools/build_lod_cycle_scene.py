"""LOD cycle review scene: two landscape cells and a LodCycle script.

usage: python tools/build_lod_cycle_scene.py [--cells "-1,-2;0,-2"]
       python tools/build_lod_cycle_scene.py --far [--far-range 6000 --far-angle 35]

Copies landscape_demo.scene's settings, sun, atmosphere, water and terrain
manager into Scenes/terrain/lod_cycle_review.scene with:
  * only the given cells (default (-1,-2) and (0,-2): forest and meadow either
    side of the x = 0 cell edge by the forest trail's start),
  * far terrain, far objects and distant grass off (nothing but the two cells),
  * a "Review camera" (flight controller; WASD/mouse to move) looking along
    the cell edge,
  * a "LOD cycle" object whose LodCycle script, on Play, sweeps every object's
    LOD distances and the terrain level from full detail to the coarsest and
    back (P pauses).

--far instead keeps landscape_demo's far terrain, far objects (far impostors
past 4 km) and distant grass, and takes the cells in a wedge from the Vista
viewpoint (463 m up, looking about 3 km over the landscape) out to
--far-range metres, --far-angle degrees either side of the view: a far view
at a few percent of the demo's cells, for distant shimmer and impostor
checks. The LOD cycle starts off (Objects / Terrain buttons turn it on).
"""
import argparse, re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "Engine/Core/Assets/Scenes/terrain/landscape_demo.scene"
OUT = SRC.with_name("lod_cycle_review.scene")
p = argparse.ArgumentParser()
p.add_argument("--cells", default="-1,-2;0,-2")
p.add_argument("--eye", default=None)
p.add_argument("--target", default=None)
p.add_argument("--far", action="store_true")
p.add_argument("--far-range", type=float, default=6000.0)
p.add_argument("--far-angle", type=float, default=35.0)
a = p.parse_args()
if a.eye is None: a.eye = "2304,463,-3072" if a.far else "-70,6,-118"
if a.target is None: a.target = "283,254,-865" if a.far else "15,-28,-200"
cells = [tuple(int(v) for v in c.split(",")) for c in a.cells.split(";")]
CELL = 128.0  # TerrainManager cellsX * cellWidth


def wedge_cells(eye, target, reach, half_angle_deg, near_cells=4):
    """Cells whose centre lies within reach of the eye (horizontally) and
    within half_angle of the view direction, plus a ring round the eye."""
    import math
    dx, dz = target[0] - eye[0], target[2] - eye[2]
    heading = math.atan2(dz, dx)
    cos_limit = math.cos(math.radians(half_angle_deg))
    ex, ez = math.floor(eye[0] / CELL), math.floor(eye[2] / CELL)
    span = int(reach / CELL) + 1
    out = []
    for cz in range(ez - span, ez + span + 1):
        for cx in range(ex - span, ex + span + 1):
            px, pz = (cx + 0.5) * CELL - eye[0], (cz + 0.5) * CELL - eye[2]
            d = math.hypot(px, pz)
            near = max(abs(cx - ex), abs(cz - ez)) <= near_cells
            ahead = d <= reach and (d < 1e-3 or (px * math.cos(heading) + pz * math.sin(heading)) / d >= cos_limit)
            if near or ahead:
                out.append((cx, cz))
    return out

text = SRC.read_text(encoding="utf-8")
head = text[:text.index("  <objects>")]
objects = re.findall(r"^    <item name=\"(.*?)\".*?^    </item>\n", text, re.S | re.M)
blocks = {}
for m in re.finditer(r"^    <item name=\"(.*?)\".*?^    </item>\n", text, re.S | re.M):
    blocks[m.group(1)] = m.group(0)

def attr(block, name, value):
    new, n = re.subn(rf'{re.escape(name)}="[^"]*"', f'{name}="{value}"', block)
    assert n >= 1, name
    return new

land = blocks["Landscape"]
if a.far:
    cells = wedge_cells([float(v) for v in a.eye.split(",")], [float(v) for v in a.target.split(",")],
                        a.far_range, a.far_angle)
rows = {}
for x, z in cells:
    rows.setdefault(z, []).append(x)
runs = ""
for z in sorted(rows):  # consecutive x in a row become one run
    xs = sorted(rows[z])
    start = prev = xs[0]
    for x in xs[1:] + [None]:
        if x is not None and x == prev + 1:
            prev = x
            continue
        runs += f'            <item y="{z}" start="{start}" end="{prev}" />\n'
        if x is not None:
            start = prev = x
land = re.sub(r"<TerrainManager.proceduralRuns>.*?</TerrainManager.proceduralRuns>",
              "<TerrainManager.proceduralRuns>\n" + runs + "          </TerrainManager.proceduralRuns>", land, flags=re.S)
far_off = {} if a.far else {
    "TerrainManager.archiveFarTerrain": "false",
    "TerrainManager.farRadius": "0",
    "TerrainManager.farObjectRadius": "0",
    "TerrainManager.farObjectMeshes": "false",
    "TerrainManager.distantGrass": "false",
    "TerrainManager.farCanopyDistance": "0",
}
for name, value in {
    **far_off,
    "TerrainManager.loadedRadius": "3",
    "TerrainManager.viewerObjectName": "Review camera",
    "TerrainManager.cacheDirectory": ".local/cache/lod_cycle_review",
}.items():
    land = attr(land, name, value)
land = land.replace('viewerObjectName="Landscape Explorer"', 'viewerObjectName="Review camera"')

eye = [float(v) for v in a.eye.split(",")]
target = [float(v) for v in a.target.split(",")]
cam = blocks["Landscape Explorer"].replace('name="Landscape Explorer"', 'name="Review camera"')
cam = re.sub(r'(<Transform.position _arrayEncoding="spaceSeparatedNumbers">)[^<]*', rf"\g<1>{eye[0]:g} {eye[1]:g} {eye[2]:g}", cam, count=1)
cam = re.sub(r'(<Camera.target _arrayEncoding="spaceSeparatedNumbers">)[^<]*', rf"\g<1>{target[0]:g} {target[1]:g} {target[2]:g}", cam, count=1)
cam = attr(cam, "Camera.active", "true")
cam = attr(cam, "FirstPersonController.moveSpeed", "6")
cam = attr(cam, "FirstPersonController.sprintMultiplier", "5")

def obj(name, components, children="", enabled=True):
    return (f'<item name="{name}" enabled="{"true" if enabled else "false"}">\n'
            '<transform><Transform.position _arrayEncoding="spaceSeparatedNumbers">0 0 0</Transform.position>'
            '<Transform.rotation _arrayEncoding="spaceSeparatedNumbers">0 0 0</Transform.rotation>'
            '<Transform.scale _arrayEncoding="spaceSeparatedNumbers">1 1 1</Transform.scale></transform>\n'
            f'<components>{components}</components>\n'
            + (f"<children>\n{children}</children>\n" if children else '<children _arrayEncoding="spaceSeparatedNumbers"></children>\n')
            + "</item>\n")


def v3(tag, x, y, z=0):
    return f'<{tag} _arrayEncoding="spaceSeparatedNumbers">{x:g} {y:g} {z:g}</{tag}>'


def layout(size=(0, 0), amin=(0, 0), amax=(0, 0), pivot=(0, 0), pos=(0, 0), direction="None", spacing=0,
           padding=0, align="Start", justify="Start", z=0):
    return (f'<components:UIObject UIObject.layoutDirection="{direction}" UIObject.justifyContent="{justify}" '
            f'UIObject.alignItems="{align}" UIObject.spacing="{spacing}" UIObject.paddingLeft="{padding}" '
            f'UIObject.paddingTop="{padding}" UIObject.paddingRight="{padding}" UIObject.paddingBottom="{padding}" '
            f'UIObject.visible="true" UIObject.zOrder="{z}">'
            + v3("UIObject.anchorMin", *amin) + v3("UIObject.anchorMax", *amax) + v3("UIObject.pivot", *pivot)
            + v3("UIObject.anchoredPosition", *pos) + v3("UIObject.sizeDelta", *size) + "</components:UIObject>")


def image(color, alpha=1.0, fill=1.0):
    return (f'<components:UIImage UIImage.sourcePath="" UIImage.fitMode="Fill" UIImage.alpha="{alpha:g}" '
            f'UIImage.fillAmount="{fill:g}" UIImage.fillDirection="LeftToRight">'
            + v3("UIImage.color", *color) + "</components:UIImage>")


def text(value, size=24, color=(0.92, 0.94, 1.0), h="Left"):
    return (f'<components:UIText UIText.text="{value}" UIText.fontPath="" UIText.fontSize="{size}" UIText.alpha="1" '
            f'UIText.horizontalAlignment="{h}" UIText.verticalAlignment="Center" UIText.wordWrap="false" '
            f'UIText.overflow="Visible" UIText.lineSpacing="1">' + v3("UIText.color", *color) + "</components:UIText>")


def button(alpha=0.92, color=(0.16, 0.22, 0.34)):
    hover = tuple(min(1.0, c * 1.45) for c in color)
    pressed = tuple(c * 0.7 for c in color)
    return (f'<components:UIButton UIButton.interactable="true" UIButton.alpha="{alpha:g}">'
            + v3("UIButton.normalColor", *color) + v3("UIButton.hoverColor", *hover)
            + v3("UIButton.pressedColor", *pressed) + v3("UIButton.disabledColor", .35, .35, .35) + "</components:UIButton>")


def labelled_button(action, label, width=176, color=(0.16, 0.22, 0.34)):
    child = obj(f"Review: {action} label", layout(amin=(0, 0), amax=(1, 1)) + text(label, 24, h="Center"))
    return obj(f"Review: {action}", layout(size=(width, 46)) + button(color=color), child)


def row(name, items, height=50):
    return obj(name, layout(size=(1860, height), direction="Row", spacing=10, align="Center"), "".join(items))


# The slider: LOD 0 at the left, the last level at the right, a node per level.
TOP = 3
NODE_NAMES = {0: "LOD 0", 1: "LOD 1", 2: "LOD 2 (impostor)", 3: "3 (terrain only)"}
slider_parts = [obj("Slider track", layout(size=(0, 8), amin=(0, .5), amax=(1, .5), pivot=(0, .5)) + image((.32, .34, .38), .95)),
                obj("Review: Slider fill", layout(size=(0, 8), amin=(0, .5), amax=(1, .5), pivot=(0, .5)) + image((.25, .55, .95), 1, 0))]
for k in range(TOP + 1):
    slider_parts.append(obj(f"Slider node {k}", layout(size=(20, 20), amin=(k / TOP, .5), amax=(k / TOP, .5), pivot=(.5, .5))
                            + image((.95, .95, .95))))
    slider_parts.append(obj(f"Slider label {k}", layout(size=(240, 28), amin=(k / TOP, 1), amax=(k / TOP, 1), pivot=(.5, 0), pos=(0, 2))
                            + text(NODE_NAMES[k], 22, (.85, .88, .95), "Center")))
slider_parts.append(obj("Review: Slider handle", layout(size=(16, 46), amin=(0, .5), amax=(0, .5), pivot=(.5, .5))
                        + image((1.0, .62, .15))))
slider = obj("Review: Slider", layout(size=(1500, 46), pos=(150, 4)) + button(alpha=0, color=(0, 0, 0)), "".join(slider_parts))
slider_title = obj("Slider title", layout(size=(140, 46), pos=(0, 4)) + text("Detail", 26))
slider_row = obj("Slider row", layout(size=(1860, 84)), slider_title + slider)

status = obj("Review: Status", layout(size=(1860, 34)) + text("LOD review", 26))
views = row("View row", [obj("View title", layout(size=(140, 46)) + text("View", 26))] +
            [labelled_button(a, l) for a, l in [("Lit", "Lit"), ("Levels", "LOD levels"), ("Triangles", "Triangles"),
                                                ("Wireframe", "Wireframe"), ("Detail", "Detail heat"),
                                                ("Coverage", "Coverage"), ("Unlit", "Unlit")]])
cycle_row = row("Cycle row", [obj("Cycle title", layout(size=(140, 46)) + text("Cycle", 26))] +
                [labelled_button(a, l, w, c) for a, l, w, c in [
                    ("Pause", "Pause", 150, (0.30, 0.22, 0.10)), ("Restart", "Restart", 150, (0.16, 0.22, 0.34)),
                    ("Back", "-1 s", 110, (0.16, 0.22, 0.34)), ("Forward", "+1 s", 110, (0.16, 0.22, 0.34)),
                    ("Slower", "Slower", 130, (0.16, 0.22, 0.34)), ("Faster", "Faster", 130, (0.16, 0.22, 0.34)),
                    ("Objects", "Objects: review", 240, (0.14, 0.30, 0.18)),
                    ("Terrain", "Terrain: review", 240, (0.14, 0.30, 0.18))]]
                + [obj("Keys hint", layout(size=(420, 46)) + text("Tab: panel / mouse look   WASD: move   P: pause", 20, (.7, .74, .8)))])
panel = obj("Review: Panel", layout(size=(0, 290), amin=(0, 1), amax=(1, 1), pivot=(0, 1), direction="Column",
                                    spacing=8, padding=16) + image((.03, .04, .06), .72),
            status + slider_row + views + cycle_row)
ui = obj("Review UI",
         '<components:Canvas Canvas.scaleMode="ScaleWithScreen" Canvas.matchWidthOrHeight="0.5" Canvas.sortingOrder="0">'
         + v3("Canvas.referenceResolution", 1920, 1080) + "</components:Canvas>"
         + layout(amin=(0, 0), amax=(1, 1))
         + '<components:LodReviewPanel LodReviewPanel.cameraObjectName="Review camera" LodReviewPanel.cycleObjectName="LOD cycle" '
           'LodReviewPanel.panelObjectName="Review: Panel" LodReviewPanel.startVisible="true" />',
         panel)

cycling = "false" if a.far else "true"
cycle = obj("LOD cycle", '<components:LodCycle LodCycle.sweepSeconds="24" LodCycle.holdSeconds="2" '
            f'LodCycle.cycleObjects="{cycling}" LodCycle.cycleTerrain="{cycling}" LodCycle.maxLevel="3" />')
keep = [cam, blocks["Performance overlay"], cycle, ui, blocks["Late afternoon sun"], blocks["Atmosphere"],
        blocks["Lake water"], land]
OUT.write_text(head + "  <objects>\n" + "".join(keep) + "  </objects>\n</Scene>\n", encoding="utf-8", newline="\n")
print(f"wrote {OUT.relative_to(ROOT)}: {len(cells)} cells{' (far wedge)' if a.far else ''}, {OUT.stat().st_size // 1024} KiB")
