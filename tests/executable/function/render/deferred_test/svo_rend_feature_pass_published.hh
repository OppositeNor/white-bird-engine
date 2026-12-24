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
#ifndef WBE_FILE_SVO_REND_FEATURE_PASS_PUBLISHED_HH
#define WBE_FILE_SVO_REND_FEATURE_PASS_PUBLISHED_HH

#include "core/memory/reference_strong.hh"
#include "function/rend_vk/mesh_resources_vk.hh"
#include "function/rend_vk/rend_graph_desc_vk.hh"
#include "function/rend_vk/renderer_vk.hh"
#include "function/rend_vk/ro_buffer_vk.hh"
#include "function/rend_vk/ro_compute_pipeline_vk.hh"
#include "function/render/rend_resource_unit.hh"
#include "i_svo_rend_feature.hh"
#include "svo_recipe_params.hh"
#include <atomic>
#include <cstdint>
#include <string_view>

namespace WhiteBirdEngine {

/**
 * @class SVORendFeaturePassPublished
 * @brief SVO construction whose child blocks become visible only at publication passes between construction rounds.
 * @details Traversal reads only published blocks, so construction passes need no acquire ordering; each deferred round is
 * followed by a publication pass. Neither copyable nor movable; confined to the rendering thread.
 */
class SVORendFeaturePassPublished final : public ISVORendFeature {
public:
    SVORendFeaturePassPublished() = delete;
    /**
     * @brief Compiles the pass-published SVO shaders and creates the shared buffers on the rendering thread.
     * @details The renderer must outlive this object and its registered graphs. Invalid dependencies throw.
     * @param p_scene_bounds Bounds of the static scene; the SVO is the cube enclosing them, see VoxelVolume::enclose().
     * @param p_rebuild_static_every_frame When true, the full static-scene construction runs every frame instead of once.
     */
    SVORendFeaturePassPublished(RendererVK* p_renderer,
        Ref<MeshResourcesVK> p_static_mesh_resources,
        const RUAABB3D& p_scene_bounds,
        bool p_rebuild_static_every_frame = false);
    virtual ~SVORendFeaturePassPublished() override = default;
    SVORendFeaturePassPublished(const SVORendFeaturePassPublished&) = delete;
    SVORendFeaturePassPublished(SVORendFeaturePassPublished&&) = delete;
    SVORendFeaturePassPublished& operator=(const SVORendFeaturePassPublished&) = delete;
    SVORendFeaturePassPublished& operator=(SVORendFeaturePassPublished&&) = delete;

    virtual std::string_view get_name() const override;

private:
    virtual uint32_t get_reset_group_count() const override;
    virtual SVORecipeVariant get_recipe_variant() const override;
};

} // namespace WhiteBirdEngine

#endif
