"""Scene reads in the recording code, from the source (todo.md "Performance: the frame as a
pipeline", stage 1).

Recording (SceneRenderer::Render and what it calls) has to read only its packet
before it can run beside the next frame's update and preparation. This lists
where the recording sources still reach into the live scene:

  * `m_scene.<member>` / `scene.<member>` uses, by member;
  * `<pointer>-><member>` where the pointer's name is one the renderer uses for
    a scene component or object (mesh, material, cam, manager, layer, ...),
    by component type and member; `objectMesh->`, `policy->` / `lodPolicy->`
    (the LOD policy mesh) and `sourceMesh->` count as Mesh;
  * every `GetRuntimeLodMesh(...)` call, and a member read straight through it
    (`GetRuntimeLodMesh(lod)->GetGraphicsBuffer()`), as Mesh reads.

It is a text scan: names decide the type, so read the result as an inventory to
work through, not as proof. Calls made at run time through scene accessors
(with counts per frame and call stacks) come from the engine itself:
`ENGINE_RECORDING_READ_AUDIT=<file>` (Core/Scene/SceneReadAudit.h); pass that
file with --audit to summarise it too.

usage: python tools/recording_reads.py [--lines] [--type Mesh] [--audit file] [--stage back|front]

--stage splits SceneRendering.cpp at the per-draw loop's end ("Render phase 6"):
back = from there on (what B1 overlaps), front = before it.
"""
import argparse
import collections
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RENDERER = ROOT / "Engine/Core/Rendering/SceneRenderer"
# Frame preparation runs before recording; lighting bake and resource creation are not per frame.
# MeshDrawConfig.cpp fills the per-frame mesh config in preparation (recording calls it only for
# ENGINE_MESH_STATE_VERIFY). MaterialRenderRecord.cpp and TerrainDrawRecord.cpp build the material
# and terrain draw records in preparation.
NOT_RECORDING = {"SceneFramePreparation.cpp", "SceneRendererFramePreparation.cpp", "SceneLightingBake.cpp",
                 "SceneGraphics.cpp", "SceneRendererResources.cpp", "MeshDrawConfig.cpp",
                 "MaterialRenderRecord.cpp", "TerrainDrawRecord.cpp"}

# With --stage: the sources of view and draw preparation (the front half); the
# rest (batching, LOD selection, uploads, passes, portals) is the back half.
FRONT_FILES = {"SceneRendererDrawPreparation.cpp", "SceneRendererDrawPreparation.h", "SceneRendererViewPreparation.cpp",
               "SceneRendererViewPreparation.h", "SceneRendererVisibility.cpp", "SceneRendererVisibility.h",
               "SceneTextureFootprints.cpp", "SceneTextureFootprints.h", "RetainedDraws.h"}

# Receiver name (last identifier before "->") to scene type.
TYPES = [
    (r"(shadow|source|instanceSource|lod|proxy|far|geometry|object)?[mM]esh(Component)?|instanceSource|shadowMesh|"
     r"policy|lodPolicy", "Mesh"),
    (r"\w*[mM]aterial|mat", "Material"),
    (r"cam|\w*[cC]amera(Override)?", "Camera"),
    (r"object|obj|owner|Owner|Parent|parent|child|root|o", "Object"),
    (r"manager|\w*[tT]errainManager|managers|reliefManager", "TerrainManager"),
    (r"terrain|terrainSurface|coverTerrain", "Terrain"),
    (r"terrainBatch", "TerrainBatchAppearance"),
    (r"layer|objectLayer|drawLayer", "TerrainObjectLayer"),
    (r"\w*[lL]ight|sun", "Light"),
    (r"skinnedMesh|skin", "SkinnedMesh"),
    (r"skeleton", "Skeleton"),
    (r"sprite", "Sprite"),
    (r"\w*[sS]patialManipulator|manipulator|\w*[pP]ortal|chart\w*|\w*Chart", "SpatialManipulator"),
    (r"\w*[tT]exture|cookie|profile", "Texture"),
    (r"probe|group", "LightProbe"),
    (r"bakedLighting", "BakedLightingData"),
    (r"canvas|ui\w*", "UI"),
    (r"particles?|emitter|system", "Particles"),
    (r"grass\w*|field|bladeField", "Grass"),
    (r"component", "Component"),
    (r"water|decal|volume|fog|sky\w*|cloud\w*|wind|environment", "Environment"),
]
# Receivers that are renderer or graphics objects, not the scene.
IGNORE = re.compile(
    r"context|\w*[fF]actory|\w*[bB]uffer|\w*[pP]ipeline\w*|\w*[pP]rovider|it|found|entry|second|first|this|"
    r"self|renderer|draw|item|batch|tile|pool|job|task|handle|state|record|cache\w*|cached|data|packet|"
    r"occlusion\w*|pyramid|slot|ring|result|collector|statistics|stats|timings|block|chunk|range|view|pass|"
    r"cascade|shadow\w*|target|resource|native|device|commands?|list|heap|scratch|signal|merge|source|"
    r"existing|retained|prepared|previous|selected|active|current|next|last|group\w+|query|index|node|"
    r"renderItem|shaderCompiler|compiler|footprint|retained\w+|bounds|iterator|gather|buffers|builder|policy|"
    r"replay\w*|band|arrays|instanceData|geometry|blockData|runData|dx11\w+|contexts|lodPolicy|constants|"
    r"nativePacket|lightingBand|drawTarget|decisions|textures|full|white|"
    r"output|input|key|value|ptr|p|a|b|x|e|c|s|t|\w*[iI]mpl|m_\w+|\w*Graphics\w*|\w*Storage|\w*Arena")

# Receivers whose names look like scene types but are renderer state: the terrain
# virtual texture (a renderer member) and a draw's prepared MaterialRenderRecord.
NOT_SCENE = {"m_terrainVirtualTexture", "materialRecord"}

DEREF = re.compile(r"\b([A-Za-z_]\w*)\s*->\s*([A-Za-z_]\w*)")
SCENE = re.compile(r"\b(?:m_scene|scene)\s*(?:\.|->)\s*([A-Za-z_]\w*)")
# A runtime LOD mesh fetched from a Mesh, and what is read straight through it.
LOD_MESH = re.compile(r"\bGetRuntimeLodMesh\s*\(")
LOD_MESH_READ = re.compile(r"\bGetRuntimeLodMesh\s*\([^()]*\)\s*->\s*([A-Za-z_]\w*)")


def classify(name):
    for pattern, kind in TYPES:
        if re.fullmatch(pattern, name):
            return kind
    return None


def strip_comment(line):
    cut = line.find("//")
    return line if cut < 0 else line[:cut]


def scan(stage):
    reads = collections.defaultdict(lambda: collections.defaultdict(list))   # type -> member -> [(file, line)]
    unknown = collections.Counter()
    for path in sorted(RENDERER.rglob("*")):
        if path.suffix not in (".cpp", ".h") or path.name in NOT_RECORDING:
            continue
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        split = None
        if path.name == "SceneRendering.cpp":
            split = next((i for i, text in enumerate(lines) if "// Render phase 6:" in text), None)
        for number, raw in enumerate(lines, 1):
            if stage:
                if path.name == "SceneRendering.cpp" and split is not None:
                    front = number <= split
                else:
                    front = path.name in FRONT_FILES or path.parent.name == "Pipelines"
                if (stage == "front") != front:
                    continue
            line = strip_comment(raw)
            where = (path.relative_to(ROOT).as_posix(), number)
            for member in SCENE.findall(line):
                reads["Scene"][member].append(where)
            for _ in LOD_MESH.findall(line):
                reads["Mesh"]["GetRuntimeLodMesh"].append(where)
            for member in LOD_MESH_READ.findall(line):
                reads["Mesh"][member].append(where)
            for receiver, member in DEREF.findall(line):
                if member == "GetRuntimeLodMesh":
                    continue   # counted above, whatever the receiver
                if receiver in NOT_SCENE:
                    continue
                kind = classify(receiver)
                if kind:
                    reads[kind][member].append(where)
                elif not IGNORE.fullmatch(receiver):
                    unknown[receiver] += 1
    return reads, unknown


def audit(path):
    rows = []
    frames = 0
    for line in Path(path).read_text(encoding="utf-8", errors="replace").splitlines():
        parts = line.split("\t")
        if line.startswith("# frames"):
            frames = int(parts[1])
        elif len(parts) >= 5:
            rows.append((float(parts[0]), parts[1], parts[2], parts[3], parts[4], parts[5] if len(parts) > 5 else ""))
    by_type = collections.Counter()
    by_site = collections.Counter()
    for count, kind, kind_type, f0, f1, f2 in rows:
        name = kind_type.replace("class ", "").replace("struct ", "").replace("Engine::Components::", "")
        by_type[(kind, name)] += count
        # The first caller outside the accessors themselves.
        site = next((f for f in (f0, f1, f2) if f and not re.search(
            r"Scene::(FindGameCamera|FindObjectById|GetObjectId|AssertOwnerThread|GetComponents)|Transform::|Object::GetComponent", f)), f0)
        by_site[(kind, name, site)] += count
    print(f"\nrun-time audit: {frames} frames, {sum(by_type.values()):.0f} accessor reads a frame")
    print("  by kind and type (reads a frame):")
    for (kind, name), count in by_type.most_common():
        print(f"  {count:10.1f}  {kind:14s} {name}")
    print("  top call sites:")
    for (kind, name, site), count in by_site.most_common(40):
        print(f"  {count:10.1f}  {kind:14s} {name:28s} {site}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--lines", action="store_true", help="every file:line, not just counts")
    parser.add_argument("--type", default="", help="only this type")
    parser.add_argument("--audit", default="", help="ENGINE_RECORDING_READ_AUDIT output to summarise")
    parser.add_argument("--stage", choices=["back", "front"], default="")
    args = parser.parse_args()
    reads, unknown = scan(args.stage)
    total = sum(len(sites) for members in reads.values() for sites in members.values())
    print(f"source scan{' (' + args.stage + ' half)' if args.stage else ''}: {total} scene reads in the recording sources")
    for kind in sorted(reads, key=lambda k: -sum(len(s) for s in reads[k].values())):
        if args.type and kind != args.type:
            continue
        members = reads[kind]
        count = sum(len(sites) for sites in members.values())
        print(f"\n{kind}: {count} reads, {len(members)} members")
        for member in sorted(members, key=lambda m: -len(members[m])):
            sites = members[member]
            files = collections.Counter(Path(f).name for f, _ in sites)
            print(f"  {len(sites):4d}  {member:36s} " + ", ".join(f"{name} x{n}" for name, n in files.most_common(3)))
            if args.lines:
                for file, number in sites:
                    print(f"          {file}:{number}")
    if unknown and not args.type:
        print("\nreceivers not classified (check by hand): " +
              ", ".join(f"{name} x{count}" for name, count in unknown.most_common(40)))
    if args.audit:
        audit(args.audit)


if __name__ == "__main__":
    main()
