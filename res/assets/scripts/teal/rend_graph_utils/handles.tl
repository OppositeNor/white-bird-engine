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

-- The handle bookkeeping that rend_graph_utils.res, rend_graph_utils.task, and rend_graph_utils.graph share: which tables
-- are resource and task handles, and the validation and copying of what recipes pass them. Internal to those modules;
-- recipes do not require it.

local type res_types = require("rend_graph_utils.res_types")
local type task_types = require("rend_graph_utils.task_types")

local type Resource = res_types.Resource
local type Task = task_types.Task

local record handles
end

-- Every resource and task handle, so that snapshots of task params keep handles instead of copying them. Weak, since a
-- handle is only state of the recipe run that created it.
local resource_handles: {any:boolean} = setmetatable({}, { __mode = "k" })
local task_handles: {any:boolean} = setmetatable({}, { __mode = "k" })

-- Record resource_handle as a resource handle.
function handles.add_resource(resource_handle: Resource): Resource
    resource_handles[resource_handle] = true
    return resource_handle
end

-- Record task_handle as a task handle.
function handles.add_task(task_handle: Task): Task
    task_handles[task_handle] = true
    return task_handle
end

function handles.is_resource(value: any): boolean
    return resource_handles[value] == true
end

function handles.is_task(value: any): boolean
    return task_handles[value] == true
end

function handles.validate_name(value: string, what: string)
    if type(value) ~= "string" or value == "" then
        error("rend_graph: " .. what .. " must be a non-empty string.", 3)
    end
end

function handles.validate_optional_name(value: string)
    if value ~= nil then
        handles.validate_name(value, "a debug name")
    end
end

function handles.sorted_keys<T>(map: {string:T}): {string}
    local keys: {string} = {}
    for key in pairs(map) do
        keys[#keys + 1] = key
    end
    table.sort(keys)
    return keys
end

function handles.validate_resource(resource_handle: Resource)
    if not handles.is_resource(resource_handle) then
        error("rend_graph: expected a resource handle.", 3)
    end
end

function handles.validate_graph_resource(resource_handle: Resource)
    handles.validate_resource(resource_handle)
    if resource_handle.kind == "registered" then
        error("rend_graph: registered resources cannot be used as graph bindings or dependencies.", 3)
    end
end

function handles.validate_task(task_handle: Task)
    if not handles.is_task(task_handle) then
        error("rend_graph: expected a task handle.", 3)
    end
end

function handles.validate_list<T>(input_values: {T}, name: string, allow_empty: boolean)
    if type(input_values) ~= "table" then
        error("rend_graph: expected a dense " .. name .. " list.", 3)
    end
    local count = 0
    for key in pairs(input_values as {any:any}) do
        if type(key) ~= "number" then
            error("rend_graph: expected a dense " .. name .. " list.", 3)
        end
        local index = key as number
        if index < 1 or index % 1 ~= 0 then
            error("rend_graph: expected a dense " .. name .. " list.", 3)
        end
        count = count + 1
    end
    for i = 1, count do
        if input_values[i] == nil then
            error("rend_graph: expected a dense " .. name .. " list.", 3)
        end
    end
    if count == 0 and not allow_empty then
        error("rend_graph: the " .. name .. " list must not be empty.", 3)
    end
end

-- Teal cannot discriminate a record/array union; the public functions expose typed overloads instead.
function handles.connection_resources(resources: any): {Resource}
    if handles.is_resource(resources) then
        local resource = resources as Resource
        handles.validate_graph_resource(resource)
        return { resource }
    end
    if type(resources) ~= "table" then
        error("rend_graph: expected a resource handle or a non-empty resource list.", 3)
    end
    local list = resources as {Resource}
    handles.validate_list(list, "resource", false)
    for _, resource in ipairs(list) do
        handles.validate_graph_resource(resource)
    end
    return list
end

-- Copy plain data, keeping the handles it holds.
function handles.snapshot(input_value: any): any
    if type(input_value) ~= "table" or handles.is_resource(input_value) or handles.is_task(input_value) then
        return input_value
    end
    local result: {any:any} = {}
    for key, value in pairs(input_value as {any:any}) do
        result[key] = handles.snapshot(value)
    end
    return result
end

function handles.contains_handle(input_value: any): boolean
    if handles.is_resource(input_value) or handles.is_task(input_value) then
        return true
    end
    if type(input_value) ~= "table" then
        return false
    end
    for _, value in pairs(input_value as {any:any}) do
        if handles.contains_handle(value) then
            return true
        end
    end
    return false
end

function handles.copy_bindings(resource_bindings: {string:Resource}): {string:Resource}
    local result: {string:Resource} = {}
    for local_name, resource in pairs(resource_bindings or {}) do
        handles.validate_name(local_name, "a task-local resource name")
        handles.validate_graph_resource(resource)
        result[local_name] = resource
    end
    return result
end

function handles.append_edge(producer: Task, consumer: Task, resource_handle: Resource)
    producer.edges[#producer.edges + 1] = { to = consumer, resource = resource_handle }
end

return handles
