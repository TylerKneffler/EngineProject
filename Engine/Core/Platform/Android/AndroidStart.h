#pragma once
#ifdef __ANDROID__

namespace Engine::Core
{
// What an Android app has to do before the game starts as on any other system:
//   the program's output goes to the system's log (`adb logcat -s Game`),
//   the game's files come out of the app package into its own folder, once a version, and
//   that becomes the current folder; saved games and temporary files get their places.
// Arguments of the form NAME=value become environment variables; only a test build passes
// any (Game/Android/GameActivity.java). Throws std::runtime_error when the files are not to be had.
void PrepareAndroidStart(int count, char** arguments);
}
#endif
