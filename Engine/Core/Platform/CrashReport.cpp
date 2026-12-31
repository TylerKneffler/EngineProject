#include "Core/Platform/CrashReport.h"

#ifdef _WIN32
#include "Core/Platform/WinApi.h"
#include "Core/Startup/LaunchActivation.h"

#include <DbgHelp.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>

#pragma comment(lib, "Dbghelp.lib")

namespace Engine::Core
{
namespace
{
std::string g_title;

// The text of a C++ exception derived from std::exception, else "". The
// compiler describes a thrown object by a list of the types it can be caught
// as, all addresses relative to the module that threw it.
std::string ExceptionText(const EXCEPTION_RECORD* record)
{
    constexpr DWORD CppException = 0xE06D7363;
    if (!record || record->ExceptionCode != CppException || record->NumberParameters < 4) return {};
    struct ThrowInfo { uint32_t attributes; int32_t unwind, forward, types; };
    struct TypeArray { int32_t count, types[1]; };
    struct CatchableType { uint32_t properties; int32_t type, thisOffset; };
    struct TypeDescriptor { const void* table; void* spare; char name[1]; };
    const auto object = record->ExceptionInformation[1];
    const auto base = record->ExceptionInformation[3];
    const auto* info = reinterpret_cast<const ThrowInfo*>(record->ExceptionInformation[2]);
    if (!object || !base || !info || !info->types) return {};
    const auto* types = reinterpret_cast<const TypeArray*>(base + info->types);
    for (int32_t i = 0; i < types->count; ++i)
    {
        const auto* type = reinterpret_cast<const CatchableType*>(base + types->types[i]);
        if (std::strcmp(reinterpret_cast<const TypeDescriptor*>(base + type->type)->name, ".?AVexception@std@@") == 0)
            return reinterpret_cast<const std::exception*>(object + type->thisOffset)->what();
    }
    return {};
}

// Returns the dump's path when the exception has a text for the player.
std::wstring WriteReport(EXCEPTION_POINTERS* exception)
{
    wchar_t folder[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", folder, MAX_PATH)) return {};
    std::wstring path = std::wstring(folder) + L"\\Engine\\crashes";
    CreateDirectoryW((std::wstring(folder) + L"\\Engine").c_str(), nullptr);
    CreateDirectoryW(path.c_str(), nullptr);
    SYSTEMTIME now{}; GetLocalTime(&now);
    wchar_t name[96];
    swprintf_s(name, L"\\crash-%04u%02u%02u-%02u%02u%02u-%lu.dmp", now.wYear, now.wMonth, now.wDay,
        now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId());
    path += name;
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE)
    {
        MINIDUMP_EXCEPTION_INFORMATION info{ GetCurrentThreadId(), exception, FALSE };
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
            MINIDUMP_TYPE(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory),
            &info, nullptr, nullptr);
        CloseHandle(file);
    }
    const auto* record = exception ? exception->ExceptionRecord : nullptr;
    HMODULE module = nullptr;
    if (record) GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        static_cast<LPCWSTR>(record->ExceptionAddress), &module);
    const std::string what = ExceptionText(record);
    if (!what.empty()) std::fprintf(stderr, "[crash] %s\n", what.c_str());
    std::fprintf(stderr, "[crash] exception 0x%08lx at module offset 0x%llx; dump: %ls\n",
        record ? record->ExceptionCode : 0ul,
        record && module ? static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(record->ExceptionAddress) -
            reinterpret_cast<uintptr_t>(module)) : 0ull, path.c_str());
    // The faulting thread's stack as module+offset (unwound from the
    // exception context), so a crash inside a driver names its caller.
    if (exception && exception->ContextRecord)
    {
        CONTEXT context = *exception->ContextRecord;
        for (int frame = 0; frame < 32 && context.Rip; ++frame)
        {
            HMODULE frameModule = nullptr;
            wchar_t moduleName[MAX_PATH] = L"?";
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCWSTR>(context.Rip), &frameModule))
                GetModuleFileNameW(frameModule, moduleName, MAX_PATH);
            const wchar_t* shortName = wcsrchr(moduleName, L'\\');
            std::fprintf(stderr, "[crash]   #%02d %ls+0x%llx\n", frame, shortName ? shortName + 1 : moduleName,
                static_cast<unsigned long long>(context.Rip - reinterpret_cast<uintptr_t>(frameModule)));
            DWORD64 imageBase = 0;
            const auto* function = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);
            if (!function)
            {
                // Leaf function: the return address is on top of the stack.
                context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
                context.Rsp += 8;
                continue;
            }
            void* handlerData = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, const_cast<PRUNTIME_FUNCTION>(function),
                &context, &handlerData, &establisher, nullptr);
        }
    }
    std::fflush(stderr);
    return what.empty() ? L"" : path;
}

LONG WINAPI OnCrash(EXCEPTION_POINTERS* exception)
{
    const std::wstring dump = WriteReport(exception);
    if (!dump.empty() && !g_title.empty() && !IsBackgroundLaunch() && !IsHiddenLaunch())
        MessageBoxA(nullptr, (g_title + " has to close:\n\n" + ExceptionText(exception->ExceptionRecord) +
            "\n\nA report is in %LOCALAPPDATA%\\Engine\\crashes.").c_str(), g_title.c_str(), MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    return EXCEPTION_CONTINUE_SEARCH;
}
}

void InstallCrashReport(const std::string& title)
{
    g_title = title;
    SetUnhandledExceptionFilter(OnCrash);
}

void ReportCaughtAccessViolations()
{
    AddVectoredExceptionHandler(1, [](EXCEPTION_POINTERS* exception) -> LONG
    {
        static std::atomic<int> written{0};
        if (exception && exception->ExceptionRecord &&
            exception->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && written++ < 3) WriteReport(exception);
        return EXCEPTION_CONTINUE_SEARCH;
    });
}
}
#else
#include <cstdio>
#include <exception>

// Other systems write a core dump themselves; here only the text.
namespace Engine::Core
{
void InstallCrashReport(const std::string&)
{
    std::set_terminate([] {
        try { if (const auto current = std::current_exception()) std::rethrow_exception(current); }
        catch (const std::exception& error) { std::fprintf(stderr, "[crash] %s\n", error.what()); }
        catch (...) { std::fprintf(stderr, "[crash] unknown exception\n"); }
        std::fflush(stderr);
        std::abort();
    });
}
void ReportCaughtAccessViolations() {}
}
#endif
