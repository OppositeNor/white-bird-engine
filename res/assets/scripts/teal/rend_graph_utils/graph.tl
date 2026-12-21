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
local type rend_graph_tasks = require("rend_graph_utils.rend_graph_tasks")
local graph = require("rend_graph_utils.graph_types")
local handles = require("rend_graph_utils.handles")

local type Resource = res_types.Resource
local type Task = task_types.Task

local validate_name = handles.validate_name
local validate_graph_resource = handles.validate_graph_resource
local validate_task = handles.validate_task
local validate_list = handles.validate_list
local snapshot = handles.snapshot
local contains_handle = handles.contains_handle
local sorted_keys = handles.sorted_keys

-- The canonical name of a reflected enum value. C++ serializes an enum as its enumerator name, and lowercase aliases
-- recipes may also write name the same enumerator.
function graph.enum_name(input_value: string): string
    return string.upper(input_value)
end

local function deep_equal(left_value: any, right_value: any): boolean
    if type(left_value) ~= "table" or type(right_value) ~= "table" then
        return left_value == right_value
    end
    local left = left_value as {any:any}
    local right = right_value as {any:any}
    for key, value in pairs(left) do
        if not deep_equal(value, right[key]) then
            return false
        end
    end
    for key in pairs(right) do
        if left[key] == nil then
            return false
        end
    end
    return true
end

-- 32-bit FNV-1a of text.
local function hash(text: string): integer
    local result = 0x811c9dc5
    for i = 1, #text do
        result = ((result ~ string.byte(text, i)) * 0x01000193) & 0xffffffff
    end
    return result
end

local function non_empty<T>(map: {string:T}): {string:T}
    return next(map) ~= nil and map or nil
end

-- Emit the recipe of tasks: generate the ids of the declared resources and tasks they reach, in the order of the list.
local function build_recipe(tasks: {Task}, exports: {string:Resource}): wbe.RendGraphRecipeVK
    validate_list(tasks, "task", true)
    local resources: {wbe.RendRecipeResourceVK} = {}
    local imports: {string} = {}
    local import_ids: {string:boolean} = {}
    local ids: {Resource:string} = {}
    local generated_ids: {string:boolean} = {}
    local ordinals: {string:integer} = {}
    local visiting: {Resource:boolean} = {}
    local wire_registrations: {wbe.RendRecipeRegistrationVK} = {}
    local registrations_by_key: {string:wbe.RendRecipeRegistrationVK} = {}

    -- Register the entry resource_handle describes, merging equal registrations of its key.
    local function add_registration(resource_handle: Resource)
        if resource_handle.registered_description == nil then
            return
        end
        local registration: wbe.RendRecipeRegistrationVK = {
            key = resource_handle.key,
            type = resource_handle.registered_description_type,
            description = snapshot(resource_handle.registered_description),
        }
        local previous = registrations_by_key[registration.key]
        if previous == nil then
            registrations_by_key[registration.key] = registration
            wire_registrations[#wire_registrations + 1] = registration
        elseif previous.type ~= registration.type or not deep_equal(previous.description, registration.description) then
            error("rend_graph: resource '" .. registration.key .. "' is registered with different descriptions.", 4)
        end
    end

    -- `<kind>-<hash>` of a kind, a debug name, and how many ids of that kind and name were generated before it, so that
    -- rebuilds, which reach everything in the same order, keep every id, and a named one keeps its id when unrelated
    -- declarations are added.
    local function generate_id(kind: string, name: string): string
        local ordinal_key = kind .. "\0" .. (name or "")
        local ordinal = (ordinals[ordinal_key] or 0) + 1
        ordinals[ordinal_key] = ordinal
        local id = string.format("%s-%08x", kind, hash(ordinal_key .. "\0" .. ordinal))
        if generated_ids[id] then
            error("rend_graph: generated id '" .. id .. "' collides; rename '" .. tostring(name) .. "'.", 4)
        end
        generated_ids[id] = true
        return id
    end

    local function add_import(identifier: string)
        if not import_ids[identifier] then
            imports[#imports + 1] = identifier
            import_ids[identifier] = true
        end
    end

    local function resource_id(resource_handle: Resource): string
        validate_graph_resource(resource_handle)
        local id = ids[resource_handle]
        if id ~= nil then
            return id
        end
        if visiting[resource_handle] then
            error("rend_graph: resource dependency cycle.", 4)
        end
        visiting[resource_handle] = true
        local dependency_ids: {string} = {}
        for _, dependency in ipairs(resource_handle.dependencies) do
            dependency_ids[#dependency_ids + 1] = resource_id(dependency)
        end
        visiting[resource_handle] = nil
        local kind = resource_handle.kind
        if kind == "import" then
            id = resource_handle.key
            add_import(id)
            add_registration(resource_handle)
        elseif kind == "member" then
            id = resource_handle.key
        else
            id = generate_id(kind, resource_handle.name)
            local description = snapshot(resource_handle.description) as wbe.RendRecipeResourceVK
            description.id = id
            description.name = resource_handle.name
            if description.image_view ~= nil then
                description.image_view.image = dependency_ids[1]
            end
            resources[#resources + 1] = description
        end
        ids[resource_handle] = id
        return id
    end

    local function lower_bindings(resource_bindings: {string:Resource}, aliases: {string:string})
        for _, local_name in ipairs(sorted_keys(resource_bindings or {})) do
            local id = resource_id(resource_bindings[local_name])
            local previous = aliases[local_name]
            if previous ~= nil and previous ~= id then
                error("rend_graph: task-local resource '" .. local_name .. "' is bound to two resources.", 4)
            end
            aliases[local_name] = id
        end
    end

    -- Lower a typed task's params: a graph handle becomes its id, which the task binds to itself, and a registered handle
    -- its key, whose registration the recipe emits.
    local function lower_params(parameters: any, fields: {rend_graph_tasks.ResourceField}, aliases: {string:string}): any
        if fields == nil then
            return parameters
        end
        local function lower(input_value: any, resource_field: rend_graph_tasks.ResourceField): any
            if input_value == nil then
                return nil
            elseif resource_field.kind == "resource" then
                local resource = input_value as Resource
                if resource_field.scope == "registered" then
                    add_registration(resource)
                    return resource.key
                end
                local id = resource_id(resource)
                aliases[id] = id
                return id
            elseif resource_field.kind == "list" then
                local result: {any} = {}
                for _, value in ipairs(input_value as {any}) do
                    result[#result + 1] = lower(value, resource_field.element)
                end
                return result
            elseif resource_field.kind == "map" then
                local values = input_value as {string:any}
                local result: {string:any} = {}
                for _, key in ipairs(sorted_keys(values)) do
                    result[key] = lower(values[key], resource_field.element)
                end
                return result
            end
            local values = input_value as {string:any}
            local result: {string:any} = {}
            for key, value in pairs(values) do
                result[key] = value
            end
            for _, field in ipairs(resource_field.fields) do
                result[field.name] = lower(values[field.name], field)
            end
            return result
        end
        local result = lower(parameters, { kind = "record", fields = fields })
        if contains_handle(result) then
            error("rend_graph: task params hold a handle in a field that names no resource.", 4)
        end
        return result
    end

    local wire_tasks: {wbe.RendRecipeTaskVK} = {}
    for _, task in ipairs(tasks) do
        local aliases: {string:string} = {}
        local wire_task: wbe.RendRecipeTaskVK = {
            id = task.kind == "import" and task.key or generate_id(task.type or task.kind, task.name),
            name = task.name,
            type = task.type,
            import = task.kind == "import" or nil,
            trigger = task.trigger,
            toggle = task.toggle,
            select = task.select,
        }
        if task.kind == "typed" then
            wire_task.params = lower_params(task.params, task.fields as {rend_graph_tasks.ResourceField}, aliases)
        elseif task.kind == "multiplex" then
            local branches: {wbe.RendRecipeBranchVK} = {}
            for _, branch in ipairs(task.branch_tasks) do
                lower_bindings(branch.bindings, aliases)
                branches[#branches + 1] = {
                    type = branch.type,
                    params = lower_params(branch.params, branch.fields as {rend_graph_tasks.ResourceField}, aliases),
                }
            end
            wire_task.branches = branches
        end
        lower_bindings(task.bindings, aliases)
        wire_task.aliases = non_empty(aliases)
        wire_tasks[#wire_tasks + 1] = wire_task
    end
    local wire_exports: {string:string} = {}
    for _, export_name in ipairs(sorted_keys(exports)) do
        validate_name(export_name, "an export name")
        wire_exports[export_name] = resource_id(exports[export_name])
    end
    return { imports = imports, registrations = wire_registrations, resources = resources, tasks = wire_tasks,
        exports = non_empty(wire_exports) }
end

function graph.new(): graph.Builder
    local builder: graph.Builder = {}
    local tasks: {Task} = {}
    local added: {Task:boolean} = {}
    local imported: {string:boolean} = {}
    local exports: {string:Resource} = {}
    local finalized = false

    local function require_open()
        if finalized then
            error("rend_graph: builder already finalized.", 3)
        end
    end

    function builder:add_task(handle: Task): Task
        require_open()
        validate_task(handle)
        if added[handle] or (handle.kind == "import" and imported[handle.key]) then
            error("rend_graph: task is listed twice.", 2)
        end
        added[handle] = true
        if handle.kind == "import" then
            imported[handle.key] = true
        end
        tasks[#tasks + 1] = handle
        return handle
    end

    function builder:add_export(name: string, resource: Resource)
        require_open()
        validate_name(name, "an export name")
        validate_graph_resource(resource)
        if exports[name] ~= nil then
            error("rend_graph: duplicate export '" .. name .. "'.", 2)
        end
        exports[name] = resource
    end

    function builder:build(): wbe.RendGraphRecipeVK
        require_open()
        finalized = true
        return build_recipe(tasks, exports)
    end
    return builder
end

return graph
