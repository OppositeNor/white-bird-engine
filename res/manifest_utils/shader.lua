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

-- Builders of shader resource declarations. They only fill in repeated fields; every call returns a fresh table.
local shader = {}

-- Expands a map of preprocessor defines, `{ NAME = value }`, into a variant's `values` list, sorted by name so the
-- output does not depend on table iteration order. Values are converted with tostring().
function shader.defines(defines)
    local names = {}
    for name in pairs(defines) do
        names[#names + 1] = name
    end
    table.sort(names)
    local values = {}
    for _, name in ipairs(names) do
        values[#values + 1] = { name = name, value = tostring(defines[name]) }
    end
    return values
end

-- A shader variant named `name` that defines `defines` (see shader.defines()), or nothing when `defines` is nil.
function shader.variant(name, defines)
    if defines == nil then
        return { name = name }
    end
    return { name = name, values = shader.defines(defines) }
end

-- The variants list of a shader built only once, as its `default` variant defining `defines`.
function shader.default_variant(defines)
    return { shader.variant("default", defines) }
end

-- A shader resource compiled from the source file `src` with its entry points, such as a graphics shader.
-- `variants`, when given, is its list of variants (see shader.variant()).
function shader.source(id, src, variants)
    return {
        id = id,
        source_type = "shader",
        src = src,
        variants = variants,
    }
end

-- A compute kernel shader resource: kernel function `kernel` of the kernel file `src`. `variants`, when given, is its
-- list of variants (see shader.variant() and shader.default_variant()).
function shader.kernel(id, src, kernel, variants)
    return {
        id = id,
        source_type = "shader",
        src = src,
        kernel = kernel,
        variants = variants,
    }
end

return shader
