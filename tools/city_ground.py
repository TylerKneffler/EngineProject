"""Manhattan ground for the city scene (.md/todo.md, City stage 2): terrain
heights from the USGS 3DEP DEM in the city's rotated frame, a river bed below
the water, and the archives a TerrainManager streams.

Frame (shared with tools/build_city_blockout.py): a local tangent plane at
ORIGIN (Central Park), metres, turned GRID_ROTATION degrees so the street grid
runs along the axes: +z up the avenues (29 deg east of true north), +x across
them, +y up. Heights are NAVD88 metres (the DEM's and the footprints' datum).

Writes
  Engine/Core/Assets/City/Manhattan/Terrain/world.heights   height archive (TerrainHeightArchive v3)
  Engine/Core/Assets/City/Manhattan/Terrain/world.paint     paint archive: ground, river bed
  .local/city/ground.npz                                    the height grid (blockout reads it)

Data (cached in .local/city/dem, fetched when missing; --refresh fetches again)
  USGS 3DEP Elevation ImageServer (public domain), exportImage in WGS84:
  4 m over the island band (|x| <= FINE_HALF_WIDTH), 16 m over the whole map.
  Open water comes back as the water surface (about -0.6 m).

River bed: open water is low ground connected to the map's edge; its bed
drops SHORE_DROP m at the shore (the seawall) and deepens by BED_SLOPE per metre
from it, to BED_DEPTH. The DEM has no bathymetry; this stands in for it.

Usage: python tools/city_ground.py [--refresh]
"""

import argparse
import hashlib
import json
import math
import struct
import subprocess
import zlib
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import ndimage

ROOT = Path(__file__).resolve().parents[1]
TERRAIN = ROOT / "Engine" / "Core" / "Assets" / "City" / "Manhattan" / "Terrain"
HEIGHTS = TERRAIN / "world.heights"
PAINT = TERRAIN / "world.paint"
CACHE = ROOT / ".local" / "city"
DEM_CACHE = CACHE / "dem2"   # tiles with the extent the service returned (dem/ had misregistered ones)
GRID_CACHE = CACHE / "ground.npz"

DEM_SERVICE = "https://elevation.nationalmap.gov/arcgis/rest/services/3DEPElevation/ImageServer/exportImage"

ORIGIN = (40.7831, -73.9712)    # lat, lon: Manhattan's reference point (Central Park)
GRID_ROTATION = 28.9            # degrees: the street grid's avenues east of true north
KX = 111320.0 * math.cos(math.radians(ORIGIN[0]))
KY = 110574.0

# Terrain layout: 128 m cells of 32 x 4 m, cells -EXTENT..EXTENT on both axes
# (22.9 km square; the island runs about -9.5..+10.5 km along z).
EXTENT = 89
CELLS = 32
SPACING = 4.0
SPAN = CELLS * SPACING
SCALE = 256.0                   # height archive: 1/256 m steps, +-128 m

FINE_HALF_WIDTH = 4800.0        # m across the avenues: the island, both rivers, the facing shores
FINE_RES = 4.0
COARSE_RES = 16.0
TILE = 2048.0                   # m per DEM request, in the rotated frame
NODATA = -9999.0

WATER_BELOW = 0.3               # m: DEM samples at or under this, joined to the map edge, are water
SHORE_DROP = 3.0                # m below the water surface at the shore (seawall)
BED_SLOPE = 0.12                # m deeper per metre from the shore
BED_DEPTH = 15.0                # m at most
WATER_LEVEL = 0.0               # the scene's water plane

# Paint layers (TerrainManager.terrainLayers, in this order).
PAINT_LAYERS = [
    "Assets/Materials/Terrain/PBR/gravel.material",   # ground (stage 3 paints streets and parks)
    "Assets/Materials/Terrain/PBR/sand.material",     # river bed
]


# --- frame -----------------------------------------------------------------------

_COS, _SIN = math.cos(math.radians(GRID_ROTATION)), math.sin(math.radians(GRID_ROTATION))


def rotate(east, north):
    """Local east/north metres to the city frame (x across, z up the avenues)."""
    east, north = np.asarray(east, dtype=np.float64), np.asarray(north, dtype=np.float64)
    return east * _COS - north * _SIN, east * _SIN + north * _COS


def unrotate(x, z):
    x, z = np.asarray(x, dtype=np.float64), np.asarray(z, dtype=np.float64)
    return x * _COS + z * _SIN, -x * _SIN + z * _COS


def local(lon, lat):
    """Degrees to city-frame metres (x, z)."""
    east = (np.asarray(lon, dtype=np.float64) - ORIGIN[1]) * KX
    north = (np.asarray(lat, dtype=np.float64) - ORIGIN[0]) * KY
    return rotate(east, north)


def lonlat(x, z):
    east, north = unrotate(x, z)
    return east / KX + ORIGIN[1], north / KY + ORIGIN[0]


# --- grid ------------------------------------------------------------------------

SIDE = (2 * EXTENT + 1) * CELLS + 1          # vertices per axis
FIRST = -EXTENT * SPAN                       # x and z of vertex 0 (cell -EXTENT's corner)


def grid_coordinate(index):
    return FIRST + np.asarray(index, dtype=np.float64) * SPACING


# --- DEM -------------------------------------------------------------------------

def curl(url, params, out):
    args = ["curl", "-sS", "-f", "--retry", "4", "--retry-delay", "5", "-m", "600", "-G", url, "-o", str(out)]
    for key, value in params.items():
        args += ["--data-urlencode", f"{key}={value}"]
    subprocess.run(args, check=True)


def fetch_tile(x0, z0, x1, z1, resolution, name, refresh):
    """A north-up DEM image covering the rotated rectangle, cached with the
    extent the service actually returned: it widens a requested extent to
    keep its pixels square, so the image is sampled by that extent, never by
    the requested one (tiles misregistered by up to 55 m in height otherwise)."""
    corners = np.array([lonlat(x, z) for x in (x0, x1) for z in (z0, z1)])
    # Square pixels in degrees, `resolution` m north-south (finer east-west).
    pixel = resolution / KY
    lon0 = corners[:, 0].min() - 2 * pixel
    lat0 = corners[:, 1].min() - 2 * pixel
    width = int(math.ceil((corners[:, 0].max() + 2 * pixel - lon0) / pixel))
    height = int(math.ceil((corners[:, 1].max() + 2 * pixel - lat0) / pixel))
    lon1, lat1 = lon0 + width * pixel, lat0 + height * pixel
    path, meta = DEM_CACHE / f"{name}.tif", DEM_CACHE / f"{name}.json"
    if refresh or not path.exists() or not meta.exists():
        DEM_CACHE.mkdir(parents=True, exist_ok=True)
        curl(DEM_SERVICE, {
            "bbox": f"{lon0:.10f},{lat0:.10f},{lon1:.10f},{lat1:.10f}", "bboxSR": "4326", "imageSR": "4326",
            "size": f"{width},{height}", "format": "tiff", "pixelType": "F32", "noData": f"{NODATA:g}",
            "compression": "LZ77", "interpolation": "RSP_BilinearInterpolation", "f": "json",
        }, meta)
        info = json.loads(meta.read_text(encoding="utf-8"))
        if "href" not in info:
            raise RuntimeError(f"{name}: {info}")
        curl(info["href"], {}, path)
    info = json.loads(meta.read_text(encoding="utf-8"))
    extent = info["extent"]
    image = np.array(Image.open(path), dtype=np.float32)
    if image.shape != (info["height"], info["width"]):
        raise RuntimeError(f"{path.name}: {image.shape} instead of {(info['height'], info['width'])}")
    return image, (extent["xmin"], extent["ymin"], extent["xmax"], extent["ymax"])


def sample_tile(image, bounds, x, z):
    """Bilinear DEM heights at city-frame points (NaN where there is none)."""
    lon0, lat0, lon1, lat1 = bounds
    lon, lat = lonlat(x, z)
    height, width = image.shape
    col = (lon - lon0) / (lon1 - lon0) * width - 0.5
    row = (lat1 - lat) / (lat1 - lat0) * height - 0.5
    data = np.where(image <= NODATA + 1, np.nan, image)
    return ndimage.map_coordinates(data, [row, col], order=1, mode="nearest", prefilter=False)


def fill(grid, x0, z0, x1, z1, resolution, name, refresh):
    """Samples one rotated tile into the grid's vertices inside it."""
    i0 = max(0, int(math.ceil((x0 - FIRST) / SPACING)))
    i1 = min(SIDE - 1, int(math.floor((x1 - FIRST) / SPACING)))
    j0 = max(0, int(math.ceil((z0 - FIRST) / SPACING)))
    j1 = min(SIDE - 1, int(math.floor((z1 - FIRST) / SPACING)))
    if i0 > i1 or j0 > j1:
        return 0
    image, bounds = fetch_tile(x0, z0, x1, z1, resolution, name, refresh)
    xs, zs = np.meshgrid(grid_coordinate(np.arange(i0, i1 + 1)), grid_coordinate(np.arange(j0, j1 + 1)))
    values = sample_tile(image, bounds, xs.ravel(), zs.ravel()).reshape(xs.shape)
    target = grid[j0:j1 + 1, i0:i1 + 1]
    keep = np.isfinite(values)
    target[keep] = values[keep]
    return int(keep.sum())


def dem_grid(refresh):
    """The DEM on the terrain's vertex grid: rows along z, columns along x."""
    grid = np.full((SIDE, SIDE), np.nan, dtype=np.float32)
    low, high = FIRST, FIRST + (SIDE - 1) * SPACING
    coarse_tile = TILE * 4
    steps = int(math.ceil((high - low) / coarse_tile))
    for a in range(steps):
        for b in range(steps):
            x0, z0 = low + a * coarse_tile, low + b * coarse_tile
            fill(grid, x0, z0, x0 + coarse_tile, z0 + coarse_tile, COARSE_RES, f"coarse_{a}_{b}", refresh)
            print(f"  coarse tile {a},{b}", flush=True)
    across = int(math.ceil(2 * FINE_HALF_WIDTH / TILE))
    along = int(math.ceil((high - low) / TILE))
    for a in range(across):
        for b in range(along):
            x0, z0 = -FINE_HALF_WIDTH + a * TILE, low + b * TILE
            fill(grid, x0, z0, min(x0 + TILE, FINE_HALF_WIDTH), z0 + TILE, FINE_RES, f"fine_{a}_{b}", refresh)
        print(f"  fine column {a + 1}/{across}", flush=True)
    return grid


# --- river bed -------------------------------------------------------------------

def shape_water(dem):
    """Open water (low ground joined to the map edge, or no data) gets a bed."""
    heights = np.where(np.isfinite(dem), dem, NODATA).astype(np.float32)
    low = heights <= WATER_BELOW
    labels, count = ndimage.label(low)
    edge = np.unique(np.concatenate([labels[0], labels[-1], labels[:, 0], labels[:, -1]]))
    water = np.isin(labels, edge[edge > 0])
    distance = ndimage.distance_transform_edt(water) * SPACING
    bed = WATER_LEVEL - np.minimum(BED_DEPTH, SHORE_DROP + BED_SLOPE * np.maximum(distance - SPACING, 0.0))
    heights = np.where(water, bed, heights).astype(np.float32)
    return heights, water


# --- archives --------------------------------------------------------------------

def layer_for_height(h):
    """TerrainHeightArchive::LayerForHeight (bands -12, 0, 16)."""
    return np.select([h < -12.0, h < 0.0, h < 16.0], [0, 1, 2], 3).astype(np.uint8)


def cells():
    for cz in range(-EXTENT, EXTENT + 1):
        for cx in range(-EXTENT, EXTENT + 1):
            i = (cx + EXTENT) * CELLS
            j = (cz + EXTENT) * CELLS
            yield cx, cz, slice(j, j + CELLS + 1), slice(i, i + CELLS + 1)


def write_heights(heights):
    """TerrainHeightArchive version 3, every cell at full resolution."""
    quantized = np.clip(np.rint(heights * SCALE), -32768, 32767).astype("<i2")
    signature = int.from_bytes(hashlib.blake2b(quantized.tobytes(), digest_size=8).digest(), "little") | 1
    codes = layer_for_height(heights)
    TERRAIN.mkdir(parents=True, exist_ok=True)
    temporary = HEIGHTS.with_suffix(".heights.tmp")
    with open(temporary, "wb") as out:
        out.write(struct.pack("<QIQiiif", 0x31544748524E5254, 3, signature, EXTENT, CELLS, CELLS, SCALE))
        out.write(struct.pack("<ii", EXTENT, 1))     # fine half extent: all; coarse stride 1
        for _, _, rows, cols in cells():
            out.write(quantized[rows, cols].tobytes())
            flat = codes[rows, cols].ravel()
            padded = np.zeros((flat.size + 3) // 4 * 4, dtype=np.uint8)
            padded[:flat.size] = flat
            packed = (padded[0::4] | (padded[1::4] << 2) | (padded[2::4] << 4) | (padded[3::4] << 6)).astype(np.uint8)
            out.write(packed.tobytes())
    temporary.replace(HEIGHTS)
    return signature


def write_paint(heights, water):
    """TerrainPaintArchive version 1: ground, river bed (soft across the shore)."""
    bed = np.clip((0.5 - heights) / 2.0, 0.0, 1.0)
    bed = bed * bed * (3.0 - 2.0 * bed)
    bed = np.where(water, 1.0, bed)
    planes = np.stack([1.0 - bed, bed])
    quantized = np.clip(np.rint(planes * 255.0), 0, 255).astype(np.uint8)
    lushness = np.zeros(heights.shape, dtype=np.uint8)
    side = 2 * EXTENT + 1
    blocks = []
    for _, _, rows, cols in cells():
        raw = b"".join(quantized[layer][rows, cols].tobytes() for layer in range(len(PAINT_LAYERS)))
        raw += lushness[rows, cols].tobytes()
        blocks.append((zlib.compress(raw, 9), len(raw)))
    temporary = PAINT.with_suffix(".paint.tmp")
    with open(temporary, "wb") as out:
        out.write(struct.pack("<QIiiiI", 0x41544E50524E5254, 1, EXTENT, CELLS, CELLS, len(PAINT_LAYERS)))
        offset = out.tell() + side * side * 16
        for block, raw in blocks:
            out.write(struct.pack("<QII", offset, len(block), raw))
            offset += len(block)
        for block, _ in blocks:
            out.write(block)
    temporary.replace(PAINT)


# --- for the blockout ---------------------------------------------------------------

class Ground:
    """The terrain heights (from ground.npz) at city-frame points."""

    def __init__(self, path=GRID_CACHE):
        data = np.load(path)
        self.heights = data["heights"]

    def at(self, x, z):
        scalar = np.ndim(x) == 0
        col = (np.atleast_1d(np.asarray(x, dtype=np.float64)) - FIRST) / SPACING
        row = (np.atleast_1d(np.asarray(z, dtype=np.float64)) - FIRST) / SPACING
        heights = ndimage.map_coordinates(self.heights, [row, col], order=1, mode="nearest", prefilter=False)
        return float(heights[0]) if scalar else heights

    def lowest(self, polygon, step=2.0):
        """The lowest ground along a footprint's outline and at its centre."""
        ring = polygon.exterior if hasattr(polygon, "exterior") else polygon.convex_hull.exterior
        length = max(ring.length, step)
        points = [ring.interpolate(d) for d in np.arange(0.0, length, step)] + [polygon.centroid]
        xs = np.array([p.x for p in points])
        zs = np.array([p.y for p in points])
        return float(self.at(xs, zs).min())


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--refresh", action="store_true", help="fetch the DEM again")
    args = parser.parse_args()
    print(f"DEM on {SIDE} x {SIDE} vertices ({SIDE * SPACING / 1000:.1f} km, {SPACING:g} m)", flush=True)
    dem = dem_grid(args.refresh)
    missing = int(np.isnan(dem).sum())
    # Tiles must join: the step across a tile edge should look like any other
    # step between neighbouring samples on land.
    steps = np.abs(np.diff(dem, axis=1))
    land = (dem[:, 1:] > 1) & (dem[:, :-1] > 1)
    edges = [int(round((-FINE_HALF_WIDTH + a * TILE - FIRST) / SPACING)) - 1
             for a in range(1, int(math.ceil(2 * FINE_HALF_WIDTH / TILE)))]
    typical = float(np.nanmedian(steps[land]))
    seam = float(np.nanmedian(np.concatenate([steps[:, e][land[:, e]] for e in edges])))
    print(f"steps between land samples: median {typical:.3f} m, across tile edges {seam:.3f} m", flush=True)
    if seam > 4 * typical + 0.05:
        raise SystemExit("DEM tiles do not join (misregistered): not writing the archives")
    heights, water = shape_water(dem)
    np.savez_compressed(GRID_CACHE, heights=heights)
    signature = write_heights(heights)
    write_paint(heights, water)
    land = heights[~water]
    print(f"missing DEM samples {missing}; water {water.mean() * 100:.1f}% of the map; "
          f"land {land.min():.1f}..{land.max():.1f} m; bed down to {heights.min():.1f} m")
    print(f"{HEIGHTS.relative_to(ROOT)}: {HEIGHTS.stat().st_size / 2**20:.1f} MiB (signature {signature:#018x}); "
          f"{PAINT.relative_to(ROOT)}: {PAINT.stat().st_size / 2**20:.1f} MiB")


if __name__ == "__main__":
    main()
