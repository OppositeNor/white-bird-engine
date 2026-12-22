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
#include "function/rend_vk/rend_graph_sync_vk.hh"
#include "function/rend_vk/i_rend_task_vk.hh"
#include "function/rend_vk/rend_context_vk.hh"
#include "generated/enum_reflection.gen.hh"
#include "utils/defs.hh"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

static_assert(MAX_GRAPH_QUEUES == EnumReflection<QueueFamilyVK>::ENUMERATORS.size());

size_t graph_queue_index(const RendContextVK& p_context, VkQueue p_queue) {
    std::array<VkQueue, MAX_GRAPH_QUEUES> queues{};
    size_t count = 0;
    for (VkQueue queue : {p_context.graphics_queue, p_context.compute_queue_1, p_context.compute_queue_2}) {
        if (std::find(queues.begin(), queues.begin() + count, queue) == queues.begin() + count) {
            queues[count++] = queue;
        }
        if (queue == p_queue) {
            return count - 1;
        }
    }
    throw std::runtime_error("Unknown graph queue.");
}

void add_completion_wait(RGQueueWaitsVK& p_waits, size_t p_queue, uint64_t p_value) {
    WBE_DEBUG_ASSERT(p_queue < MAX_GRAPH_QUEUES && p_value != 0);
    if (p_queue != 0) {
        // The final graphics submission already follows the other submissions on queue zero.
        p_waits[p_queue] = {.value = p_value, .stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
    }
}

} // namespace WhiteBirdEngine
