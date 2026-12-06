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

local KERNELS = "assets/shaders/svogi/svogi_kernel.slang"

return {
    shader.kernel("svogi_occupancy_injection", KERNELS, "inject_svo_occupancy"),
    shader.kernel("svogi_radiance_injection", KERNELS, "inject_svogi_radiance"),
    shader.kernel("svogi_radiance_sort_prepare", KERNELS, "prepare_svogi_radiance_sort"),
    shader.kernel("svogi_occupancy_propagation", KERNELS, "propagate_svogi_occupancy"),
    shader.kernel("svogi_radiance_clear", KERNELS, "clear_svogi_leaf_radiance"),
    shader.kernel("svogi_radiance_gather", KERNELS, "gather_svogi_radiance"),
    shader.kernel("svogi_radiance_reduced_write", KERNELS, "write_svogi_reduced_radiance"),
    shader.kernel("svogi_radiance_leaf_parent_injection", KERNELS, "inject_svogi_leaf_parent_radiance"),
    shader.kernel("svogi_radiance_propagation", KERNELS, "propagate_svogi_radiance"),
}
