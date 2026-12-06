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

local KERNELS = "assets/shaders/svo/svo_kernel.slang"

return {
    shader.source("svo_build_static_mesh", "assets/shaders/svo/svo_build_static_mesh.slang"),
    {
        id = "svo_build_static_mesh_pipeline",
        type = "graphics_pipeline",
        vertex_stage_id = "svo_build_static_mesh",
        geometry_stage_id = "svo_build_static_mesh",
        fragment_stage_id = "svo_build_static_mesh",
        depth_test = false,
        depth_write = false,
        cull_backfaces = false,
        conservative_rasterization = false,
    },
    shader.kernel("svo_reset_shader", KERNELS, "svo_reset"),
    -- Without the macro the reset clears the pong count; with it, the ping count.
    shader.kernel("svo_deferred_count_reset_shader", KERNELS, "svo_deferred_count_reset", {
        shader.variant("default"),
        shader.variant("reset_ping_count", { WBE_RESET_PING_COUNT = 1 }),
    }),
    shader.kernel("svo_build_deferred_propagation_pong_write_shader", KERNELS, "svo_build_deferred_propagation"),
    shader.kernel("svo_build_deferred_propagation_ping_write_shader", KERNELS, "svo_build_deferred_propagation",
        shader.default_variant({ WBE_USE_PING_WRITE = 1 })),
    shader.source("svo_dynamic_build_static_mesh", "assets/shaders/svo/svo_build_static_mesh.slang",
        shader.default_variant({ WBE_DYNAMIC_BUILD = 1, WBE_MESH_TRANSFORM = 1 })),
    {
        id = "svo_dynamic_build_static_mesh_pipeline",
        type = "graphics_pipeline",
        vertex_stage_id = "svo_dynamic_build_static_mesh",
        geometry_stage_id = "svo_dynamic_build_static_mesh",
        fragment_stage_id = "svo_dynamic_build_static_mesh",
        depth_test = false,
        depth_write = false,
        cull_backfaces = false,
    },
    shader.kernel("svo_dynamic_build_deferred_propagation_pong_write_shader", KERNELS, "svo_build_deferred_propagation",
        shader.default_variant({ WBE_DYNAMIC_BUILD = 1 })),
    shader.kernel("svo_dynamic_build_deferred_propagation_ping_write_shader", KERNELS, "svo_build_deferred_propagation",
        shader.default_variant({ WBE_USE_PING_WRITE = 1, WBE_DYNAMIC_BUILD = 1 })),
    shader.kernel("svo_pre_deferred_debug_capture_shader", KERNELS, "svo_pre_deferred_debug_capture"),
    shader.kernel("svo_debug_draw_setup_shader", KERNELS, "svo_debug_draw_setup"),
    shader.kernel("svo_debug_draw_find_nodes_shader", KERNELS, "svo_debug_draw_find_nodes"),
    -- WBE_SVO_DEBUG_DRAW_SOLID draws shaded faces instead of edges; WBE_SVO_DEBUG_DRAW_OCCUPANCY colors by occupancy;
    -- WBE_SVO_DEBUG_DRAW_RADIANCE colors by radiance.
    shader.source("svo_debug_draw_shader", "assets/shaders/svo/svo_debug_draw.slang", {
        shader.variant("default"),
        shader.variant("solid", { WBE_SVO_DEBUG_DRAW_SOLID = 1 }),
        shader.variant("occupancy", { WBE_SVO_DEBUG_DRAW_OCCUPANCY = 1 }),
        shader.variant("solid_occupancy", { WBE_SVO_DEBUG_DRAW_SOLID = 1, WBE_SVO_DEBUG_DRAW_OCCUPANCY = 1 }),
        shader.variant("radiance", { WBE_SVO_DEBUG_DRAW_RADIANCE = 1 }),
        shader.variant("solid_radiance", { WBE_SVO_DEBUG_DRAW_SOLID = 1, WBE_SVO_DEBUG_DRAW_RADIANCE = 1 }),
    }),
    {
        id = "svo_debug_draw_pipeline",
        type = "graphics_pipeline",
        vertex_stage_id = "svo_debug_draw_shader",
        fragment_stage_id = "svo_debug_draw_shader",
        depth_test = true,
        depth_write = false,
        cull_backfaces = false,
    },
    -- The post-construction tree drawn as shaded faces.
    {
        id = "svo_debug_draw_solid_pipeline",
        type = "graphics_pipeline",
        vertex_stage_id = "svo_debug_draw_shader",
        vertex_stage_variant = "solid",
        fragment_stage_id = "svo_debug_draw_shader",
        fragment_stage_variant = "solid",
        depth_test = true,
        depth_write = true,
        cull_backfaces = false,
    },
    -- The post-construction tree drawn as edges, colored by occupancy.
    {
        id = "svo_debug_draw_occupancy_pipeline",
        type = "graphics_pipeline",
        vertex_stage_id = "svo_debug_draw_shader",
        vertex_stage_variant = "occupancy",
        fragment_stage_id = "svo_debug_draw_shader",
        fragment_stage_variant = "occupancy",
        depth_test = true,
        depth_write = false,
        cull_backfaces = false,
    },
    -- The post-construction tree drawn as shaded faces, colored by occupancy.
    {
        id = "svo_debug_draw_solid_occupancy_pipeline",
        type = "graphics_pipeline",
        vertex_stage_id = "svo_debug_draw_shader",
        vertex_stage_variant = "solid_occupancy",
        fragment_stage_id = "svo_debug_draw_shader",
        fragment_stage_variant = "solid_occupancy",
        depth_test = true,
        depth_write = true,
        cull_backfaces = false,
    },
    -- The post-construction tree drawn as edges, colored by radiance.
    {
        id = "svo_debug_draw_radiance_pipeline",
        type = "graphics_pipeline",
        vertex_stage_id = "svo_debug_draw_shader",
        vertex_stage_variant = "radiance",
        fragment_stage_id = "svo_debug_draw_shader",
        fragment_stage_variant = "radiance",
        depth_test = true,
        depth_write = false,
        cull_backfaces = false,
    },
    -- The post-construction tree drawn as shaded faces, colored by radiance.
    {
        id = "svo_debug_draw_solid_radiance_pipeline",
        type = "graphics_pipeline",
        vertex_stage_id = "svo_debug_draw_shader",
        vertex_stage_variant = "solid_radiance",
        fragment_stage_id = "svo_debug_draw_shader",
        fragment_stage_variant = "solid_radiance",
        depth_test = true,
        depth_write = true,
        cull_backfaces = false,
    },
    shader.source("svo_pre_deferred_debug_draw_shader", "assets/shaders/svo/svo_pre_deferred_debug_draw.slang"),
    {
        id = "svo_pre_deferred_debug_draw_pipeline",
        type = "graphics_pipeline",
        vertex_stage_id = "svo_pre_deferred_debug_draw_shader",
        fragment_stage_id = "svo_pre_deferred_debug_draw_shader",
        depth_test = true,
        depth_write = false,
        cull_backfaces = false,
    },
    shader.kernel("svo_dynamic_clear_shader", KERNELS, "svo_clear_dynamic"),
}
