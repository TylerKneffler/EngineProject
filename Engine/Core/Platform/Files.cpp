#include "Core/Platform/Files.h"

#ifdef _WIN32
#include "Core/Platform/WinApi.h"
#endif

namespace Engine::Core
{
bool PutFileInPlace(const std::filesystem::path& source, const std::filesystem::path& target)
{
    std::error_code error;
#ifdef _WIN32
    // ReplaceFile keeps the target's attributes and rights.
    if (std::filesystem::exists(target, error) &&
        ReplaceFileW(target.c_str(), source.c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr)) return true;
    return MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
#else
    std::filesystem::rename(source, target, error);
    return !error;
#endif
}
}
