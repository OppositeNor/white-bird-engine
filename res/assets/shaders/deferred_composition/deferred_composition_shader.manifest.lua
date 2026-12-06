-- Copyright 2025 OppositeNor
--
-- Licensed under the Apache License, Version 2.0 (the "License");
-- you may not use this file except in compliance with the License.
-- You may obtain a copy of the License at
--
--     http://www.apache.org/licenses/LICENSE-2.0
--
-- Unless required by applicable law or agreed to in writing, software
-- distributed under the License is distributed on an "AS IS" BASIS,
-- WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
-- See the License for the specific language governing permissions and
-- limitations under the License.
local shader = require("manifest_utils.shader")

local KERNELS = "assets/shaders/deferred_composition/deferred_composition_kernel.slang"

return {
    shader.kernel("shadow_moments_summed_area_table_horizontal_shader", KERNELS,
        "shadow_moments_summed_area_table_horizontal"),
    shader.kernel("shadow_moments_summed_area_table_vertical_shader", KERNELS, "shadow_moments_summed_area_table_vertical"),
    -- WBE_USE_SUMMED_AREA_TABLE_SHADOW_MOMENTS filters the shadow moments through their summed-area table.
    shader.kernel("direct_lighting_shader", KERNELS, "direct_lighting", {
        shader.variant("default"),
        shader.variant("summed_area_table_shadow_moments", { WBE_USE_SUMMED_AREA_TABLE_SHADOW_MOMENTS = 1 }),
    }),
    -- WBE_VOXEL_DEBUG_VIEW outputs the voxel debug view instead of the indirect lighting.
    shader.kernel("indirect_lighting_rsm_shader", KERNELS, "indirect_lighting_rsm", {
        shader.variant("default"),
        shader.variant("voxel_debug_view", { WBE_VOXEL_DEBUG_VIEW = 1 }),
    }),
    shader.kernel("combine_lighting_shader", KERNELS, "combine_lighting"),
    shader.source("present_post_processing_shader", "assets/shaders/deferred_composition/present_post_processing.slang"),
    {
        id = "present_post_processing",
        type = "graphics_pipeline",
        vertex_stage_id = "present_post_processing_shader",
        fragment_stage_id = "present_post_processing_shader",
        depth_test = false,
        depth_write = false,
    },
}
