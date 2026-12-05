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
#ifndef WBE_FILE_VOXEL_DEBUG_VIEW_TOGGLES_HH
#define WBE_FILE_VOXEL_DEBUG_VIEW_TOGGLES_HH

#include "core/reflection/reflection_defs.hh"
#include "function/rend_vk/rend_graph_recipe_params_vk.hh"

namespace WhiteBirdEngine {

/**
 * @class VoxelDebugViewToggles
 * @brief The RTToggleVK toggles of the tasks each voxel debug view mode group records, and the RTMultiplexerVK selection of
 * the lighting and the tree draw; see ApplicationVulkanDeferredPBRTest::is_voxel_debug_view_toggle_enabled(),
 * ApplicationVulkanDeferredPBRTest::get_voxel_debug_view_lighting_branch(), and
 * ApplicationVulkanDeferredPBRTest::get_voxel_debug_tree_draw_branch(). Copyable and movable.
 */
struct WBE_META(WBE_REFLECT_SCRIPT) VoxelDebugViewToggles {
    /**
     * @brief Selects the indirect lighting's branch: 0, the lit result, while the voxel debug view is disabled, and 1, the
     * debug view, while any is shown.
     */
    WBE_META(WBE_REFLECT)
    RendRecipeSelectVK lighting;
    /**
     * @brief Enabled while any voxel debug view is shown.
     */
    WBE_META(WBE_REFLECT)
    RendRecipeToggleVK enabled;
    /**
     * @brief Enabled while the post-construction tree is drawn: in the post-SVO-build, occupancy, and radiance views.
     */
    WBE_META(WBE_REFLECT)
    RendRecipeToggleVK tree_view;
    /**
     * @brief Selects the tree draw's branch: the VoxelDebugDrawStyle, plus two in the occupancy view and four in the
     * radiance view; see ApplicationVulkanDeferredPBRTest::get_voxel_debug_tree_draw_branch().
     */
    WBE_META(WBE_REFLECT)
    RendRecipeSelectVK tree_draw;
    /**
     * @brief Enabled while the pre-propagation view is shown.
     */
    WBE_META(WBE_REFLECT)
    RendRecipeToggleVK pre_deferred_propagation;
};

} // namespace WhiteBirdEngine

#endif
