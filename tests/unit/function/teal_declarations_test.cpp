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
#include <fstream>
#include <gtest/gtest.h>
#include <sstream>
#include <string>
#include <string_view>

namespace WhiteBirdEngine {

namespace {

std::string read_declarations(std::string_view p_file_name) {
    const std::string path = std::string(WBE_TEAL_DECLARATIONS_DIR) + "/" + std::string(p_file_name);
    std::ifstream file(path);
    EXPECT_TRUE(file.is_open()) << "Missing generated Teal declarations: " << path;
    std::stringstream stream;
    stream << file.rdbuf();
    return stream.str();
}

} // namespace

TEST(WBETealDeclarationsTest, DeclaresOnlyScriptTypesOfTheEngine) {
    const std::string declarations = read_declarations("wbe.d.tl");
    EXPECT_NE(declarations.find("local record wbe\n"), std::string::npos);
    EXPECT_NE(declarations.find("    enum MeshPartVK\n        \"OPAQUE\"\n        \"opaque\"\n"), std::string::npos);
    // Every script class is an interface; enum fields also accept the integer value.
    EXPECT_NE(declarations.find("    interface RTParamsGraphicsDrawMeshVK\n"), std::string::npos);
    EXPECT_NE(declarations.find("        parts: {MeshPartVK}\n"), std::string::npos);
    EXPECT_NE(declarations.find("        [\"type\"]: string\n"), std::string::npos);
    EXPECT_NE(declarations.find("    interface RendRecipeContextVK\n"), std::string::npos);
    // Other reflected types that are not WBE_REFLECT_SCRIPT stay out.
    EXPECT_EQ(declarations.find("RUSchemaAudio"), std::string::npos);
    EXPECT_EQ(declarations.find("EncodeType"), std::string::npos);
    EXPECT_EQ(declarations.find("TestEnumSigned"), std::string::npos);
    EXPECT_NE(declarations.find("\nreturn wbe"), std::string::npos);
}

TEST(WBETealDeclarationsTest, DeclaresTheScriptTypesOfTheTestExecutablesInTestTargets) {
    // The unit tests build with the tests, whose headers reflection scans only then.
    const std::string declarations = read_declarations("wbe.d.tl");
    // A derived script class is an interface that is its bases.
    EXPECT_NE(declarations.find("    interface DeferredRecipeContext is RendRecipeContextVK\n"), std::string::npos);
    EXPECT_NE(declarations.find("    interface SVORecipeParams is RecipeFeatureParams\n"), std::string::npos);
    EXPECT_NE(declarations.find("        static_build: RendRecipeTriggerVK\n"), std::string::npos);
    EXPECT_NE(declarations.find("        variant: SVORecipeVariant\n"), std::string::npos);
}

TEST(WBETealDeclarationsTest, GeneratesTheResConstructorsOfTheAnnotatedDescriptions) {
    const std::string declarations = read_declarations("rend_graph_utils/res_types.tl");
    const std::string installer = read_declarations("rend_graph_utils/rend_graph_res.tl");
    // WBE_RECIPE_REGISTRATION(<method>, <RendObjectType>) declares res.<method>() typed by its description struct.
    EXPECT_NE(declarations.find("    record Resource\n"), std::string::npos);
    EXPECT_NE(declarations.find("    mesh: function(key: string, description?: wbe.RDParamsMeshVK): Resource\n"),
        std::string::npos);
    EXPECT_NE(
        declarations.find("    compute_pipeline: function(key: string, description?: wbe.RDParamsComputePipelineVK): Resource\n"),
        std::string::npos);
    EXPECT_NE(
        declarations.find("    graphics_pipeline: function(key: string, description?: wbe.RDParamsGraphicsPipelineVK): Resource\n"),
        std::string::npos);
    // The test-only description gets a constructor in test targets.
    EXPECT_NE(
        declarations.find("    registration_probe: function(key: string, description?: wbe.RDParamsRegistrationProbeVK): Resource\n"),
        std::string::npos);
    EXPECT_EQ(declarations.find("registered_resource"), std::string::npos);
    EXPECT_EQ(declarations.find("require(\"rend_graph_utils.res\")"), std::string::npos);
    // The installer requires the declarations as types only.
    EXPECT_NE(installer.find("local type res_types = require(\"rend_graph_utils.res_types\")"), std::string::npos);
    EXPECT_NE(installer.find("make_registered(key, \"RDParamsMeshVK\", \"WhiteBirdEngine::MeshResourcesVK\", description)"),
        std::string::npos);
}

TEST(WBETealDeclarationsTest, GeneratesTheGraphConstructorsOfTheNamedRendTasks) {
    const std::string declarations = read_declarations("rend_graph_utils/task_types.tl");
    const std::string constructors = read_declarations("rend_graph_utils/rend_graph_tasks.tl");
    // The generated task declarations own the task types and functions and name resources through the resource
    // declarations; the installer depends only on the task declarations. There is no graph instance: tasks are
    // free-standing like resources.
    EXPECT_NE(declarations.find("local type res_types = require(\"rend_graph_utils.res_types\")"), std::string::npos);
    EXPECT_NE(declarations.find("    record Task\n"), std::string::npos);
    EXPECT_NE(declarations.find("    record TaskOptions\n"), std::string::npos);
    EXPECT_EQ(declarations.find("    record Resource\n"), std::string::npos);
    EXPECT_EQ(declarations.find("    record BuildDesc\n"), std::string::npos);
    EXPECT_EQ(declarations.find("    record Graph\n"), std::string::npos);
    EXPECT_NE(declarations.find("    custom: function(type_name: string, params: any, options?: TaskOptions): Task\n"),
        std::string::npos);
    EXPECT_NE(declarations.find("    import: function(id: string): Task\n"), std::string::npos);
    EXPECT_EQ(declarations.find("require(\"rend_graph_utils.task\")"), std::string::npos);
    EXPECT_NE(constructors.find("local type task_types = require(\"rend_graph_utils.task_types\")"), std::string::npos);
    EXPECT_EQ(constructors.find("require(\"rend_graph_utils.task\")"), std::string::npos);
    // WBE_REND_TASK(<method>) names a constructor, which creates the task type of the class's first serialization alias.
    EXPECT_NE(declarations.find("    compute: function(params: RTParamsRunComputePipelineVK, options?: TaskOptions): Task\n"),
        std::string::npos);
    EXPECT_NE(constructors.find("module.compute = function(params: any, options?: task_types.TaskOptions)"), std::string::npos);
    EXPECT_NE(constructors.find("make_task(\"run_compute_pipeline\", params, options, compute_fields)"), std::string::npos);
    // Resource-bearing params are generated directly in the task declarations without per-task aliases or generic bindings.
    EXPECT_NE(declarations.find("    draw_mesh: function(params: RTParamsGraphicsDrawMeshVK, options?: TaskOptions): Task\n"),
        std::string::npos);
    EXPECT_NE(declarations.find("    interface RTParamsGraphicsDrawMeshVK\n"), std::string::npos);
    EXPECT_NE(declarations.find("        mesh: Resource\n"), std::string::npos);
    EXPECT_NE(declarations.find("        pipeline: Resource\n"), std::string::npos);
    EXPECT_NE(declarations.find("        transform: Resource\n"), std::string::npos);
    EXPECT_NE(declarations.find("        parts: {wbe.MeshPartVK}\n"), std::string::npos);
    EXPECT_NE(declarations.find("        dispatches: {RTParamsComputeDispatchVK}\n"), std::string::npos);
    EXPECT_NE(declarations.find("        bindings: {string:Resource}\n"), std::string::npos);
    EXPECT_NE(constructors.find("{ name = \"mesh\", kind = \"resource\", scope = \"registered\", expected_type = \"WhiteBirdEngine::MeshResourcesVK\" }"),
        std::string::npos);
    EXPECT_NE(constructors.find("{ name = \"pipeline\", kind = \"resource\", scope = \"registered\", expected_type = \"WhiteBirdEngine::ROGraphicsPipelineVK\" }"),
        std::string::npos);
    EXPECT_NE(constructors.find("{ name = \"pipeline\", kind = \"resource\", scope = \"registered\", expected_type = \"WhiteBirdEngine::ROComputePipelineVK\" }"),
        std::string::npos);
    // Every WBE_RECIPE_RESOURCE field without parameters names a graph resource.
    EXPECT_NE(constructors.find("{ name = \"indirect_buffer\", kind = \"resource\", scope = \"graph\" }"), std::string::npos);
    EXPECT_EQ(constructors.find("task_local"), std::string::npos);
    // A bare WBE_REND_TASK registers its task type without a constructor.
    EXPECT_EQ(declarations.find("max_downsample"), std::string::npos);
    EXPECT_EQ(declarations.find("registry_probe"), std::string::npos);
    EXPECT_EQ(constructors.find("max_downsample"), std::string::npos);
    EXPECT_EQ(constructors.find("registry_probe"), std::string::npos);
}

} // namespace WhiteBirdEngine
