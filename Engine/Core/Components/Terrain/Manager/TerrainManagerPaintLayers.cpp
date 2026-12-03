#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Objects/TerrainBatchAppearance.h"
#include "Core/Components/Terrain/Data/TerrainLayerArrays.h"
#include "Core/Components/Terrain/Data/TerrainPaintArchive.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>

// Paint layer edits (TerrainManager.h, "Paint layer edits"): the inspector's
// layer list, the background remap of the paint archive, and undo through
// snapshots of the files.
namespace Engine::Components
{
// The renderer's per-layer data (ObjectGPUData::terrainLayerParams and
// terrainMacroColors, the layer texture arrays) holds this many layers.
static_assert(TerrainManager::MaxPaintLayers == TerrainLayerArrays::MaxLayers,
    "paint layers and the renderer's layer slots must agree");

namespace
{
namespace fs = std::filesystem;

// The files of one paint layout: the archive and the cells' edits, as
// snapshot copies (hard links where the volume allows: every writer replaces
// these files by renaming, never in place, so a link keeps the old content).
struct LayoutSnapshot
{
    std::string archive;                          // empty: the map had none
    std::map<std::string, std::string> edits;     // original path -> copy
};

// Per process: undo and redo recreate the manager from scene snapshots, so
// what the files are now and the snapshots outlive any one manager.
struct LayoutHistory
{
    std::mutex mutex;
    std::map<std::string, std::map<uint64_t, LayoutSnapshot>> snapshots;   // key -> revision
    std::map<std::string, uint64_t> current;                               // key -> revision on disk
    fs::path folder;
    uint64_t counter = 0;
    ~LayoutHistory()
    {
        std::error_code error;
        if (!folder.empty()) fs::remove_all(folder, error);
    }
};

LayoutHistory& History()
{
    static LayoutHistory history;
    return history;
}

uint64_t NewRevision(LayoutHistory& history)
{
    const uint64_t now = uint64_t(std::chrono::system_clock::now().time_since_epoch().count());
    const uint64_t revision = (now ^ (++history.counter * 0x9e3779b97f4a7c15ull)) | 1ull;
    return revision;
}

fs::path SnapshotFolder(LayoutHistory& history)
{
    if (history.folder.empty())
    {
        std::error_code error;
        history.folder = fs::temp_directory_path(error) / ("EngineTerrainPaintLayers_" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    }
    return history.folder;
}

bool LinkOrCopy(const fs::path& from, const fs::path& to)
{
    std::error_code error;
    fs::remove(to, error);
    error.clear();
    fs::create_hard_link(from, to, error);
    if (!error) return true;
    error.clear();
    return fs::copy_file(from, to, fs::copy_options::overwrite_existing, error) && !error;
}

// A snapshot copy back over its file: copied beside it, then renamed over it
// (retried while a reader holds the file).
bool RestoreFile(const std::string& snapshot, const std::string& target)
{
    const std::string temporary = target + ".restore.tmp";
    std::error_code error;
    fs::remove(temporary, error);
    error.clear();
    if (!fs::copy_file(snapshot, temporary, fs::copy_options::overwrite_existing, error) || error) return false;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
        error.clear();
        fs::rename(temporary, target, error);
        if (!error) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    fs::remove(temporary, error);
    return false;
}

bool ReplaceWith(const std::string& temporary, const std::string& target)
{
    std::error_code error;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
        error.clear();
        fs::rename(temporary, target, error);
        if (!error) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}

LayoutSnapshot TakeSnapshot(LayoutHistory& history, uint64_t revision, const std::string& archive,
    const std::vector<std::string>& edits, bool& ok)
{
    ok = true;
    LayoutSnapshot snapshot;
    std::error_code error;
    const fs::path folder = SnapshotFolder(history) / (std::to_string(revision) + "_" +
        std::to_string(++history.counter));
    fs::create_directories(folder, error);
    if (!archive.empty() && fs::exists(archive, error))
    {
        snapshot.archive = (folder / "archive.paint").string();
        ok &= LinkOrCopy(archive, snapshot.archive);
    }
    size_t index = 0;
    for (const auto& path : edits)
    {
        const std::string copy = (folder / ("edit_" + std::to_string(index++) + ".terrainedit")).string();
        error.clear();
        if (fs::copy_file(path, copy, fs::copy_options::overwrite_existing, error) && !error)
            snapshot.edits[path] = copy;
        else
            ok = false;
    }
    return snapshot;
}

// The copies of a snapshot that is replaced.
void DropSnapshot(const LayoutSnapshot& snapshot)
{
    std::error_code error;
    if (!snapshot.archive.empty()) fs::remove(snapshot.archive, error);
    for (const auto& [path, copy] : snapshot.edits) fs::remove(copy, error);
}

bool RestoreSnapshot(const LayoutSnapshot& snapshot, const std::string& archive)
{
    bool ok = true;
    if (!snapshot.archive.empty() && !archive.empty()) ok &= RestoreFile(snapshot.archive, archive);
    for (const auto& [path, copy] : snapshot.edits) ok &= RestoreFile(copy, path);
    return ok;
}

std::string LayerName(const std::string& material)
{
    if (material.empty()) return "(no material)";
    return fs::path(material).stem().string();
}
}

struct TerrainManager::PaintLayerJob
{
    TerrainLayerRemap remap;
    std::vector<TerrainLayerSource> layers;
    std::string description;
    // The archive (resolved; empty: none or not remapped) and the remapped
    // copy beside it, moved over it when the job is installed.
    std::string archive, output;
    std::atomic<bool> cancel{false}, finished{false};
    std::atomic<size_t> done{0}, total{0};
    bool ok = false;
    std::string error;
    std::thread thread;
};

std::string TerrainManager::PaintLayerLimitReason(size_t layers)
{
    if (layers == 0) return "A terrain needs at least one paint layer.";
    if (layers <= MaxPaintLayers) return {};
    return "At most " + std::to_string(MaxPaintLayers) + " paint layers: the terrain shader blends " +
        std::to_string(MaxPaintLayers) + " (two RGBA paint slices: layers 1-4, then 5-6 with lushness), and "
        "each layer's material data fills the fixed 2048-byte object record.";
}

std::string TerrainManager::PaintLayoutKey() const
{
    const std::string archive = paintArchive.empty() ? std::string{} : Mesh::ResolveFilePath(paintArchive);
    if (archive.empty() && cellDataDirectory.empty()) return {};
    return archive + "|" + cellDataDirectory;
}

std::vector<std::string> TerrainManager::PaintLayerEditFiles() const
{
    std::vector<std::string> files;
    std::error_code error;
    if (cellDataDirectory.empty() || !fs::is_directory(cellDataDirectory, error)) return files;
    for (const auto& entry : fs::directory_iterator(cellDataDirectory, error))
        if (entry.path().extension() == ".terrainedit" && entry.is_regular_file(error))
            files.push_back(entry.path().string());
    std::sort(files.begin(), files.end());
    return files;
}

bool TerrainManager::AddPaintLayer(const TerrainLayerSource& layer, std::string* error)
{
    auto layers = terrainLayers;
    layers.push_back(layer);
    return StartPaintLayerJob(TerrainLayerRemap::Append(terrainLayers.size()), std::move(layers),
        "Adding layer " + LayerName(layer.material), error);
}

bool TerrainManager::RemovePaintLayer(size_t layer, std::string* error)
{
    if (layer >= terrainLayers.size())
    {
        if (error) *error = "No layer " + std::to_string(layer) + ".";
        return false;
    }
    // Ground only the removed layer covered goes to the default layer (the
    // first remaining one when the default itself goes).
    const int fallback = int(layer) == defaultPaintLayer ? 0
        : defaultPaintLayer - (defaultPaintLayer > int(layer) ? 1 : 0);
    auto layers = terrainLayers;
    layers.erase(layers.begin() + std::ptrdiff_t(layer));
    return StartPaintLayerJob(TerrainLayerRemap::Remove(terrainLayers.size(), layer, fallback), std::move(layers),
        "Removing layer " + LayerName(terrainLayers[layer].material), error);
}

bool TerrainManager::MovePaintLayer(size_t from, size_t to, std::string* error)
{
    if (from >= terrainLayers.size() || to >= terrainLayers.size() || from == to)
    {
        if (error) *error = "Cannot move layer " + std::to_string(from) + " to " + std::to_string(to) + ".";
        return false;
    }
    const auto remap = TerrainLayerRemap::Move(terrainLayers.size(), from, to);
    std::vector<TerrainLayerSource> layers;
    for (const int source : remap.sourceOf) layers.push_back(terrainLayers[size_t(source)]);
    return StartPaintLayerJob(remap, std::move(layers),
        "Moving layer " + LayerName(terrainLayers[from].material), error);
}

bool TerrainManager::StartPaintLayerJob(const TerrainLayerRemap& remap, std::vector<TerrainLayerSource> layers,
    std::string description, std::string* error)
{
    const auto refuse = [&](const std::string& why) {
        m_paintLayerMessage = why;
        if (error) *error = why;
        return false;
    };
    if (m_paintLayerJob) return refuse("A layer change is still running.");
    if (Owner && Owner->GetScene() && Owner->GetScene()->HasStarted())
        return refuse("Paint layers change in the editor, not while playing.");
    if (m_proceduralBuilder && !m_archiveBuilder)
        return refuse("This terrain's cells come from a scene script's builder, which sets their layers.");
    if (const std::string limit = PaintLayerLimitReason(layers.size()); !limit.empty()) return refuse(limit);
    if (!remap.Valid() || remap.oldCount != terrainLayers.size() || remap.NewCount() != layers.size())
        return refuse("Invalid layer change.");
    auto job = std::make_shared<PaintLayerJob>();
    job->remap = remap;
    job->layers = std::move(layers);
    job->description = std::move(description);
    m_paintLayerMessage.clear();
    if (!paintArchive.empty())
    {
        const std::string archive = Mesh::ResolveFilePath(paintArchive);
        std::error_code fsError;
        if (fs::exists(archive, fsError))
        {
            const auto opened = TerrainPaintArchive::Open(archive);
            if (!opened) return refuse("The paint archive " + paintArchive + " cannot be read.");
            if (size_t(opened->GetHeader().layers) == remap.oldCount)
            {
                job->archive = archive;
                job->output = archive + ".layers.tmp";
            }
            else
                // Out of step already (the cells ignore it): left as it is.
                m_paintLayerMessage = "The paint archive has " + std::to_string(opened->GetHeader().layers) +
                    " layers, the list " + std::to_string(remap.oldCount) + ": it was left as it is.";
        }
    }
    PaintLayerJob* raw = job.get();
    job->thread = std::thread([raw]
    {
        if (raw->archive.empty()) raw->ok = true;
        else
            raw->ok = TerrainPaintArchive::Remap(raw->archive, raw->output, raw->remap, &raw->cancel,
                [raw](size_t done, size_t total) { raw->done = done; raw->total = total; }, &raw->error);
        raw->finished = true;
    });
    m_paintLayerJob = std::move(job);
    return true;
}

TerrainManager::PaintLayerJobStatus TerrainManager::GetPaintLayerJobStatus() const
{
    PaintLayerJobStatus status;
    if (!m_paintLayerJob) return status;
    status.running = true;
    status.cellsDone = m_paintLayerJob->done;
    status.cellsTotal = m_paintLayerJob->total;
    status.description = m_paintLayerJob->description;
    return status;
}

void TerrainManager::CancelPaintLayerJob()
{
    if (!m_paintLayerJob) return;
    StopPaintLayerJob();
    m_paintLayerMessage = "Layer change cancelled; nothing was written.";
}

void TerrainManager::StopPaintLayerJob()
{
    if (!m_paintLayerJob) return;
    auto job = std::move(m_paintLayerJob);
    job->cancel = true;
    if (job->thread.joinable()) job->thread.join();
    std::error_code error;
    if (!job->output.empty()) fs::remove(job->output, error);
}

bool TerrainManager::FinishPaintLayerJob(bool wait)
{
    if (!m_paintLayerJob || (!wait && !m_paintLayerJob->finished)) return false;
    auto job = std::move(m_paintLayerJob);
    if (job->thread.joinable()) job->thread.join();
    std::error_code fsError;
    if (job->cancel || !job->ok)
    {
        if (!job->output.empty()) fs::remove(job->output, fsError);
        m_paintLayerMessage = job->cancel ? "Layer change cancelled; nothing was written."
            : "Layer change failed: " + job->error;
        return false;
    }
    // The loaded cells go first: their unsaved hand paint is written in the
    // layout it was painted in, and the remap below takes it along.
    InvalidatePrepared();
    for (auto it = m_loaded.begin(); it != m_loaded.end(); )
    {
        const Cell cell = it->first;
        ++it;
        if (m_proceduralCells.count(cell)) UnloadCell(cell);
    }
    const std::string key = PaintLayoutKey();
    const std::string archive = paintArchive.empty() ? std::string{} : Mesh::ResolveFilePath(paintArchive);
    const auto edits = PaintLayerEditFiles();
    auto& history = History();
    std::unique_lock lock(history.mutex);
    // The files as they are now, for undo (taken again at every change: hand
    // paint since the last one is in them).
    bool snapshotOk = true;
    if (!key.empty())
    {
        auto& slot = history.snapshots[key][m_paintLayoutRevision];
        DropSnapshot(slot);
        slot = TakeSnapshot(history, m_paintLayoutRevision, job->output.empty() ? std::string{} : archive, edits,
            snapshotOk);
    }
    if (!snapshotOk)
    {
        if (!job->output.empty()) fs::remove(job->output, fsError);
        m_paintLayerMessage = "Layer change failed: the files could not be copied for undo.";
        return false;
    }
    const LayoutSnapshot* before = key.empty() ? nullptr : &history.snapshots[key][m_paintLayoutRevision];
    bool ok = true;
    for (const auto& path : edits)
        if (!TerrainPaintArchive::RemapEditFile(path, cellsX, cellsY, job->remap))
        {
            std::fprintf(stderr, "[TerrainManager] could not remap the paint of %s\n", path.c_str());
            ok = false;
            break;
        }
    if (ok && !job->output.empty() && !ReplaceWith(job->output, job->archive)) ok = false;
    if (!ok)
    {
        if (before) RestoreSnapshot(*before, {});   // the edit files back; the archive was not replaced
        if (!job->output.empty()) fs::remove(job->output, fsError);
        m_paintLayerMessage = "Layer change failed: a cell's edit or the paint archive could not be written.";
        return false;
    }
    const int oldDefault = defaultPaintLayer, oldSteep = volumeSteepLayer;
    terrainLayers = std::move(job->layers);
    const int newDefault = job->remap.NewIndexOf(oldDefault);
    defaultPaintLayer = newDefault >= 0 ? newDefault : job->remap.fallbackLayer;
    const int newSteep = job->remap.NewIndexOf(oldSteep);
    volumeSteepLayer = std::clamp(newSteep >= 0 ? newSteep : job->remap.fallbackLayer, 0,
        int(MaxPaintLayers) - 1);
    m_paintLayoutRevision = NewRevision(history);
    if (!key.empty())
    {
        bool afterOk = true;
        history.snapshots[key][m_paintLayoutRevision] =
            TakeSnapshot(history, m_paintLayoutRevision, job->output.empty() ? std::string{} : archive, edits,
                afterOk);
        history.current[key] = m_paintLayoutRevision;
        if (!afterOk) std::fprintf(stderr, "[TerrainManager] paint layer change: redo snapshot incomplete\n");
    }
    lock.unlock();
    m_paintLayerMessage = job->description + ": done.";
    ReloadPaintLayers();
    return true;
}

void TerrainManager::RestorePaintLayout(uint64_t revision)
{
    m_paintLayoutRevision = revision;
    const std::string key = PaintLayoutKey();
    if (key.empty()) return;
    auto& history = History();
    std::lock_guard lock(history.mutex);
    const auto current = history.current.find(key);
    // First seen this session: the files are what the scene describes.
    if (current == history.current.end()) { history.current[key] = revision; return; }
    if (current->second == revision) return;
    const LayoutSnapshot* snapshot = nullptr;
    if (const auto revisions = history.snapshots.find(key); revisions != history.snapshots.end())
        if (const auto found = revisions->second.find(revision); found != revisions->second.end())
            snapshot = &found->second;
    // A revision from another session: the files stay as they are.
    if (!snapshot)
    {
        std::fprintf(stderr, "[TerrainManager] paint layout %llu is not known this session; files left as they are\n",
            static_cast<unsigned long long>(revision));
        return;
    }
    const std::string archive = paintArchive.empty() ? std::string{} : Mesh::ResolveFilePath(paintArchive);
    if (!RestoreSnapshot(*snapshot, archive))
        std::fprintf(stderr, "[TerrainManager] paint layout %llu: some files could not be restored\n",
            static_cast<unsigned long long>(revision));
    history.current[key] = revision;
    m_paintArchiveOpened.clear();
    m_paintArchive.reset();
    m_farLayerMaterials.clear();
    m_farRock = {};
}

void TerrainManager::ReloadPaintLayers()
{
    m_paintLayerReloadPending = false;
    // The archive is opened again (its layer count and signature changed).
    m_paintArchiveOpened.clear();
    m_paintArchive.reset();
    // Distant tiles take their layer materials from the first loaded cell
    // again (TerrainManagerFarVolume.cpp).
    m_farLayerMaterials.clear();
    m_farRock = {};
    for (auto& [nodeKey, node] : m_farNodes)
        if (node.object)
            if (auto* appearance = node.object->GetComponent<TerrainBatchAppearance>())
                appearance->materials.clear();
    // The builder, cell cache and macro map are keyed by the layers: the
    // loaded cells rebuild with them.
    m_archiveKey = 0;
    ConfigureArchiveTerrain();
}

bool TerrainManager::DrawPaintLayers(Engine::Core::IInspectorUi& ui)
{
    bool changed = false;
    const auto status = GetPaintLayerJobStatus();
    ui.Separator();
    ui.Label("Paint layers");
    ui.Tooltip("The materials procedural cells are painted with (the paint archive's weights and the cells' "
        "hand paint, by layer). Adding, removing or reordering rewrites the paint archive and the cells' "
        "edits so every vertex keeps its materials; undo brings them back.");
    ui.BeginDisabled(status.running);
    bool previewChanged = false;
    for (size_t i = 0; i < terrainLayers.size(); ++i)
    {
        auto& layer = terrainLayers[i];
        const std::string id = "PaintLayer" + std::to_string(i);
        ui.PushId(id.c_str());
        ui.Label(("Layer " + std::to_string(i + 1) + ": " + LayerName(layer.material) +
            (int(i) == defaultPaintLayer ? " (default)" : "")).c_str());
        std::string material = layer.material;
        if (DrawAssetPathPicker(ui, this, ("paintLayerMaterial" + std::to_string(i)).c_str(), "Material",
                "material", material) && material != layer.material && !material.empty())
        {
            layer.material = material;
            ReloadPaintLayers();
            changed = true;
        }
        ui.Tooltip("The layer's material (drop one from the assets). Its weights stay where they are.");
        if (ui.ColorEdit3("Preview colour", &layer.preview.x))
        {
            previewChanged = true;
            changed = true;
        }
        ui.Tooltip("The layer's colour in the editor and far away before its textures load.");
        std::string error;
        ui.BeginDisabled(i == 0);
        if (ui.Button("Up")) MovePaintLayer(i, i - 1, &error);
        ui.EndDisabled();
        ui.SameLine();
        ui.BeginDisabled(i + 1 >= terrainLayers.size());
        if (ui.Button("Down")) MovePaintLayer(i, i + 1, &error);
        ui.EndDisabled();
        ui.SameLine();
        ui.BeginDisabled(terrainLayers.size() <= 1);
        if (ui.Button("Remove")) RemovePaintLayer(i, &error);
        ui.EndDisabled();
        ui.Tooltip("Removing a layer gives its ground to the layers mixed with it there, or to the "
            "default layer where it was alone.");
        ui.PopId();
        if (m_paintLayerJob) break;   // the list changes when the job is installed
    }
    // A preview colour rebuilds the cells once the drag ends.
    if (previewChanged) m_paintLayerReloadPending = true;
    else if (m_paintLayerReloadPending) ReloadPaintLayers();
    const std::string limit = PaintLayerLimitReason(terrainLayers.size() + 1);
    ui.BeginDisabled(!limit.empty() || terrainLayers.empty());
    if (ui.Button("Add layer") && limit.empty() && !terrainLayers.empty())
    {
        // Starts as the last layer's material; pick its own above.
        std::string error;
        AddPaintLayer(terrainLayers.back(), &error);
    }
    ui.EndDisabled();
    ui.Tooltip(limit.empty() ? "Appends a layer (no weight anywhere yet) with the last layer's material; "
        "pick its own material, then paint it." : limit.c_str());
    if (!limit.empty() && !terrainLayers.empty()) ui.DisabledLabel(limit.c_str());
    if (!terrainLayers.empty())
    {
        std::vector<std::string> names;
        for (size_t i = 0; i < terrainLayers.size(); ++i)
            names.push_back(std::to_string(i + 1) + ": " + LayerName(terrainLayers[i].material));
        std::vector<const char*> items;
        for (const auto& name : names) items.push_back(name.c_str());
        int selected = std::clamp(defaultPaintLayer, 0, int(items.size()) - 1);
        if (ui.Combo("Default paint layer", &selected, items.data(), int(items.size())) &&
            selected != defaultPaintLayer)
        {
            defaultPaintLayer = selected;
            ReloadPaintLayers();
            changed = true;
        }
        ui.Tooltip("What cells the paint archive lacks are painted with.");
    }
    ui.EndDisabled();
    if (const auto now = GetPaintLayerJobStatus(); now.running)
    {
        const std::string progress = now.description + ": " +
            (now.cellsTotal ? std::to_string(now.cellsDone) + " / " + std::to_string(now.cellsTotal) +
                " archive cells" : std::string("starting"));
        ui.Label(progress.c_str());
        if (ui.Button("Cancel layer change")) CancelPaintLayerJob();
        ui.Tooltip("Stops the change; the paint archive and the cells' edits stay as they were.");
    }
    if (!m_paintLayerMessage.empty())
        ui.ColoredLabel(m_paintLayerMessage.c_str(), {1.f, .8f, .4f, 1.f});
    return changed;
}
}
