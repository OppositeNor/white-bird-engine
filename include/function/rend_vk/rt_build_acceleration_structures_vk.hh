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
#ifndef WBE_FILE_RT_BUILD_ACCELERATION_STRUCTURES_VK_HH
#define WBE_FILE_RT_BUILD_ACCELERATION_STRUCTURES_VK_HH

#include "core/alloc/stl_alloc.hh"
#include "function/rend_vk/i_rend_task_vk.hh"
#include "function/rend_vk/rend_context_vk.hh"
#include "function/rend_vk/rend_vk_defs.hh"
#include "function/render/rend_defs.hh"

#include <string>
#include <string_view>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

/**
 * @class RTBuildAccelerationStructuresVK
 * @brief Render task that records one prepared acceleration-structure build sequence.
 */
class RTBuildAccelerationStructuresVK final : public IRendTaskVK {
public:
    RTBuildAccelerationStructuresVK() = delete;
    virtual ~RTBuildAccelerationStructuresVK() override = default;
    RTBuildAccelerationStructuresVK(const RTBuildAccelerationStructuresVK&) = delete;
    RTBuildAccelerationStructuresVK(RTBuildAccelerationStructuresVK&&) noexcept = delete;
    RTBuildAccelerationStructuresVK& operator=(const RTBuildAccelerationStructuresVK&) = delete;
    RTBuildAccelerationStructuresVK& operator=(RTBuildAccelerationStructuresVK&&) noexcept = delete;

    RTBuildAccelerationStructuresVK(
        const RendContextVK* p_rend_data, std::string_view p_acceleration_structure_resource_id, GPUJobVK p_record_job);

    virtual QueueFamilyVK queue_family() const override {
        return QueueFamilyVK::GRAPHICS;
    }

    virtual void append_accesses(Vector<ResAccessVK, RendAlloc>& p_reads, Vector<ResAccessVK, RendAlloc>& p_writes) const override;

    virtual void record(VkCommandBuffer p_command_buffer, double p_delta) override;

private:
    const RendContextVK* rend_data = nullptr;
    std::string acceleration_structure_resource_id;
    GPUJobVK record_job;
};

} // namespace WhiteBirdEngine

#endif
