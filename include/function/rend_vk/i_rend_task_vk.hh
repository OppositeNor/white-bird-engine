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
#ifndef WBE_FILE_I_REND_TASK_VK_HH
#define WBE_FILE_I_REND_TASK_VK_HH

#include "core/alloc/stl_alloc.hh"
#include "core/reflection/reflection_defs.hh"
#include "function/rend_vk/rend_graph_sync_vk.hh"
#include "function/render/i_rend_task.hh"
#include "function/render/rend_defs.hh"
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

/**
 * @class QueueFamilyVK
 * @brief Logical queues a Vulkan render task can request. The
 * RendGraphVK maps these to the concrete VkQueue / VkCommandPool from
 * RendContextVK.
 *
 * COMPUTE_1 and COMPUTE_2 are two queues of the compute queue family. They are distinct VkQueues when the family exposes
 * enough queues; otherwise they share one VkQueue and the graph orders their tasks with pipeline barriers. Reflected; the
 * lowercase aliases are the names used in render graph recipes.
 */
enum class WBE_META(WBE_REFLECT_ENUM, WBE_REFLECT_SCRIPT) QueueFamilyVK : uint32_t {
    GRAPHICS WBE_META(WBE_SERIALIZATION_ALIASES(graphics)) = 0,
    COMPUTE_1 WBE_META(WBE_SERIALIZATION_ALIASES(compute_1)) = 1,
    COMPUTE_2 WBE_META(WBE_SERIALIZATION_ALIASES(compute_2)) = 2,
};

class RendResViewVK;

/**
 * @class RendResUsageVK
 * @brief Task-facing resource usage categories translated privately by the render graph into Vulkan synchronization scopes.
 */
enum class RendResUsageVK : uint32_t {
    /**
     * @brief Shader-sampled image read.
     */
    SAMPLED_IMAGE,
    /**
     * @brief Color attachment read or write.
     */
    COLOR_ATTACHMENT,
    /**
     * @brief Depth/stencil attachment read or write.
     */
    DEPTH_ATTACHMENT,
    /**
     * @brief Shader storage image read or write.
     */
    STORAGE_IMAGE,
    /**
     * @brief Uniform buffer read.
     */
    UNIFORM_BUFFER,
    /**
     * @brief Shader storage buffer read or write.
     */
    STORAGE_BUFFER,
    /**
     * @brief Acceleration-structure build write or shader read.
     */
    ACCELERATION_STRUCTURE,
    /**
     * @brief Transfer source read.
     */
    TRANSFER_SRC,
    /**
     * @brief Transfer destination write.
     */
    TRANSFER_DST,
    /**
     * @brief Indirect command buffer read.
     */
    INDIRECT_BUFFER,
    /**
     * @brief Vertex buffer read.
     */
    VERTEX_BUFFER,
    /**
     * @brief Index buffer read.
     */
    INDEX_BUFFER,
    /**
     * @brief Conservative read or write by any command at any stage, e.g. a task recording its own full memory barrier.
     */
    ALL_COMMANDS,
};

/**
 * @class ResAccessVK
 * @brief Compact resource access reported by a Vulkan render task through IRendTaskVK::append_accesses().
 */
struct ResAccessVK {
    /**
     * @brief Resource identifier used by the graph.
     */
    std::string res_id;
    /**
     * @brief Task-facing usage translated internally to Vulkan access and stage masks.
     */
    RendResUsageVK usage = RendResUsageVK::SAMPLED_IMAGE;
    /**
     * @brief Shader stages that access the resource. Required for shader usages
     * (SAMPLED_IMAGE, STORAGE_IMAGE, UNIFORM_BUFFER, STORAGE_BUFFER, and ACCELERATION_STRUCTURE reads), where it must hold
     * only shader stages valid on the task's queue; the render graph rejects such an access without it. Ignored otherwise.
     */
    VkPipelineStageFlags2 shader_stages = VK_PIPELINE_STAGE_2_NONE;
};

/**
 * @class IRendTaskVK
 * @brief Vulkan render task. A IRendTaskVK records work into a single
 * Vulkan command buffer per frame; the owning RendGraphVK schedules it
 * onto a queue family chosen by `queue_family()` and synchronises it with
 * other tasks according to their reported resource accesses.
 */
struct IRendTaskVK : public IRendTask {
    /**
     * @brief Start with no compiled accesses until the graph prepares the task.
     */
    IRendTaskVK() = default;
    /**
     * @brief Release the compiled accesses and invalidate any views borrowed from this task.
     */
    virtual ~IRendTaskVK() = default;
    /**
     * @brief Copy the compiled declarations, preserving borrowed references to the same graph resources.
     */
    IRendTaskVK(const IRendTaskVK&) = default;
    /**
     * @brief Transfer compiled storage without taking ownership of graph resources.
     */
    IRendTaskVK(IRendTaskVK&&) noexcept = default;
    /**
     * @brief Replace the compiled declarations with a copy bound to the same graph resources.
     * @return This task.
     */
    IRendTaskVK& operator=(const IRendTaskVK&) = default;
    /**
     * @brief Replace the compiled storage by moving it from another task.
     * @return This task.
     */
    IRendTaskVK& operator=(IRendTaskVK&&) noexcept = default;

    /**
     * @brief The queue family this task should run on. The render graph uses
     * this to select the command pool and queue, and to decide whether a
     * resource hazard requires a pipeline barrier or a timeline semaphore.
     *
     * @return The queue family index.
     */
    virtual QueueFamilyVK queue_family() const = 0;

    /**
     * @brief Bind stable graph resource containers before the task is first recorded.
     *
     * Tasks retain the containers they use and resolve the current render object from each container during record().
     * The view resolves the task-local identifiers through the task's resource map; identifiers are not looked up while
     * recording.
     *
     * @param p_resources The task's view of the graph resources.
     */
    virtual void bind_resources(const RendResViewVK& p_resources) {
        static_cast<void>(p_resources);
    }

    /**
     * @brief Append every resource access this task performs.
     *
     * Accesses use the task-local identifiers the task binds: reflected shader resource ids, render targets, and ids passed
     * to its constructor. The graph resolves them through the task's resource map before validating and synchronizing them.
     * A resource that is both read and written is appended to both lists.
     *
     * @param p_reads Receives read accesses.
     * @param p_writes Receives write accesses.
     */
    virtual void append_accesses(Vector<ResAccessVK, RendAlloc>& p_reads, Vector<ResAccessVK, RendAlloc>& p_writes) const = 0;

    /**
     * @brief Resolves one recording task's declarations through the owning node's resource map.
     */
    using ResourceAccessCompiler = std::function<Vector<RGIndexedAccessVK, RendAlloc>(const IRendTaskVK&)>;

    /**
     * @brief Prepare the selected path and compile its resource accesses for this execution.
     * @param p_compile Synchronous graph callback, omitted for direct recording without synchronization.
     */
    virtual void prepare_execution(const ResourceAccessCompiler& p_compile = {});

    /**
     * @brief Read the prepared path without consuming another trigger or changing branches.
     * @return Borrowed accesses valid through post-task synchronization. Null skips submission. An empty set still records.
     * @throws std::logic_error if the recording task has no compiled accesses.
     */
    virtual const Vector<RGIndexedAccessVK, RendAlloc>* get_resource_access() const;

    /**
     * @brief Record this task's commands into the given command buffer. The
     * command buffer has already been begun by the graph and will be ended by
     * the graph after this call returns. Barriers and timeline-semaphore waits
     * required by incoming resource dependencies are emitted or attached by the
     * graph before this task's commands, together with required image layout
     * transitions.
     *
     * @param p_command_buffer The command buffer to record into.
     * @param p_delta     The frame delta in seconds.
     */
    virtual void record(VkCommandBuffer p_command_buffer, double p_delta) = 0;

private:
    std::optional<Vector<RGIndexedAccessVK, RendAlloc>> resource_access;
};

} // namespace WhiteBirdEngine

#endif
