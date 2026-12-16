#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"

#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <thread>

// Undo for the cells' sculpted and painted vertices: a scene snapshot only names
// the edited cells, so what their .terrainedit files held is kept here.
namespace Engine::Components
{
namespace
{
namespace fs = std::filesystem;

// A file's content by its signature and the paint layout it was written in: a
// layer change rewrites the files without a new signature.
using EditKey = std::pair<uint64_t, uint64_t>;

// Per process: undo recreates the manager from the snapshot. Past the limit the
// oldest contents go, and an undo that far leaves the file as it is.
struct EditHistory
{
    static constexpr size_t MaximumBytes = size_t(256) << 20;
    std::mutex mutex;
    std::map<std::string, std::map<EditKey, std::string>> files;
    std::deque<std::pair<std::string, EditKey>> order;
    size_t bytes = 0;

    void Add(const std::string& path, const EditKey& key, std::string content)
    {
        const size_t size = content.size();
        if (!files[path].emplace(key, std::move(content)).second) return;
        order.emplace_back(path, key);
        bytes += size;
        while (bytes > MaximumBytes && order.size() > 1)
        {
            Remove(order.front().first, order.front().second);
            order.pop_front();
        }
    }
    void Remove(const std::string& path, const EditKey& key)
    {
        const auto file = files.find(path);
        if (file == files.end()) return;
        const auto found = file->second.find(key);
        if (found == file->second.end()) return;
        bytes -= found->second.size();
        file->second.erase(found);
        if (file->second.empty()) files.erase(file);
    }
};
EditHistory& History()
{
    static EditHistory history;
    return history;
}

bool ReadContent(const std::string& path, std::string& content)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    content.assign(std::istreambuf_iterator<char>(file), {});
    return !file.bad();
}

// Beside the file, then renamed over it (again while a reader holds it).
bool WriteContent(const std::string& path, const std::string& content)
{
    const std::string temporary = path + ".tmp";
    std::error_code error;
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!file.flush()) return false;
    }
    for (int attempt = 0; attempt < 100; ++attempt)
    {
        error.clear();
        fs::rename(temporary, path, error);
        if (!error) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    fs::remove(temporary, error);
    return false;
}

uint64_t Hash(const std::string& content)
{
    uint64_t hash = 1469598103934665603ull;
    for (const char byte : content) hash = (hash ^ static_cast<uint8_t>(byte)) * 1099511628211ull;
    return hash;
}
}

// Before a file is written or removed: the content the scene knows it by.
void TerrainManager::RememberEditFile(Cell cell) const
{
    const std::string path = GetEditFilePath(cell);
    const auto known = m_editSignatures.find(cell);
    const EditKey key(known == m_editSignatures.end() ? 0 : known->second, m_paintLayoutRevision);
    auto& history = History();
    std::lock_guard lock(history.mutex);
    if (const auto file = history.files.find(path); file != history.files.end() && file->second.count(key)) return;
    std::string content;
    if (ReadContent(path, content)) history.Add(path, key, std::move(content));
}

// After a file is written.
void TerrainManager::RecordEditFile(Cell cell) const
{
    const std::string path = GetEditFilePath(cell);
    std::string content;
    if (!ReadContent(path, content)) return;
    const uint64_t signature = Hash(content);
    m_editSignatures[cell] = signature;
    auto& history = History();
    std::lock_guard lock(history.mutex);
    history.Add(path, { signature, m_paintLayoutRevision }, std::move(content));
}

// The files as the scene just loaded knows them. One not written since this
// session began, or known from another session, stays as it is.
void TerrainManager::RestoreEditFiles() const
{
    auto& history = History();
    std::lock_guard lock(history.mutex);
    for (const Cell cell : m_editedProcedural)
    {
        const std::string path = GetEditFilePath(cell);
        const auto file = history.files.find(path);
        if (file == history.files.end()) continue;
        const auto known = m_editSignatures.find(cell);
        const auto found = file->second.find({ known == m_editSignatures.end() ? 0 : known->second, m_paintLayoutRevision });
        std::string content;
        if (found == file->second.end() || (ReadContent(path, content) && content == found->second)) continue;
        if (!WriteContent(path, found->second))
            std::fprintf(stderr, "[TerrainManager] could not restore %s\n", path.c_str());
    }
}

// The files were replaced from outside (the terrain generator re-seats them).
void TerrainManager::ForgetEditFiles() const
{
    auto& history = History();
    std::lock_guard lock(history.mutex);
    for (const Cell cell : m_editedProcedural)
        if (const auto file = history.files.find(GetEditFilePath(cell)); file != history.files.end())
        {
            for (const auto& [key, content] : file->second) history.bytes -= content.size();
            history.files.erase(file);
        }
}
}
