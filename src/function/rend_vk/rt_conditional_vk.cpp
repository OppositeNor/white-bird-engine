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
#include "function/rend_vk/rt_conditional_vk.hh"
#include "core/alloc/stl_alloc.hh"
#include "function/rend_vk/i_rend_task_vk.hh"
#include "function/rend_vk/rend_graph_sync_vk.hh"
#include "function/render/rend_defs.hh"
#include <stdexcept>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

void RTConditionalVK::prepare_child(IRendTaskVK* p_child, const ResourceAccessCompiler& p_compile) {
    prepared_child = p_child;
    if (p_child != nullptr) {
        p_child->prepare_execution(p_compile);
    }
}

IRendTaskVK* RTConditionalVK::get_prepared_child() const {
    if (!prepared_child.has_value()) {
        throw std::logic_error("RTConditionalVK: execution has not been prepared.");
    }
    return *prepared_child;
}

const Vector<RGIndexedAccessVK, RendAlloc>* RTConditionalVK::get_resource_access() const {
    const auto* child = get_prepared_child();
    return child == nullptr ? nullptr : child->get_resource_access();
}

void RTConditionalVK::record(VkCommandBuffer p_command_buffer, double p_delta) {
    if (!prepared_child.has_value()) {
        prepare_execution();
    }
    auto* child = get_prepared_child();
    prepared_child.reset();
    if (child != nullptr) {
        child->record(p_command_buffer, p_delta);
    }
}

} // namespace WhiteBirdEngine
