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
#include "function/rend_vk/barrier_vk.hh"
#include "function/rend_vk/ro_buffer_vk.hh"
#include "function/rend_vk/ro_image_vk.hh"
#include <stdexcept>
#include <utility>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

void BarrierVK::add_memory(VkPipelineStageFlags2 p_source_stage,
    VkAccessFlags2 p_source_access,
    VkPipelineStageFlags2 p_destination_stage,
    VkAccessFlags2 p_destination_access) {
    memory.srcStageMask |= p_source_stage;
    memory.srcAccessMask |= p_source_access;
    memory.dstStageMask |= p_destination_stage;
    memory.dstAccessMask |= p_destination_access;
}

void BarrierVK::add_buffer(Ref<ROBufferVK> p_buffer,
    VkPipelineStageFlags2 p_source_stage,
    VkAccessFlags2 p_source_access,
    VkPipelineStageFlags2 p_destination_stage,
    VkAccessFlags2 p_destination_access,
    VkDeviceSize p_offset,
    VkDeviceSize p_size) {
    if (p_buffer == MEM_NULL) {
        throw std::runtime_error("BarrierVK: buffer barrier requires a buffer.");
    }
    add_buffer(p_buffer->get_buffer(),
        p_buffer->fields().buffer_size,
        p_source_stage,
        p_source_access,
        p_destination_stage,
        p_destination_access,
        p_offset,
        p_size);
    retained_buffers.push_back(std::move(p_buffer));
}

void BarrierVK::add_buffer(VkBuffer p_buffer,
    VkDeviceSize p_buffer_size,
    VkPipelineStageFlags2 p_source_stage,
    VkAccessFlags2 p_source_access,
    VkPipelineStageFlags2 p_destination_stage,
    VkAccessFlags2 p_destination_access,
    VkDeviceSize p_offset,
    VkDeviceSize p_size) {
    if (p_buffer == VK_NULL_HANDLE || p_buffer_size == 0) {
        throw std::runtime_error("BarrierVK: buffer barrier requires a buffer with a non-zero size.");
    }
    buffers.push_back(VkBufferMemoryBarrier2{
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
        .srcStageMask = p_source_stage,
        .srcAccessMask = p_source_access,
        .dstStageMask = p_destination_stage,
        .dstAccessMask = p_destination_access,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = p_buffer,
        .offset = p_offset,
        .size = p_size == 0 ? p_buffer_size : p_size,
    });
}

void BarrierVK::add_image(Ref<ROImageVK> p_image,
    VkPipelineStageFlags2 p_source_stage,
    VkAccessFlags2 p_source_access,
    VkPipelineStageFlags2 p_destination_stage,
    VkAccessFlags2 p_destination_access,
    VkImageLayout p_new_layout,
    const VkImageSubresourceRange& p_subresource_range,
    bool p_drop_old) {
    if (p_image == MEM_NULL) {
        throw std::runtime_error("BarrierVK: image barrier requires an image.");
    }
    VkImageLayout old_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!p_drop_old) {
        old_layout = p_image->fields().image_layout;
        for (const ImageLayoutCommit& commit : layout_commits) {
            if (commit.image == p_image) {
                old_layout = commit.layout;
            }
        }
    }
    add_image(p_image->get_image(),
        old_layout,
        p_source_stage,
        p_source_access,
        p_destination_stage,
        p_destination_access,
        p_new_layout,
        p_subresource_range);
    layout_commits.push_back(ImageLayoutCommit{.image = std::move(p_image), .layout = p_new_layout});
}

void BarrierVK::add_image(VkImage p_image,
    VkImageLayout p_old_layout,
    VkPipelineStageFlags2 p_source_stage,
    VkAccessFlags2 p_source_access,
    VkPipelineStageFlags2 p_destination_stage,
    VkAccessFlags2 p_destination_access,
    VkImageLayout p_new_layout,
    const VkImageSubresourceRange& p_subresource_range) {
    if (p_image == VK_NULL_HANDLE) {
        throw std::runtime_error("BarrierVK: image barrier requires an image.");
    }
    images.push_back(VkImageMemoryBarrier2{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = p_source_stage,
        .srcAccessMask = p_source_access,
        .dstStageMask = p_destination_stage,
        .dstAccessMask = p_destination_access,
        .oldLayout = p_old_layout,
        .newLayout = p_new_layout,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = p_image,
        .subresourceRange = p_subresource_range,
    });
}

VkDependencyInfo BarrierVK::get_dependency_info() const {
    const bool has_memory = memory.srcStageMask != 0 || memory.dstStageMask != 0;
    return VkDependencyInfo{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .memoryBarrierCount = has_memory ? 1U : 0U,
        .pMemoryBarriers = has_memory ? &memory : nullptr,
        .bufferMemoryBarrierCount = static_cast<uint32_t>(buffers.size()),
        .pBufferMemoryBarriers = buffers.data(),
        .imageMemoryBarrierCount = static_cast<uint32_t>(images.size()),
        .pImageMemoryBarriers = images.data(),
    };
}

void BarrierVK::record(VkCommandBuffer p_command_buffer) {
    const VkDependencyInfo dependency = get_dependency_info();
    vkCmdPipelineBarrier2(p_command_buffer, &dependency);
    for (ImageLayoutCommit& commit : layout_commits) {
        commit.image->update_tracked_layout(commit.layout);
    }
}

} // namespace WhiteBirdEngine
