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
#include "function/rend_vk/binary_semaphore_vk.hh"
#include "function/rend_vk/semaphore_vk.hh"
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

BinarySemaphoreVK::BinarySemaphoreVK(const RendContextVK* p_rend_data) : SemaphoreVK(p_rend_data, VK_SEMAPHORE_TYPE_BINARY) {
}

} // namespace WhiteBirdEngine
