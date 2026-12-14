"""Ruined buildings of the abandoned city (.md/apocalypse_notes.md "Ruin rule"): picks which
kit buildings are ruined, assembles the partly collapsed ones lower and leaves the collapsed
ones out, and lays the setting's ruin pieces (Assets/Apocalypse/Ruins, pieces.json) on them
as placements in two object layers of the setting's object archive
(Assets/Apocalypse/Terrain/Manhattan/world.objects):

  Ruins          large pieces: pancake stacks, rubble heaps, piles, wall ends, corner stubs,
                 hanging slab edges, street blockages
  Ruin debris    small pieces: bricks, chunks, glass shards, beams, pipes, rebar, sheets

The rule's settings are Assets/Apocalypse/Ruins/ruin_rule.json (every parameter documented
in its "_doc"): seed, district noise (scale in metres, octaves, persistence, weight against
the per-building hash), the share of the kit buildings in each state, the most ruined in
all, exclusions (landmarks; floors limits for full and partial collapse; the glass kits'
worst state; a radius kept intact around named viewpoints) and the pieces per state.

Only the kit buildings take part (city_kit_test.py step 3, "resolved": walk-ups, row houses,
lofts, glass blocks); what city_kit_test keeps (landmarks with their own meshes,
institutional and industrial buildings, odd footprints) never does. Each building's damage
score is weight * N + (1 - weight) * H: N the quantile of seeded fractal gradient (Perlin)
noise at the lot's front middle among the city's (so damage clusters in districts), H a hash
of seed and BIN (so neighbours differ). Scores above the quantiles the shares give become, from
the top, Collapsed, Partly collapsed, Damaged; an exclusion moves a building to the next
lighter state. States:

  Intact            as built.
  Damaged           stands; rubble skirts against its street front, glass shards on the
                    sidewalk, loose debris, sometimes a fallen panel leaning on it. (No
                    broken wall pieces in its facade: the assembled building draws the facade
                    and has no way yet to leave a bay out.)
  Partly collapsed  its top floors gone: assembled with fewer floors (the assembled building
                    keeps its cornice; the kit layer's copy drops cornice and roof props);
                    broken wall ends and corner stubs standing on the new roof line,
                    hanging slab edges over the front, rubble on the roof, a large pile at its
                    base spilling to the curb.
  Collapsed         no building: its lot filled with pancake stacks and rubble heaps (higher
                    for taller buildings), wall stubs at some corners, debris in front; where
                    it fronts a street, sometimes a heap spilling across the roadbed (the only
                    pieces allowed on a roadbed).

Pieces sit on the building's frame (city_kit_test: origin at the front's left end, +x along
the front, the front facing +z), stretched modestly to fit; every piece but the blockages is
kept off the roadbeds (curb margin) and out of other buildings' footprints. Everything is
seeded by the rule's seed and the building's BIN.

What the city draws in the loaded cells are the assembled buildings of the building archive
(TerrainManager.buildingArchive), so the scene is pointed at the setting's copy,
Assets/Apocalypse/Terrain/Manhattan/world.buildings, made from the city's on every run: the
collapsed buildings left out, the partly collapsed ones with fewer floors (records are named
"Building <BIN>"). Their blockout boxes in the object archive (far blocks, colliders) go or
are lowered alike, and the roof furniture and units (apocalypse_street_furniture.py) standing
on a collapsed lot are removed. city_kit_test's "Kit buildings" layer follows the same states
through its hooks. Two camera viewpoints looking at ruins are added to the scene ("Ruins collapsed
view", "Ruins partly collapsed view"; replaced on every run).

The rule runs over every assembled building of the city's archive (city_states; the district
noise's distribution is measured at the buildings, so the shares hold city-wide). On top of
the states:

  Breaches   sections broken out of damaged and partly collapsed buildings (plan_breaches):
             BuildingAssembly.breaches in the archive record, cut by the engine's assembler
             (walls, the floors behind, the rooms on them). A share start at the ground (ways
             in off the street) and are deep enough for a fallen slab to lean up to the first
             floor; the rubble under each is laid here, the way in kept clear.
  Materials  rubble follows the building's kit (rule "materials": brick, stone and cast iron,
             concrete, glass and steel): heaps, loose pieces, wall ends and panels.
  Wrecks     whole destroyed buildings (place_wrecks): a wreck of Assets/Apocalypse/Wrecks
             (tools/apocalypse_wrecks.py: gutted, sliced, bent over or fallen) in place of an
             assembled building it fits, stretched to its lot; one that is bent over or fallen
             only where its front face comes to lie on a building across its street. The
             building's record is collapsed (nothing assembled), the wreck is a placement of
             the "Wrecks" object layer, its rubble piles placements of "Ruins".
  Toppled    (rule "toppled", off: a rigid tower tipped from its base reads wrong) and
  Leaning    buildings tipped a few degrees (tilt_buildings): the record's `pitch`. What hung
             on or stood under a wall that moved or went is removed (clear_ruined_walls).
  Disarray   every furnished building's BuildingAssembly.disarray (rule "disarray").

Called by tools/build_apocalypse_city.py: install() before the kit city is laid out (it sets
city_kit_test's hooks for the kit test's layer), apply(scene text) after the street furniture.
Standalone, it runs the rule again on the built scene; buildings an earlier run collapsed stay
collapsed (.local/apocalypse/ruin_rule/states.json):
  python tools/apocalypse_ruin_rule.py [--dry]      (--dry: the counts only, nothing written)
"""

import bisect
import json
from functools import lru_cache
import math
import random
import re
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_overgrowth as overgrowth   # noqa: E402
import terrain_object_archive as toa          # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
RULE = ASSETS / "Apocalypse" / "Ruins" / "ruin_rule.json"
PIECES = ASSETS / "Apocalypse" / "Ruins" / "pieces.json"
ARCHIVE = overgrowth.ARCHIVE
SCENE = overgrowth.SCENE
STATES = ROOT / ".local" / "apocalypse" / "ruin_rule" / "states.json"
TERRAIN = ASSETS / "Apocalypse" / "Terrain" / "Manhattan"
BUILDINGS_ASSET = "Assets/Apocalypse/Terrain/Manhattan/world.buildings"     # the setting's assembled buildings
CITY_BUILDINGS = "Assets/City/Manhattan/Terrain/world.buildings"          # ...made from the city's (read only)
BOX_LAYERS = ("Assembled buildings", "Buildings")
BOX_SINK = 0.3            # a blockout box reaches this far below its building's base
RUINS, DEBRIS = "Ruins", "Ruin debris"
ROOF_LAYERS = ("Roof furniture", "Roof units")
STATE_ORDER = ["Intact", "Damaged", "Partly collapsed", "Collapsed"]
BIG = ("rubble_large", "rubble_medium", "corner", "wall_end", "wall_hole", "slab_edge", "panel", "example",
       "wreck_pile")
WRECKS = "Wrecks"         # the object layer of the wrecked buildings (seen from across the city)
WRECK_INDEX = ASSETS / "Apocalypse" / "Wrecks" / "wrecks.json"     # tools/apocalypse_wrecks.py
MODULE_BAY = 1.9          # the ruin wall pieces' bay (the kit module frame)
MODULE_FLOOR = 3.3        # ...and floor height
GLASS_KITS = ("glass", "GlassTowerModernist", "GlassTowerContemporary", "GlassResidential")   # city_kit_test.TOWERS
VIEW_ALONG, VIEW_EYE = 8.0, 3.0      # m along the street from the ruin, eye height over the roadbed
VIEWS = ("Ruins collapsed view", "Ruins partly collapsed view", "Ruins wreck view", "Ruins breach view")
OLD_VIEWS = ("Ruins toppled view",)
# Layers hung on or strung between walls (tools/apocalypse_overgrowth.py, apocalypse_alleys.py):
# what a wall that is gone, lower or leaning carried goes with it. name -> metres round the lot.
WALL_LAYERS = {"Overgrowth ivy": 1.2, "Alley wires": 6.0}
TREE_LAYERS = ("Street trees", "Overgrowth trees", "Overgrowth bushes")
TREE_HEIGHT = 14.0        # m: a tree under a toppled building's face lower than this goes
FURNITURE_LAYERS = ("Street furniture", "Street structures")
FURNITURE_HEIGHT = 9.0    # ...and a lamp post or a shed

STATE = {}                # bin -> the building's state and frame (filled by the hooks during a build)
BUILDING = {}             # bin -> its archive record's settings, city position and yaw (city_states)


def templates():
    common = {"type": "TerrainObjectLayer", "colliderCellSize": 128.0, "colliderCellRadius": 1, "farObjects": False,
              "farImpostors": False, "shadowLod": 1, "allowStretch": True}
    return {
        RUINS: common | {"layerName": RUINS, "viewDistance": 700.0, "lod1Distance": 40.0, "lod2Distance": 140.0,
                         "shadowDistance": 200.0, "shadowFadeWidth": 40.0},
        DEBRIS: common | {"layerName": DEBRIS, "viewDistance": 160.0, "lod1Distance": 15.0, "lod2Distance": 50.0,
                          "shadowDistance": 50.0, "shadowFadeWidth": 15.0},
        # A wreck is a building: drawn as far as the standing ones (its last level in the far cells).
        WRECKS: common | {"layerName": WRECKS, "viewDistance": 30000.0, "lod1Distance": 160.0, "lod2Distance": 520.0,
                          "shadowDistance": 600.0, "shadowFadeWidth": 80.0, "farObjects": True},
    }


def load_rule():
    return json.loads(RULE.read_text(encoding="utf-8"))


def seeded(*key):
    return random.Random(zlib.crc32(":".join(str(k) for k in key).encode("utf-8")))


def unit_hash(*key):
    return zlib.crc32(":".join(str(k) for k in key).encode("utf-8")) / 2**32


# --- noise --------------------------------------------------------------------------

class Perlin:
    """Seeded 2D gradient noise (Perlin's improved noise on the plane), summed in octaves."""

    def __init__(self, seed):
        rng = random.Random(seed)
        perm = list(range(256))
        rng.shuffle(perm)
        self.perm = perm * 2
        self.grads = [(math.cos(a), math.sin(a)) for a in (2 * math.pi * k / 16 for k in range(16))]

    def noise(self, x, y):
        xi, yi = math.floor(x), math.floor(y)
        xf, yf = x - xi, y - yi
        xi, yi = xi & 255, yi & 255
        p = self.perm

        def grad(ix, iy, dx, dy):
            gx, gy = self.grads[p[p[ix] + iy] & 15]
            return gx * dx + gy * dy
        fade = lambda t: t * t * t * (t * (t * 6 - 15) + 10)
        u, v = fade(xf), fade(yf)
        a = grad(xi, yi, xf, yf) + u * (grad(xi + 1, yi, xf - 1, yf) - grad(xi, yi, xf, yf))
        b = grad(xi, yi + 1, xf, yf - 1) + u * (grad(xi + 1, yi + 1, xf - 1, yf - 1) - grad(xi, yi + 1, xf, yf - 1))
        return a + v * (b - a)

    def fractal(self, x, z, scale, octaves, persistence):
        total, amplitude, frequency, norm = 0.0, 1.0, 1.0 / scale, 0.0
        for _ in range(octaves):
            total += amplitude * self.noise(x * frequency, z * frequency)
            norm += amplitude
            amplitude *= persistence
            frequency *= 2.0
        return total / norm


class Rule:
    """The rule's settings, with the noise's and the score's distributions measured over
    the kit city's box so that the shares come out as set."""

    def __init__(self, rule=None):
        import city_ground
        import city_kit_test
        self.rule = rule or load_rule()
        r = self.rule
        self.seed = r["seed"]
        n = r["noise"]
        self.perlin = Perlin(self.seed)
        self.scale, self.octaves, self.persistence, self.weight = n["scale"], n["octaves"], n["persistence"], n["weight"]
        cx, cz = (float(v) for v in city_ground.local(city_kit_test.CENTRE[1], city_kit_test.CENTRE[0]))
        half = 700.0
        samples = sorted(self.raw(cx - half + 2 * half * (i + 0.5) / 64, cz - half + 2 * half * (j + 0.5) / 64)
                         for i in range(64) for j in range(64))
        self.noise_samples = samples
        rng = random.Random(self.seed)
        scores = sorted(self.weight * rng.random() + (1 - self.weight) * rng.random() for _ in range(100_000))
        shares = dict(r["shares"])
        total = sum(shares.values())
        if total > r["max_share"]:
            shares = {k: v * r["max_share"] / total for k, v in shares.items()}
        self.shares = shares
        # Score thresholds: the top shares of the score's distribution, worst first.
        self.thresholds, above = [], 0.0
        for state in ("Collapsed", "Partly collapsed", "Damaged"):
            above += shares.get(state, 0.0)
            at = min(max(int(round((1.0 - above) * len(scores))), 0), len(scores) - 1)
            self.thresholds.append((state, scores[at]))
        self.views = self.viewpoints(city_kit_test.SCENE.read_text(encoding="utf-8"))

    def raw(self, x, z):
        return self.perlin.fractal(x, z, self.scale, self.octaves, self.persistence)

    def score(self, x, z, bin_):
        quantile = bisect.bisect_left(self.noise_samples, self.raw(x, z)) / len(self.noise_samples)
        return self.weight * quantile + (1 - self.weight) * unit_hash(self.seed, "score", bin_)

    def viewpoints(self, text):
        out = []
        for name, radius in self.rule.get("keep_intact", {}).items():
            match = re.search(rf'<item name="{re.escape(name)}"[^>]*>\s*<transform>\s*<Transform\.position[^>]*>'
                              r'([^<]*)<', text)
            if match and radius > 0:
                x, _, z = (float(v) for v in match.group(1).split())
                out.append((x, z, radius))
        return out

    def state(self, record, folder, x, z, floors):
        """The building's ruin state and the reason it is lighter than its score's, if any."""
        ex = self.rule["exclude"]
        if ex.get("landmarks") and record.get("landmark"):
            return "Intact", "landmark"
        if any(math.hypot(x - vx, z - vz) < radius for vx, vz, radius in self.views):
            return "Intact", "near a viewpoint"
        score = self.score(x, z, record["bin"])
        state = next((s for s, threshold in self.thresholds if score >= threshold), "Intact")
        worst = (STATE_ORDER.index(ex.get("tower_state", "Damaged")) if folder in GLASS_KITS
                 else len(STATE_ORDER) - 1)
        reason = None
        if STATE_ORDER.index(state) > worst:
            state, reason = STATE_ORDER[worst], "glass kit"
        if state == "Collapsed" and floors > ex["collapse_max_floors"]:
            state, reason = "Partly collapsed", "too tall to collapse"
        if state == "Partly collapsed" and not ex["partial_min_floors"] <= floors <= ex["partial_max_floors"]:
            state, reason = "Damaged", "floors outside the partial collapse range"
        return state, reason


# --- hooks into city_kit_test -------------------------------------------------------

def install(rule=None):
    """Sets city_kit_test's hooks for the next layout; STATE collects the buildings."""
    import city_kit_test
    the_rule = Rule(rule)
    STATE.clear()

    def floors_hook(record, folder, origin, e, width, depth, floors, y0):
        mx, mz = origin[0] + e[0] * width / 2, origin[1] + e[1] * width / 2
        state, reason = the_rule.state(record, folder, mx, mz, floors)
        kept = floors
        if state == "Partly collapsed":
            low, high = the_rule.rule["partial"]["keep_floors"]
            share = seeded(the_rule.seed, "keep", record["bin"]).uniform(low, high)
            kept = min(max(int(round(floors * share)), 1), floors - 1)
        elif state == "Collapsed":
            kept = 0
        STATE[str(record["bin"])] = {
            "state": state, "reason": reason, "folder": folder, "origin": [float(origin[0]), float(origin[1])],
            "e": [float(e[0]), float(e[1])], "width": float(width), "depth": float(depth), "y0": float(y0),
            "floors_before": floors, "floors": kept, "landmark": bool(record.get("landmark"))}
        return kept

    def modules_hook(record, kit, mods, width, depth, floors):
        entry = STATE.get(str(record["bin"]))
        if entry is None:
            return mods
        W, G, F, C = kit["bay"], kit["ground"], kit["floor"], kit["crown"]
        tower = entry["folder"] in GLASS_KITS
        top = G + (floors - 1) * F
        height = top + (C if tower else C * 0.6)
        entry |= {"bay": W, "ground": G, "floor": F, "crown": C, "top": top, "roof": height,
                  "bays": max(1, round(width / W))}

        def role_meshes(role):
            out = {kit["modules"][role]} if role in kit["modules"] else set()
            return out | {o["asset"] for o in kit.get("options", {}).get(role, [])}
        if entry["state"] == "Partly collapsed":
            crown = set().union(*(role_meshes(r) for r in kit["modules"] if r.startswith("crown.")))
            # No cornice and no roof props: the top floors are gone (the roof slab stays: the new roof).
            return [m for m in mods if m[0] not in crown and m[1][1] < height - 1e-6]
        return mods

    city_kit_test.FLOORS_HOOK = floors_hook
    city_kit_test.MODULES_HOOK = modules_hook
    return the_rule


@lru_cache(maxsize=None)
def kit_grid(kit):
    """A kit.json's grid (bay, ground, floor, crown, firstFloorRaise), by its asset path."""
    return json.loads((ASSETS / kit.removeprefix("Assets/")).read_text(encoding="utf-8"))


def storeys_top(kit, floors):
    """Height above the building's base of the roof slab over `floors` floors (as
    apocalypse_footprints.floor_top stacks them)."""
    if floors <= 1:
        return kit["ground"]
    return kit["ground"] + kit.get("firstFloorRaise", 0.0) + (floors - 1) * kit["floor"]


def city_states(layout, rule=None):
    """The rule over every assembled building of the city's archive (CITY_BUILDINGS; read
    only): bin -> its state and frame, as the hooks record them for the kit test's box. The
    district noise's distribution is measured at the buildings themselves, so the shares hold
    city-wide. A building collapsed by the last run stays collapsed (its stand-in box and
    what stood on it are gone from the object archive)."""
    import building_archive as ba
    the_rule = Rule(rule)
    header, cells = ba.read(ASSETS / CITY_BUILDINGS.removeprefix("Assets/"))
    span_x, span_z = header["cells_x"] * header["cell_width"], header["cells_y"] * header["cell_depth"]
    previous = json.loads(STATES.read_text(encoding="utf-8")) if STATES.exists() else {}
    landmarks = {str(r.get("bin", "")) for r in layout.buildings.records if r.get("landmark")}
    found = []
    BUILDING.clear()
    for (cx, cz), records in cells.items():
        for record in records:
            name = record.get("name", "")
            if not name.startswith("Building "):
                continue
            b = record["building"]
            yaw = float(record.get("yaw", 0.0))
            e = (math.cos(yaw), -math.sin(yaw))
            tiers = sorted(b.get("tiers") or [], key=lambda tier: tier.get("from", 0))
            flat = tiers[0]["outline"] if tiers else [0.0, 0.0, b.get("width", 0.0), 0.0, b.get("width", 0.0),
                                                     -b.get("depth", 0.0), 0.0, -b.get("depth", 0.0)]
            xs, zs = flat[0::2], flat[1::2]
            if len(xs) < 3:
                continue
            ox, oz = cx * span_x + record["position"][0], cz * span_z + record["position"][2]
            # The frame the pieces are laid in: the outline's box, its front along z = 0.
            origin = (ox + e[0] * min(xs), oz + e[1] * min(xs))
            width, depth = max(xs) - min(xs), max(-min(zs), 1.0)
            found.append((name.removeprefix("Building "), b, origin, e, width, depth, float(record["position"][1])))
            BUILDING[found[-1][0]] = {"building": b, "position": (ox, float(record["position"][1]), oz), "yaw": yaw,
                                      "x0": min(xs)}
    the_rule.noise_samples = sorted(the_rule.raw(o[0] + e[0] * w / 2, o[1] + e[1] * w / 2)
                                    for _, _, o, e, w, _, _ in found)
    states = {}
    for bin_, b, origin, e, width, depth, y0 in found:
        kit = kit_grid(b["kit"])
        folder = Path(b["kit"]).parent.name
        floors = int(b.get("floors", 1))
        mx, mz = origin[0] + e[0] * width / 2, origin[1] + e[1] * width / 2
        record = {"bin": bin_, "landmark": bin_ in landmarks}
        state, reason = the_rule.state(record, folder, mx, mz, floors)
        was_wreck = bool(previous.get(bin_, {}).get("wreck"))
        if previous.get(bin_, {}).get("state") == "Collapsed" and state != "Collapsed" and not was_wreck:
            state, reason = "Collapsed", "collapsed by an earlier run"
        kept = floors
        if state == "Partly collapsed":
            low, high = the_rule.rule["partial"]["keep_floors"]
            share = seeded(the_rule.seed, "keep", bin_).uniform(low, high)
            kept = min(max(int(round(floors * share)), 1), floors - 1)
        elif state == "Collapsed":
            kept = 0
        entry = {"state": state, "reason": reason, "folder": folder, "origin": [origin[0], origin[1]],
                 "e": [e[0], e[1]], "width": width, "depth": depth, "y0": y0, "floors_before": floors,
                 "floors": kept, "landmark": bin_ in landmarks, "score": the_rule.score(mx, mz, bin_),
                 "x0": BUILDING[bin_]["x0"]}
        if was_wreck:
            entry["was_wreck"] = True
        if kept > 0:
            top = storeys_top(kit, kept)
            entry |= {"bay": kit["bay"], "ground": kit["ground"], "floor": kit["floor"], "crown": kit["crown"],
                      "top": top, "roof": top + kit["crown"] * (1.0 if folder in GLASS_KITS else 0.6),
                      "bays": max(1, round(width / kit["bay"]))}
        states[bin_] = entry
    return states


def uninstall():
    import city_kit_test
    city_kit_test.FLOORS_HOOK = city_kit_test.MODULES_HOOK = None


def save_states():
    STATES.parent.mkdir(parents=True, exist_ok=True)
    STATES.write_text(json.dumps(STATE), encoding="utf-8")


# --- layout -------------------------------------------------------------------------

class Ruin:
    """Lays one building's pieces out in its frame and takes them to the city frame."""

    def __init__(self, layout, bin_, b):
        self.layout, self.bin, self.b = layout, bin_, b
        self.e = b["e"]
        self.n = (-self.e[1], self.e[0])             # building +z (out of the front) in the city plane
        self.rng = seeded(layout.seed, "ruin", bin_)
        self.yaw_b = math.degrees(math.atan2(-self.e[1], self.e[0]))
        self.gap = layout.front_gap(self, b["width"] / 2)
        self.family = family_of(layout.rule, b.get("folder", ""))

    def city(self, px, pz):
        o = self.b["origin"]
        return o[0] + self.e[0] * px + self.n[0] * pz, o[1] + self.e[1] * px + self.n[1] * pz

    def place(self, name, px, py, pz, yaw=0.0, stretch=(1.0, 1.0, 1.0), centred=True, road=False, ground=True,
              inside=False):
        """A piece at (px, py, pz) of the building frame (py from the building's base), turned
        yaw degrees. centred: (px, pz) is its outline's middle, else its own origin. Returns
        whether it went down (off the roadbed unless road, out of other buildings unless inside)."""
        piece = self.layout.pieces[name]
        lo, hi = piece["min"], piece["max"]
        sx, sy, sz = stretch
        t = math.radians(yaw)
        c, s = math.cos(t), math.sin(t)
        rot = lambda u, v: (u * c + v * s, -u * s + v * c)
        if centred:
            du, dv = rot((lo[0] + hi[0]) / 2 * sx, (lo[2] + hi[2]) / 2 * sz)
            px, pz = px - du, pz - dv
        corners = [rot(u * sx, v * sz) for u in (lo[0] * 0.85 + hi[0] * 0.15, hi[0] * 0.85 + lo[0] * 0.15)
                   for v in (lo[2] * 0.85 + hi[2] * 0.15, hi[2] * 0.85 + lo[2] * 0.15)]
        mid = rot((lo[0] + hi[0]) / 2 * sx, (lo[2] + hi[2]) / 2 * sz)
        points = [self.city(px + u, pz + v) for u, v in corners + [mid]]
        if not road and any(self.layout.streets.on_roadbed(x, z, self.layout.margin) for x, z in points):
            self.layout.drop(piece["category"], "on a roadbed")
            return False
        if not inside and any(self.layout.other_building(x, z, self.bin) for x, z in points):
            self.layout.drop(piece["category"], "in another building")
            return False
        x, z = self.city(px, pz)
        y = self.b["y0"] + py
        if ground and pz > 0.0:
            y = min(y, self.layout.sidewalk_y(x, z, y))
        layer = RUINS if piece["category"] in BIG else DEBRIS
        if road and piece["category"] == "wreck_pile" and any(
                self.layout.streets.on_roadbed(x, z, 0.0) for x, z in points):
            self.layout.blockages += 1
        self.layout.add(layer, piece, (x, y, z), self.yaw_b + yaw, (sx, sy, sz))
        return True

    def pick(self, *categories, place=None, names=None):
        options = [k for k, p in self.layout.pieces.items()
                   if (names and k in names) or (not names and p["category"] in categories
                                                 and (place is None or p["place"] == place))]
        return self.rng.choice(sorted(options)) if options else None

    def of(self, key, *categories):
        """A piece of the building's own material (rule materials.<family>.<key>); the kit has
        none: of the categories."""
        names = [name for name in self.family.get(key, ()) if name in self.layout.pieces]
        if names:
            return self.rng.choice(names)
        return self.pick(*categories) if categories else None

    def wall_point(self, spot, along, out):
        """(px, pz) in the building frame of a point `along` a breached wall from the breach's
        middle and `out` from the wall (plan_breaches' spot, in the record's frame)."""
        return (spot["x"] - self.b.get("x0", 0.0) + spot["dx"] * along + spot["nx"] * out,
                spot["z"] + spot["dz"] * along + spot["nz"] * out)

    def breach(self, rule, spot):
        """What fell out of a breach, on the ground under it in the building's own material:
        heaps against the wall's foot, loose pieces out from it (further for a higher, taller
        breach). A breach at the ground is a way in: the heaps bank against the wall at both
        sides of the opening and its middle stays clear to walk through."""
        rng = self.rng
        turn = math.degrees(math.atan2(spot["nx"], spot["nz"]))       # a piece's +z out of this wall
        half = spot["width"] / 2
        reach = 1.5 + 1.1 * spot["storeys"] + 0.25 * spot["floor"]
        if spot["nz"] > 0.9:
            reach = min(reach, (self.gap - self.layout.margin) if self.gap else reach)
        else:
            reach = min(reach, 4.0)
        if reach < 0.8:
            return
        clear = min(half * 0.6, 2.0) if spot["ground"] else 0.0
        for _ in range(rng.randint(*rule["heaps"])):
            small = spot["ground"] or reach < 2.5
            name = self.of("small", "rubble_small") if small else self.of("heaps", "rubble_medium")
            if not name:
                continue
            piece = self.layout.pieces[name]
            st = min(1.0, max(0.5, (reach - 0.2) / max(piece["depth"], 0.1)))
            if spot["ground"]:
                along = rng.choice((-1.0, 1.0)) * rng.uniform(max(clear, half * 0.75), half + 0.6)
                out = rng.uniform(0.3, min(reach, 1.4))
            else:
                along = rng.uniform(-half * 0.6, half * 0.6)
                out = piece["depth"] * st / 2 + rng.uniform(0.0, 0.5)
            px, pz = self.wall_point(spot, along, out)
            self.place(name, px, -0.05, pz, turn + rng.choice((0.0, 180.0)), (st, st * rng.uniform(0.7, 1.1), st))
        for _ in range(rng.randint(*rule["debris"]) + spot["storeys"]):
            name = self.of("loose", "bricks", "chunk", "rubble_small")
            along = rng.uniform(-half - 1.5, half + 1.5)
            if abs(along) < clear:
                along = math.copysign(rng.uniform(clear, half + 1.5), along or 1.0)
            px, pz = self.wall_point(spot, along, rng.uniform(0.4, reach))
            if name:
                self.place(name, px, 0.0, pz, rng.uniform(0, 360))

    def fit(self, size, target):
        low, high = self.layout.fit
        return min(max(target / size, low), high)

    # pieces common to the states
    def debris(self, count, reach):
        """Loose pieces in front of the building, up to reach metres out (or the curb)."""
        out = min(reach, (self.gap - self.layout.margin) if self.gap else reach)
        for _ in range(self.rng.randint(*count)):
            name = self.of("loose", "bricks", "chunk", "beam", "steel", "pipe", "rebar", "sheet", "rubble_small")
            if name and out > 0.6:
                self.place(name, self.rng.uniform(0.5, self.b["width"] - 0.5), 0.0, self.rng.uniform(0.4, out),
                           self.rng.uniform(0, 360))

    def front_pile(self, width_share=0.7):
        """A large pile at the base of the front, stretched out to the curb."""
        name = "Rubble_Large_A"
        piece = self.layout.pieces.get(name)
        if not piece:
            return
        reach = (self.gap - self.layout.margin) if self.gap else 3.0
        if reach < 1.0:
            return
        sz = min(reach / piece["max"][2], 1.0)
        sx = self.fit(piece["width"], self.b["width"] * width_share)
        x = self.rng.uniform(0.35, 0.65) * self.b["width"]
        if sz < 0.35:
            name = self.pick(names=("Rubble_Skirt_A", "Rubble_Skirt_B"))
            piece = self.layout.pieces[name]
            self.place(name, x - piece["width"] / 2, 0.0, 0.05, 0.0, (1.0, 1.0, min(reach / piece["depth"], 1.0)),
                       centred=False)
            return
        self.place(name, x, 0.0, 0.05, 0.0, (sx, max(sz, 0.6), sz), centred=False)

    def damaged(self, rule):
        b, rng = self.b, self.rng
        for _ in range(rng.randint(*rule["skirts"])):
            name = self.pick(names=("Rubble_Skirt_A", "Rubble_Skirt_B"))
            piece = self.layout.pieces[name]
            if piece["width"] < b["width"]:
                self.place(name, rng.uniform(0, b["width"] - piece["width"]), 0.0, 0.05, 0.0, centred=False)
        reach = min(2.2, (self.gap - self.layout.margin) if self.gap else 2.2)
        for _ in range(rng.randint(*rule["glass"])):
            if reach > 1.2:
                self.place(self.pick("glass"), rng.uniform(1.0, b["width"] - 1.0), 0.0, rng.uniform(1.0, reach),
                           rng.uniform(0, 360))
        panel = self.family.get("panel", "")
        if rng.random() < rule["leaning_panel_chance"] and b["width"] > 4.5 and panel in self.layout.pieces:
            if "Leaning" in panel:
                self.place(panel, rng.uniform(0, b["width"] - 3.9), 0.0, 0.0, centred=False)
            elif reach > 1.5:          # a fallen one lies in front
                self.place(panel, rng.uniform(1.0, b["width"] - 1.0), 0.0, rng.uniform(1.0, reach), rng.uniform(0, 360))
        self.debris(rule["debris"], 3.0)

    def partial(self, rule):
        b, rng = self.b, self.rng
        W, F, top, bays = b["bay"], b["floor"], b["top"], b["bays"]
        sx = b["width"] / (bays * W)
        bay = W * sx
        stretch_x = bay / MODULE_BAY
        # Broken wall ends on the front above the new roof line, in runs.
        standing = [rng.random() < rule["wall_end_chance"] for _ in range(bays)]
        for k in range(bays):
            if not standing[k] or not self.family.get("wall_ends"):
                continue
            tall = rng.random() < rule["tall_wall_end_share"]
            side = rng.choice("LR")
            name = f"WallEnd_Brick_{'Tall_' if tall else ''}{side}"
            if name in self.layout.pieces:
                self.place(name, k * bay, top, 0.0, 0.0, (stretch_x, F / MODULE_FLOOR * rng.uniform(0.75, 1.0), 1.0),
                           centred=False, ground=False)
        self.corners(rule["corner_stub_chance"], top, F / MODULE_FLOOR, front_only=True)
        for _ in range(rng.randint(*rule["slab_edges"])):
            name = self.pick("slab_edge")
            piece = self.layout.pieces[name]
            if piece["width"] < b["width"]:
                self.place(name, rng.uniform(0, b["width"] - piece["width"]), b["roof"], 0.0, 0.0, centred=False,
                           ground=False)
        for _ in range(rng.randint(*rule["roof_rubble"])):
            name = self.of("heaps") or self.pick("rubble_medium", place="ground")
            piece = self.layout.pieces[name]
            room_x, room_z = b["width"] - 2.0, b["depth"] - 2.0
            if room_x > 2 and room_z > 2:
                st = min(1.0, room_x / piece["width"], room_z / piece["depth"])
                self.place(name, rng.uniform(1 + piece["width"] * st / 2, b["width"] - 1 - piece["width"] * st / 2)
                           if room_x > piece["width"] * st else b["width"] / 2, b["roof"] - 0.05,
                           -rng.uniform(1 + piece["depth"] * st / 2, b["depth"] - 1 - piece["depth"] * st / 2)
                           if room_z > piece["depth"] * st else -b["depth"] / 2, rng.choice((0.0, 180.0)),
                           (st, 1.0, st), ground=False)
        self.front_pile()
        self.debris(rule["debris"], 5.0)

    def corners(self, chance, y, sy, front_only=False):
        b = self.b
        if ("Corner_Stub_Brick_A" not in self.layout.pieces or min(b["width"], b["depth"]) < 8.0
                or not self.family.get("wall_ends")):
            return
        spots = [((0.0, 0.0), 0.0), ((b["width"], 0.0), 90.0)]
        if not front_only:
            spots += [((b["width"], -b["depth"]), 180.0), ((0.0, -b["depth"]), 270.0)]
        for (px, pz), yaw in spots:
            if self.rng.random() < chance:
                self.place("Corner_Stub_Brick_A", px, y, pz, yaw, (1.0, sy, 1.0), centred=False, ground=False)

    def collapsed(self, rule):
        b, rng = self.b, self.rng
        width, depth = b["width"], b["depth"]
        nx, nz = max(1, round(width / rule["tile"])), max(1, round(depth / rule["tile"]))
        tw, td = width / nx, depth / nz
        low, high = rule["pile_height"]
        sy = min(max(b["floors_before"] * rule["pile_height_per_floor"], low), high)
        heaps = [k for k, p in self.layout.pieces.items() if p["category"] in ("rubble_large", "rubble_medium")
                 and p["place"] == "ground" and p["width"] > 4.0] + ["Example_Pancaked_LowRise"] * 2
        own = [k for k in self.family.get("heaps", []) if k in self.layout.pieces]
        heaps = sorted([k for k in heaps if k in self.layout.pieces]
                       + [k for k in own if self.layout.pieces[k]["width"] > 4.0] * 2)
        smaller = sorted(k for k, p in self.layout.pieces.items()
                         if p["category"] in ("rubble_medium", "rubble_small") and p["place"] == "ground")
        smaller = (own + [k for k in self.family.get("small", []) if k in self.layout.pieces]) or smaller
        for i in range(nx):
            for j in range(nz):
                # The tile's heap; a smaller one where it would reach into a neighbour or the street.
                for name in [rng.choice(heaps), rng.choice(heaps), *rng.sample(smaller, min(2, len(smaller)))]:
                    piece = self.layout.pieces[name]
                    st = (self.fit(piece["width"], tw * 1.05), sy * rng.uniform(0.8, 1.15),
                          self.fit(piece["depth"], td * 1.05))
                    if self.place(name, (i + 0.5) * tw, -0.1, -(j + 0.5) * td, rng.choice((0.0, 180.0)), st):
                        break
        self.corners(rule["corner_stub_chance"], 0.0, rng.uniform(0.8, 1.8))
        # Out to the street: a heap across the roadbed sometimes, else a pile to the curb.
        name = "Example_Street_Blocked"
        if self.gap is not None and name in self.layout.pieces and rng.random() < rule["street_blockage_chance"]:
            piece = self.layout.pieces[name]
            out = self.gap + rng.uniform(*rule["street_blockage_reach"])      # its far edge, out from the front
            back = 2.0                                                         # ...its near edge inside the lot
            sz = min(max((out + back) / (piece["max"][2] - piece["min"][2]), 0.5), 1.4)
            sx = min(self.fit(piece["width"], width * 0.9), width * 0.95 / piece["width"])   # not past its lot
            pz = -back - piece["min"][2] * sz
            x0 = width / 2 - (piece["min"][0] + piece["max"][0]) / 2 * sx
            if self.place(name, x0, -0.1, pz, 0.0, (sx, sy, sz), centred=False, road=True):
                self.layout.blockages += 1
        else:
            self.front_pile(0.85)
        self.debris(rule["debris"], 6.0)


    def wreck(self, rule, fit):
        """The wreck that stands for this building (its fit, place_wrecks): the wreck on the
        lot, front to front; each of its rubble piles where the wreck has it, smaller where
        that would reach into another building (rule "pile_scale"), else against its front;
        and what lies under a wreck that came down on a neighbour (toppled)."""
        layout, b, rng = self.layout, self.b, self.rng
        wreck = layout.wrecks[fit["name"]]
        sx, sy, sz = fit["stretch"]
        x, z = self.city(fit["px"], 0.0)
        layout.add(WRECKS, layout.pieces[fit["name"]], (x, b["y0"], z), self.yaw_b, (sx, sy, sz))
        for k, pile in enumerate(wreck.get("piles", ())):
            name = f'{fit["name"]}_Pile{k}'
            piece = layout.pieces[name]
            half = (piece["max"][2] - piece["min"][2]) / 2
            spots = [(fit["px"] + pile["x"] * sx, pile["z"] * sz, pile["yaw"]),
                     (fit["px"] + rng.uniform(0.2, 0.8) * wreck["width"] * sx, None,
                      rng.choice((0.0, 180.0)) + rng.uniform(-12.0, 12.0))]
            for px, pz, yaw in spots:
                if any(self.place(name, px, 0.0, half * scale * 0.6 if pz is None else pz, yaw, (scale,) * 3,
                                  centred=False, road=True) for scale in rule["pile_scale"]):
                    layout.wreck_piles += 1
                    break
        if fit.get("contact"):
            self.toppled(rule, fit)
        else:
            self.debris(rule["debris"], 8.0)

    def toppled(self, rule, tilt):
        """A building fallen forward onto another (its tilt, tilt_buildings): rubble banked along
        the foot it turned on, heaps and loose pieces on the street under it (allowed on the
        roadbed), rubble on the roof it rests on. Heights are the settled buildings'."""
        b, rng = self.b, self.rng
        width = b["width"]
        reach = tilt["contact"][0]
        for share in (0.2, 0.8):
            name = self.of("heaps") or self.pick("rubble_medium", place="ground")
            if name:
                self.place(name, width * share + rng.uniform(-1.5, 1.5), -0.1, rng.uniform(0.8, 2.2), rng.uniform(0, 360))
        self.front_pile(0.9)
        heaps = ([k for k in self.family.get("heaps", ()) if k in self.layout.pieces]
                 or sorted(k for k, p in self.layout.pieces.items()
                           if p["category"] in ("rubble_medium", "rubble_large") and p["place"] == "ground"))
        for _ in range(rng.randint(*rule["street_rubble"])):
            if heaps and reach > 4.0:
                self.place(rng.choice(heaps), rng.uniform(2.0, max(width - 2.0, 2.5)), -0.1,
                           rng.uniform(2.0, reach - 1.0), rng.uniform(0, 360), (1.0, rng.uniform(0.6, 1.0), 1.0),
                           road=True)
        for _ in range(rng.randint(*rule["debris"])):
            name = self.of("loose", "bricks", "chunk", "beam", "steel", "pipe", "rebar", "sheet", "rubble_small",
                           "glass", "slab", "column")
            if name:
                self.place(name, rng.uniform(0.5, max(width - 0.5, 1.0)), 0.0, rng.uniform(0.5, max(reach, 1.0)),
                           rng.uniform(0, 360), road=True)
        # On the roof it lies on: rubble along the edge it broke, a little way in.
        top = tilt["contact"][1] - b["y0"]
        for _ in range(rng.randint(*rule["roof_rubble"]) if tilt.get("how") == "roof" else 0):
            name = self.of("heaps") or self.pick("rubble_medium", place="ground")
            if name:
                self.place(name, rng.uniform(1.5, max(width - 1.5, 2.0)), top - 0.05, reach + rng.uniform(1.5, 4.0),
                           rng.uniform(0, 360), (0.8, 0.8, 0.8), ground=False, road=True, inside=True)


class Layout:
    def __init__(self, text, rule):
        import apocalypse_street_furniture as furniture
        import shapely
        self.shapely = shapely
        self.rule = rule
        self.seed = rule["seed"]
        self.margin = rule["fit"]["curb_margin"]
        self.fit = rule["fit"]["stretch"]
        self.reach = rule["fit"]["street_reach"]
        self.pieces = json.loads(PIECES.read_text(encoding="utf-8"))
        self.wrecks = json.loads(WRECK_INDEX.read_text(encoding="utf-8")) if WRECK_INDEX.exists() else {}
        self.wreck_piles = 0
        for name, wreck in self.wrecks.items():
            models = [(name, wreck, "wreck")] + [(f"{name}_Pile{k}", pile, "wreck_pile")
                                                 for k, pile in enumerate(wreck.get("piles", ()))]
            for key, model, category in models:
                self.pieces[key] = {"prefab": model["prefab"], "category": category, "place": "wreck",
                                    "min": model["min"], "max": model["max"],
                                    "width": model["max"][0] - model["min"][0],
                                    "depth": model["max"][2] - model["min"][2]}
        self.streets = furniture.Streets(overgrowth.roads(text))
        self.buildings = furniture.Buildings()
        self.placements = []        # (layer, (asset, (x, y, z), yaw, scale, stretch))
        self.counts, self.dropped, self.blockages = {}, {}, 0

    def add(self, layer, piece, position, yaw, stretch):
        self.placements.append((layer, (piece["prefab"], position, yaw, 1.0,
                                        tuple(round(v, 4) for v in stretch))))
        self.counts[piece["category"]] = self.counts.get(piece["category"], 0) + 1

    def drop(self, category, reason):
        key = f"{category}: {reason}"
        self.dropped[key] = self.dropped.get(key, 0) + 1

    def other_building(self, x, z, bin_):
        return any(str(self.buildings.records[i].get("bin", "")) != bin_ for i in self.buildings.at(x, z))

    def front_gap(self, ruin, px):
        """Metres from the front (at px along it) to the roadbed, or None (no street in reach)."""
        out = 0.25
        while out <= self.reach:
            x, z = ruin.city(px, out)
            if self.streets.on_roadbed(x, z, 0.0):
                return out
            out += 0.25
        return None

    def sidewalk_y(self, x, z, fallback):
        best = None
        for distance, road, s, _ in self.streets.near(x, z, self.streets.widest + 12.0):
            if best is None or distance < best[0]:
                best = (distance, road, s)
        if best is None:
            return fallback
        (_, y, _), _ = self.streets.at(best[1], best[2], 0.0)
        return y + (overgrowth.SIDEWALK_RAISE if best[0] > self.streets.roads[best[1]]["half"] else 0.0)


def lay_out(text, states, rule, layout=None):
    layout = layout or Layout(text, rule)
    ruins = {}
    for bin_, b in sorted(states.items()):
        if b["state"] == "Intact":
            continue
        if b["state"] == "Collapsed":
            b.setdefault("top", 0.0)
        elif "top" not in b:
            continue
        ruin = Ruin(layout, bin_, b)
        tilt = b.get("tilt") if b["state"] != "Collapsed" else None
        if b.get("wreck"):
            ruin.wreck(rule["wrecks"], b["wreck"])
        elif tilt:
            ruin.damaged(rule["damaged"])       # nothing laid on a roof that is no longer level
        else:
            {"Damaged": lambda: ruin.damaged(rule["damaged"]),
             "Partly collapsed": lambda: ruin.partial(rule["partial"]),
             "Collapsed": lambda: ruin.collapsed(rule["collapsed"])}[b["state"]]()
        for spot in b.get("breach_spots", ()):
            ruin.breach(rule["breaches"], spot)
        if tilt and tilt["kind"] == "toppled":
            ruin.toppled(rule["toppled"], tilt)
        ruins[bin_] = ruin
    return layout, ruins


# --- breaches -----------------------------------------------------------------------

EDGE_STREET, EDGE_REAR, EDGE_PARTY, EDGE_ALLEY = 0, 1, 2, 3     # BuildingEdgeKind (BuildingAssembler.h)
SLAB_SLOPE = math.tan(math.radians(36.0))                        # CutBreaches' RampSlope (BuildingAssembler.cpp)


def family_of(rule, folder):
    """The material family (ruin_rule.json "materials") a kit's rubble comes from."""
    families = rule.get("materials", {})
    for family in families.values():
        if folder in family.get("kits", ()):
            return family
    return families.get("brick", {})


def edge_bays(kit, length, kind):
    """(columns, bay width, margin at both ends) the assembler lays on a wall of this length
    (BuildingAssembler.cpp baysOf): a tower's bays are its blocks, a party wall has none."""
    bay = kit["bay"]
    if kit.get("blockBays"):
        span = bay * kit["blockBays"]
        columns = max(1, round(length / span))
        return columns, length / columns, 0.0
    if kind == EDGE_PARTY:
        return 0, 0.0, length / 2
    columns = round(length / bay)
    while columns > 0 and length / (columns * bay) < 0.85:
        columns -= 1
    if columns <= 0:
        return 0, 0.0, length / 2
    stretch = min(length / (columns * bay), 1.15)
    return columns, bay * stretch, (length - columns * bay * stretch) / 2


def building_walls(building):
    """The first tier's walls of an archive record's building, in its frame: [(face, kind,
    (x, z) start, (dx, dz) along, (nx, nz) outward, length)], the outline, and the floor the
    next tier starts on (None: the tier goes to the top). None for an outline that runs the
    other way round (the assembler turns it, so its faces are numbered differently)."""
    tiers = sorted(building.get("tiers") or [], key=lambda tier: tier.get("from", 0))
    if not tiers:
        return None
    flat, kinds = tiers[0].get("outline") or [], tiers[0].get("edges") or []
    ring = [(flat[k], flat[k + 1]) for k in range(0, len(flat) - 1, 2)]
    if len(ring) < 3 or sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(ring, ring[1:] + ring[:1])) >= 0:
        return None
    walls = []
    for i, (a, b) in enumerate(zip(ring, ring[1:] + ring[:1])):
        length = math.dist(a, b)
        if length < 0.5:
            continue
        dx, dz = (b[0] - a[0]) / length, (b[1] - a[1]) / length
        walls.append((i, kinds[i] if i < len(kinds) else EDGE_REAR, a, (dx, dz), (-dz, dx), length))
    return walls, ring, int(tiers[1].get("from", 0)) if len(tiers) > 1 else None


def storey_level(kit, floor):
    """Height above the building's base of a storey's floor (0: the ground floor), as the assembler stacks them."""
    return 0.0 if floor <= 0 else kit["ground"] + (floor - 1) * kit["floor"]


def plan_breaches(states, rule):
    """Sections broken out of the ruined buildings (BuildingAssembly.breaches, cut by the
    engine's assembler: walls, the floors behind, the rooms on them; shown and editable in the
    inspector). Per building by its seed: which wall (street fronts mostly), how wide, from
    which storey and how deep. Laid out as routes: a share start at the ground (a way in off
    the street), and a share of those are cut deep enough for a fallen slab to lean from the
    first floor down to the ground (a way up beside the stairs; the assembler adds it where
    the ledge is long enough); breaches above are stepped ledges, open to the roof on a partly
    collapsed building. The building a toppled one rests on is broken where it lies.
    Each state entry gets `breaches` (the settings) and `breach_spots` (where each is, for the
    rubble under it)."""
    import shapely
    br = rule.get("breaches")
    counts = {"breached buildings": 0, "breaches": 0, "ways in": 0, "walk-up slabs": 0, "crushed edges": 0}
    for b in states.values():
        b.pop("breaches", None)
        b.pop("breach_spots", None)
    if not br:
        return counts
    weights = {EDGE_STREET: br["faces"]["street"], EDGE_ALLEY: br["faces"]["alley"], EDGE_REAR: br["faces"]["rear"]}
    for bin_, b in sorted(states.items()):
        if b["state"] not in ("Damaged", "Partly collapsed") or bin_ not in BUILDING:
            continue
        record = BUILDING[bin_]
        building = record["building"]
        found = building_walls(building)
        if not found:
            continue
        walls, ring, above = found
        kit = kit_grid(building["kit"])
        tower = bool(kit.get("blockBays"))
        floors = min(b["floors"], above) if above else b["floors"]
        if floors < 2:
            continue
        rng = seeded(rule["seed"], "breach", bin_)
        heavy = b["state"] == "Partly collapsed" or b.get("tilt", {}).get("kind") == "toppled"
        wanted = ["crush"] if b.get("crush") else []
        if rng.random() < (br["partial_chance"] if heavy else br["damaged_chance"]):
            wanted.append("any")
            if rng.random() < br["second_chance"]:
                wanted.append("any")
        if not wanted:
            continue
        outline = shapely.Polygon(ring)
        if not outline.is_valid:
            continue
        open_walls = [(wall, edge_bays(kit, wall[5], wall[1])) for wall in walls if weights.get(wall[1], 0.0) > 0.0]
        open_walls = [(wall, bays) for wall, bays in open_walls if bays[0] >= (1 if tower else 2)]
        if not open_walls:
            continue
        taken, breaches, spots = [], [], []
        for want in wanted:
            crushed = want == "crush"
            if crushed:
                # The wall the toppled building lies on: the one facing it, at the contact.
                crush = b["crush"]
                ox, _, oz = record["position"]
                c, s = math.cos(record["yaw"]), math.sin(record["yaw"])
                px, pz = (crush["x"] - ox) * c - (crush["z"] - oz) * s, (crush["x"] - ox) * s + (crush["z"] - oz) * c
                tx, tz = crush["n"][0] * c - crush["n"][1] * s, crush["n"][0] * s + crush["n"][1] * c
                if abs(b["y0"] + storeys_top(kit, floors) - crush["top"]) > 2.0:
                    continue
                choice = None
                for wall, bays in open_walls:
                    _, _, start, d, n, length = wall
                    across = (px - start[0]) * n[0] + (pz - start[1]) * n[1]
                    along = (px - start[0]) * d[0] + (pz - start[1]) * d[1]
                    if n[0] * tx + n[1] * tz < -0.6 and abs(across) < 3.0 and -1.0 < along < length + 1.0:
                        choice = (wall, bays, along)
                if not choice:
                    continue
                wall, (cols, bay, margin), along = choice
                c0 = min(max(math.floor((along - crush["width"] / 2 - margin) / bay), 0), cols - 1)
                n_cols = min(max(math.ceil((along + crush["width"] / 2 - margin) / bay) - c0, 1), cols - c0)
            else:
                wall, (cols, bay, margin) = rng.choices(open_walls, weights=[weights[w[1]] * w[5] for w, _ in open_walls])[0]
                low, high = br["tower_width" if tower else "width"]
                n_cols = min(max(round(rng.uniform(low, high) / bay), 1 if tower else 2), cols)
                c0 = rng.randint(0, cols - n_cols)
            face, kind, start, d, n, length = wall
            along = margin + (c0 + n_cols / 2) * bay
            mx, mz = start[0] + d[0] * along, start[1] + d[1] * along
            # How far the building goes on behind the wall there.
            inner = shapely.Point(mx - n[0] * 0.6, mz - n[1] * 0.6)
            far = shapely.LineString([inner, (mx - n[0] * 400.0, mz - n[1] * 400.0)]).intersection(outline.exterior)
            room = 0.6 + (inner.distance(far) if not far.is_empty else 0.0)
            ground = not crushed and kind in (EDGE_STREET, EDGE_ALLEY) and rng.random() < br["ground_share"]
            walk_up = False
            if ground:
                first, storeys = 0, 2
                need = kit["ground"] / SLAB_SLOPE + 0.8          # the slab's run and its landing
                walk_up = rng.random() < br["walk_up_share"] and room * 0.6 >= need
                depth = (need + rng.uniform(0.0, 1.2) if walk_up
                         else rng.uniform(br["depth"][0], max(br["depth"][0], min(br["depth"][1], need - 0.8))))
                depth = min(depth, room * 0.6)
            else:
                storeys = 2 if crushed else rng.randint(*br["storeys"])
                storeys = min(storeys * (2 if tower else 1), floors - 1)
                if storeys < 1:
                    continue
                top = heavy or crushed or rng.random() < br["top_share"]
                first = floors - storeys if top else rng.randint(1, floors - storeys)
                depth = min(rng.uniform(*br["tower_depth" if tower else "depth"]), room * 0.45)
            depth = round(depth, 2) if depth >= 1.0 else 0.0
            if any(f == face and c0 < c1 + 1 and c0 + n_cols > c - 1 and first < s1 and first + storeys > s
                   for f, c, c1, s, s1 in taken):
                continue
            taken.append((face, c0, c0 + n_cols, first, first + storeys))
            breaches.append({"face": face, "column": c0, "floor": first, "columns": n_cols, "floors": storeys,
                             "depth": depth})
            spots.append({"x": mx, "z": mz, "dx": d[0], "dz": d[1], "nx": n[0], "nz": n[1], "width": n_cols * bay,
                          "floor": first, "storeys": storeys, "depth": depth, "kind": kind, "ground": ground,
                          "low": storey_level(kit, first), "high": storey_level(kit, first + storeys)})
            counts["breaches"] += 1
            counts["ways in"] += ground
            counts["walk-up slabs"] += walk_up
            counts["crushed edges"] += crushed
        if breaches:
            b["breaches"], b["breach_spots"] = breaches, spots
            counts["breached buildings"] += 1
    return counts


# --- toppled and leaning buildings --------------------------------------------------

def record_tiers(bin_, floors, shapely):
    """A building's tiers standing with `floors` floors: [(city polygon, roof above its base)]."""
    record = BUILDING[bin_]
    b = record["building"]
    kit = kit_grid(b["kit"])
    ox, _, oz = record["position"]
    c, s = math.cos(record["yaw"]), math.sin(record["yaw"])
    spec = sorted(b.get("tiers") or [], key=lambda tier: tier.get("from", 0))
    out = []
    for i, tier in enumerate(spec):
        first = int(tier.get("from", 0))
        if first >= floors:
            break
        last = min(int(spec[i + 1].get("from", floors)) if i + 1 < len(spec) else floors, floors)
        flat = tier.get("outline") or []
        ring = [(ox + c * flat[k] + s * flat[k + 1], oz - s * flat[k] + c * flat[k + 1])
                for k in range(0, len(flat) - 1, 2)]
        if len(ring) < 3:
            continue
        polygon = shapely.Polygon(ring)
        if not polygon.is_valid:
            polygon = polygon.buffer(0)
        if polygon.is_empty or polygon.area < 1.0:
            continue
        out.append((polygon, storeys_top(kit, last)))
    return out


def face_low(face, z0, z1):
    """The lowest a bent front face (its middle line as (z out of the front, y) points, bottom
    to top) comes between z0 and z1 out from the front; None where it does not reach."""
    low = None
    for (za, ya), (zb, yb) in zip(face, face[1:]):
        if max(za, zb) < z0 or min(za, zb) > z1:
            continue
        for z in (min(max(za, z0), z1), min(max(zb, z0), z1)):
            y = ya if abs(zb - za) < 1e-6 else ya + (yb - ya) * (z - za) / (zb - za)
            low = y if low is None else min(low, y)
    return low


def collapse(b, reason):
    b["state"], b["reason"], b["floors"] = "Collapsed", reason, 0
    for key in ("top", "roof"):
        b.pop(key, None)


def place_wrecks(states, layout, rule):
    """Wrecked buildings in place of assembled ones (rule "wrecks").

    A candidate (by its seed: "share" of the towers of at least min_floors floors,
    "masonry_share" of the masonry buildings of masonry_floors; for a wreck that lies on a
    neighbour "lying_share" of those towers, as such places are few; with a street in front
    and a footprint that is nearly its box) takes a
    wreck of its kind (a tower kit's wreck for a tower, the same kit's first) that fits its
    lot: stretched along x and z to the lot (within "stretch", covering at least "cover" of
    it) and in height to near what stood there ("height"). A wreck that is bent over its
    street or fallen (wrecks.json "support") must fit what stands across it: its front face,
    scaled, passes over every building in its way and comes to lie on one (within "touch" m
    above its roof edge or "dig" m into it, or its top against a taller one's wall); the
    height stretch is searched for that. No two of one wreck stand within "spacing" m.
    The building becomes Collapsed with `wreck` (name, stretch, what it lies on); what holds
    it is at least Damaged, keeps its place (`holds`) and gets its roof edge crushed.
    A wreck of the last run that no longer fits collapses (its stand-in box is gone)."""
    import shapely
    wr = rule.get("wrecks")
    for b in states.values():
        b.pop("wreck", None)
        b.pop("holds", None)
    counts = {"candidates": 0, "no wreck fits the lot": 0, "nothing to lie on": 0, "too near the same wreck": 0}
    placed = {}
    if wr and layout.wrecks:
        shapes, tops, owners = [], [], []
        for bin_, b in states.items():
            if b["state"] == "Collapsed" or bin_ not in BUILDING:
                continue
            for polygon, top in record_tiers(bin_, b["floors"], shapely):
                shapes.append(polygon)
                tops.append(b["y0"] + top)
                owners.append(bin_)
        tree = shapely.STRtree(shapes)
        low, high = wr["stretch"]
        tower_wreck = {name: bool(kit_grid(f"Assets/Apocalypse/Kits/{w['kit']}/kit.json").get("blockBays"))
                       for name, w in layout.wrecks.items()}

        def meet(bin_, b, px, width, face):
            """What the face meets out from the front: False (it would pass through a building),
            None (nothing) or the contact (gap, reach, roof height, owner, "roof" | "wall")."""
            reach = max(z for z, _ in face)
            if reach < 1.0:
                return None
            e, o = b["e"], b["origin"]
            n = (-e[1], e[0])
            city = lambda x, z: (o[0] + e[0] * x + n[0] * z, o[1] + e[1] * x + n[1] * z)
            corridor = shapely.Polygon([city(px + 0.5, 0.3), city(px + width - 0.5, 0.3), city(px + width - 0.5, reach),
                                        city(px + 0.5, reach)])
            best = None
            for k in tree.query(corridor, predicate="intersects"):
                k = int(k)
                if owners[k] == bin_:
                    continue
                part = shapes[k].intersection(corridor)
                if part.is_empty:
                    continue
                out = [(x - o[0]) * n[0] + (z - o[1]) * n[1] for x, z in shapely.get_coordinates(part)]
                near, far = min(out), max(out)
                rise = tops[k] - b["y0"]
                if rise < 2.0 or near >= reach:
                    continue
                other = states[owners[k]]
                gap = face_low(face, near, min(far, reach)) - rise
                if gap > wr["touch"]:
                    continue
                if other.get("wreck") or other.get("holds") or other.get("landmark"):
                    return False
                if gap >= -wr["dig"]:
                    contact = (abs(gap), near, tops[k], owners[k], "roof")
                elif reach - near <= wr["dig"]:
                    contact = (reach - near, near, tops[k], owners[k], "wall")
                else:
                    return False
                if best is None or contact[0] < best[0]:
                    best = contact
            return best

        for bin_, b in sorted(states.items()):
            if (b["state"] == "Collapsed" or bin_ not in BUILDING or "top" not in b or b.get("holds")
                    or b.get("landmark") or b.get("reason") in ("landmark", "near a viewpoint")):
                continue
            kit = kit_grid(BUILDING[bin_]["building"]["kit"])
            tower = bool(kit.get("blockBays"))
            floors = b["floors_before"]
            # Standing wrecks by their share; one that lies on a neighbour wherever it fits
            # (lying_share of the towers: such places are few).
            chance = unit_hash(rule["seed"], "wreck", bin_)
            if tower:
                standing = floors >= wr["min_floors"] and chance < wr["share"]
                lying = floors >= wr["min_floors"] and unit_hash(rule["seed"], "wreck lying", bin_) < wr["lying_share"]
            else:
                standing = wr["masonry_floors"][0] <= floors <= wr["masonry_floors"][1] and chance < wr["masonry_share"]
                lying = False
            if not standing and not lying:
                continue
            tiers = record_tiers(bin_, floors, shapely)
            if not tiers or tiers[0][0].area < 0.88 * b["width"] * b["depth"] or Ruin(layout, bin_, b).gap is None:
                continue
            counts["candidates"] += 1
            height = storeys_top(kit, floors) + kit["crown"]
            rng = seeded(rule["seed"], "wreck", bin_)
            options, unsupported = [], False
            for name, w in layout.wrecks.items():
                support = w.get("support", "none")
                if tower_wreck[name] != tower or (support == "none" and not standing):
                    continue
                sx, sz = (min(max(size / own, low), high) for size, own in ((b["width"], w["width"]),
                                                                           (b["depth"], w["depth"])))
                if not (wr["cover"] * b["width"] <= sx * w["width"] <= b["width"] + 0.5
                        and wr["cover"] * b["depth"] <= sz * w["depth"] <= b["depth"] + 0.5):
                    continue
                natural = height / w["height"]
                heights = [low + (high - low) * i / 26 for i in range(27)] + [min(max(natural, low), high)]
                heights = sorted((sy for sy in heights if wr["height"][0] <= sy / natural <= wr["height"][1]),
                                 key=lambda sy: abs(sy - natural))
                px = (b["width"] - sx * w["width"]) / 2
                found = None
                for sy in heights if support != "none" else heights[:1]:
                    face = [(z * sz, y * sy) for _, y, z in w["face"]]
                    contact = meet(bin_, b, px, sx * w["width"], face)
                    if contact is False or (contact is None and (support == "required" or not standing)):
                        continue
                    if contact or found is None:
                        found = (sy, contact)
                    if contact:
                        break
                if found is None:
                    unsupported = unsupported or support != "none"
                    continue
                sy, contact = found
                same_kit = Path(BUILDING[bin_]["building"]["kit"]).parent.name == w["kit"]
                options.append(((contact is None, not same_kit, rng.random()), name, (sx, sy, sz), px, contact))
            if not options:
                counts["nothing to lie on" if unsupported else "no wreck fits the lot"] += 1
                continue
            mx, mz = b["origin"][0] + b["e"][0] * b["width"] / 2, b["origin"][1] + b["e"][1] * b["width"] / 2
            options = [option for option in sorted(options) if all(
                math.hypot(mx - x, mz - z) >= wr["spacing"] for x, z in placed.get(option[1], ()))]
            if not options:
                counts["too near the same wreck"] += 1
                continue
            _, name, stretch, px, contact = options[0]
            placed.setdefault(name, []).append((mx, mz))
            fit = {"name": name, "stretch": [round(v, 4) for v in stretch], "px": round(px, 3)}
            if contact:
                _, reach, top, owner, how = contact
                fit |= {"contact": [reach, top], "on": owner, "how": how}
                supporter = states[owner]
                supporter["holds"] = bin_
                if supporter["state"] == "Intact":
                    supporter["state"], supporter["reason"] = "Damaged", "holds a wreck"
                if how == "roof":
                    e, o = b["e"], b["origin"]
                    n = (-e[1], e[0])
                    supporter["crush"] = {"x": o[0] + e[0] * b["width"] / 2 + n[0] * reach,
                                          "z": o[1] + e[1] * b["width"] / 2 + n[1] * reach,
                                          "n": [n[0], n[1]], "width": stretch[0] * layout.wrecks[name]["width"],
                                          "top": top}
            b["wreck"] = fit
            collapse(b, "wreck")
    stale = 0
    for b in states.values():
        if b.pop("was_wreck", None) and not b.get("wreck") and b["state"] != "Collapsed":
            collapse(b, "collapsed by an earlier run")
            stale += 1
    counts |= {name: len(spots) for name, spots in sorted(placed.items())}
    counts |= {"lying on a neighbour": sum(1 for b in states.values() if b.get("wreck", {}).get("on")),
               "wrecks of the last run collapsed": stale}
    return counts


def tilt_buildings(states, layout, rule):
    """Buildings fallen forward onto what stands across their street, and buildings leaning.

    A toppled building (rule "toppled": tall and slender, fronting a street, by its seed) turns
    about its front's base edge until its front face first meets a building in its way: the
    roof edge of a lower one (it lies on that roof) or the wall of a taller one (its top leans
    against it). The angle is the smallest any building in its path allows, so it rests on the
    first thing it touches and passes over what is lower; angles outside the rule's range (too
    little to show, or nearly flat with nothing to rest on) leave it standing. The edge it
    turned on sinks into the ground. What it rests on is at least Damaged and never tilts.
    A leaning building (rule "leaning") tips a few degrees the same way without touching.
    Both are the record's `pitch` in the building archive (BuildingArchive::Record, the
    object's rotation in the editor). Each state entry gets `tilt`; returns the counts."""
    import shapely
    top_rule, lean_rule = rule.get("toppled"), rule.get("leaning")
    for b in states.values():
        b.pop("tilt", None)
        if not b.get("holds"):
            b.pop("crush", None)
    counts = {"toppled": 0, "leaning": 0}
    if not top_rule and not lean_rule:
        return counts
    shapes, tops, owners = [], [], []
    for bin_, b in states.items():
        if b["state"] == "Collapsed" or bin_ not in BUILDING:
            continue
        for polygon, top in record_tiers(bin_, b["floors"], shapely):
            shapes.append(polygon)
            tops.append(b["y0"] + top)
            owners.append(bin_)
    tree = shapely.STRtree(shapes)
    held = set()

    def first_contact(bin_, b, height):
        """(angle, reach, roof height, owner, "roof" | "wall") of what the building meets first
        falling forward; None: nothing in reach; False: something stands right in front."""
        e, o = b["e"], b["origin"]
        n = (-e[1], e[0])
        city = lambda px, pz: (o[0] + e[0] * px + n[0] * pz, o[1] + e[1] * px + n[1] * pz)
        w = b["width"]
        corridor = shapely.Polygon([city(0.5, 0.3), city(w - 0.5, 0.3), city(w - 0.5, height), city(0.5, height)])
        best = None
        for k in tree.query(corridor, predicate="intersects"):
            k = int(k)
            if owners[k] == bin_:
                continue
            part = shapes[k].intersection(corridor)
            if part.is_empty:
                continue
            reach = min((x - o[0]) * n[0] + (z - o[1]) * n[1] for x, z in shapely.get_coordinates(part))
            rise = tops[k] - b["y0"]
            if rise < 2.0:
                continue
            if reach < 3.0:
                return False
            if math.hypot(reach, rise) <= height:
                angle, how = math.atan2(reach, rise), "roof"
            elif reach < height:
                angle, how = math.asin(reach / height), "wall"
            else:
                continue
            if best is None or angle < best[0]:
                best = (angle, reach, tops[k], owners[k], how)
        return best

    for bin_, b in sorted(states.items()):
        if (b["state"] == "Collapsed" or bin_ not in BUILDING or bin_ in held or "top" not in b or b.get("holds")
                or b.get("landmark") or b.get("reason") in ("landmark", "near a viewpoint")):
            continue
        height, kind = b["top"], None
        if (top_rule and b["floors"] >= top_rule["min_floors"] and height / max(b["depth"], 1.0) >= top_rule["slender"]
                and unit_hash(rule["seed"], "topple", bin_) < top_rule["share"]):
            kind = "toppled"
        elif (lean_rule and b["floors"] >= lean_rule["min_floors"] and b["state"] != "Intact"
              and unit_hash(rule["seed"], "lean", bin_) < lean_rule["share"]):
            kind = "leaning"
        if not kind:
            continue
        if Ruin(layout, bin_, b).gap is None:       # no street in front: it would fall unseen into its block
            continue
        contact = first_contact(bin_, b, height)
        if contact is False:
            continue
        if kind == "toppled":
            if contact is None:
                continue
            angle, reach, top, owner, how = contact
            low, high = (math.radians(v) for v in top_rule["tilt"])
            if not low <= angle <= high or "tilt" in states[owner]:
                continue
            held.add(owner)
            supporter = states[owner]
            if supporter["state"] == "Intact":
                supporter["state"], supporter["reason"] = "Damaged", "holds a toppled building"
            if how == "roof":
                e, o = b["e"], b["origin"]
                n = (-e[1], e[0])
                supporter["crush"] = {"x": o[0] + e[0] * b["width"] / 2 + n[0] * reach,
                                      "z": o[1] + e[1] * b["width"] / 2 + n[1] * reach,
                                      "n": [n[0], n[1]], "width": b["width"], "top": top}
            if b["state"] == "Intact":
                b["state"], b["reason"] = "Damaged", "toppled"
            tilt = {"kind": kind, "pitch": angle, "contact": [reach, top], "on": owner, "how": how}
            settings = top_rule
        else:
            angle = math.radians(seeded(rule["seed"], "lean", bin_).uniform(*lean_rule["tilt"]))
            if contact is not None and angle > contact[0] - math.radians(3.0):
                continue
            tilt = {"kind": kind, "pitch": angle}
            settings = lean_rule
        # The back of its base lifts as it turns; the edge it turns on sinks part of that.
        tilt["lift"] = round(b["depth"] * math.sin(angle), 2)
        tilt["sink"] = round(min(settings["sink_share"] * tilt["lift"], settings["max_sink"]), 2)
        b["tilt"] = tilt
        counts[kind] += 1
    return counts


# --- what stood on the ruined walls -------------------------------------------------

def drop_in(cells, span_x, span_z, layers, regions, shapely):
    """Removes the layers' placements that stand in a region: [(polygon, lowest y, highest y)]."""
    if not regions:
        return 0
    tree = shapely.STRtree([region[0] for region in regions])
    dropped = 0
    for (cx, cz), entries in cells.items():
        for i, (name, placements, exact) in enumerate(entries):
            if name not in layers or not placements:
                continue
            points = shapely.points([cx * span_x + p[1][0] for p in placements],
                                    [cz * span_z + p[1][2] for p in placements])
            pairs = tree.query(points, predicate="intersects")
            hit = {int(a) for a, r in zip(pairs[0], pairs[1])
                   if regions[int(r)][1] <= placements[int(a)][1][1] <= regions[int(r)][2]}
            if hit:
                entries[i] = (name, [p for k, p in enumerate(placements) if k not in hit], exact)
                dropped += len(hit)
    return dropped


def clear_ruined_walls(cells, span_x, span_z, states, ruins, shapely):
    """What hung on, stood on or grew against walls that are gone, lower, broken out or
    leaning goes with them (the other tools placed it for the whole city): ivy and alley
    wires round a collapsed or tilted lot and above a partly collapsed one's new roof, ivy
    over a breach, the roof items of a tilted building, the stand-in boxes of a toppled one
    (its far mesh is turned with its record; a box cannot lie against a roof), and the trees
    and street furniture its face comes down through."""
    everything = (-1e9, 1e9)
    report = {}
    for layer, margin in WALL_LAYERS.items():
        regions = []
        for bin_, ruin in ruins.items():
            b = states[bin_]
            w, d = b["width"], b["depth"]
            lot = shapely.Polygon([ruin.city(0, 0), ruin.city(w, 0), ruin.city(w, -d), ruin.city(0, -d)]).buffer(margin)
            if b["state"] == "Collapsed" or b.get("tilt"):
                regions.append((lot, *everything))
            elif b["state"] == "Partly collapsed":
                regions.append((lot, b["y0"] + b["roof"] - 1.0, 1e9))
            if layer == "Overgrowth ivy":
                for spot in b.get("breach_spots", ()):
                    half = spot["width"] / 2 + 0.4
                    corners = [ruin.wall_point(spot, a, o) for a, o in ((-half, -1.0), (half, -1.0), (half, 1.2), (-half, 1.2))]
                    regions.append((shapely.Polygon([ruin.city(px, pz) for px, pz in corners]),
                                    b["y0"] + spot["low"] - 4.0, b["y0"] + spot["high"] + 1.0))
        report[f"{layer.lower()} removed from ruined walls"] = drop_in(cells, span_x, span_z, (layer,), regions, shapely)
    lots, toppled, under_trees, under_furniture = [], [], [], []
    for bin_, ruin in ruins.items():
        b = states[bin_]
        tilt = b.get("tilt")
        if not tilt:
            continue
        w, d = b["width"], b["depth"]
        lot = shapely.Polygon([ruin.city(0, 0), ruin.city(w, 0), ruin.city(w, -d), ruin.city(0, -d)])
        lots.append((lot, *everything))
        if tilt["kind"] == "toppled":
            toppled.append((lot.buffer(-0.3), *everything))
        slope = math.tan(tilt["pitch"])
        for regions, height in ((under_trees, TREE_HEIGHT), (under_furniture, FURNITURE_HEIGHT)):
            out = height * slope + 0.8
            regions.append((shapely.Polygon([ruin.city(-0.5, 0), ruin.city(w + 0.5, 0), ruin.city(w + 0.5, out),
                                             ruin.city(-0.5, out)]), *everything))
    for bin_, ruin in ruins.items():
        fit = states[bin_].get("wreck")
        if not fit:
            continue
        w = ruin.layout.wrecks[fit["name"]]
        sx, sy, sz = fit["stretch"]
        face = [(z * sz, y * sy) for _, y, z in w["face"]]
        reach = max(z for z, _ in face)
        for regions, height in ((under_trees, TREE_HEIGHT), (under_furniture, FURNITURE_HEIGHT)):
            out = max((z for z in (0.5 * k for k in range(1, int(reach * 2) + 1))
                       if (face_low(face, z - 0.5, z) or 1e9) < height), default=0.0)
            if out > 0.0:
                regions.append((shapely.Polygon([ruin.city(fit["px"], 0), ruin.city(fit["px"] + sx * w["width"], 0),
                                                 ruin.city(fit["px"] + sx * w["width"], out + 0.8),
                                                 ruin.city(fit["px"], out + 0.8)]), *everything))
    report["roof items removed from tilted buildings"] = drop_in(cells, span_x, span_z, ROOF_LAYERS, lots, shapely)
    report["stand-in boxes of toppled buildings removed"] = drop_in(cells, span_x, span_z, BOX_LAYERS, toppled, shapely)
    report["trees removed under tilted buildings"] = drop_in(cells, span_x, span_z, TREE_LAYERS, under_trees, shapely)
    report["street furniture removed under tilted buildings"] = drop_in(cells, span_x, span_z, FURNITURE_LAYERS,
                                                                       under_furniture, shapely)
    return report


# --- viewpoints ---------------------------------------------------------------------

def camera_item(name, position, target, indent):
    p = " ".join(f"{v:.6f}" for v in position)
    t = " ".join(f"{v:.6f}" for v in target)
    i = indent
    return (f'{i}<item name="{name}" enabled="true" static="true">\n'
            f'{i}  <transform>\n'
            f'{i}    <Transform.position _arrayEncoding="spaceSeparatedNumbers">{p}</Transform.position>\n'
            f'{i}    <Transform.rotation _arrayEncoding="spaceSeparatedNumbers">0 0 0</Transform.rotation>\n'
            f'{i}    <Transform.scale _arrayEncoding="spaceSeparatedNumbers">1 1 1</Transform.scale>\n'
            f'{i}  </transform>\n'
            f'{i}  <components>\n'
            f'{i}    <components:Camera Camera.active="false" Camera.useTransformRotation="false" Camera.fov="67" '
            f'Camera.near="0.059999998658895493" Camera.far="30000" Camera.orthographic="false" '
            f'Camera.orthographicSize="5">\n'
            f'{i}      <Camera.target _arrayEncoding="spaceSeparatedNumbers">{t}</Camera.target>\n'
            f'{i}      <Camera.up _arrayEncoding="spaceSeparatedNumbers">0 1 0</Camera.up>\n'
            f'{i}    </components:Camera>\n'
            f'{i}  </components>\n'
            f'{i}  <children _arrayEncoding="spaceSeparatedNumbers" />\n'
            f'{i}</item>\n')


def view_of(layout, ruins, states, want, heavy, step=VIEW_ALONG, look=4.0):
    """A street-level camera looking at the ruin `want` picks with the most heavy ruins around
    it (`heavy`: an STRtree of their fronts' middles), `step` m along its street, at a point
    `look` m up its front."""
    best = None
    for bin_, ruin in ruins.items():
        b = states[bin_]
        if not want(b) or ruin.gap is None or b["width"] < 10:
            continue
        mx, mz = ruin.city(b["width"] / 2, 0.0)
        around = len(heavy.query(layout.shapely.Point(mx, mz).buffer(90.0), predicate="intersects"))
        key = (around, b["width"], bin_)
        if best is None or key > best[0]:
            best = (key, ruin, mx, mz)
    if best is None:
        return None
    _, ruin, mx, mz = best
    b = ruin.b
    hits = sorted(layout.streets.near(*ruin.city(b["width"] / 2, ruin.gap + 2.0), 40.0))
    if not hits:
        return None
    _, road, s, side = hits[0]
    r = layout.streets.roads[road]
    # From the far side of the street, a little along it, at a raised eye height (standing on a heap).
    for along in (step, -step, step / 2, -step / 2):
        if 0 <= s + along <= r["total"]:
            (x, y, z), _ = layout.streets.at(road, s + along, -side * r["half"] * 0.8)
            return (x, y + VIEW_EYE, z), (mx, b["y0"] + look, mz)
    return None


def add_views(text, layout, ruins, states):
    for name in VIEWS + OLD_VIEWS:
        text = re.sub(rf'\n[ ]*<item name="{re.escape(name)}" .*?\n[ ]*</item>(?=\n)', "", text, count=1, flags=re.S)
    anchor = text.index('<item name="Times Square street"')
    indent = text[text.rfind("\n", 0, anchor) + 1:anchor]
    end = text.index(f"\n{indent}</item>", anchor) + len(f"\n{indent}</item>") + 1
    added = ""
    middles = [layout.shapely.Point(*ruin.city(states[k]["width"] / 2, 0.0)) for k, ruin in ruins.items()
               if states[k]["state"] != "Damaged" or states[k].get("tilt")]
    if not any(b.get("wreck", {}).get("on") for b in states.values()):
        wanted_wreck = lambda b: bool(b.get("wreck"))
    else:
        wanted_wreck = lambda b: bool(b.get("wreck", {}).get("on"))
    heavy = layout.shapely.STRtree(middles)
    wanted = (lambda b: b["state"] == "Collapsed" and not b.get("wreck"), VIEW_ALONG, 4.0), \
             (lambda b: b["state"] == "Partly collapsed" and not b.get("tilt"), VIEW_ALONG, 4.0), \
             (wanted_wreck, 45.0, 22.0), \
             (lambda b: any(s["ground"] and s["nz"] > 0.9 and s["depth"] > 4.0 for s in b.get("breach_spots", ())), 10.0, 4.0)
    for name, (want, step, look) in zip(VIEWS, wanted):
        view = view_of(layout, ruins, states, want, heavy, step, look)
        if view:
            added += camera_item(name, *view, indent)
    return text[:end] + added + text[end:]


# --- the archive --------------------------------------------------------------------

def layer_settings(text):
    """The scene's TerrainManager.objectLayerSettings with this tool's layers (replaced)."""
    end = text.index("</TerrainManager.objectLayerSettings>")
    start = text.index("<TerrainManager.objectLayerSettings")
    block = text[start:end]
    for name in templates():
        block = re.sub(rf'\s*<item name="{name}">.*?</item>', "", block, flags=re.S)
    indent = "            "
    for name, t in templates().items():
        block += (
            f'\n{indent}<item name="{name}">\n{indent}  <settings viewDistance="{t["viewDistance"]:g}" '
            f'lod1Distance="{t["lod1Distance"]:g}" lod2Distance="{t["lod2Distance"]:g}" lodHysteresis="0.75" '
            f'lodReferenceHeight="0" screenLodSelection="false" screenLod1Pixels="300" screenLod2Pixels="80" '
            f'shadowDistance="{t["shadowDistance"]:g}" farShadowDistance="0" '
            f'shadowFadeWidth="{t["shadowFadeWidth"]:g}" shadowLod="{t["shadowLod"]}" '
            f'farObjects="{str(t["farObjects"]).lower()}" '
            f'farImpostors="false" farImpostorDistance="4000" keepLodDetail="false" snapToGround="0" '
            f'conformToGround="0" detailLayer="Props">\n'
            f'{indent}    <components _arrayEncoding="spaceSeparatedNumbers"></components>\n'
            f'{indent}  </settings>\n{indent}</item>')
    return text[:start] + block + "\n          " + text[end:]


# Generated kit -> the setting's modelled kit (tools/apocalypse_kit_*.py), where one exists: the
# setting's buildings are assembled from the modelled modules (trim, doors as objects). The kits
# share grids, roles and module names, so a building's settings carry over.
MODELLED_KITS = {f"Assets/Buildings/Kits/{kit.parent.name}/kit.json": f"Assets/Apocalypse/Kits/{kit.parent.name}/kit.json"
                 for kit in (ASSETS / "Apocalypse" / "Kits").glob("*/kit.json")}


# A ruin state -> BuildingAssembly.ruin (BuildingRuin in BuildingAssembler.h).
RUIN_SETTING = {"Damaged": 1, "Partly collapsed": 2, "Collapsed": 3}


def building_archive(text, states, rule=None, write=True):
    """The setting's copy of the assembled buildings (TerrainManager.buildingArchive: what the
    loaded cells draw): the city's archive with each ruined building's state in its `ruin`
    setting (BuildingAssembly.ruin, shown and editable in the inspector: 1 damaged, 2 partly
    collapsed: no crown or roof props, 3 collapsed: nothing assembled) and the partly collapsed
    ones lower. A collapsed building keeps its floors, so setting it back to 0 restores it.
    A breached building gets its `breaches`, a furnished one its `disarray` (rule "disarray",
    by its name's hash), a toppled or leaning one its `pitch` (the record's; its base sunk, its
    foundation carried down under the lifted back, no ground pad or entrance steps).
    Always made from the city's archive, so a rerun gives the same.
    Returns the scene text pointed at the copy and the counts."""
    import building_archive as ba
    import apocalypse_interior_rule as interior_rule
    import apocalypse_ground_rule as ground_rule
    match = re.search(r'TerrainManager\.buildingArchive="([^"]*)"', text)
    if not match or not match.group(1):
        return text, {}
    source = match.group(1)
    if source == BUILDINGS_ASSET:
        source = CITY_BUILDINGS
    header, cells = ba.read(ASSETS / source.removeprefix("Assets/"))
    removed = lowered = tilted = breached = 0
    rule = rule or load_rule()
    disarray = rule.get("disarray")
    out = {}
    RAISED.clear()
    for cell, records in cells.items():
        kept = []
        for record in records:
            name = record.get("name", "")
            b = states.get(name.removeprefix("Building ")) if name.startswith("Building ") else None
            kit = record["building"].get("kit", "")
            if kit in MODELLED_KITS:      # the setting's modelled kit in place of the generated one
                record = dict(record, building=dict(record["building"], kit=MODELLED_KITS[kit]))
                # ...furnished: every floor from the setting's floor kits (tools/apocalypse_interior_rule.py)
                record = dict(record, building=interior_rule.interior_settings(record["building"]))
                if disarray:
                    share = unit_hash(rule["seed"], "disarray", name)
                    record["building"]["disarray"] = round(disarray[0] + (disarray[1] - disarray[0]) * share, 2)
            if b and b["state"] in RUIN_SETTING:
                record = dict(record, building=dict(record["building"], ruin=RUIN_SETTING[b["state"]]))
            if b and b.get("breaches") and b["state"] != "Collapsed":
                record = dict(record, building=dict(record["building"], breaches=b["breaches"]))
                breached += 1
            if b and b["state"] == "Collapsed":
                removed += 1
            if b and b["state"] == "Partly collapsed":
                building = dict(record["building"])
                floors = int(building.get("floors", b["floors_before"]))
                lost = b["floors_before"] - b["floors"]
                building["floors"] = b["floors"] if floors == b["floors_before"] else max(1, floors - lost)
                building["tiers"] = [tier for tier in building.get("tiers", [])
                                     if tier.get("from", 0) < building["floors"]] or building.get("tiers", [])[:1]
                record = dict(record, building=building)
                lowered += 1
            # ...on the ground (tools/apocalypse_ground_rule.py): seated in it, sunk to the lowest
            # ground along its outline; a leaning or toppled one raised onto it, on its base course.
            tilt = b.get("tilt") if b and b["state"] != "Collapsed" else None
            settled = ground_rule.ground_settings(record, cell, header, seated=not tilt)
            if settled["position"][1] != record["position"][1]:
                RAISED[name] = settled["position"][1] - record["position"][1]
            if tilt:
                building = dict(settled["building"])
                building["foundation"] = round(max(building.get("foundation", 0.0), tilt["lift"] + 1.5), 2)
                building.pop("stampGround", None)
                building.pop("entranceDrop", None)
                if tilt["kind"] == "toppled":
                    building["ruin"] = max(int(building.get("ruin", 0)), 2)
                position = list(settled["position"])
                position[1] = round(position[1] - tilt["sink"], 3)
                settled = dict(settled, position=position, pitch=round(tilt["pitch"], 5), building=building)
                tilted += 1
            kept.append(settled)
        if kept:
            out[cell] = kept
    if write:
        ba.write(TERRAIN / "world.buildings", header["extent"], header["cells_x"], header["cells_y"],
                 header["cell_width"], header["cell_depth"], out)
    text = text.replace(match.group(0), f'TerrainManager.buildingArchive="{BUILDINGS_ASSET}"', 1)
    return text, {"assembled buildings left out": removed, "assembled buildings lowered": lowered,
                  "assembled buildings breached": breached, "assembled buildings tilted": tilted}


RAISED = {}          # building name -> how far building_archive moved it onto the ground (m, up +)
RAISED_LAYERS = ("Ruins", "Ruin debris", WRECKS)


def raise_ruin_pieces(cells, span_x, span_z, shapely, raised=None, layers=RAISED_LAYERS):
    """Ruin pieces on a building that building_archive moved onto the ground (seated, or raised
    onto its base course: tools/apocalypse_ground_rule.py) move with it: they were laid out on
    the city's building heights. Pieces on the street around it stay on the ground."""
    import apocalypse_footprints as footprints
    raised = RAISED if raised is None else raised
    tiers = [tier for tier in footprints.tiers(span_x, span_z, shapely) if abs(raised.get(tier.name, 0.0)) > 0.005]
    if not tiers:
        return {"ruin pieces raised with their building": 0}
    tree = shapely.STRtree([tier.polygon for tier in tiers])
    moved = 0
    for (cx, cz), entries in cells.items():
        for i, (name, placements, exact) in enumerate(entries):
            if name not in layers:
                continue
            out = []
            for p in placements:
                x, y, z = cx * span_x + p[1][0], p[1][1], cz * span_z + p[1][2]
                hits = [tiers[int(k)] for k in tree.query(shapely.Point(x, z).buffer(0.75), predicate="intersects")]
                hits = [tier for tier in hits if y >= tier.base - raised[tier.name] - 0.5]
                if hits:
                    up = raised[hits[0].name]
                    p = (p[0], (p[1][0], y + up, p[1][2]), *p[2:])
                    moved += 1
                out.append(p)
            entries[i] = (name, out, exact)
    return {"ruin pieces raised with their building": moved}


def ruin_boxes(cells, span_x, span_z, ruins, states, shapely):
    """The blockout boxes of the ruined buildings (the far blocks' and the colliders'):
    collapsed lots' out, partly collapsed lots' no higher than their new roof."""
    shapes, which = [], []
    for k, ruin in ruins.items():
        b = states[k]
        if b["state"] in ("Collapsed", "Partly collapsed"):
            w, d = b["width"], b["depth"]
            shapes.append(shapely.Polygon([ruin.city(0.3, -0.3), ruin.city(w - 0.3, -0.3), ruin.city(w - 0.3, 0.3 - d),
                                           ruin.city(0.3, 0.3 - d)]))
            which.append(b)
    if not shapes:
        return 0
    tree = shapely.STRtree(shapes)
    changed = 0
    for (cx, cz), entries in cells.items():
        for i, (name, placements, exact) in enumerate(entries):
            if name not in BOX_LAYERS:
                continue
            out = []
            for p in placements:
                hits = tree.query(shapely.Point(cx * span_x + p[1][0], cz * span_z + p[1][2]), predicate="intersects")
                if not len(hits):
                    out.append(p)
                    continue
                b = which[int(hits[0])]
                changed += 1
                if b["state"] == "Collapsed":
                    continue
                sx, sy, sz = p[4]
                out.append((*p[:4], (sx, min(sy, BOX_SINK + b.get("roof", sy)), sz), *p[5:]))
            entries[i] = (name, out, exact)
    return changed


KIT_LAYER = "Kit buildings"     # city_kit_test.py's module placements (before the engine assembler)


def footprints(buildings_path, span_x, span_z, shapely, margin=1.0):
    """The assembled buildings' footprints (BuildingArchive records: tier outlines, else the
    width x depth rectangle, in the building frame turned by its yaw), grown by `margin`."""
    import building_archive as ba
    _, cells = ba.read(buildings_path)
    shapes = []
    for (cx, cz), records in cells.items():
        for record in records:
            b = record["building"]
            ox, oz = cx * span_x + record["position"][0], cz * span_z + record["position"][2]
            c, s = math.cos(float(record.get("yaw", 0.0))), math.sin(float(record.get("yaw", 0.0)))
            rings = []
            for tier in b.get("tiers") or []:
                flat = tier.get("outline") or []
                rings.append([(flat[i], flat[i + 1]) for i in range(0, len(flat) - 1, 2)])
            if not rings:
                w, d = float(b.get("width", 0.0)), float(b.get("depth", 0.0))
                rings = [[(0.0, 0.0), (w, 0.0), (w, -d), (0.0, -d)]]
            for ring in rings:
                if len(ring) < 3:
                    continue
                shape = shapely.Polygon([(ox + c * x + s * z, oz - s * x + c * z) for x, z in ring])
                if shape.is_valid and shape.area > 1.0:
                    shapes.append(shape.buffer(margin))
    return shapes


def drop_assembled_kit_modules(cells, span_x, span_z, shapes, shapely):
    """city_kit_test's "Kit buildings" modules on a lot the engine assembles now (BuildingArchive):
    both drew, the old generated facade showing through the modelled one. The kit test's towers,
    which have no assembled building yet, keep theirs."""
    if not shapes:
        return 0
    tree = shapely.STRtree(shapes)
    dropped = 0
    for (cx, cz), entries in cells.items():
        for i, (name, placements, exact) in enumerate(entries):
            if name != KIT_LAYER:
                continue
            keep = [p for p in placements if not len(tree.query(
                shapely.Point(cx * span_x + p[1][0], cz * span_z + p[1][2]), predicate="intersects"))]
            dropped += len(placements) - len(keep)
            entries[i] = (name, keep, exact)
    return dropped


def seat_roof_items(cells, span_x, span_z, shapely):
    """Roof furniture (ROOF_LAYERS) on an assembled building's roof: placed for the city's
    blockout boxes, whose heights are not the assembled floors', so units sank into the top
    floor or floated. Each moves to the roof of the highest tier over it."""
    import apocalypse_footprints as footprints
    index = footprints.Index(footprints.tiers(span_x, span_z, shapely), shapely)
    moved = kept_level = 0
    for (cx, cz), entries in cells.items():
        for i, (name, placements, exact) in enumerate(entries):
            if name not in ROOF_LAYERS:
                continue
            out = []
            for p in placements:
                tier = index.roof_tier(cx * span_x + p[1][0], cz * span_z + p[1][2])
                if tier is None or abs(p[1][1] - tier.roof) < 0.05:
                    kept_level += tier is not None
                    out.append(p)
                    continue
                out.append((p[0], (p[1][0], tier.roof, p[1][2]), *p[2:]))
                moved += 1
            entries[i] = (name, out, exact)
    return {"roof items moved onto assembled roofs": moved, "roof items already on them": kept_level}


STAND_IN_LAYER = "Assembled buildings"


def fit_stand_ins(cells, span_x, span_z, shapely):
    """The assembled buildings' stand-in boxes (drawn beyond the loaded cells) end at their
    building's roof: their heights were the city's blockout boxes', not the kit's floors, and
    the buildings were raised onto the ground since, so the roofline jumped when a cell loaded."""
    import apocalypse_footprints as footprints
    index = footprints.Index(footprints.tiers(span_x, span_z, shapely), shapely)
    fitted = 0
    for (cx, cz), entries in cells.items():
        for i, (name, placements, exact) in enumerate(entries):
            if name != STAND_IN_LAYER:
                continue
            out = []
            for p in placements:
                tier = index.roof_tier(cx * span_x + p[1][0], cz * span_z + p[1][2])
                stretch = p[4] if len(p) > 4 else None
                if tier is not None and stretch and tier.roof - p[1][1] > 1.0 and abs(tier.roof - p[1][1] - stretch[1]) > 0.01:
                    p = (*p[:4], (stretch[0], round(tier.roof - p[1][1], 3), stretch[2]), *p[5:])
                    fitted += 1
                out.append(p)
            entries[i] = (name, out, exact)
    return {"stand-in boxes fitted to their building's roof": fitted}


def apply(text, states=None, rule=None, write=True):
    """Runs the rule over the city's assembled buildings (or lays out the given states): the
    states, the toppled and leaning buildings, the breaches, the ruin pieces into the object
    archive and the setting's building archive. Returns the scene text (layer settings, ruin
    viewpoints) and a summary. write False: nothing is written (the counts of a dry run)."""
    import shapely
    rule = rule or load_rule()
    layout = Layout(text, rule)
    if states is None:
        states = city_states(layout, rule)
    wrecked = place_wrecks(states, layout, rule)
    tilted = tilt_buildings(states, layout, rule)
    breached = plan_breaches(states, rule)
    layout, ruins = lay_out(text, states, rule, layout)
    header, existing, cells = toa.read(ARCHIVE)
    span_x, span_z = header["cells_x"] * header["cell_width"], header["cells_y"] * header["cell_depth"]
    ours = set(templates())
    # Nothing left standing on a collapsed lot: its roof furniture goes.
    lots = [shapely.Polygon([ruins[k].city(0, 0), ruins[k].city(b["width"], 0), ruins[k].city(b["width"], -b["depth"]),
                             ruins[k].city(0, -b["depth"])]) for k, b in states.items()
            if b["state"] == "Collapsed" and k in ruins]
    tree = shapely.STRtree(lots) if lots else None
    removed = 0
    kept = {}
    for (cx, cz), entries in cells.items():
        out = []
        for name, placements, exact in entries:
            if name in ours:
                continue
            if name in ROOF_LAYERS and tree is not None:
                keep = [p for p in placements if not len(tree.query(
                    shapely.Point(cx * span_x + p[1][0], cz * span_z + p[1][2]), predicate="intersects"))]
                removed += len(placements) - len(keep)
                placements = keep
            out.append((name, placements, exact))
        kept[(cx, cz)] = out
    boxes = ruin_boxes(kept, span_x, span_z, ruins, states, shapely)
    cleared = clear_ruined_walls(kept, span_x, span_z, states, ruins, shapely)
    per_cell = {}
    for layer, (asset, (x, y, z), yaw, scale, stretch) in layout.placements:
        cx, cz = math.floor(x / span_x), math.floor(z / span_z)
        if max(abs(cx), abs(cz)) <= header["extent"]:
            per_cell.setdefault((cx, cz), {}).setdefault(layer, []).append(
                (asset, (x - cx * span_x, y, z - cz * span_z), yaw, scale, stretch))
    for cell, layers in per_cell.items():
        kept.setdefault(cell, []).extend((layer, placements, True) for layer, placements in layers.items())
    layer_templates = [(n, t) for n, t in existing if n not in ours] + list(templates().items())
    source = re.search(r'TerrainManager\.buildingArchive="([^"]*)"', text)
    if source and source.group(1):
        assembled_from = CITY_BUILDINGS if source.group(1) == BUILDINGS_ASSET else source.group(1)
        kit_dropped = drop_assembled_kit_modules(kept, span_x, span_z, footprints(
            ASSETS / assembled_from.removeprefix("Assets/"), span_x, span_z, shapely), shapely)
    else:
        kit_dropped = 0
    # The setting's buildings first: the roof furniture sits on their roofs (partly collapsed
    # ones lowered), not on the boxes it was placed for.
    text, assembled = building_archive(text, states, rule, write)
    seated = seat_roof_items(kept, span_x, span_z, shapely) if source and source.group(1) else {}
    seated |= raise_ruin_pieces(kept, span_x, span_z, shapely) if source and source.group(1) else {}
    seated |= fit_stand_ins(kept, span_x, span_z, shapely) if source and source.group(1) else {}
    if write:
        toa.write(ARCHIVE, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
                  header["cell_depth"], layer_templates, kept)
        # What the next run keeps collapsed (and what a person can look a building up in).
        STATES.parent.mkdir(parents=True, exist_ok=True)
        STATES.write_text(json.dumps({k: b for k, b in states.items() if b["state"] != "Intact"}), encoding="utf-8")
    text = add_views(layer_settings(text), layout, ruins, states)
    per_state = {s: sum(1 for b in states.values() if b["state"] == s) for s in STATE_ORDER}
    reasons = {}
    for b in states.values():
        if b.get("reason"):
            reasons[b["reason"]] = reasons.get(b["reason"], 0) + 1
    return text, {"buildings": per_state, "lighter by exclusion": reasons, "pieces": dict(sorted(layout.counts.items())),
                  "placements": len(layout.placements), "street blockages": layout.blockages,
                  "roof items removed": removed, "blockout boxes changed": boxes, **assembled,
                  "kit test modules dropped (assembled lots)": kit_dropped, **seated,
                  "wrecks": wrecked | {"piles": layout.wreck_piles}, "tilted": tilted, "breaches": breached, "cleared": cleared, "dropped": layout.dropped}


def summary(report):
    states = ", ".join(f"{n} {s.lower()}" for s, n in report["buildings"].items())
    pieces = ", ".join(f"{n} {c}" for c, n in report["pieces"].items())
    return (f"{states}; {report['placements']} pieces ({pieces}); {report['street blockages']} street blockages; "
            f"{report['roof items removed']} roof items removed, {report['blockout boxes changed']} blockout boxes "
            f"changed; assembled buildings: {report.get('assembled buildings left out', 0)} collapsed (ruin 3), "
            f"{report.get('assembled buildings lowered', 0)} lowered (ruin 2), "
            f"{report.get('assembled buildings breached', 0)} breached, "
            f"{report.get('assembled buildings tilted', 0)} tilted")


if __name__ == "__main__":
    dry = "--dry" in sys.argv
    raw = SCENE.read_bytes().decode("utf-8")
    crlf = "\r\n" in raw                    # the scene keeps the line endings it has
    scene_text, report = apply(raw.replace("\r\n", "\n"), write=not dry)
    if not dry:
        SCENE.write_bytes((scene_text.replace("\n", "\r\n") if crlf else scene_text).encode("utf-8"))
    print(summary(report))
    print(json.dumps({k: report[k] for k in ("lighter by exclusion", "wrecks", "tilted", "breaches", "cleared", "dropped")}, indent=1))
