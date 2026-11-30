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

-- The resource handles of render-graph recipes, declared in rend_graph_utils.res_types: resources the recipe declares,
-- imports, ports, and entries registered on the graph. Creating a handle only describes the resource; a registered
-- handle carries its description, and graph.build() registers the entry when a built task names it.

local type wbe = require("wbe")
local res = require("rend_graph_utils.res_types")
local handles = require("rend_graph_utils.handles")

local type Resource = res.Resource

local function is_image(resource_handle: Resource): boolean
    local kind = resource_handle.kind
    return kind == "image" or kind == "import" or kind == "member" or kind == "port"
end

local function new_resource(resource_handle: Resource): Resource
    resource_handle.dependencies = resource_handle.dependencies or {}
    handles.add_resource(resource_handle)
    local default_view: Resource
    function resource_handle:view(view?: res.ImageViewDesc): Resource
        if view ~= nil then
            return res.image_view(self, view)
        end
        if default_view == nil then
            -- The default view takes the image's debug name.
            default_view = res.image_view(self, { name = self.name })
        end
        return default_view
    end
    function resource_handle:member(member_name: string): Resource
        if self.kind ~= "import" then
            error("rend_graph: only imports have members.", 2)
        end
        handles.validate_name(member_name, "a member name")
        return new_resource({ kind = "member", key = self.key .. "." .. member_name, dependencies = { self } })
    end
    return resource_handle
end

-- The reflected parameters of a descriptor, without its debug name, and the debug name.
local function desc_params(desc: any): {string:any}, string
    local params: {string:any} = {}
    for key, value in pairs((desc or {}) as {string:any}) do
        params[key] = handles.snapshot(value)
    end
    local name = params.name as string
    params.name = nil
    handles.validate_optional_name(name)
    return params, name
end

local function declared_resource(kind: string, name: string, description: wbe.RendRecipeResourceVK,
    dependencies?: {Resource}): Resource
    return new_resource({ kind = kind, name = name, description = description, dependencies = dependencies })
end

-- Attach the description resource_handle is registered with, of the reflected struct type_name. It is validated and
-- copied now, so that a wrong description fails at the call that passes it and later changes to the table do not reach
-- it; graph.build() registers it.
local function describe_registration(resource_handle: Resource, type_name: string, resource_description: any): Resource
    handles.validate_name(type_name, "a description type name")
    if handles.contains_handle(resource_description) then
        error("rend_graph: registration descriptions hold no handles.", 3)
    end
    resource_handle.registered_description = handles.snapshot(resource_description)
    resource_handle.registered_description_type = type_name
    return resource_handle
end

-- A handle of the entry registered under resource_key whose object is of the C++ type resource_type, described by
-- resource_description of the struct type_name when it has one.
local function registered_resource(resource_key: string, resource_type: string, type_name: string,
    resource_description: any): Resource
    handles.validate_name(resource_key, "a registration key")
    local resource = new_resource({ kind = "registered", key = resource_key, resource_type = resource_type })
    if resource_description == nil then
        return resource
    end
    return describe_registration(resource, type_name, resource_description)
end

function res.buffer(desc: res.BufferDesc): Resource
    local params, name = desc_params(desc)
    return declared_resource("buffer", name, { buffer = (params as any) as wbe.RendBufferParamsVK })
end

function res.storage_buffer(desc: res.BufferDesc): Resource
    if desc.usage ~= nil then
        error("rend_graph: storage_buffer() sets the usage; declare other buffers with buffer().", 2)
    end
    local params, name = desc_params(desc)
    params.usage = "buffer_storage"
    return declared_resource("buffer", name, { buffer = (params as any) as wbe.RendBufferParamsVK })
end

-- A graph-owned image. Omitted fields keep the defaults of wbe.RendImageParamsVK.
function res.image(desc: res.ImageDesc): Resource
    local params, name = desc_params(desc)
    return declared_resource("image", name, { image = (params as any) as wbe.RendImageParamsVK })
end

function res.storage_image(desc: res.ImageDesc): Resource
    if desc.usage ~= nil then
        error("rend_graph: storage_image() sets the usage; declare other images with image().", 2)
    end
    local params, name = desc_params(desc)
    params.usage = "image_read_write"
    return declared_resource("image", name, { image = (params as any) as wbe.RendImageParamsVK })
end

-- A view keeps its source image reachable even when no task accesses the image directly. The build fills in the image's
-- id.
function res.image_view(image: Resource, desc?: res.ImageViewDesc): Resource
    handles.validate_resource(image)
    if not is_image(image) then
        error("rend_graph: image views require an image resource.", 2)
    end
    local params, name = desc_params(desc)
    return declared_resource("image_view", name,
        { image_view = { image = "", view = (params as any) as wbe.RendImageViewParamsVK } }, { image })
end

function res.clamp_to_edge_sampler(desc?: res.SamplerDesc): Resource
    local params, name = desc_params(desc)
    params.address_mode_u = "clamp_to_edge"
    params.address_mode_v = "clamp_to_edge"
    params.address_mode_w = "clamp_to_edge"
    return declared_resource("sampler", name, { sampler = (params as any) as wbe.RendSamplerParamsVK })
end

-- A mesh registered on the render graph under resource_key. With a description, the handle carries it;
-- without one, it names a mesh registered elsewhere, and a draw naming a key nobody registered registers the mesh
-- resource of that key with the default options.
function res.mesh(resource_key: string, resource_description?: wbe.RDParamsMeshVK): Resource
    return registered_resource(resource_key, "WhiteBirdEngine::MeshResourcesVK", "RDParamsMeshVK", resource_description)
end

-- Pipelines are resources registered on the render graph under resource_key. With a description, the handle carries the
-- pipeline's description.
function res.compute_pipeline(resource_key: string, resource_description?: wbe.RDParamsComputePipelineVK): Resource
    return registered_resource(resource_key, "WhiteBirdEngine::ROComputePipelineVK", "RDParamsComputePipelineVK",
        resource_description)
end

function res.graphics_pipeline(resource_key: string, resource_description?: wbe.RDParamsGraphicsPipelineVK): Resource
    return registered_resource(resource_key, "WhiteBirdEngine::ROGraphicsPipelineVK", "RDParamsGraphicsPipelineVK",
        resource_description)
end

-- A compute pipeline compiled from a variant of the shader shader_key. The default variant is registered under
-- shader_key, and a named one under `<shader_key>[<variant>]`, so the variants of one shader are distinct registrations.
function res.shader_compute_pipeline(shader_key: string, variant?: string): Resource
    if variant == nil or variant == "" then
        return res.compute_pipeline(shader_key, { shader = shader_key })
    end
    return res.compute_pipeline(shader_key .. "[" .. variant .. "]", { shader = shader_key, variant = variant })
end

-- A resource of a custom description type, registered under resource_key: type_name is the reflected name of the
-- description struct, which selects the registrator, and resource_type the C++ type of the registered object.
function res.registered_resource(resource_key: string, type_name: string, resource_description: any,
    resource_type: string): Resource
    local resource = registered_resource(resource_key, resource_type, type_name, nil)
    return describe_registration(resource, type_name, resource_description)
end

-- A resource C++ supplies under identifier; import handles of the same identifier denote the same import.
function res.import(identifier: string): Resource
    handles.validate_name(identifier, "an import id")
    return new_resource({ kind = "import", key = identifier })
end

-- An image registered on the render graph under resource_key and bound like an import: C++ resolves the unsupplied
-- import to the registered view.
function res.registered_image(resource_key: string, resource_description: wbe.RDParamsImageVK): Resource
    local resource = res.import(resource_key)
    return describe_registration(resource, "RDParamsImageVK", resource_description)
end

-- A port of a subgraph, which the subgraph binds to a resource of the enclosing graph.
function res.port(port_name: string): Resource
    handles.validate_name(port_name, "a port name")
    return new_resource({ kind = "port", key = port_name })
end

return res
