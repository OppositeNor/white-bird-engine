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
#ifndef WBE_FILE_COMMAND_BUFFER_VK_HH
#define WBE_FILE_COMMAND_BUFFER_VK_HH

#include "core/alloc/stl_alloc.hh"
#include "core/memory/reference_strong.hh"
#include "function/rend_vk/barrier_vk.hh"
#include "function/rend_vk/command_pool_vk.hh"
#include "function/render/rend_defs.hh"
#include <cstdint>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

class SemaphoreVK;

/**
 * @class CommandBufferVK
 * @brief Owns one primary command buffer and the semaphore operations for its next submission.
 * Record and submit on the rendering thread. Wait for GPU completion before reuse or destruction.
 * Move construction transfers the recording and its pool reference. Copying and assignment are disabled.
 */
class CommandBufferVK {
public:
    CommandBufferVK() = delete;

    /**
     * @brief Allocate a primary buffer and retain its pool.
     * @param p_alloc Allocator for submission data. It must outlive the buffer.
     * @param p_pool Pool for the queue family that will execute the commands.
     * @throws std::invalid_argument if the pool is null.
     * @throws std::runtime_error if Vulkan cannot allocate the buffer.
     */
    CommandBufferVK(RendAlloc* p_alloc, Ref<CommandPoolVK> p_pool);

    /**
     * @brief Free the native buffer before releasing the pool. All submissions must have completed.
     */
    ~CommandBufferVK();
    CommandBufferVK(const CommandBufferVK&) = delete;

    /**
     * @brief Transfer the native buffer, recording state and pending semaphore operations.
     * @param p_other Source left without a native buffer.
     */
    CommandBufferVK(CommandBufferVK&& p_other) noexcept;
    CommandBufferVK& operator=(const CommandBufferVK&) = delete;
    CommandBufferVK& operator=(CommandBufferVK&&) = delete;

    /**
     * @brief Borrow the handle for native recording commands.
     * @return The owned handle, or VK_NULL_HANDLE after a move.
     */
    VkCommandBuffer get_command_buffer() const {
        return command;
    }

    /**
     * @brief Start a fresh recording and discard previous waits and signals.
     * @pre Any earlier submission of this buffer has completed.
     * @throws std::logic_error if recording has begun or ownership has moved.
     * @throws std::runtime_error if Vulkan cannot reset or begin the buffer.
     */
    void begin_record();

    /**
     * @brief Append a wait to this submission without changing earlier waits.
     * @param p_wait Keep the extension chain alive through submission and the semaphore through completion.
     * @throws std::logic_error if the buffer is not recording.
     */
    void wait_semaphore(const VkSemaphoreSubmitInfo& p_wait);

    /**
     * @brief Append a signal to this submission without changing earlier signals.
     * @param p_signal Keep the extension chain alive through submission and the semaphore through completion.
     * @throws std::logic_error if the buffer is not recording.
     */
    void signal_semaphore(const VkSemaphoreSubmitInfo& p_signal);

    /**
     * @brief Append a binary or timeline wait to this submission.
     * @param p_semaphore Borrowed semaphore that must remain valid through completion.
     * @param p_stage Consumer stages that must wait.
     * @param p_value Required timeline value. Binary semaphores ignore it.
     * @throws std::logic_error if the buffer is not recording.
     */
    void wait_semaphore(const SemaphoreVK& p_semaphore, VkPipelineStageFlags2 p_stage, uint64_t p_value = 0);

    /**
     * @brief Append a binary or timeline signal to this submission.
     * @param p_semaphore Borrowed semaphore that must remain valid through completion.
     * @param p_stage Producer stages that must finish before signaling.
     * @param p_value New timeline value. Binary semaphores ignore it.
     * @throws std::logic_error if the buffer is not recording.
     */
    void signal_semaphore(const SemaphoreVK& p_semaphore, VkPipelineStageFlags2 p_stage, uint64_t p_value = 0);

    /**
     * @brief Record the batch immediately at the current position in the command stream.
     * @param p_barrier Batch borrowed for this call. The referenced GPU resources must survive execution and its image
     * transitions become the images' tracked layouts.
     * @throws std::logic_error if the buffer is not recording.
     */
    void add_barrier(BarrierVK& p_barrier);

    /**
     * @brief Finish the recording for one queue submission.
     * @throws std::logic_error if the buffer is not recording.
     * @throws std::runtime_error if Vulkan cannot finish the recording.
     */
    void end_record();

    /**
     * @brief Submit this finished recording with all accumulated waits and signals.
     * @param p_queue Queue borrowed from the renderer. It must belong to the pool's queue family.
     * @param p_fence Optional unsignaled fence that signals when the submission completes.
     * @throws std::logic_error if the buffer is not finished recording or has been moved.
     * @throws std::runtime_error if Vulkan rejects the submission.
     */
    void submit(VkQueue p_queue, VkFence p_fence = VK_NULL_HANDLE);

private:
    enum class State {
        INITIAL,
        RECORDING,
        EXECUTABLE,
        SUBMITTED
    };
    void require_recording() const;

    Ref<CommandPoolVK> pool;
    VkCommandBuffer command = VK_NULL_HANDLE;
    State state = State::INITIAL;
    Vector<VkSemaphoreSubmitInfo, RendAlloc> waits;
    Vector<VkSemaphoreSubmitInfo, RendAlloc> signals;
};

} // namespace WhiteBirdEngine

#endif
