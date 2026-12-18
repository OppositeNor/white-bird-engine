/* Copyright 2026 OppositeNor

   Licensed under the Apache License, Version 2.0 (the "License");
   you may not use this file except in compliance with the License.
   You may obtain a copy of the License at

       http://www.apache.org/licenses/LICENSE-2.0

   Unless required by applicable law or agreed to in writing, software
   distributed under the License is distributed on an "AS IS" BASIS,
   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
   See the License for the specific language governing permissions and
   limitations under the License.
*/
/**
 * @file svogi_cone_trace.slang
 * @brief Test kernel that runs cone_tracing() once per cone.
 * @details Dispatch one thread per cone; no defines are required. Each cone is two elements: (start_pos, cone_angle_tanhalf)
 * and (dir, max_distance). Each result is four elements: the three rows of the radiance in xyz, then the opacity in x.
 */
#include "svogi/svogi_utils.slang"

StructuredBuffer<SVONode> nodes;
StructuredBuffer<SVOLeaf> leaves;
StructuredBuffer<SVOInfo> tree_info;
StructuredBuffer<float> occupancy;
StructuredBuffer<SVOGIPackedRadiance> radiance;
StructuredBuffer<float4> cones;
RWStructuredBuffer<float4> results;

[shader("compute")]
[numthreads(32, 1, 1)]
void main(uint3 p_dispatch_thread_id : SV_DispatchThreadID) {
    uint cone_element_count;
    uint cone_stride;
    cones.GetDimensions(cone_element_count, cone_stride);
    uint index = p_dispatch_thread_id.x;
    if (index >= cone_element_count / 2) {
        return;
    }
    Cone cone;
    cone.start_pos = cones[index * 2].xyz;
    cone.cone_angle_tanhalf = cones[index * 2].w;
    cone.dir = cones[index * 2 + 1].xyz;
    cone.max_distance = cones[index * 2 + 1].w;
    SVOReadBuffer<float> svo_occupancy = SVOReadBuffer<float>(SVO(nodes, leaves, tree_info[0], true), occupancy);
    SVOGIConeTraceResult result = cone_tracing(svo_occupancy, radiance, cone, 0);
    [unroll] for (uint row = 0; row < 3; ++row) {
        results[index * 4 + row] = float4(result.radiance[row], 0.0);
    }
    results[index * 4 + 3] = float4(result.opacity, 0.0, 0.0, 0.0);
}
