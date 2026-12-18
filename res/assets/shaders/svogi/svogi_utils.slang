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
 * @struct SVOGIPackedRadiance
 * @brief One float3x3 radiance (rows ir, ig, ib) packed into three words, one per row, 12 bytes under std430.
 * @details Each row is packed with pack_float3_rgbe(): three 8-bit two's-complement mantissas sharing the row's 8-bit
 * exponent, so each component keeps a precision of 1/128 of the row's largest power-of-two bound. The words are separate
 * members rather than a uint3, which std430 would pad to 16 bytes.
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
 * @brief Pack a finite radiance, row by row, with pack_float3_rgbe().
 * @param p_radiance The rows (ir, ig, ib).
 * @return The packed radiance.
 */
SVOGIPackedRadiance pack_svogi_radiance(float3x3 p_radiance) {
    SVOGIPackedRadiance result;
    result.r = pack_float3_rgbe(p_radiance[0]);
    result.g = pack_float3_rgbe(p_radiance[1]);
    result.b = pack_float3_rgbe(p_radiance[2]);
    return result;
}

/**
 * @brief Unpack a radiance that pack_svogi_radiance() packed.
 * @param p_packed The packed radiance.
 * @return The rows (ir, ig, ib).
 */
float3x3 unpack_svogi_radiance(SVOGIPackedRadiance p_packed) {
    return float3x3(unpack_float3_rgbe(p_packed.r), unpack_float3_rgbe(p_packed.g),
        unpack_float3_rgbe(p_packed.b));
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

/**
 * @brief Opacity at which cone_tracing() stops, since what lies behind contributes at most the remaining 1 - opacity.
 */
static const float SVOGI_CONE_TRACE_OPAQUE = 0.99f;

/**
 * @struct Cone
 * @brief A cone that cone_tracing() marches through an SVO.
 */
struct Cone {
    /**
     * @brief World-space apex of the cone. Offset it from the surface it starts on, as the march begins one leaf away.
     */
    float3 start_pos;
    /**
     * @brief Normalized world-space direction of the cone's axis.
     */
    float3 dir;
    /**
     * @brief Tangent of half the cone's aperture; the diameter at distance t is 2 * t * cone_angle_tanhalf.
     */
    float cone_angle_tanhalf;
    /**
     * @brief World-space distance from start_pos past which the march stops.
     */
    float max_distance;
};

/**
 * @struct SVOGIConeTraceResult
 * @brief What cone_tracing() accumulates along a cone.
 */
struct SVOGIConeTraceResult {
    /**
     * @brief The radiance (rows ir, ig, ib) composited front to back, weighted by the opacity in front of each sample.
     */
    float3x3 radiance;
    /**
     * @brief The accumulated opacity along the cone, in [0, 1].
     */
    float opacity;
};

/**
 * @brief Sample the occupancy and radiance of the node or leaf at a depth containing a position.
 * @details A position whose trace ends above p_depth, at an empty node or an unoccupied leaf, and a node at p_depth
 * without children, whose elements the SVOGI injection and propagation do not write, are empty: their occupancy and
 * radiance are zero.
 * @param p_occupancy The SVO with its occupancy buffer, indexed by data index.
 * @param p_radiance The packed radiance buffer of the same SVO, indexed by data index.
 * @param p_world_position Position in world space, inside the SVO.
 * @param p_depth Depth to sample, in [1, svo.info.max_depth].
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 * @param p_sample_radiance Receives the radiance (rows ir, ig, ib); zero when empty.
 * @return The occupancy; zero when empty.
 */
float sample_svogi_cone_trace_depth(SVOReadBuffer<float> p_occupancy, StructuredBuffer<SVOGIPackedRadiance> p_radiance,
    float3 p_world_position, uint p_depth, uint p_frame_slot, out float3x3 p_sample_radiance) {
    p_sample_radiance = float3x3(0.0);
    SVO svo = p_occupancy.svo;
    SVONodeTraceInfo trace_info;
    uint data_index = svo.trace_data(p_world_position, p_depth, trace_info);
    if (trace_info.curr_depth != p_depth ||
        (trace_info.is_node() && !svo_node_has_children(svo.get_node(trace_info.node_index)))) {
        return 0.0f;
    }
    WBE_SHADER_DEBUG_ASSERT(data_index < p_occupancy.atlas_element_count,
        ShaderDebugError::SVO_VOXEL_DATA_INDEX_OVERFLOW, p_frame_slot);
    p_sample_radiance = unpack_svogi_radiance(p_radiance[data_index]);
    return p_occupancy.atlas[data_index];
}

/**
 * @brief March a cone through the SVO, compositing the occupancy and radiance it passes front to back.
 * @details The march starts one leaf width from the apex and stops when the opacity reaches SVOGI_CONE_TRACE_OPAQUE, the
 * distance exceeds max_distance, the position leaves the SVO, or after WBE_SVO_CONE_TRACE_MAX_STEPS samples. Each sample
 * reads the depth whose voxel width matches the cone's diameter, no finer than a leaf and no coarser than a root sector,
 * interpolating between the two depths around a fractional one: the occupancy linearly, and the radiance weighted by
 * each depth's share of that occupancy, so an empty depth lowers the opacity without darkening the radiance. The next
 * sample lies p_step_ratio diameters (at least p_step_ratio leaf widths) further, and each sample's occupancy is corrected
 * for that step relative to the sampled voxel width, so that a cone crossing a voxel accumulates the voxel's occupancy
 * whatever the step. The radiance is
 * composited as it is stored, without moving its positions between nodes. The occupancy and radiance buffers must hold the
 * injected and propagated values of every node and leaf with data, and must not change during the calling pass.
 * @param p_occupancy The SVO with its occupancy buffer, indexed by data index.
 * @param p_radiance The packed reduced and propagated radiance buffer of the same SVO, indexed by data index.
 * @param p_cone The cone.
 * @param p_frame_slot Renderer frame slot receiving shader-debug errors.
 * @param p_step_ratio Step length as a fraction of the cone's diameter, in (0, 1].
 * @return The composited radiance and the accumulated opacity.
 */
SVOGIConeTraceResult cone_tracing(SVOReadBuffer<float> p_occupancy, StructuredBuffer<SVOGIPackedRadiance> p_radiance,
    Cone p_cone, uint p_frame_slot, float p_step_ratio = 0.5f) {
    SVOInfo info = p_occupancy.svo.info;
    float leaf_width = info.width / float(1u << info.max_depth);
    SVOGIConeTraceResult result;
    result.radiance = float3x3(0.0);
    result.opacity = 0.0f;
    float t = leaf_width;
    for (uint i = 0; i < WBE_SVO_CONE_TRACE_MAX_STEPS && t <= p_cone.max_distance; ++i) {
        float3 world_position = p_cone.start_pos + p_cone.dir * t;
        float3 svo_position = p_occupancy.svo.get_svo_position(world_position);
        if (any(svo_position < 0.0) || any(svo_position >= 1.0)) {
            break;
        }
        float diameter = max(2.0f * t * p_cone.cone_angle_tanhalf, leaf_width);
        // The depth whose voxel width is the diameter, measured from the leaves so a leaf-wide cone selects them exactly.
        float depth = max(float(info.max_depth) - log2(diameter / leaf_width), 1.0f);
        uint coarse_depth = uint(depth);
        float fine_weight = depth - float(coarse_depth);
        float3x3 sample_radiance;
        float occupancy = sample_svogi_cone_trace_depth(
            p_occupancy, p_radiance, world_position, coarse_depth, p_frame_slot, sample_radiance);
        if (fine_weight > 0.0f) {
            float3x3 fine_radiance;
            float fine_occupancy = sample_svogi_cone_trace_depth(
                p_occupancy, p_radiance, world_position, coarse_depth + 1, p_frame_slot, fine_radiance);
            // The radiance is that of the occupied matter, so it is interpolated weighted by occupancy: an empty depth
            // lowers the opacity without darkening the other's radiance.
            float coarse_weight = occupancy * (1.0f - fine_weight);
            float weighted_fine = fine_occupancy * fine_weight;
            occupancy = coarse_weight + weighted_fine;
            sample_radiance = occupancy > 0.0f
                ? (sample_radiance * coarse_weight + fine_radiance * weighted_fine) / occupancy
                : float3x3(0.0);
        }
        float step = p_step_ratio * diameter;
        float voxel_width = info.width / exp2(depth);
        float alpha = 1.0f - pow(saturate(1.0f - occupancy), step / voxel_width);
        result.radiance += sample_radiance * ((1.0f - result.opacity) * alpha);
        result.opacity += (1.0f - result.opacity) * alpha;
        if (result.opacity >= SVOGI_CONE_TRACE_OPAQUE) {
            break;
        }
        t += step;
    }
    return result;
}

#endif
