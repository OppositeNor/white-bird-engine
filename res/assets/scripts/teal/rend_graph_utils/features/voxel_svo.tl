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

-- Sparse voxel octree construction, SVOGI injection, and debug views, for recipes that include it as a feature: the
-- atomic-publication ("atomic") and pass-publication ("pass_published") implementations. After each frame's construction
-- the occupancy injection writes the tree's occupancy, which propagates up to the root's sectors, and the radiance
-- injection stages the reflective shadow maps' flux, unreduced, as one entry per sample and light in the leaf it falls
-- in. The radiance reduction averages each leaf's samples into the reduced radiance, and every parent averages its
-- children's up to the root's sectors. The radiance injection binds the target's reflective-shadow-map slots, so the including recipe orders it after
-- the lights' shadow passes. The module registers its pipelines; the application owns
-- the SVO buffers with initial contents or state both deferred graphs share, which every graph imports by the names the
-- shaders reflect, and the module declares the scratch buffers each frame rewrites before reading. See ISVORendFeature in
-- tests/executable/function/render/deferred_test/i_svo_rend_feature.hh.
local sort = require("rend_graph_utils.sort")
local large_prefix_scan = require("rend_graph_utils.large_prefix_scan")
local math_utils = require("utils.math")

local ceil_div = math_utils.ceil_div

-- Must match WBE_GPU_VECTOR_HEADER_BYTE_SIZE in gpu_vector.slang, and the byte size of a uint2 (key, entry) radiance pair.
local GPU_VECTOR_HEADER_SIZE = 16
local RADIANCE_INDEX_SIZE = 8
-- The std430 stride of SegmentedWrapper<Counted<float3x3>>, the element of the radiance scan's sections buffer: the
-- 48-byte matrix and the count padded to 64 bytes, and the segment flag padded to 80.
local RADIANCE_SCAN_SECTION_ELEMENT_SIZE = 80
-- The workgroup size of the radiance gather and write, one invocation per pair, in svogi_kernel.slang.
local RADIANCE_PAIR_WORKGROUP_SIZE = 256
-- The leaves of one sibling block. The leaf parent radiance injection runs one invocation per block where the occupancy
-- injection runs one per leaf, in workgroups of the same size, so it needs this many times fewer workgroups.
local LEAVES_PER_BLOCK = 8

local type wbe = require("wbe")
local type voxel = require("rend_graph_utils.features.voxel")
local res = require("rend_graph_utils.res")
local task = require("rend_graph_utils.task")
local graph = require("rend_graph_utils.graph")

local voxel_svo = {}

-- Whether parameters select the pass-published implementation; fails on an unknown variant.
local function is_pass_published(parameters: wbe.SVORecipeParams): boolean
    local variant = graph.enum_name(parameters.variant)
    local pass_published = variant == "PASS_PUBLISHED"
    if not pass_published and variant ~= "ATOMIC" then
        error("voxel_svo: unknown variant '" .. variant .. "'.")
    end
    return pass_published
end

local function scratch(name: string, size: integer): res.Resource
    return res.storage_buffer({ name = name, size = size })
end

local function tree_bindings(): {string:res.Resource}
    return {
        svo_info = res.import("svo_info"),
        svo_leaf_buffer = res.import("svo_leaf_buffer"),
        svo_node_buffer = res.import("svo_node_buffer"),
    }
end

local function compute(task_name: string, pipeline: res.Resource, group_count_x: integer,
    bindings: {string:res.Resource}): task.Task
    local params: task.RTParamsRunComputePipelineVK =
        { pipeline = pipeline, group_count_x = group_count_x, queue_family = "compute_1" }
    return task.compute(params, { name = task_name, bindings = bindings })
end

-- A construction pass rasterizing one part of a mesh into the SVO.
local function construction(extent: wbe.RendExtent2DParamsVK, ping: res.Resource, task_name: string,
    mesh: res.Resource, pipeline: res.Resource,
    mesh_part: wbe.MeshPartVK, transform: res.Resource, load_existing: boolean): task.Task
    local load_op: wbe.AttachmentLoadOpVK = load_existing and "load" or "clear"
    local params: task.RTParamsGraphicsDrawMeshVK = {
        mesh = mesh,
        pipeline = { default = pipeline },
        parts = { mesh_part },
        transform = transform,
        rend_extent = extent,
        color_load_op = load_op,
        depth_load_op = load_op,
    }
    local bindings = tree_bindings()
    bindings.svo_deferred_list_ping = ping
    return task.draw_mesh(params, { name = task_name, bindings = bindings })
end

-- The deferred construction after rasterization. Rasterization allocates depth one's children; every propagation round
-- publishes one further level, and an extra retry consumes leaf occupancy and drains the remaining deferred entries.
local function deferred_construction(parameters: wbe.SVORecipeParams, task_name: string, is_dynamic: boolean,
    ping_buffer: res.Resource, pong_buffer: res.Resource, publication: res.Resource): task.Task
    local bindings = tree_bindings()
    bindings.svo_deferred_list_ping = ping_buffer
    bindings.svo_deferred_list_pong = pong_buffer
    local prefix = is_dynamic and parameters.dynamic_shader_prefix or parameters.shader_prefix
    local ping = res.compute_pipeline_of(prefix .. "_build_deferred_propagation_pong_write_shader")
    local pong = res.compute_pipeline_of(prefix .. "_build_deferred_propagation_ping_write_shader")
    local reset_ping = res.compute_pipeline_of("svo_deferred_count_reset_shader")
    local reset_pong = res.compute_pipeline_of("svo_deferred_count_reset_shader", "reset_ping_count")
    if publication then
        local publication_group_count =
            is_dynamic and parameters.dynamic_publication_group_count or parameters.static_publication_group_count
        local dispatches: {task.RTParamsComputeDispatchVK} = {}
        for iteration = 0, parameters.max_depth - 1 do
            local write_pong = iteration % 2 == 0
            dispatches[#dispatches + 1] = {
                pipeline = write_pong and reset_ping or reset_pong,
            }
            dispatches[#dispatches + 1] = { pipeline = write_pong and ping or pong, group_count_x = parameters.deferred_dispatch_group_count }
            dispatches[#dispatches + 1] = { pipeline = publication, group_count_x = publication_group_count }
        end
        local params: task.RTParamsRunComputePipelinesSequentialVK = { dispatches = dispatches, queue_family = "compute_1" }
        return task.compute_sequential(params, { name = task_name, bindings = bindings })
    end
    -- A single raster pass can leave contenders at any depth; allow one retry per tree level.
    local params: task.RTParamsPingPongVK = {
        ping_pipeline = ping,
        pong_pipeline = pong,
        iterations = parameters.max_depth,
        group_count_x = parameters.deferred_dispatch_group_count,
        ping_prefix_pipeline = reset_ping,
        pong_prefix_pipeline = reset_pong,
        queue_family = "compute_1",
    }
    return task.ping_pong(params, { name = task_name, bindings = bindings })
end

local function clear_bindings(ping: res.Resource, pong: res.Resource): {string:res.Resource}
    return {
        svo_info = res.import("svo_info"),
        svo_node_buffer = res.import("svo_node_buffer"),
        svo_deferred_list_ping = ping,
        svo_deferred_list_pong = pong,
    }
end

local function publication_bindings(): {string:res.Resource}
    return { svo_info = res.import("svo_info"), svo_node_buffer = res.import("svo_node_buffer") }
end

local function construction_pipeline(key: string): res.Resource
    return res.graphics_pipeline(key, { pipeline = key })
end

-- The frame-begin barrier and the static scene, built once into the shared buffers unless the application rebuilds it
-- every frame (no trigger).
local function add_static_construction(g: graph.Builder, parameters: wbe.SVORecipeParams, static_mesh: res.Resource,
    extent: wbe.RendExtent2DParamsVK, ping: res.Resource, pong: res.Resource, pass_published: boolean)
    local static_build = parameters.static_build
    -- The frame-begin barrier orders this frame's SVO mutation after the previous frame's consumers.
    local barrier_params: task.RTParamsFullMemoryBarrierVK = { resource = res.import("svo_info") }
    g:add_task(task.full_memory_barrier(barrier_params, { name = "svo_frame_begin" }))
    local reset = compute("reset_svo", res.compute_pipeline_of(parameters.shader_prefix .. "_reset_shader"), parameters.reset_group_count, clear_bindings(ping, pong))
    reset.trigger = static_build
    g:add_task(reset)
    local pipeline = construction_pipeline(parameters.shader_prefix .. "_build_static_mesh_pipeline")
    local build = construction(extent, ping, "run_build_svo", static_mesh, pipeline, "opaque", nil, false)
    build.trigger = static_build
    g:add_task(build)
    local build_double_sided =
        construction(extent, ping, "run_build_svo_double_sided", static_mesh, pipeline, "double_sided", nil, false)
    build_double_sided.trigger = static_build
    g:add_task(build_double_sided)
    local publication: res.Resource
    if pass_published then
        publication = res.compute_pipeline_of("svo_2_update_states_shader")
        local update_states = compute("update_svo_states", publication,
            parameters.static_publication_group_count, publication_bindings())
        update_states.trigger = static_build
        g:add_task(update_states)
    end
    local static_deferred = deferred_construction(parameters, "static_svo_deferred", false, ping, pong, publication)
    static_deferred.trigger = static_build
    g:add_task(static_deferred)
end

-- The dynamic meshes, rebuilt every frame over the static scene, and the pre-deferred capture of the debug view.
local function add_dynamic_construction(g: graph.Builder, parameters: wbe.SVORecipeParams, target: voxel.Target,
    extent: wbe.RendExtent2DParamsVK, ping: res.Resource, pong: res.Resource, pass_published: boolean): res.Resource, res.Resource
    local pipeline = construction_pipeline(parameters.dynamic_shader_prefix .. "_build_static_mesh_pipeline")
    g:add_task(compute("clear_dynamic_svo", res.compute_pipeline_of(parameters.dynamic_shader_prefix .. "_clear_shader"),
        parameters.dynamic_clear_group_count, clear_bindings(ping, pong)))
    for index, id in ipairs({ "dynamic_svo", "dynamic_svo_second" }) do
        g:add_task(construction(extent, ping, id, target.dynamic_mesh, pipeline,
            "opaque", target.dynamic_mesh_transforms[index], true))
    end
    local publication: res.Resource
    if pass_published then
        publication = res.compute_pipeline_of("svo_2_dynamic_update_states_shader")
        g:add_task(compute("publish_dynamic_svo", publication,
            parameters.dynamic_publication_group_count, publication_bindings()))
    end
    local info = scratch("svo_pre_deferred_debug_info_buffer", parameters.buffer_sizes.pre_deferred_debug_info)
    local list = scratch("svo_pre_deferred_debug_list_buffer", parameters.buffer_sizes.pre_deferred_debug_list)
    local capture = compute("capture_svo_pre_deferred_debug", res.compute_pipeline_of("svo_pre_deferred_debug_capture_shader"),
        parameters.deferred_dispatch_group_count, {
            svo_deferred_list_ping = ping,
            svo_info = res.import("svo_info"),
            svo_pre_deferred_debug_draw_indirect_buffer = res.import("svo_pre_deferred_debug_draw_indirect_buffer"),
            svo_pre_deferred_debug_info_buffer = info,
            svo_pre_deferred_debug_list_buffer = list,
        })
    capture.toggle = target.debug_view_toggles.pre_deferred_propagation
    g:add_task(capture)
    g:add_task(deferred_construction(parameters, "run_build_svo_deferred", true, ping, pong, publication))
    return info, list
end

-- SVOGI injection into the completed tree. The occupancy injection writes the leaves and their parents; propagation then
-- writes one level further up per dispatch, from the parents of the leaves' parents to the root's sectors. The radiance
-- injection stages the reflective shadow maps' flux after the radiance index reset, the sort groups the staged entries
-- by key, the reduction averages each leaf's entries into its reduced radiance, and the radiance propagation averages the
-- children up the tree as the occupancy propagation does.
local function add_svogi_injection(g: graph.Builder, parameters: wbe.SVORecipeParams, target: voxel.Target): res.Resource, res.Resource
    local sizes = parameters.buffer_sizes
    local occupancy = scratch("svogi_occupancy_buffer", sizes.occupancy)
    local staged = scratch("svogi_radiance_staged_buffer", sizes.radiance_staged)
    -- Each scan element fits in the space allocated for one staged entry.
    local scan = scratch("svogi_radiance_scan_buffer", sizes.radiance_staged)
    local reduced = scratch("svo_reduced_radiance_buffer", sizes.reduced_radiance)
    local occupancy_injection_params: task.RTParamsRunComputePipelineVK = {
        pipeline = res.compute_pipeline_of("svogi_occupancy_injection"),
        group_count_x = parameters.occupancy_injection_group_count_x,
        group_count_y = parameters.occupancy_injection_group_count_y,
        queue_family = "compute_1",
    }
    local occupancy_bindings = tree_bindings()
    occupancy_bindings.atlas = occupancy
    g:add_task(task.compute(occupancy_injection_params, {
        name = "inject_svogi_occupancy",
        bindings = occupancy_bindings,
    }))
    local propagation_dispatches: {task.RTParamsComputeDispatchVK} = {}
    for child_depth = parameters.max_depth - 1, 2, -1 do
        propagation_dispatches[#propagation_dispatches + 1] = {
            pipeline = res.compute_pipeline_of("svogi_occupancy_propagation"),
            group_count_x = parameters.occupancy_propagation_group_count,
            push_constants = { child_depth = child_depth },
        }
    end
    local propagation_params: task.RTParamsRunComputePipelinesSequentialVK =
        { dispatches = propagation_dispatches, queue_family = "compute_1" }
    g:add_task(task.compute_sequential(propagation_params, {
        name = "propagate_svogi_occupancy",
        bindings = occupancy_bindings,
    }))
    -- The radiance index buffer is the radiance sort's key buffer, so the reset, the injection, and the sort share it. It
    -- is a GPU vector, whose element byte size shares the deferred lists' count element; the pong list's count reset
    -- clears it.
    local radiance_sort_buffers = sort.radix_sort_buffers({
        name = "svogi_radiance_sort",
        max_element_count = (parameters.buffer_sizes.radiance_index - GPU_VECTOR_HEADER_SIZE) // RADIANCE_INDEX_SIZE,
        key_type = "uint2",
    })
    local reset_radiance_index_params: task.RTParamsRunComputePipelineVK =
        { pipeline = res.compute_pipeline_of("svo_deferred_count_reset_shader"), queue_family = "compute_1" }
    g:add_task(task.compute(reset_radiance_index_params, {
        name = "reset_svogi_radiance_index",
        bindings = { svo_deferred_list_pong = radiance_sort_buffers.keys },
    }))
    local radiance_bindings = tree_bindings()
    radiance_bindings.spot_light_infos = res.import("spot_light_infos")
    radiance_bindings.index_buffer = radiance_sort_buffers.keys
    radiance_bindings.staged_buffer = staged
    radiance_bindings.shadow_sampler = target.shadow_sampler
    for slot in pairs(target.rsm_slots) do
        radiance_bindings[slot] = target.rsm_slots[slot]
    end
    g:add_task(task.compute({
        pipeline = res.compute_pipeline_of("svogi_radiance_injection"),
        group_count_x = parameters.radiance_injection_group_count,
        group_count_y = parameters.radiance_injection_group_count,
        queue_family = "compute_1",
    }, { name = "inject_svogi_radiance", bindings = radiance_bindings }))
    -- The (key, entry) pairs sorted by key alone, which groups every subvoxel's samples and carries each entry as its key's
    -- payload. The injection appends from every workgroup, so a first dispatch writes the sort's local sort count from the
    -- GPU vector's count, which drives the indirect dispatches.
    local radiance_sort_dispatches: {task.RTParamsComputeDispatchVK} = {
        { pipeline = res.compute_pipeline_of("svogi_radiance_sort_prepare"), bindings = { keys = radiance_sort_buffers.keys } },
    }
    for _, dispatch in ipairs(sort.radix_sort_dispatches(radiance_sort_buffers, { begin_bit = 32 })) do
        radiance_sort_dispatches[#radiance_sort_dispatches + 1] = dispatch
    end
    local radiance_sort_params: task.RTParamsRunComputePipelinesSequentialVK =
        { dispatches = radiance_sort_dispatches, queue_family = "compute_1" }
    g:add_task(task.compute_sequential(radiance_sort_params, { name = "sort_svogi_radiance" }))
    -- The reduction clears every occupied leaf, which no entry may reach, gathers the staged radiance in sorted order with
    -- a count of 1 and a break where the data index (key / 27) changes, scans each data index's segment, summing the
    -- radiance and the counts, and writes each segment's average, its last element's sum divided by its count, to the
    -- data index. The gather writes the scan buffer's count before the scan reads it.
    local max_pair_count = (parameters.buffer_sizes.radiance_index - GPU_VECTOR_HEADER_SIZE) // RADIANCE_INDEX_SIZE
    local pair_group_count = math.max(ceil_div(max_pair_count, RADIANCE_PAIR_WORKGROUP_SIZE), 1)
    local radiance_scan_buffers = large_prefix_scan.buffers({
        name = "svogi_radiance_scan",
        max_element_count = max_pair_count,
        element_size = RADIANCE_SCAN_SECTION_ELEMENT_SIZE,
    })
    local reduction_bindings = tree_bindings()
    reduction_bindings.reduced_radiance = reduced
    local reduction_dispatches: {task.RTParamsComputeDispatchVK} = {
        {
            pipeline = res.compute_pipeline_of("svogi_radiance_clear"),
            group_count_x = parameters.occupancy_injection_group_count_x,
            group_count_y = parameters.occupancy_injection_group_count_y,
        },
        {
            pipeline = res.compute_pipeline_of("svogi_radiance_gather"),
            group_count_x = pair_group_count,
            bindings = {
                keys = radiance_sort_buffers.keys,
                staged_buffer = staged,
                scan_buffer = scan,
            },
        },
    }
    for _, dispatch in ipairs(large_prefix_scan.dispatches(scan, radiance_scan_buffers,
        "segmented")) do
        reduction_dispatches[#reduction_dispatches + 1] = dispatch
    end
    reduction_dispatches[#reduction_dispatches + 1] = {
        pipeline = res.compute_pipeline_of("svogi_radiance_reduced_write"),
        group_count_x = pair_group_count,
        bindings = { keys = radiance_sort_buffers.keys, scan_buffer = scan },
    }
    local reduction_params: task.RTParamsRunComputePipelinesSequentialVK =
        { dispatches = reduction_dispatches, queue_family = "compute_1" }
    g:add_task(task.compute_sequential(reduction_params, {
        name = "reduce_svogi_radiance",
        bindings = reduction_bindings,
    }))
    -- The leaves' parents average their occupied leaves, one invocation per leaf block over the occupancy injection's rows,
    -- and every further level its children with children, as the occupancy propagation does.
    local radiance_propagation_dispatches: {task.RTParamsComputeDispatchVK} = {
        {
            pipeline = res.compute_pipeline_of("svogi_radiance_leaf_parent_injection"),
            group_count_x = ceil_div(parameters.occupancy_injection_group_count_x, LEAVES_PER_BLOCK),
            group_count_y = parameters.occupancy_injection_group_count_y,
        },
    }
    for child_depth = parameters.max_depth - 1, 2, -1 do
        radiance_propagation_dispatches[#radiance_propagation_dispatches + 1] = {
            pipeline = res.compute_pipeline_of("svogi_radiance_propagation"),
            group_count_x = parameters.occupancy_propagation_group_count,
            push_constants = { child_depth = child_depth },
        }
    end
    local radiance_propagation_params: task.RTParamsRunComputePipelinesSequentialVK =
        { dispatches = radiance_propagation_dispatches, queue_family = "compute_1" }
    g:add_task(task.compute_sequential(radiance_propagation_params, {
        name = "propagate_svogi_radiance",
        bindings = reduction_bindings,
    }))
    return occupancy, reduced
end

local function add_debug_views(g: graph.Builder, parameters: wbe.SVORecipeParams, target: voxel.Target,
    info: res.Resource, list: res.Resource, occupancy: res.Resource, reduced: res.Resource)
    local function overlay_pipeline(key: string, topology: wbe.PrimitiveTopologyVK): res.Resource
        return res.graphics_pipeline(key, {
            pipeline = key,
            color_formats = { target.color_format },
            depth_format = target.depth_format,
            primitive_topology = topology,
        })
    end
    local toggles = target.debug_view_toggles
    local indices = res.import("svo_debug_draw_index_buffer")
    local solid_indices = res.import("svo_debug_draw_solid_index_buffer")
    local indirect = res.import("svo_debug_draw_indirect_buffer")
    local nodes = scratch("svo_debug_draw_node_list", parameters.buffer_sizes.debug_draw_node_list)
    local settings = res.import("svo_debug_draw_settings")
    local function debug_bindings(): {string:res.Resource}
        return {
            svo_info = res.import("svo_info"),
            svo_node_buffer = res.import("svo_node_buffer"),
            svo_debug_draw_indirect_buffer = indirect,
            svo_debug_draw_node_list = nodes,
            svo_debug_draw_settings = settings,
        }
    end
    g:add_task(compute("setup_svo_debug_draw", res.compute_pipeline_of("svo_debug_draw_setup_shader"), 1, debug_bindings()))
    local find_bindings = debug_bindings()
    find_bindings.svo_leaf_buffer = res.import("svo_leaf_buffer")
    local find_debug_draw_nodes = compute("find_svo_debug_draw_nodes", res.compute_pipeline_of("svo_debug_draw_find_nodes_shader"),
        parameters.debug_draw_node_search_group_count, find_bindings)
    find_debug_draw_nodes.toggle = toggles.tree_view
    g:add_task(find_debug_draw_nodes)
    -- One multiplexer of every style and coloring, whose branches share the indirect command and the targets. The solid
    -- styles index the cube's faces.
    local tree_draw_branches: {task.Task} = {}
    for _, branch in ipairs({
        { pipeline = overlay_pipeline("svo_debug_draw_pipeline", "LINE_LIST"), index_buffer = indices },
        { pipeline = overlay_pipeline("svo_debug_draw_solid_pipeline", "TRIANGLE_LIST"), index_buffer = solid_indices },
        { pipeline = overlay_pipeline("svo_debug_draw_occupancy_pipeline", "LINE_LIST"), index_buffer = indices },
        { pipeline = overlay_pipeline("svo_debug_draw_solid_occupancy_pipeline", "TRIANGLE_LIST"), index_buffer = solid_indices },
        { pipeline = overlay_pipeline("svo_debug_draw_radiance_pipeline", "LINE_LIST"), index_buffer = indices },
        { pipeline = overlay_pipeline("svo_debug_draw_solid_radiance_pipeline", "TRIANGLE_LIST"), index_buffer = solid_indices },
    }) do
        local params: task.RTParamsRunGraphicsPipelineIndirectVK = {
            pipeline = branch.pipeline,
            index_buffer = branch.index_buffer,
            indirect_buffer = indirect,
            color_load_op = "load",
            depth_load_op = "load",
        }
        tree_draw_branches[#tree_draw_branches + 1] = task.draw_indirect(params, { name = "tree_draw_" .. #tree_draw_branches })
            :color_target(0, target.color_target):depth_target(target.depth_target)
    end
    -- The occupancy branches also read the occupancy, and the radiance branches the reduced radiance.
    local tree = tree_bindings()
    tree.gbuffer_camera_info = res.import("gbuffer_camera_info")
    tree.svo_debug_draw_node_list = nodes
    tree.svo_debug_draw_settings = settings
    tree.svo_reduced_radiance_buffer = reduced
    tree.svogi_occupancy_buffer = occupancy
    g:add_task(task.multiplex({
        name = "run_svo_debug_draw",
        branches = tree_draw_branches,
        select = toggles.tree_draw,
        bindings = tree,
        toggle = toggles.tree_view,
    }))
    g:add_task(task.draw_indirect({
        pipeline = overlay_pipeline("svo_pre_deferred_debug_draw_pipeline", "LINE_LIST"),
        index_buffer = indices,
        indirect_buffer = res.import("svo_pre_deferred_debug_draw_indirect_buffer"),
        color_load_op = "load",
        depth_load_op = "load",
    }, {
        name = "run_svo_pre_deferred_debug_draw",
        bindings = {
            gbuffer_camera_info = res.import("gbuffer_camera_info"),
            svo_leaf_buffer = res.import("svo_leaf_buffer"),
            svo_node_buffer = res.import("svo_node_buffer"),
            svo_pre_deferred_debug_info_buffer = info,
            svo_pre_deferred_debug_list_buffer = list,
        },
        toggle = toggles.pre_deferred_propagation,
    }):color_target(0, target.color_target):depth_target(target.depth_target))
end

function voxel_svo.add_tasks(g: graph.Builder, parameters: wbe.SVORecipeParams, target: voxel.Target)
    local pass_published = is_pass_published(parameters)
    local extent: wbe.RendExtent2DParamsVK = { width = parameters.extent, height = parameters.extent }
    local ping = scratch("svo_deferred_list_ping", parameters.buffer_sizes.deferred_list)
    local pong = scratch("svo_deferred_list_pong", parameters.buffer_sizes.deferred_list)
    add_static_construction(g, parameters, target.static_mesh, extent, ping, pong, pass_published)
    local info, list = add_dynamic_construction(g, parameters, target, extent, ping, pong, pass_published)
    local occupancy, reduced = add_svogi_injection(g, parameters, target)
    add_debug_views(g, parameters, target, info, list, occupancy, reduced)
end

return voxel_svo
