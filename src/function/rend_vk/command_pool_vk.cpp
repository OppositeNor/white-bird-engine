/* Copyright 2025 OppositeNor

   Licensed under the Apache License, Version 2.0 (the "License");
   you may not use this file except in compliance with the License.
   You may obtain a copy of the License at

       http://www.apache.org/licenses/LICENSE-2.0

   Unless required by applicable law or agreed to in writing, software
   distributed under the License is distributed on an "AS IS" BASIS,
   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
   See the License for the specific language governing permissions and
   limitations under the License.
*/
#include "function/rend_vk/command_pool_vk.hh"
#include "core/memory/reference_strong.hh"
#include "function/rend_vk/rend_context_vk.hh"
#include <cstdint>
#include <format>
#include <stdexcept>
#include <utility>
#include <vulkan/vk_enum_string_helper.h>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

Ref<CommandPoolVK> CommandPoolVK::create(const RendContextVK& p_context, uint32_t p_queue_family) {
    return make_ref<CommandPoolVK>(p_context.alloc, CommandPoolVK(p_context, p_queue_family));
}

CommandPoolVK::CommandPoolVK(const RendContextVK& p_context, uint32_t p_queue_family)
    : device(p_context.logic_device), callbacks(p_context.allocation_callbacks) {
    if (device == VK_NULL_HANDLE) {
        throw std::invalid_argument("CommandPoolVK requires a device.");
    }
    VkCommandPoolCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = p_queue_family,
    };
    const auto result = vkCreateCommandPool(device, &info, callbacks, &pool);
    if (result != VK_SUCCESS) {
        throw std::runtime_error(
            std::format("Failed to create command pool for family {}: {}.", p_queue_family, string_VkResult(result)));
    }
}

CommandPoolVK::CommandPoolVK(CommandPoolVK&& p_other) noexcept
    : device(p_other.device), callbacks(p_other.callbacks), pool(std::exchange(p_other.pool, VK_NULL_HANDLE)) {
}

CommandPoolVK::~CommandPoolVK() {
    if (pool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(device, pool, callbacks);
    }
}

VkCommandBuffer CommandPoolVK::allocate_primary() const {
    VkCommandBufferAllocateInfo info{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    VkCommandBuffer command = VK_NULL_HANDLE;
    const auto result = vkAllocateCommandBuffers(device, &info, &command);
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::format("Failed to allocate command buffer: {}.", string_VkResult(result)));
    }
    return command;
}

void CommandPoolVK::free_command_buffer(VkCommandBuffer p_command) const {
    vkFreeCommandBuffers(device, pool, 1, &p_command);
}

} // namespace WhiteBirdEngine
