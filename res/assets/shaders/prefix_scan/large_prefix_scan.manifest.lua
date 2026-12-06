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

local KERNELS = "assets/shaders/prefix_scan/prefix_scan_kernel.slang"

-- The default variant scans uint with Add; the segmented one scans SegmentedWrapper<Counted<float3x3>> with SegmentedPrefix
-- and CountedPrefix, so that each segment's sums carry its element count.
local function scan_kernel(id, kernel)
    return shader.kernel(id, KERNELS, kernel, {
        shader.variant("default"),
        shader.variant("segmented", {
            WBE_PREFIX_SCAN_TYPE = "SegmentedWrapper<Counted<float3x3>>",
            WBE_PREFIX_SCAN_OPERATION = "SegmentedPrefix<Counted<float3x3>, CountedPrefix<float3x3, Add<float3x3>>>",
        }),
    })
end

return {
    scan_kernel("large_prefix_scan_prepare_dispatch", "large_prefix_scan_prepare_dispatch"),
    scan_kernel("large_prefix_scan_blocks", "large_prefix_scan_blocks_kernel"),
    scan_kernel("large_prefix_scan_sections", "large_prefix_scan_sections_kernel"),
    scan_kernel("large_prefix_scan_totals", "large_prefix_scan_totals_kernel"),
    scan_kernel("large_prefix_scan_add", "large_prefix_scan_add_kernel"),
}
