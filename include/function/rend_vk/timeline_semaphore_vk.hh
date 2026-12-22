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
#ifndef WBE_FILE_TIMELINE_SEMAPHORE_VK_HH
#define WBE_FILE_TIMELINE_SEMAPHORE_VK_HH

#include "function/rend_vk/semaphore_vk.hh"
#include <cstdint>

namespace WhiteBirdEngine {

/**
 * @class TimelineSemaphoreVK
 * @brief Provides a monotonically increasing counter that multiple submissions can wait on.
 */
class TimelineSemaphoreVK final : public SemaphoreVK {
public:
    /**
     * @brief Create a timeline semaphore with an initial counter of zero.
     * @param p_rend_data Context that must outlive the semaphore and deferred destruction.
     * @throws std::invalid_argument if the context or device is null.
     * @throws std::runtime_error if Vulkan cannot create the semaphore.
     */
    explicit TimelineSemaphoreVK(const RendContextVK* p_rend_data);

    /**
     * @brief Defer native destruction through the renderer after the last use of the timeline.
     */
    virtual ~TimelineSemaphoreVK() override = default;

    /**
     * @brief Query the current Vulkan counter without waiting for pending signals.
     * @return The value observed at query time. Reserved values may still be pending.
     * @throws std::runtime_error if Vulkan cannot read the counter.
     */
    uint64_t get_counter_value() const;
};

} // namespace WhiteBirdEngine

#endif
