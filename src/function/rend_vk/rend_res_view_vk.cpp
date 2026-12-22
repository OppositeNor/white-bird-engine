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
#include "function/rend_vk/rend_res_view_vk.hh"
#include "core/alloc/i_alloc.hh"
#include "function/render/debug_data.hh"
#include "function/render/rend_defs.hh"
#include <algorithm>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace WhiteBirdEngine {

namespace {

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

} // namespace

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
        return std::make_tuple(
                   desc_heap_index(p_left), desc_heap(p_left), desc_resource_id(p_left), desc_slot_index(p_left), desc_type_name(p_left)) <
               std::make_tuple(
                   desc_heap_index(p_right), desc_heap(p_right), desc_resource_id(p_right), desc_slot_index(p_right), desc_type_name(p_right));
    });
    return rows;
}

} // namespace WhiteBirdEngine
