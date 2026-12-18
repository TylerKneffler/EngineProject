#pragma once

#include <functional>
#include <string>

// Messages from engine code for the user: the editor shows them in its Console (warnings and
// errors reach `engine problems`), the game prints them. Safe from any thread; the editor
// collects them on its own thread each frame (DrainEngineLog).
namespace Engine::Core
{
enum class EngineLogLevel { Info, Warning, Error };

void EngineLog(EngineLogLevel level, const std::string& message);
// Only the first message with this key is logged, for faults that would repeat every frame
// (a missing file). ForgetEngineLogOnce lets the key log again (the file was changed).
void EngineLogOnce(EngineLogLevel level, const std::string& key, const std::string& message);
void ForgetEngineLogOnce(const std::string& key);

// Hands the messages logged since the last call to the sink, in order, on the caller's thread.
// Until something drains them, they are kept (at most a few thousand).
void DrainEngineLog(const std::function<void(EngineLogLevel, const std::string&)>& sink);
}
