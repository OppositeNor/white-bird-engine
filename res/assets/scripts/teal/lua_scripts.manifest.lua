-- Copyright 2025 OppositeNor
--
-- Licensed under the Apache License, Version 2.0 (the "License");
-- you may not use this file except in compliance with the License.
-- You may obtain a copy of the License at
--
--     http://www.apache.org/licenses/LICENSE-2.0
--
-- Unless required by applicable law or agreed to in writing, software
-- distributed under the License is distributed on an "AS IS" BASIS,
-- WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
-- See the License for the specific language governing permissions and
-- limitations under the License.
-- Scripts. A script's resource id is its module name: its path under assets/scripts/teal, without the extension and
-- with dots for slashes, so that `require("rend_graph_utils.res")` finds both the resource and, in the editor, the file.
return {
    {
        id = "utils.math",
        source_type = "script",
        source_file = "assets/scripts/teal/utils/math.tl",
    },
    -- The recipe authoring modules: resource handles, task handles, and the assembly of recipes from them, each
    -- implementing its declaration module, and the handle bookkeeping they share.
    {
        id = "rend_graph_utils.res",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graph_utils/res.tl",
    },
    {
        id = "rend_graph_utils.task",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graph_utils/task.tl",
    },
    {
        id = "rend_graph_utils.graph",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graph_utils/graph.tl",
    },
    {
        id = "rend_graph_utils.handles",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graph_utils/handles.tl",
    },
    {
        id = "rend_graph_utils.graph_types",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graph_utils/graph_types.tl",
    },
    -- Resource declarations and the installer of the registered-resource constructors, generated from reflected
    -- description structs into build/<target>/teal (templates/teal_res_types.tl.jinja and
    -- templates/teal_rend_graph_res.tl.jinja), so their source files are relative to that directory.
    {
        id = "rend_graph_utils.res_types",
        source_type = "script",
        source_file = "rend_graph_utils/res_types.tl",
        path = "assets/scripts/teal/rend_graph_utils/res_types.lua",
    },
    {
        id = "rend_graph_utils.rend_graph_res",
        source_type = "script",
        source_file = "rend_graph_utils/rend_graph_res.tl",
        path = "assets/scripts/teal/rend_graph_utils/rend_graph_res.lua",
    },
    -- Task declarations generated from reflected render-task parameters.
    {
        id = "rend_graph_utils.task_types",
        source_type = "script",
        source_file = "rend_graph_utils/task_types.tl",
        path = "assets/scripts/teal/rend_graph_utils/task_types.lua",
    },
    -- Reflection generates this module into build/<target>/teal (templates/teal_rend_graph_tasks.tl.jinja), so its source
    -- file is relative to that directory.
    {
        id = "rend_graph_utils.rend_graph_tasks",
        source_type = "script",
        source_file = "rend_graph_utils/rend_graph_tasks.tl",
        path = "assets/scripts/teal/rend_graph_utils/rend_graph_tasks.lua",
    },
    {
        id = "rend_graph_utils.sort",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graph_utils/sort.tl",
    },
    {
        id = "rend_graph_utils.large_prefix_scan",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graph_utils/large_prefix_scan.tl",
    },
    {
        id = "rend_graph_utils.dedup_large",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graph_utils/dedup_large.tl",
    },
    {
        id = "rend_graph_utils.svo_3",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graph_utils/svo_3.tl",
    },
    {
        id = "rend_graphs.draw_triangle",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graphs/draw_triangle.tl",
    },
    {
        id = "rend_graphs.draw_cube",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graphs/draw_cube.tl",
    },
    {
        id = "rend_graphs.draw_sponza",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graphs/draw_sponza.tl",
    },
    {
        id = "rend_graphs.draw_skinned_mesh",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graphs/draw_skinned_mesh.tl",
    },
    {
        id = "rend_graphs.draw_cube_unshaded",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graphs/draw_cube_unshaded.tl",
    },
    {
        id = "rend_graphs.draw_material_variants",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graphs/draw_material_variants.tl",
    },
    {
        id = "rend_graphs.pixel_sorting",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graphs/pixel_sorting.tl",
    },
    {
        id = "rend_graphs.deferred",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graphs/deferred.tl",
    },
    {
        id = "rend_graph_utils.features.pixel_sort",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graph_utils/features/pixel_sort.tl",
    },
    {
        id = "rend_graph_utils.features.voxel_svo",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graph_utils/features/voxel_svo.tl",
    },
    {
        id = "rend_graph_utils.features.voxel_octree",
        source_type = "script",
        source_file = "assets/scripts/teal/rend_graph_utils/features/voxel_octree.tl",
    },
    {
        id = "tests.teal_math",
        source_type = "script",
        source_file = "assets/scripts/teal/tests/teal_math.tl",
        scope = "test_only",
    },
    {
        id = "tests.teal_recipe",
        source_type = "script",
        source_file = "assets/scripts/teal/tests/teal_recipe.tl",
        scope = "test_only",
    },
    {
        id = "tests.teal_graph_api",
        source_type = "script",
        source_file = "assets/scripts/teal/tests/teal_graph_api.tl",
        scope = "test_only",
    },
    {
        id = "tests.teal_svo_3",
        source_type = "script",
        source_file = "assets/scripts/teal/tests/teal_svo_3.tl",
        scope = "test_only",
    },
}
