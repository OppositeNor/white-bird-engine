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

local KERNELS = "assets/shaders/svo_2/svo_2_kernel.slang"

return {
    shader.source("svo_2_build_static_mesh", "assets/shaders/svo_2/svo_build_static_mesh.slang"),
    {
        id = "svo_2_build_static_mesh_pipeline",
        type = "graphics_pipeline",
        vertex_stage_id = "svo_2_build_static_mesh",
        geometry_stage_id = "svo_2_build_static_mesh",
        fragment_stage_id = "svo_2_build_static_mesh",
        depth_test = false,
        depth_write = false,
        cull_backfaces = false,
        conservative_rasterization = false,
    },
    shader.kernel("svo_2_reset_shader", KERNELS, "svo_reset"),
    shader.kernel("svo_2_build_deferred_propagation_pong_write_shader", KERNELS, "svo_build_deferred_propagation"),
    shader.kernel("svo_2_build_deferred_propagation_ping_write_shader", KERNELS, "svo_build_deferred_propagation",
        shader.default_variant({ WBE_USE_PING_WRITE = 1 })),
    shader.kernel("svo_2_update_states_shader", KERNELS, "svo_update_states"),
    shader.source("svo_2_dynamic_build_static_mesh", "assets/shaders/svo_2/svo_build_static_mesh.slang",
        shader.default_variant({ WBE_DYNAMIC_BUILD = 1, WBE_MESH_TRANSFORM = 1 })),
    {
        id = "svo_2_dynamic_build_static_mesh_pipeline",
        type = "graphics_pipeline",
        vertex_stage_id = "svo_2_dynamic_build_static_mesh",
        geometry_stage_id = "svo_2_dynamic_build_static_mesh",
        fragment_stage_id = "svo_2_dynamic_build_static_mesh",
        depth_test = false,
        depth_write = false,
        cull_backfaces = false,
        conservative_rasterization = false,
    },
    shader.kernel("svo_2_dynamic_build_deferred_propagation_pong_write_shader", KERNELS, "svo_build_deferred_propagation",
        shader.default_variant({ WBE_DYNAMIC_BUILD = 1 })),
    shader.kernel("svo_2_dynamic_build_deferred_propagation_ping_write_shader", KERNELS, "svo_build_deferred_propagation",
        shader.default_variant({ WBE_USE_PING_WRITE = 1, WBE_DYNAMIC_BUILD = 1 })),
    shader.kernel("svo_2_dynamic_update_states_shader", KERNELS, "svo_dynamic_update_states"),
    shader.kernel("svo_2_dynamic_clear_shader", KERNELS, "svo_clear_dynamic"),
}
