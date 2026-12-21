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

-- Draws the opaque part of the static cube mesh straight into the swap chain.
-- Imports: `swap_chain` (the swap chain image views) and `camera_info` (the application's camera uniform buffer).

local type wbe = require("wbe")
local res = require("rend_graph_utils.res")
local task = require("rend_graph_utils.task")
local graph = require("rend_graph_utils.graph")

local exports = {}

function exports.build(context: wbe.RendRecipeContextVK, _parameters: {string:any}): wbe.RendGraphRecipeVK
    -- The mesh and the pipeline are registered on the render graph from their resources; rebuilds keep them unless the
    -- swap chain format, and so the pipeline's description, changes.
    local draw = task.draw_mesh({
        mesh = res.mesh("model_cube_static.mesh", { mesh = "model_cube_static.mesh" }),
        pipeline = { default = res.graphics_pipeline("draw_cube_unshaded_pipeline", {
            pipeline = "draw_cube_unshaded_pipeline",
            color_formats = { context.swap_chain_format },
        }) },
        parts = { "opaque" },
        clear_values = { { color = { 0.0, 0.0, 0.0, 0.0 } } },
    }, {
        name = "draw_static_mesh",
        bindings = { camera_info = res.import("camera_info") },
    }):color_target(0, res.import("swap_chain"))
    local g = graph.new()
    g:add_task(draw)
    return g:build()
end

return exports
