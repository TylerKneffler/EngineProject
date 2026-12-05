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

Called by tools/build_apocalypse_city.py: install() before the kit city is laid out (it sets
city_kit_test's hooks), apply(scene text) after the street furniture. Standalone, it lays the
pieces out again on the built scene from the states the last build recorded
(.local/apocalypse/ruin_rule/states.json): python tools/apocalypse_ruin_rule.py
"""

import bisect
import json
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
BIG = ("rubble_large", "rubble_medium", "corner", "wall_end", "wall_hole", "slab_edge", "panel", "example")
MODULE_BAY = 1.9          # the ruin wall pieces' bay (the kit module frame)
MODULE_FLOOR = 3.3        # ...and floor height
GLASS_KITS = ("glass", "GlassTowerModernist", "GlassTowerContemporary", "GlassResidential")   # city_kit_test.TOWERS
VIEW_ALONG, VIEW_EYE = 8.0, 3.0      # m along the street from the ruin, eye height over the roadbed
VIEWS = ("Ruins collapsed view", "Ruins partly collapsed view")

STATE = {}                # bin -> the building's state and frame (filled by the hooks during a build)


def templates():
    common = {"type": "TerrainObjectLayer", "colliderCellSize": 128.0, "colliderCellRadius": 1, "farObjects": False,
              "farImpostors": False, "shadowLod": 1, "allowStretch": True}
    return {
        RUINS: common | {"layerName": RUINS, "viewDistance": 700.0, "lod1Distance": 40.0, "lod2Distance": 140.0,
                         "shadowDistance": 200.0, "shadowFadeWidth": 40.0},
        DEBRIS: common | {"layerName": DEBRIS, "viewDistance": 160.0, "lod1Distance": 15.0, "lod2Distance": 50.0,
                          "shadowDistance": 50.0, "shadowFadeWidth": 15.0},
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

    def city(self, px, pz):
        o = self.b["origin"]
        return o[0] + self.e[0] * px + self.n[0] * pz, o[1] + self.e[1] * px + self.n[1] * pz

    def place(self, name, px, py, pz, yaw=0.0, stretch=(1.0, 1.0, 1.0), centred=True, road=False, ground=True):
        """A piece at (px, py, pz) of the building frame (py from the building's base), turned
        yaw degrees. centred: (px, pz) is its outline's middle, else its own origin. Returns
        whether it went down (off the roadbed unless road, out of other buildings)."""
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
        if any(self.layout.other_building(x, z, self.bin) for x, z in points):
            self.layout.drop(piece["category"], "in another building")
            return False
        x, z = self.city(px, pz)
        y = self.b["y0"] + py
        if ground and pz > 0.0:
            y = min(y, self.layout.sidewalk_y(x, z, y))
        layer = RUINS if piece["category"] in BIG else DEBRIS
        self.layout.add(layer, piece, (x, y, z), self.yaw_b + yaw, (sx, sy, sz))
        return True

    def pick(self, *categories, place=None, names=None):
        options = [k for k, p in self.layout.pieces.items()
                   if (names and k in names) or (not names and p["category"] in categories
                                                 and (place is None or p["place"] == place))]
        return self.rng.choice(sorted(options)) if options else None

    def fit(self, size, target):
        low, high = self.layout.fit
        return min(max(target / size, low), high)

    # pieces common to the states
    def debris(self, count, reach):
        """Loose pieces in front of the building, up to reach metres out (or the curb)."""
        out = min(reach, (self.gap - self.layout.margin) if self.gap else reach)
        for _ in range(self.rng.randint(*count)):
            name = self.pick("bricks", "chunk", "beam", "steel", "pipe", "rebar", "sheet", "rubble_small")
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
        if rng.random() < rule["leaning_panel_chance"] and b["width"] > 4.5:
            self.place("Panel_Leaning_Brick_A", rng.uniform(0, b["width"] - 3.9), 0.0, 0.0, centred=False)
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
            if not standing[k]:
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
            name = self.pick("rubble_medium", place="ground")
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
        if "Corner_Stub_Brick_A" not in self.layout.pieces or min(b["width"], b["depth"]) < 8.0:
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
        heaps = sorted(k for k in heaps if k in self.layout.pieces)
        smaller = sorted(k for k, p in self.layout.pieces.items()
                         if p["category"] in ("rubble_medium", "rubble_small") and p["place"] == "ground")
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


def lay_out(text, states, rule):
    layout = Layout(text, rule)
    ruins = {}
    for bin_, b in sorted(states.items()):
        if b["state"] == "Intact":
            continue
        if b["state"] == "Collapsed":
            b.setdefault("top", 0.0)
        elif "top" not in b:
            continue
        ruin = Ruin(layout, bin_, b)
        {"Damaged": lambda: ruin.damaged(rule["damaged"]),
         "Partly collapsed": lambda: ruin.partial(rule["partial"]),
         "Collapsed": lambda: ruin.collapsed(rule["collapsed"])}[b["state"]]()
        ruins[bin_] = ruin
    return layout, ruins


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


def view_of(layout, ruins, states, state):
    """A street-level camera looking at the ruin of this state with the most ruins around it."""
    best = None
    for bin_, ruin in ruins.items():
        b = states[bin_]
        if b["state"] != state or ruin.gap is None or b["width"] < 10:
            continue
        mx, mz = ruin.city(b["width"] / 2, 0.0)
        around = sum(1 for other, o in ruins.items() if other != bin_ and states[other]["state"] != "Damaged"
                     and math.dist((mx, mz), o.city(states[other]["width"] / 2, 0.0)) < 90)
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
    for along in (VIEW_ALONG, -VIEW_ALONG, VIEW_ALONG / 2, -VIEW_ALONG / 2):
        if 0 <= s + along <= r["total"]:
            (x, y, z), _ = layout.streets.at(road, s + along, -side * r["half"] * 0.8)
            return (x, y + VIEW_EYE, z), (mx, b["y0"] + 4.0, mz)
    return None


def add_views(text, layout, ruins, states):
    for name in VIEWS:
        text = re.sub(rf'\n[ ]*<item name="{re.escape(name)}" .*?\n[ ]*</item>(?=\n)', "", text, count=1, flags=re.S)
    anchor = text.index('<item name="Times Square street"')
    indent = text[text.rfind("\n", 0, anchor) + 1:anchor]
    end = text.index(f"\n{indent}</item>", anchor) + len(f"\n{indent}</item>") + 1
    added = ""
    for name, state in zip(VIEWS, ("Collapsed", "Partly collapsed")):
        view = view_of(layout, ruins, states, state)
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
            f'shadowFadeWidth="{t["shadowFadeWidth"]:g}" shadowLod="{t["shadowLod"]}" farObjects="false" '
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


def building_archive(text, states):
    """The setting's copy of the assembled buildings (TerrainManager.buildingArchive: what the
    loaded cells draw): the city's archive with each ruined building's state in its `ruin`
    setting (BuildingAssembly.ruin, shown and editable in the inspector: 1 damaged, 2 partly
    collapsed: no crown or roof props, 3 collapsed: nothing assembled) and the partly collapsed
    ones lower. A collapsed building keeps its floors, so setting it back to 0 restores it.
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
    removed = lowered = 0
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
            if b and b["state"] in RUIN_SETTING:
                record = dict(record, building=dict(record["building"], ruin=RUIN_SETTING[b["state"]]))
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
            # ...on the ground: raised onto it where it rises a little (tools/apocalypse_ground_rule.py)
            settled = ground_rule.ground_settings(record, cell, header)
            if settled["position"][1] != record["position"][1]:
                RAISED[name] = settled["position"][1] - record["position"][1]
            kept.append(settled)
        if kept:
            out[cell] = kept
    ba.write(TERRAIN / "world.buildings", header["extent"], header["cells_x"], header["cells_y"],
             header["cell_width"], header["cell_depth"], out)
    text = text.replace(match.group(0), f'TerrainManager.buildingArchive="{BUILDINGS_ASSET}"', 1)
    return text, {"assembled buildings left out": removed, "assembled buildings lowered": lowered}


RAISED = {}          # building name -> how far building_archive raised it onto the ground (m)
RAISED_LAYERS = ("Ruins", "Ruin debris")


def raise_ruin_pieces(cells, span_x, span_z, shapely, raised=None):
    """Ruin pieces on a building that building_archive raised onto the ground (its base
    course, tools/apocalypse_ground_rule.py) move up with it: they were laid out on the
    city's building heights. Pieces on the street around it stay on the ground."""
    import apocalypse_footprints as footprints
    raised = RAISED if raised is None else raised
    tiers = [tier for tier in footprints.tiers(span_x, span_z, shapely) if raised.get(tier.name, 0.0) > 0.005]
    if not tiers:
        return {"ruin pieces raised with their building": 0}
    tree = shapely.STRtree([tier.polygon for tier in tiers])
    moved = 0
    for (cx, cz), entries in cells.items():
        for i, (name, placements, exact) in enumerate(entries):
            if name not in RAISED_LAYERS:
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


def apply(text, states=None, rule=None):
    """Lays the ruin pieces into the archive for the states the hooks recorded (or the given
    ones); returns the scene text (layer settings, ruin viewpoints) and a summary."""
    import shapely
    rule = rule or load_rule()
    states = states if states is not None else (STATE or json.loads(STATES.read_text(encoding="utf-8")))
    layout, ruins = lay_out(text, states, rule)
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
    text, assembled = building_archive(text, states)
    seated = seat_roof_items(kept, span_x, span_z, shapely) if source and source.group(1) else {}
    seated |= raise_ruin_pieces(kept, span_x, span_z, shapely) if source and source.group(1) else {}
    seated |= fit_stand_ins(kept, span_x, span_z, shapely) if source and source.group(1) else {}
    toa.write(ARCHIVE, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
              header["cell_depth"], layer_templates, kept)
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
                  "dropped": layout.dropped}


def summary(report):
    states = ", ".join(f"{n} {s.lower()}" for s, n in report["buildings"].items())
    pieces = ", ".join(f"{n} {c}" for c, n in report["pieces"].items())
    return (f"{states}; {report['placements']} pieces ({pieces}); {report['street blockages']} street blockages; "
            f"{report['roof items removed']} roof items removed, {report['blockout boxes changed']} blockout boxes "
            f"changed; assembled buildings: {report.get('assembled buildings left out', 0)} collapsed (ruin 3), "
            f"{report.get('assembled buildings lowered', 0)} lowered (ruin 2)")


if __name__ == "__main__":
    scene_text, report = apply(SCENE.read_text(encoding="utf-8"))
    SCENE.write_text(scene_text, encoding="utf-8", newline="\n")
    print(summary(report))
    print(json.dumps({k: report[k] for k in ("lighter by exclusion", "dropped")}, indent=1))
