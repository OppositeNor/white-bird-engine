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

-- Draws the skinned SimpleSkin mesh into the swap chain, then the application's ImGui overlay. See
-- ApplicationVulkanDrawSkinnedMeshTest in tests/executable/function/render/vulkan_draw_skinned_mesh_test.cpp.
-- Imports: `swap_chain`, which the renderer supplies, the application's `skinned_mesh_camera_info` uniform buffer and
-- `skinned_mesh_skinning_transforms` storage buffer, and its `draw_skinned_mesh_imgui` task.

local type wbe = require("wbe")
local res = require("rend_graph_utils.res")
local task = require("rend_graph_utils.task")
local graph = require("rend_graph_utils.graph")

local exports = {}

function exports.build(context: wbe.RendRecipeContextVK, _parameters: {string:any}): wbe.RendGraphRecipeVK
    local swap_chain = res.import("swap_chain")
    -- The shader reads position from the geometry binding and the joint ids and weights from the joint-binding binding,
    -- which the draw binds from the compiled mesh.
    local draw = task.draw_mesh({
        mesh = res.mesh("skinned_mesh", { mesh = "model_simple_skin.mesh" }),
        pipeline = { default = res.graphics_pipeline("draw_skinned_mesh_pipeline", {
            pipeline = "draw_skinned_mesh_pipeline",
            color_formats = { context.swap_chain_format },
        }) },
        parts = { "opaque" },
        clear_values = { { color = { 0.05, 0.05, 0.05, 1.0 } } },
    }, {
        name = "draw_skinned_mesh",
        bindings = {
            skinned_mesh_camera_info = res.import("skinned_mesh_camera_info"),
            skinned_mesh_skinning_transforms = res.import("skinned_mesh_skinning_transforms"),
        },
    }):color_target(0, swap_chain)
    local imgui = task.import("draw_skinned_mesh_imgui")
    graph.chain(swap_chain, { draw, imgui })
    return graph.build({ tasks = { draw, imgui } })
end

return exports
