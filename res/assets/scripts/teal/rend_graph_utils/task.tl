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

-- The task handles of render-graph recipes, declared in the generated rend_graph_utils.task_types: typed tasks (the
-- generated constructors, which rend_graph_utils.rend_graph_tasks installs, and custom()), tasks C++ supplies,
-- multiplexers, and subgraphs. Tasks are free-standing descriptions; graph.build() generates their ids.

local type wbe = require("wbe")
local type res_types = require("rend_graph_utils.res_types")
local task = require("rend_graph_utils.task_types")
local rend_graph_tasks = require("rend_graph_utils.rend_graph_tasks")
local handles = require("rend_graph_utils.handles")

local type Resource = res_types.Resource
local type Task = task.Task

local validate_name = handles.validate_name
local validate_graph_resource = handles.validate_graph_resource
local validate_task = handles.validate_task
local validate_list = handles.validate_list
local connection_resources = handles.connection_resources
local append_edge = handles.append_edge

local function new_task(task_handle: Task): Task
    handles.validate_optional_name(task_handle.name)
    task_handle.bindings = task_handle.bindings or {}
    task_handle.edges = {}
    handles.add_task(task_handle)

    function task_handle:bind(binding_name: string, resource_handle: Resource): Task
        validate_name(binding_name, "a task-local resource name")
        validate_graph_resource(resource_handle)
        if self.bindings[binding_name] ~= nil then
            error("rend_graph: task-local resource '" .. binding_name .. "' is bound more than once.", 2)
        end
        self.bindings[binding_name] = resource_handle
        return self
    end

    local function connect(self: Task, next_task: Task, resources: any): Task
        validate_task(next_task)
        for _, resource in ipairs(connection_resources(resources)) do
            append_edge(self, next_task, resource)
        end
        return self
    end
    task_handle.connect = connect

    local function connect_all(self: Task, next_tasks: {Task}, resources: any): Task
        validate_list(next_tasks, "target task", false)
        for _, next_task in ipairs(next_tasks) do
            validate_task(next_task)
        end
        for _, resource in ipairs(connection_resources(resources)) do
            for _, next_task in ipairs(next_tasks) do
                append_edge(self, next_task, resource)
            end
        end
        return self
    end
    task_handle.connect_all = connect_all

    function task_handle:inputs_from(producer: Task, resource_bindings: {string:Resource}): Task
        validate_task(producer)
        if type(resource_bindings) ~= "table" or next(resource_bindings) == nil then
            error("rend_graph: input bindings must be a non-empty map of task-local names to resources.", 2)
        end
        for local_name, resource in pairs(resource_bindings) do
            validate_name(local_name, "a task-local resource name")
            validate_graph_resource(resource)
            if self.bindings[local_name] ~= nil then
                error("rend_graph: task-local resource '" .. local_name .. "' is bound more than once.", 2)
            end
        end
        local connected: {Resource:boolean} = {}
        for _, local_name in ipairs(handles.sorted_keys(resource_bindings)) do
            local resource = resource_bindings[local_name]
            self.bindings[local_name] = resource
            if not connected[resource] then
                append_edge(producer, self, resource)
                connected[resource] = true
            end
        end
        return self
    end

    function task_handle:color_target(target_index: integer, resource_handle: Resource): Task
        if type(target_index) ~= "number" or target_index < 0 or target_index % 1 ~= 0 then
            error("rend_graph: color attachment indices must be non-negative integers.", 2)
        end
        return self:bind(string.format("rend_target_colors[%d]", target_index), resource_handle)
    end

    function task_handle:depth_target(resource_handle: Resource): Task
        return self:bind("rend_target_depth", resource_handle)
    end
    return task_handle
end

-- Check a typed task's params against its resource fields when the task is created, so that a wrong value fails at the
-- call that passes it.
local function check_params(parameters: any, fields: {rend_graph_tasks.ResourceField})
    local function check(input_value: any, resource_field: rend_graph_tasks.ResourceField)
        if input_value == nil then
            return
        elseif resource_field.kind == "resource" then
            if not handles.is_resource(input_value) then
                error("rend_graph: resource field '" .. tostring(resource_field.name) .. "' takes a resource handle.", 5)
            end
            local resource = input_value as Resource
            if resource_field.scope == "registered" then
                if resource.kind ~= "registered" or resource.resource_type ~= resource_field.expected_type then
                    error("rend_graph: expected a registered resource of type '" .. resource_field.expected_type .. "'.", 5)
                end
            elseif resource.kind == "registered" then
                error("rend_graph: registered resources cannot be used as graph bindings or dependencies.", 5)
            end
        elseif resource_field.kind == "list" then
            for _, value in ipairs(input_value as {any}) do
                check(value, resource_field.element)
            end
        elseif resource_field.kind == "map" then
            for _, value in pairs(input_value as {string:any}) do
                check(value, resource_field.element)
            end
        else
            local values = input_value as {string:any}
            for _, field in ipairs(resource_field.fields) do
                check(values[field.name], field)
            end
        end
    end
    check(parameters, { kind = "record", fields = fields })
end

local function gating_options(options: task.TaskOptions): wbe.RendRecipeTriggerVK, wbe.RendRecipeToggleVK
    return handles.snapshot(options.trigger) as wbe.RendRecipeTriggerVK,
        handles.snapshot(options.toggle) as wbe.RendRecipeToggleVK
end

-- The typed constructors keep the handles in their params; the build lowers them with the resource fields.
local function make_typed_task(type_name: string, parameters: any, settings: task.TaskOptions,
    fields: {rend_graph_tasks.ResourceField}): Task
    check_params(parameters, fields)
    local options: task.TaskOptions = settings or {}
    local trigger, toggle = gating_options(options)
    return new_task({
        kind = "typed",
        name = options.name,
        type = type_name,
        params = handles.snapshot(parameters),
        fields = fields,
        bindings = handles.copy_bindings(options.bindings),
        trigger = trigger,
        toggle = toggle,
    })
end

rend_graph_tasks.install(task, make_typed_task)

-- A dispatch of a compute_sequential task; its bindings map the pipeline's reflected names to resource handles.
function task.indirect_dispatch(pipeline_handle: Resource, indirect_buffer: Resource, offset: integer,
    resource_bindings?: {string:Resource}): task.RTParamsComputeDispatchVK
    return { pipeline = pipeline_handle, indirect_buffer = indirect_buffer, indirect_offset = offset, bindings = resource_bindings }
end

-- A task of a registered type without a generated constructor, whose params name no resource.
function task.custom(type_name: string, parameters: any, settings?: task.TaskOptions): Task
    validate_name(type_name, "a task type")
    if handles.contains_handle(parameters) then
        error("rend_graph: task params of type '" .. type_name .. "' name resources; use its typed constructor.", 2)
    end
    local options: task.TaskOptions = settings or {}
    local trigger, toggle = gating_options(options)
    return new_task({
        kind = "typed",
        name = options.name,
        type = type_name,
        params = handles.snapshot(parameters),
        bindings = handles.copy_bindings(options.bindings),
        trigger = trigger,
        toggle = toggle,
    })
end

-- A task C++ supplies under identifier (RendGraphRecipeImportsVK::add_task()); its bindings map the identifiers it uses
-- to resources.
function task.import(identifier: string): Task
    validate_name(identifier, "an imported task id")
    return new_task({ kind = "import", key = identifier })
end

-- A task that records the selected one of its branches: typed tasks without edges, triggers, or toggles. The branches
-- share the multiplexer's bindings, and must run on one queue family.
function task.multiplex(desc: task.MultiplexDesc): Task
    validate_list(desc.branches, "branch", false)
    if desc.select == nil then
        error("rend_graph: a multiplexer sets no select.", 2)
    end
    local branches: {Task} = {}
    for index, branch in ipairs(desc.branches) do
        validate_task(branch)
        if branch.kind ~= "typed" then
            error("rend_graph: multiplexer branch " .. index .. " is not a typed task.", 2)
        end
        if #branch.edges ~= 0 or branch.trigger ~= nil or branch.toggle ~= nil then
            error("rend_graph: multiplexer branch " .. index .. " connects, triggers, or toggles; set those on the multiplexer.", 2)
        end
        branches[index] = branch
    end
    return new_task({
        kind = "multiplex",
        name = desc.name,
        branch_tasks = branches,
        select = handles.snapshot(desc.select) as wbe.RendRecipeSelectVK,
        bindings = handles.copy_bindings(desc.bindings),
        trigger = handles.snapshot(desc.trigger) as wbe.RendRecipeTriggerVK,
        toggle = handles.snapshot(desc.toggle) as wbe.RendRecipeToggleVK,
    })
end

-- The tasks of descriptor as one subgraph task, whose ports map each port name its tasks use to a resource of the
-- enclosing graph. Its trigger and toggle gate every member.
function task.subgraph(desc: task.SubgraphDesc): Task
    validate_list(desc.tasks, "task", true)
    local subgraph_tasks: {Task} = {}
    for index, member in ipairs(desc.tasks) do
        validate_task(member)
        subgraph_tasks[index] = member
    end
    return new_task({
        kind = "subgraph",
        name = desc.name,
        subgraph_tasks = subgraph_tasks,
        ports = handles.copy_bindings(desc.ports),
        trigger = handles.snapshot(desc.trigger) as wbe.RendRecipeTriggerVK,
        toggle = handles.snapshot(desc.toggle) as wbe.RendRecipeToggleVK,
    })
end

return task
