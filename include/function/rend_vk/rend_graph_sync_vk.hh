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
#ifndef WBE_FILE_REND_GRAPH_SYNC_VK_HH
#define WBE_FILE_REND_GRAPH_SYNC_VK_HH

#include <array>
#include <cstddef>
#include <cstdint>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

class RendContextVK;
struct RendResVK;

/**
 * @struct RGAccessVK
 * @brief Combines a task's access masks for all views of the same physical resource.
 */
struct RGAccessVK {
    /**
     * @brief Union of the stages that read or write the resource.
     */
    VkPipelineStageFlags2 stage = 0;
    /**
     * @brief Read accesses that need visibility of prior writes.
     */
    VkAccessFlags2 reads = 0;
    /**
     * @brief Write accesses that later operations must observe. Zero denotes a read-only use.
     */
    VkAccessFlags2 writes = 0;
};

/**
 * @struct RGIndexedAccessVK
 * @brief Associates a compiled access scope with the resource history shared by aliases.
 */
struct RGIndexedAccessVK {
    /**
     * @brief Index assigned to the physical resource when the graph builds.
     */
    size_t resource_index = 0;
    /**
     * @brief Merged read and write scope for this task.
     */
    RGAccessVK scope;
    /**
     * @brief First writer's view for layout transitions, borrowed from the graph. Null for a read-only use.
     */
    const RendResVK* write_resource = nullptr;
};

/**
 * @brief Maximum number of distinct physical queues for graphics and both compute queues.
 */
inline constexpr size_t MAX_GRAPH_QUEUES = 3;

/**
 * @struct RGWaitVK
 * @brief Pairs a queue timeline value with the stages that participate in the dependency.
 */
struct RGWaitVK {
    /**
     * @brief Absolute timeline value. Zero marks an unused entry.
     */
    uint64_t value = 0;
    /**
     * @brief Union of consumer stages for a wait or prior reader stages in resource history.
     */
    VkPipelineStageFlags2 stage = 0;
};

/**
 * @brief Accumulated waits indexed by physical queue.
 */
using RGQueueWaitsVK = std::array<RGWaitVK, MAX_GRAPH_QUEUES>;

/**
 * @brief Track the latest asynchronous submission for the final graphics wait.
 * @param[in,out] p_waits Waits for this execution, initially empty.
 * @param p_queue Physical queue index. Graphics queue zero already orders its own submissions.
 * @param p_value Latest nonzero signal value for this queue, supplied in submission order.
 */
void add_completion_wait(RGQueueWaitsVK& p_waits, size_t p_queue, uint64_t p_value);

/**
 * @brief Map logical queues sharing a Vulkan handle to a single timeline.
 * @param p_context Renderer providing the graphics and compute queues.
 * @param p_queue Physical queue to locate.
 * @return Index in the renderer's timeline list, with graphics at zero.
 * @throws std::runtime_error if the handle is absent from the context.
 */
size_t graph_queue_index(const RendContextVK& p_context, VkQueue p_queue);

} // namespace WhiteBirdEngine

#endif
