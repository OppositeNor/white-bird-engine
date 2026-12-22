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
#ifndef WBE_FILE_REND_RES_VIEW_VK_HH
#define WBE_FILE_REND_RES_VIEW_VK_HH

#include "core/alloc/stl_alloc.hh"
#include "core/memory/reference_strong.hh"
#include "function/rend_vk/rend_resource_list_vk.hh"
#include "function/render/debug_data.hh"
#include "function/render/i_rend_object_container.hh"
#include "function/render/i_rend_task.hh"
#include "function/render/rend_defs.hh"
#include "function/render/rend_task_resource_map.hh"
#include <string>
#include <string_view>

namespace WhiteBirdEngine {

/**
 * @struct RendResVK
 * @brief A Vulkan resource binding stored in the render graph.
 */
struct RendResVK {
    /**
     * @brief Graph identifier used to look up this binding.
     */
    std::string res_id;
    /**
     * @brief Runtime type identifier of the underlying resource.
     */
    RendResTID res_type_id = 0;
    /**
     * @brief Shared container for the resource selected by the current frame slot.
     */
    Ref<IRendObjectContainer> container;
    /**
     * @brief Shared resource list for an aggregate binding. Compilation expands it into indexed entries.
     */
    Ref<RendResourceListVK> resource_list;
};

/**
 * @class RendResViewVK
 * @brief Read-only lookup of stable resource bindings for a Vulkan render graph.
 */
class RendResViewVK {
public:
    RendResViewVK() = delete;

    /**
     * @brief Construct a view over a graph resource map.
     *
     * The maps are non-owning and must outlive this view.
     *
     * @param p_resources The resource map to view.
     * @param p_resource_map Optional task resource map; lookups resolve task-local identifiers through it first.
     */
    explicit RendResViewVK(const Map<std::string, Ref<RendResVK>, RendAlloc>* p_resources, const RendTaskResourceMap* p_resource_map = nullptr)
        : resources(p_resources), resource_map(p_resource_map) {
    }

    /**
     * @brief Check whether a stable resource binding is declared under an id.
     *
     * @param p_resource_id The resource id to query.
     * @return True when the resource binding is declared, otherwise false.
     * @throws std::runtime_error if a strict task map has no entry for this identifier.
     */
    bool contains(std::string_view p_resource_id) const;

    /**
     * @brief Get a stable resource binding by id.
     *
     * @param p_resource_id The resource id to query.
     *
     * @return The binding borrowed from the graph until the next rebuild or destruction.
     * @throws std::runtime_error if the identifier is unbound or the graph has no matching resource.
     */
    const RendResVK& get(std::string_view p_resource_id) const;

    /**
     * @brief Return structured descriptor-debug rows for all declared graph resources.
     *
     * Each row is annotated with its graph resource id and deterministically sorted.
     *
     * @return Descriptor-debug rows for this resource view.
     */
    DebugDataRows desc_debug_data() const;

private:
    const Map<std::string, Ref<RendResVK>, RendAlloc>* resources;
    const RendTaskResourceMap* resource_map;

    std::string_view resolve(std::string_view p_resource_id) const;
};

} // namespace WhiteBirdEngine

#endif
