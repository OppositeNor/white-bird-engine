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
#ifndef WBE_FILE_RT_CONDITIONAL_VK_HH
#define WBE_FILE_RT_CONDITIONAL_VK_HH

#include "core/alloc/stl_alloc.hh"
#include "function/rend_vk/i_rend_task_vk.hh"
#include "function/rend_vk/rend_graph_sync_vk.hh"
#include "function/render/rend_defs.hh"
#include <optional>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

/**
 * @class RTConditionalVK
 * @brief Keeps synchronization and recording on the same prepared path.
 * Each wrapper owns its children and prepares at most one per execution on the rendering thread.
 */
class RTConditionalVK : public IRendTaskVK {
public:
    /**
     * @brief Start without a selected child so direct recording can prepare the first path.
     */
    RTConditionalVK() = default;
    /**
     * @brief Discard the borrowed selection. The concrete wrapper owns the children.
     */
    virtual ~RTConditionalVK() override = default;
    RTConditionalVK(const RTConditionalVK&) = delete;
    RTConditionalVK(RTConditionalVK&&) = delete;
    RTConditionalVK& operator=(const RTConditionalVK&) = delete;
    RTConditionalVK& operator=(RTConditionalVK&&) = delete;

    /**
     * @brief Select at most one child and prepare it for this execution on the rendering thread.
     * Call prepare_child() even when skipping the subtree, passing nullptr for a skip.
     * @param p_compile Graph callback forwarded only to the selected path, or empty for direct recording.
     */
    virtual void prepare_execution(const ResourceAccessCompiler& p_compile = {}) override = 0;
    /**
     * @brief Query the prepared child without re-evaluating the selection.
     * @return Borrowed child accesses valid through post-task synchronization, or null for a skipped path.
     * @throws std::logic_error if preparation or compilation of the selected task is missing.
     */
    virtual const Vector<RGIndexedAccessVK, RendAlloc>* get_resource_access() const override;
    /**
     * @brief Consume one prepared choice, preparing it first for direct callers. A skipped path emits no commands.
     * @param p_command_buffer Recording buffer borrowed for the call.
     * @param p_delta Frame time in seconds forwarded to the child.
     * @throws std::logic_error if preparation returns without selecting a child or explicitly skipping.
     */
    virtual void record(VkCommandBuffer p_command_buffer, double p_delta) override;

protected:
    /**
     * @brief Select and prepare a child for both dependency queries and recording.
     * @param p_child Borrowed child owned by the wrapper, or null to skip this subtree.
     * @param p_compile Graph callback borrowed for this preparation.
     */
    void prepare_child(IRendTaskVK* p_child, const ResourceAccessCompiler& p_compile);

private:
    IRendTaskVK* get_prepared_child() const;

    // Disengaged before preparation. A prepared skip must survive a subsequent enable event.
    std::optional<IRendTaskVK*> prepared_child;
};

} // namespace WhiteBirdEngine

#endif
