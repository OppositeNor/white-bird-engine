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
#ifndef WBE_FILE_COMMAND_POOL_VK_HH
#define WBE_FILE_COMMAND_POOL_VK_HH

#include "core/memory/reference_strong.hh"
#include <cstdint>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

class RendContextVK;

/**
 * @class CommandPoolVK
 * @brief Owns a resettable command pool for a single queue family.
 * Share the pool through Ref on the rendering thread. Only move construction transfers ownership.
 * Release the last reference after all submissions complete and before device teardown.
 */
class CommandPoolVK {
public:
    CommandPoolVK() = delete;

    /**
     * @brief Destroy the pool and all remaining native command buffers once GPU work has completed.
     */
    ~CommandPoolVK();
    CommandPoolVK(const CommandPoolVK&) = delete;

    /**
     * @brief Transfer ownership without reallocating any command buffers.
     * @param p_other Source left without a native pool.
     */
    CommandPoolVK(CommandPoolVK&& p_other) noexcept;
    CommandPoolVK& operator=(const CommandPoolVK&) = delete;
    CommandPoolVK& operator=(CommandPoolVK&&) = delete;

    /**
     * @brief Create a pool whose command buffers can be reset individually.
     * @param p_context Renderer whose device, allocator and allocation callbacks must outlive the pool.
     * @param p_queue_family Index of the queue family that will execute the buffers.
     * @return A shared owner of the pool.
     * @throws std::invalid_argument if the context has no device.
     * @throws std::runtime_error if Vulkan cannot create the pool.
     */
    static Ref<CommandPoolVK> create(const RendContextVK& p_context, uint32_t p_queue_family);

    /**
     * @brief Borrow the native pool for integrations such as libktx.
     * @return The pool handle, or VK_NULL_HANDLE after a move.
     */
    VkCommandPool get_command_pool() const {
        return pool;
    }

    /**
     * @brief Allocate one primary buffer on the rendering thread.
     * @return A native buffer released by free_command_buffer() or by destruction of the pool.
     * @throws std::runtime_error if Vulkan cannot allocate the buffer.
     */
    VkCommandBuffer allocate_primary() const;

    /**
     * @brief Return a completed buffer to the pool on the rendering thread.
     * @param p_command Live buffer allocated from this pool with no pending submissions.
     */
    void free_command_buffer(VkCommandBuffer p_command) const;

private:
    CommandPoolVK(const RendContextVK& p_context, uint32_t p_queue_family);

    VkDevice device;
    const VkAllocationCallbacks* callbacks;
    VkCommandPool pool = VK_NULL_HANDLE;
};

} // namespace WhiteBirdEngine

#endif
