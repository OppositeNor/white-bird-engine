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
#include "function/rend_vk/i_rend_task_vk.hh"
#include "core/alloc/stl_alloc.hh"
#include "function/rend_vk/rend_graph_sync_vk.hh"
#include "function/render/rend_defs.hh"
#include <stdexcept>

namespace WhiteBirdEngine {

void IRendTaskVK::prepare_execution(const ResourceAccessCompiler& p_compile) {
    resource_access.reset();
    if (p_compile) {
        resource_access.emplace(p_compile(*this));
    }
}

const Vector<RGIndexedAccessVK, RendAlloc>* IRendTaskVK::get_resource_access() const {
    if (!resource_access.has_value()) {
        throw std::logic_error("IRendTaskVK: resource accesses have not been compiled.");
    }
    return &*resource_access;
}

} // namespace WhiteBirdEngine
