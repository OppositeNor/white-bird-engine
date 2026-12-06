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
local shader = require("manifest_utils.shader")

local KERNELS = "assets/shaders/pixel_sort/pixel_sort_kernel.slang"

-- A kernel built for one sort direction, selected by WBE_PIXEL_SORT_HORIZONTAL.
local function vertical(id, kernel)
    return shader.kernel(id, KERNELS, kernel, shader.default_variant({ WBE_PIXEL_SORT_HORIZONTAL = 0 }))
end

local function horizontal(id, kernel)
    return shader.kernel(id, KERNELS, kernel, shader.default_variant({ WBE_PIXEL_SORT_HORIZONTAL = 1 }))
end

return {
    shader.kernel("copy_pixel_sort_source_shader", KERNELS, "copy_pixel_sort_source"),
    vertical("count_pixel_sort_mask_vertical_shader", "count_pixel_sort_mask"),
    horizontal("count_pixel_sort_mask_horizontal_shader", "count_pixel_sort_mask"),
    shader.kernel("prefix_sum_pixel_sort_columns_shader", KERNELS, "prefix_sum_pixel_sort_columns"),
    vertical("register_pixel_sort_keys_vertical_shader", "register_pixel_sort_keys"),
    horizontal("register_pixel_sort_keys_horizontal_shader", "register_pixel_sort_keys"),
    vertical("write_sorted_pixels_vertical_shader", "write_sorted_pixels"),
    horizontal("write_sorted_pixels_horizontal_shader", "write_sorted_pixels"),
    shader.kernel("pixel_sorting_post_processing_shader", KERNELS, "pixel_sorting_post_processing"),
    shader.source("present_pixel_sort_shader", "assets/shaders/pixel_sort/present_pixel_sort.slang"),
    {
        id = "present_pixel_sort_pipeline",
        type = "graphics_pipeline",
        vertex_stage_id = "present_pixel_sort_shader",
        fragment_stage_id = "present_pixel_sort_shader",
        depth_test = false,
        depth_write = false,
    },
}
