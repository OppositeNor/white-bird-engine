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

local KERNELS = "assets/shaders/sort/sort_kernel.slang"

local function kernel(id, kernel_name)
    return shader.kernel(id, KERNELS, kernel_name or id)
end

-- One radix pass over the 8 key bits starting at `low_bit`.
local function bit_region(id, kernel_name, low_bit)
    return shader.kernel(id, KERNELS, kernel_name, shader.default_variant({ WBE_RADIX_HISTOGRAM_BIT_REGION = low_bit }))
end

return {
    bit_region("radix_sort_histogram_workgroup_process_0_8", "radix_sort_histogram_workgroup_process", 0),
    bit_region("radix_sort_histogram_workgroup_process_8_16", "radix_sort_histogram_workgroup_process", 8),
    bit_region("radix_sort_histogram_workgroup_process_16_24", "radix_sort_histogram_workgroup_process", 16),
    bit_region("radix_sort_histogram_workgroup_process_24_32", "radix_sort_histogram_workgroup_process", 24),

    kernel("radix_sort_histogram_prefix_sum"),
    kernel("radix_sort_histogram_overflow_prefix_sum"),
    kernel("radix_sort_histogram_add_overflow"),
    kernel("radix_sort_prepare_dispatch"),

    bit_region("radix_sort_scatter_0_8", "radix_sort_scatter", 0),
    bit_region("radix_sort_scatter_8_16", "radix_sort_scatter", 8),
    bit_region("radix_sort_scatter_16_24", "radix_sort_scatter", 16),
    bit_region("radix_sort_scatter_24_32", "radix_sort_scatter", 24),

    bit_region("radix_sort_uint2_histogram_workgroup_process_0_8", "radix_sort_uint2_histogram_workgroup_process", 0),
    bit_region("radix_sort_uint2_histogram_workgroup_process_8_16", "radix_sort_uint2_histogram_workgroup_process", 8),
    bit_region("radix_sort_uint2_histogram_workgroup_process_16_24", "radix_sort_uint2_histogram_workgroup_process", 16),
    bit_region("radix_sort_uint2_histogram_workgroup_process_24_32", "radix_sort_uint2_histogram_workgroup_process", 24),
    bit_region("radix_sort_uint2_histogram_workgroup_process_32_40", "radix_sort_uint2_histogram_workgroup_process", 32),
    bit_region("radix_sort_uint2_histogram_workgroup_process_40_48", "radix_sort_uint2_histogram_workgroup_process", 40),
    bit_region("radix_sort_uint2_histogram_workgroup_process_48_56", "radix_sort_uint2_histogram_workgroup_process", 48),
    bit_region("radix_sort_uint2_histogram_workgroup_process_56_64", "radix_sort_uint2_histogram_workgroup_process", 56),

    bit_region("radix_sort_uint2_scatter_0_8", "radix_sort_uint2_scatter_keys", 0),
    bit_region("radix_sort_uint2_scatter_8_16", "radix_sort_uint2_scatter_keys", 8),
    bit_region("radix_sort_uint2_scatter_16_24", "radix_sort_uint2_scatter_keys", 16),
    bit_region("radix_sort_uint2_scatter_24_32", "radix_sort_uint2_scatter_keys", 24),
    bit_region("radix_sort_uint2_scatter_32_40", "radix_sort_uint2_scatter_keys", 32),
    bit_region("radix_sort_uint2_scatter_40_48", "radix_sort_uint2_scatter_keys", 40),
    bit_region("radix_sort_uint2_scatter_48_56", "radix_sort_uint2_scatter_keys", 48),
    bit_region("radix_sort_uint2_scatter_56_64", "radix_sort_uint2_scatter_keys", 56),
}
