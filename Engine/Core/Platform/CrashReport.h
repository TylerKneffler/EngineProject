#pragma once
#include <string>

namespace Engine::Core
{
// From here on an exception nobody catches, or a crash, leaves a report:
// a dump for a debugger in <user's local data>/Engine/crashes, and what
// happened with the stack on the error output. An exception's own text is
// also shown to the player, in a message with this title; not in a
// background or hidden launch, nor with an empty title.
void InstallCrashReport(const std::string& title);

// Writes the same report for the first few access violations that somebody
// catches later (debugging: a dangling object inside typeid).
void ReportCaughtAccessViolations();
}
