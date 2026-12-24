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
#include "core/alloc/i_alloc.hh"
#include "core/data/data_value.hh"
#include "core/parser/parser_json.hh"
#include "function/rend_vk/mesh_gpu_data_vk.hh"
#include "function/rend_vk/mesh_resources_vk.hh"
#include "function/rend_vk/rend_context_vk.hh"
#include "function/rend_vk/rend_graph_context_vk.hh"
#include "function/rend_vk/rend_task_registry_vk.hh"
#include "function/rend_vk/rt_graphics_draw_mesh_vk.hh"
#include "function/rend_vk/rt_params_graphics_draw_mesh_vk.hh"
#include "function/rend_vk/vulkan_enums_vk.hh"
#include "function/render/mesh_node_contract.hh"
#include "function/render/rend_defs.hh"
#include "function/render/rend_resource_unit.hh"
#include "generated/enum_reflection.gen.hh"
#include "generated/serializables_sd.gen.hh"
#include "utils/defs.hh"
#include <cstddef>
#include <gtest/gtest.h>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace WhiteBirdEngine {

namespace {

RTParamsGraphicsDrawMeshVK parse_draw_mesh_params(std::string_view p_json) {
    ParserJSON parser;
    parser.parse_from_buffer(p_json);
    RTParamsGraphicsDrawMeshVK result;
    SerializableSD<RTParamsGraphicsDrawMeshVK>::deserialize(parser.get_data(), result);
    return result;
}

std::string create_error(const RTParamsGraphicsDrawMeshVK& p_params, const RendContextVK* p_rend_data) {
    try {
        (void)RTGraphicsDrawMeshVK::create(
            p_rend_data, nullptr, p_params, RendGraphContextVK{.swap_chain_extent = {.width = 64, .height = 64}});
    } catch (const std::runtime_error& p_error) {
        return p_error.what();
    }
    return {};
}

} // namespace

TEST(WBERTGraphicsDrawMeshVKTest, IsRegisteredUnderItsNameAndAlias) {
    EXPECT_TRUE(RendTaskRegistryVK::contains("RTGraphicsDrawMeshVK"));
    EXPECT_TRUE(RendTaskRegistryVK::contains("graphics_draw_mesh"));
}

TEST(WBERTGraphicsDrawMeshVKTest, ParametersNamePartsByAlias) {
    const RTParamsGraphicsDrawMeshVK params = parse_draw_mesh_params(
        R"({"mesh": "sponza", "pipeline": {"default": "gbuffer"}, "parts": ["opaque", "DOUBLE_SIDED", "masked"], "transform": "sponza_transform", "depth_load_op": "load"})");
    EXPECT_EQ(params.mesh, "sponza");
    EXPECT_EQ(params.parts, (std::vector<MeshPartVK>{MeshPartVK::OPAQUE, MeshPartVK::DOUBLE_SIDED, MeshPartVK::MASKED}));
    EXPECT_EQ(params.transform, std::optional<std::string>("sponza_transform"));
    EXPECT_EQ(params.depth_load_op, AttachmentLoadOpVK::LOAD);
    EXPECT_EQ(params.color_load_op, AttachmentLoadOpVK::CLEAR);
    EXPECT_THROW((void)parse_draw_mesh_params(R"({"mesh": "m", "pipeline": {"default": "p"}, "parts": ["translucent"]})"), std::runtime_error);
    EXPECT_THROW((void)parse_draw_mesh_params(R"({"mesh": "m", "pipeline": {"default": "p"}})"), std::runtime_error);
    EXPECT_THROW((void)parse_draw_mesh_params(R"({"mesh": "m", "pipeline": {"default": "p"}, "parts": ["opaque"], "part": "masked"})"),
        std::runtime_error);
}

TEST(WBERTGraphicsDrawMeshVKTest, CreateValidatesPartsBeforeLookingUpResources) {
    RendAlloc alloc(WBE_KI_B(64));
    RendContextVK rend_data(&alloc);
    RTParamsGraphicsDrawMeshVK params = parse_draw_mesh_params(R"({"mesh": "m", "pipeline": {"default": "p"}, "parts": []})");
    EXPECT_NE(create_error(params, &rend_data).find("at least one mesh part"), std::string::npos);
    params.parts = {MeshPartVK::OPAQUE, MeshPartVK::MASKED, MeshPartVK::OPAQUE};
    EXPECT_NE(create_error(params, &rend_data).find("'OPAQUE' is listed more than once"), std::string::npos);
    params.parts = {MeshPartVK::MASKED};
    EXPECT_NE(create_error(params, &rend_data).find("is not on a render graph"), std::string::npos);
}

TEST(WBERTGraphicsDrawMeshVKTest, CreateValidatesPipelineVariantsBeforeLookingUpResources) {
    RendAlloc alloc(WBE_KI_B(64));
    RendContextVK rend_data(&alloc);
    RTParamsGraphicsDrawMeshVK params =
        parse_draw_mesh_params(R"({"mesh": "m", "pipeline": {"default": "p", "tinted": "p_tinted"}, "parts": ["opaque"]})");
    ASSERT_TRUE(params.pipeline.get_kind() == DataValueKind::MAP);
    ASSERT_EQ(params.pipeline.as_map().size(), 2U);
    EXPECT_EQ(params.pipeline.get_value<std::string>("default"), "p");
    EXPECT_EQ(params.pipeline.get_value<std::string>("tinted"), "p_tinted");
    EXPECT_NE(create_error(params, &rend_data).find("is not on a render graph"), std::string::npos);
    // A task may draw only materials of other variants.
    params = parse_draw_mesh_params(R"({"mesh": "m", "pipeline": {"tinted": "p_tinted"}, "parts": ["opaque"]})");
    EXPECT_NE(create_error(params, &rend_data).find("is not on a render graph"), std::string::npos);

    params = parse_draw_mesh_params(R"({"mesh": "m", "pipeline": "p", "parts": ["opaque"]})");
    EXPECT_NE(create_error(params, &rend_data).find("must map pipeline variants to pipeline keys"), std::string::npos);
    params = parse_draw_mesh_params(R"({"mesh": "m", "pipeline": {}, "parts": ["opaque"]})");
    EXPECT_NE(create_error(params, &rend_data).find("must map at least one pipeline variant"), std::string::npos);
    params = parse_draw_mesh_params(R"({"mesh": "m", "pipeline": {"tinted": 3}, "parts": ["opaque"]})");
    EXPECT_NE(create_error(params, &rend_data).find("must map to a pipeline key string"), std::string::npos);
    params = parse_draw_mesh_params(R"({"mesh": "m", "pipeline": {"tinted": ""}, "parts": ["opaque"]})");
    EXPECT_NE(create_error(params, &rend_data).find("maps to an empty pipeline key"), std::string::npos);

    const DataValue single = RTParamsGraphicsDrawMeshVK::make_default_pipeline("p");
    ASSERT_EQ(single.as_map().size(), 1U);
    EXPECT_EQ(single.get_value<std::string>(MATERIAL_PIPELINE_VARIANT_DEFAULT), "p");
}

TEST(WBEMeshResourcesVKTest, NamesPartsAndMaterialTables) {
    EXPECT_EQ(EnumReflection<MeshPartVK>::string_to_enum("double_sided"), MeshPartVK::DOUBLE_SIDED);
    EXPECT_EQ(MeshResourcesVK::get_draw_commands_member(MeshPartVK::OPAQUE), MeshResourcesVK::OPAQUE_DRAW_BATCHES);
    EXPECT_EQ(MeshResourcesVK::get_draw_commands_member(MeshPartVK::MASKED), MeshResourcesVK::MASKED_DRAW_BATCHES);
    EXPECT_EQ(MeshResourcesVK::get_draw_commands_member(MeshPartVK::DOUBLE_SIDED), MeshResourcesVK::OPAQUE_DOUBLE_SIDED_DRAW_BATCHES);
    EXPECT_EQ(MeshResourcesVK::get_material_params_member(2), "material_params.2");

    RendAlloc alloc(WBE_KI_B(64));
    RendContextVK rend_data(&alloc);
    const MeshResourcesVK resources(&rend_data);
    for (MeshPartVK part : {MeshPartVK::OPAQUE, MeshPartVK::MASKED, MeshPartVK::DOUBLE_SIDED}) {
        EXPECT_EQ(resources.acquire_draw_commands(part), MEM_NULL);
        EXPECT_EQ(resources.get_draw_batch_count(part), 0U);
        EXPECT_THROW((void)resources.get_draw_batch(part, 0), std::runtime_error);
    }
    EXPECT_EQ(resources.get_material_table_count(), 0U);
    EXPECT_THROW((void)resources.acquire_material_params(0), std::runtime_error);
    EXPECT_NE(resources.get_type_uuid(), 0U);
}

TEST(WBEMeshResourcesVKTest, ValidatesPipelineNodeContracts) {
    MeshNodeContract contract;
    contract.element_stride = sizeof(GeometryNodeGPU);
    contract.transform_offset = offsetof(GeometryNodeGPU, transform);
    contract.normal_transform_offset = offsetof(GeometryNodeGPU, normal_transform);
    EXPECT_NO_THROW(MeshResourcesVK::validate_node_contract(contract));
    contract.element_stride += 16;
    EXPECT_THROW(MeshResourcesVK::validate_node_contract(contract), std::runtime_error);
}

} // namespace WhiteBirdEngine
