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
#ifndef WBE_FILE_RG_RESOURCE_HISTORY_VK_HH
#define WBE_FILE_RG_RESOURCE_HISTORY_VK_HH

#include "function/rend_vk/rend_graph_sync_vk.hh"
#include <array>
#include <cstddef>
#include <cstdint>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

/**
 * @class RGResourceHistoryVK
 * @brief Tracks the last writer and outstanding readers of one resource during a graph execution.
 * The rendering thread starts each execution with empty histories and updates them in submission order.
 */
class RGResourceHistoryVK {
public:
    /**
     * @brief Merge cross-queue waits while preserving outstanding readers for future writes.
     * @param p_queue Physical queue index of the consumer.
     * @param p_access Compiled scope for the upcoming task.
     * @param[in,out] p_waits Consumer waits, merged by maximum signal value and union of destination stages.
     * @return Same-queue barrier scope. A zero source stage means no local barrier is needed.
     */
    VkMemoryBarrier2 dependencies(size_t p_queue, const RGAccessVK& p_access, RGQueueWaitsVK& p_waits) const;

    /**
     * @brief Remember an access for subsequent tasks. A write replaces the writer and clears outstanding readers.
     * @param p_queue Physical queue index of the recorded task.
     * @param p_value Nonzero timeline value reserved for this submission.
     * @param p_access Compiled scope used when recording the task.
     */
    void record(size_t p_queue, uint64_t p_value, const RGAccessVK& p_access);

private:
    size_t writer_queue = 0;
    uint64_t writer_value = 0;
    VkPipelineStageFlags2 writer_stage = 0;
    VkAccessFlags2 writer_access = 0;
    std::array<RGWaitVK, MAX_GRAPH_QUEUES> readers{};
};

} // namespace WhiteBirdEngine

#endif
