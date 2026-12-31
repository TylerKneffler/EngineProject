#pragma once
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanCommon.h"

// Compiles pipelines beside the game: a scene's renderer asks for every variant it may need, at a
// second or more each on a phone, and draws with a few of them. Which one is needed at once is
// compiled by the thread that needs it (VulkanPipelineState::GetPipeline).
namespace Engine::Renderers
{
class VulkanPipelineState;

// On Windows a pipeline is compiled when it is built, as ever: the drivers there remember it from
// start to start, and an error shows at once. ENGINE_VULKAN_DEFER_PIPELINES=1 or 0 decides otherwise.
bool VulkanDefersPipelines();
void VulkanCompileLater(const VulkanPipelineState* state);
// Before the state goes: takes it out of the queue, or waits while it is being compiled.
void VulkanForgetCompile(const VulkanPipelineState* state);
// Before the renderer and its render passes go: nothing more is compiled for the device.
void VulkanStopCompiling(VkDevice device);

// What the driver keeps of compiled pipelines, for the next start. On Windows the drivers have
// files of their own; elsewhere it is saved in the user's folder once the queue is empty.
void VulkanOpenPipelineCache(VkPhysicalDevice physicalDevice, VkDevice device);
void VulkanClosePipelineCache(VkDevice device);
VkPipelineCache VulkanPipelineCacheOf(VkDevice device);
}
#endif
