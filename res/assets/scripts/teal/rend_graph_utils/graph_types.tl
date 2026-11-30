-- Copyright 2026 OppositeNor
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

-- Declarations of the functions that assemble render-graph recipes from task handles, implemented by
-- rend_graph_utils.graph. Import them as types only with `local type graph_types = require("rend_graph_utils.graph_types")`;
-- recipes name them through rend_graph_utils.graph (`graph.BuildDesc`).

local type wbe = require("wbe")
local type res_types = require("rend_graph_utils.res_types")
local type task_types = require("rend_graph_utils.task_types")

local record graph_types
    -- A recipe: its tasks in order, which sets the generated ids, and the resources C++ acquires by name
    -- (RendGraphVK::acquire_resource()).
    record BuildDesc
        tasks: {task_types.Task}
        exports: {string:res_types.Resource}
    end

    -- The canonical name of a reflected enum value, which also accepts its lowercase aliases.
    enum_name: function(value: string): string
    -- Order tasks on every resource, each after the one before it.
    chain: function(resource: res_types.Resource, tasks: {task_types.Task})
    chain: function(resources: {res_types.Resource}, tasks: {task_types.Task})
    -- Generate the ids of the declared resources and tasks the recipe reaches, register the entries of the registered
    -- handles they name, and emit the recipe.
    build: function(desc: BuildDesc): wbe.RendGraphRecipeVK
end

return graph_types
