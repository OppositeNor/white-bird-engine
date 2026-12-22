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
#include "function/rend_vk/semaphore_vk.hh"
#include "function/rend_vk/debug_utils_vk.hh"
#include "function/rend_vk/rend_context_vk.hh"
#include <cstdint>
#include <format>
#include <stdexcept>
#include <string_view>
#include <vulkan/vk_enum_string_helper.h>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

SemaphoreVK::SemaphoreVK(const RendContextVK* p_rend_data, VkSemaphoreType p_type) : rend_data(p_rend_data), type(p_type) {
    if (rend_data == nullptr || rend_data->logic_device == VK_NULL_HANDLE) {
        throw std::invalid_argument("SemaphoreVK requires a device.");
    }
    VkSemaphoreTypeCreateInfo type_info{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
        .semaphoreType = type,
        .initialValue = 0,
    };
    VkSemaphoreCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
        .pNext = binary() ? nullptr : &type_info,
    };
    const auto result = vkCreateSemaphore(rend_data->logic_device, &info, rend_data->allocation_callbacks, &semaphore);
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::format("Failed to create semaphore: {}.", string_VkResult(result)));
    }
}

SemaphoreVK::~SemaphoreVK() {
    rend_data->register_delayed_call(
        [rend_data = rend_data, semaphore = semaphore] {
            vkDestroySemaphore(rend_data->logic_device, semaphore, rend_data->allocation_callbacks);
        },
        rend_data->frames_in_flight);
}

void SemaphoreVK::set_debug_name(std::string_view p_name) {
    debug_name = p_name;
    set_debug_object_name_vk(rend_data, VK_OBJECT_TYPE_SEMAPHORE, semaphore, debug_name);
}

VkSemaphoreSubmitInfo SemaphoreVK::get_submit_info(VkPipelineStageFlags2 p_pipeline_stage, uint64_t p_value) const {
    return VkSemaphoreSubmitInfo{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = semaphore,
        .value = binary() ? 0 : p_value,
        .stageMask = p_pipeline_stage,
    };
}

} // namespace WhiteBirdEngine
