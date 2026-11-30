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

-- Assembles render-graph recipes from the handles of rend_graph_utils.res and rend_graph_utils.task, declared in
-- rend_graph_utils.graph_types: chain() orders tasks, and build() generates the ids of the declared resources and tasks it
-- reaches, registers the entries the registered handles they name describe, and emits the plain recipe tables C++ consumes.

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
local connection_resources = handles.connection_resources
local append_edge = handles.append_edge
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

-- Order tasks on every one of resources, each after the one before it.
local function chain(resources: any, tasks: {Task})
    local list = connection_resources(resources)
    validate_list(tasks, "task", true)
    for _, task in ipairs(tasks) do
        validate_task(task)
    end
    for _, resource in ipairs(list) do
        for i = 2, #tasks do
            append_edge(tasks[i - 1], tasks[i], resource)
        end
    end
end
graph.chain = chain

local function non_empty<T>(map: {string:T}): {string:T}
    return next(map) ~= nil and map or nil
end

-- Emit the recipe of tasks: generate the ids of the declared resources and tasks they reach, in the order of the list.
-- port_names are the ports of a nested recipe, and exports the resources C++ acquires by name.
local function build_recipe(tasks: {Task}, port_names: {string},
    exports: {string:Resource}): wbe.RendGraphRecipeVK
    validate_list(tasks, "task", true)
    local resources: {wbe.RendRecipeResourceVK} = {}
    local imports: {string} = {}
    local ports: {string} = {}
    local import_ids: {string:boolean} = {}
    local port_ids: {string:boolean} = {}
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
        if port_ids[identifier] then
            error("rend_graph: '" .. identifier .. "' is both an import and a port.", 4)
        end
        if not import_ids[identifier] then
            imports[#imports + 1] = identifier
            import_ids[identifier] = true
        end
    end

    local function add_port(port_name: string)
        if import_ids[port_name] then
            error("rend_graph: '" .. port_name .. "' is both an import and a port.", 4)
        end
        if not port_ids[port_name] then
            ports[#ports + 1] = port_name
            port_ids[port_name] = true
        end
    end

    for _, port_name in ipairs(port_names) do
        add_port(port_name)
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
        elseif kind == "port" then
            id = resource_handle.key
            add_port(id)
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

    -- Task ids first, so that edges may point to later tasks.
    local task_ids: {Task:string} = {}
    for index, task in ipairs(tasks) do
        validate_task(task)
        if task_ids[task] ~= nil then
            error("rend_graph: task " .. index .. " is listed twice.", 3)
        end
        task_ids[task] = task.kind == "import" and task.key or generate_id(task.type or task.kind, task.name)
    end
    local wire_tasks: {wbe.RendRecipeTaskVK} = {}
    for _, task in ipairs(tasks) do
        local aliases: {string:string} = {}
        local wire_task: wbe.RendRecipeTaskVK = {
            id = task_ids[task],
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
        elseif task.kind == "subgraph" then
            wire_task.subgraph = build_recipe(task.subgraph_tasks, sorted_keys(task.ports), {})
            local wire_ports: {string:string} = {}
            lower_bindings(task.ports, wire_ports)
            wire_task.ports = wire_ports
        end
        lower_bindings(task.bindings, aliases)
        wire_task.aliases = non_empty(aliases)
        if #task.edges ~= 0 then
            local edges: {wbe.RendRecipeEdgeVK} = {}
            for _, edge in ipairs(task.edges) do
                local to = task_ids[edge.to]
                if to == nil then
                    error("rend_graph: an edge leaves the built tasks; list both of its tasks.", 3)
                end
                edges[#edges + 1] = { to = to, resource = resource_id(edge.resource) }
            end
            wire_task.connect = edges
        end
        wire_tasks[#wire_tasks + 1] = wire_task
    end
    local wire_exports: {string:string} = {}
    for _, export_name in ipairs(sorted_keys(exports)) do
        validate_name(export_name, "an export name")
        wire_exports[export_name] = resource_id(exports[export_name])
    end
    return { imports = imports, registrations = wire_registrations, resources = resources, tasks = wire_tasks,
        ports = ports, exports = non_empty(wire_exports) }
end

-- The recipe of descriptor's tasks, in order, and its exports.
function graph.build(desc: graph.BuildDesc): wbe.RendGraphRecipeVK
    local exports: {string:Resource} = {}
    for export_name, resource in pairs(desc.exports or {}) do
        validate_graph_resource(resource)
        exports[export_name] = resource
    end
    return build_recipe(desc.tasks, {}, exports)
end

return graph
