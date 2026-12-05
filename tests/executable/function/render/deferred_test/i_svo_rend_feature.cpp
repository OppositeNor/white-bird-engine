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
#include "i_svo_rend_feature.hh"
#include "core/alloc/i_alloc.hh"
#include "core/data/data_value.hh"
#include "core/memory/reference_strong.hh"
#include "dynamic_mesh_rend_feature.hh"
#include "function/rend_vk/graphics_pipeline_compiler_vk.hh"
#include "function/rend_vk/mesh_resources_vk.hh"
#include "function/rend_vk/rend_graph_recipe_builder_vk.hh"
#include "function/rend_vk/rend_graph_recipe_params_vk.hh"
#include "function/rend_vk/renderer_vk.hh"
#include "function/rend_vk/ro_buffer_vk.hh"
#include "function/render/gpu_vector.hh"
#include "function/render/rend_resource_unit.hh"
#include "generated/serializables_sd.gen.hh"
#include "i_voxel_rend_feature.hh"
#include "svo_recipe_params.hh"
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

ISVORendFeature::ISVORendFeature(RendererVK* p_renderer,
    Ref<MeshResourcesVK> p_static_mesh_resources,
    const RUAABB3D& p_scene_bounds,
    std::string_view p_shader_prefix,
    std::string_view p_dynamic_shader_prefix,
    bool p_rebuild_static_every_frame)
    : renderer_vk(p_renderer), rend_context(nullptr), rend_alloc(nullptr),
      static_mesh_resources(std::move(p_static_mesh_resources)),
      svo_volume(VoxelVolume::enclose(p_scene_bounds, SVO_EXTENT)), rebuild_static_every_frame(p_rebuild_static_every_frame),
      shader_prefix(p_shader_prefix), dynamic_shader_prefix(p_dynamic_shader_prefix) {
    if (renderer_vk == nullptr || static_mesh_resources == MEM_NULL) {
        throw std::runtime_error("ISVORendFeature: renderer and scene are required.");
    }
    rend_context = renderer_vk->get_rend_context();
    rend_alloc = rend_context->alloc;
    create_resources();
}

void ISVORendFeature::create_resources() {
    // The construction writes the info as a storage buffer; the passes that only read it bind it as a uniform buffer.
    svo_info = rend_context->create_buffer(ROBufferVK::Builder().set_properties(
        sizeof(SVOInfo), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT));
    // The node buffer holds the static nodes followed by the dynamic nodes.
    svo_nodes = rend_context->create_buffer(
        ROBufferVK::Builder().set_properties(sizeof(SVONode), SVO_MAX_NODE_COUNT, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    // The leaf buffer holds the static leaves followed by the dynamic leaves.
    svo_leaves = rend_context->create_buffer(
        ROBufferVK::Builder().set_properties(sizeof(SVOLeaf), SVO_MAX_LEAVES_COUNT, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    svo_debug_draw_index_buffer = create_initialized_buffer(
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VOXEL_DEBUG_CUBE_INDICES.data(), sizeof(VOXEL_DEBUG_CUBE_INDICES));
    svo_debug_draw_solid_index_buffer = create_initialized_buffer(
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VOXEL_DEBUG_CUBE_SOLID_INDICES.data(), sizeof(VOXEL_DEBUG_CUBE_SOLID_INDICES));
    const VkDrawIndexedIndirectCommand init_debug_draw_command{
        .indexCount = VOXEL_DEBUG_CUBE_INDICES.size(),
        .instanceCount = 0,
        .firstIndex = 0,
        .vertexOffset = 0,
        .firstInstance = 0,
    };
    svo_debug_draw_indirect_buffer = create_initialized_buffer(
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, &init_debug_draw_command, sizeof(init_debug_draw_command));
    svo_pre_deferred_debug_draw_indirect_buffer = create_initialized_buffer(
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, &init_debug_draw_command, sizeof(init_debug_draw_command));
    const SVODebugDrawSettings init_debug_draw_settings{.depth = debug_depth, .style = static_cast<uint32_t>(debug_draw_style)};
    svo_debug_draw_settings =
        create_initialized_buffer(VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &init_debug_draw_settings, sizeof(init_debug_draw_settings));
    init();
}

void ISVORendFeature::init() {
    const SVOInfo init_svo_info{
        .origin = svo_volume.origin,
        .width = svo_volume.width,
        .max_depth = SVO_MAX_DEPTH,
        .node_count = 8,
        .leaves_count = 0,
        .data_count = 8,
        .max_deferred_task_count = SVO_MAX_DEFERRED_TASK_COUNT,
        .dynamic_node_count = 0,
        .dynamic_leaves_count = 0,
    };
    std::array<SVONode, 8> first_sectors{};
    for (uint32_t i = 0; i < first_sectors.size(); ++i) {
        first_sectors[i] = SVONode{
            .children_data = static_cast<uint32_t>(SVONode::ChildrenState::EMPTY) << 29U,
            .data_index = i,
            .parent_data = SVO_PARENT_ROOT_BIT | (1U << SVO_PARENT_DEPTH_SHIFT),
        };
    }
    svo_info->update_buffer(&init_svo_info, sizeof(init_svo_info));
    svo_nodes->update_buffer(first_sectors.data(), sizeof(first_sectors));
}

Ref<ROBufferVK> ISVORendFeature::create_initialized_buffer(VkBufferUsageFlags p_usage, const void* p_data, size_t p_size) const {
    return rend_context->create_buffer(ROBufferVK::Builder().set_usage(p_usage).init_data(p_data, p_size));
}

const char* ISVORendFeature::get_debug_view_name(VoxelDebugViewMode p_mode) const {
    switch (p_mode) {
    case VoxelDebugViewMode::DISABLED:
        return "Disabled";
    case VoxelDebugViewMode::POST_SVO_BUILD:
        return "Post SVO build";
    case VoxelDebugViewMode::PRE_DEFERRED_PROPAGATION:
        return "Pre deferred propagation";
    case VoxelDebugViewMode::OCCUPANCY:
        return "Occupancy";
    case VoxelDebugViewMode::RADIANCE:
        return "Radiance";
    }
    throw std::runtime_error("ISVORendFeature: unknown voxel debug view mode.");
}

void ISVORendFeature::set_debug_depth(uint32_t p_depth) {
    if (p_depth >= SVO_MAX_DEPTH) {
        throw std::runtime_error(std::format("ISVORendFeature: debug depth {} is not below {}.", p_depth, SVO_MAX_DEPTH));
    }
    debug_depth = p_depth;
    upload_debug_draw_settings();
}

void ISVORendFeature::set_debug_draw_style(VoxelDebugDrawStyle p_style) {
    debug_draw_style = p_style;
    upload_debug_draw_settings();
}

void ISVORendFeature::upload_debug_draw_settings() {
    const SVODebugDrawSettings settings{.depth = debug_depth, .style = static_cast<uint32_t>(debug_draw_style)};
    svo_debug_draw_settings->update_buffer(&settings, sizeof(settings));
}

void ISVORendFeature::configure_recipe(DataValue& p_parameters, RendGraphRecipeImportsVK& p_imports, const VoxelRecipeInputs& p_inputs) const {
    SVORecipeParams params;
    params.module = "rend_graph_utils.features.voxel_svo";
    params.variant = get_recipe_variant();
    params.shader_prefix = shader_prefix;
    params.dynamic_shader_prefix = dynamic_shader_prefix;
    params.extent = SVO_EXTENT;
    params.max_depth = SVO_MAX_DEPTH;
    params.reset_group_count = get_reset_group_count();
    params.deferred_dispatch_group_count = SVO_DEFERRED_DISPATCH_GROUP_COUNT;
    params.dynamic_clear_group_count = (SVO_MAX_NODE_COUNT + 127) / 128;
    // The static publication runs one invocation per node, the dynamic one per static and dynamic node.
    params.static_publication_group_count = (SVO_MAX_NODE_COUNT + 63) / 64;
    params.dynamic_publication_group_count = (SVO_MAX_NODE_COUNT + 127) / 128;
    // The occupancy injection runs one invocation per leaf, and each propagation level one per block of eight nodes.
    constexpr size_t OCCUPANCY_INJECTION_GROUP_COUNT =
        (SVO_MAX_LEAVES_COUNT + SVOGI_OCCUPANCY_INJECTION_THREADS_PER_GROUP - 1) / SVOGI_OCCUPANCY_INJECTION_THREADS_PER_GROUP;
    params.occupancy_injection_group_count_x = SVOGI_OCCUPANCY_INJECTION_GROUP_COUNT_X;
    params.occupancy_injection_group_count_y = static_cast<uint32_t>(
        (OCCUPANCY_INJECTION_GROUP_COUNT + SVOGI_OCCUPANCY_INJECTION_GROUP_COUNT_X - 1) / SVOGI_OCCUPANCY_INJECTION_GROUP_COUNT_X);
    params.occupancy_propagation_group_count = static_cast<uint32_t>(
        (SVO_MAX_NODE_COUNT / 8 + SVOGI_OCCUPANCY_PROPAGATION_THREADS_PER_GROUP - 1) / SVOGI_OCCUPANCY_PROPAGATION_THREADS_PER_GROUP);
    params.radiance_injection_group_count = SVOGI_RADIANCE_SAMPLE_EXTENT / SVOGI_RADIANCE_TILE_SIZE;
    params.debug_draw_node_search_group_count = static_cast<uint32_t>(
        (SVO_MAX_LEAVES_COUNT / 8 + SVO_DEBUG_DRAW_NODE_SEARCH_THREADS_PER_GROUP - 1) / SVO_DEBUG_DRAW_NODE_SEARCH_THREADS_PER_GROUP);
    // Byte sizes of the scratch buffers the module declares, from the capacities svo_info records.
    params.buffer_sizes = SVOBufferSizes{
        .deferred_list = sizeof(uint32_t) * SVO_DEFERRED_LIST_ELEMENT_COUNT,
        .pre_deferred_debug_info = sizeof(SVOInfo),
        .pre_deferred_debug_list = sizeof(uint32_t) * SVO_MAX_DEFERRED_TASK_COUNT,
        .occupancy = sizeof(float) * SVO_MAX_DATA_COUNT,
        .radiance_index = GPUVector<std::array<uint32_t, 2>>::HEADER_SIZE + SVOGI_RADIANCE_INDEX_BYTE_SIZE * SVOGI_RADIANCE_ENTRY_COUNT,
        .radiance_staged = GPUVector<std::array<uint32_t, 2>>::HEADER_SIZE + SVOGI_RADIANCE_STAGED_BYTE_SIZE * SVOGI_RADIANCE_ENTRY_COUNT,
        .reduced_radiance = SVOGI_REDUCED_RADIANCE_BYTE_SIZE * SVO_MAX_DATA_COUNT,
        .debug_draw_node_list = sizeof(uint32_t) * SVO_MAX_NODE_COUNT,
    };
    if (!rebuild_static_every_frame) {
        params.static_build =
            RendRecipeTriggerVK{.event = std::string(p_inputs.static_build_event), .activate = p_inputs.static_build_pending};
    }
    // The buffers holding initial contents or state shared by both graphs; the module declares the per-frame scratch buffers.
    const std::array<std::pair<std::string_view, const Ref<ROBufferVK>*>, 8> buffers{
        {
            {SVO_INFO, &svo_info},
            {SVO_NODE_BUFFER, &svo_nodes},
            {SVO_LEAF_BUFFER, &svo_leaves},
            {SVO_DEBUG_DRAW_INDEX_BUFFER, &svo_debug_draw_index_buffer},
            {SVO_DEBUG_DRAW_INDIRECT_BUFFER, &svo_debug_draw_indirect_buffer},
            {SVO_PRE_DEFERRED_DEBUG_DRAW_INDIRECT_BUFFER, &svo_pre_deferred_debug_draw_indirect_buffer},
            {SVO_DEBUG_DRAW_SETTINGS, &svo_debug_draw_settings},
            {SVO_DEBUG_DRAW_SOLID_INDEX_BUFFER, &svo_debug_draw_solid_index_buffer},
        },
    };
    for (const auto& [name, buffer] : buffers) {
        p_imports.add(name, **buffer);
    }
    SerializableSD<SVORecipeParams>::serialize(p_parameters, params);
}

} // namespace WhiteBirdEngine
