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
#include "function/rend_vk/barrier_vk.hh"
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

void BarrierVK::add_memory(VkPipelineStageFlags2 p_source_stage,
    VkAccessFlags2 p_source_access,
    VkPipelineStageFlags2 p_destination_stage,
    VkAccessFlags2 p_destination_access) {
    memory.srcStageMask |= p_source_stage;
    memory.srcAccessMask |= p_source_access;
    memory.dstStageMask |= p_destination_stage;
    memory.dstAccessMask |= p_destination_access;
}

} // namespace WhiteBirdEngine
