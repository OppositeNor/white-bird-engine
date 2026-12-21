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
#include "function/rend_vk/rend_graph_vk.hh"
#include "core/alloc/i_alloc.hh"
#include "core/alloc/stl_alloc.hh"
#include "core/data/data_value.hh"
#include "core/logging/log.hh"
#include "core/memory/reference_strong.hh"
#include "core/memory/unique.hh"
#include "core/profiling/profiler.hh"
#include "function/render/i_rend_object.hh"
#include "function/render/i_rend_task.hh"
#include "function/render/i_resource_description.hh"
#include "function/render/i_resource_registrator.hh"
#include "function/render/rd_typed.hh"
#include "function/render/rend_defs.hh"
#include "function/render/rend_graph_resource_registry.hh"
#include "function/render/rend_resource_unit.hh"
#include "function/render/debug_data.hh"
#include "function/rend_vk/debug_utils_vk.hh"
#include "function/rend_vk/desc_heap_alloc_vk.hh"
#include "function/rend_vk/i_rend_graph_bindings_vk.hh"
#include "function/rend_vk/i_rend_task_vk.hh"
#include "function/rend_vk/mesh_resources_vk.hh"
#include "function/rend_vk/rd_params_compute_pipeline_vk.hh"
#include "function/rend_vk/rd_params_graphics_pipeline_vk.hh"
#include "function/rend_vk/rd_params_image_vk.hh"
#include "function/rend_vk/rd_params_mesh_vk.hh"
#include "function/rend_vk/rend_graph_recipe_builder_vk.hh"
#include "function/rend_vk/rend_graph_resource_diff_vk.hh"
#include "function/rend_vk/rend_graph_script_vk.hh"
#include "function/rend_vk/rend_recipe_context_vk.hh"
#include "function/rend_vk/rend_context_vk.hh"
#include "function/rend_vk/rend_graph_context_vk.hh"
#include "function/rend_vk/rend_graph_desc_vk.hh"
#include "generated/enum_reflection.gen.hh"
#include "function/rend_vk/rend_plugin_vk.hh"
#include "function/rend_vk/rend_resource_list_vk.hh"
#include "function/rend_vk/renderer_vk.hh"
#include "function/rend_vk/ro_buffer_vk.hh"
#include "function/rend_vk/ro_compute_pipeline_vk.hh"
#include "function/rend_vk/ro_graphics_pipeline_vk.hh"
#include "function/rend_vk/ro_image_view_vk.hh"
#include "function/rend_vk/ro_image_vk.hh"
#include "function/rend_vk/ro_sampler_vk.hh"
#include "function/render/roc_multislots.hh"
#include "function/render/roc_single.hh"
#include "function/rend_vk/rr_compute_pipeline_vk.hh"
#include "function/rend_vk/rr_graphics_pipeline_vk.hh"
#include "function/rend_vk/rr_image_vk.hh"
#include "function/rend_vk/rr_mesh_vk.hh"
#include "function/rend_vk/semaphore_vk.hh"
#include "generated/serializables_sd.gen.hh" // IWYU pragma: keep (RDTyped<TParams>::serialize() instantiations)
#include "generated/type_uuid.gen.hh"
#include "resource/resource_unit/resource_unit.hh"
#include "utils/defs.hh"
#include "utils/utils.hh"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>
#include <vulkan/vk_enum_string_helper.h>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

namespace {

void register_resource_list(Map<std::string, Ref<RendResVK>, RendAlloc>* p_resources,
    RendAlloc* p_alloc,
    std::string_view p_resource_id,
    Ref<RendResourceListVK> p_resource_list) {
    if (p_resources == nullptr || p_alloc == nullptr || p_resource_id.empty() || p_resource_list == MEM_NULL) {
        throw std::runtime_error("RendGraphVK: invalid render resource list registration.");
    }
    if (p_resources->contains(p_resource_id)) {
        throw std::runtime_error(std::format("RendGraphVK: duplicate resource id: {}.", p_resource_id));
    }
    Ref<RendResVK> aggregate = make_ref<RendResVK>(p_alloc);
    aggregate->res_id = p_resource_id;
    aggregate->res_type_id = static_hash("RendResourceListVK");
    aggregate->resource_list = p_resource_list;
    p_resources->emplace(std::string(p_resource_id), std::move(aggregate));

    for (size_t index = 0; index < p_resource_list->get_resource_count(); ++index) {
        const std::string indexed_id = std::format("{}[{}]", p_resource_id, index);
        if (p_resources->contains(indexed_id)) {
            throw std::runtime_error(std::format("RendGraphVK: duplicate resource-list entry id: {}.", indexed_id));
        }
        // RendResourceListVK::add_resource() rejects null entries.
        Ref<IRendObject> resource = p_resource_list->acquire_resource(index);
        Ref<ROCSingle> container = make_ref<ROCSingle>(p_alloc, [resource](uint32_t /*p_slot*/) {
            return resource;
        });
        Ref<RendResVK> indexed_resource = make_ref<RendResVK>(p_alloc);
        indexed_resource->res_id = indexed_id;
        indexed_resource->res_type_id = container->get_resource_type_id();
        indexed_resource->container = std::move(container);
        p_resources->emplace(indexed_id, std::move(indexed_resource));
    }
}

Ref<IRendObject> resolve_rend_object(const RendResVK& p_resource, uint32_t p_slot) {
    if (p_resource.container == MEM_NULL) {
        return MEM_NULL;
    }
    return p_resource.container->get(p_slot);
}

DebugData make_desc_data(const DebugDataRows& p_rows) {
    DebugDataArray rows;
    rows.reserve(p_rows.size());
    for (const DebugData& row : p_rows) {
        rows.push_back(row);
    }
    DebugData root;
    root.set(std::move(rows));
    return root;
}

uint32_t desc_heap_index(const DebugData& p_row) {
    return p_row.get_value<uint32_t>("heap_index");
}

std::string desc_heap(const DebugData& p_row) {
    return p_row.get_value<std::string>("heap");
}

std::string desc_resource_id(const DebugData& p_row) {
    return p_row.get_value<std::string>("resource_id");
}

int64_t desc_slot_index(const DebugData& p_row) {
    if (!p_row.contains("slot_index")) {
        return -1;
    }
    return static_cast<int64_t>(p_row.get_value<uint32_t>("slot_index"));
}

std::string desc_type_name(const DebugData& p_row) {
    return p_row.get_value<std::string>("desc_type");
}

VkQueue queue_for(const RendContextVK* p_rend_data, QueueFamilyVK p_queue_family) {
    switch (p_queue_family) {
    case QueueFamilyVK::GRAPHICS:
        return p_rend_data->graphics_queue;
    case QueueFamilyVK::COMPUTE_1:
        return p_rend_data->compute_queue_1;
    case QueueFamilyVK::COMPUTE_2:
        return p_rend_data->compute_queue_2;
    }
    throw std::runtime_error("RendGraphVK: unknown queue family.");
}

VkCommandPool pool_for(const RendContextVK* p_rend_data, QueueFamilyVK p_queue_family) {
    switch (p_queue_family) {
    case QueueFamilyVK::GRAPHICS:
        return p_rend_data->graphics_command_pool;
    case QueueFamilyVK::COMPUTE_1:
    case QueueFamilyVK::COMPUTE_2:
        return p_rend_data->compute_command_pool;
    }
    return VK_NULL_HANDLE;
}

// Name a backend object the graph creates: `<p_graph_key>.<p_name>`, or `p_name` for an unregistered graph.
std::string graph_object_debug_name(std::string_view p_graph_key, std::string_view p_name) {
    return p_graph_key.empty() ? std::string(p_name) : std::format("{}.{}", p_graph_key, p_name);
}

struct ResourceScopeVK {
    VkAccessFlags2 access = VK_ACCESS_2_NONE;
    VkPipelineStageFlags2 stage = VK_PIPELINE_STAGE_2_NONE;
};

QueueFamilyVK node_queue_family(Ref<RGNode> p_node) {
    return p_node->in_queue;
}

// The shader stages a task reports for a shader access, which must be shader stages its queue runs.
VkPipelineStageFlags2 shader_stage_scope(const ResAccessVK& p_access, QueueFamilyVK p_queue_family) {
    constexpr VkPipelineStageFlags2 GRAPHICS_SHADER_STAGES = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT |
        VK_PIPELINE_STAGE_2_TESSELLATION_CONTROL_SHADER_BIT | VK_PIPELINE_STAGE_2_TESSELLATION_EVALUATION_SHADER_BIT |
        VK_PIPELINE_STAGE_2_GEOMETRY_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    VkPipelineStageFlags2 allowed = VK_PIPELINE_STAGE_2_NONE;
    switch (p_queue_family) {
    case QueueFamilyVK::GRAPHICS:
        allowed = GRAPHICS_SHADER_STAGES | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        break;
    case QueueFamilyVK::COMPUTE_1:
    case QueueFamilyVK::COMPUTE_2:
        allowed = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        break;
    }
    if (allowed == VK_PIPELINE_STAGE_2_NONE) {
        throw std::runtime_error("RendGraphVK: unknown queue family.");
    }
    if (p_access.shader_stages == VK_PIPELINE_STAGE_2_NONE) {
        throw std::runtime_error(
            std::format("RendGraphVK: shader access to resource '{}' reports no shader stage.", p_access.res_id));
    }
    if ((p_access.shader_stages & ~allowed) != 0) {
        throw std::runtime_error(std::format(
            "RendGraphVK: shader access to resource '{}' reports stages {:#x}, which queue family {} does not run.",
            p_access.res_id,
            p_access.shader_stages,
            std::to_underlying(p_queue_family)));
    }
    return p_access.shader_stages;
}

void ensure_graphics_queue_usage(QueueFamilyVK p_queue_family, RendResUsageVK p_usage) {
    if (p_queue_family != QueueFamilyVK::GRAPHICS) {
        throw std::runtime_error(
            std::format("RendGraphVK: resource usage {} is not valid on the compute queue.", std::to_underlying(p_usage)));
    }
}

ResourceScopeVK resource_scope(const ResAccessVK& p_access, bool p_write, QueueFamilyVK p_queue_family) {
    const RendResUsageVK usage = p_access.usage;
    switch (usage) {
    case RendResUsageVK::SAMPLED_IMAGE:
        if (p_write) {
            break;
        }
        return {.access = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, .stage = shader_stage_scope(p_access, p_queue_family)};
    case RendResUsageVK::COLOR_ATTACHMENT:
        ensure_graphics_queue_usage(p_queue_family, usage);
        return {
            .access = p_write ? VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT : VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT,
            .stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        };
    case RendResUsageVK::DEPTH_ATTACHMENT:
        ensure_graphics_queue_usage(p_queue_family, usage);
        return {
            .access = p_write ? VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
            .stage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        };
    case RendResUsageVK::STORAGE_IMAGE:
        return {
            .access = p_write ? VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT : VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
            .stage = shader_stage_scope(p_access, p_queue_family),
        };
    case RendResUsageVK::UNIFORM_BUFFER:
        if (p_write) {
            break;
        }
        return {.access = VK_ACCESS_2_UNIFORM_READ_BIT, .stage = shader_stage_scope(p_access, p_queue_family)};
    case RendResUsageVK::STORAGE_BUFFER:
        return {
            .access = p_write ? VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT : VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
            .stage = shader_stage_scope(p_access, p_queue_family),
        };
    case RendResUsageVK::ACCELERATION_STRUCTURE:
        return {
            .access = p_write ? VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR : VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR,
            .stage = p_write ? VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR : shader_stage_scope(p_access, p_queue_family),
        };
    case RendResUsageVK::TRANSFER_SRC:
        if (p_write) {
            break;
        }
        return {.access = VK_ACCESS_2_TRANSFER_READ_BIT, .stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT};
    case RendResUsageVK::TRANSFER_DST:
        if (!p_write) {
            break;
        }
        return {.access = VK_ACCESS_2_TRANSFER_WRITE_BIT, .stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT};
    case RendResUsageVK::INDIRECT_BUFFER:
        if (p_write) {
            break;
        }
        // Indirect draws and indirect dispatches both read their commands in the draw-indirect stage, which compute queues
        // also support.
        return {.access = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT, .stage = VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT};
    case RendResUsageVK::VERTEX_BUFFER:
        if (p_write) {
            break;
        }
        ensure_graphics_queue_usage(p_queue_family, usage);
        return {.access = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT, .stage = VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT};
    case RendResUsageVK::INDEX_BUFFER:
        if (p_write) {
            break;
        }
        ensure_graphics_queue_usage(p_queue_family, usage);
        return {.access = VK_ACCESS_2_INDEX_READ_BIT, .stage = VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT};
    case RendResUsageVK::ALL_COMMANDS:
        return {.access = p_write ? VK_ACCESS_2_MEMORY_WRITE_BIT : VK_ACCESS_2_MEMORY_READ_BIT, .stage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
    }
    throw std::runtime_error("RendGraphVK: resource usage is invalid for the declared read/write direction.");
}

// A task as diagnostics name it: `'<name>' (<id>)`, or `'<id>'` when it has no debug name.
std::string describe_task(const RGNode& p_node) {
    return p_node.name == p_node.task_id ? std::format("'{}'", p_node.task_id) : std::format("'{}' ({})", p_node.name, p_node.task_id);
}

void validate_declared_resource(
    const Map<std::string, Ref<RendResVK>, RendAlloc>& p_resources, const RGNode& p_node, const ResAccessVK& p_access, bool p_is_write) {
    if (!p_resources.contains(p_access.res_id)) {
        throw std::runtime_error(std::format("RendGraphVK: task {} {} undeclared resource '{}'.",
            describe_task(p_node),
            p_is_write ? "writes" : "reads",
            p_access.res_id));
    }
}

VkBufferUsageFlags buffer_usage_flags(RendResPrimaryUsageVK p_usage, std::string_view p_resource_id) {
    switch (p_usage) {
    case RendResPrimaryUsageVK::BUFFER_UNIFORM:
        return VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    case RendResPrimaryUsageVK::BUFFER_STORAGE:
        return VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    case RendResPrimaryUsageVK::BUFFER_INDIRECT:
        return VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    case RendResPrimaryUsageVK::BUFFER_VERTEX:
        return VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    case RendResPrimaryUsageVK::BUFFER_INDEX:
        return VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    default:
        break;
    }
    throw std::runtime_error(std::format("RendGraphVK: buffer '{}' has a non-buffer primary usage.", p_resource_id));
}

VkImageUsageFlags image_usage_flags(RendResPrimaryUsageVK p_usage, std::string_view p_resource_id) {
    switch (p_usage) {
    case RendResPrimaryUsageVK::IMAGE_READ_ONLY:
        return VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    case RendResPrimaryUsageVK::IMAGE_READ_WRITE:
        return VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    case RendResPrimaryUsageVK::IMAGE_REND_TARGET:
        return VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    case RendResPrimaryUsageVK::IMAGE_DEPTH_TARGET:
        return VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    default:
        break;
    }
    throw std::runtime_error(std::format("RendGraphVK: image '{}' has a non-image primary usage.", p_resource_id));
}

ROSamplerVK::Builder make_sampler_builder(const RendSamplerDescVK& p_desc) {
    ROSamplerVK::Builder builder;
    builder.set_filter(p_desc.min_filter, p_desc.mag_filter)
        .set_mipmap_mode(p_desc.mipmap_mode)
        .set_address_mode(p_desc.address_mode_u, p_desc.address_mode_v, p_desc.address_mode_w)
        .set_mip_lod_bias(p_desc.mip_lod_bias)
        .set_anisotropy(p_desc.max_anisotropy.has_value() ? VK_TRUE : VK_FALSE, p_desc.max_anisotropy.value_or(1.0F))
        .set_compare(p_desc.compare_op.has_value() ? VK_TRUE : VK_FALSE, p_desc.compare_op.value_or(VK_COMPARE_OP_ALWAYS))
        .set_lod_range(p_desc.min_lod, p_desc.max_lod)
        .set_border_color(p_desc.border_color)
        .set_unnormalized_coordinates(p_desc.unnormalized_coordinates ? VK_TRUE : VK_FALSE);
    return builder;
}

Ref<ROImageViewVK> make_image_view(
    Ref<ROImageVK> p_image, std::string_view p_view_id, std::string_view p_image_id, const RendImageViewDescVK& p_desc) {
    const RendImageViewDescVK& desc = p_desc;
    const ROImageVK::ExposedFields& image = p_image->fields();
    if (desc.base_mip_level >= image.mipmap_levels || desc.base_array_layer >= image.layers_count) {
        throw std::runtime_error(std::format("RendGraphVK: image view '{}' starts outside image '{}'.", p_view_id, p_image_id));
    }
    const uint32_t mip_level_count =
        desc.mip_level_count == VK_REMAINING_MIP_LEVELS ? image.mipmap_levels - desc.base_mip_level : desc.mip_level_count;
    const uint32_t layer_count =
        desc.layer_count == VK_REMAINING_ARRAY_LAYERS ? image.layers_count - desc.base_array_layer : desc.layer_count;
    if (mip_level_count == 0 || layer_count == 0 || mip_level_count > image.mipmap_levels - desc.base_mip_level ||
        layer_count > image.layers_count - desc.base_array_layer) {
        throw std::runtime_error(std::format("RendGraphVK: image view '{}' exceeds image '{}'.", p_view_id, p_image_id));
    }
    return p_image->get_image_view_ref(desc.view_type.value_or(image.view_type),
        desc.format.value_or(image.format),
        VkImageSubresourceRange{.aspectMask = desc.aspect_mask.value_or(0),
            .baseMipLevel = desc.base_mip_level,
            .levelCount = mip_level_count,
            .baseArrayLayer = desc.base_array_layer,
            .layerCount = layer_count},
        VkComponentMapping{});
}

// Configuration errors are reported before any container is constructed or recreated, so that a failed graph build
// leaves no partially constructed container behind.
void validate_buffer_desc(std::string_view p_resource_id, const RendBufferDescVK& p_desc) {
    const size_t size = p_desc.size == 0 ? p_desc.init_data.size() : p_desc.size;
    if (size == 0) {
        throw std::runtime_error(std::format("RendGraphVK: buffer '{}' has no size.", p_resource_id));
    }
    if (p_desc.init_data.size() > size) {
        throw std::runtime_error(std::format("RendGraphVK: initial data of buffer '{}' exceeds its size.", p_resource_id));
    }
    static_cast<void>(buffer_usage_flags(p_desc.usage, p_resource_id));
}

void validate_image_desc(std::string_view p_resource_id, const RendImageDescVK& p_desc) {
    if (p_desc.format == VK_FORMAT_UNDEFINED) {
        throw std::runtime_error(std::format("RendGraphVK: image '{}' has an undefined format.", p_resource_id));
    }
    if (p_desc.extent.width == 0 || p_desc.extent.height == 0 || p_desc.extent.depth == 0) {
        throw std::runtime_error(std::format("RendGraphVK: image '{}' has an empty extent {}x{}x{}.",
            p_resource_id,
            p_desc.extent.width,
            p_desc.extent.height,
            p_desc.extent.depth));
    }
    if (p_desc.mip_levels == 0) {
        throw std::runtime_error(std::format("RendGraphVK: image '{}' has no mip levels.", p_resource_id));
    }
    if (p_desc.layers == 0) {
        throw std::runtime_error(std::format("RendGraphVK: image '{}' has no array layers.", p_resource_id));
    }
    static_cast<void>(image_usage_flags(p_desc.usage, p_resource_id));
}

Ref<IRendObject> make_buffer(const RendContextVK* p_rend_data, std::string_view p_resource_id, const RendBufferDescVK& p_desc) {
    WBE_DEBUG_ASSERT(p_desc.size != 0 || !p_desc.init_data.empty());
    const size_t size = p_desc.size == 0 ? p_desc.init_data.size() : p_desc.size;
    ROBufferVK::Builder builder;
    if (!p_desc.init_data.empty()) {
        builder.init_data(p_desc.init_data, p_desc.domain);
    }
    builder.set_size(size).set_domain(p_desc.domain).add_usage(buffer_usage_flags(p_desc.usage, p_resource_id) | p_desc.additional_usage);
    return p_rend_data->create_buffer(builder);
}

Ref<IRendObject> make_image(const RendContextVK* p_rend_data, std::string_view p_resource_id, const RendImageDescVK& p_desc) {
    WBE_DEBUG_ASSERT(p_desc.format != VK_FORMAT_UNDEFINED);
    ROImageVK::Builder builder;
    builder.set_image_type(p_desc.image_type)
        .set_format(p_desc.format)
        .set_extent(p_desc.extent)
        .set_mipmap_level(p_desc.mip_levels)
        .set_layers(p_desc.layers)
        .set_usage(image_usage_flags(p_desc.usage, p_resource_id) | p_desc.additional_usage);
    return p_rend_data->create_image(builder);
}

// Whether a kept view no longer views the objects of its image container, because the image was recreated or an
// imported image was replaced outside the graph.
bool view_image_changed(const Ref<IRendObjectContainer>& p_view_container, const Ref<IRendObjectContainer>& p_image_container) {
    const uint32_t slot_count = p_view_container->get_slot_count();
    for (uint32_t slot = 0; slot < slot_count; ++slot) {
        Ref<ROImageViewVK> view = p_view_container->get(slot).dynamic_cast_ref<ROImageViewVK>();
        WBE_DEBUG_ASSERT(view != MEM_NULL);
        if (view->fields().image != p_image_container->get(slot)) {
            return true;
        }
    }
    return false;
}

void validate_graph_resource_ids(const RendGraphDescVK& p_desc, const Map<std::string, Ref<RendResVK>, RendAlloc>& p_imports) {
    // Reject duplicate ids before any GPU object is created.
    Set<std::string_view, RendAlloc> declared_ids(p_desc.alloc);
    auto declare = [&p_imports, &declared_ids](std::string_view p_resource_id) {
        if (p_imports.contains(p_resource_id) || !declared_ids.insert(p_resource_id).second) {
            throw std::runtime_error(std::format("RendGraphVK: duplicate resource id: {}.", p_resource_id));
        }
    };
    for (const RendBufferDeclVK& buffer_decl : p_desc.buffers) {
        declare(buffer_decl.res_id);
    }
    for (const RendImageDeclVK& image_decl : p_desc.images) {
        declare(image_decl.res_id);
    }
    for (const RendImageViewDeclVK& view_decl : p_desc.image_views) {
        declare(view_decl.res_id);
    }
    for (const RendSamplerDeclVK& sampler_decl : p_desc.samplers) {
        declare(sampler_decl.res_id);
    }
}

// Evaluate every resource of p_desc for p_context. Configuration errors are reported here, before any container is
// constructed or recreated, so that a failed build leaves the current graph untouched.
RendGraphResourceDiffVK::Signatures evaluate_signatures(const RendGraphDescVK& p_desc,
    const Map<std::string, Ref<RendResVK>, RendAlloc>& p_imports,
    const RendGraphContextVK& p_context,
    RendAlloc* p_alloc) {
    RendGraphResourceDiffVK::Signatures signatures(p_alloc);
    for (const RendResVK& import : p_desc.resources) {
        const void* identity = import.resource_list != MEM_NULL ? static_cast<const void*>(import.resource_list.get())
                                                                : static_cast<const void*>(import.container.get());
        signatures.emplace(import.res_id, RendResSignatureVK{.kind = RendResKindVK::IMPORT, .import_identity = identity});
    }
    for (const RendBufferDeclVK& buffer_decl : p_desc.buffers) {
        RendBufferDescVK desc = buffer_decl.factory(p_context);
        validate_buffer_desc(buffer_decl.res_id, desc);
        const bool per_frame = desc.per_frame;
        signatures.emplace(buffer_decl.res_id,
            RendResSignatureVK{.kind = RendResKindVK::BUFFER, .desc = std::move(desc), .per_frame = per_frame});
    }
    for (const RendImageDeclVK& image_decl : p_desc.images) {
        const RendImageDescVK desc = image_decl.factory(p_context);
        validate_image_desc(image_decl.res_id, desc);
        signatures.emplace(
            image_decl.res_id, RendResSignatureVK{.kind = RendResKindVK::IMAGE, .desc = desc, .per_frame = desc.per_frame});
    }
    for (const RendImageViewDeclVK& view_decl : p_desc.image_views) {
        // A view views a graph-owned image or an imported one, and has one object per object of the image.
        std::optional<bool> image_per_frame;
        const auto owned_image = signatures.find(view_decl.image_id);
        if (owned_image != signatures.end() && owned_image->second.kind == RendResKindVK::IMAGE) {
            image_per_frame = owned_image->second.per_frame;
        }
        const auto imported_image = p_imports.find(view_decl.image_id);
        if (!image_per_frame.has_value() && imported_image != p_imports.end() &&
            imported_image->second->container != MEM_NULL && imported_image->second->res_type_id == TypeUUID<ROImageVK>::UUID) {
            image_per_frame = imported_image->second->container.dynamic_cast_ref<ROCMultislots>() != MEM_NULL;
        }
        if (!image_per_frame.has_value()) {
            throw std::runtime_error(std::format("RendGraphVK: image view '{}' views '{}', which is not a declared image resource.",
                view_decl.res_id,
                view_decl.image_id));
        }
        signatures.emplace(view_decl.res_id,
            RendResSignatureVK{
                .kind = RendResKindVK::IMAGE_VIEW,
                .desc = view_decl.factory(p_context),
                .image_id = view_decl.image_id,
                .per_frame = *image_per_frame,
            });
    }
    for (const RendSamplerDeclVK& sampler_decl : p_desc.samplers) {
        signatures.emplace(
            sampler_decl.res_id, RendResSignatureVK{.kind = RendResKindVK::SAMPLER, .desc = sampler_decl.factory(p_context)});
    }
    return signatures;
}

bool recipe_declares_import(const DataValue& p_recipe, std::string_view p_import) {
    if (p_recipe.get_kind() != DataValueKind::MAP) {
        return false;
    }
    if (const DataValue* imports = p_recipe.find("imports"); imports != nullptr) {
        for (const DataValue& import : imports->as_list_or_empty()) {
            if (import.is_string() && import.as_string() == p_import) {
                return true;
            }
        }
    }
    return false;
}

// The context a recipe receives: the bindings' map, whose renderer facts are replaced with the authoritative ones.
DataValue make_recipe_context(DataValue p_prepared, const RendRecipeContextVK& p_facts, std::string_view p_recipe_key) {
    DataValue result = p_prepared.is_nil() ? DataValue::make_map() : std::move(p_prepared);
    if (result.get_kind() != DataValueKind::MAP) {
        throw std::runtime_error(
            std::format("RendGraphVK: the bindings of recipe '{}' prepared a context that is not a map.", p_recipe_key));
    }
    const DataValue facts = RendGraphScriptVK::serialize_context(p_facts);
    for (const auto& [key, value] : facts.as_map()) {
        result.set_entry(key, value);
    }
    return result;
}

} // namespace

struct RendGraphVK::RebuildState {
    RebuildState() = delete;
    explicit RebuildState(RendAlloc* p_alloc)
        : signatures(p_alloc), owned_containers(p_alloc), task_descs(p_alloc),
          debug_names(p_alloc), exports(p_alloc) {
    }
    ~RebuildState() = default;
    RebuildState(const RebuildState&) = delete;
    RebuildState(RebuildState&&) noexcept = delete;
    RebuildState& operator=(const RebuildState&) = delete;
    RebuildState& operator=(RebuildState&&) noexcept = delete;

    // Exactly one of the two is set once the graph is built.
    std::optional<RendGraphRecipeSourceVK> recipe_source;
    std::optional<RendGraphDescVK> fixed_desc;
    RendGraphResourceDiffVK::Signatures signatures;
    Map<std::string, Ref<IRendObjectContainer>, RendAlloc> owned_containers;
    Vector<RendTaskDescVK, RendAlloc> task_descs;
    // The current build's debug names of owned resources and exports; see RendGraphDescVK.
    Map<std::string, std::string, RendAlloc> debug_names;
    Map<std::string, std::string, RendAlloc> exports;
};

namespace {

// Registered objects may still be referenced by submitted frames; release them once those frames completed.
RendGraphResourceRegistry::ReleaseCallback make_registry_release(const RendContextVK* p_rend_data) {
    return [p_rend_data](Ref<IRendObject> p_object) {
        RendererVK* renderer = RendererVK::get_singleton();
        if (renderer == nullptr) {
            return;
        }
        renderer->register_delay_call(
            [object = std::move(p_object)]() mutable {
                object = MEM_NULL;
            },
            p_rend_data->frames_in_flight);
    };
}

} // namespace

RendGraphVK::RendGraphVK(const RendContextVK* p_rend_data, std::string_view p_resource_key)
    : rend_data(p_rend_data), resource_key(p_resource_key),
      registry(p_rend_data->alloc, this, make_registry_release(p_rend_data)), nodes(p_rend_data->alloc),
      frame_sync(p_rend_data->alloc), all_resources(p_rend_data->alloc),
      rebuild_state(make_unique<RebuildState>(p_rend_data->alloc, p_rend_data->alloc)),
      command_buffers(p_rend_data->alloc), command_buffer_pools(p_rend_data->alloc),
      terminal_semaphores(p_rend_data->alloc) {
    registry.add_registrator(make_unique<RRMeshVK>(p_rend_data->alloc));
    registry.add_registrator(make_unique<RRImageVK>(p_rend_data->alloc));
    registry.add_registrator(make_unique<RRGraphicsPipelineVK>(p_rend_data->alloc));
    registry.add_registrator(make_unique<RRComputePipelineVK>(p_rend_data->alloc));
}

void RendGraphVK::add_resource_registrator(Unique<IResourceRegistrator> p_registrator) {
    registry.add_registrator(std::move(p_registrator));
}

bool RendGraphVK::has_resource_registrator(TypeID p_description_type) const {
    return registry.has_registrator(p_description_type);
}

Ref<IRendObject> RendGraphVK::register_resource(std::string_view p_key, const IResourceDescription& p_description) {
    return registry.register_resource(p_key, p_description);
}

Ref<IRendObject> RendGraphVK::register_resource(std::string_view p_key, TypeID p_description_type, const DataValue& p_description) {
    return registry.register_resource(p_key, p_description_type, p_description);
}

void RendGraphVK::unregister_resource(std::string_view p_key) {
    registry.unregister_resource(p_key);
}

bool RendGraphVK::contains_registered_resource(std::string_view p_key) const {
    return registry.contains(p_key);
}

Ref<IRendObject> RendGraphVK::try_acquire_registered_resource(std::string_view p_key) const {
    return registry.try_get(p_key);
}

namespace {

// The key a registration names a loaded resource by; handles of anonymous resources cannot be registered.
std::string require_resource_key(const ResourceUnit* p_resource, std::string_view p_resource_kind, std::string_view p_key) {
    if (p_resource == nullptr) {
        throw std::runtime_error(std::format("Failed to register resource '{}': the {} handle is null.", p_key, p_resource_kind));
    }
    if (p_resource->resource_key == nullptr || p_resource->resource_key[0] == '\0') {
        throw std::runtime_error(std::format(
            "Failed to register resource '{}': the {} has no resource key; register resources the ResourceManager loaded.", p_key, p_resource_kind));
    }
    return std::string(p_resource->resource_key);
}

} // namespace

Ref<MeshResourcesVK> RendGraphVK::register_mesh(std::string_view p_key, RDParamsMeshVK p_params) {
    return register_resource(p_key, RDTyped<RDParamsMeshVK>(std::move(p_params))).dynamic_cast_ref<MeshResourcesVK>();
}

Ref<ROImageViewVK> RendGraphVK::register_image(std::string_view p_key, RDParamsImageVK p_params) {
    return register_resource(p_key, RDTyped<RDParamsImageVK>(std::move(p_params))).dynamic_cast_ref<ROImageViewVK>();
}

Ref<ROGraphicsPipelineVK> RendGraphVK::register_graphics_pipeline(std::string_view p_key, RDParamsGraphicsPipelineVK p_params) {
    return register_resource(p_key, RDTyped<RDParamsGraphicsPipelineVK>(std::move(p_params))).dynamic_cast_ref<ROGraphicsPipelineVK>();
}

Ref<ROComputePipelineVK> RendGraphVK::register_compute_pipeline(std::string_view p_key, RDParamsComputePipelineVK p_params) {
    return register_resource(p_key, RDTyped<RDParamsComputePipelineVK>(std::move(p_params))).dynamic_cast_ref<ROComputePipelineVK>();
}

Ref<MeshResourcesVK> RendGraphVK::register_mesh(std::string_view p_key, RefRes<RUMesh3D> p_mesh, RDParamsMeshVK p_options) {
    p_options.mesh = require_resource_key(p_mesh.get(), "mesh", p_key);
    return register_mesh(p_key, std::move(p_options));
}

Ref<ROImageViewVK> RendGraphVK::register_image(std::string_view p_key, RefRes<RUTexture> p_texture) {
    return register_image(p_key, RDParamsImageVK{.texture = require_resource_key(p_texture.get(), "texture", p_key)});
}

Ref<ROGraphicsPipelineVK> RendGraphVK::register_graphics_pipeline(
    std::string_view p_key, RefRes<RUGraphicsPipeline> p_pipeline, RDParamsGraphicsPipelineVK p_options) {
    p_options.pipeline = require_resource_key(p_pipeline.get(), "graphics pipeline", p_key);
    return register_graphics_pipeline(p_key, std::move(p_options));
}

Ref<ROComputePipelineVK> RendGraphVK::register_compute_pipeline(
    std::string_view p_key, RefRes<RUShader> p_shader, std::string_view p_variant) {
    return register_compute_pipeline(p_key,
        RDParamsComputePipelineVK{.shader = require_resource_key(p_shader.get(), "shader", p_key), .variant = std::string(p_variant)});
}

RendGraphVK::~RendGraphVK() {
    free_command_buffers();
}

std::string_view RendResViewVK::resolve(std::string_view p_resource_id) const {
    return resource_map != nullptr ? resource_map->resolve(p_resource_id) : p_resource_id;
}

bool RendResViewVK::contains(std::string_view p_resource_id) const {
    auto resource = resources->find(resolve(p_resource_id));
    return resource != resources->end() && resource->second != MEM_NULL &&
           (resource->second->container != MEM_NULL || resource->second->resource_list != MEM_NULL);
}

const RendResVK& RendResViewVK::get(std::string_view p_resource_id) const {
    const std::string_view graph_resource_id = resolve(p_resource_id);
    auto resource = resources->find(graph_resource_id);
    if (resource == resources->end() || resource->second == MEM_NULL ||
        (resource->second->container == MEM_NULL && resource->second->resource_list == MEM_NULL)) {
        if (graph_resource_id != p_resource_id) {
            throw std::runtime_error(
                std::format("Render graph resource was not declared: {} (mapped from {}).", graph_resource_id, p_resource_id));
        }
        throw std::runtime_error(std::format("Render graph resource was not declared: {}.", p_resource_id));
    }
    return *resource->second;
}

DebugDataRows RendResViewVK::desc_debug_data() const {
    RendAlloc* alloc = resources->get_allocator().alloc;
    DebugDataRows rows(alloc);
    for (const auto& [resource_id, resource] : *resources) {
        if (resource == MEM_NULL || resource->container == MEM_NULL) {
            continue;
        }
        DebugDataRows resource_rows = resource->container->desc_debug_data(alloc);
        for (DebugData& row : resource_rows) {
            row.set_value("resource_id", resource_id);
            rows.emplace_back(std::move(row));
        }
    }
    std::sort(rows.begin(), rows.end(), [](const DebugData& p_left, const DebugData& p_right) {
        return std::make_tuple(desc_heap_index(p_left),
                   desc_heap(p_left),
                   desc_resource_id(p_left),
                   desc_slot_index(p_left),
                   desc_type_name(p_left)) < std::make_tuple(desc_heap_index(p_right),
                                                       desc_heap(p_right),
                                                       desc_resource_id(p_right),
                                                       desc_slot_index(p_right),
                                                       desc_type_name(p_right));
    });
    return rows;
}

Ref<RGNode> RendGraphVK::add_node(Unique<IRendTaskVK> p_task) {
    auto node = make_ref<RGNode>(rend_data->alloc, rend_data->alloc);
    node->rend_task = std::move(p_task);
    node->in_queue = node->rend_task->queue_family();
    nodes.emplace_back(node);
    return node;
}

std::string_view RendGraphVK::task_name(std::string_view p_task_id) const {
    for (const auto& node : nodes) {
        if (node->task_id == p_task_id) {
            return node->name;
        }
    }
    throw std::runtime_error("Unknown graph task.");
}

void RendGraphVK::allocate_command_buffers() {
    const uint32_t frames = std::max<uint32_t>(rend_data->frames_in_flight, 1U);
    const size_t total = static_cast<size_t>(frames) * (nodes.size() + 1);
    command_buffers.assign(total, VK_NULL_HANDLE);
    command_buffer_pools.assign(total, VK_NULL_HANDLE);
    for (size_t i = 0; i <= nodes.size(); ++i) {
        const bool completion = i == nodes.size();
        auto queue_family = completion ? QueueFamilyVK::GRAPHICS : nodes[i]->in_queue;
        VkCommandPool command_pool = pool_for(rend_data, queue_family);
        if (command_pool == VK_NULL_HANDLE) {
            throw std::runtime_error(
                std::format("Failed to create command pool for queue family: {}.", std::to_underlying(queue_family)));
        }
        for (uint32_t f = 0; f < frames; ++f) {
            const size_t slot = static_cast<size_t>(f) * (nodes.size() + 1) + i;
            command_buffer_pools[slot] = command_pool;
            VkCommandBufferAllocateInfo alloc_info{};
            alloc_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
            alloc_info.commandPool = command_pool;
            alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            alloc_info.commandBufferCount = 1;
            if (vkAllocateCommandBuffers(rend_data->logic_device, &alloc_info, &command_buffers[slot]) != VK_SUCCESS) {
                throw std::runtime_error("RendGraphVK: failed to allocate command buffer.");
            }
            set_debug_object_name_vk(rend_data,
                                     VK_OBJECT_TYPE_COMMAND_BUFFER,
                                     command_buffers[slot],
                                     std::format("{}[{}]", graph_object_debug_name(resource_key, completion ? "present" : nodes[i]->name), f));
        }
    }
}

void RendGraphVK::free_command_buffers() {
    const bool has_allocated_command_buffer = std::ranges::any_of(command_buffers, [](VkCommandBuffer p_command_buffer) {
        return p_command_buffer != VK_NULL_HANDLE;
    });
    if (has_allocated_command_buffer) {
        vkDeviceWaitIdle(rend_data->logic_device);
    }
    for (size_t i = 0; i < command_buffers.size(); ++i) {
        if (command_buffers[i] != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(rend_data->logic_device, command_buffer_pools[i], 1, &command_buffers[i]);
            command_buffers[i] = VK_NULL_HANDLE;
        }
    }
    command_buffers.clear();
    command_buffer_pools.clear();
}

uint32_t RendGraphVK::terminal_semaphore_index() const {
    if (terminal_semaphores.empty()) {
        throw std::runtime_error("RendGraphVK: terminal semaphores are not allocated.");
    }
    if (rend_data->current_swap_chain_index >= terminal_semaphores.size()) {
        throw std::runtime_error("RendGraphVK: swap-chain image index exceeds terminal semaphore count.");
    }
    return rend_data->current_swap_chain_index;
}

Ref<SemaphoreVK> RendGraphVK::get_terminal_semaphore() const {
    return terminal_semaphores[terminal_semaphore_index()];
}

DebugData RendGraphVK::list_descs() const {
    return make_desc_data(RendResViewVK(&all_resources).desc_debug_data());
}

void RendGraphVK::reset_build() {
    free_command_buffers();
    nodes.clear();
    all_resources.clear();
    rebuild_state->signatures.clear();
    rebuild_state->owned_containers.clear();
    rebuild_state->task_descs.clear();
    rebuild_state->recipe_source.reset();
    rebuild_state->fixed_desc.reset();
    context = RendGraphContextVK::from_rend_data(*rend_data);
}

void RendGraphVK::build_from_recipe(RendGraphRecipeSourceVK p_source) {
    WBE_START_PROFILE(PROFILE_CATEGORY_RENDER, "RendGraphVK::build_from_recipe");
    if (p_source.recipe == MEM_NULL) {
        throw std::runtime_error("RendGraphVK: the recipe of the recipe source is null.");
    }
    if (p_source.bindings == MEM_NULL) {
        throw std::runtime_error("RendGraphVK: the bindings of the recipe source are null.");
    }
    if (p_source.parameters.get_kind() != DataValueKind::MAP) {
        throw std::runtime_error("RendGraphVK: the parameters of the recipe source must be a map.");
    }
    reset_build();
    rebuild_state->recipe_source = std::move(p_source);
    finish_first_build();
}

void RendGraphVK::build_from_desc(RendGraphDescVK p_desc) {
    reset_build();
    rebuild_state->fixed_desc.emplace(std::move(p_desc));
    finish_first_build();
}

void RendGraphVK::finish_first_build() {
    apply_desc(make_desc());

    // Allocate one terminal binary semaphore per swap-chain image. Presentation
    // may retain the wait semaphore until that exact image is acquired again.
    const uint32_t swap_chain_images = std::max<uint32_t>(rend_data->swap_chain_images_count, 1U);
    terminal_semaphores.clear();
    terminal_semaphores.reserve(swap_chain_images);
    for (uint32_t i = 0; i < swap_chain_images; ++i) {
        terminal_semaphores.emplace_back(make_ref<SemaphoreVK>(rend_data->alloc, rend_data, true));
        terminal_semaphores.back()->set_debug_name(std::format("{}[{}]", graph_object_debug_name(resource_key, "terminal"), i));
    }
}

RendGraphDescVK RendGraphVK::make_desc() {
    WBE_START_PROFILE(PROFILE_CATEGORY_RENDER, "RendGraphVK::make_desc");
    if (rebuild_state->fixed_desc.has_value()) {
        return *rebuild_state->fixed_desc;
    }
    if (!rebuild_state->recipe_source.has_value()) {
        throw std::runtime_error("RendGraphVK: the graph has not been built from a recipe or a descriptor.");
    }
    const RendGraphRecipeSourceVK& source = *rebuild_state->recipe_source;
    const std::string_view recipe_key = source.recipe->resource_key != nullptr ? std::string_view(source.recipe->resource_key)
                                                                               : std::string_view("<anonymous>");
    const RendRecipeContextVK facts = RendGraphScriptVK::get_recipe_context(*rend_data, context);
    Ref<IRendGraphBindingsVK> bindings = source.bindings;
    RendGraphPreparedBindingsVK prepared = bindings->prepare(*rend_data, facts);
    const DataValue recipe_context = make_recipe_context(std::move(prepared.context), facts, recipe_key);
    const DataValue recipe = RendGraphScriptVK::run(*source.recipe, recipe_context, source.parameters);
    // Renderer-owned imports are acquired again for every build, so a rebuild sees the renderer's current objects.
    Ref<ROCMultislots> swap_chain;
    if (recipe_declares_import(recipe, REND_RES_SWAP_CHAIN) && !prepared.imports.contains(REND_RES_SWAP_CHAIN)) {
        RendererVK* renderer = RendererVK::get_singleton();
        if (renderer == nullptr || renderer->get_rend_context() != rend_data) {
            throw std::runtime_error(std::format(
                "RendGraphVK: recipe '{}' imports '{}', but the graph's renderer is unavailable.", recipe_key, REND_RES_SWAP_CHAIN));
        }
        swap_chain = renderer->acquire_swap_chain_image_view_container();
        prepared.imports.add(REND_RES_SWAP_CHAIN, swap_chain);
    }
    stdout_log(WBE_CHANNEL_DEBUG)
        ->message(std::format("Compiling render graph '{}' from recipe '{}' for a {}x{} swap chain.",
            resource_key,
            recipe_key,
            context.swap_chain_extent.width,
            context.swap_chain_extent.height));
    return RendGraphRecipeBuilderVK().build(recipe, prepared.imports, rend_data, this);
}

TypeID RendGraphVK::get_type_uuid() const {
    return TypeUUID<RendGraphVK>::UUID;
}

Ref<IRendGraphBindingsVK> RendGraphVK::get_bindings() const {
    if (!rebuild_state->recipe_source.has_value()) {
        return MEM_NULL;
    }
    return rebuild_state->recipe_source->bindings;
}

Map<std::string, Ref<RendResVK>, RendAlloc> RendGraphVK::index_resources(const RendGraphDescVK& p_desc) {
    Map<std::string, Ref<RendResVK>, RendAlloc> resources_by_id(rend_data->alloc);
    resources_by_id.reserve(p_desc.resources.size());
    for (const auto& resource_desc : p_desc.resources) {
        if (resource_desc.res_id.empty()) {
            throw std::runtime_error("RendGraphVK: resource id is empty.");
        }
        if (resource_desc.resource_list != MEM_NULL) {
            if (resource_desc.container != MEM_NULL) {
                throw std::runtime_error(
                    std::format("RendGraphVK: aggregate resource '{}' also has a concrete container.", resource_desc.res_id));
            }
            register_resource_list(&resources_by_id, rend_data->alloc, resource_desc.res_id, resource_desc.resource_list);
            continue;
        }
        if (resource_desc.container == MEM_NULL) {
            throw std::runtime_error(
                std::format("RendGraphVK: resource '{}' must be bound before graph build.", resource_desc.res_id));
        }
        if (resource_desc.container->get_resource_type_id() != resource_desc.res_type_id) {
            throw std::runtime_error(
                std::format("RendGraphVK: resource container type does not match declaration for '{}'.", resource_desc.res_id));
        }
        if (resources_by_id.contains(resource_desc.res_id)) {
            throw std::runtime_error(std::format("RendGraphVK: duplicate resource id: {}.", resource_desc.res_id));
        }
        auto resource_ref = make_ref<RendResVK>(rend_data->alloc);
        resource_ref->res_id = resource_desc.res_id;
        resource_ref->res_type_id = resource_desc.res_type_id;
        resource_ref->container = resource_desc.container;
        resources_by_id.emplace(resource_desc.res_id, std::move(resource_ref));
    }
    return resources_by_id;
}

void RendGraphVK::bind_owned_resource(std::string_view p_resource_id, Ref<IRendObjectContainer> p_container) {
    if (all_resources.contains(p_resource_id)) {
        throw std::runtime_error(std::format("RendGraphVK: duplicate resource id: {}.", p_resource_id));
    }
    auto resource = make_ref<RendResVK>(rend_data->alloc);
    resource->res_id = p_resource_id;
    resource->res_type_id = p_container->get_resource_type_id();
    resource->container = std::move(p_container);
    all_resources.emplace(std::string(p_resource_id), std::move(resource));
}

Ref<IRendObjectContainer> RendGraphVK::create_container(
    std::string_view p_resource_id, bool p_per_frame, IRendObjectContainer::Factory p_factory) const {
    // Register every object the container creates, including ones recreated after the context changes, as
    // `<graph key>.<id>`, or `<graph key>.<id>[<slot>]` for each frame's copy, then name it by its debug name the same way.
    // The debug name is looked up when the object is created, so a recreated object takes the current build's name.
    IRendObjectContainer::Factory factory =
        [this, inner = std::move(p_factory), resource_id = std::string(p_resource_id), p_per_frame](uint32_t p_slot) {
            Ref<IRendObject> result = inner(p_slot);
            if (result == MEM_NULL) {
                return result;
            }
            const auto slot_suffix = [p_per_frame, p_slot](std::string p_name) {
                return p_per_frame ? std::format("{}[{}]", p_name, p_slot) : p_name;
            };
            if (!resource_key.empty() && rend_data->rend_cache != nullptr) {
                rend_data->rend_cache->insert(slot_suffix(std::format("{}.{}", resource_key, resource_id)), result);
            }
            const auto debug_name = rebuild_state->debug_names.find(resource_id);
            const std::string_view name = debug_name != rebuild_state->debug_names.end() ? std::string_view(debug_name->second)
                                                                                         : std::string_view(resource_id);
            result->set_debug_name(slot_suffix(resource_key.empty() ? std::string(name) : std::format("{}.{}", resource_key, name)));
            return result;
        };
    if (p_per_frame) {
        const uint32_t frames = std::max<uint32_t>(rend_data->frames_in_flight, 1U);
        return make_ref<ROCMultislots>(rend_data->alloc, rend_data->alloc, frames, std::move(factory));
    }
    return make_ref<ROCSingle>(rend_data->alloc, std::move(factory));
}

void RendGraphVK::apply_desc(const RendGraphDescVK& p_desc) {
    WBE_START_PROFILE(PROFILE_CATEGORY_RENDER, "RendGraphVK::apply_desc");
    Map<std::string, Ref<RendResVK>, RendAlloc> imports = index_resources(p_desc);
    validate_graph_resource_ids(p_desc, imports);
    RendGraphResourceDiffVK::Signatures next = evaluate_signatures(p_desc, imports, context, rend_data->alloc);
    const RendGraphResourceDiffVK::Actions actions =
        RendGraphResourceDiffVK::plan(rebuild_state->signatures, next, rend_data->alloc);

    // The new configuration is valid; switch to it. Containers create their objects from these signatures.
    for (const auto& [export_name, resource_id] : p_desc.exports) {
        if (!imports.contains(resource_id) && !next.contains(resource_id)) {
            throw std::runtime_error(std::format(
                "RendGraphVK: export '{}' names resource '{}', which the graph does not declare.", export_name, resource_id));
        }
    }
    rebuild_state->signatures = std::move(next);
    rebuild_state->debug_names = p_desc.debug_names;
    rebuild_state->exports = p_desc.exports;
    all_resources = std::move(imports);
    auto& owned_containers = rebuild_state->owned_containers;
    for (auto container = owned_containers.begin(); container != owned_containers.end();) {
        const auto signature = rebuild_state->signatures.find(container->first);
        if (signature == rebuild_state->signatures.end() || signature->second.kind == RendResKindVK::IMPORT) {
            container = owned_containers.erase(container);
        } else {
            ++container;
        }
    }
    // Views come after images, because they view the objects of their image's container.
    for (const RendBufferDeclVK& buffer_decl : p_desc.buffers) {
        apply_owned_resource(buffer_decl.res_id, actions.find(buffer_decl.res_id)->second);
    }
    for (const RendImageDeclVK& image_decl : p_desc.images) {
        apply_owned_resource(image_decl.res_id, actions.find(image_decl.res_id)->second);
    }
    for (const RendImageViewDeclVK& view_decl : p_desc.image_views) {
        apply_owned_resource(view_decl.res_id, actions.find(view_decl.res_id)->second);
    }
    for (const RendSamplerDeclVK& sampler_decl : p_desc.samplers) {
        apply_owned_resource(sampler_decl.res_id, actions.find(sampler_decl.res_id)->second);
    }
    rebuild_state->task_descs = p_desc.tasks;
    build_tasks(rebuild_state->task_descs);
}

void RendGraphVK::apply_owned_resource(std::string_view p_resource_id, RendResRebuildActionVK p_action) {
    const auto signature = rebuild_state->signatures.find(p_resource_id);
    WBE_DEBUG_ASSERT(signature != rebuild_state->signatures.end());
    auto owned = rebuild_state->owned_containers.find(p_resource_id);
    Ref<IRendObjectContainer> container;
    if (p_action == RendResRebuildActionVK::CREATE || p_action == RendResRebuildActionVK::REPLACE ||
        owned == rebuild_state->owned_containers.end()) {
        container = create_container(p_resource_id,
            signature->second.per_frame,
            [this, resource_id = std::string(p_resource_id)](uint32_t p_slot) -> Ref<IRendObject> {
                return create_owned_object(resource_id, p_slot);
            });
        rebuild_state->owned_containers.insert_or_assign(std::string(p_resource_id), container);
    } else {
        container = owned->second;
        bool recreate = p_action == RendResRebuildActionVK::RECREATE;
        if (!recreate && signature->second.kind == RendResKindVK::IMAGE_VIEW) {
            const auto image = all_resources.find(signature->second.image_id);
            WBE_DEBUG_ASSERT(image != all_resources.end());
            recreate = view_image_changed(container, image->second->container);
        }
        if (recreate) {
            container->recreate();
        }
    }
    bind_owned_resource(p_resource_id, std::move(container));
}

Ref<IRendObject> RendGraphVK::create_owned_object(std::string_view p_resource_id, uint32_t p_slot) const {
    const auto signature = rebuild_state->signatures.find(p_resource_id);
    WBE_DEBUG_ASSERT(signature != rebuild_state->signatures.end());
    const RendResSignatureVK& resource = signature->second;
    switch (resource.kind) {
    case RendResKindVK::BUFFER:
        return make_buffer(rend_data, p_resource_id, std::get<RendBufferDescVK>(resource.desc));
    case RendResKindVK::IMAGE:
        return make_image(rend_data, p_resource_id, std::get<RendImageDescVK>(resource.desc));
    case RendResKindVK::IMAGE_VIEW: {
        const auto image_resource = all_resources.find(resource.image_id);
        WBE_DEBUG_ASSERT(image_resource != all_resources.end() && image_resource->second->container != MEM_NULL);
        Ref<ROImageVK> image = image_resource->second->container->get(p_slot).dynamic_cast_ref<ROImageVK>();
        WBE_DEBUG_ASSERT(image != MEM_NULL);
        return make_image_view(image, p_resource_id, resource.image_id, std::get<RendImageViewDescVK>(resource.desc));
    }
    case RendResKindVK::SAMPLER:
        return rend_data->create_sampler(make_sampler_builder(std::get<RendSamplerDescVK>(resource.desc)));
    case RendResKindVK::IMPORT:
        break;
    }
    throw std::runtime_error(std::format("RendGraphVK: resource '{}' is not owned by the graph.", p_resource_id));
}

void RendGraphVK::update_context(const RendGraphContextVK& p_context) {
    if (p_context == context) {
        return;
    }
    context = p_context;
    rebuild();
}

void RendGraphVK::rebuild() {
    WBE_START_PROFILE(PROFILE_CATEGORY_RENDER, "RendGraphVK::rebuild");
    apply_desc(make_desc());
}

std::string_view RendGraphVK::resource_name(std::string_view p_resource_id) const {
    const auto debug_name = rebuild_state->debug_names.find(p_resource_id);
    return debug_name == rebuild_state->debug_names.end() ? p_resource_id : std::string_view(debug_name->second);
}

Ref<IRendObjectContainer> RendGraphVK::acquire_resource(std::string_view p_export_name) const {
    const auto exported = rebuild_state->exports.find(p_export_name);
    if (exported == rebuild_state->exports.end()) {
        throw std::runtime_error(std::format("RendGraphVK: no resource is exported as '{}'.", p_export_name));
    }
    auto resource = all_resources.find(exported->second);
    if (resource == all_resources.end() || resource->second == MEM_NULL || resource->second->container == MEM_NULL) {
        throw std::runtime_error(std::format(
            "RendGraphVK: export '{}' names resource '{}', which has no container.", p_export_name, exported->second));
    }
    return resource->second->container;
}

void RendGraphVK::build_tasks(
    const Vector<RendTaskDescVK, RendAlloc>& p_tasks) {
    WBE_START_PROFILE(PROFILE_CATEGORY_RENDER, "RendGraphVK::build_tasks");
    free_command_buffers();
    nodes.clear();

    instantiate_tasks(p_tasks);
    build_synchronization();

    allocate_command_buffers();
}

void RendGraphVK::instantiate_tasks(const Vector<RendTaskDescVK, RendAlloc>& p_tasks) {
    Vector<RendTaskID, RendAlloc> task_ids(rend_data->alloc);
    task_ids.reserve(p_tasks.size());
    for (const auto& task_desc : p_tasks) {
        if (task_desc.task_id.empty()) {
            throw std::runtime_error("RendGraphVK: task id is empty.");
        }
        if (std::find(task_ids.begin(), task_ids.end(), task_desc.task_id) != task_ids.end()) {
            throw std::runtime_error(std::format("RendGraphVK: duplicate task id: {}.", task_desc.task_id));
        }
        task_ids.emplace_back(task_desc.task_id);
    }
    for (const auto& task_desc : p_tasks) {
        if (task_desc.factory == nullptr) {
            throw std::runtime_error(std::format("RendGraphVK: task factory is missing for: {}.", task_desc.task_id));
        }
        Unique<IRendTaskVK> task = task_desc.factory(context);
        if (task.is_null()) {
            throw std::runtime_error(std::format("RendGraphVK: task factory returned null for: {}.", task_desc.task_id));
        }
        Ref<RGNode> node = add_node(std::move(task));
        node->task_id = task_desc.task_id;
        node->name = task_desc.debug_name.empty() ? task_desc.task_id : task_desc.debug_name;
        node->resource_map = task_desc.resource_map;
        node->rend_task->bind_resources(RendResViewVK(&all_resources, &node->resource_map));
        node->rend_task->append_accesses(node->reads, node->writes);
        normalize_task_accesses(node);
        node->resource_map.validate_all_used(node->task_id);
        for (const ResAccessVK& access : node->reads) {
            validate_declared_resource(all_resources, *node, access, false);
        }
        for (const ResAccessVK& access : node->writes) {
            validate_declared_resource(all_resources, *node, access, true);
        }
    }
}

void RendGraphVK::normalize_task_accesses(Ref<RGNode> p_node) const {
    // Resolve task-local identifiers through the task's resource map, then expand aggregate resource lists.
    auto normalize = [this, &p_node](Vector<ResAccessVK, RendAlloc>& p_accesses) {
        Vector<ResAccessVK, RendAlloc> normalized(rend_data->alloc);
        for (const ResAccessVK& access : p_accesses) {
            for (std::string& resource_id : expand_resource_id(p_node->resource_map.resolve(access.res_id))) {
                normalized.push_back({.res_id = std::move(resource_id), .usage = access.usage, .shader_stages = access.shader_stages});
            }
        }
        p_accesses = std::move(normalized);
    };
    normalize(p_node->reads);
    normalize(p_node->writes);
}

Vector<std::string, RendAlloc> RendGraphVK::expand_resource_id(std::string_view p_resource_id) const {
    Vector<std::string, RendAlloc> result(rend_data->alloc);
    auto resource = all_resources.find(p_resource_id);
    if (resource == all_resources.end() || resource->second == MEM_NULL || resource->second->resource_list == MEM_NULL) {
        result.emplace_back(p_resource_id);
        return result;
    }
    for (size_t index = 0; index < resource->second->resource_list->get_resource_count(); ++index) {
        result.push_back(std::format("{}[{}]", p_resource_id, index));
    }
    return result;
}

void RendGraphVK::build_synchronization() {
    // Views of one image and imports of one object share a history. Use a representative graph id
    // so barriers still resolve the current frame's object when recorded.
    Map<const IRendObject*, std::string, RendAlloc> identities(rend_data->alloc);
    Vector<RGSyncInputVK, RendAlloc> inputs(rend_data->alloc);
    inputs.reserve(nodes.size());
    for (auto& node : nodes) {
        node->sync.queue_index = graph_queue_index(*rend_data, queue_for(rend_data, node->in_queue));
        inputs.push_back({&node->sync, Map<std::string, RGAccessVK, RendAlloc>(rend_data->alloc)});
        auto merge = [&](const ResAccessVK& p_access, bool p_write) {
            auto object = resolve_rend_object(*all_resources.at(p_access.res_id), 0);
            auto view = object.dynamic_cast_ref<ROImageViewVK>();
            const IRendObject* identity = object.get();
            if (view != MEM_NULL && view->fields().image != MEM_NULL) {
                identity = view->fields().image.get();
            }
            const auto& id = identity == nullptr ? p_access.res_id : identities.try_emplace(identity, p_access.res_id).first->second;
            auto& access = inputs.back().accesses[id];
            auto scope = resource_scope(p_access, p_write, node->in_queue);
            access.stage |= scope.stage;
            (p_write ? access.writes : access.reads) |= scope.access;
        };
        for (const auto& read : node->reads) {
            merge(read, false);
        }
        for (const auto& write : node->writes) {
            merge(write, true);
        }
    }
    compile_graph_sync(rend_data->alloc, inputs, frame_sync);
}

void RendGraphVK::execute(uint64_t /*p_frame_index*/,
    double p_delta,
    std::span<const VkSemaphoreSubmitInfo> p_extra_waits_first_submit,
    std::span<const VkSemaphoreSubmitInfo> p_extra_signals_last_submit) {
    WBE_START_PROFILE(PROFILE_CATEGORY_RENDER, "RendGraphVK::execute");
    update_context(RendGraphContextVK::from_rend_data(*rend_data));
    if (rend_data->graph_timelines == nullptr) {
        throw std::runtime_error("Graph queue timelines are unavailable.");
    }
    auto& timelines = *rend_data->graph_timelines;
    std::array<uint64_t, EnumReflection<QueueFamilyVK>::ENUMERATORS.size()> base{};
    for (size_t q = 0; q < timelines.size(); ++q) {
        base[q] = timelines[q].reserve(frame_sync.counts[q]);
    }

    Vector<VkSemaphoreSubmitInfo, RendAlloc> waits(rend_data->alloc);
    Vector<VkSemaphoreSubmitInfo, RendAlloc> signals(rend_data->alloc);
    for (size_t i = 0; i < nodes.size(); ++i) {
        auto& node = nodes[i];
        auto command = acquire_node_command_buffer(i);
        record_node(node, command, RendResViewVK(&all_resources), p_delta);
        waits.clear();
        signals.clear();
        if (node->in_queue == QueueFamilyVK::GRAPHICS) {
            waits.insert(waits.end(), p_extra_waits_first_submit.begin(), p_extra_waits_first_submit.end());
            p_extra_waits_first_submit = {};
        }
        for (const auto& wait : node->sync.waits) {
            waits.push_back(timelines[wait.queue_index].semaphore->get_submit_info(wait.stage, base[wait.queue_index] + wait.submission_index));
        }
        const size_t q = node->sync.queue_index;
        signals.push_back(timelines[q].semaphore->get_submit_info(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, base[q] + node->sync.submission_index));
        submit_node(command, node->in_queue, waits, signals, VK_NULL_HANDLE);
    }

    // A separate graphics submission can wait even for compute work that depends on the last draw.
    waits.assign(p_extra_waits_first_submit.begin(), p_extra_waits_first_submit.end());
    for (const auto& wait : frame_sync.waits) {
        waits.push_back(timelines[wait.queue_index].semaphore->get_submit_info(wait.stage, base[wait.queue_index] + wait.submission_index));
    }
    signals.assign(p_extra_signals_last_submit.begin(), p_extra_signals_last_submit.end());
    signals.push_back(get_terminal_semaphore()->get_submit_info(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT));
    auto command = acquire_node_command_buffer(nodes.size());
    VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if (vkBeginCommandBuffer(command, &begin) != VK_SUCCESS) {
        throw std::runtime_error("Failed to begin frame completion.");
    }
    record_present_transition(command);
    if (vkEndCommandBuffer(command) != VK_SUCCESS) {
        throw std::runtime_error("Failed to end frame completion.");
    }
    submit_node(command, QueueFamilyVK::GRAPHICS, waits, signals, rend_data->in_flight_fence);
}

VkCommandBuffer RendGraphVK::acquire_node_command_buffer(size_t p_node_index) {
    const size_t command_buffer_index = static_cast<size_t>(rend_data->current_frame_slot) * (nodes.size() + 1) + p_node_index;
    VkCommandBuffer command_buffer = command_buffers[command_buffer_index];
    if (vkResetCommandBuffer(command_buffer, 0) != VK_SUCCESS) {
        throw std::runtime_error("RendGraphVK: failed to reset command buffer.");
    }
    return command_buffer;
}

void RendGraphVK::record_node(
    Ref<RGNode> p_node, VkCommandBuffer p_command_buffer, const RendResViewVK& p_resources, double p_delta) {
    WBE_START_PROFILE(PROFILE_CATEGORY_RENDER, "RendGraphVK::record_node");
    // Record all barriers and task work for one node into its per-frame primary command buffer.
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    if (vkBeginCommandBuffer(p_command_buffer, &begin_info) != VK_SUCCESS) {
        throw std::runtime_error("RendGraphVK: failed to begin command buffer.");
    }
    if (rend_data->rend_plugins != nullptr) {
        for (auto& plugin : *rend_data->rend_plugins) {
            plugin->on_before_task_recorded(p_command_buffer, *this, p_node->task_id, p_node->in_queue);
        }
    }
    if (rend_data->desc_heap_alloc == nullptr) {
        throw std::runtime_error("RendGraphVK: descriptor heap allocator is unavailable.");
    }
    rend_data->desc_heap_alloc->bind_heaps(
        p_command_buffer, rend_data->resource_desc_heap_id, rend_data->sampler_desc_heap_id);

    record_general_transition(p_command_buffer, p_node, p_resources);
    record_barriers(p_command_buffer, p_node, p_resources);

    p_node->rend_task->record(p_command_buffer, p_delta);

    if (rend_data->rend_plugins != nullptr) {
        for (auto& plugin : *rend_data->rend_plugins) {
            plugin->on_after_task_recorded(p_command_buffer, *this, p_node->task_id, p_node->in_queue);
        }
    }

    if (vkEndCommandBuffer(p_command_buffer) != VK_SUCCESS) {
        throw std::runtime_error("RendGraphVK: failed to end command buffer.");
    }
}

void RendGraphVK::record_general_transition(VkCommandBuffer p_command_buffer, Ref<RGNode> p_node, const RendResViewVK& p_resources) {
    // We're already using unified shader layout, but we still need an explicit transition out of UNDEFINED/PRESENT.
    QueueFamilyVK queue_family = node_queue_family(p_node);
    for (const auto& write : p_node->writes) {
        const auto& bound_resource = p_resources.get(write.res_id);
        auto image_view = resolve_rend_object(bound_resource, rend_data->current_frame_slot).dynamic_cast_ref<ROImageViewVK>();
        if (image_view == MEM_NULL || image_view->fields().image == MEM_NULL) {
            continue;
        }
        Ref<ROImageVK> image = image_view->fields().image;
        if (image->fields().image_layout == VK_IMAGE_LAYOUT_GENERAL) {
            // Filter out images that are already in general layout.
            continue;
        }
        ResourceScopeVK write_scope = resource_scope(write, true, queue_family);
        // The source stage chains the transition after semaphore waits at the write stage, such as swap-chain acquisition.
        ROImageVK::MemoryBarrierBuilder()
            .set_src_access(VK_ACCESS_2_NONE, write_scope.stage)
            .set_dst_access(write_scope.access, write_scope.stage)
            .set_subresource_range(image_view->fields().subresource_range)
            .set_new_layout(VK_IMAGE_LAYOUT_GENERAL)
            .set_image(image)
            .apply_barrier(p_command_buffer);
    }
}

void RendGraphVK::record_barriers(VkCommandBuffer p_command_buffer, Ref<RGNode> p_node, const RendResViewVK& p_resources) const {
    if (p_node->sync.barriers.empty()) {
        return;
    }
    VkMemoryBarrier2 memory_barrier{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    Vector<VkBufferMemoryBarrier2, RendAlloc> buffer_barriers(rend_data->alloc);
    Vector<VkImageMemoryBarrier2, RendAlloc> image_barriers(rend_data->alloc);
    for (const RGBarrierVK& barrier : p_node->sync.barriers) {
        Ref<IRendObject> resource = resolve_rend_object(p_resources.get(barrier.res_id), rend_data->current_frame_slot);
        if (auto buffer = resource.dynamic_cast_ref<ROBufferVK>(); buffer != MEM_NULL) {
            buffer_barriers.push_back(VkBufferMemoryBarrier2{
                .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
                .srcStageMask = barrier.src_stage,
                .srcAccessMask = barrier.src_access,
                .dstStageMask = barrier.dst_stage,
                .dstAccessMask = barrier.dst_access,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .buffer = buffer->get_buffer(),
                .offset = 0,
                .size = VK_WHOLE_SIZE,
            });
            continue;
        }
        auto image_view = resource.dynamic_cast_ref<ROImageViewVK>();
        if (image_view != MEM_NULL && image_view->fields().image != MEM_NULL &&
            image_view->fields().image->fields().image_layout == VK_IMAGE_LAYOUT_GENERAL) {
            // Different views may alias the same image, so the barrier covers every mip level and layer.
            image_barriers.push_back(VkImageMemoryBarrier2{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                .srcStageMask = barrier.src_stage,
                .srcAccessMask = barrier.src_access,
                .dstStageMask = barrier.dst_stage,
                .dstAccessMask = barrier.dst_access,
                .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image_view->fields().image->get_image(),
                .subresourceRange =
                    VkImageSubresourceRange{
                        .aspectMask = image_view->fields().subresource_range.aspectMask,
                        .baseMipLevel = 0,
                        .levelCount = VK_REMAINING_MIP_LEVELS,
                        .baseArrayLayer = 0,
                        .layerCount = VK_REMAINING_ARRAY_LAYERS,
                    },
            });
            continue;
        }
        // Other resources, and images outside the unified layout, are covered by a global memory barrier.
        memory_barrier.srcStageMask |= barrier.src_stage;
        memory_barrier.srcAccessMask |= barrier.src_access;
        memory_barrier.dstStageMask |= barrier.dst_stage;
        memory_barrier.dstAccessMask |= barrier.dst_access;
    }
    const bool has_memory_barrier = memory_barrier.srcStageMask != VK_PIPELINE_STAGE_2_NONE;
    VkDependencyInfo dependency_info{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .memoryBarrierCount = has_memory_barrier ? 1U : 0U,
        .pMemoryBarriers = has_memory_barrier ? &memory_barrier : nullptr,
        .bufferMemoryBarrierCount = static_cast<uint32_t>(buffer_barriers.size()),
        .pBufferMemoryBarriers = buffer_barriers.data(),
        .imageMemoryBarrierCount = static_cast<uint32_t>(image_barriers.size()),
        .pImageMemoryBarriers = image_barriers.data(),
    };
    vkCmdPipelineBarrier2(p_command_buffer, &dependency_info);
}

void RendGraphVK::record_present_transition(VkCommandBuffer p_command_buffer) {
    // WSI presentation still requires PRESENT_SRC_KHR even when unified image layouts are enabled.
    RendererVK* renderer = RendererVK::get_singleton();
    if (renderer == nullptr) {
        throw std::runtime_error("RendGraphVK: renderer singleton is unavailable.");
    }
    Ref<ROCMultislots> swap_chain_image_views = renderer->acquire_swap_chain_image_view_container();
    auto image_view = swap_chain_image_views->get(rend_data->current_frame_slot).dynamic_cast_ref<ROImageViewVK>();
    if (image_view == MEM_NULL || image_view->fields().image == MEM_NULL) {
        throw std::runtime_error("RendGraphVK: swap-chain image-view container did not resolve to an image view.");
    }

    Ref<ROImageVK> image = image_view->fields().image;
    if (!image->fields().is_swap_chain_image) {
        throw std::runtime_error("RendGraphVK: swap-chain image resource does not reference a swap-chain image.");
    }

    // For the swapchain image, apply a barrier that transfers it into VK_IMAGE_LAYOUT_PRESENT_SRC_KHR.
    ROImageVK::MemoryBarrierBuilder()
        .set_src_access(VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT)
        .set_dst_access(VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_NONE)
        .set_subresource_range(image_view->fields().subresource_range)
        .set_new_layout(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)
        .set_image(image)
        .apply_barrier(p_command_buffer);
}

void RendGraphVK::submit_node(VkCommandBuffer p_command_buffer,
    QueueFamilyVK p_queue_family,
    const Vector<VkSemaphoreSubmitInfo, RendAlloc>& p_waits,
    const Vector<VkSemaphoreSubmitInfo, RendAlloc>& p_signals,
    VkFence p_fence) {
    WBE_START_PROFILE(PROFILE_CATEGORY_RENDER, "RendGraphVK::submit_node");
    VkCommandBufferSubmitInfo command_buffer_submit_info{};
    command_buffer_submit_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    command_buffer_submit_info.commandBuffer = p_command_buffer;

    VkSubmitInfo2 submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submit_info.waitSemaphoreInfoCount = static_cast<uint32_t>(p_waits.size());
    submit_info.pWaitSemaphoreInfos = p_waits.data();
    submit_info.commandBufferInfoCount = 1;
    submit_info.pCommandBufferInfos = &command_buffer_submit_info;
    submit_info.signalSemaphoreInfoCount = static_cast<uint32_t>(p_signals.size());
    submit_info.pSignalSemaphoreInfos = p_signals.data();

    VkQueue queue = queue_for(rend_data, p_queue_family);
    auto result = vkQueueSubmit2(queue, 1, &submit_info, p_fence);
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::format("RendGraphVK: vkQueueSubmit2 failed: {}", string_VkResult(result)));
    }
}

} // namespace WhiteBirdEngine
