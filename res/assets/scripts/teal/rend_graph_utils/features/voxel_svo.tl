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
-- the lights' shadow passes through edges to the subgraph. The module registers its pipelines; the application owns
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

local record voxel_svo
    -- The subgraph injects radiance from the target's reflective-shadow-map slots.
    injects_radiance: boolean
end

voxel_svo.injects_radiance = true

-- The subgraph's tasks, by role. The publication lists are empty in the atomic implementation.
local record Tasks
    frame_begin: task.Task
    reset: task.Task
    build: task.Task
    build_double_sided: task.Task
    static_publication: {task.Task}
    static_deferred: task.Task
    clear_dynamic: task.Task
    dynamic: {task.Task}
    dynamic_publication: {task.Task}
    capture_pre_deferred_debug: task.Task
    dynamic_deferred: task.Task
    occupancy_injection: task.Task
    occupancy_propagation: task.Task
    reset_radiance_index: task.Task
    radiance_injection: task.Task
    setup_debug_draw: task.Task
    find_debug_draw_nodes: task.Task
    debug_draw: task.Task
    pre_deferred_debug_draw: task.Task
    radiance_sort: task.Task
    radiance_reduction: task.Task
    radiance_propagation: task.Task
end

-- The subgraph under construction, shared by the build steps.
local record Builder
    parameters: wbe.SVORecipeParams
    target: voxel.Target
    -- Whether this is the pass-published implementation, rather than the atomic one.
    pass_published: boolean
    -- The resources the shaders use, by the names they reflect.
    buffers: {string:res.Resource}
    color: res.Resource
    depth: res.Resource
    static_mesh: res.Resource
    dynamic_mesh: res.Resource
    compute_pipelines: {string:res.Resource}
    graphics_pipelines: {string:res.Resource}
    -- The render area of the construction rasterization.
    extent: wbe.RendExtent2DParamsVK
    tasks: Tasks
end

-- Whether parameters select the pass-published implementation; fails on an unknown variant.
local function is_pass_published(parameters: wbe.SVORecipeParams): boolean
    local variant = graph.enum_name(parameters.variant)
    local pass_published = variant == "PASS_PUBLISHED"
    if not pass_published and variant ~= "ATOMIC" then
        error("voxel_svo: unknown variant '" .. variant .. "'.")
    end
    return pass_published
end

-- The application's buffers, the scratch buffers, and the enclosing graph's camera and lights, by the names the shaders
-- reflect. Each frame's dynamic clear (and the static reset) empties the dynamic nodes' range and the deferred lists before
-- the construction fills them, and the pre-deferred capture rewrites its copies before the debug draw reads them.
local function create_buffers(parameters: wbe.SVORecipeParams): {string:res.Resource}
    local buffers: {string:res.Resource} = {}
    for _, id in ipairs({ "svo_info", "svo_node_buffer", "svo_leaf_buffer", "svo_debug_draw_index_buffer",
        "svo_debug_draw_indirect_buffer", "svo_pre_deferred_debug_draw_indirect_buffer", "svo_debug_draw_settings",
        "svo_debug_draw_solid_index_buffer", "gbuffer_camera_info", "spot_light_infos" }) do
        buffers[id] = res.import(id)
    end
    local sizes = parameters.buffer_sizes
    local function scratch(name: string, size: integer)
        buffers[name] = res.storage_buffer({ name = name, size = size })
    end
    scratch("svo_deferred_list_ping", sizes.deferred_list)
    scratch("svo_deferred_list_pong", sizes.deferred_list)
    scratch("svo_pre_deferred_debug_info_buffer", sizes.pre_deferred_debug_info)
    scratch("svo_pre_deferred_debug_list_buffer", sizes.pre_deferred_debug_list)
    -- The SVOGI injection rewrites these every frame: the occupancy of every occupied leaf and every node with children,
    -- and the radiance entries after the count reset. The reduction gathers the staged entries in sorted order into the
    -- scan buffer, which holds as many, and rewrites the reduced radiance of every occupied leaf and every node with
    -- children, indexed by data index like the occupancy. A scan element, SegmentedWrapper<Counted<float3x3>>, packs into
    -- 44 bytes of the GPU vector, within the room the staged buffer's size gives each entry.
    scratch("svogi_occupancy_buffer", sizes.occupancy)
    scratch("svogi_radiance_staged_buffer", sizes.radiance_staged)
    scratch("svogi_radiance_scan_buffer", sizes.radiance_staged)
    scratch("svo_reduced_radiance_buffer", sizes.reduced_radiance)
    -- The post-construction view's node list, rewritten each frame at a node depth before the draw reads it.
    scratch("svo_debug_draw_node_list", sizes.debug_draw_node_list)
    return buffers
end

-- Bindings of the named shader resources to the buffers of the same names.
local function bind_named(builder: Builder, names: {string}): {string:res.Resource}
    local result: {string:res.Resource} = {}
    for _, name in ipairs(names) do
        local buffer = builder.buffers[name]
        if buffer == nil then
            error("voxel_svo: no buffer is named '" .. name .. "'.")
        end
        result[name] = buffer
    end
    return result
end

-- The shader resources of the passes, by role.
local CONSTRUCTION = { "svo_deferred_list_ping", "svo_info", "svo_leaf_buffer", "svo_node_buffer" }
local CLEAR = { "svo_deferred_list_ping", "svo_deferred_list_pong", "svo_info", "svo_node_buffer" }
local DEFERRED_CONSTRUCTION = { "svo_deferred_list_ping", "svo_deferred_list_pong", "svo_info", "svo_leaf_buffer", "svo_node_buffer" }
local PUBLICATION = { "svo_info", "svo_node_buffer" }
local OCCUPANCY = { "svo_info", "svo_leaf_buffer", "svo_node_buffer" }
local PRE_DEFERRED_CAPTURE = { "svo_deferred_list_ping", "svo_info", "svo_pre_deferred_debug_draw_indirect_buffer",
    "svo_pre_deferred_debug_info_buffer", "svo_pre_deferred_debug_list_buffer" }
local DEBUG_DRAW_SETUP = { "svo_debug_draw_indirect_buffer", "svo_debug_draw_node_list", "svo_debug_draw_settings", "svo_info",
    "svo_node_buffer" }
local DEBUG_DRAW_FIND_NODES = { "svo_debug_draw_indirect_buffer", "svo_debug_draw_node_list", "svo_debug_draw_settings",
    "svo_info", "svo_leaf_buffer", "svo_node_buffer" }
local TREE_DRAW = { "gbuffer_camera_info", "svo_debug_draw_node_list", "svo_debug_draw_settings", "svo_info", "svo_leaf_buffer",
    "svo_node_buffer", "svo_reduced_radiance_buffer", "svogi_occupancy_buffer" }
local PRE_DEFERRED_DRAW = { "gbuffer_camera_info", "svo_leaf_buffer", "svo_node_buffer", "svo_pre_deferred_debug_info_buffer",
    "svo_pre_deferred_debug_list_buffer" }

-- The compute pipelines, registered from the shaders of their keys when a task names them.
local function make_compute_pipelines(parameters: wbe.SVORecipeParams): {string:res.Resource}
    local prefix = parameters.shader_prefix
    local dynamic_prefix = parameters.dynamic_shader_prefix
    return {
        reset = res.compute_pipeline_of(prefix .. "_reset_shader"),
        clear_dynamic = res.compute_pipeline_of(dynamic_prefix .. "_clear_shader"),
        static_ping = res.compute_pipeline_of(prefix .. "_build_deferred_propagation_pong_write_shader"),
        static_pong = res.compute_pipeline_of(prefix .. "_build_deferred_propagation_ping_write_shader"),
        dynamic_ping = res.compute_pipeline_of(dynamic_prefix .. "_build_deferred_propagation_pong_write_shader"),
        dynamic_pong = res.compute_pipeline_of(dynamic_prefix .. "_build_deferred_propagation_ping_write_shader"),
        static_publication = res.compute_pipeline_of("svo_2_update_states_shader"),
        dynamic_publication = res.compute_pipeline_of("svo_2_dynamic_update_states_shader"),
        reset_ping = res.compute_pipeline_of("svo_deferred_count_reset_shader"),
        reset_pong = res.compute_pipeline_of("svo_deferred_count_reset_shader", "reset_ping_count"),
        capture_pre_deferred_debug = res.compute_pipeline_of("svo_pre_deferred_debug_capture_shader"),
        setup_debug_draw = res.compute_pipeline_of("svo_debug_draw_setup_shader"),
        find_debug_draw_nodes = res.compute_pipeline_of("svo_debug_draw_find_nodes_shader"),
        occupancy_injection = res.compute_pipeline_of("svogi_occupancy_injection"),
        occupancy_propagation = res.compute_pipeline_of("svogi_occupancy_propagation"),
        radiance_injection = res.compute_pipeline_of("svogi_radiance_injection"),
        radiance_sort_prepare = res.compute_pipeline_of("svogi_radiance_sort_prepare"),
        radiance_clear = res.compute_pipeline_of("svogi_radiance_clear"),
        radiance_gather = res.compute_pipeline_of("svogi_radiance_gather"),
        radiance_reduced_write = res.compute_pipeline_of("svogi_radiance_reduced_write"),
        radiance_leaf_parent_injection = res.compute_pipeline_of("svogi_radiance_leaf_parent_injection"),
        radiance_propagation = res.compute_pipeline_of("svogi_radiance_propagation"),
    }
end

-- The graphics pipelines. The constructions rasterize without attachments; the tree draws draw the cubes' edges, or their
-- faces in the solid styles, onto the target.
local function make_graphics_pipelines(parameters: wbe.SVORecipeParams, target: voxel.Target): {string:res.Resource}
    local function construction_pipeline(key: string): res.Resource
        return res.graphics_pipeline(key, { pipeline = key })
    end
    local function overlay_pipeline(key: string, topology: wbe.PrimitiveTopologyVK): res.Resource
        return res.graphics_pipeline(key, {
            pipeline = key,
            color_formats = { target.color_format },
            depth_format = target.depth_format,
            primitive_topology = topology,
        })
    end
    return {
        static_construction = construction_pipeline(parameters.shader_prefix .. "_build_static_mesh_pipeline"),
        dynamic_construction = construction_pipeline(parameters.dynamic_shader_prefix .. "_build_static_mesh_pipeline"),
        -- The tree draw's branches, in the order the application selects them: the VoxelDebugDrawStyle, plus two in the
        -- occupancy view and four in the radiance view.
        tree_draw_wireframe = overlay_pipeline("svo_debug_draw_pipeline", "LINE_LIST"),
        tree_draw_solid = overlay_pipeline("svo_debug_draw_solid_pipeline", "TRIANGLE_LIST"),
        tree_draw_wireframe_occupancy = overlay_pipeline("svo_debug_draw_occupancy_pipeline", "LINE_LIST"),
        tree_draw_solid_occupancy = overlay_pipeline("svo_debug_draw_solid_occupancy_pipeline", "TRIANGLE_LIST"),
        tree_draw_wireframe_radiance = overlay_pipeline("svo_debug_draw_radiance_pipeline", "LINE_LIST"),
        tree_draw_solid_radiance = overlay_pipeline("svo_debug_draw_solid_radiance_pipeline", "TRIANGLE_LIST"),
        pre_deferred_debug_draw = overlay_pipeline("svo_pre_deferred_debug_draw_pipeline", "LINE_LIST"),
    }
end

-- A single-dispatch compute task on compute_1, bound to the named buffers.
local function compute(builder: Builder, task_name: string, pipeline: res.Resource,
    group_count_x: integer, names: {string}): task.Task
    local params: task.RTParamsRunComputePipelineVK =
        { pipeline = pipeline, group_count_x = group_count_x, queue_family = "compute_1" }
    return task.compute(params, { name = task_name, bindings = bind_named(builder, names) })
end

-- A construction pass rasterizing one part of a mesh into the SVO.
local function construction(builder: Builder, task_name: string, mesh: res.Resource, pipeline: res.Resource,
    mesh_part: wbe.MeshPartVK, transform: res.Resource, load_existing: boolean): task.Task
    local load_op: wbe.AttachmentLoadOpVK = load_existing and "load" or "clear"
    local params: task.RTParamsGraphicsDrawMeshVK = {
        mesh = mesh,
        pipeline = { default = pipeline },
        parts = { mesh_part },
        transform = transform,
        rend_extent = builder.extent,
        color_load_op = load_op,
        depth_load_op = load_op,
    }
    return task.draw_mesh(params, { name = task_name, bindings = bind_named(builder, CONSTRUCTION) })
end

-- The deferred construction after rasterization. Rasterization allocates depth one's children; every propagation round
-- publishes one further level, and an extra retry consumes leaf occupancy and drains the remaining deferred entries.
local function deferred_construction(builder: Builder, task_name: string, is_dynamic: boolean): task.Task
    local parameters = builder.parameters
    local pipelines = builder.compute_pipelines
    local ping = is_dynamic and pipelines.dynamic_ping or pipelines.static_ping
    local pong = is_dynamic and pipelines.dynamic_pong or pipelines.static_pong
    if builder.pass_published then
        local publication = is_dynamic and pipelines.dynamic_publication or pipelines.static_publication
        local publication_group_count =
            is_dynamic and parameters.dynamic_publication_group_count or parameters.static_publication_group_count
        local dispatches: {task.RTParamsComputeDispatchVK} = {}
        for iteration = 0, parameters.max_depth - 1 do
            local write_pong = iteration % 2 == 0
            dispatches[#dispatches + 1] = {
                pipeline = write_pong and pipelines.reset_ping or pipelines.reset_pong,
            }
            dispatches[#dispatches + 1] = { pipeline = write_pong and ping or pong, group_count_x = parameters.deferred_dispatch_group_count }
            dispatches[#dispatches + 1] = { pipeline = publication, group_count_x = publication_group_count }
        end
        local params: task.RTParamsRunComputePipelinesSequentialVK = { dispatches = dispatches, queue_family = "compute_1" }
        return task.compute_sequential(params, { name = task_name, bindings = bind_named(builder, DEFERRED_CONSTRUCTION) })
    end
    -- A single raster pass can leave contenders at any depth; allow one retry per tree level.
    local params: task.RTParamsPingPongVK = {
        ping_pipeline = ping,
        pong_pipeline = pong,
        iterations = parameters.max_depth,
        group_count_x = parameters.deferred_dispatch_group_count,
        ping_prefix_pipeline = pipelines.reset_ping,
        pong_prefix_pipeline = pipelines.reset_pong,
        queue_family = "compute_1",
    }
    return task.ping_pong(params, { name = task_name, bindings = bind_named(builder, DEFERRED_CONSTRUCTION) })
end

-- An indexed indirect overlay drawn on the target's color and depth while its toggle is enabled.
local function overlay(builder: Builder, task_name: string, pipeline: res.Resource, indirect_buffer: res.Resource,
    names: {string}, toggle: wbe.RendRecipeToggleVK): task.Task
    local params: task.RTParamsRunGraphicsPipelineIndirectVK = {
        pipeline = pipeline,
        index_buffer = builder.buffers.svo_debug_draw_index_buffer,
        indirect_buffer = indirect_buffer,
        color_load_op = "load",
        depth_load_op = "load",
    }
    local overlay_task = task.draw_indirect(params, {
        name = task_name,
        bindings = bind_named(builder, names),
        toggle = toggle,
    })
    overlay_task:color_target(0, builder.color)
    overlay_task:depth_target(builder.depth)
    return overlay_task
end

-- The frame-begin barrier and the static scene, built once into the shared buffers unless the application rebuilds it
-- every frame (no trigger).
local function add_static_construction(builder: Builder)
    local parameters = builder.parameters
    local tasks = builder.tasks
    local static_build = parameters.static_build
    -- The frame-begin barrier orders this frame's SVO mutation after the previous frame's consumers.
    local barrier_params: task.RTParamsFullMemoryBarrierVK = { resource = builder.buffers.svo_info }
    tasks.frame_begin = task.full_memory_barrier(barrier_params, { name = "svo_frame_begin" })
    tasks.reset = compute(builder, "reset_svo", builder.compute_pipelines.reset, parameters.reset_group_count, CLEAR)
    tasks.reset.trigger = static_build
    local pipeline = builder.graphics_pipelines.static_construction
    tasks.build = construction(builder, "run_build_svo", builder.static_mesh, pipeline, "opaque", nil, false)
    tasks.build.trigger = static_build
    tasks.build_double_sided =
        construction(builder, "run_build_svo_double_sided", builder.static_mesh, pipeline, "double_sided", nil, false)
    tasks.build_double_sided.trigger = static_build
    tasks.static_publication = {}
    if builder.pass_published then
        local update_states = compute(builder, "update_svo_states", builder.compute_pipelines.static_publication,
            parameters.static_publication_group_count, PUBLICATION)
        update_states.trigger = static_build
        tasks.static_publication = { update_states }
    end
    tasks.static_deferred = deferred_construction(builder, "static_svo_deferred", false)
    tasks.static_deferred.trigger = static_build
end

-- The dynamic meshes, rebuilt every frame over the static scene, and the pre-deferred capture of the debug view.
local function add_dynamic_construction(builder: Builder)
    local parameters = builder.parameters
    local tasks = builder.tasks
    tasks.clear_dynamic = compute(builder, "clear_dynamic_svo", builder.compute_pipelines.clear_dynamic,
        parameters.dynamic_clear_group_count, CLEAR)
    tasks.dynamic = {}
    for index, id in ipairs({ "dynamic_svo", "dynamic_svo_second" }) do
        tasks.dynamic[index] = construction(builder, id, builder.dynamic_mesh, builder.graphics_pipelines.dynamic_construction,
            "opaque", builder.target.dynamic_mesh_transforms[index], true)
    end
    tasks.dynamic_publication = {}
    if builder.pass_published then
        tasks.dynamic_publication = { compute(builder, "publish_dynamic_svo", builder.compute_pipelines.dynamic_publication,
            parameters.dynamic_publication_group_count, PUBLICATION) }
    end
    tasks.capture_pre_deferred_debug = compute(builder, "capture_svo_pre_deferred_debug",
        builder.compute_pipelines.capture_pre_deferred_debug, parameters.deferred_dispatch_group_count, PRE_DEFERRED_CAPTURE)
    tasks.capture_pre_deferred_debug.toggle = builder.target.debug_view_toggles.pre_deferred_propagation
    tasks.dynamic_deferred = deferred_construction(builder, "run_build_svo_deferred", true)
end

-- SVOGI injection into the completed tree. The occupancy injection writes the leaves and their parents; propagation then
-- writes one level further up per dispatch, from the parents of the leaves' parents to the root's sectors. The radiance
-- injection stages the reflective shadow maps' flux after the radiance index reset, the sort groups the staged entries
-- by key, the reduction averages each leaf's entries into its reduced radiance, and the radiance propagation averages the
-- children up the tree as the occupancy propagation does.
local function add_svogi_injection(builder: Builder)
    local parameters = builder.parameters
    local buffers = builder.buffers
    local pipelines = builder.compute_pipelines
    local tasks = builder.tasks
    local occupancy_injection_params: task.RTParamsRunComputePipelineVK = {
        pipeline = pipelines.occupancy_injection,
        group_count_x = parameters.occupancy_injection_group_count_x,
        group_count_y = parameters.occupancy_injection_group_count_y,
        queue_family = "compute_1",
    }
    local occupancy_bindings = bind_named(builder, OCCUPANCY)
    occupancy_bindings.atlas = buffers.svogi_occupancy_buffer
    tasks.occupancy_injection = task.compute(occupancy_injection_params, {
        name = "inject_svogi_occupancy",
        bindings = occupancy_bindings,
    })
    local propagation_dispatches: {task.RTParamsComputeDispatchVK} = {}
    for child_depth = parameters.max_depth - 1, 2, -1 do
        propagation_dispatches[#propagation_dispatches + 1] = {
            pipeline = pipelines.occupancy_propagation,
            group_count_x = parameters.occupancy_propagation_group_count,
            push_constants = { child_depth = child_depth },
        }
    end
    local propagation_params: task.RTParamsRunComputePipelinesSequentialVK =
        { dispatches = propagation_dispatches, queue_family = "compute_1" }
    tasks.occupancy_propagation = task.compute_sequential(propagation_params, {
        name = "propagate_svogi_occupancy",
        bindings = occupancy_bindings,
    })
    -- The radiance index buffer is the radiance sort's key buffer, so the reset, the injection, and the sort share it. It
    -- is a GPU vector, whose element byte size shares the deferred lists' count element; the pong list's count reset
    -- clears it.
    local radiance_sort_buffers = sort.radix_sort_buffers({
        name = "svogi_radiance_sort",
        max_element_count = (parameters.buffer_sizes.radiance_index - GPU_VECTOR_HEADER_SIZE) // RADIANCE_INDEX_SIZE,
        key_type = "uint2",
    })
    buffers.svogi_radiance_index_buffer = radiance_sort_buffers.keys
    local reset_radiance_index_params: task.RTParamsRunComputePipelineVK =
        { pipeline = pipelines.reset_ping, queue_family = "compute_1" }
    tasks.reset_radiance_index = task.compute(reset_radiance_index_params, {
        name = "reset_svogi_radiance_index",
        bindings = { svo_deferred_list_pong = buffers.svogi_radiance_index_buffer },
    })
    local radiance_bindings = bind_named(builder, { "spot_light_infos", "svo_info", "svo_leaf_buffer", "svo_node_buffer" })
    radiance_bindings.index_buffer = buffers.svogi_radiance_index_buffer
    radiance_bindings.staged_buffer = buffers.svogi_radiance_staged_buffer
    -- The slots and the shadow sampler belong to the enclosing graph, so the subgraph reaches them through ports.
    radiance_bindings.shadow_sampler = res.port("shadow_sampler")
    for slot in pairs(builder.target.rsm_slots) do
        radiance_bindings[slot] = res.port(slot)
    end
    tasks.radiance_injection = task.compute({
        pipeline = pipelines.radiance_injection,
        group_count_x = parameters.radiance_injection_group_count,
        group_count_y = parameters.radiance_injection_group_count,
        queue_family = "compute_1",
    }, { name = "inject_svogi_radiance", bindings = radiance_bindings })
    -- The (key, entry) pairs sorted by key alone, which groups every subvoxel's samples and carries each entry as its key's
    -- payload. The injection appends from every workgroup, so a first dispatch writes the sort's local sort count from the
    -- GPU vector's count, which drives the indirect dispatches.
    local radiance_sort_dispatches: {task.RTParamsComputeDispatchVK} = {
        { pipeline = pipelines.radiance_sort_prepare, bindings = { keys = radiance_sort_buffers.keys } },
    }
    for _, dispatch in ipairs(sort.radix_sort_dispatches(radiance_sort_buffers, { begin_bit = 32 })) do
        radiance_sort_dispatches[#radiance_sort_dispatches + 1] = dispatch
    end
    local radiance_sort_params: task.RTParamsRunComputePipelinesSequentialVK =
        { dispatches = radiance_sort_dispatches, queue_family = "compute_1" }
    tasks.radiance_sort = task.compute_sequential(radiance_sort_params, { name = "sort_svogi_radiance" })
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
    local reduction_bindings = bind_named(builder, OCCUPANCY)
    reduction_bindings.reduced_radiance = buffers.svo_reduced_radiance_buffer
    local reduction_dispatches: {task.RTParamsComputeDispatchVK} = {
        {
            pipeline = pipelines.radiance_clear,
            group_count_x = parameters.occupancy_injection_group_count_x,
            group_count_y = parameters.occupancy_injection_group_count_y,
        },
        {
            pipeline = pipelines.radiance_gather,
            group_count_x = pair_group_count,
            bindings = {
                keys = buffers.svogi_radiance_index_buffer,
                staged_buffer = buffers.svogi_radiance_staged_buffer,
                scan_buffer = buffers.svogi_radiance_scan_buffer,
            },
        },
    }
    for _, dispatch in ipairs(large_prefix_scan.dispatches(buffers.svogi_radiance_scan_buffer, radiance_scan_buffers,
        "segmented")) do
        reduction_dispatches[#reduction_dispatches + 1] = dispatch
    end
    reduction_dispatches[#reduction_dispatches + 1] = {
        pipeline = pipelines.radiance_reduced_write,
        group_count_x = pair_group_count,
        bindings = { keys = buffers.svogi_radiance_index_buffer, scan_buffer = buffers.svogi_radiance_scan_buffer },
    }
    local reduction_params: task.RTParamsRunComputePipelinesSequentialVK =
        { dispatches = reduction_dispatches, queue_family = "compute_1" }
    tasks.radiance_reduction = task.compute_sequential(reduction_params, {
        name = "reduce_svogi_radiance",
        bindings = reduction_bindings,
    })
    -- The leaves' parents average their occupied leaves, one invocation per leaf block over the occupancy injection's rows,
    -- and every further level its children with children, as the occupancy propagation does.
    local radiance_propagation_dispatches: {task.RTParamsComputeDispatchVK} = {
        {
            pipeline = pipelines.radiance_leaf_parent_injection,
            group_count_x = ceil_div(parameters.occupancy_injection_group_count_x, LEAVES_PER_BLOCK),
            group_count_y = parameters.occupancy_injection_group_count_y,
        },
    }
    for child_depth = parameters.max_depth - 1, 2, -1 do
        radiance_propagation_dispatches[#radiance_propagation_dispatches + 1] = {
            pipeline = pipelines.radiance_propagation,
            group_count_x = parameters.occupancy_propagation_group_count,
            push_constants = { child_depth = child_depth },
        }
    end
    local radiance_propagation_params: task.RTParamsRunComputePipelinesSequentialVK =
        { dispatches = radiance_propagation_dispatches, queue_family = "compute_1" }
    tasks.radiance_propagation = task.compute_sequential(radiance_propagation_params, {
        name = "propagate_svogi_radiance",
        bindings = reduction_bindings,
    })
end

-- The debug views: the post-construction tree, drawn by the post-SVO-build, occupancy, and radiance views, and the
-- pre-deferred propagation view.
local function add_debug_views(builder: Builder)
    local buffers = builder.buffers
    local pipelines = builder.graphics_pipelines
    local toggles = builder.target.debug_view_toggles
    local tasks = builder.tasks
    tasks.setup_debug_draw = compute(builder, "setup_svo_debug_draw", builder.compute_pipelines.setup_debug_draw, 1,
        DEBUG_DRAW_SETUP)
    -- The post-construction view's nodes at the depth svo_debug_draw_settings selects; the setup writes the root's sectors.
    tasks.find_debug_draw_nodes = compute(builder, "find_svo_debug_draw_nodes", builder.compute_pipelines.find_debug_draw_nodes,
        builder.parameters.debug_draw_node_search_group_count, DEBUG_DRAW_FIND_NODES)
    tasks.find_debug_draw_nodes.toggle = toggles.tree_view
    -- One multiplexer of every style and coloring, whose branches share the indirect command and the targets. The solid
    -- styles index the cube's faces.
    local tree_draw_branches: {task.Task} = {}
    for _, branch in ipairs({
        { pipeline = pipelines.tree_draw_wireframe, index_buffer = buffers.svo_debug_draw_index_buffer },
        { pipeline = pipelines.tree_draw_solid, index_buffer = buffers.svo_debug_draw_solid_index_buffer },
        { pipeline = pipelines.tree_draw_wireframe_occupancy, index_buffer = buffers.svo_debug_draw_index_buffer },
        { pipeline = pipelines.tree_draw_solid_occupancy, index_buffer = buffers.svo_debug_draw_solid_index_buffer },
        { pipeline = pipelines.tree_draw_wireframe_radiance, index_buffer = buffers.svo_debug_draw_index_buffer },
        { pipeline = pipelines.tree_draw_solid_radiance, index_buffer = buffers.svo_debug_draw_solid_index_buffer },
    }) do
        local params: task.RTParamsRunGraphicsPipelineIndirectVK = {
            pipeline = branch.pipeline,
            index_buffer = branch.index_buffer,
            indirect_buffer = buffers.svo_debug_draw_indirect_buffer,
            color_load_op = "load",
            depth_load_op = "load",
        }
        tree_draw_branches[#tree_draw_branches + 1] = task.draw_indirect(params, { name = "tree_draw_" .. #tree_draw_branches })
            :color_target(0, builder.color):depth_target(builder.depth)
    end
    -- The occupancy branches also read the occupancy, and the radiance branches the reduced radiance.
    tasks.debug_draw = task.multiplex({
        name = "run_svo_debug_draw",
        branches = tree_draw_branches,
        select = toggles.tree_draw,
        bindings = bind_named(builder, TREE_DRAW),
        toggle = toggles.tree_view,
    })
    tasks.pre_deferred_debug_draw = overlay(builder, "run_svo_pre_deferred_debug_draw", pipelines.pre_deferred_debug_draw,
        buffers.svo_pre_deferred_debug_draw_indirect_buffer, PRE_DEFERRED_DRAW, toggles.pre_deferred_propagation)
end

-- The tasks of every part, concatenated in order.
local function sequence(...: {task.Task}): {task.Task}
    local result: {task.Task} = {}
    for _, part in ipairs({ ... }) do
        for _, overlay_task in ipairs(part) do
            result[#result + 1] = overlay_task
        end
    end
    return result
end

-- Every task using a buffer, in execution order; the publication passes of the pass-published implementation take their
-- place in the chains of the buffers they publish. The injection reads the completed tree; it reaches the graphics queue
-- through the overlays that follow it.
local function connect_tasks(builder: Builder)
    local buffers = builder.buffers
    local tasks = builder.tasks
    local injection = { tasks.occupancy_injection, tasks.occupancy_propagation, tasks.radiance_injection,
        tasks.radiance_reduction, tasks.radiance_propagation }
    -- The static rasterization, then the static deferred construction and the dynamic rasterization, which the publication
    -- passes follow.
    local static_rasterization = { tasks.reset, tasks.build, tasks.build_double_sided }
    local deferred_and_dynamic = { tasks.static_deferred, tasks.clear_dynamic, tasks.dynamic[1], tasks.dynamic[2] }
    graph.chain(buffers.svo_info, { tasks.frame_begin, tasks.reset })
    graph.chain(buffers.svo_info, sequence(static_rasterization, tasks.static_publication, deferred_and_dynamic,
        tasks.dynamic_publication, { tasks.capture_pre_deferred_debug, tasks.dynamic_deferred }, injection,
        { tasks.setup_debug_draw, tasks.find_debug_draw_nodes, tasks.debug_draw }))
    graph.chain(buffers.svo_node_buffer, sequence(static_rasterization, tasks.static_publication, deferred_and_dynamic,
        tasks.dynamic_publication, { tasks.dynamic_deferred }, injection,
        { tasks.setup_debug_draw, tasks.find_debug_draw_nodes, tasks.debug_draw, tasks.pre_deferred_debug_draw }))
    graph.chain(buffers.svo_leaf_buffer, sequence({
        tasks.build,
        tasks.build_double_sided,
        tasks.static_deferred,
        tasks.dynamic[1],
        tasks.dynamic[2],
        tasks.dynamic_deferred,
    }, injection, { tasks.find_debug_draw_nodes, tasks.debug_draw, tasks.pre_deferred_debug_draw }))
    graph.chain(buffers.svo_deferred_list_ping, {
        tasks.reset,
        tasks.build,
        tasks.build_double_sided,
        tasks.static_deferred,
        tasks.clear_dynamic,
        tasks.dynamic[1],
        tasks.dynamic[2],
        tasks.capture_pre_deferred_debug,
        tasks.dynamic_deferred,
    })
    graph.chain(buffers.svo_deferred_list_pong, { tasks.reset, tasks.static_deferred, tasks.clear_dynamic, tasks.dynamic_deferred })
    graph.chain({ buffers.svo_pre_deferred_debug_info_buffer, buffers.svo_pre_deferred_debug_list_buffer,
        buffers.svo_pre_deferred_debug_draw_indirect_buffer }, { tasks.capture_pre_deferred_debug, tasks.pre_deferred_debug_draw })
    graph.chain({ buffers.svo_debug_draw_indirect_buffer, buffers.svo_debug_draw_node_list },
        { tasks.setup_debug_draw, tasks.find_debug_draw_nodes, tasks.debug_draw })
    -- The occupancy view reads the propagated occupancy.
    graph.chain(buffers.svogi_occupancy_buffer, { tasks.occupancy_injection, tasks.occupancy_propagation, tasks.debug_draw })
    graph.chain(buffers.svogi_radiance_index_buffer,
        { tasks.reset_radiance_index, tasks.radiance_injection, tasks.radiance_sort, tasks.radiance_reduction })
    graph.chain(buffers.svogi_radiance_staged_buffer, { tasks.radiance_injection, tasks.radiance_reduction })
    -- The radiance view reads the propagated radiance.
    graph.chain(buffers.svo_reduced_radiance_buffer, { tasks.radiance_reduction, tasks.radiance_propagation, tasks.debug_draw })
    -- The overlays draw in this order.
    graph.chain({ builder.color, builder.depth }, { tasks.debug_draw, tasks.pre_deferred_debug_draw })
end

-- The SVO as a subgraph task named name, whose overlays draw on its `color` and `depth` ports, bound to the target's.
function voxel_svo.subgraph(name: string, parameters: wbe.SVORecipeParams, target: voxel.Target): task.Task
    local pass_published = is_pass_published(parameters)
    local buffers = create_buffers(parameters)
    local color = res.port("color")
    local depth = res.port("depth")
    local static_mesh = res.mesh("static_mesh")
    local dynamic_mesh = res.mesh("dynamic_mesh")
    local builder: Builder = {
        parameters = parameters,
        target = target,
        pass_published = pass_published,
        buffers = buffers,
        color = color,
        depth = depth,
        static_mesh = static_mesh,
        dynamic_mesh = dynamic_mesh,
        compute_pipelines = make_compute_pipelines(parameters),
        graphics_pipelines = make_graphics_pipelines(parameters, target),
        extent = { width = parameters.extent, height = parameters.extent },
        tasks = {},
    }
    add_static_construction(builder)
    add_dynamic_construction(builder)
    add_svogi_injection(builder)
    add_debug_views(builder)
    connect_tasks(builder)
    local ports: {string:res.Resource} = {
        color = target.color_target,
        depth = target.depth_target,
        shadow_sampler = target.shadow_sampler,
    }
    for slot, resource in pairs(target.rsm_slots) do
        ports[slot] = resource
    end
    local tasks = builder.tasks
    return task.subgraph({
        name = name,
        tasks = sequence({ tasks.frame_begin, tasks.reset, tasks.build, tasks.build_double_sided }, tasks.static_publication,
            { tasks.static_deferred, tasks.clear_dynamic }, tasks.dynamic, tasks.dynamic_publication, {
                tasks.capture_pre_deferred_debug,
                tasks.dynamic_deferred,
                tasks.occupancy_injection,
                tasks.occupancy_propagation,
                tasks.reset_radiance_index,
                tasks.radiance_injection,
                tasks.radiance_sort,
                tasks.radiance_reduction,
                tasks.radiance_propagation,
                tasks.setup_debug_draw,
                tasks.find_debug_draw_nodes,
                tasks.debug_draw,
                tasks.pre_deferred_debug_draw,
            }),
        ports = ports,
    })
end

return voxel_svo
