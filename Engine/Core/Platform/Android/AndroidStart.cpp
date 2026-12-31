#ifdef __ANDROID__
#include "Core/Platform/Android/AndroidStart.h"

#include "Core/Platform/Process.h"
#include "Core/Serialization/Json.h"

#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_system.h>
#include <android/log.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace Engine::Core
{
namespace
{
namespace fs = std::filesystem;

// An app's output goes nowhere by itself.
void SendOutputToSystemLog()
{
    for (const auto& [stream, priority] : { std::pair{ stdout, ANDROID_LOG_INFO }, std::pair{ stderr, ANDROID_LOG_WARN } })
    {
        int ends[2];
        if (pipe(ends) != 0) return;
        std::setvbuf(stream, nullptr, _IOLBF, 0);
        dup2(ends[1], fileno(stream));
        close(ends[1]);
        std::thread([from = ends[0], priority = priority]
        {
            std::string line;
            char buffer[1024];
            for (ssize_t count; (count = read(from, buffer, sizeof(buffer))) > 0;)
                for (ssize_t index = 0; index < count; ++index)
                    if (buffer[index] != '\n') line += buffer[index];
                    else { __android_log_write(priority, "Game", line.c_str()); line.clear(); }
        }).detach();
    }
}

using Stream = std::unique_ptr<SDL_IOStream, decltype(&SDL_CloseIO)>;
Stream OpenPackaged(const char* name)
{
    Stream stream(SDL_IOFromFile(name, "rb"), &SDL_CloseIO);
    if (!stream) throw std::runtime_error(std::string("The app package lacks ") + name + ": " + SDL_GetError());
    return stream;
}

void ReadAll(SDL_IOStream* stream, char* into, size_t size)
{
    while (size)
    {
        const size_t count = SDL_ReadIO(stream, into, size);
        if (!count) throw std::runtime_error(std::string("The app package's files cannot be read: ") + SDL_GetError());
        into += count;
        size -= count;
    }
}

// The package holds all files in one, Game.data, and their places in Game.files.json
// (tools/pack_files.py). The mark comes last: an interrupted start begins again.
void UnpackGameFiles(const fs::path& folder)
{
    const Stream list = OpenPackaged("Game.files.json");
    std::string text(static_cast<size_t>(std::max<Sint64>(SDL_GetIOSize(list.get()), 0)), '\0');
    ReadAll(list.get(), text.data(), text.size());
    const auto index = Serialization::JsonParse(text);
    const std::string version = index["version"].AsString();

    const fs::path mark = folder / ".version";
    std::string unpacked;
    std::getline(std::ifstream(mark), unpacked);
    if (!version.empty() && unpacked == version) return;

    std::error_code ignored;
    fs::remove_all(folder, ignored);
    fs::create_directories(folder);
    const Stream data = OpenPackaged("Game.data");
    const auto& files = index["files"];     // in the order of the data
    std::vector<char> content;
    for (size_t file = 0; file < files.ArraySize(); ++file)
    {
        const auto& entry = files.ArrayAt(file);
        const fs::path path = folder / fs::path(entry.ArrayAt(0).AsString()).relative_path();
        content.resize(static_cast<size_t>(entry.ArrayAt(2).AsInt()));
        ReadAll(data.get(), content.data(), content.size());
        fs::create_directories(path.parent_path());
        std::ofstream output(path, std::ios::binary);
        output.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!output.flush()) throw std::runtime_error("The game's files cannot be written. Is the phone's storage full?");
    }
    std::ofstream(mark) << version << '\n';
    std::printf("[Android] Unpacked %zu files, version %s\n", files.ArraySize(), version.c_str());
}
}

void PrepareAndroidStart(int count, char** arguments)
{
    SendOutputToSystemLog();
    std::vector<char*> kept;
    for (int index = 0; index < count; ++index)
    {
        const std::string argument = arguments[index];
        const size_t sign = argument.find('=');
        const bool variable = index && sign != std::string::npos && sign && std::all_of(argument.begin(), argument.begin() + sign,
            [](unsigned char letter) { return std::isupper(letter) || std::isdigit(letter) || letter == '_'; });
        if (variable) SetEnvironment(argument.substr(0, sign).c_str(), argument.substr(sign + 1));
        else kept.push_back(arguments[index]);
    }
    SetProgramArguments(static_cast<int>(kept.size()), kept.data());

    const char* own = SDL_GetAndroidInternalStoragePath();
    if (!own) throw std::runtime_error(std::string("The app has no folder of its own: ") + SDL_GetError());
    // Android backs up what is under files/ (AndroidManifest.xml leaves the game's own files out).
    if (!std::getenv("XDG_DATA_HOME")) SetEnvironment("XDG_DATA_HOME", (fs::path(own) / "saves").string());
    if (const char* cache = SDL_GetAndroidCachePath()) SetEnvironment("TMPDIR", cache);
    const fs::path folder = fs::path(own) / "game";
    UnpackGameFiles(folder);
    fs::current_path(folder);
}
}
#endif
