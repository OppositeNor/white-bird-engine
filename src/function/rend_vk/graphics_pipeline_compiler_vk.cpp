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
#include "function/rend_vk/graphics_pipeline_compiler_vk.hh"
#include "core/alloc/i_alloc.hh"
#include "core/memory/reference_strong.hh"
#include "function/rend_vk/pipeline_compiler_vk.hh"
#include "function/rend_vk/ro_graphics_pipeline_vk.hh"
#include "function/rend_vk/ro_shader_vk.hh"
#include "function/rend_vk/shader_metadata_vk_utils.hh"
#include "function/render/material_texture_contract.hh"
#include "function/render/material_texture_contract_resolver.hh"
#include "function/render/mesh_node_contract.hh"
#include "function/render/mesh_node_contract_resolver.hh"
#include "function/render/rend_resource_unit.hh"
#include "function/render/shader_metadata.hh"
#include "function/render/shader_metadata_loader.hh"
#include "function/render/shader_metadata_query.hh"
#include "function/render/vertex_input_contract_resolver.hh"
#include "function/render/vertex_input_requirement.hh"
#include "resource/resource_unit/resource_unit.hh"
#include <cstddef>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {
namespace {
std::string_view get_variant_name(const RefRes<char>& p_variant) {
    return p_variant == nullptr ? std::string_view() : std::string_view(p_variant.get());
}

std::string get_stage_entry(RefRes<char> p_stage_entry) {
    if (p_stage_entry == nullptr || p_stage_entry.get()[0] == '\0') {
        return {};
    }
    return std::string(p_stage_entry.get());
}

std::string resolve_pipeline_stage_entry(const ShaderMetadata& p_metadata, std::string_view p_stage, RefRes<char> p_stage_entry) {
    // An empty entry resolves to the stage's only reflected entry point; a stage with several must be named by the pipeline.
    return std::string(ShaderMetadataQuery().resolve_entry_point(p_metadata, p_stage, get_stage_entry(p_stage_entry)).name);
}

} // namespace

GraphicsPipelineCompilerVK::GraphicsPipelineCompilerVK(const GraphicsPipelineCompilerVKContext& p_context)
    : PipelineCompilerVK(
          PipelineCompilerVKContext{
              .alloc = p_context.alloc,
              .rend_data = p_context.rend_data,
              .rend_cache = p_context.rend_cache,
          },
          "graphics pipeline"),
      context(p_context) {
    if (context.alloc == nullptr || context.rend_data == nullptr || context.rend_cache == MEM_NULL || context.renderer == nullptr) {
        throw std::runtime_error("Failed to create graphics pipeline compiler: invalid context.");
    }
}

GraphicsPipelineCompilerVK::CompileResult GraphicsPipelineCompilerVK::compile(
    std::string_view p_resource_key, RefRes<RUGraphicsPipeline> p_pipeline_resource) {
    if (p_pipeline_resource == nullptr || p_pipeline_resource->vertex_stage == nullptr || p_pipeline_resource->fragment_stage == nullptr) {
        throw std::runtime_error(
            std::format("Failed to compile graphics pipeline '{}': vertex and fragment stages are required.", p_resource_key));
    }
    Ref<ROShaderVK> vertex_shader = compile_shader(p_pipeline_resource->vertex_stage);
    Ref<ROShaderVK> geometry_shader = MEM_NULL;
    Ref<ROShaderVK> fragment_shader = compile_shader(p_pipeline_resource->fragment_stage);
    std::string_view vertex_variant = get_variant_name(p_pipeline_resource->vertex_stage_variant);
    std::string_view fragment_variant = get_variant_name(p_pipeline_resource->fragment_stage_variant);
    ShaderMetadata vertex_metadata = ShaderMetadataLoader().load(p_pipeline_resource->vertex_stage, vertex_variant);
    std::optional<ShaderMetadata> geometry_metadata;
    ShaderMetadata fragment_metadata = ShaderMetadataLoader().load(p_pipeline_resource->fragment_stage, fragment_variant);
    std::string vertex_entry = resolve_pipeline_stage_entry(vertex_metadata, "vertex", p_pipeline_resource->vertex_stage_entry);
    std::string geometry_entry;
    if (p_pipeline_resource->geometry_stage != nullptr) {
        VkPhysicalDeviceFeatures supported_features{};
        vkGetPhysicalDeviceFeatures(context.rend_data->physical_device, &supported_features);
        if (supported_features.geometryShader != VK_TRUE) {
            throw std::runtime_error(std::format(
                "Failed to compile graphics pipeline '{}': geometry shaders are not supported by this device.", p_resource_key));
        }
        geometry_shader = compile_shader(p_pipeline_resource->geometry_stage);
        geometry_metadata = ShaderMetadataLoader().load(
            p_pipeline_resource->geometry_stage, get_variant_name(p_pipeline_resource->geometry_stage_variant));
        geometry_entry = resolve_pipeline_stage_entry(*geometry_metadata, "geometry", p_pipeline_resource->geometry_stage_entry);
    }
    std::string fragment_entry = resolve_pipeline_stage_entry(fragment_metadata, "fragment", p_pipeline_resource->fragment_stage_entry);
    ShaderDescHeapLayoutVK desc_layout = collect_graphics_pipeline_desc_heap_layout(
        vertex_metadata, vertex_entry, geometry_metadata.has_value() ? &*geometry_metadata : nullptr, geometry_entry, fragment_metadata, fragment_entry);
    const VertexInputRequirement vertex_input_requirement =
        VertexInputContractResolver().resolve_requirement(vertex_metadata, vertex_entry);
    std::optional<MaterialTextureContract> material_texture_contract = MaterialTextureContractResolver().resolve(vertex_metadata,
        geometry_metadata.has_value() ? &*geometry_metadata : nullptr,
        fragment_metadata,
        context.material_textures_variable_name,
        context.material_params_variable_name);
    std::optional<MeshNodeContract> mesh_node_contract;
    if (ShaderMetadataQuery().find_parameter(vertex_metadata, MESH_NODE_CONTRACT_PARAMETER_NAME) != nullptr) {
        mesh_node_contract = MeshNodeContractResolver().resolve(vertex_metadata, MESH_NODE_CONTRACT_PARAMETER_NAME);
    }
    const CompileInput input{
        .resource_key = p_resource_key,
        .pipeline_resource = *p_pipeline_resource,
        .vertex_shader = vertex_shader,
        .geometry_shader = geometry_shader,
        .fragment_shader = fragment_shader,
        .vertex_entry = vertex_entry,
        .geometry_entry = geometry_entry,
        .fragment_entry = fragment_entry,
        .vertex_input_requirement = vertex_input_requirement,
        .material_texture_contract = material_texture_contract,
        .mesh_node_contract = mesh_node_contract,
    };
    Ref<ROGraphicsPipelineVK> graphics_pipeline = compile_graphics_pipeline(input);

    graphics_pipeline->set_desc_layout(desc_layout);
    return CompileResult{.graphics_pipeline = graphics_pipeline};
}

Ref<ROGraphicsPipelineVK> GraphicsPipelineCompilerVK::compile_graphics_pipeline(const CompileInput& p_input) {
    ROGraphicsPipelineVK::Config::ShaderConfig shader_config;
    shader_config.set_shaders(p_input.vertex_shader,
        p_input.fragment_shader,
        p_input.vertex_entry,
        p_input.fragment_entry,
        get_variant_name(p_input.pipeline_resource.vertex_stage_variant),
        get_variant_name(p_input.pipeline_resource.fragment_stage_variant));
    if (p_input.geometry_shader != MEM_NULL) {
        shader_config.set_geometry_shader(
            p_input.geometry_shader, p_input.geometry_entry, get_variant_name(p_input.pipeline_resource.geometry_stage_variant));
    }
    auto pipeline_builder = ROGraphicsPipelineVK::Builder().default_rend_opaque_config(context.rend_data, shader_config);
    pipeline_builder.config.attachment_config.set_color_formats(context.color_attachment_formats)
        .set_depth_format(context.depth_attachment_format)
        .set_stencil_format(context.stencil_attachment_format);
    for (size_t attachment_index = 0; attachment_index < context.color_attachment_formats.size(); ++attachment_index) {
        pipeline_builder.config.color_blend.add_default_color_attachment();
    }
    pipeline_builder.config.input_assembly.set_primitive_topology(context.primitive_topology);
    pipeline_builder.config.depth_test.set_depth_test(p_input.pipeline_resource.depth_test ? VK_TRUE : VK_FALSE);
    pipeline_builder.config.depth_test.set_depth_write(p_input.pipeline_resource.depth_write ? VK_TRUE : VK_FALSE);
    pipeline_builder.config.rasterization.set_polygon_mode(context.polygon_mode)
        .set_cull_mode(p_input.pipeline_resource.cull_backfaces ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE)
        .set_conservative_rasterization(p_input.pipeline_resource.conservative_rasterization);
    pipeline_builder.config.vertex_input_requirement = p_input.vertex_input_requirement;
    pipeline_builder.config.material_texture_contract = p_input.material_texture_contract;
    pipeline_builder.config.mesh_node_contract = p_input.mesh_node_contract;
    Ref<ROGraphicsPipelineVK> graphics_pipeline = context.rend_data->create_graphics_pipeline(pipeline_builder);
    context.rend_cache->insert(p_input.resource_key, graphics_pipeline);
    return graphics_pipeline;
}

} // namespace WhiteBirdEngine
