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
#include "function/rend_vk/ktx_vulkan_device_info_vk.hh"
#include "function/rend_vk/ktx_vulkan_adapter.hh"
#include "ktx.h"

#include <format>
#include <stdexcept>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

KTXVulkanDeviceInfoVK::KTXVulkanDeviceInfoVK(VkInstance p_instance,
    VkPhysicalDevice p_physical_device,
    VkDevice p_device,
    VkQueue p_queue,
    VkCommandPool p_command_pool,
    const VkAllocationCallbacks* p_allocation_callbacks) {
    ktxVulkanFunctions functions{};
    functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    KTX_error_code result = ktxVulkanDeviceInfo_ConstructEx(
        &device_info, p_instance, p_physical_device, p_device, p_queue, p_command_pool, p_allocation_callbacks, &functions);
    if (result != KTX_SUCCESS) {
        throw std::runtime_error(std::format("Failed to construct libktx Vulkan device info: {}.", ktxErrorString(result)));
    }
}

KTXVulkanDeviceInfoVK::~KTXVulkanDeviceInfoVK() {
    ktxVulkanDeviceInfo_Destruct(&device_info);
}

ktxVulkanTexture KTXVulkanDeviceInfoVK::upload(ktxTexture2* p_texture) {
    if (p_texture == nullptr) {
        throw std::runtime_error("Failed to upload KTX2 texture: texture is null.");
    }
    if (ktxTexture2_NeedsTranscoding(p_texture)) {
        throw std::runtime_error("Failed to upload KTX2 texture: runtime transcoding is not supported.");
    }
    if (ktxTexture2_GetVkFormat(p_texture) == VK_FORMAT_UNDEFINED) {
        throw std::runtime_error("Failed to upload KTX2 texture: Vulkan format is undefined.");
    }

    ktxVulkanTexture texture{};
    KTX_error_code result = ktxTexture2_VkUploadEx(
        p_texture, &device_info, &texture, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_LAYOUT_GENERAL);
    if (result != KTX_SUCCESS) {
        throw std::runtime_error(std::format("Failed to upload KTX2 texture to Vulkan: {}.", ktxErrorString(result)));
    }
    return texture;
}

} // namespace WhiteBirdEngine
