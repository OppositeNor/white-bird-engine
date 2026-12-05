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
 * @file svogi_kernel.slang
 * @brief The SVOGI compute kernels, whose entry points the ACP generates; their building blocks are in svogi_utils.slang.
 */
#ifndef WBE_FILE_SVOGI_KERNEL_SLANG
#define WBE_FILE_SVOGI_KERNEL_SLANG

#include "svogi/svogi_utils.slang"
#include "prefix_scan/prefix_scan_utils.slang"
#include "sort/radix_sort_utils.slang"
#include "utils/utils.slang"
#include "utils/gpu_vector.slang"
#include "light/spot_light_utils.slang"

/**
 * @brief Inject the occupancy of every leaf and of every leaf's parent, one invocation per leaf.
 * @details Each invocation injects its leaf with inject_svo_leaf_occupancy(); after a workgroup barrier, the first 32
 * invocations each inject the parent of one block of eight leaves with inject_svo_leaf_parent_occupancy(). The workgroup
 * size, 256, is a multiple of eight, so the eight leaves sharing a parent are injected by one workgroup, and the low
 * invocations keep the parent writes in as few subgroups as possible. The workgroups are dispatched as a 2D grid, flattened
 * row by row, so the leaf capacity may need more workgroups than one dimension guarantees.
 * @param p_group_id The workgroup of the invocation in the 2D dispatch grid.
 * @param p_group_thread_id The invocation's index in its workgroup.
 * @param p_svo_info Spatial configuration of the SVO.
 * @param p_tree_nodes The SVO's nodes.
 * @param p_tree_leaves The SVO's leaves.
 * @param p_atlas The occupancy buffer, indexed by data index.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 */
[wbe::kernel(256)]
void inject_svo_occupancy(uint2 p_group_id : SV_GroupID, uint p_group_thread_id : SV_GroupThreadID,
                          [wbe::bind("svo_info")] ConstantBuffer<SVOInfo> p_svo_info,
                          [wbe::bind("svo_node_buffer")] StructuredBuffer<SVONode> p_tree_nodes,
                          [wbe::bind("svo_leaf_buffer")] StructuredBuffer<SVOLeaf> p_tree_leaves,
                          [wbe::bind("atlas", "write")] RWStructuredBuffer<float> p_atlas,
                          [wbe::push("frame_slot")] uint p_frame_slot) {
    uint group_index = p_group_id.y * WorkgroupCount().x + p_group_id.x;
    uint thread_id = group_index * 256 + p_group_thread_id;
    var svo_occupancy = SVOWriteBuffer<float>(SVO(p_tree_nodes, p_tree_leaves, p_svo_info, true), p_atlas);
    inject_svo_leaf_occupancy(svo_occupancy, thread_id, p_frame_slot);
    GroupMemoryBarrierWithGroupSync();
    if (p_group_thread_id >= 32) {
        return;
    }
    inject_svo_leaf_parent_occupancy(svo_occupancy, group_index * 256 + p_group_thread_id * 8, p_frame_slot);
}

/**
 * @brief Propagate the occupancy one level up the tree, from the nodes at p_child_depth to their parents.
 * @details The occupancy injection writes the leaves and their parents at depth max_depth - 1, so this kernel is
 * dispatched once for each child depth from max_depth - 1 down to 2, in that order, with one invocation for each block of
 * eight nodes. Nodes are allocated in blocks of eight siblings, so the invocation of a block is responsible for their
 * parent.
 * @param p_thread_id The invocation's index in the dispatch, which is the index of its block.
 * @param p_svo_info Spatial configuration of the SVO.
 * @param p_tree_nodes The SVO's nodes.
 * @param p_tree_leaves The SVO's leaves.
 * @param p_atlas The occupancy buffer, indexed by data index.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 * @param p_child_depth Depth of the child nodes this dispatch reads; their parents, one level up, are written.
 */
[wbe::kernel(64)]
void propagate_svogi_occupancy(uint p_thread_id : SV_DispatchThreadID,
                               [wbe::bind("svo_info")] ConstantBuffer<SVOInfo> p_svo_info,
                               [wbe::bind("svo_node_buffer")] StructuredBuffer<SVONode> p_tree_nodes,
                               [wbe::bind("svo_leaf_buffer")] StructuredBuffer<SVOLeaf> p_tree_leaves,
                               [wbe::bind("atlas")] RWStructuredBuffer<float> p_atlas,
                               [wbe::push("frame_slot")] uint p_frame_slot,
                               [wbe::push("child_depth")] uint p_child_depth) {
    var svo_occupancy = SVOWriteBuffer<float>(SVO(p_tree_nodes, p_tree_leaves, p_svo_info, true), p_atlas);
    propagate_svo_occupancy(svo_occupancy, p_thread_id * 8, p_child_depth, p_frame_slot);
}

// The staged radiance of inject_svogi_radiance(), in float3x3, where each row represents ir, ig, ib.
groupshared float3x3 inject_svogi_radiance_local_staged_buffer[256 * WBE_MAX_SPOT_LIGHT_COUNT];
// The (key, local index) of each staged radiance of inject_svogi_radiance().
groupshared uint2 inject_svogi_radiance_local_index_buffer[256 * WBE_MAX_SPOT_LIGHT_COUNT];
// The number of radiances inject_svogi_radiance() has staged in the workgroup.
groupshared uint inject_svogi_radiance_buffer_tracker;
// The first index of the workgroup's radiances in the global buffers.
groupshared uint inject_svogi_radiance_global_index_start;

/**
 * @brief Inject the flux of every spot light's reflective shadow-map texel into the leaf sub-voxel it lies in.
 * @details Each invocation reads one texel of every spot light, at its z-ordered position in the 16x16 workgroup. The flux
 * is treated as small virtual point lights at their positions in their leaves' unit cubes. The workgroup stages its
 * samples in groupshared memory, reserves one range of the global index and staged buffers, and writes them there.
 * @param p_group_id The workgroup of the invocation.
 * @param p_group_thread_id The invocation's position in its workgroup.
 * @param p_svo_info Spatial configuration of the SVO.
 * @param p_tree_nodes The SVO's nodes.
 * @param p_tree_leaves The SVO's leaves.
 * @param p_index_buffer The GPU vector receiving each sample's (key, index).
 * @param p_staged_buffer The buffer receiving each sample's radiance.
 * @param p_light_infos The spot light information.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 * @param p_lights The descriptor-heap resources of each spot light.
 */
[wbe::kernel(16, 16)]
void inject_svogi_radiance(uint3 p_group_id : SV_GroupID, uint3 p_group_thread_id : SV_GroupThreadID,
                           [wbe::bind("svo_info")] ConstantBuffer<SVOInfo> p_svo_info,
                           [wbe::bind("svo_node_buffer")] StructuredBuffer<SVONode> p_tree_nodes,
                           [wbe::bind("svo_leaf_buffer")] StructuredBuffer<SVOLeaf> p_tree_leaves,
                           [wbe::bind("index_buffer", "write")] RWByteAddressBuffer p_index_buffer,
                           [wbe::bind("staged_buffer", "write")] RWByteAddressBuffer p_staged_buffer,
                           [wbe::bind("spot_light_infos")] StructuredBuffer<SpotLightInfoBuffer> p_light_infos,
                           [wbe::push("frame_slot")] uint p_frame_slot,
                           [wbe::push_data] LightParamDescIndices p_lights[WBE_MAX_SPOT_LIGHT_COUNT]) {
    uint2 dispatch_thread_id = z_order_swizzle_16x16(p_group_id.xy, p_group_thread_id.xy);
    var index_buffer = GPUVector<uint2>(p_index_buffer, p_frame_slot);
    var staged_buffer = GPUVector<SegmentedWrapper<float3x3>>(p_staged_buffer, p_frame_slot);

    SVO svo = SVO(p_tree_nodes, p_tree_leaves, p_svo_info, true);
    uint spot_light_count = get_spot_light_count(p_light_infos);
    float2 uv = float2(dispatch_thread_id) / float2(uint2(16, 16) * WorkgroupCount().xy);
    if (all(p_group_thread_id.xy == uint2(0, 0))) {
        inject_svogi_radiance_buffer_tracker = 0;
    }
    GroupMemoryBarrierWithGroupSync();
    // We first gather all the voxels each invocation in this workgroup is going to write into, perform a sort on them, and
    // sum up the ones that are in the same voxel.
    for (uint spot_light_index = 0; spot_light_index < spot_light_count; ++spot_light_index) {
        SpotLight spot_light = SpotLight(p_light_infos, p_lights[spot_light_index], spot_light_index);
        // Read the position and the flux from the same shadow-map texel; the reflective shadow map shares its extent.
        uint2 shadow_size = spot_light.get_shadow_size();
        uint2 texel = min(uint2(uv * float2(shadow_size)), shadow_size - 1);
        float3 position = spot_light.shadow_texel_world_position(uv);
        // Only occupied leaves inside the SVO receive radiance.
        uint key;
        float3 subvoxel_position;
        if (!try_locate_svogi_subvoxel(svo, position, key, subvoxel_position)) {
            continue;
        }
        float3 color = spot_light.rsm_flux.Load(int3(int2(texel), 0)).rgb;
        uint index;
        InterlockedAdd(inject_svogi_radiance_buffer_tracker, 1, index);
        // We treat the flux as small VPLs. We inject those VPLs into the voxels, at their positions in their leaves, so
        // the reduction sums every sample of a leaf in one space.
        float3 leaf_position = subvoxel_pos_to_svo_pos(key % SVOGI_SUBVOXEL_COUNT, subvoxel_position);
        inject_svogi_radiance_local_index_buffer[index] = uint2(key, index);
        inject_svogi_radiance_local_staged_buffer[index] = make_svogi_subvoxel_radiance(leaf_position, color);
    }
    GroupMemoryBarrierWithGroupSync();
    if (all(p_group_thread_id.xy == uint2(0, 0))) {
        inject_svogi_radiance_global_index_start = index_buffer.atomic_expand(inject_svogi_radiance_buffer_tracker);
        // There might be racing conditions; however, since we atomically expanded index_buffer, it will end up >= the expected
        // size, so it's fine. Eventually, one of the workgroup would set this to the largest expected size, which is the one
        // we'd expect.
        staged_buffer.set_size(max(staged_buffer.size(), index_buffer.size()));
    }
    GroupMemoryBarrierWithGroupSync();
    // We have a maximum of 256 * WBE_MAX_SPOT_LIGHT_COUNT indices to write. Each invocation is responsible of WBE_MAX_SPOT_LIGHT_COUNT.
    uint thread_id = p_group_thread_id.xy.flatten(16);
    [unroll] for (uint i = 0; i < WBE_MAX_SPOT_LIGHT_COUNT; ++i) {
        uint index = thread_id * WBE_MAX_SPOT_LIGHT_COUNT + i;
        if (index >= inject_svogi_radiance_buffer_tracker) {
            return;
        }
        // The pair's entry is the global index of its staged radiance, which the sorted pairs gather through.
        uint global_index = inject_svogi_radiance_global_index_start + index;
        index_buffer.set(global_index, uint2(inject_svogi_radiance_local_index_buffer[index].x, global_index));
        staged_buffer.set(global_index, {inject_svogi_radiance_local_staged_buffer[index], 0});
    }
}

/**
 * @brief Prepare the radiance index buffer for the radiance sort.
 * @details The injection appends from every workgroup, so no workgroup knows the final pair count; this writes the
 * number of local sorts of the radix sort, from that count, to the metadata of the pairs. Must be dispatched with exactly
 * one workgroup, after the injection and before the sort.
 * @param p_keys The radiance index buffer, a GPU vector of (key, entry) pairs.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 */
[wbe::kernel(1, 1, 1)]
void prepare_svogi_radiance_sort([wbe::bind("keys")] RWByteAddressBuffer p_keys,
                                 [wbe::push("frame_slot")] uint p_frame_slot) {
    var keys = GPUVector<uint2>(p_keys, p_frame_slot);
    keys.set_header(WBE_RADIX_SORT_LOCAL_SORT_NUM_INDEX, radix_sort_local_sort_num(keys.size()));
}

/**
 * @brief Clear the reduced radiance of every occupied leaf, one invocation per leaf, with clear_svo_leaf_radiance().
 * @details Dispatched as inject_svo_occupancy() is, as a 2D grid of workgroups flattened row by row, before
 * write_svogi_reduced_radiance().
 * @param p_group_id The workgroup of the invocation in the 2D dispatch grid.
 * @param p_group_thread_id The invocation's index in its workgroup.
 * @param p_svo_info Spatial configuration of the SVO.
 * @param p_tree_nodes The SVO's nodes.
 * @param p_tree_leaves The SVO's leaves.
 * @param p_reduced_radiance The packed reduced radiance buffer, indexed by data index.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 */
[wbe::kernel(256)]
void clear_svogi_leaf_radiance(uint2 p_group_id : SV_GroupID, uint p_group_thread_id : SV_GroupThreadID,
                               [wbe::bind("svo_info")] ConstantBuffer<SVOInfo> p_svo_info,
                               [wbe::bind("svo_node_buffer")] StructuredBuffer<SVONode> p_tree_nodes,
                               [wbe::bind("svo_leaf_buffer")] StructuredBuffer<SVOLeaf> p_tree_leaves,
                               [wbe::bind("reduced_radiance", "write")] RWStructuredBuffer<SVOGIPackedRadiance> p_reduced_radiance,
                               [wbe::push("frame_slot")] uint p_frame_slot) {
    uint leaf_index = (p_group_id.y * WorkgroupCount().x + p_group_id.x) * 256 + p_group_thread_id;
    var svo_radiance = SVOWriteBuffer<SVOGIPackedRadiance>(SVO(p_tree_nodes, p_tree_leaves, p_svo_info, true), p_reduced_radiance);
    clear_svo_leaf_radiance(svo_radiance, leaf_index, p_frame_slot);
}

/**
 * @brief Gather the staged radiance in the sorted order of the radiance pairs and mark where each data index's samples
 * start, for a segmented scan.
 * @details Element i of p_scan_buffer receives the staged radiance that sorted pair i names with a count of 1, and a break
 * of 1 on the first pair and where the pair's data index (key / SVOGI_SUBVOXEL_COUNT) differs from the previous pair's, 0
 * otherwise; the pairs are sorted by key, so each data index's samples are one segment. The first invocation sets the
 * size of p_scan_buffer to the pair count. Dispatch one invocation per pair the radiance index buffer has room for; invocations
 * past the pair count write no element.
 * @param p_thread_id The invocation's index in the dispatch, which is the index of its pair.
 * @param p_keys The sorted radiance index buffer, a GPU vector of (key, entry) pairs.
 * @param p_staged_buffer The staged radiance, a GPU vector indexed by entry.
 * @param p_scan_buffer Receives the gathered radiance, a GPU vector of SegmentedWrapper<Counted<float3x3>> with room for
 * every pair.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 */
[wbe::kernel(256)]
void gather_svogi_radiance(uint p_thread_id : SV_DispatchThreadID,
                           [wbe::bind("keys", "read")] RWByteAddressBuffer p_keys,
                           [wbe::bind("staged_buffer", "read")] RWByteAddressBuffer p_staged_buffer,
                           [wbe::bind("scan_buffer", "write")] RWByteAddressBuffer p_scan_buffer,
                           [wbe::push("frame_slot")] uint p_frame_slot) {
    var keys = GPUVector<uint2>(p_keys, p_frame_slot);
    var staged_buffer = GPUVector<SegmentedWrapper<float3x3>>(p_staged_buffer, p_frame_slot);
    var scan_buffer = GPUVector<SegmentedWrapper<Counted<float3x3>>>(p_scan_buffer, p_frame_slot);
    uint pair_count = keys.size();
    if (p_thread_id == 0) {
        scan_buffer.set_size(pair_count);
    }
    if (p_thread_id >= pair_count) {
        return;
    }
    uint2 pair = keys.get(p_thread_id);
    uint data_index = pair.x / SVOGI_SUBVOXEL_COUNT;
    bool starts_segment = p_thread_id == 0 || keys.get(p_thread_id - 1).x / SVOGI_SUBVOXEL_COUNT != data_index;
    Counted<float3x3> sample = { staged_buffer.get(pair.y).value, 1 };
    scan_buffer.set(p_thread_id, { sample, starts_segment ? 1 : 0 });
}

/**
 * @brief Write the average of every data index's samples to the reduced radiance buffer: the sum of the last element of
 * its segment after the segmented scan, divided by the element's count of samples.
 * @details The invocation of the last pair of each data index, where the next pair's data index differs or no pair
 * follows, writes its scanned element's sum divided by its count to the data index's element; the other invocations
 * write nothing. Dispatch
 * as gather_svogi_radiance(), after the segmented inclusive scan of p_scan_buffer and after clear_svogi_leaf_radiance().
 * @param p_thread_id The invocation's index in the dispatch, which is the index of its pair.
 * @param p_keys The sorted radiance index buffer, a GPU vector of (key, entry) pairs.
 * @param p_scan_buffer The gathered radiance after the segmented scan, a GPU vector of
 * SegmentedWrapper<Counted<float3x3>> parallel to p_keys.
 * @param p_reduced_radiance Receives the packed reduced radiance, indexed by data index.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 */
[wbe::kernel(256)]
void write_svogi_reduced_radiance(uint p_thread_id : SV_DispatchThreadID,
                                  [wbe::bind("keys", "read")] RWByteAddressBuffer p_keys,
                                  [wbe::bind("scan_buffer", "read")] RWByteAddressBuffer p_scan_buffer,
                                  [wbe::bind("reduced_radiance", "write")] RWStructuredBuffer<SVOGIPackedRadiance> p_reduced_radiance,
                                  [wbe::push("frame_slot")] uint p_frame_slot) {
    var keys = GPUVector<uint2>(p_keys, p_frame_slot);
    var scan_buffer = GPUVector<SegmentedWrapper<Counted<float3x3>>>(p_scan_buffer, p_frame_slot);
    uint pair_count = keys.size();
    if (p_thread_id >= pair_count) {
        return;
    }
    uint data_index = keys.get(p_thread_id).x / SVOGI_SUBVOXEL_COUNT;
    if (p_thread_id + 1 < pair_count && keys.get(p_thread_id + 1).x / SVOGI_SUBVOXEL_COUNT == data_index) {
        return;
    }
    uint reduced_count;
    uint reduced_stride;
    p_reduced_radiance.GetDimensions(reduced_count, reduced_stride);
    WBE_SHADER_DEBUG_ASSERT(data_index < reduced_count, ShaderDebugError::SVO_VOXEL_DATA_INDEX_OVERFLOW, p_frame_slot);
    Counted<float3x3> total = scan_buffer.get(p_thread_id).value;
    p_reduced_radiance[data_index] = pack_svogi_radiance(total.value / float(total.count));
}

/**
 * @brief Inject the radiance of the parent of every block of eight sibling leaves with inject_svo_leaf_parent_radiance(),
 * one invocation per block.
 * @details The workgroups are dispatched as a 2D grid, flattened row by row, so the leaf block capacity may need more
 * workgroups than one dimension guarantees. Dispatch after write_svogi_reduced_radiance().
 * @param p_group_id The workgroup of the invocation in the 2D dispatch grid.
 * @param p_group_thread_id The invocation's index in its workgroup.
 * @param p_svo_info Spatial configuration of the SVO.
 * @param p_tree_nodes The SVO's nodes.
 * @param p_tree_leaves The SVO's leaves.
 * @param p_reduced_radiance The packed reduced radiance buffer, indexed by data index.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 */
[wbe::kernel(256)]
void inject_svogi_leaf_parent_radiance(uint2 p_group_id : SV_GroupID, uint p_group_thread_id : SV_GroupThreadID,
                                       [wbe::bind("svo_info")] ConstantBuffer<SVOInfo> p_svo_info,
                                       [wbe::bind("svo_node_buffer")] StructuredBuffer<SVONode> p_tree_nodes,
                                       [wbe::bind("svo_leaf_buffer")] StructuredBuffer<SVOLeaf> p_tree_leaves,
                                       [wbe::bind("reduced_radiance")] RWStructuredBuffer<SVOGIPackedRadiance> p_reduced_radiance,
                                       [wbe::push("frame_slot")] uint p_frame_slot) {
    uint block = (p_group_id.y * WorkgroupCount().x + p_group_id.x) * 256 + p_group_thread_id;
    var svo_radiance = SVOWriteBuffer<SVOGIPackedRadiance>(SVO(p_tree_nodes, p_tree_leaves, p_svo_info, true), p_reduced_radiance);
    inject_svo_leaf_parent_radiance(svo_radiance, block * 8, p_frame_slot);
}

/**
 * @brief Propagate the radiance one level up the tree, from the nodes at p_child_depth to their parents, with
 * propagate_svo_radiance().
 * @details Dispatched as propagate_svogi_occupancy() is, once for each child depth from max_depth - 1 down to 2, after
 * inject_svogi_leaf_parent_radiance().
 * @param p_thread_id The invocation's index in the dispatch, which is the index of its block.
 * @param p_svo_info Spatial configuration of the SVO.
 * @param p_tree_nodes The SVO's nodes.
 * @param p_tree_leaves The SVO's leaves.
 * @param p_reduced_radiance The packed reduced radiance buffer, indexed by data index.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 * @param p_child_depth Depth of the child nodes this dispatch reads; their parents, one level up, are written.
 */
[wbe::kernel(64)]
void propagate_svogi_radiance(uint p_thread_id : SV_DispatchThreadID,
                              [wbe::bind("svo_info")] ConstantBuffer<SVOInfo> p_svo_info,
                              [wbe::bind("svo_node_buffer")] StructuredBuffer<SVONode> p_tree_nodes,
                              [wbe::bind("svo_leaf_buffer")] StructuredBuffer<SVOLeaf> p_tree_leaves,
                              [wbe::bind("reduced_radiance")] RWStructuredBuffer<SVOGIPackedRadiance> p_reduced_radiance,
                              [wbe::push("frame_slot")] uint p_frame_slot,
                              [wbe::push("child_depth")] uint p_child_depth) {
    var svo_radiance = SVOWriteBuffer<SVOGIPackedRadiance>(SVO(p_tree_nodes, p_tree_leaves, p_svo_info, true), p_reduced_radiance);
    propagate_svo_radiance(svo_radiance, p_thread_id * 8, p_child_depth, p_frame_slot);
}
#endif
