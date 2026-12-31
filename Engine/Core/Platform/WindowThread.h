#pragma once
#include <functional>

namespace Engine::Core
{
// The thread that owns the game's window and, in a browser, the GPU's objects. Elsewhere the
// program's first thread, and any thread may use what the libraries let it.
//
// A browser's page thread must never wait: it makes the threads, answers the mouse and lays
// out the page. So the game takes two threads of its own there. This one runs its frames
// between the messages the page sends it; the other loads the game and then waits for the
// end (Game/Main.cpp).

// Runs the work there and returns when it is done, also with its exception. Outside a
// browser, and on that thread itself, this is a plain call.
void RunOnWindowThread(const std::function<void()>& work);
// The same without waiting for it: for giving back what belongs to that thread.
void RunLaterOnWindowThread(std::function<void()> work);
// For work that waits for other threads, such as a frame. They may need the window's thread
// in turn, and a browser runs none of their RunOnWindowThread inside another one.
void RunLongOnWindowThread(const std::function<void()>& work);
// What only the page itself can do, such as opening the sound output. Must not wait.
// Outside a browser a plain call.
void RunOnPageThread(const std::function<void()>& work);

#ifdef __EMSCRIPTEN__
// Makes the window's thread, which gets the page's canvas, and the game's beside it.
void StartBesidePage(void (*game)());
// The game has ended: tells the page, and never returns (a page is closed by its reader).
[[noreturn]] void LeavePage(int exitCode);
#endif
}
