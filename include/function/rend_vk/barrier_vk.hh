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
#ifndef WBE_FILE_BARRIER_VK_HH
#define WBE_FILE_BARRIER_VK_HH

#include "core/alloc/stl_alloc.hh"
#include "function/render/rend_defs.hh"
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

/**
 * @class BarrierVK
 * @brief Groups memory, buffer and image dependencies at one point in a command buffer.
 * The batch owns copies of the barrier descriptions. It borrows native handles and any extension chains.
 * Copies duplicate the descriptions. Moves transfer their storage.
 */
class BarrierVK {
public:
    /**
     * @brief Start an empty batch for the rendering thread.
     * @param p_alloc Allocator that must outlive the batch and its copies.
     */
    explicit BarrierVK(RendAlloc* p_alloc) : buffers(p_alloc), images(p_alloc) {
    }

    /**
     * @brief Merge a global dependency into the batch by combining the stage and access masks.
     * @param p_source_stage Earlier pipeline stages that must finish.
     * @param p_source_access Earlier writes to make available.
     * @param p_destination_stage Later stages that must wait.
     * @param p_destination_access Later accesses that need visibility.
     */
    void add_memory(VkPipelineStageFlags2 p_source_stage,
        VkAccessFlags2 p_source_access,
        VkPipelineStageFlags2 p_destination_stage,
        VkAccessFlags2 p_destination_access);

    /**
     * @brief Append a dependency for a buffer range.
     * @param p_barrier Description to copy. Keep its extension chain alive until the batch is recorded.
     */
    void add_buffer(const VkBufferMemoryBarrier2& p_barrier) {
        buffers.push_back(p_barrier);
    }

    /**
     * @brief Append a dependency for an image subresource range.
     * @param p_barrier Description to copy. Keep its extension chain alive until the batch is recorded.
     */
    void add_image(const VkImageMemoryBarrier2& p_barrier) {
        images.push_back(p_barrier);
    }

private:
    friend class CommandBufferVK;
    VkMemoryBarrier2 memory{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    Vector<VkBufferMemoryBarrier2, RendAlloc> buffers;
    Vector<VkImageMemoryBarrier2, RendAlloc> images;
};

} // namespace WhiteBirdEngine

#endif
