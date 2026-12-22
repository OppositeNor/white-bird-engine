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
#include "function/rend_vk/rg_resource_history_vk.hh"
#include "function/rend_vk/rend_graph_sync_vk.hh"
#include "utils/defs.hh"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

VkMemoryBarrier2 RGResourceHistoryVK::dependencies(size_t p_queue, const RGAccessVK& p_access, RGQueueWaitsVK& p_waits) const {
    WBE_DEBUG_ASSERT(p_queue < MAX_GRAPH_QUEUES);
    VkMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .dstStageMask = p_access.stage,
        .dstAccessMask = p_access.reads | p_access.writes,
    };
    auto depend_on = [&](size_t p_source, uint64_t p_value, VkPipelineStageFlags2 p_stage, VkAccessFlags2 p_writes) {
        if (p_value == 0) {
            return;
        }
        if (p_source == p_queue) {
            barrier.srcStageMask |= p_stage;
            barrier.srcAccessMask |= p_writes;
        } else {
            auto& wait = p_waits[p_source];
            wait.value = std::max(wait.value, p_value);
            wait.stage |= p_access.stage;
        }
    };
    depend_on(writer_queue, writer_value, writer_stage, writer_access);
    if (p_access.writes != 0) {
        for (size_t i = 0; i < readers.size(); ++i) {
            depend_on(i, readers[i].value, readers[i].stage, VK_ACCESS_2_NONE);
        }
    }
    return barrier;
}

void RGResourceHistoryVK::record(size_t p_queue, uint64_t p_value, const RGAccessVK& p_access) {
    WBE_DEBUG_ASSERT(p_queue < MAX_GRAPH_QUEUES && p_value != 0);
    if (p_access.writes != 0) {
        writer_queue = p_queue;
        writer_value = p_value;
        writer_stage = p_access.stage;
        writer_access = p_access.writes;
        readers = {};
    } else {
        auto& reader = readers[p_queue];
        reader.value = p_value;
        reader.stage |= p_access.stage;
    }
}

} // namespace WhiteBirdEngine
