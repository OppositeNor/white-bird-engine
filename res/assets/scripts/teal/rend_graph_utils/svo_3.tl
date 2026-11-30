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

-- Leaf gathering and deduplication of the third sparse voxel octree construction (svo_3), for recipes that build it. The
-- conservative rasterization registers the Morton code of every covered leaf in the deferred list, once per covering
-- triangle, and the large deduplication (see rend_graph_utils.dedup_large) writes each code once to the unique leaves.
-- The application compiles the pipelines of svo_3.manifest.lua, those of the large deduplication, and
-- svo_deferred_count_reset_shader, and owns the SVO info buffer.
-- TODO: Build the tree from the unique leaves.

local type wbe = require("wbe")
local res = require("rend_graph_utils.res")
local task = require("rend_graph_utils.task")
local graph = require("rend_graph_utils.graph")
local dedup_large = require("rend_graph_utils.dedup_large")

local record svo_3
    record LeafParams
        -- The SVO info buffer, whose max_deferred_task_count must equal max_leaf_count.
        svo_info: res.Resource
        -- The mesh rasterized into the SVO.
        mesh: res.Resource
        -- The SVO's max_depth, which sets the rasterization extent to 2^max_depth.
        max_depth: integer
        -- The capacity of the deferred list.
        max_leaf_count: integer
        -- The queue family of the compute tasks; graphics by default.
        queue_family: wbe.QueueFamilyVK
    end

    record LeafDeduplication
        -- The unique leaves: their count in the metadata, followed by their Morton codes in ascending order, in the layout
        -- of a radix sort key buffer.
        unique_leaves: res.Resource
        -- The tasks, in order; the last writes the unique leaves, so order their consumers after it on unique_leaves.
        tasks: {task.Task}
        deduplicate: task.Task
    end
end

-- The tasks that gather the leaves of params.mesh and deduplicate them.
function svo_3.leaf_deduplication(params: svo_3.LeafParams): svo_3.LeafDeduplication
    local buffers = dedup_large.buffers({ name = "svo_3_leaves", max_element_count = params.max_leaf_count })
    local deferred_list = buffers.keys
    local queue_family = params.queue_family

    local reset = task.compute({
        pipeline = res.compute_pipeline("svo_deferred_count_reset_shader"),
        queue_family = queue_family,
    }, { name = "svo_3_reset_deferred_list", bindings = { svo_deferred_list_pong = deferred_list } })
    local extent = 1 << params.max_depth
    local gather = task.draw_mesh({
        mesh = params.mesh,
        pipeline = { default = res.graphics_pipeline("svo_3_gather_leaves_pipeline") },
        parts = { "opaque", "double_sided" },
        rend_extent = { width = extent, height = extent },
    }, { name = "svo_3_gather_leaves", bindings = { svo_info = params.svo_info, svo_deferred_list = deferred_list } })
    -- The clamping of the leaf count and the deduplication run as one task.
    local dispatches: {task.RTParamsComputeDispatchVK} = {
        { pipeline = res.compute_pipeline("svo_3_prepare_leaves_shader"),
            bindings = { svo_info = params.svo_info, svo_deferred_list = deferred_list } },
    }
    for _, dispatch in ipairs(dedup_large.dispatches(buffers)) do
        dispatches[#dispatches + 1] = dispatch
    end
    local deduplicate = task.compute_sequential({ dispatches = dispatches, queue_family = queue_family },
        { name = "svo_3_deduplicate_leaves" })

    graph.chain(deferred_list, { reset, gather, deduplicate })
    return { unique_leaves = buffers.unique_keys, tasks = { reset, gather, deduplicate }, deduplicate = deduplicate }
end

return svo_3
