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
#ifndef WBE_FILE_RG_NODE_HH
#define WBE_FILE_RG_NODE_HH

#include "core/alloc/stl_alloc.hh"
#include "core/memory/unique.hh"
#include "function/rend_vk/i_rend_task_vk.hh"
#include "function/rend_vk/rend_graph_sync_vk.hh"
#include "function/render/i_rend_task.hh"
#include "function/render/rend_defs.hh"
#include "function/render/rend_task_resource_map.hh"
#include <cstddef>
#include <string>
#include <utility>

namespace WhiteBirdEngine {

/**
 * @struct RGNode
 * @brief Owns a recording task and its resource and queue bindings for one graph build.
 */
struct RGNode {
    /**
     * @brief Start a node with an empty resource map.
     * @param p_alloc Allocator that must outlive the node.
     */
    explicit RGNode(RendAlloc* p_alloc) : resource_map(p_alloc), resources(p_alloc) {
    }

    /**
     * @brief Task owned by the node and prepared once when execution reaches it.
     */
    Unique<IRendTaskVK> rend_task;
    /**
     * @brief Stable identifier copied from the task descriptor.
     */
    RendTaskID task_id;
    /**
     * @brief Diagnostic name, falling back to the task identifier.
     */
    std::string name;
    /**
     * @brief Resolves task-local identifiers to graph resources during binding and compilation.
     */
    RendTaskResourceMap resource_map;
    /**
     * @brief Task-local identifiers mapped to expanded history indices and borrowed transition targets.
     */
    Map<std::string, Vector<std::pair<size_t, const RendResVK*>, RendAlloc>, RendAlloc> resources;
    /**
     * @brief Physical timeline index shared by logical queues with the same Vulkan handle.
     */
    size_t queue_index = 0;
    /**
     * @brief Logical queue requested by the task, used to select its command pool.
     */
    QueueFamilyVK in_queue = QueueFamilyVK::GRAPHICS;
};

} // namespace WhiteBirdEngine

#endif
