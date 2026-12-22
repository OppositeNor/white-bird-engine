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
#include "function/rend_vk/command_buffer_vk.hh"
#include "core/alloc/i_alloc.hh"
#include "core/memory/reference_strong.hh"
#include "function/rend_vk/barrier_vk.hh"
#include "function/rend_vk/command_pool_vk.hh"
#include "function/rend_vk/semaphore_vk.hh"
#include "function/render/rend_defs.hh"
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

CommandBufferVK::CommandBufferVK(RendAlloc* p_alloc, Ref<CommandPoolVK> p_pool)
    : pool(std::move(p_pool)), waits(p_alloc), signals(p_alloc) {
    if (pool == MEM_NULL) {
        throw std::invalid_argument("CommandBufferVK requires a command pool.");
    }
    command = pool->allocate_primary();
}

CommandBufferVK::CommandBufferVK(CommandBufferVK&& p_other) noexcept
    : pool(std::move(p_other.pool)), command(std::exchange(p_other.command, VK_NULL_HANDLE)), state(p_other.state),
      waits(std::move(p_other.waits)), signals(std::move(p_other.signals)) {
}

CommandBufferVK::~CommandBufferVK() {
    if (command != VK_NULL_HANDLE) {
        pool->free_command_buffer(command);
    }
}

void CommandBufferVK::require_recording() const {
    if (command == VK_NULL_HANDLE || state != State::RECORDING) {
        throw std::logic_error("Command buffer is not recording.");
    }
}

void CommandBufferVK::begin_record() {
    if (command == VK_NULL_HANDLE) {
        throw std::logic_error("Command buffer has been moved.");
    }
    if (state == State::RECORDING) {
        throw std::logic_error("Command buffer is already recording.");
    }
    if (state != State::INITIAL && vkResetCommandBuffer(command, 0) != VK_SUCCESS) {
        throw std::runtime_error("Failed to reset command buffer.");
    }
    state = State::INITIAL;
    waits.clear();
    signals.clear();
    VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if (vkBeginCommandBuffer(command, &begin) != VK_SUCCESS) {
        throw std::runtime_error("Failed to begin command buffer.");
    }
    state = State::RECORDING;
}

void CommandBufferVK::wait_semaphore(const VkSemaphoreSubmitInfo& p_wait) {
    require_recording();
    waits.push_back(p_wait);
}

void CommandBufferVK::signal_semaphore(const VkSemaphoreSubmitInfo& p_signal) {
    require_recording();
    signals.push_back(p_signal);
}

void CommandBufferVK::wait_semaphore(const SemaphoreVK& p_semaphore, VkPipelineStageFlags2 p_stage, uint64_t p_value) {
    wait_semaphore(p_semaphore.get_submit_info(p_stage, p_value));
}

void CommandBufferVK::signal_semaphore(const SemaphoreVK& p_semaphore, VkPipelineStageFlags2 p_stage, uint64_t p_value) {
    signal_semaphore(p_semaphore.get_submit_info(p_stage, p_value));
}

void CommandBufferVK::add_barrier(const BarrierVK& p_barrier) {
    require_recording();
    const bool has_memory = p_barrier.memory.srcStageMask != 0 || p_barrier.memory.dstStageMask != 0;
    VkDependencyInfo dependency{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .memoryBarrierCount = has_memory ? 1U : 0U,
        .pMemoryBarriers = has_memory ? &p_barrier.memory : nullptr,
        .bufferMemoryBarrierCount = static_cast<uint32_t>(p_barrier.buffers.size()),
        .pBufferMemoryBarriers = p_barrier.buffers.data(),
        .imageMemoryBarrierCount = static_cast<uint32_t>(p_barrier.images.size()),
        .pImageMemoryBarriers = p_barrier.images.data(),
    };
    vkCmdPipelineBarrier2(command, &dependency);
}

void CommandBufferVK::end_record() {
    require_recording();
    if (vkEndCommandBuffer(command) != VK_SUCCESS) {
        throw std::runtime_error("Failed to end command buffer.");
    }
    state = State::EXECUTABLE;
}

} // namespace WhiteBirdEngine
