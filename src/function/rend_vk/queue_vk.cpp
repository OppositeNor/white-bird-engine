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
#include "function/rend_vk/queue_vk.hh"
#include "core/profiling/profiler.hh"
#include "function/rend_vk/command_buffer_vk.hh"
#include "function/rend_vk/ro_fense_vk.hh"
#include <cstdint>
#include <format>
#include <stdexcept>
#include <vulkan/vk_enum_string_helper.h>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

QueueVK::QueueVK(VkQueue p_queue) : queue(p_queue) {
    if (queue == VK_NULL_HANDLE) {
        throw std::invalid_argument("QueueVK requires a physical queue.");
    }
}

void QueueVK::submit(CommandBufferVK& p_command_buffer, const ROFenseVK* p_fence) const {
    WBE_START_PROFILE(PROFILE_CATEGORY_RENDER, "QueueVK::submit");
    if (p_command_buffer.command == VK_NULL_HANDLE || p_command_buffer.state != CommandBufferVK::State::EXECUTABLE) {
        throw std::logic_error("Submission requires a finished command buffer.");
    }
    VkCommandBufferSubmitInfo command{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = p_command_buffer.command,
    };
    VkSubmitInfo2 submission{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .waitSemaphoreInfoCount = static_cast<uint32_t>(p_command_buffer.waits.size()),
        .pWaitSemaphoreInfos = p_command_buffer.waits.data(),
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &command,
        .signalSemaphoreInfoCount = static_cast<uint32_t>(p_command_buffer.signals.size()),
        .pSignalSemaphoreInfos = p_command_buffer.signals.data(),
    };
    const VkFence fence = p_fence == nullptr ? VK_NULL_HANDLE : p_fence->get_fence();
    const auto result = vkQueueSubmit2(queue, 1, &submission, fence);
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::format("QueueVK: vkQueueSubmit2 failed: {}", string_VkResult(result)));
    }
    p_command_buffer.state = CommandBufferVK::State::SUBMITTED;
}

} // namespace WhiteBirdEngine
