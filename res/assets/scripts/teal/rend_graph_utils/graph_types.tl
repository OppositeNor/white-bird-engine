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


local type wbe = require("wbe")
local type res_types = require("rend_graph_utils.res_types")
local type task_types = require("rend_graph_utils.task_types")

local record graph_types
    record Builder
        add_task: function(self: Builder, handle: task_types.Task): task_types.Task
        add_export: function(self: Builder, name: string, resource: res_types.Resource)
        build: function(self: Builder): wbe.RendGraphRecipeVK
    end

    enum_name: function(value: string): string
    new: function(): Builder
end

return graph_types
