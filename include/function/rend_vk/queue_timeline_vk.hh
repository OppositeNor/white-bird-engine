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
#ifndef WBE_FILE_QUEUE_TIMELINE_VK_HH
#define WBE_FILE_QUEUE_TIMELINE_VK_HH

#include "core/memory/reference_strong.hh"
#include "function/rend_vk/timeline_semaphore_vk.hh"
#include <cstdint>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

/**
 * @struct QueueTimelineVK
 * @brief Owns the signal sequence shared by all graphs using one physical queue.
 * Only the rendering thread reserves values. Keep the sequence across frames and graph rebuilds.
 */
struct QueueTimelineVK {
    /**
     * @brief Physical queue borrowed from the renderer.
     */
    VkQueue queue;
    /**
     * @brief Shared semaphore signaled by submissions on this queue.
     */
    Ref<TimelineSemaphoreVK> semaphore;
    /**
     * @brief Last value reserved by the CPU. GPU completion can lag behind it.
     */
    uint64_t value = 0;

    /**
     * @brief Advance the sequence for one submission without waiting for the GPU.
     * @return The new absolute value to signal.
     */
    uint64_t reserve() {
        return ++value;
    }
};

} // namespace WhiteBirdEngine

#endif
