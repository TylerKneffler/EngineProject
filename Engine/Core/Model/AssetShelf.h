#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine::Model
{
struct ShelfFile { std::string path; std::filesystem::file_time_type time; };
// The files with this ending in a folder of the project's and the engine's assets.
// A project's file takes the place of the engine's of the same name.
std::vector<ShelfFile> ShelfFiles(const std::string& folder, const std::string& extension);
// The assets folder of the open project, to tell when another one is open.
std::string ShelfRoot();
void ShelfWarning(const std::string& text);

// Small assets of one kind that are found by lying in a folder, as control sets and
// rig types. Item has a name and a path. The folders are looked at once a second.
template<class Item> class AssetShelf
{
public:
    using Pointer = std::shared_ptr<const Item>;
    using Loader = std::function<Pointer(const std::string& path, std::string& error)>;
    AssetShelf(std::string folder, std::string extension, Loader load) : m_folder(std::move(folder)), m_extension(std::move(extension)), m_load(std::move(load)) {}

    const std::vector<Pointer>& All()
    {
        const auto now = std::chrono::steady_clock::now();
        const std::string root = ShelfRoot();
        if (m_version && m_root == root && now - m_checked < std::chrono::seconds(1)) return m_items;
        m_checked = now;
        m_root = root;
        std::unordered_map<std::string, Loaded> files;
        bool changed = !m_version;
        for (const auto& file : ShelfFiles(m_folder, m_extension))
        {
            if (const auto known = m_files.find(file.path); known != m_files.end() && known->second.time == file.time) { files[file.path] = known->second; continue; }
            std::string error;
            files[file.path] = { file.time, m_load(file.path, error) };
            if (!error.empty()) ShelfWarning(error);
            changed = true;
        }
        changed = changed || files.size() != m_files.size();
        m_files = std::move(files);
        if (!changed) return m_items;
        m_items.clear();
        for (const auto& [path, file] : m_files) if (file.item) m_items.push_back(file.item);
        std::sort(m_items.begin(), m_items.end(), [](const auto& a, const auto& b) { return a->name != b->name ? a->name < b->name : a->path < b->path; });
        ++m_version;
        return m_items;
    }
    // Look at the folders again at the next question.
    void Refresh() { m_checked = {}; }
    // Goes up when something in the folders has changed.
    uint64_t Version() { All(); return m_version; }

private:
    struct Loaded { std::filesystem::file_time_type time; Pointer item; };
    std::string m_folder, m_extension, m_root;
    Loader m_load;
    std::unordered_map<std::string, Loaded> m_files;
    std::vector<Pointer> m_items;
    std::chrono::steady_clock::time_point m_checked {};
    uint64_t m_version = 0;
};
}
