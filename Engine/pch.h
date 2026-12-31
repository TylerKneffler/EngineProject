#pragma once

// The precompiled header of every target: the standard library and math, for
// every system. Windows is in Core/Platform/WinApi.h, DirectX in
// Core/Renderers/D3D.h, Vulkan in Core/Renderers/Vulkan/VulkanCommon.h.
// Some editor language services inspect C sources with workspace-wide settings,
// so keep the C++ declarations out of a C translation unit even if the header
// is injected accidentally.
#ifdef __cplusplus

// C++ Standard Library
#include <stdexcept>
#include <string>
#include <functional>
#include <cassert>
#include <cstdint>
#include <array>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <iterator>
#include <map>
#include <numeric>
#include <set>
#include <utility>
#include <vector>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <iostream>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>
#include <thread>
#include <variant>

// Math, in nearly every file. Only headers that rarely change belong here: an
// edit to one rebuilds everything.
#include <glm/glm.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#endif // __cplusplus
