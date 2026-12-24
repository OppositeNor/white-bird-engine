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
#include "core/memory/reference_strong.hh"
#include "function/render/rend_defs.hh"
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

class ROBufferVK;
class ROImageVK;

/**
 * @class BarrierVK
 * @brief Groups memory, buffer and image dependencies at one point in a command buffer.
 * The batch builds the barrier descriptions, retains the buffers and images it synchronizes, commits their tracked layouts
 * when recorded and borrows native handles. Copies duplicate the batch. Moves transfer its storage.
 */
class BarrierVK {
public:
    /**
     * @brief Start an empty batch for the rendering thread.
     * @param p_alloc Allocator that must outlive the batch and its copies.
     */
    explicit BarrierVK(RendAlloc* p_alloc)
        : buffers(p_alloc), images(p_alloc), layout_commits(p_alloc), retained_buffers(p_alloc) {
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
     * @brief Append a dependency for a buffer range using the buffer's handle and total size.
     * @param p_buffer Buffer retained by the batch.
     * @param p_source_stage Earlier pipeline stages that must finish.
     * @param p_source_access Earlier writes to make available.
     * @param p_destination_stage Later stages that must wait.
     * @param p_destination_access Later accesses that need visibility.
     * @param p_offset Start of the synchronized range.
     * @param p_size Size of the range. Zero synchronizes from p_offset to the end of the buffer.
     * @throws std::runtime_error if the buffer is null or its size is zero.
     */
    void add_buffer(Ref<ROBufferVK> p_buffer,
        VkPipelineStageFlags2 p_source_stage,
        VkAccessFlags2 p_source_access,
        VkPipelineStageFlags2 p_destination_stage,
        VkAccessFlags2 p_destination_access,
        VkDeviceSize p_offset = 0,
        VkDeviceSize p_size = 0);

    /**
     * @brief Append a dependency for a buffer range whose lifetime another object owns.
     * @param p_buffer Borrowed handle that must stay valid until execution completes.
     * @param p_buffer_size Total size of the buffer in bytes.
     * @param p_source_stage Earlier pipeline stages that must finish.
     * @param p_source_access Earlier writes to make available.
     * @param p_destination_stage Later stages that must wait.
     * @param p_destination_access Later accesses that need visibility.
     * @param p_offset Start of the synchronized range.
     * @param p_size Size of the range. Zero synchronizes from p_offset to the end of the buffer.
     * @throws std::runtime_error if the buffer is null or its size is zero.
     */
    void add_buffer(VkBuffer p_buffer,
        VkDeviceSize p_buffer_size,
        VkPipelineStageFlags2 p_source_stage,
        VkAccessFlags2 p_source_access,
        VkPipelineStageFlags2 p_destination_stage,
        VkAccessFlags2 p_destination_access,
        VkDeviceSize p_offset = 0,
        VkDeviceSize p_size = 0);

    /**
     * @brief Append an image transition starting from the image's tracked layout.
     * The new layout becomes the image's tracked layout when the batch is recorded.
     * @param p_image Image retained by the batch.
     * @param p_source_stage Earlier pipeline stages that must finish.
     * @param p_source_access Earlier writes to make available.
     * @param p_destination_stage Later stages that must wait.
     * @param p_destination_access Later accesses that need visibility.
     * @param p_new_layout Layout after the transition.
     * @param p_subresource_range Subresource range covered by the barrier.
     * @param p_drop_old Discard the current contents and use VK_IMAGE_LAYOUT_UNDEFINED as the old layout.
     * @throws std::runtime_error if the image is null.
     */
    void add_image(Ref<ROImageVK> p_image,
        VkPipelineStageFlags2 p_source_stage,
        VkAccessFlags2 p_source_access,
        VkPipelineStageFlags2 p_destination_stage,
        VkAccessFlags2 p_destination_access,
        VkImageLayout p_new_layout,
        const VkImageSubresourceRange& p_subresource_range,
        bool p_drop_old = false);

    /**
     * @brief Append an image transition for a borrowed handle without tracking its layout.
     * @param p_image Borrowed handle that must stay valid until execution completes.
     * @param p_old_layout Layout before the transition.
     * @param p_source_stage Earlier pipeline stages that must finish.
     * @param p_source_access Earlier writes to make available.
     * @param p_destination_stage Later stages that must wait.
     * @param p_destination_access Later accesses that need visibility.
     * @param p_new_layout Layout after the transition.
     * @param p_subresource_range Subresource range covered by the barrier.
     * @throws std::runtime_error if the image is null.
     */
    void add_image(VkImage p_image,
        VkImageLayout p_old_layout,
        VkPipelineStageFlags2 p_source_stage,
        VkAccessFlags2 p_source_access,
        VkPipelineStageFlags2 p_destination_stage,
        VkAccessFlags2 p_destination_access,
        VkImageLayout p_new_layout,
        const VkImageSubresourceRange& p_subresource_range);

    /**
     * @brief Build the Vulkan dependency describing all accumulated barriers.
     * @return Dependency that points into this batch's storage. Consume it before the batch is modified or destroyed.
     */
    VkDependencyInfo get_dependency_info() const;

    /**
     * @brief Record the accumulated dependency and commit every pending image layout transition.
     * @param p_command_buffer Command buffer currently recording.
     */
    void record(VkCommandBuffer p_command_buffer);

private:
    struct ImageLayoutCommit {
        Ref<ROImageVK> image;
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    };
    VkMemoryBarrier2 memory{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    Vector<VkBufferMemoryBarrier2, RendAlloc> buffers;
    Vector<VkImageMemoryBarrier2, RendAlloc> images;
    Vector<ImageLayoutCommit, RendAlloc> layout_commits;
    Vector<Ref<ROBufferVK>, RendAlloc> retained_buffers;
};

} // namespace WhiteBirdEngine

#endif
