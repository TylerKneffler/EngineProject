#pragma once

// The Windows API, for the few files that call it. Shared code does not: pch.h
// leaves it out, so that a Windows name in code for every system is an error
// here already and not only on Linux.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
// A macro that would rename every method of that name (AssetBake, DirectX's
// info queue). A message loop calls GetMessageW.
#undef GetMessage
#endif
