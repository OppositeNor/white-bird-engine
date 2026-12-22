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

-- The deferred PBR test's render graph: per-light shadow and reflective shadow maps, a G-buffer, direct and indirect
-- lighting, post-processing, bloom, presentation, and overlays. See ApplicationVulkanDeferredPBRTest in
-- tests/executable/function/render/deferred_test/.
--
-- The application's bindings import every pass it builds in C++ as a task (the acceleration structure build, the frame
-- sequence acquisition, and ImGui), its buffers, its acceleration structure, and its dynamic mesh entities. The recipe
-- registers the meshes its draws import ("static_mesh" and "dynamic_mesh", from the descriptions in the context), its own
-- pipelines, and the billboard texture.
-- The bindings supply a wbe.DeferredRecipeContext, whose voxel and post_processing entries are the RecipeFeatureParams-
-- derived parameters of the feature modules it selects: a VoxelFeature and a PostProcessingFeature. Each render graph
-- definition sets the wbe.DeferredRecipeParameters.

local type wbe = require("wbe")
local type voxel = require("rend_graph_utils.features.voxel")
local math_utils = require("utils.math")
local res = require("rend_graph_utils.res")
local task = require("rend_graph_utils.task")
local graph = require("rend_graph_utils.graph")

local ceil_div = math_utils.ceil_div


-- VK_REMAINING_MIP_LEVELS: a view of every mip level from the base level on.
local REMAINING_MIP_LEVELS = 4294967295
-- One workgroup per 16x16 tile of the lit images, which have the swap chain extent.
local SCREEN_TILE_SIZE = 16
-- One invocation per shadow-map line in the summed-area-table passes.
local SUMMED_AREA_TABLE_WORKGROUP_SIZE = 64
-- One workgroup per 16x16 tile of the bloom images.
local BLOOM_TILE_SIZE = 16

local record VoxelFeature
    add_tasks: function(g: graph.Builder, parameters: any, target: voxel.Target)
end

local record PostProcessingTarget
    color_view: res.Resource
    width: integer
    height: integer
end

local record PostProcessingFeature
    add_tasks: function(g: graph.Builder, parameters: any, target: PostProcessingTarget)
end

local function light_id(base: string, light_data: integer): string
    return base .. "_" .. light_data
end

local CLEAR_BLACK: wbe.RTParamsClearValueVK = { color = { 0.0, 0.0, 0.0, 0.0 } }
local CLEAR_DEPTH: wbe.RTParamsClearValueVK = { depth = 0.0 }
-- The moments clear to the farthest depth, so unrendered texels never shadow.
local CLEAR_MOMENTS: wbe.RTParamsClearValueVK = { color = { 1.0, 1.0, 0.0, 0.0 } }

local record ShadowMap
    color: res.Resource
    normal: res.Resource
    moments: res.Resource
    filtered: res.Resource
end

local record GBuffer
    albedo: res.Resource
    normal: res.Resource
    rma: res.Resource
    depth: res.Resource
end

local function graphics(key: string, pipeline_key: string, color_formats: {wbe.ImageFormatVK},
    depth_format?: wbe.ImageFormatVK): res.Resource
    return res.graphics_pipeline(key, {
        pipeline = pipeline_key,
        color_formats = color_formats,
        depth_format = depth_format,
    })
end

-- The reflective-shadow-map resources of every slot of the lighting shaders' lights[] array, by task-local id; slots past
-- the light count reuse light zero, so that every reflected descriptor binds. Only mip level zero of the moments is loaded,
-- so the mip-chain slot binds the base moments view, which the summed-area-table graph orders without a mip generation pass.
local function rsm_slot_resources(shadows: {ShadowMap}, slot_count: integer): {string:res.Resource}
    local slots: {string:res.Resource} = {}
    for slot = 0, slot_count - 1 do
        local shadow = shadows[slot + 1] or shadows[1]
        slots["shadow_moments_sampled[" .. slot .. "]"] = shadow.moments
        slots["shadowmap_color[" .. slot .. "]"] = shadow.color
        slots["rsm_normal[" .. slot .. "]"] = shadow.normal
    end
    return slots
end

local function view(name: string, usage: wbe.RendResPrimaryUsageVK, format: wbe.ImageFormatVK,
    extent?: wbe.RendExtent2DParamsVK, additional_usage?: {wbe.ImageUsageFlagVK}): res.Resource
    return res.image({
        name = name,
        usage = usage,
        format = format,
        extent = extent,
        additional_usage = additional_usage,
    }):view()
end

local function add_shadow_filtering(g: graph.Builder, light: integer, shadow: wbe.RendExtent2DParamsVK,
    format: wbe.ImageFormatVK, mip_levels: integer, summed_area_table: boolean, image: res.Resource,
    moments: res.Resource): res.Resource
    if summed_area_table then
        local sat = view(light_id("shadow_sat", light), "image_read_write", format, shadow)
        g:add_task(task.compute_sequential({
            queue_family = "compute_1",
            dispatches = {
                {
                    pipeline = res.compute_pipeline_of("shadow_moments_summed_area_table_horizontal_shader"),
                    group_count_x = ceil_div(shadow.height, SUMMED_AREA_TABLE_WORKGROUP_SIZE)
                },
                {
                    pipeline = res.compute_pipeline_of("shadow_moments_summed_area_table_vertical_shader"),
                    group_count_x = ceil_div(shadow.width, SUMMED_AREA_TABLE_WORKGROUP_SIZE)
                },
            },
        }, {
                name = light_id("build_shadow_sat", light),
                bindings = {
                    shadow_moments = moments,
                    shadow_sat_horizontal = view(light_id("shadow_sat_horizontal", light), "image_read_write", format, shadow),
                    shadow_sat = sat,
                },
            }))
        return sat
    else
        local sampled = image:view({
            name = light_id("shadow_moments_sampled", light),
            mip_level_count = REMAINING_MIP_LEVELS,
        })
        local params: task.RTParamsGenerateMipmapsVK = {
            source_view = moments,
            mip_chain_view = sampled,
            base_extent = shadow,
            mipmap_level_count = mip_levels,
            format = format,
        }
        g:add_task(task.generate_mipmaps(params, { name = light_id("generate_shadow_mipmaps", light) }))
        return sampled
    end
end

-- Mesh draws. The double-sided and dynamic passes load what the previous pass of their targets wrote.
local function add_mesh_draws(g: graph.Builder, context: wbe.DeferredRecipeContext, summed_area_table: boolean,
    static_mesh: res.Resource, dynamic_mesh: res.Resource, dynamic_transforms: {res.Resource}): {ShadowMap}, GBuffer
    if #dynamic_transforms ~= 2 then
        error("deferred: the dynamic mesh draws two entities, but " .. #dynamic_transforms .. " are supplied.")
    end
    local formats = context.formats
    local shadow_formats = { formats.rsm_flux, formats.rsm_normal, formats.shadow_moments }
    local shadow_opaque = graphics("deferred_shadow_opaque", "rsm_spot", shadow_formats, formats.shadowmap_depth)
    local shadow_double_sided = graphics("deferred_shadow_double_sided", "rsm_spot_opaque_double_sided", shadow_formats,
            formats.shadowmap_depth)
    local shadow_dynamic = graphics("deferred_shadow_dynamic", "rsm_spot_dynamic", shadow_formats, formats.shadowmap_depth)
    local shadow_extent: wbe.RendExtent2DParamsVK = { width = context.shadow_extent.width, height = context.shadow_extent.height }
    local shadows: {ShadowMap} = {}
    for light = 0, context.spot_light_count - 1 do
        local shadow_color = view(light_id("shadowmap_color", light), "image_rend_target", formats.rsm_flux, shadow_extent)
        local rsm_normal = view(light_id("rsm_normal", light), "image_rend_target", formats.rsm_normal, shadow_extent)
        local shadow_depth = view(light_id("shadowmap_depth", light), "image_depth_target", formats.shadowmap_depth, shadow_extent)
        local moments_image = res.image({
            name = light_id("shadow_moments", light),
            usage = "image_rend_target",
            format = formats.shadow_moments,
            extent = shadow_extent,
            additional_usage = { "transfer_src", "transfer_dst" },
            mip_levels = context.shadow_mipmap_level_count,
        })
        local shadow_moments = moments_image:view()
        local clear_values = { CLEAR_BLACK, CLEAR_BLACK, CLEAR_MOMENTS, CLEAR_DEPTH }
        local light_bindings: {string:res.Resource} = {
            shadow_light_info = res.import(light_id("shadow_light_info", light)),
        }

        -- Shadowmap task
        g:add_task(task.draw_mesh({
            mesh = static_mesh,
            pipeline = { default = shadow_opaque },
            parts = { "opaque" },
            rend_extent = shadow_extent,
            clear_values = clear_values,
            color_load_op = "clear",
            depth_load_op = "clear",
        }, { name = light_id("run_shadow_opaque", light), bindings = light_bindings }):depth_target(shadow_depth)
            :color_target(0, shadow_color)
            :color_target(1, rsm_normal)
            :color_target(2, shadow_moments))

        -- Double sided shadow
        g:add_task(task.draw_mesh({
            mesh = static_mesh,
            pipeline = { default = shadow_double_sided },
            parts = { "double_sided" },
            rend_extent = shadow_extent,
            clear_values = clear_values,
            color_load_op = "load",
            depth_load_op = "load",
        }, { name = light_id("run_shadow_double_sided", light), bindings = light_bindings }):depth_target(shadow_depth)
            :color_target(0, shadow_color)
            :color_target(1, rsm_normal)
            :color_target(2, shadow_moments))

        -- Shadow for dynamic objects
        g:add_task(task.draw_mesh({
            mesh = dynamic_mesh,
            pipeline = { default = shadow_dynamic },
            parts = { "opaque" },
            transform = dynamic_transforms[1],
            rend_extent = shadow_extent,
            clear_values = {},
            color_load_op = "load",
            depth_load_op = "load",
        }, { name = light_id("dynamic_shadow", light), bindings = light_bindings }):depth_target(shadow_depth)
            :color_target(0, shadow_color)
            :color_target(1, rsm_normal)
            :color_target(2, shadow_moments))
        g:add_task(task.draw_mesh({
            mesh = dynamic_mesh,
            pipeline = { default = shadow_dynamic },
            parts = { "opaque" },
            transform = dynamic_transforms[2],
            rend_extent = shadow_extent,
            clear_values = {},
            color_load_op = "load",
            depth_load_op = "load",
        }, { name = light_id("dynamic_shadow_second", light), bindings = light_bindings }):depth_target(shadow_depth)
            :color_target(0, shadow_color)
            :color_target(1, rsm_normal)
            :color_target(2, shadow_moments))
        shadows[light + 1] = {
            color = shadow_color,
            normal = rsm_normal,
            moments = shadow_moments,
            filtered = add_shadow_filtering(g, light, shadow_extent, formats.shadow_moments,
                context.shadow_mipmap_level_count, summed_area_table, moments_image, shadow_moments),
        }
    end

    local gbuffer: GBuffer = {
        albedo = view("gbuffer_albedo", "image_rend_target", formats.gbuffer_albedo),
        normal = view("gbuffer_normal", "image_rend_target", formats.gbuffer_normal),
        rma = view("gbuffer_rma", "image_rend_target", formats.gbuffer_rma),
        depth = view("gbuffer_depth", "image_depth_target", formats.gbuffer_depth),
    }
    local gbuffer_formats = { formats.gbuffer_albedo, formats.gbuffer_normal, formats.gbuffer_rma }
    local gbuffer_opaque = graphics("deferred_gbuffer_opaque", "deferred_gbuffer", gbuffer_formats, formats.gbuffer_depth)
    local gbuffer_double_sided = graphics("deferred_gbuffer_double_sided", "deferred_gbuffer_opaque_double_sided",
            gbuffer_formats, formats.gbuffer_depth)
    local gbuffer_dynamic = graphics("deferred_gbuffer_dynamic", "deferred_gbuffer_dynamic", gbuffer_formats,
            formats.gbuffer_depth)
    local gbuffer_clear_values = { CLEAR_BLACK, CLEAR_BLACK, CLEAR_BLACK, CLEAR_DEPTH }
    local function gbuffer_options(name: string): task.TaskOptions
        return { name = name, bindings = { gbuffer_camera_info = res.import("gbuffer_camera_info") } }
    end

    g:add_task(task.draw_mesh({
        mesh = static_mesh,
        pipeline = { default = gbuffer_opaque },
        parts = { "opaque" },
        clear_values = gbuffer_clear_values,
        color_load_op = "clear",
        depth_load_op = "clear",
    }, gbuffer_options("run_gbuffer"))
        :depth_target(gbuffer.depth)
        :color_target(0, gbuffer.albedo)
        :color_target(1, gbuffer.normal)
        :color_target(2, gbuffer.rma))

    g:add_task(task.draw_mesh({
        mesh = static_mesh,
        pipeline = { default = gbuffer_double_sided },
        parts = { "double_sided" },
        clear_values = gbuffer_clear_values,
        color_load_op = "load",
        depth_load_op = "load",
    }, gbuffer_options("run_gbuffer_double_sided"))
        :depth_target(gbuffer.depth)
        :color_target(0, gbuffer.albedo)
        :color_target(1, gbuffer.normal)
        :color_target(2, gbuffer.rma))

    g:add_task(task.draw_mesh({
        mesh = dynamic_mesh,
        pipeline = { default = gbuffer_dynamic },
        parts = { "opaque" },
        transform = dynamic_transforms[1],
        clear_values = {},
        color_load_op = "load",
        depth_load_op = "load",
    }, gbuffer_options("dynamic_gbuffer"))
        :depth_target(gbuffer.depth)
        :color_target(0, gbuffer.albedo)
        :color_target(1, gbuffer.normal)
        :color_target(2, gbuffer.rma))

    g:add_task(task.draw_mesh({
        mesh = dynamic_mesh,
        pipeline = { default = gbuffer_dynamic },
        parts = { "opaque" },
        transform = dynamic_transforms[2],
        clear_values = {},
        color_load_op = "load",
        depth_load_op = "load",
    }, gbuffer_options("dynamic_gbuffer_second"))
        :depth_target(gbuffer.depth)
        :color_target(0, gbuffer.albedo)
        :color_target(1, gbuffer.normal)
        :color_target(2, gbuffer.rma))
    return shadows, gbuffer
end

local function add_lighting(g: graph.Builder, context: wbe.DeferredRecipeContext, summed_area_table: boolean,
    gbuffer: GBuffer, shadows: {ShadowMap}, rsm_slots: {string:res.Resource}, shadow_sampler: res.Resource): res.Resource
    local screen = context.swap_chain_extent
    local format = context.formats.lighting_output
    local direct_lighting = view("direct_lighting", "image_read_write", format)
    local indirect_lighting = view("indirect_lighting", "image_read_write", format)
    local result_image = view("result_image", "image_read_write", format)
    local gbuffer_sampler = res.clamp_to_edge_sampler({
        name = "gbuffer_sampler",
        min_filter = "nearest",
        mag_filter = "nearest",
    })
    local function lighting_bindings(output: string, image: res.Resource): {string:res.Resource}
        return {
            gbuffer_albedo = gbuffer.albedo,
            gbuffer_normal = gbuffer.normal,
            gbuffer_rma = gbuffer.rma,
            gbuffer_depth = gbuffer.depth,
            gbuffer_sampler = gbuffer_sampler,
            shadow_sampler = shadow_sampler,
            spot_light_infos = res.import("spot_light_infos"),
            composition_camera_info = res.import("composition_camera_info"),
            [output] = image,
        }
    end
    local direct_lighting_bindings = lighting_bindings("direct_lighting", direct_lighting)
    for slot = 0, context.max_spot_light_info_count - 1 do
        local shadow = shadows[slot + 1] or shadows[1]
        local suffix = "[" .. slot .. "]"
        direct_lighting_bindings["shadowmap_color" .. suffix] = shadow.color
        direct_lighting_bindings["rsm_normal" .. suffix] = shadow.normal
        if summed_area_table then
            direct_lighting_bindings["shadow_moments" .. suffix] = shadow.moments
            direct_lighting_bindings["shadow_sat" .. suffix] = shadow.filtered
        else
            direct_lighting_bindings["shadow_moments_sampled" .. suffix] = shadow.filtered
        end
    end
    local screen_tiles_x = ceil_div(screen.width, SCREEN_TILE_SIZE)
    local screen_tiles_y = ceil_div(screen.height, SCREEN_TILE_SIZE)
    g:add_task(task.compute({
        pipeline = summed_area_table and res.compute_pipeline_of("direct_lighting_shader", "summed_area_table_shadow_moments") or res.compute_pipeline_of("direct_lighting_shader"),
        group_count_x = screen_tiles_x,
        group_count_y = screen_tiles_y,
        queue_family = "compute_1",
    }, { name = "run_direct_lighting", bindings = direct_lighting_bindings }))
    -- Indirect lighting binds the reflective-shadow-map slots. It multiplexes the lit result and the voxel debug view,
    -- which the selection records while a voxel debug view is shown; the branches share its bindings.
    local indirect_lighting_bindings = lighting_bindings("indirect_lighting", indirect_lighting)
    for slot, resource in pairs(rsm_slots) do
        indirect_lighting_bindings[slot] = resource
    end
    -- TODO(8): Add an SVOGI indirect lighting pipeline as a third branch here: trace a few cones per pixel over the
    -- hemisphere of the G-buffer normal with cone_tracing() (TODO(7)), binding the occupancy and reduced radiance buffers
    -- the voxel_svo feature exports or imports, and select it with the multiplexer's select event.
    local branches: {task.Task} = {}
    for index, pipeline in ipairs({ res.compute_pipeline_of("indirect_lighting_rsm_shader"), res.compute_pipeline_of("indirect_lighting_rsm_shader", "voxel_debug_view") }) do
        local params: task.RTParamsRunComputePipelineVK =
            { pipeline = pipeline, group_count_x = screen_tiles_x, group_count_y = screen_tiles_y, queue_family = "compute_2" }
        branches[index] = task.compute(params, { name = "indirect_lighting_branch_" .. index })
    end
    g:add_task(task.multiplex({
        name = "run_indirect_lighting",
        branches = branches,
        select = context.voxel_debug_view_toggles.lighting,
        bindings = indirect_lighting_bindings,
    }))
    g:add_task(task.compute({
        pipeline = res.compute_pipeline_of("combine_lighting_shader"),
        group_count_x = screen_tiles_x,
        group_count_y = screen_tiles_y,
        queue_family = "compute_1",
    }, { name = "combine_lighting", bindings = {
            direct_lighting = direct_lighting,
            indirect_lighting = indirect_lighting,
            gbuffer_rma = gbuffer.rma,
            result_image = result_image,
        } }))
    return result_image
end

local function add_post_processing(g: graph.Builder, context: wbe.DeferredRecipeContext, result_image: res.Resource)
    local post_processing = context.post_processing as wbe.RecipeFeatureParams
    if post_processing == nil then
        return
    end
    local screen = context.swap_chain_extent
    local post_processing_feature = require(post_processing.module) as PostProcessingFeature
    post_processing_feature.add_tasks(g, post_processing,
        { color_view = result_image, width = screen.width, height = screen.height })
end

-- Bloom, presentation, and on-demand acquisition.
local function add_bloom_and_presentation(g: graph.Builder, context: wbe.DeferredRecipeContext, iterations: integer,
    result_image: res.Resource, swap_chain: res.Resource): res.Resource
    -- The readback buffer is sized for the initial swap chain.
    local bloom: wbe.RendExtent2DParamsVK = { width = context.bloom_extent.width, height = context.bloom_extent.height }
    local format = context.formats.lighting_output
    local bloom_ping = view("bloom_ping", "image_read_write", format, bloom, { "transfer_src" })
    local bloom_pong = view("bloom_pong", "image_read_write", format, bloom)
    local bloom_sampler = res.clamp_to_edge_sampler({ name = "bloom_sampler" })
    local frame_sequence = view("frame_sequence", "image_rend_target", context.swap_chain_format)
    local bloom_tiles_x = ceil_div(bloom.width, BLOOM_TILE_SIZE)
    local bloom_tiles_y = ceil_div(bloom.height, BLOOM_TILE_SIZE)
    g:add_task(task.compute({
        pipeline = res.compute_pipeline_of("bloom_shader_extract"),
        group_count_x = bloom_tiles_x,
        group_count_y = bloom_tiles_y,
        queue_family = "compute_1",
    }, { name = "extract_bloom", bindings = {
            result_image = result_image,
            bloom_sampler = bloom_sampler,
            bloom_ping = bloom_ping,
        } }))
    -- Starting from ping, even iterations blur ping into pong and odd iterations blur pong back into ping, so an even
    -- iteration count leaves the result in ping.
    g:add_task(task.ping_pong({
        ping_pipeline = res.compute_pipeline_of("kawase_blur_shader"),
        pong_pipeline = res.compute_pipeline_of("kawase_blur_shader", "write_ping"),
        iterations = iterations,
        group_count_x = bloom_tiles_x,
        group_count_y = bloom_tiles_y,
        queue_family = "compute_1",
    }, {
            name = "blur_bloom",
            bindings = {
                kawase_blur_ping = bloom_ping,
                kawase_blur_pong = bloom_pong,
                kawase_blur_sampler = bloom_sampler
            },
        }))
    local acquire_params: task.RTParamsCPUInFlightAcquireVK = {
        image_view = bloom_ping,
        event = context.bloom_image_event,
    }
    g:add_task(task.cpu_acquire_image(acquire_params, {
        name = "acquire_bloom",
        trigger = { event = context.bloom_acquire_event },
    }))
    local present_params: task.RTParamsRunGraphicsPipelineVK = {
        pipeline = graphics("present_post_processing", "present_post_processing", { context.swap_chain_format }),
        clear_values = {
            {
                color = { 0.0, 0.0, 0.0, 1.0 }
            }
        }
    }
    local present_bindings = {
        result_image = result_image,
        bloom_ping = bloom_ping,
        bloom_sampler = bloom_sampler,
    }
    g:add_task(task.draw(present_params, {
        name = "present_result_image",
        bindings = present_bindings
    }):color_target(0, swap_chain))
    g:add_task(task.draw(present_params, {
        name = "present_frame_sequence",
        bindings = present_bindings,
        trigger = { event = context.frame_sequence_event },
    }):color_target(0, frame_sequence))
    return frame_sequence
end

-- A billboard per light, drawn over the swap chain.
local function add_light_billboards(g: graph.Builder, context: wbe.DeferredRecipeContext,
    swap_chain: res.Resource, depth: res.Resource)
    local texture = res.registered_image("light_billboard_texture", { texture = "spot_light_billboard" })
    local sampler = res.clamp_to_edge_sampler({ name = "light_billboard_sampler" })
    local billboard_params: task.RTParamsRunGraphicsPipelineVK = {
        pipeline = graphics("deferred_light_billboard_pipeline", "billboard_face_camera_depth_tested_pipeline",
            { context.swap_chain_format }, context.formats.gbuffer_depth),
        color_load_op = "load",
        depth_load_op = "load",
        draw_vertex_count = 6,
    }
    for light = 0, context.spot_light_count - 1 do
        g:add_task(task.draw(billboard_params, {
            name = light_id("run_light_billboard", light),
            bindings = {
                gbuffer_camera_info = res.import("gbuffer_camera_info"),
                light_billboard_info = res.import(light_id("light_billboard_info", light)),
                light_billboard_texture = texture,
                light_billboard_sampler = sampler,
            },
        }):color_target(0, swap_chain):depth_target(depth))
    end
end

local exports = {}

function exports.build(context: wbe.DeferredRecipeContext, parameters: wbe.DeferredRecipeParameters): wbe.RendGraphRecipeVK
    local swap_chain = res.import("swap_chain")
    local dynamic_transforms: {res.Resource} = {}
    for index, id in ipairs(context.dynamic_mesh_entity_ids) do
        dynamic_transforms[index] = res.import(id):member(context.dynamic_mesh_transform_member)
    end
    local g = graph.new()
    if context.has_mesh_acceleration_structure then
        g:add_task(task.import("build_mesh_acceleration_structure")
            :bind("top_level_acceleration_structure", res.import("mesh_acceleration_structure"):member("top_level")))
    end
    local static_mesh = res.mesh("static_mesh", context.static_mesh)
    local dynamic_mesh = res.mesh("dynamic_mesh", context.dynamic_mesh)
    local shadows, gbuffer = add_mesh_draws(g, context, parameters.summed_area_table, static_mesh, dynamic_mesh, dynamic_transforms)
    local rsm_slots = rsm_slot_resources(shadows, context.max_spot_light_info_count)
    local shadow_sampler = res.clamp_to_edge_sampler({
        name = "shadow_sampler",
        min_lod = 0.0,
        max_lod = context.shadow_mipmap_level_count - 1.0,
    })
    local result_image = add_lighting(g, context, parameters.summed_area_table, gbuffer, shadows, rsm_slots, shadow_sampler)
    add_post_processing(g, context, result_image)
    local frame_sequence = add_bloom_and_presentation(g, context, parameters.bloom_blur_pass_count, result_image, swap_chain)
    g:add_task(task.import("acquire_frame_sequence"):bind("frame_sequence", frame_sequence))
    add_light_billboards(g, context, swap_chain, gbuffer.depth)

    local voxel_params = context.voxel as wbe.RecipeFeatureParams
    local voxel_feature = require(voxel_params.module) as VoxelFeature
    voxel_feature.add_tasks(g, voxel_params, {
        static_mesh = static_mesh,
        dynamic_mesh = dynamic_mesh,
        dynamic_mesh_transforms = dynamic_transforms,
        debug_view_toggles = context.voxel_debug_view_toggles,
        color_target = swap_chain,
        depth_target = gbuffer.depth,
        color_format = context.swap_chain_format,
        depth_format = context.formats.gbuffer_depth,
        rsm_slots = rsm_slots,
        shadow_sampler = shadow_sampler,
    })
    g:add_task(task.import("draw_imgui"))
    return g:build()
end

return exports
