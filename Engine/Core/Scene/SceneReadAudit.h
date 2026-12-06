#pragma once
#include <atomic>

namespace Engine::Scene
{
// Recording read audit (todo.md "Performance: the frame as a pipeline", stage 1).
// For recording to run beside the next frame's update and preparation it must
// read only its packet. This lists
// what it reads from the live scene today: while a frame is being recorded
// (Begin/End around the game's recording), every component lookup, component
// list, transform read and owner-thread check is counted with its call stack.
// Direct field reads through pointers the renderer keeps (item.mesh->...) are
// not seen here: tools/recording_reads.py scans the source for those.
//
// ENGINE_RECORDING_READ_AUDIT=<file>: on, written to the file at exit (tab
// separated: reads per frame, kind, type, caller, caller's caller). Off, the
// cost is one relaxed atomic load at each hook.
struct SceneReadAudit
{
    inline static std::atomic<bool> s_active{false};
    static void Note(const char* kind, const char* type)
    {
        if (s_active.load(std::memory_order_relaxed)) Record(kind, type);
    }
    // The recording window of one frame (any thread's reads inside count).
    static void Begin();
    static void End();
    static void Record(const char* kind, const char* type);
};
}
