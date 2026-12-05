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
#ifndef WBE_FILE_SVOGI_UTILS_SLANG
#define WBE_FILE_SVOGI_UTILS_SLANG

#define WBE_SVO_CONE_TRACE_MAX_STEPS 128

#include "svo/svo.slang"

struct SVOGIData {
    /**
     * @brief RGB color, alpha used for opacity.
     */
    float4 color;
    /**
     * @brief The average vector. The length encodes the variance: var = (1 - |average_vector|) / |average_vector|.
     */
    float3 average_vector;
};

/**
 * @brief Get the parent of one block of eight sibling leaves when the parent still references the block.
 * @details Fails when the block lies past svo.get_total_leaves(), or is a static block superseded by a dynamic one, which
 * still names its parent, so only the referenced block of a parent succeeds.
 * @param p_svo The SVO.
 * @param p_block_index Index of the block's first leaf; a multiple of eight.
 * @param p_parent Receives the parent node; unspecified on failure.
 * @return Whether the block is allocated and referenced by its parent.
 */
bool try_get_svo_leaf_block_parent(SVO p_svo, uint p_block_index, out SVONode p_parent) {
    p_parent = {};
    if (p_block_index >= p_svo.get_total_leaves()) {
        return false;
    }
    p_parent = p_svo.get_node(uint(p_svo.get_leaf(p_block_index).parent_index));
    SVONode::ChildrenState expected_state =
        p_block_index >= p_svo.info.leaves_count ? SVONode::ChildrenState::LEAF_DYNAMIC : SVONode::ChildrenState::LEAF;
    return p_parent.get_children_state() == expected_state && p_parent.get_children_index() == p_block_index;
}

/**
 * @brief Get the parent of one block of eight sibling nodes at a depth when the parent still references the block.
 * @details Fails when the block lies past svo.get_total_nodes(), holds the root's sectors, which have no stored parent, is
 * not at p_child_depth, or is a static block superseded by a dynamic one, which still names its parent, so only the
 * referenced block of a parent succeeds.
 * @param p_svo The SVO.
 * @param p_block_index Index of the block's first node; a multiple of eight.
 * @param p_child_depth Depth the block must be at.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 * @param p_parent Receives the parent node; unspecified on failure.
 * @return Whether the block is allocated at p_child_depth and referenced by its parent.
 */
bool try_get_svo_node_block_parent(SVO p_svo, uint p_block_index, uint p_child_depth, uint p_frame_slot,
    out SVONode p_parent) {
    p_parent = {};
    if (p_block_index >= p_svo.get_total_nodes()) {
        return false;
    }
    SVONode first_child = p_svo.get_node(p_block_index);
    if (!first_child.has_parent() || p_svo.get_node_depth(p_block_index, p_frame_slot) != p_child_depth) {
        return false;
    }
    p_parent = p_svo.get_node(first_child.get_parent_index());
    SVONode::ChildrenState expected_state =
        p_block_index >= p_svo.info.node_count ? SVONode::ChildrenState::NODE_DYNAMIC : SVONode::ChildrenState::NODE;
    return p_parent.get_children_state() == expected_state && p_parent.get_children_index() == p_block_index;
}

/**
 * @brief Test whether a node has children, nodes or leaves, so that the SVOGI injection and propagation write its data.
 * @param p_node The node.
 * @return Whether its children state is NODE, NODE_DYNAMIC, LEAF, or LEAF_DYNAMIC.
 */
bool svo_node_has_children(SVONode p_node) {
    SVONode::ChildrenState state = p_node.get_children_state();
    return state == SVONode::ChildrenState::NODE || state == SVONode::ChildrenState::NODE_DYNAMIC ||
           state == SVONode::ChildrenState::LEAF || state == SVONode::ChildrenState::LEAF_DYNAMIC;
}

/**
 * @brief Inject the occupancy of one leaf.
 * @details Writes 1 to the element of a leaf that svo.is_leaf_occupied() reports; nothing is written for an unoccupied or
 * superseded leaf, or for an index past svo.get_total_leaves().
 * @param p_svo_occupancy The SVO with its occupancy buffer, indexed by data index.
 * @param p_leaf_index Index of the leaf.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 */
void inject_svo_leaf_occupancy(SVOWriteBuffer<float> p_svo_occupancy, uint p_leaf_index, uint p_frame_slot) {
    SVO svo = p_svo_occupancy.svo;
    if (p_leaf_index < svo.get_total_leaves() && svo.is_leaf_occupied(p_leaf_index, p_frame_slot)) {
        p_svo_occupancy.write_data_at_index(svo.get_leaf(p_leaf_index).data_index, 1.0f, p_frame_slot);
    }
}

/**
 * @brief Inject the occupancy of the parent of one block of eight sibling leaves.
 * @details Writes the fraction of the parent's occupied sectors, from its children_data, to the parent's element, so it
 * does not depend on the leaves' elements. Nothing is written when the block lies past svo.get_total_leaves() or is a static
 * block superseded by a dynamic one, which still names its parent; only the referenced block writes a parent, so the
 * blocks may be injected concurrently.
 * @param p_svo_occupancy The SVO with its occupancy buffer, indexed by data index.
 * @param p_block_index Index of the block's first leaf; a multiple of eight.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 */
void inject_svo_leaf_parent_occupancy(SVOWriteBuffer<float> p_svo_occupancy, uint p_block_index, uint p_frame_slot) {
    SVONode parent;
    if (!try_get_svo_leaf_block_parent(p_svo_occupancy.svo, p_block_index, parent)) {
        return;
    }
    p_svo_occupancy.write_data_at_index(parent.data_index, float(parent.count_children_occupancy()) / 8.0f, p_frame_slot);
}

/**
 * @brief Propagate the occupancy of one block of eight sibling nodes to their parent.
 * @details Writes the average of the siblings' occupancy to the parent's element, reading a sibling's element only when it has
 * children, since only those were written; the others count as empty. Nothing is written when the block lies past
 * svo.get_total_nodes(), holds the root's sectors, is not at p_child_depth, or is a static block superseded by a dynamic
 * one, which still names its parent. Every sibling with children must already hold its occupancy, so the levels are
 * propagated from the deepest up, after the leaves' parents at depth svo.info.max_depth - 1 are written. Only the
 * referenced block writes a parent, so the blocks of one depth may be propagated concurrently.
 * @param p_svo_occupancy The SVO with its occupancy buffer, indexed by data index.
 * @param p_block_index Index of the block's first node; a multiple of eight.
 * @param p_child_depth Depth of the siblings to propagate, in [2, svo.info.max_depth - 1].
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 */
void propagate_svo_occupancy(SVOWriteBuffer<float> p_svo_occupancy, uint p_block_index, uint p_child_depth,
    uint p_frame_slot) {
    SVO svo = p_svo_occupancy.svo;
    SVONode parent;
    if (!try_get_svo_node_block_parent(svo, p_block_index, p_child_depth, p_frame_slot, parent)) {
        return;
    }
    float occupancy_sum = 0.0f;
    [unroll] for (uint i = 0; i < 8; ++i) {
        SVONode child = svo.get_node(p_block_index + i);
        if (svo_node_has_children(child)) {
            occupancy_sum += p_svo_occupancy.read_data_at_index(child.data_index, p_frame_slot);
        }
    }
    p_svo_occupancy.write_data_at_index(parent.data_index, occupancy_sum / 8.0f, p_frame_slot);
}

/**
 * @brief Number of sub-voxels in the brick of one SVO leaf, and the stride of a leaf's data index in a radiance key.
 */
static const uint SVOGI_SUBVOXEL_COUNT = SVO_BRICK_SIZE * SVO_BRICK_SIZE * SVO_BRICK_SIZE;

/**
 * @brief Locate the leaf sub-voxel that receives radiance injected at a world-space position.
 * @details Traces the position with svo.trace_data() and selects the sub-voxel with svo_pos_to_subvoxel_pos(). Positions
 * outside the SVO, which the trace would wrap into it, and positions whose trace ends at a node rather than an occupied
 * leaf, receive no radiance.
 * @param p_svo The SVO to inject into.
 * @param p_world_position Position in world space.
 * @param p_key Receives SVOGI_SUBVOXEL_COUNT * the leaf's data index + the sub-voxel index; 0 when nothing is located.
 * @param p_subvoxel_position Receives the position in the sub-voxel's local unit cube; 0 when nothing is located.
 * @return Whether an occupied leaf's sub-voxel was located.
 */
bool try_locate_svogi_subvoxel(SVO p_svo, float3 p_world_position, out uint p_key, out float3 p_subvoxel_position) {
    p_key = 0;
    p_subvoxel_position = float3(0.0);
    float3 svo_position = p_svo.get_svo_position(p_world_position);
    if (any(svo_position < 0.0) || any(svo_position >= 1.0)) {
        return false;
    }
    SVONodeTraceInfo trace_info;
    uint data_index = p_svo.trace_data(p_world_position, trace_info);
    if (trace_info.is_node()) {
        return false;
    }
    uint subvoxel_index;
    p_subvoxel_position = svo_pos_to_subvoxel_pos(trace_info.svo_position, subvoxel_index);
    p_key = SVOGI_SUBVOXEL_COUNT * data_index + subvoxel_index;
    return true;
}

/**
 * @brief The radiance vector a flux sample adds to the cell it is injected into.
 * @details The flux is treated as a small virtual point light at its position in the cell, so each row is that position
 * scaled by one color channel of the flux. The radiance injection passes the position in the leaf's unit cube.
 * @param p_subvoxel_position Position in the cell's local unit cube.
 * @param p_flux RGB flux of the sample.
 * @return The rows (ir, ig, ib): p_subvoxel_position scaled by p_flux.r, p_flux.g, and p_flux.b.
 */
float3x3 make_svogi_subvoxel_radiance(float3 p_subvoxel_position, float3 p_flux) {
    return float3x3(p_subvoxel_position * p_flux.r, p_subvoxel_position * p_flux.g, p_subvoxel_position * p_flux.b);
}

/**
 * @brief The smallest biased float exponent a packed radiance row stores; rows whose largest magnitude has a smaller
 * exponent, below 2^-120, pack to zero, so that every scale the packing applies is a normal float.
 */
static const uint SVOGI_PACKED_RADIANCE_MIN_EXPONENT = 7;

/**
 * @struct SVOGIPackedRadiance
 * @brief One float3x3 radiance (rows ir, ig, ib) packed into three words, one per row, 12 bytes under std430.
 * @details Each row is packed with pack_svogi_radiance_row(): three 8-bit two's-complement mantissas sharing the row's
 * 8-bit exponent, so each component keeps a precision of 1/128 of the row's largest power-of-two bound. The words are
 * separate members rather than a uint3, which std430 would pad to 16 bytes.
 */
struct SVOGIPackedRadiance {
    /**
     * @brief The packed row ir.
     */
    uint r;
    /**
     * @brief The packed row ig.
     */
    uint g;
    /**
     * @brief The packed row ib.
     */
    uint b;
};

/**
 * @brief Pack one finite radiance row into a word.
 * @details Bits 0-7, 8-15, and 16-23 hold the mantissas m of x, y, and z, and bits 24-31 the biased exponent E; the
 * component is m * 2^(E - 133). E is the smallest exponent for which every component rounds, half away from zero, into
 * [-128, 127]. Scaling by powers of two is exact, so the result depends only on the row.
 * @param p_row The row to pack; every component must be finite.
 * @return The packed row; 0 when the row's largest magnitude is below 2^-120.
 */
uint pack_svogi_radiance_row(float3 p_row) {
    float max_magnitude = max(abs(p_row.x), max(abs(p_row.y), abs(p_row.z)));
    // The magnitude is below 2^(E - 126), so the components scaled by 2^(133 - E) lie in (-128, 128).
    uint exponent = (asuint(max_magnitude) >> 23) & 0xFF;
    if (exponent < SVOGI_PACKED_RADIANCE_MIN_EXPONENT) {
        return 0;
    }
    // Rounding the largest magnitude to 128 does not fit the mantissa, so it takes the next exponent.
    if (floor(max_magnitude * asfloat((260 - exponent) << 23) + 0.5) > 127.0) {
        exponent += 1;
    }
    int3 mantissa = int3(floor(abs(p_row) * asfloat((260 - exponent) << 23) + 0.5));
    mantissa = select(p_row < 0.0, -mantissa, mantissa);
    uint3 bits = uint3(mantissa) & 0xFF;
    return bits.x | (bits.y << 8) | (bits.z << 16) | (exponent << 24);
}

/**
 * @brief Unpack one radiance row that pack_svogi_radiance_row() packed.
 * @param p_word The packed row.
 * @return The row, m * 2^(E - 133) per component.
 */
float3 unpack_svogi_radiance_row(uint p_word) {
    uint exponent = p_word >> 24;
    if (exponent < SVOGI_PACKED_RADIANCE_MIN_EXPONENT) {
        return float3(0.0);
    }
    int3 mantissa = asint(uint3(p_word << 24, p_word << 16, p_word << 8)) >> 24;
    return float3(mantissa) * asfloat((exponent - 6) << 23);
}

/**
 * @brief Pack a finite radiance, row by row, with pack_svogi_radiance_row().
 * @param p_radiance The rows (ir, ig, ib).
 * @return The packed radiance.
 */
SVOGIPackedRadiance pack_svogi_radiance(float3x3 p_radiance) {
    SVOGIPackedRadiance result;
    result.r = pack_svogi_radiance_row(p_radiance[0]);
    result.g = pack_svogi_radiance_row(p_radiance[1]);
    result.b = pack_svogi_radiance_row(p_radiance[2]);
    return result;
}

/**
 * @brief Unpack a radiance that pack_svogi_radiance() packed.
 * @param p_packed The packed radiance.
 * @return The rows (ir, ig, ib).
 */
float3x3 unpack_svogi_radiance(SVOGIPackedRadiance p_packed) {
    return float3x3(unpack_svogi_radiance_row(p_packed.r), unpack_svogi_radiance_row(p_packed.g),
        unpack_svogi_radiance_row(p_packed.b));
}

/**
 * @brief Clear the reduced radiance of one leaf.
 * @details Writes zero to the element of a leaf that svo.is_leaf_occupied() reports, as inject_svo_leaf_occupancy() writes
 * its occupancy, so that the occupied leaves no sample reaches hold no radiance once the reduction writes the others.
 * @param p_svo_radiance The SVO with its packed reduced radiance buffer, indexed by data index.
 * @param p_leaf_index Index of the leaf.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 */
void clear_svo_leaf_radiance(SVOWriteBuffer<SVOGIPackedRadiance> p_svo_radiance, uint p_leaf_index, uint p_frame_slot) {
    SVO svo = p_svo_radiance.svo;
    if (p_leaf_index < svo.get_total_leaves() && svo.is_leaf_occupied(p_leaf_index, p_frame_slot)) {
        p_svo_radiance.write_data_at_index(svo.get_leaf(p_leaf_index).data_index, pack_svogi_radiance(float3x3(0.0)),
            p_frame_slot);
    }
}

/**
 * @brief Inject the radiance of the parent of one block of eight sibling leaves.
 * @details Writes the average of the reduced radiance of the block's occupied leaves, from the parent's children_data, to
 * the parent's element; the unoccupied leaves are not read and do not count. An occupied leaf no sample reached holds zero
 * and counts. The matrices are unpacked, averaged as they are, without moving their positions into the parent's unit cube,
 * and packed once; a parent with no occupied leaf receives zero. Nothing is written for the blocks
 * inject_svo_leaf_parent_occupancy() skips, so the blocks may be injected concurrently. Every occupied leaf must already
 * hold its reduced radiance.
 * @param p_svo_radiance The SVO with its packed reduced radiance buffer, indexed by data index.
 * @param p_block_index Index of the block's first leaf; a multiple of eight.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 */
void inject_svo_leaf_parent_radiance(SVOWriteBuffer<SVOGIPackedRadiance> p_svo_radiance, uint p_block_index,
    uint p_frame_slot) {
    SVO svo = p_svo_radiance.svo;
    SVONode parent;
    if (!try_get_svo_leaf_block_parent(svo, p_block_index, parent)) {
        return;
    }
    float3x3 radiance_sum = float3x3(0.0);
    uint child_count = 0;
    [unroll] for (uint i = 0; i < 8; ++i) {
        if (parent.is_sector_occupied(i)) {
            radiance_sum += unpack_svogi_radiance(
                p_svo_radiance.read_data_at_index(svo.get_leaf(p_block_index + i).data_index, p_frame_slot));
            ++child_count;
        }
    }
    p_svo_radiance.write_data_at_index(parent.data_index,
        pack_svogi_radiance(radiance_sum / float(max(child_count, 1))), p_frame_slot);
}

/**
 * @brief Propagate the radiance of one block of eight sibling nodes to their parent.
 * @details Writes the average of the radiance of the siblings with children to the parent's element; the others are not
 * read and do not count, and a parent with no such sibling receives zero. The matrices are averaged as they are, as in
 * inject_svo_leaf_parent_radiance(). Nothing is written for the blocks propagate_svo_occupancy() skips, so the levels are
 * propagated from the deepest up, after the leaves' parents are injected, and the blocks of one depth may be propagated
 * concurrently.
 * @param p_svo_radiance The SVO with its packed reduced radiance buffer, indexed by data index.
 * @param p_block_index Index of the block's first node; a multiple of eight.
 * @param p_child_depth Depth of the siblings to propagate, in [2, svo.info.max_depth - 1].
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 */
void propagate_svo_radiance(SVOWriteBuffer<SVOGIPackedRadiance> p_svo_radiance, uint p_block_index, uint p_child_depth,
    uint p_frame_slot) {
    SVO svo = p_svo_radiance.svo;
    SVONode parent;
    if (!try_get_svo_node_block_parent(svo, p_block_index, p_child_depth, p_frame_slot, parent)) {
        return;
    }
    float3x3 radiance_sum = float3x3(0.0);
    uint child_count = 0;
    [unroll] for (uint i = 0; i < 8; ++i) {
        SVONode child = svo.get_node(p_block_index + i);
        if (svo_node_has_children(child)) {
            radiance_sum += unpack_svogi_radiance(p_svo_radiance.read_data_at_index(child.data_index, p_frame_slot));
            ++child_count;
        }
    }
    p_svo_radiance.write_data_at_index(parent.data_index,
        pack_svogi_radiance(radiance_sum / float(max(child_count, 1))), p_frame_slot);
}

struct Cone {
    float3 start_pos;
    float3 dir;
    float cone_angle_tanhalf;
    float max_distance;
};

float cone_tracing<T>(SVOReadBuffer<float> p_occupancy, StructuredBuffer<T> p_data, Cone p_cone, float p_beta = 0.5) {
    float3 svo_position = p_occupancy.svo.get_svo_position(p_cone.start_pos);
    float t = 0.0;
    T accumulated = T();
    for (uint i = 0; i < WBE_SVO_CONE_TRACE_MAX_STEPS; ++i) {
        // TODO(7): Implement the march: choose the depth whose voxel size matches the cone diameter at t
        // (2 * t * cone_angle_tanhalf), sample occupancy and radiance at that depth (interpolating between depths), and
        // composite front to back (accumulated += (1 - alpha) * occupancy * radiance; alpha += (1 - alpha) * occupancy).
        // Stop when alpha saturates, t exceeds max_distance, or the position leaves the SVO. Return the accumulated
        // value (the function currently returns nothing, and its float return type should probably be T).
    }
}

#endif
