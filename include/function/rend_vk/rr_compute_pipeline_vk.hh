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
#ifndef WBE_FILE_RR_COMPUTE_PIPELINE_VK_HH
#define WBE_FILE_RR_COMPUTE_PIPELINE_VK_HH

#include "core/data/data_value.hh"
#include "core/memory/reference_strong.hh"
#include "core/memory/unique.hh"
#include "function/rend_vk/rd_params_compute_pipeline_vk.hh"
#include "function/render/i_rend_object.hh"
#include "function/render/i_resource_description.hh"
#include "function/render/rend_defs.hh"
#include "function/render/rr_typed.hh"
#include "utils/utils.hh"
#include <string_view>

namespace WhiteBirdEngine {

class IRendGraph;

/**
 * @class RRComputePipelineVK
 * @brief Registers compute pipelines: compiles the RUShader a RDParamsComputePipelineVK names (ComputePipelineCompilerVK); compute tasks name it by the registration key. Neither copyable nor movable.
 *
 * Compiled objects are shared through the GlobalRendCache. Requires the RendererVK and the ResourceManager; runs on the
 * rendering thread.
 */
class RRComputePipelineVK final : public RRTyped<RDParamsComputePipelineVK> {
public:
    RRComputePipelineVK();
    virtual ~RRComputePipelineVK() override;
    RRComputePipelineVK(const RRComputePipelineVK&) = delete;
    RRComputePipelineVK(RRComputePipelineVK&&) noexcept = delete;
    RRComputePipelineVK& operator=(const RRComputePipelineVK&) = delete;
    RRComputePipelineVK& operator=(RRComputePipelineVK&&) noexcept = delete;

    virtual TypeID get_description_type_uuid() const override;
    virtual Unique<IResourceDescription> deserialize_description(const DataValue& p_description, RendAlloc* p_alloc) const override;

protected:
    /**
     * @throws std::runtime_error If the renderer or the resource manager is unavailable, the source resource is missing, or
     * compiling fails.
     */
    virtual Ref<IRendObject> compile_typed(IRendGraph& p_graph, std::string_view p_key, const RDParamsComputePipelineVK& p_params) override;
};

} // namespace WhiteBirdEngine

#endif
