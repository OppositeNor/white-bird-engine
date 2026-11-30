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
#ifndef WBE_FILE_SEMAPHORE_VK_HH
#define WBE_FILE_SEMAPHORE_VK_HH

#include "function/rend_vk/debug_utils_vk.hh"
#include "function/rend_vk/rend_context_vk.hh"
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {
/**
 * @class SemaphoreVK
 * @brief Vulkan semaphore container.
 *
 */
class SemaphoreVK {
public:
    SemaphoreVK() = delete;
    ~SemaphoreVK() {
        // Deallocate resource after frames in flight.
        rend_data->register_delayed_call(
            [rend_data = rend_data, semaphore = semaphore]() {
                // Semaphores are created one per in-flight frame; however, just
                // in case it is used elsewhere, we are still delaying this.
                vkDestroySemaphore(rend_data->logic_device, semaphore, rend_data->allocation_callbacks);
            },
            rend_data->frames_in_flight);
    }

    SemaphoreVK(const SemaphoreVK&) = delete;
    SemaphoreVK(SemaphoreVK&&) noexcept = delete;
    SemaphoreVK& operator=(const SemaphoreVK&) = delete;
    SemaphoreVK& operator=(SemaphoreVK&&) noexcept = delete;

    /**
     * @brief Constructor.
     *
     * @param p_rend_data The render data.
     * @param p_binary Should the semaphore be a binary semaphore or timeline
     * semaphore. True then it will be binary, false then it will be timeline.
     */
    SemaphoreVK(const RendContextVK* p_rend_data, bool p_binary = false)
        : rend_data(p_rend_data), is_binary(p_binary) {
        VkSemaphoreCreateInfo create_info{};
        create_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        VkSemaphoreTypeCreateInfo type_create_info{};
        if (!p_binary) {
            // Create timeline semaphore
            type_create_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
            type_create_info.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
            type_create_info.initialValue = 0;
            create_info.pNext = &type_create_info;
        }
        if (vkCreateSemaphore(rend_data->logic_device, &create_info, rend_data->allocation_callbacks, &semaphore) != VK_SUCCESS) {
            throw std::runtime_error("Failed to create semaphore.");
        }
    }

    /**
     * @brief Is this a binary semaphore.
     *
     * @return True if this is a binary semaphore, false if this is a binary
     * semaphore.
     */
    bool binary() const {
        return is_binary;
    }

    /**
     * @brief Get semaphore.
     *
     * @return The vulkan semaphore instance.
     */
    VkSemaphore get_semaphore() const {
        return semaphore;
    }

    /**
     * @brief Name the Vulkan semaphore for debuggers and validation messages, as IRendObject::set_debug_name() does.
     *
     * The name is recorded even when the device has no debug-utils object naming. Call on the rendering thread.
     *
     * @param p_name The name.
     */
    void set_debug_name(std::string_view p_name) {
        debug_name = p_name;
        set_debug_object_name_vk(rend_data, VK_OBJECT_TYPE_SEMAPHORE, semaphore, debug_name);
    }

    /**
     * @brief Get the name last given through set_debug_name().
     * @return The name, or an empty string if the semaphore has not been named.
     */
    const std::string& get_debug_name() const {
        return debug_name;
    }

    /**
     * @brief Get the semaphore's submit info.
     *
     * @param p_pipeline_stage The stage that the semaphore is applied on.
     * @param p_value The value to wait/signal if this semaphore is a timeline
     * semaphore. If not, this value is ignored.
     * @return The semaphore's create info.
     */
    VkSemaphoreSubmitInfo get_submit_info(VkPipelineStageFlags2 p_pipeline_stage, uint64_t p_value = 0) const {
        VkSemaphoreSubmitInfo submit_info{};
        submit_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        submit_info.semaphore = semaphore;
        submit_info.stageMask = p_pipeline_stage;
        submit_info.value = p_value;
        return submit_info;
    }

private:
    VkSemaphore semaphore = VK_NULL_HANDLE;
    const RendContextVK* rend_data;
    bool is_binary;
    std::string debug_name;
};
} // namespace WhiteBirdEngine

#endif
