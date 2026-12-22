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

#include <cstdint>
#include <string>
#include <string_view>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

class RendContextVK;

/**
 * @class SemaphoreVK
 * @brief Provides common submission and lifetime operations for binary and timeline semaphores.
 * Use the rendering thread for creation, naming and release. Share ownership through Ref.
 * Copying and moving are disabled. Keep the native semaphore alive until all submitted operations complete.
 */
class SemaphoreVK {
public:
    SemaphoreVK() = delete;

    /**
     * @brief Schedule native destruction through the renderer after the frames in flight.
     */
    virtual ~SemaphoreVK();
    SemaphoreVK(const SemaphoreVK&) = delete;
    SemaphoreVK(SemaphoreVK&&) = delete;
    SemaphoreVK& operator=(const SemaphoreVK&) = delete;
    SemaphoreVK& operator=(SemaphoreVK&&) = delete;

    /**
     * @brief Identify which wait and signal rules apply.
     * @return True for a binary semaphore and false for a timeline semaphore.
     */
    bool binary() const {
        return type == VK_SEMAPHORE_TYPE_BINARY;
    }

    /**
     * @brief Borrow the native semaphore for Vulkan operations.
     * @return A handle owned by this object.
     */
    VkSemaphore get_semaphore() const {
        return semaphore;
    }

    /**
     * @brief Store a diagnostic name and publish it to Vulkan when debug utilities are available.
     * @param p_name Name copied on the rendering thread.
     */
    void set_debug_name(std::string_view p_name);

    /**
     * @brief Read the most recent diagnostic name.
     * @return A borrowed string, initially empty.
     */
    const std::string& get_debug_name() const {
        return debug_name;
    }

    /**
     * @brief Describe one wait or signal without submitting it.
     * @param p_pipeline_stage Stages that wait or must complete before signaling.
     * @param p_value Timeline counter target. Binary semaphores ignore it.
     * @return A submission descriptor that borrows the native semaphore.
     */
    VkSemaphoreSubmitInfo get_submit_info(VkPipelineStageFlags2 p_pipeline_stage, uint64_t p_value = 0) const;

protected:
    /**
     * @brief Create the native semaphore for a concrete implementation.
     * @param p_type Vulkan semaphore type selected by the derived class.
     * @param p_rend_data Context that must outlive the semaphore and deferred destruction.
     * @throws std::invalid_argument if the context or device is null.
     * @throws std::runtime_error if Vulkan cannot create the semaphore.
     */
    SemaphoreVK(const RendContextVK* p_rend_data, VkSemaphoreType p_type);

    /**
     * @brief Borrowed context used for counter queries and deferred destruction.
     */
    const RendContextVK* const rend_data;

private:
    VkSemaphore semaphore = VK_NULL_HANDLE;
    VkSemaphoreType type;
    std::string debug_name;
};

} // namespace WhiteBirdEngine

#endif
