"""The modelled glass-tower kits (run by tools/apocalypse_kits.py GlassTowerModernist /
GlassTowerContemporary / GlassResidential; the job's "kit" picks one).

Run: blender --background --python tools/blender/kit_glass.py -- <job.json>

Three curtain walls on the generated kits' grid and module names (tools/building_kit.py
glass_tower(): 5 ft (1.524 m) bays, one bay a block, blocks of one and four storeys, rooms two
bays wide), each after its references (.local/reference-images/kits/<kit>):

  GlassTowerModernist     the Seagram Building: bronze mullions with applied I-beams standing
                          proud, dark bronze spandrel glass, bronze-tinted vision glass; a tall
                          lobby glazed behind bronze mullions over a granite base, a glass
                          canopy on bronze at the entrance, louvred mechanical floors at the top
  GlassTowerContemporary  10 / 30 Hudson Yards, One WTC: near-flush unitised glass, slim silver
                          mullions with shallow fins, a fritted band at each slab, a 9 m glass
                          lobby on deep glass-fin mullions, a stainless canopy
  GlassResidential        a condominium window wall (One57, 432 Park's slab bands): exposed
                          concrete slab edges, floor-to-ceiling glass in dark aluminium frames
                          with a vent light, a lobby under a concrete band

Everything is trim (frames, mullions, slabs, on the trim sheet's smooth concrete strip, tinted: the
painted-metal strip's rust streaks read wrong on anodised frames) and glass (vision: white, a room
behind it; spandrel and parapet glass tinted, no room): no wall body, so the modules are
trim-only (vertex alpha 0) but for the corner pier and the cores. Entrances carry their doors as
door objects (StorefrontBronze / StorefrontAluminium pairs; a revolving door's 2 m drum does not
fit the 1.524 m bay).
"""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import kit_tenement as kt  # noqa: E402
from kit_tenement import box, prism  # noqa: E402

W, C = 1.524, 4.5
WALL = 0.07
GLASS_Z = -0.06            # the vision glass's face (the generated kits')

BRONZE = (0.16, 0.105, 0.065)
BRONZE_DARK = (0.10, 0.07, 0.045)
SILVER = (0.62, 0.64, 0.66)
ALU_DARK = (0.12, 0.125, 0.13)
CONCRETE = (0.62, 0.61, 0.58)
GRANITE = (0.30, 0.29, 0.28)
TRAVERTINE = (0.66, 0.62, 0.54)
PARAPET_GLASS = (0.66, 0.68, 0.70)
VISION = kt.VISION

KITS = {
    "GlassTowerModernist": dict(F=3.81, G=7.0, frame=BRONZE, strip="stone", spandrel=0.95,
                                spandrel_glass=(0.24, 0.20, 0.16), style="ibeam", door="StorefrontBronze",
                                lobby_top=GRANITE, soffit=TRAVERTINE, canopy="glass"),
    "GlassTowerContemporary": dict(F=4.064, G=9.0, frame=SILVER, strip="stone", spandrel=0.55,
                                   spandrel_glass=(0.80, 0.82, 0.84), style="unitised", door="StorefrontAluminium",
                                   lobby_top=SILVER, soffit=SILVER, canopy="steel"),
    "GlassResidential": dict(F=3.2, G=5.0, frame=ALU_DARK, strip="stone", spandrel=0.42, spandrel_glass=None,
                             style="slab", door="StorefrontAluminium", lobby_top=CONCRETE, soffit=CONCRETE,
                             canopy="slab"),
}
KIT = kt.JOB.get("kit", "GlassTowerModernist")
K = KITS[KIT]
F, G = K["F"], K["G"]
GRID = {"bay": W, "ground": G, "floor": F, "crown": C, "firstFloorRaise": 0.0, "wall": WALL, "crownDepth": 0.12,
        "pierHalf": 0.3, "roomBays": 2}


def lod():
    return kt.LOD


def frame_box(trim, x0, x1, y0, y1, z0, z1, colour=None, **kw):
    box(trim, x0, x1, y0, y1, z0, z1, colour or K["frame"], K["strip"], **kw)


# --- the curtain wall ---------------------------------------------------------------------------

def mullion(trim, x, y0, y1):
    """The vertical at the bay's left edge x (centred on it; the next bay or a corner closes the
    right): by style, a bronze mullion with an applied I-beam, a slim unitised joint with a
    shallow fin, or a dark aluminium window-wall mullion."""
    style = K["style"]
    if style == "ibeam":
        frame_box(trim, x - 0.04, x + 0.04, y0, y1, GLASS_Z - 0.01, 0.02, skip=("-z", "-y", "+y"))
        if lod() == 2:
            frame_box(trim, x - 0.05, x + 0.05, y0, y1, 0.02, 0.20, skip=("-z", "-y", "+y"))
            return
        frame_box(trim, x - 0.008, x + 0.008, y0, y1, 0.02, 0.185, skip=("-z", "-y", "+y"))        # the web
        frame_box(trim, x - 0.05, x + 0.05, y0, y1, 0.185, 0.20, skip=("-z", "-y", "+y"))           # the flange
        if lod() == 0:
            frame_box(trim, x - 0.05, x + 0.05, y0, y1, 0.02, 0.035, skip=("-z", "-y", "+y"))       # the back flange
    elif style == "unitised":
        frame_box(trim, x - 0.025, x + 0.025, y0, y1, GLASS_Z - 0.01, 0.0, skip=("-z", "-y", "+y"))
        if lod() < 2:
            frame_box(trim, x - 0.012, x + 0.012, y0, y1, 0.0, 0.05, skip=("-z", "-y", "+y"))       # the fin
    else:
        frame_box(trim, x - 0.03, x + 0.03, y0, y1, GLASS_Z - 0.01, 0.045, skip=("-z", "-y", "+y"),
                  bevel=0.004)


def storey(trim, glass, y0):
    """One storey of the bay from y0: the spandrel (dark glass, a fritted band or the slab's
    concrete edge), its transoms, the vision glass; the residential kit's vent light."""
    sp = K["spandrel"]
    style = K["style"]
    if style == "slab":
        # The slab edge in concrete, a drip under it; the window wall between the slabs.
        box(trim, 0.0, W, y0, y0 + sp, 0.0, 0.06, CONCRETE, "stone", skip=("-z", "-x", "+x"),
            bevel=0.006)
        if lod() < 2:
            box(trim, 0.0, W, y0 + sp, y0 + sp + 0.012, -0.02, 0.0, CONCRETE, "stone", only=("+z",))
        frame_box(trim, 0.0, W, y0 + sp, y0 + sp + 0.07, GLASS_Z - 0.01, 0.03, skip=("-z", "-x", "+x"))   # sill
        frame_box(trim, 0.0, W, y0 + F - 0.07, y0 + F, GLASS_Z - 0.01, 0.03, skip=("-z", "-x", "+x"))     # head
        vent = y0 + 2.25
        if lod() < 2:
            frame_box(trim, 0.0, W, vent - 0.03, vent + 0.03, GLASS_Z - 0.01, 0.025, skip=("-z", "-x", "+x"))
        box(glass, 0.0, W, y0 + sp + 0.07, y0 + F - 0.07, GLASS_Z - 0.01, GLASS_Z, VISION, only=("+z",))
        return
    # Spandrel glass, the transom at the floor line and at the spandrel's top, vision glass.
    box(glass, 0.0, W, y0, y0 + sp, GLASS_Z - 0.01, GLASS_Z, K["spandrel_glass"], only=("+z",))
    box(glass, 0.0, W, y0 + sp, y0 + F, GLASS_Z - 0.01, GLASS_Z, VISION, only=("+z",))
    depth = 0.035 if style == "ibeam" else 0.0
    frame_box(trim, 0.0, W, y0 - 0.04, y0 + 0.04, GLASS_Z - 0.01, depth + 0.01, skip=("-z", "-x", "+x"))
    frame_box(trim, 0.0, W, y0 + sp - 0.025, y0 + sp + 0.025, GLASS_Z - 0.01, depth, skip=("-z", "-x", "+x"))
    if style == "unitised" and lod() == 0:
        # The fritted band's frit lines (a fine dot pattern reads as faint horizontals).
        for k in range(1, 4):
            y = y0 + sp * k / 4
            box(trim, 0.0, W, y - 0.004, y + 0.004, GLASS_Z, GLASS_Z + 0.002, (0.86, 0.87, 0.88), "metal",
                only=("+z",))


def floor_block(storeys):
    def build(wall, trim, glass):
        for k in range(storeys):
            storey(trim, glass, k * F)
        mullion(trim, 0.0, -0.04 if K["style"] != "slab" else 0.0, storeys * F)
    return build


# --- the ground floor ---------------------------------------------------------------------------

LOBBY_Z = -0.25        # the lobby glass's face (the generated kits')
TRANSOM = 3.2
FASCIA = 0.7           # the band at the lobby's top (the second floor's slab)


def lobby(entrance):
    """The lobby bay: tall glass on mullions from the base to the fascia, a transom over the
    doors' height, the soffit back to the glass; the entrance: a pair of glass doors under the
    transom and a canopy."""
    def build(wall, trim, glass):
        top = G - FASCIA
        # The fascia (the slab over the lobby) flush with the floors above, its soffit.
        box(trim, 0.0, W, top, G, -WALL, 0.0 if K["style"] != "slab" else 0.06, K["lobby_top"],
            "stone" if K["style"] == "slab" else K["strip"], skip=("-z", "-x", "+x"))
        box(trim, 0.0, W, top - 0.01, top, LOBBY_Z, -WALL, K["soffit"], "stone", only=("-y",))
        # Base: a granite (or concrete) sill under the glass.
        box(trim, 0.0, W, 0.0, 0.12, LOBBY_Z, LOBBY_Z + 0.06, GRANITE, "stone", skip=("-z", "-x", "+x", "-y"))
        if entrance:
            box(glass, 0.0, W, TRANSOM + 0.08, top, LOBBY_Z - 0.01, LOBBY_Z, VISION, only=("+z",))
        else:
            box(glass, 0.0, W, 0.12, top, LOBBY_Z - 0.01, LOBBY_Z, VISION, only=("+z",))
        # Mullion: by style, deep (Seagram's bronze, a glass fin's steel shoe), the transom.
        deep = {"ibeam": 0.16, "unitised": 0.30, "slab": 0.08}[K["style"]]
        frame_box(trim, -0.05, 0.05, 0.0, top, LOBBY_Z - 0.01, LOBBY_Z + 0.04, skip=("-z", "-y", "+y"))
        if lod() < 2:
            frame_box(trim, -0.012, 0.012, 0.0, top, LOBBY_Z + 0.04, LOBBY_Z + deep, skip=("-z", "-y", "+y"))
            if K["style"] == "ibeam":
                frame_box(trim, -0.04, 0.04, 0.0, top, LOBBY_Z + deep, LOBBY_Z + deep + 0.015, skip=("-z", "-y", "+y"))
        frame_box(trim, 0.0, W, TRANSOM, TRANSOM + 0.08, LOBBY_Z - 0.01, LOBBY_Z + 0.04, skip=("-z", "-x", "+x"))
        if not entrance:
            return
        # The doors' frame in the glass line, the doors (door objects), the threshold.
        jamb = 0.06
        frame_box(trim, 0.05, 0.05 + jamb, 0.0, TRANSOM, LOBBY_Z - 0.03, LOBBY_Z + 0.03, skip=("-z", "-y", "+y"))
        frame_box(trim, W - 0.05 - jamb, W - 0.05, 0.0, TRANSOM, LOBBY_Z - 0.03, LOBBY_Z + 0.03, skip=("-z", "-y", "+y"))
        frame_box(trim, 0.05, W - 0.05, 2.45, 2.53, LOBBY_Z - 0.03, LOBBY_Z + 0.03, skip=("-z", "-x", "+x"))
        box(glass, 0.05 + jamb, W - 0.05 - jamb, 2.53, TRANSOM, LOBBY_Z - 0.02, LOBBY_Z - 0.01, VISION, only=("+z",))
        box(trim, 0.05, W - 0.05, -0.01, 0.005, LOBBY_Z - 0.3, LOBBY_Z + 0.3, GRANITE, "stone", only=("+y",))
        leaf = (W - 0.1 - 2 * jamb) / 2 - 0.004
        x0, x1 = 0.05 + jamb, W - 0.05 - jamb
        kt.door(K["door"], x0, 0.0, LOBBY_Z + 0.03, leaf, 2.45, "left")
        kt.door(K["door"], x1, 0.0, LOBBY_Z + 0.03, leaf, 2.45, "right")
        canopy(trim, glass)
    return build


def canopy(trim, glass):
    """The entrance canopy, 3.5 m up, out 2.4 m and 0.3 m past the bay each side (the generated
    kits'): Seagram's glass on bronze, a stainless box, a concrete slab."""
    kind = K["canopy"]
    x0, x1, y, out = -0.3, W + 0.3, 3.5, 2.4
    if kind == "glass":
        if lod() == 2:
            frame_box(trim, x0, x1, y, y + 0.18, 0.0, out, skip=("-z",))
            return
        for x in (x0, x1 - 0.06):                                                   # the side beams
            frame_box(trim, x, x + 0.06, y, y + 0.18, 0.0, out, skip=("-z",))
        frame_box(trim, x0, x1, y, y + 0.18, out - 0.06, out, skip=("-z",))          # the front beam
        for k in range(1, 4):                                                        # the purlins
            z = out * k / 4
            frame_box(trim, x0 + 0.06, x1 - 0.06, y + 0.10, y + 0.16, z - 0.025, z + 0.025)
        # The canopy's glass: a dark plate on the trim (the glass part is the facade's room glass,
        # facing +z only).
        box(trim, x0 + 0.06, x1 - 0.06, y + 0.16, y + 0.18, 0.0, out - 0.06, (0.16, 0.18, 0.19), "metal",
            only=("+y", "-y"))
        # Hangers back to the wall.
        if lod() == 0:
            for x in (x0 + 0.03, x1 - 0.03):
                kt.beam(trim, (x, y + 0.18, out - 0.1), (x, y + 1.5, 0.0), 0.03, 0.03, K["frame"], K["strip"])
    elif kind == "steel":
        frame_box(trim, x0, x1, y, y + 0.30, 0.0, out, skip=("-z",), bevel=0.01)
        if lod() < 2:
            box(trim, x0 + 0.1, x1 - 0.1, y - 0.005, y, 0.2, out - 0.1, (0.85, 0.82, 0.70), "metal", only=("-y",))
    else:
        box(trim, x0, x1, y, y + 0.35, 0.0, out, CONCRETE, "stone", skip=("-z",), bevel=0.01)
        if lod() < 2:
            for x in (x0 + 0.1, x1 - 0.18):                                          # two steel posts
                frame_box(trim, x, x + 0.08, 0.0, y, out - 0.3, out - 0.22)


# --- the crown ----------------------------------------------------------------------------------

def crown_screen(wall, trim, glass):
    """The mechanical floors' screen: louvres behind the mullions carried on up, a coping."""
    if lod() == 2:
        frame_box(trim, 0.0, W, 0.0, C, -0.6, 0.12, skip=("-z", "-x", "+x", "-y"))
        return
    box(trim, 0.0, W, 0.0, C, -0.6, -0.55, kt.IRON, "metal", only=("+z",))              # the dark plenum
    y = 0.15
    step = 0.20 if lod() == 0 else 0.40
    while y < C - 0.25:
        frame_box(trim, 0.0, W, y, y + 0.08, -0.22, 0.02, skip=("-x", "+x"))           # a louvre blade
        y += step
    frame_box(trim, 0.0, W, C - 0.15, C, -0.6, 0.12, skip=("-x", "+x"))                   # the coping
    mullion(trim, 0.0, 0.0, C - 0.15)


def crown_glass_parapet(wall, trim, glass):
    """A glass parapet (sky behind it, no room) on the mullions, a coping."""
    box(glass, 0.0, W, 0.0, C, GLASS_Z - 0.01, GLASS_Z, PARAPET_GLASS, only=("+z",))
    frame_box(trim, 0.0, W, C - 0.10, C, -0.10, 0.08, skip=("-x", "+x"))
    frame_box(trim, 0.0, W, -0.04, 0.04, GLASS_Z - 0.01, 0.02, skip=("-z", "-x", "+x"))
    if lod() < 2:
        frame_box(trim, -0.03, 0.03, 0.0, C - 0.10, GLASS_Z - 0.01, 0.05, skip=("-z", "-y", "+y"))


def crown_parapet(wall, trim, glass):
    """A setback's roof edge: a low parapet, its coping."""
    frame_box(trim, 0.0, W, 0.0, 1.1, -0.25, 0.1, skip=("-x", "+x", "-y"), bevel=0.01)
    if lod() == 0:
        frame_box(trim, 0.0, W, 1.0, 1.1, 0.1, 0.13, skip=("-x", "+x", "-z"))


def corner_pier(wall, trim, glass):
    """The corner column, unit height (scaled to the wall's), centred on the corner: plain
    colour (the wall material's untextured faces)."""
    colour = CONCRETE if K["style"] == "slab" else K["frame"]
    box(wall, -0.3, 0.3, 0.0, 1.0, -0.3, 0.3, colour, skip=("-y",), alpha=0.0)


def cap_profile():
    return [(0.0, 0.0), (0.10, 0.0), (0.10, 1.0), (0.12, 1.0), (0.12, 1.1), (0.0, 1.1)]


MODULE_PATH = f"Assets/Buildings/Kits/{KIT}/Modules/"

MODULES = {
    "floor_block4": (floor_block(4), "floor.block4", F, MODULE_PATH, "Modules"),
    "floor_block1": (floor_block(1), "floor.block1", F, MODULE_PATH, "Modules"),
    "ground_lobby": (lobby(False), "ground.lobby", G, MODULE_PATH, "Modules"),
    "ground_entrance": (lobby(True), "ground.entrance", G, MODULE_PATH, "Modules"),
    "crown_screen": (crown_screen, "crown.screen", C, MODULE_PATH, "Modules"),
    "crown_screen__glass_parapet": (crown_glass_parapet, "crown.screen", C, MODULE_PATH, "Modules"),
    "crown_parapet": (crown_parapet, "crown.parapet", 1.1, MODULE_PATH, "Modules"),
    "corner": (corner_pier, "corner", 1.0, MODULE_PATH, "Modules"),
    "corner_outer": (corner_pier, "corner.outer", 1.0, MODULE_PATH, "Modules"),
    "corner_inner": (kt.corner_inner, "corner.inner", 1.0, MODULE_PATH, "Modules"),
    "crown_corner": (kt.make_crown_corner(cap_profile, K["frame"], K["strip"]), "crown.corner", 1.1, MODULE_PATH,
                     "Modules"),
    "core_stair": (kt.core(False, 7.0, 9.0), "core.stair", F, MODULE_PATH, "Modules"),
    "core_top": (kt.core(True, 7.0, 9.0), "core.top", F, MODULE_PATH, "Modules"),
}

TRIM_ONLY = {"floor_block4", "floor_block1", "ground_lobby", "ground_entrance", "crown_screen",
             "crown_screen__glass_parapet", "crown_parapet", "crown_corner"}

SPEC = kt.KitSpec(f"{KIT} (modelled)", f"Assets/Buildings/Kits/{KIT}/kit.json", GRID, MODULES,
                  trim_only=TRIM_ONLY, single_level={"corner", "corner_outer", "corner_inner", "core_stair",
                                                     "core_top"},
                  blend=f"kit_glass_{KIT}.blend")

if __name__ == "__main__":
    kt.model(SPEC)
