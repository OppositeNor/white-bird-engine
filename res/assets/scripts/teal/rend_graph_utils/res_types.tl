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

-- Declarations of the resource handles of render-graph recipes and the functions of rend_graph_utils.res, which
-- implements them. Import them as types only with `local type res_types = require("rend_graph_utils.res_types")`; recipes
-- name them through rend_graph_utils.res (`res.Resource`).

local type wbe = require("wbe")

local record res_types
    -- A resource the recipe declares (a buffer, image, image view, or sampler, whose id the graph generates when it is
    -- built), an import C++ supplies, a member of an imported composite, a subgraph port, or a registered entry. A view
    -- retains its source image.
    record Resource
        kind: string
        -- The id of an import or member, the name of a port, or the key of a registered entry; nil for a declared resource.
        key: string
        -- The debug name of a declared resource.
        name: string
        resource_type: string
        description: wbe.RendRecipeResourceVK
        -- The description a registered handle (or a registered image's import) is registered with, and the reflected
        -- name of its struct, which selects the registrator; nil for a handle naming an entry registered elsewhere.
        -- The handle only carries them: graph.build() registers the entry when a built task names the handle.
        registered_description: any
        registered_description_type: string
        dependencies: {Resource}
        -- The image's default view, or a new view of it configured by view.
        view: function(self: Resource, view?: ImageViewDesc): Resource
        -- A member of an imported composite, which C++ registers as `<import id>.<member>`.
        member: function(self: Resource, name: string): Resource
    end

    -- The descriptors of declared resources: their reflected parameters and an optional debug name, which names the
    -- objects the graph creates for them.
    interface BufferDesc is wbe.RendBufferParamsVK
        name: string
    end

    interface ImageDesc is wbe.RendImageParamsVK
        name: string
    end

    interface ImageViewDesc is wbe.RendImageViewParamsVK
        name: string
    end

    interface SamplerDesc is wbe.RendSamplerParamsVK
        name: string
    end

    buffer: function(desc: BufferDesc): Resource
    -- A buffer of usage buffer_storage.
    storage_buffer: function(desc: BufferDesc): Resource
    image: function(desc: ImageDesc): Resource
    -- An image of usage image_read_write.
    storage_image: function(desc: ImageDesc): Resource
    image_view: function(image: Resource, desc?: ImageViewDesc): Resource
    clamp_to_edge_sampler: function(desc?: SamplerDesc): Resource
    -- Entries registered on the render graph under key. With a description, the handle carries it, and the build
    -- registers the entry when a task names the handle, merging equal registrations of a key; without one, it names an
    -- entry registered elsewhere.
    mesh: function(key: string, description?: wbe.RDParamsMeshVK): Resource
    compute_pipeline: function(key: string, description?: wbe.RDParamsComputePipelineVK): Resource
    graphics_pipeline: function(key: string, description?: wbe.RDParamsGraphicsPipelineVK): Resource
    -- A compute pipeline compiled from a variant of the shader shader: the default variant registered under the same key,
    -- or the named one under `<shader>[<variant>]`.
    shader_compute_pipeline: function(shader: string, variant?: string): Resource
    -- An entry of a custom description type: type_name is the reflected name of the description struct, which selects the
    -- registrator, and resource_type the C++ type of the registered object.
    registered_resource: function(key: string, type_name: string, description: any, resource_type: string): Resource
    -- A registered image, bound like an import.
    registered_image: function(key: string, description: wbe.RDParamsImageVK): Resource
    -- A resource C++ supplies under id.
    import: function(id: string): Resource
    -- A port of a subgraph, which the subgraph binds to a resource of the enclosing graph.
    port: function(name: string): Resource
end

return res_types
