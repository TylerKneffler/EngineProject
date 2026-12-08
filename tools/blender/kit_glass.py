"""The modelled glass and concrete tower kits (run by tools/apocalypse_kits.py <Kit>: the
KITS below; the job's "kit" picks one).

Run: blender --background --python tools/blender/kit_glass.py -- <job.json>

Curtain walls and concrete frames on the generated kits' grid and module names
(tools/building_kit.py glass_tower(): 5 ft (1.524 m) bays unless the kit sets its own, one bay a
block unless it sets blockBays, blocks of one and four storeys, rooms two bays wide), each after its references (.local/reference-images/kits/<kit>):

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
  ConcreteGridTower       a cast-in-place concrete grid (Kips Bay Towers): a
                          concrete column on every bay line and a slab band at every floor, in
                          the wall material (textured concrete), the windows set 0.5 m deep
                          in dark frames over an AC grille; a lobby behind concrete columns
                          standing free on the sidewalk, a concrete parapet over a louvred screen
  PrecastFinTower         precast concrete panels and fins (the MetLife / Pan Am Building): a
                          light-tan panel a storey tall and 1.829 m wide around a 1.22 x 2.44 m
                          window set 0.12 m in, a tapered fin 0.33 m proud on every bay line; the
                          fins carried down past the lobby glass and up past a louvred top
  SteelDiagridTower       a flush curtain wall behind a stainless steel diagrid (the Hearst
                          Tower): four-bay, four-storey blocks, one X of the diagrid each (the
                          Hearst's angle, its diamonds half the size: the blocks do not
                          alternate), a tall lobby on steel columns under the nodes
  ConcreteFrameMidrise    broad concrete piers and set-back window strips (the Adam Clayton
                          Powell Jr. State Office Building): two-bay blocks, dark spandrel
                          panels and bronze lights, an arcade at the ground, a solid attic
  ArtDecoTower            limestone piers and window strips (30 Rockefeller Plaza, the Empire
                          State Building): a coursed limestone pier on every bay line, the strip
                          set back between them, ribbed dark cast-aluminium spandrels, paired
                          double-hung windows on stone sills; a limestone base with tall bronze
                          shop windows, the entrance under a cast grille; pier tops stepped
                          past a slotted parapet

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
GRID_CONCRETE = (0.50, 0.49, 0.46)   # the grid's cast concrete (the wall material's tone)
PRECAST = (0.68, 0.64, 0.56)         # MetLife's light-tan precast (Mo-Sai aggregate)
STAINLESS = (0.66, 0.68, 0.70)       # the diagrid's stainless cladding
FRAME_CONCRETE = (0.70, 0.68, 0.63)  # the Harlem office's light concrete piers
LIMESTONE = (0.72, 0.68, 0.60)       # Indiana limestone, a little weathered (30 Rockefeller Plaza)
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
    # Kips Bay Towers (references): 2.75 m floors, a slab band 0.85 m deep up to the sill, slim
    # columns, the windows 0.5 m back.
    "ConcreteGridTower": dict(F=2.75, G=5.5, frame=ALU_DARK, strip="stone", spandrel=0.85, spandrel_glass=None,
                              style="grid", door="StorefrontAluminium", lobby_top=GRID_CONCRETE, soffit=CONCRETE,
                              canopy="slab", wall=0.55),
    # The MetLife (Pan Am) Building: light-tan precast panels 6 ft (1.829 m) wide and a storey
    # tall around a 4 x 8 ft (1.22 x 2.44 m) window, tapered fins 13 in (0.33 m) proud on every
    # bay line.
    "PrecastFinTower": dict(F=4.17, G=6.0, bay=1.829, frame=ALU_DARK, strip="stone", spandrel=0.95,
                            spandrel_glass=None, style="fin", door="StorefrontAluminium", lobby_top=PRECAST,
                            soffit=PRECAST, canopy="slab", wall=0.15),
    # The Hearst Tower: a flush curtain wall behind a stainless-clad steel diagrid, its nodes
    # four storeys apart; a block is four bays (6.1 m) and four storeys, one X of the diagrid.
    "SteelDiagridTower": dict(F=4.1, G=6.0, blockBays=4, frame=SILVER, strip="stone", spandrel=0.5,
                              spandrel_glass=(0.78, 0.80, 0.82), style="diagrid", door="StorefrontAluminium",
                              lobby_top=STAINLESS, soffit=SILVER, canopy="steel"),
    # The Adam Clayton Powell Jr. State Office Building (Harlem, 1973): broad light concrete
    # piers on every second bay line, window strips set back between them (dark spandrel
    # panels, bronze lights), the ground floor an arcade behind the piers, a solid attic band.
    "ConcreteFrameMidrise": dict(F=3.66, G=5.0, blockBays=2, frame=BRONZE_DARK, strip="stone", spandrel=0.9,
                                 spandrel_glass=None, style="frame", door="StorefrontBronze",
                                 lobby_top=GRID_CONCRETE, soffit=CONCRETE, canopy="slab", wall=0.45),
    # 30 Rockefeller Plaza (1933) and the Empire State Building (1931): limestone piers 0.9 m
    # wide on a 2.5 m bay, a 1.6 m window strip 0.22 m behind them, 12.5 ft (3.81 m) floors,
    # a dark ribbed spandrel from the floor to the sill, paired double-hung sashes.
    "ArtDecoTower": dict(F=3.81, G=6.0, bay=2.5, frame=(0.17, 0.15, 0.13), strip="stone", spandrel=1.0,
                         spandrel_glass=None, style="deco", door="StorefrontBronze", lobby_top=LIMESTONE,
                         soffit=LIMESTONE, canopy="slab", wall=0.3),
}
KIT = kt.JOB.get("kit", "GlassTowerModernist")
K = KITS[KIT]
F, G = K["F"], K["G"]
W = K.get("bay", W)                 # the bay (the room grid's unit)
BAYS = K.get("blockBays", 1)        # bays in a module (a block); MW its width
MW = W * BAYS
GRID = {"bay": W, "ground": G, "floor": F, "crown": C, "firstFloorRaise": 0.0, "wall": K.get("wall", WALL), "crownDepth": 0.12,
        "pierHalf": 0.3, "roomBays": 2, "blockBays": BAYS}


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
        if K["style"] in STOREYS:
            for k in range(storeys):
                STOREYS[K["style"]](wall, trim, glass, k * F)
            if K["style"] == "fin":
                fin(wall, 0.0, 0.0, storeys * F)
            elif K["style"] == "diagrid":
                diagrid(trim, storeys)
            return
        for k in range(storeys):
            storey(trim, glass, k * F)
        mullion(trim, 0.0, -0.04 if K["style"] != "slab" else 0.0, storeys * F)
    return build


# --- the concrete grid (ConcreteGridTower) ------------------------------------------------------

GRID_DEPTH = 0.50      # the window's glass behind the grid's face
COLUMN = 0.15          # half the column's width (centred on the bay line)
AC_GRILLE = 0.36       # the through-wall air conditioners' grille at the window's foot


def grid_column(wall, x, y0, y1, depth=GRID_DEPTH):
    """A grid column centred on the bay line x, its face on the facade, its sides the reveals of
    the openings either side (wall material: textured concrete)."""
    faces = ("+z",) if lod() == 2 else ("+z", "-x", "+x")
    box(wall, x - COLUMN, x + COLUMN, y0, y1, -depth, 0.0, GRID_CONCRETE, only=faces, alpha=1.0,
        bevel=0.025 if lod() == 0 else 0.0)


def grid_storey(wall, trim, glass, y0):
    """One storey of the grid bay: the slab band (its soffit the head of the window under it, its
    top the sill), the column on the bay line, the deep-set window: a dark frame, the air
    conditioners' grille across its foot, the reflective glass over it."""
    sp = K["spandrel"]
    band = ("+z",) if lod() == 2 else ("+z", "+y", "-y")
    box(wall, 0.0, W, y0, y0 + sp, -GRID_DEPTH, 0.0, GRID_CONCRETE, only=band, alpha=1.0,
        bevel=0.025 if lod() == 0 else 0.0)
    grid_column(wall, 0.0, y0 + sp, y0 + F)
    x0, x1, g0, g1 = COLUMN, W - COLUMN, y0 + sp, y0 + F
    z = -GRID_DEPTH
    box(glass, x0, x1, g0 + AC_GRILLE, g1, z - 0.01, z, VISION, only=("+z",))
    box(trim, x0, x1, g0, g0 + AC_GRILLE, z - 0.02, z - 0.01, kt.IRON, "metal", only=("+z",))
    if lod() == 2:
        return
    # The frame: head, sill, jambs; the hopper's rail and its own frame.
    t = 0.05
    frame_box(trim, x0, x1, g1 - t, g1, z - 0.01, z + 0.05, skip=("-z", "-x", "+x"))
    frame_box(trim, x0, x1, g0, g0 + t, z - 0.01, z + 0.05, skip=("-z", "-x", "+x"))
    frame_box(trim, x0, x0 + t, g0 + t, g1 - t, z - 0.01, z + 0.05, skip=("-z", "-y", "+y"))
    frame_box(trim, x1 - t, x1, g0 + t, g1 - t, z - 0.01, z + 0.05, skip=("-z", "-y", "+y"))
    rail = g0 + AC_GRILLE
    frame_box(trim, x0 + t, x1 - t, rail - 0.03, rail + 0.03, z - 0.01, z + 0.04, skip=("-z", "-x", "+x"))
    # The grille's louvres (a slat every 5 cm); the window's mid rail.
    slats = 5 if lod() == 0 else 2
    for k in range(slats):
        y = g0 + t + (AC_GRILLE - t - 0.03) * (k + 0.5) / slats
        box(trim, x0 + t, x1 - t, y - 0.012, y + 0.012, z - 0.01, z + 0.02, (0.20, 0.20, 0.21), "metal",
            skip=("-z", "-x", "+x"))
    mid = (x0 + x1) / 2
    frame_box(trim, mid - 0.025, mid + 0.025, rail + 0.03, g1 - t, z - 0.01, z + 0.04, skip=("-z", "-y", "+y"))


def grid_lobby(entrance):
    """The grid's ground floor: the columns carried down free of the glass (the glass set back
    to the lobby line behind them), the second floor's band over them; the entrance a single
    glass door in an aluminium frame and a concrete canopy."""
    LOBBY_Z = -(GRID_DEPTH + 0.05)   # the lobby glass at the back of the columns (a shaded arcade)

    def build(wall, trim, glass):
        top = G - FASCIA
        box(wall, 0.0, W, top, G, -WALL, 0.0, GRID_CONCRETE, only=("+z", "-y") if lod() < 2 else ("+z",),
            alpha=1.0)
        box(wall, -COLUMN, COLUMN, 0.0, top, LOBBY_Z, 0.0, GRID_CONCRETE,
            only=("+z", "-x", "+x") if lod() < 2 else ("+z",), alpha=1.0)
        box(trim, 0.0, W, top - 0.01, top, LOBBY_Z, -WALL, K["soffit"], "stone", only=("-y",))
        box(trim, COLUMN, W - COLUMN, 0.0, 0.12, LOBBY_Z, LOBBY_Z + 0.06, GRANITE, "stone",
            skip=("-z", "-x", "+x", "-y"))
        x0, x1 = COLUMN, W - COLUMN
        if entrance:
            box(glass, x0, x1, TRANSOM + 0.08, top, LOBBY_Z - 0.01, LOBBY_Z, VISION, only=("+z",))
        else:
            box(glass, x0, x1, 0.12, top, LOBBY_Z - 0.01, LOBBY_Z, VISION, only=("+z",))
        frame_box(trim, x0, x1, TRANSOM, TRANSOM + 0.08, LOBBY_Z - 0.01, LOBBY_Z + 0.04, skip=("-z", "-x", "+x"))
        if not entrance:
            return
        jamb = 0.06
        frame_box(trim, x0, x0 + jamb, 0.0, TRANSOM, LOBBY_Z - 0.03, LOBBY_Z + 0.03, skip=("-z", "-y", "+y"))
        frame_box(trim, x1 - jamb, x1, 0.0, TRANSOM, LOBBY_Z - 0.03, LOBBY_Z + 0.03, skip=("-z", "-y", "+y"))
        frame_box(trim, x0, x1, 2.45, 2.53, LOBBY_Z - 0.03, LOBBY_Z + 0.03, skip=("-z", "-x", "+x"))
        box(glass, x0 + jamb, x1 - jamb, 2.53, TRANSOM, LOBBY_Z - 0.02, LOBBY_Z - 0.01, VISION, only=("+z",))
        box(trim, x0, x1, -0.01, 0.005, LOBBY_Z - 0.3, LOBBY_Z + 0.3, GRANITE, "stone", only=("+y",))
        kt.door(K["door"], x0 + jamb, 0.0, LOBBY_Z + 0.03, x1 - x0 - 2 * jamb - 0.004, 2.45, "left")
        canopy(trim, glass)
    return build


def grid_crown(wall, trim, glass):
    """The grid's top: the columns carried up through a louvred mechanical screen, a deep
    concrete parapet band over it."""
    band = 1.2
    grid_column(wall, 0.0, 0.0, C - band)
    box(wall, 0.0, W, C - band, C, -GRID_DEPTH, 0.0, GRID_CONCRETE,
        only=("+z", "-y", "+y") if lod() < 2 else ("+z", "+y"), alpha=1.0)
    box(trim, COLUMN, W - COLUMN, 0.0, C - band, -0.6, -0.55, kt.IRON, "metal", only=("+z",))
    if lod() == 2:
        return
    y = 0.15
    step = 0.20 if lod() == 0 else 0.40
    while y < C - band - 0.1:
        frame_box(trim, COLUMN, W - COLUMN, y, y + 0.08, -0.54, -0.40, skip=("-x", "+x"))
        y += step


def grid_parapet(wall, trim, glass):
    """A setback's roof edge in the grid (and the other concrete kits): a concrete upstand."""
    box(wall, 0.0, MW, 0.0, 1.1, -0.25, 0.0, WALL_TONE.get(K["style"], GRID_CONCRETE), only=("+z", "+y", "-z"),
        alpha=1.0)


def window_frame(trim, x0, x1, g0, g1, z, t=0.05, mid=None, rail=None):
    """A window's frame in the glass line z: head, sill, jambs; a mullion at mid, a rail at y."""
    frame_box(trim, x0, x1, g1 - t, g1, z - 0.01, z + 0.05, skip=("-z", "-x", "+x"))
    frame_box(trim, x0, x1, g0, g0 + t, z - 0.01, z + 0.05, skip=("-z", "-x", "+x"))
    frame_box(trim, x0, x0 + t, g0 + t, g1 - t, z - 0.01, z + 0.05, skip=("-z", "-y", "+y"))
    frame_box(trim, x1 - t, x1, g0 + t, g1 - t, z - 0.01, z + 0.05, skip=("-z", "-y", "+y"))
    if mid is not None:
        frame_box(trim, mid - 0.03, mid + 0.03, g0 + t, g1 - t, z - 0.01, z + 0.04, skip=("-z", "-y", "+y"))
    if rail is not None:
        frame_box(trim, x0 + t, x1 - t, rail - 0.03, rail + 0.03, z - 0.01, z + 0.04, skip=("-z", "-x", "+x"))


# --- precast panels and fins (PrecastFinTower) --------------------------------------------------

FIN_HALF, FIN_TIP, FIN_OUT = 0.15, 0.05, 0.33   # the fin's half width at the panel, at its edge; its depth
WIN_W, WIN_H, SILL = 1.22, 2.44, 0.95           # the panel's window (4 x 8 ft), its sill over the floor
PANEL_RECESS = 0.12                             # the window's glass behind the panel's face


def fin(wall, x, y0, y1, caps=(False, False)):
    """A precast fin on the bay line x: tapered, 0.33 m proud of the panels (textured)."""
    if lod() == 2:
        box(wall, x - FIN_HALF, x + FIN_HALF, y0, y1, 0.0, FIN_OUT, PRECAST, only=("+z", "-x", "+x"), alpha=1.0)
        return
    section = [(x - FIN_HALF, 0.0), (x + FIN_HALF, 0.0), (x + FIN_TIP, FIN_OUT), (x - FIN_TIP, FIN_OUT)]
    prism(wall, section, y0, y1, "y", PRECAST, caps=caps, skip_edges=(0,), alpha=1.0, smooth=False)


def fin_storey(wall, trim, glass, y0):
    """One storey's precast panel: the window 1.22 x 2.44 m set 0.12 m in, its reveals in the
    panel, a dark aluminium frame with a mid rail; the panel joint at the floor line."""
    x0, x1 = (W - WIN_W) / 2, (W + WIN_W) / 2
    g0, g1 = y0 + SILL, y0 + SILL + WIN_H
    z = -PANEL_RECESS
    reveal = lod() < 2
    bevel = 0.02 if lod() == 0 else 0.0
    box(wall, 0.0, W, y0, g0, z, 0.0, PRECAST, only=("+z", "+y") if reveal else ("+z",), alpha=1.0, bevel=bevel)
    box(wall, 0.0, W, g1, y0 + F, z, 0.0, PRECAST, only=("+z", "-y") if reveal else ("+z",), alpha=1.0, bevel=bevel)
    box(wall, 0.0, x0, g0, g1, z, 0.0, PRECAST, only=("+z", "+x") if reveal else ("+z",), alpha=1.0)
    box(wall, x1, W, g0, g1, z, 0.0, PRECAST, only=("+z", "-x") if reveal else ("+z",), alpha=1.0)
    box(glass, x0, x1, g0, g1, z - 0.01, z, VISION, only=("+z",))
    if lod() == 2:
        return
    window_frame(trim, x0, x1, g0, g1, z, t=0.045, rail=g0 + 0.75 * WIN_H)
    if lod() == 0:   # the panel joint at the floor line (a dark sealant line)
        box(trim, FIN_HALF, W - FIN_HALF, y0 - 0.008, y0 + 0.008, -0.01, 0.002, (0.22, 0.21, 0.20), "stone",
            only=("+z",))


def fin_lobby(entrance):
    """The fin tower's ground floor: the fins carried down to the sidewalk, glass behind them, a
    precast fascia over it; the entrance a pair of glass doors and a slab canopy."""
    lobby_z = -0.30

    def build(wall, trim, glass):
        top = G - FASCIA
        box(wall, 0.0, W, top, G, -PANEL_RECESS, 0.0, PRECAST, only=("+z", "-y") if lod() < 2 else ("+z",),
            alpha=1.0, bevel=0.02 if lod() == 0 else 0.0)
        box(trim, 0.0, W, top - 0.01, top, lobby_z, -PANEL_RECESS, K["soffit"], "stone", only=("-y",))
        fin(wall, 0.0, 0.0, G)
        box(wall, -FIN_HALF, FIN_HALF, 0.0, top, lobby_z, 0.0, PRECAST, only=("-x", "+x") if lod() < 2 else (),
            alpha=1.0)
        box(trim, FIN_HALF, W - FIN_HALF, 0.0, 0.12, lobby_z, lobby_z + 0.06, GRANITE, "stone",
            skip=("-z", "-x", "+x", "-y"))
        x0, x1 = FIN_HALF, W - FIN_HALF
        box(glass, x0, x1, (TRANSOM + 0.08) if entrance else 0.12, top, lobby_z - 0.01, lobby_z, VISION, only=("+z",))
        frame_box(trim, x0, x1, TRANSOM, TRANSOM + 0.08, lobby_z - 0.01, lobby_z + 0.04, skip=("-z", "-x", "+x"))
        if entrance:
            doors(trim, glass, x0, x1, lobby_z)
            canopy(trim, glass)
    return build


def fin_crown(wall, trim, glass):
    """The fin tower's top: a louvred mechanical band between the fins, a precast parapet band."""
    band = 1.0
    fin(wall, 0.0, 0.0, C - band)
    box(wall, 0.0, W, C - band, C, -PANEL_RECESS, 0.0, PRECAST,
        only=("+z", "-y", "+y") if lod() < 2 else ("+z", "+y"), alpha=1.0)
    box(trim, FIN_HALF, W - FIN_HALF, 0.0, C - band, -0.45, -0.40, kt.IRON, "metal", only=("+z",))
    if lod() == 2:
        return
    y, step = 0.15, (0.20 if lod() == 0 else 0.40)
    while y < C - band - 0.1:
        frame_box(trim, FIN_HALF, W - FIN_HALF, y, y + 0.08, -0.38, -0.20, skip=("-x", "+x"))
        y += step


def doors(trim, glass, x0, x1, z, width=None):
    """A pair of glass doors centred between x0 and x1 in the glass line z, their frame, the
    transom light over them, the threshold. width: the opening (the whole span by default)."""
    if width is not None:
        mid = (x0 + x1) / 2
        x0, x1 = mid - width / 2, mid + width / 2
    jamb = 0.06
    frame_box(trim, x0, x0 + jamb, 0.0, TRANSOM, z - 0.03, z + 0.03, skip=("-z", "-y", "+y"))
    frame_box(trim, x1 - jamb, x1, 0.0, TRANSOM, z - 0.03, z + 0.03, skip=("-z", "-y", "+y"))
    frame_box(trim, x0, x1, 2.45, 2.53, z - 0.03, z + 0.03, skip=("-z", "-x", "+x"))
    room_glass(glass, x0 + jamb, x1 - jamb, 2.53, TRANSOM, z - 0.01)
    box(trim, x0, x1, -0.01, 0.005, z - 0.3, z + 0.3, GRANITE, "stone", only=("+y",))
    leaf = round((x1 - x0 - 2 * jamb) / 2 - 0.004, 2)
    kt.door(K["door"], x0 + jamb, 0.0, z + 0.03, leaf, 2.45, "left")
    kt.door(K["door"], x1 - jamb, 0.0, z + 0.03, leaf, 2.45, "right")


# --- the steel diagrid (SteelDiagridTower) ------------------------------------------------------

def room_glass(glass, x0, x1, y0, y1, z, colour=VISION):
    """A pane in the glass line z, split at the room lines (every roomBays bays: a glass
    triangle stays inside one room)."""
    room = W * GRID["roomBays"]
    k = int(x0 // room)
    while k * room < x1 - 1e-6:
        a, b = max(x0, k * room), min(x1, (k + 1) * room)
        if b - a > 1e-6:
            box(glass, a, b, y0, y1, z - 0.01, z, colour, only=("+z",))
        k += 1


MEMBER = 0.62          # a diagonal's width across the facade (measured level)
MEMBER_Z = (0.05, 0.58)


def diagrid_storey(wall, trim, glass, y0):
    """One storey of the four-bay block behind the diagrid: flush glass, a fritted band at the
    slab, slim mullions on the bay lines."""
    sp = K["spandrel"]
    room_glass(glass, 0.0, MW, y0, y0 + sp, GLASS_Z, K["spandrel_glass"])
    room_glass(glass, 0.0, MW, y0 + sp, y0 + F, GLASS_Z)
    frame_box(trim, 0.0, MW, y0 - 0.03, y0 + 0.03, GLASS_Z - 0.01, 0.01, skip=("-z", "-x", "+x"))
    if lod() < 2:
        frame_box(trim, 0.0, MW, y0 + sp - 0.02, y0 + sp + 0.02, GLASS_Z - 0.01, 0.0, skip=("-z", "-x", "+x"))
    for b in range(BAYS):
        x = b * W
        frame_box(trim, x - 0.025, x + 0.025, y0, y0 + F, GLASS_Z - 0.01, 0.0 if lod() else 0.04,
                  skip=("-z", "-y", "+y"))


def diagrid(trim, storeys):
    """The block's diagonals: an X corner to corner over four storeys (the neighbours' and the
    blocks' above and below meet it at the corners: a diagrid, nodes four storeys apart and at
    mid-height in the block's middle); a single storey (floor.block1) gets the ring beam only."""
    H = storeys * F
    z0, z1 = MEMBER_Z
    colour = STAINLESS
    if storeys < 4:
        frame_box(trim, 0.0, MW, 0.0, 0.45, GLASS_Z, z1, colour, skip=("-z", "-x", "+x"), bevel=0.01)
        return
    rise = [(0.0, 0.0), (MEMBER, 0.0), (MW, H), (MW - MEMBER, H)]
    fall = [(MW - MEMBER, 0.0), (MW, 0.0), (MEMBER, H), (0.0, H)]
    prism(trim, rise, z0, z1, "z", colour, K["strip"], caps=(False, True), smooth=False)
    prism(trim, fall, z0, z1 - 0.02, "z", colour, K["strip"], caps=(False, True), smooth=False)
    if lod() == 0:   # the node plate at the crossing
        box(trim, MW / 2 - 0.45, MW / 2 + 0.45, H / 2 - 0.3, H / 2 + 0.3, z1, z1 + 0.02, colour, K["strip"],
            skip=("-z",))


def diagrid_lobby(entrance):
    """The diagrid's ground floor: tall glass behind steel columns at the block's ends (under the
    diagrid's nodes), mullions on the bay lines, a stainless fascia; the entrance a pair of
    doors in the middle under a steel canopy."""
    def build(wall, trim, glass):
        top = G - FASCIA
        frame_box(trim, 0.0, MW, top, G, LOBBY_Z, MEMBER_Z[1], K["lobby_top"], skip=("-z", "-x", "+x"))
        box(trim, 0.0, MW, 0.0, 0.12, LOBBY_Z, LOBBY_Z + 0.06, GRANITE, "stone", skip=("-z", "-x", "+x", "-y"))
        frame_box(trim, -0.30, 0.30, 0.0, top, LOBBY_Z, MEMBER_Z[1], STAINLESS, skip=("-z", "-y"), bevel=0.01)
        mid = MW / 2
        opening = 1.42
        for b in range(1, BAYS):
            x = b * W
            if entrance and abs(x - mid) < opening / 2 + 0.05:
                continue
            frame_box(trim, x - 0.04, x + 0.04, 0.0, top, LOBBY_Z - 0.01, LOBBY_Z + 0.20, skip=("-z", "-y", "+y"))
        if entrance:
            x0, x1 = mid - opening / 2, mid + opening / 2
            room_glass(glass, 0.3, x0, 0.12, top, LOBBY_Z, VISION)
            room_glass(glass, x1, MW - 0.3, 0.12, top, LOBBY_Z, VISION)
            room_glass(glass, x0, x1, TRANSOM + 0.08, top, LOBBY_Z, VISION)
            doors(trim, glass, x0, x1, LOBBY_Z)
            frame_box(trim, x0 - 0.6, x1 + 0.6, 3.5, 3.8, 0.0, 2.4, skip=("-z",), bevel=0.01)   # the canopy
            if lod() < 2:
                box(trim, x0 - 0.5, x1 + 0.5, 3.495, 3.5, 0.2, 2.3, (0.85, 0.82, 0.70), "stone", only=("-y",))
        else:
            room_glass(glass, 0.3, MW - 0.3, 0.12, top, LOBBY_Z, VISION)
        frame_box(trim, 0.3, MW - 0.3, TRANSOM, TRANSOM + 0.08, LOBBY_Z - 0.01, LOBBY_Z + 0.04,
                  skip=("-z", "-x", "+x"))
    return build


def diagrid_crown(wall, trim, glass):
    """The diagrid's top: a glass parapet on the mullions, the stainless ring beam over it."""
    room_glass(glass, 0.0, MW, 0.0, C - 0.6, GLASS_Z, PARAPET_GLASS)
    frame_box(trim, 0.0, MW, C - 0.6, C, GLASS_Z, MEMBER_Z[1], STAINLESS, skip=("-x", "+x"), bevel=0.01)
    if lod() < 2:
        for b in range(BAYS):
            frame_box(trim, b * W - 0.025, b * W + 0.025, 0.0, C - 0.6, GLASS_Z - 0.01, 0.03, skip=("-z", "-y", "+y"))


# --- the concrete piers and window strips (ConcreteFrameMidrise) --------------------------------

PIER, PIER_DEPTH = 0.45, 0.45   # the pier's half width; the window strip's glass behind the pier's face
SPANDREL_PANEL = (0.13, 0.12, 0.11)   # the strip's dark spandrel panels (bronze-black metal)
ARCADE = 1.6                    # the ground floor's glass behind the piers


def frame_pier(wall, y0, y1, depth=PIER_DEPTH):
    faces = ("+z",) if lod() == 2 else ("+z", "-x", "+x")
    box(wall, -PIER, PIER, y0, y1, -depth, 0.0, FRAME_CONCRETE, only=faces, alpha=1.0,
        bevel=0.03 if lod() == 0 else 0.0)


def frame_storey(wall, trim, glass, y0):
    """One storey of the two-bay block: the broad pier on the block's left line, the window strip
    set back beside it: a dark spandrel panel to the sill, two bronze lights over it, the
    strip's mullions running on through the floors."""
    sp = K["spandrel"]
    frame_pier(wall, y0, y0 + F)
    x0, x1, g0, g1 = PIER, MW, y0 + sp, y0 + F
    z = -PIER_DEPTH
    box(trim, x0, x1, y0, g0, z - 0.01, z + 0.01, SPANDREL_PANEL, "stone", only=("+z",))
    box(glass, x0, x1, g0, g1, z - 0.01, z, VISION, only=("+z",))
    mid = MW / 2
    for x in (x0 + 0.03, mid, MW - PIER - 0.03):   # the strip's mullions, floor to floor
        frame_box(trim, x - 0.03, x + 0.03, y0, y0 + F, z - 0.01, z + (0.09 if lod() < 2 else 0.05),
                  skip=("-z", "-y", "+y"))
    if lod() < 2:
        frame_box(trim, x0, x1, g0 - 0.03, g0 + 0.03, z - 0.01, z + 0.05, skip=("-z", "-x", "+x"))
        frame_box(trim, x0, x1, y0 - 0.025, y0 + 0.025, z - 0.01, z + 0.04, skip=("-z", "-x", "+x"))


def frame_lobby(entrance):
    """The frame's ground floor: an arcade, the piers standing free and the glass 1.6 m behind
    them, the first floor's deep beam over it; the entrance a pair of bronze doors."""
    def build(wall, trim, glass):
        beam = 1.0
        top = G - beam
        box(wall, PIER, MW, top, G, -ARCADE, -0.10, FRAME_CONCRETE,
            only=("+z", "-y") if lod() < 2 else ("+z",), alpha=1.0, bevel=0.02 if lod() == 0 else 0.0)
        frame_pier(wall, 0.0, G, ARCADE)
        box(trim, PIER, MW, -0.01, 0.0, -ARCADE, 0.0, GRANITE, "stone", only=("+y",))   # the arcade's floor
        x0, x1 = PIER, MW
        z = -ARCADE
        if entrance:
            box(glass, x0, x1, TRANSOM + 0.08, top, z - 0.01, z, VISION, only=("+z",))
            frame_box(trim, x0, x1, TRANSOM, TRANSOM + 0.08, z - 0.01, z + 0.04, skip=("-z", "-x", "+x"))
            doors(trim, glass, PIER, MW - PIER, z, width=1.42)
            side = (MW - 2 * PIER - 1.42) / 2
            for a, b in ((x0, x0 + side), (MW - PIER - side, x1)):
                box(glass, a, b, 0.12, TRANSOM, z - 0.01, z, VISION, only=("+z",))
        else:
            box(glass, x0, x1, 0.12, top, z - 0.01, z, VISION, only=("+z",))
            if lod() < 2:
                window_frame(trim, x0, x1, 0.0, top, z, t=0.07, mid=MW / 2, rail=TRANSOM)
    return build


def frame_crown(wall, trim, glass):
    """The frame's top: the piers carried up past a recessed dark band, a solid attic band."""
    band = 1.8
    frame_pier(wall, 0.0, C - band)
    box(wall, 0.0, MW, C - band, C, -PIER_DEPTH, 0.0, FRAME_CONCRETE,
        only=("+z", "-y", "+y") if lod() < 2 else ("+z", "+y"), alpha=1.0, bevel=0.03 if lod() == 0 else 0.0)
    box(trim, PIER, MW, 0.0, C - band, -0.75, -0.70, kt.IRON, "metal", only=("+z",))
    if lod() < 2:
        y, step = 0.15, (0.25 if lod() == 0 else 0.50)
        while y < C - band - 0.1:
            frame_box(trim, PIER, MW, y, y + 0.08, -0.68, -0.52, kt.IRON, skip=("-x", "+x"))
            y += step


# --- limestone piers and window strips (ArtDecoTower) -------------------------------------------

DECO_PIER = 0.45                 # the pier's half width (centred on the bay line)
DECO_RECESS = 0.22               # the window strip behind the pier's face
DECO_SPANDREL = (0.15, 0.14, 0.13)   # cast aluminium spandrels, dark with age
DECO_HEAD = 3.42                 # the window's head over the floor (the sill: the kit's spandrel)
DECO_GRILLE = (0.24, 0.18, 0.11)     # the entrance's cast bronze grille


def deco_pier(wall, y0, y1, half=DECO_PIER, depth=DECO_RECESS):
    """A limestone pier on the bay line: its face on the facade, its sides the strip's reveals."""
    faces = ("+z",) if lod() == 2 else ("+z", "-x", "+x")
    box(wall, -half, half, y0, y1, -depth, 0.0, LIMESTONE, only=faces, alpha=1.0,
        bevel=0.02 if lod() == 0 else 0.0)


def deco_courses(trim, y0, y1, half=DECO_PIER, course=0.76):
    """The pier's stone courses (joints a course apart, 2.5 ft), close up only."""
    if lod() != 0:
        return
    y = y0 + course
    while y < y1 - 0.05:
        box(trim, -half + 0.01, half - 0.01, y - 0.006, y + 0.006, 0.0, 0.002, (0.52, 0.49, 0.44), "stone",
            only=("+z",))
        y += course


def deco_spandrel(trim, x0, x1, y0, y1, z):
    """A dark cast spandrel panel in the strip, its vertical ribs close up."""
    box(trim, x0, x1, y0, y1, z - 0.01, z, DECO_SPANDREL, K["strip"], only=("+z",))
    if lod() == 0:
        n = max(3, int(round((x1 - x0) / 0.16)))
        for k in range(1, n):
            x = x0 + (x1 - x0) * k / n
            box(trim, x - 0.015, x + 0.015, y0 + 0.05, y1 - 0.05, z, z + 0.025, DECO_SPANDREL, K["strip"],
                skip=("-z",))


def deco_storey(wall, trim, glass, y0):
    """One storey of the bay: the pier on the bay's left line, the strip set back beside it: the
    spandrel from the floor to the sill, a stone sill, paired double-hung sashes, a short panel
    over the head."""
    deco_pier(wall, y0, y0 + F)
    deco_courses(trim, y0, y0 + F)
    x0, x1 = DECO_PIER, W - DECO_PIER
    g0, g1 = y0 + K["spandrel"], y0 + DECO_HEAD
    z = -DECO_RECESS
    deco_spandrel(trim, x0, x1, y0, g0, z)
    deco_spandrel(trim, x0, x1, g1, y0 + F, z)
    box(glass, x0, x1, g0, g1, z - 0.01 - 0.04, z - 0.04, VISION, only=("+z",))
    if lod() == 2:
        return
    # The sill: limestone, out a little past the strip.
    box(wall, x0, x1, g0 - 0.06, g0, z, z + 0.06, LIMESTONE, only=("+z", "+y"), alpha=1.0)
    window_frame(trim, x0, x1, g0, g1, z - 0.04, t=0.06, mid=(x0 + x1) / 2, rail=(g0 + g1) / 2 + 0.1)


def deco_lobby(entrance):
    """The limestone base: the piers carried down to a granite plinth, tall shop windows in dark
    bronze between them under a stone band; the entrance a pair of bronze doors under a cast
    grille, in a stepped stone surround."""
    def build(wall, trim, glass):
        band = 0.9
        top = G - band
        z = -DECO_RECESS - 0.08
        deco_pier(wall, 0.0, G, depth=-z)
        deco_courses(trim, 0.0, G)
        box(wall, DECO_PIER, W - DECO_PIER, top, G, z, 0.0, LIMESTONE,
            only=("+z", "-y") if lod() < 2 else ("+z",), alpha=1.0, bevel=0.02 if lod() == 0 else 0.0)
        x0, x1 = DECO_PIER, W - DECO_PIER
        if not entrance:
            box(trim, x0, x1, 0.0, 0.55, z, z + 0.05, GRANITE, "stone", only=("+z", "+y"))   # the plinth
            box(glass, x0, x1, 0.55, top, z - 0.01, z, VISION, only=("+z",))
            if lod() < 2:
                window_frame(trim, x0, x1, 0.55, top, z, t=0.07, mid=(x0 + x1) / 2, rail=TRANSOM)
            return
        # The surround: a second reveal stepped in 0.1 m, the doors in the glass line.
        if lod() < 2:
            for a, b in ((x0, x0 + 0.1), (x1 - 0.1, x1)):
                box(wall, a, b, 0.0, top, z, z + 0.1, LIMESTONE, only=("+z", "-x", "+x"), alpha=1.0)
            box(wall, x0, x1, top - 0.12, top, z, z + 0.1, LIMESTONE, only=("+z", "-y"), alpha=1.0)
        doors(trim, glass, x0 + 0.1, x1 - 0.1, z)
        # The grille over the doors: a bronze panel, its bars and a chevron band close up.
        g0, g1 = TRANSOM + 0.08, top - 0.12
        box(trim, x0 + 0.1, x1 - 0.1, g0, g1, z - 0.02, z - 0.01, DECO_GRILLE, K["strip"], only=("+z",))
        if lod() == 0:
            n = 7
            for k in range(1, n):
                x = x0 + 0.1 + (x1 - x0 - 0.2) * k / n
                box(trim, x - 0.02, x + 0.02, g0, g1, z - 0.01, z + 0.02, DECO_GRILLE, K["strip"], skip=("-z",))
            mid = (x0 + x1) / 2
            for k in range(3):
                y = g0 + 0.25 + 0.3 * k
                prism(trim, [(x0 + 0.2, y), (mid, y + 0.35), (x1 - 0.2, y), (x1 - 0.2, y + 0.06), (mid, y + 0.41),
                             (x0 + 0.2, y + 0.06)], z - 0.01, z + 0.03, "z", DECO_GRILLE, K["strip"],
                      caps=(False, True), smooth=False)
    return build


def deco_crown(wall, trim, glass):
    """The top over the last floor (30 Rockefeller Plaza's setbacks): the piers carried up and
    stepped in at their tops, the strip closed by a limestone panel with three dark slots."""
    step = 0.45
    deco_pier(wall, 0.0, C - step)
    deco_pier(wall, C - step, C, half=DECO_PIER - 0.12)
    deco_courses(trim, 0.0, C - step)
    x0, x1 = DECO_PIER, W - DECO_PIER
    z = -DECO_RECESS
    top = C - 2 * step
    box(wall, x0, x1, 0.0, top, z, z + 0.08, LIMESTONE, only=("+z", "+y") if lod() < 2 else ("+z",), alpha=1.0)
    if lod() == 2:
        return
    width = (x1 - x0) / 7
    for k in (1, 3, 5):   # the slots, the last floor's light-and-air openings
        a = x0 + width * k
        box(trim, a, a + width, top - 2.0, top - 0.35, z + 0.05, z + 0.081, (0.10, 0.10, 0.10), "stone", only=("+z",))


STOREYS = {"grid": grid_storey, "fin": fin_storey, "diagrid": diagrid_storey, "frame": frame_storey,
           "deco": deco_storey}
WALL_TONE = {"grid": GRID_CONCRETE, "fin": PRECAST, "frame": FRAME_CONCRETE, "deco": LIMESTONE}


# --- the ground floor ---------------------------------------------------------------------------

LOBBY_Z = -0.25        # the lobby glass's face (the generated kits')
TRANSOM = 3.2
FASCIA = 0.7           # the band at the lobby's top (the second floor's slab)


def lobby(entrance):
    if K["style"] in ("grid", "fin", "diagrid", "frame", "deco"):
        return {"grid": grid_lobby, "fin": fin_lobby, "diagrid": diagrid_lobby, "frame": frame_lobby,
                "deco": deco_lobby}[K["style"]](entrance)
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
    frame_box(trim, 0.0, MW, 0.0, 1.1, -0.25, 0.1, skip=("-x", "+x", "-y"), bevel=0.01)
    if lod() == 0:
        frame_box(trim, 0.0, MW, 1.0, 1.1, 0.1, 0.13, skip=("-x", "+x", "-z"))


def corner_pier(wall, trim, glass):
    """The corner column, unit height (scaled to the wall's), centred on the corner: plain
    colour (the wall material's untextured faces)."""
    if K["style"] in WALL_TONE:   # a concrete pier (textured)
        box(wall, -0.3, 0.3, 0.0, 1.0, -0.3, 0.3, WALL_TONE[K["style"]], skip=("-y",), alpha=1.0)
        return
    colour = CONCRETE if K["style"] == "slab" else STAINLESS if K["style"] == "diagrid" else K["frame"]
    box(wall, -0.3, 0.3, 0.0, 1.0, -0.3, 0.3, colour, skip=("-y",), alpha=0.0)


def cap_profile():
    return [(0.0, 0.0), (0.10, 0.0), (0.10, 1.0), (0.12, 1.0), (0.12, 1.1), (0.0, 1.1)]


MODULE_PATH = f"Assets/Buildings/Kits/{KIT}/Modules/"

STYLE = K["style"]
CROWNS = {"grid": grid_crown, "fin": fin_crown, "diagrid": diagrid_crown, "frame": frame_crown,
          "deco": deco_crown}
MODULES = {
    "floor_block4": (floor_block(4), "floor.block4", F, MODULE_PATH, "Modules"),
    "floor_block1": (floor_block(1), "floor.block1", F, MODULE_PATH, "Modules"),
    "ground_lobby": (lobby(False), "ground.lobby", G, MODULE_PATH, "Modules"),
    "ground_entrance": (lobby(True), "ground.entrance", G, MODULE_PATH, "Modules"),
    "crown_screen": (CROWNS.get(STYLE, crown_screen), "crown.screen", C, MODULE_PATH, "Modules"),
    "crown_parapet": (grid_parapet if STYLE in WALL_TONE else crown_parapet, "crown.parapet", 1.1, MODULE_PATH,
                      "Modules"),
    "corner": (corner_pier, "corner", 1.0, MODULE_PATH, "Modules"),
    "corner_outer": (corner_pier, "corner.outer", 1.0, MODULE_PATH, "Modules"),
    "corner_inner": (kt.corner_inner, "corner.inner", 1.0, MODULE_PATH, "Modules"),
    "crown_corner": (kt.make_crown_corner(cap_profile, WALL_TONE.get(STYLE, STAINLESS if STYLE == "diagrid"
                                                                     else K["frame"]), K["strip"]),
                     "crown.corner", 1.1, MODULE_PATH, "Modules"),
    "core_stair": (kt.core(False, 7.0, 9.0), "core.stair", F, MODULE_PATH, "Modules"),
    "core_top": (kt.core(True, 7.0, 9.0), "core.top", F, MODULE_PATH, "Modules"),
}

if STYLE not in CROWNS:   # the curtain walls' glass parapet (the others' tops are their own)
    MODULES["crown_screen__glass_parapet"] = (crown_glass_parapet, "crown.screen", C, MODULE_PATH, "Modules")
# Trim-only modules (no wall body); the concrete kits carry their concrete in the wall part.
if STYLE in WALL_TONE:
    TRIM_ONLY = {"crown_corner"}
else:
    TRIM_ONLY = {"floor_block4", "floor_block1", "ground_lobby", "ground_entrance", "crown_screen",
                 "crown_screen__glass_parapet", "crown_parapet", "crown_corner"}

SPEC = kt.KitSpec(f"{KIT} (modelled)", f"Assets/Buildings/Kits/{KIT}/kit.json", GRID, MODULES,
                  trim_only=TRIM_ONLY, single_level={"corner", "corner_outer", "corner_inner", "core_stair",
                                                     "core_top"},
                  blend=f"kit_glass_{KIT}.blend")

if __name__ == "__main__":
    kt.model(SPEC)
