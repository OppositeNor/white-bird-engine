/* Copyright 2025 OppositeNor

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
#ifndef WBE_FILE_UTILS_SLANG
#define WBE_FILE_UTILS_SLANG

/**
 * @brief Reports an error when the condition is false, only in shader-debug builds.
 * @details Disabled builds do not evaluate any argument or guard the following operation.
 * @param p_condition Required condition, evaluated once when shader debugging is enabled.
 * @param p_error Stable shader error code.
 * @param p_frame_slot Renderer frame slot receiving the error.
 */
#ifdef WBE_SHADER_DEBUG
#define WBE_SHADER_DEBUG_ASSERT(p_condition, p_error, p_frame_slot) \
    do { \
        if (!(p_condition)) { \
            report_shader_debug_error(p_error, p_frame_slot); \
        } \
    } while (false)
#else
#define WBE_SHADER_DEBUG_ASSERT(p_condition, p_error, p_frame_slot)
#endif

/** Stable error codes shared with the CPU shader-debug reader. */
enum class ShaderDebugError {
    DEBUG_BUFFER_FULL = 1,
    SVO_NODE_INDEX_OVERFLOW = 2,
    SVO_LEAF_INDEX_OVERFLOW = 3,
    SVO_DEFERRED_TASK_INDEX_OVERFLOW = 4,
    SVO_DEEPER_THAN_EXPECTED = 5,
    SVO_SHALLOWER_THAN_EXPECTED = 6,
    OCTREE_LEAF_LIST_OVERFLOW = 7,
    OCTREE_DEBUG_NODE_LIST_OVERFLOW = 8,
    SVO_VOXEL_DATA_INDEX_OVERFLOW = 9,
    GPU_VECTOR_OVERFLOW = 10,
    GPU_VECTOR_UNALIGNED_SIZE = 11,
};

/** Shader-visible buffer descriptor reserved by the renderer. */
static const uint WBE_SHADER_DEBUG_DESC_INDEX = 0;

#ifdef WBE_SHADER_DEBUG
/**
 * @brief Atomically append one error to the renderer-owned shader-debug buffer.
 * @param p_error Error code to append.
 * @param p_frame_slot Renderer frame slot whose independent report region receives the error.
 */
void report_shader_debug_error(ShaderDebugError p_error, uint p_frame_slot) {
    RWStructuredBuffer<uint> debug_buffer = ResourceDescriptorHeap[WBE_SHADER_DEBUG_DESC_INDEX];
    static const uint FRAME_ENTRY_CAPACITY = 512;
    static const uint FRAME_WORD_COUNT = FRAME_ENTRY_CAPACITY + 2;
    uint frame_offset = p_frame_slot * FRAME_WORD_COUNT;
    uint capacity = debug_buffer[frame_offset + 1];
    uint entry_index;
    InterlockedAdd(debug_buffer[frame_offset], 1, entry_index);

    // Reserve the last physical entry for an unambiguous overflow marker. No normal writer can race with this store.
    if (capacity > 0 && entry_index < capacity - 1) {
        debug_buffer[frame_offset + entry_index + 2] = uint(p_error);
        return;
    }
    if (capacity > 0) {
        InterlockedMin(debug_buffer[frame_offset], capacity);
        InterlockedExchange(debug_buffer[frame_offset + capacity + 1], uint(ShaderDebugError::DEBUG_BUFFER_FULL));
    }
}

#endif

/** Marks a vertex entry-point field and selects a resource attribute by role. */
[__AttributeUsage(_AttributeTargets.Var)]
struct wbe_vertex_inputAttribute {
    /** Vertex attribute role; an empty value selects the annotated field name. */
    string vertex_role = "";
};

/**
 * Marks a push-data DescriptorHandle<T> field as a descriptor in one descriptor-heap arena. The handle reflects as an aligned
 * uint2 whose x is the heap index.
 */
[__AttributeUsage(_AttributeTargets.Var)]
struct wbe_descAttribute {
    /** Descriptor category interpreted by the Vulkan pipeline compiler. */
    string desc_type;
    /** Logical render-graph resource identifier resolved by the owning task. */
    string resource_id;
    /**
     * Shader access: "read", "write", or "read_write". Omitted means "read_write" for storage buffers and storage images and
     * "read" for every other descriptor type, which can only be read.
     */
    string access = "";
};

/**
 * Marks a four-byte push-data scalar. "time" (float) and "frame_slot" (uint) are supplied by the renderer; any other
 * identifier is a custom uint, int, or float value the owning render task sets with set_push_constant().
 */
[__AttributeUsage(_AttributeTargets.Var)]
struct wbe_push_constantAttribute {
    /** Renderer value identifier or custom push-constant identifier. */
    string value;
};

/**
 * Marks a compute kernel: an ordinary function that a shader resource selects with `kernel = "<function>"`, for which the
 * ACP generates the entry point (wbe-utils-shader-compiler). Every parameter is a system value (an SV_ semantic, forwarded
 * from the entry point), a resource marked wbe::bind, or a four-byte scalar marked wbe::push. The kernel must not be
 * generic. Kernels live in <feature>_kernel.slang files, beside the <feature>_utils.slang building blocks they call. Tests
 * call a kernel through the generated test entry point, which binds plain globals.
 */
[__AttributeUsage(_AttributeTargets.Function)]
struct wbe_kernelAttribute {
    /** Workgroup size along x. */
    int x;
    /** Workgroup size along y. */
    int y = 1;
    /** Workgroup size along z. */
    int z = 1;
};

/**
 * Binds a kernel parameter of a resource type (constant, structured, or byte address buffer, texture, sampler, or
 * acceleration structure) to a descriptor-heap resource. The generated entry point declares it as a wbe::desc
 * DescriptorHandle push-data field.
 */
[__AttributeUsage(_AttributeTargets.Param)]
struct wbe_bindAttribute {
    /** Logical render-graph resource identifier resolved by the owning task. */
    string resource_id;
    /**
     * Shader access: "read", "write", or "read_write". Omitted means the parameter type's access: "read_write" for RW
     * types, which may narrow it to "read" or "write", and "read" for every other type.
     */
    string access = "";
    /** Descriptor category as in wbe::desc; omitted means the category the parameter type implies, which it must match. */
    string desc_type = "";
};

/**
 * Supplies a four-byte uint, int, or float kernel parameter as push data, like wbe::push_constant: "time" and "frame_slot"
 * are supplied by the renderer, and any other identifier is a custom value the owning render task sets.
 */
[__AttributeUsage(_AttributeTargets.Param)]
struct wbe_pushAttribute {
    /** Renderer value identifier or custom push-constant identifier. */
    string value;
};

/**
 * Embeds a kernel parameter of a struct type, or a sized array of one, in the push data as-is. The struct declares its own
 * wbe::desc handles and wbe::push_constant scalars, as hand-written push data does (e.g. LightParamDescIndices), so helpers
 * taking it work unchanged.
 */
[__AttributeUsage(_AttributeTargets.Param)]
struct wbe_push_dataAttribute {
};

/**
 * @brief View the descriptor of a handle as another resource type, for a resource accessed through more than one view.
 * @details The heap slot is shared; the descriptor types must be compatible, as for two ResourceDescriptorHeap reads of
 * one index, e.g. a structured buffer read as RWStructuredBuffer<T> and StructuredBuffer<T>.
 * @param p_handle Handle declared with wbe::desc.
 * @return A handle to the same heap slot as a U.
 */
DescriptorHandle<U> reinterpret_desc_handle<U : IOpaqueDescriptor, T : IOpaqueDescriptor>(DescriptorHandle<T> p_handle) {
    return DescriptorHandle<U>(uint2(p_handle));
}

/**
 * @brief The workgroup counts of one indirect compute dispatch, laid out as VkDispatchIndirectCommand.
 * @details Its stride in a storage buffer is 12 bytes, so the byte offset of command i is 12 * i.
 */
struct DispatchIndirectCommand {
    /** The workgroup count in X. */
    uint x;
    /** The workgroup count in Y. */
    uint y;
    /** The workgroup count in Z. */
    uint z;

    /**
     * @brief Create a dispatch command.
     * @param p_x The workgroup count in X.
     * @param p_y The workgroup count in Y.
     * @param p_z The workgroup count in Z.
     */
    __init(uint p_x, uint p_y = 1, uint p_z = 1) {
        x = p_x;
        y = p_y;
        z = p_z;
    }
};

/**
 * @brief The input data from the vertex buffer
 */
struct Vertex3DTexturedInput {
    /**
     * @brief The position of the vertex.
     */
    [wbe::vertex_input]
    float3 position;
    /**
     * @brief The normal of the vertex.
     */
    [wbe::vertex_input]
    float3 normal;
    /**
     * @brief The tanglent vector of the vertex.
     */
    [wbe::vertex_input]
    float3 tangent;
    /**
     * @brief The bitangent vector of the vertex.
     */
    [wbe::vertex_input]
    float3 bitangent;
    /**
     * @brief The uv value.
     */
    [wbe::vertex_input]
    float2 uv;
};

/**
 * @brief The information of the camera.
 */
struct CameraInfo {
    /**
     * @brief The view matrix.
     */
    float4x4 view;
    /**
     * @brief The projection matrix.
     */
    float4x4 proj;
    /**
     * @brief The world-space camera position.
     */
    float4 world_position;
};

/**
 * @brief Multiply a vector by matrix rows loaded individually from descriptor-heap memory.
 * This is a temporary work around for a bug of the NVIDIA driver when loading matrix rows.
 * @param p_row_0 First matrix row.
 * @param p_row_1 Second matrix row.
 * @param p_row_2 Third matrix row.
 * @param p_row_3 Fourth matrix row.
 * @param p_vector Vector to transform.
 * @return The matrix-vector product.
 */
float4 software_mul_float4x4_vector(
    float4 p_row_0, float4 p_row_1, float4 p_row_2, float4 p_row_3, float4 p_vector) {
    return float4(dot(p_row_0, p_vector), dot(p_row_1, p_vector), dot(p_row_2, p_vector), dot(p_row_3, p_vector));
}

// Temporary workaround for whole matrix loads ignoring MatrixStride through SPV_EXT_descriptor_heap.
#define WBE_SOFTWARE_MATRIX_ROWS(p_matrix)                                                                                 \
    float4((p_matrix)[0][0], (p_matrix)[1][0], (p_matrix)[2][0], (p_matrix)[3][0]),                                      \
        float4((p_matrix)[0][1], (p_matrix)[1][1], (p_matrix)[2][1], (p_matrix)[3][1]),                                  \
        float4((p_matrix)[0][2], (p_matrix)[1][2], (p_matrix)[2][2], (p_matrix)[3][2]),                                  \
        float4((p_matrix)[0][3], (p_matrix)[1][3], (p_matrix)[2][3], (p_matrix)[3][3])

/**
 * @brief Reconstruct a world-space position from a screen UV and its depth.
 * @details The UV maps to normalized device coordinates x and y in [-1, 1]; the depth is used as the NDC z unchanged. The
 * matrix rows are loaded individually as in software_mul_float4x4_vector().
 * @param p_uv Screen UV in [0, 1].
 * @param p_depth Depth sampled at the UV, in NDC.
 * @param p_row_0 First row of the inverse view-projection matrix.
 * @param p_row_1 Second row of the inverse view-projection matrix.
 * @param p_row_2 Third row of the inverse view-projection matrix.
 * @param p_row_3 Fourth row of the inverse view-projection matrix.
 * @return The world-space position after the perspective divide.
 */
float3 world_position_from_depth(
    float2 p_uv, float p_depth, float4 p_row_0, float4 p_row_1, float4 p_row_2, float4 p_row_3) {
    float2 ndc_xy = p_uv * 2.0 - 1.0;
    float4 ndc = float4(ndc_xy, p_depth, 1.0);
    float4 world = software_mul_float4x4_vector(p_row_0, p_row_1, p_row_2, p_row_3, ndc);
    return world.xyz / world.w;
}

/** Maximum number of bindless material entries addressable by one draw pass. */
static const uint WBE_MAX_MATERIAL_COUNT = 32;

/** Marks an integer material parameter as the descriptor index for one texture role. */
[__AttributeUsage(_AttributeTargets.Var)]
struct wbe_textureAttribute {
    /** Texture role; an empty value selects the annotated variable name. */
    string texture_role = "";
};

#ifdef WBE_REFLECTION_METADATA
/** Reflection-only view of the material texture contract. */
struct MaterialTextureContractMetadata {
    SamplerState material_sampler;
    Texture2D<float4> textures[];
};
#endif

/** Fixed descriptor indices for one material's textures. */
struct MaterialParams {
    /** Albedo texture descriptor index. */
    [wbe::texture("albedo")]
    int albedo_index;
    /** Normal texture descriptor index. */
    [wbe::texture("normal")]
    int normal_index;
    /** RMA texture descriptor index. */
    [wbe::texture("rma")]
    int rma_index;
};

/** Fixed descriptor-index table for every material addressed by an indirect draw. */
struct MaterialParamsBuffer {
    /** Material entries indexed by the indirect draw's material index. */
    MaterialParams materials[WBE_MAX_MATERIAL_COUNT];
};

/** Per-submesh metadata for one mesh draw entry. */
struct SubmeshData {
    /** Material table entry used by this submesh. */
    uint material_id;
    uint padding_0;
    uint padding_1;
    uint padding_2;
};

/** Transform payload of one mesh node, or of the whole mesh. */
struct NodeData {
    /** Engine-space column-major transform. */
    float4x4 transform;
    /** Precomputed inverse-transpose used for static normal transforms. */
    float4x4 normal_transform;
};

/** Per-drawn-instance metadata linking one submesh to one node transform. */
struct InstanceData {
    /** Index into the mesh.submeshes storage buffer. */
    uint submesh_index;
    /** Index into the mesh.nodes storage buffer. */
    uint node_index;
    uint padding_0;
    uint padding_1;
};

#ifdef WBE_REFLECTION_METADATA
/** Reflection-only view of the mesh storage-buffer contract. */
struct MeshContractMetadata {
    StructuredBuffer<SubmeshData> submeshes;
    StructuredBuffer<NodeData> nodes;
    StructuredBuffer<InstanceData> instances;
};
#endif

/**
 * @brief Mesh storage buffers matching the renderer's mesh binding contract.
 */
struct MeshDescIndices {
    [wbe::desc("storage_buffer", "mesh_submeshes", "read")]
    DescriptorHandle<StructuredBuffer<SubmeshData>> submeshes;
    /** Instance-local transforms, relative to the mesh transform. */
    [wbe::desc("storage_buffer", "mesh_nodes", "read")]
    DescriptorHandle<StructuredBuffer<NodeData>> nodes;
    [wbe::desc("storage_buffer", "mesh_instances", "read")]
    DescriptorHandle<StructuredBuffer<InstanceData>> instances;
#ifdef WBE_MESH_TRANSFORM
    /** One NodeData holding the whole mesh's transform and normal transform. Only declared by shader variants that
     * define WBE_MESH_TRANSFORM, i.e. variants drawing placed (entity) meshes. */
    [wbe::desc("storage_buffer", "mesh_transform", "read")]
    DescriptorHandle<StructuredBuffer<NodeData>> transform;
#endif
};

/**
 * @brief Load one instance's world transform. With WBE_MESH_TRANSFORM this is the mesh transform applied after the
 * instance-local transform; without it the instance-local transform is already the world transform.
 * @param p_mesh Mesh descriptor handles of the drawn mesh.
 * @param p_node_index Index into the mesh's node table, from InstanceData::node_index.
 */
NodeData load_mesh_node(MeshDescIndices p_mesh, uint p_node_index) {
    NodeData local_node = p_mesh.nodes[p_node_index];
#ifdef WBE_MESH_TRANSFORM
    NodeData mesh_node = p_mesh.transform[0];
    NodeData result;
    result.transform = mul(mesh_node.transform, local_node.transform);
    result.normal_transform = mul(mesh_node.normal_transform, local_node.normal_transform);
    return result;
#else
    return local_node;
#endif
}

/**
 * @brief Mathematical constant pi.
 */
static const float WBE_PI = 3.14159265359;

/**
 * @brief Decode a two-channel tangent-space normal map sample and reconstruct its positive Z component.
 * @param p_encoded_normal Encoded tangent-space X and Y components in [0, 1].
 * @return The decoded tangent-space normal on the positive-Z hemisphere.
 */
float3 decode_normal_map(float2 p_encoded_normal) {
    float2 normal_xy = p_encoded_normal * 2.0 - 1.0;
    float normal_z = sqrt(saturate(1.0 - dot(normal_xy, normal_xy)));
    return float3(normal_xy, normal_z);
}

float3 transform_static_normal(float4x4 p_normal_transform, float3 p_normal) {
    return normalize(mul((float3x3)p_normal_transform, p_normal));
}

/**
 * @brief Compute the Chebyshev upper bound for a value from its first two moments.
 * @param p_moments The distribution mean and second moment.
 * @param p_value The value whose probability bound is requested.
 * @param p_minimum_variance The lower variance bound used for numerical stability.
 * @return The probability upper bound clamped to [0, 1].
 */
float chebyshev_upper_bound(float2 p_moments, float p_value, float p_minimum_variance) {
    // var(x) = E[x^2] - E[x]^2.
    float variance = max(p_moments.y - p_moments.x * p_moments.x, p_minimum_variance);
    float value_delta = p_value - p_moments.x;
    // p_max(t) = var(x) / (var(x) + (t - E[x])^2).
    return saturate(variance / (variance + value_delta * value_delta));
}

// -----------------------------------------------------------------------------
// Octahedron normal encoding.
//
// Encodes a unit vector in R^3 into a 2D square in [-1, 1]. Suitable for
// storing into an R16G16_SNORM (or higher precision) render target as a
// compact normal representation for G-buffers and similar use cases.
// -----------------------------------------------------------------------------

/**
 * @brief Helper used by ::octahedron_encode to fold the lower hemisphere onto the unit square.
 * @param p_v The xy components of a normalized direction projected onto the octahedron.
 * @return The folded xy coordinates clamped to the [-1, 1] square.
 */
float2 octahedron_wrap(float2 p_v) {
    return (1.0 - abs(p_v.yx)) * (float2(p_v.x >= 0.0 ? 1.0 : -1.0, p_v.y >= 0.0 ? 1.0 : -1.0));
}

/**
 * @brief Encode a unit-length direction vector into a 2-component value in [-1, 1] using octahedron mapping.
 * @param p_n The unit-length direction to encode.
 * @return The encoded 2D coordinate, suitable for storage in an R16G16_SNORM (or higher precision) target.
 */
float2 octahedron_encode(float3 p_n) {
    float3 n = p_n / max(abs(p_n.x) + abs(p_n.y) + abs(p_n.z), 0.00001);
    float2 r = n.z >= 0.0 ? n.xy : octahedron_wrap(n.xy);
    return clamp(r, -1.0, 1.0);
}

/**
 * @brief Decode an octahedron-mapped 2D coordinate back into a unit-length direction vector.
 * @param p_f The encoded 2D coordinate, as produced by ::octahedron_encode.
 * @return The decoded unit-length direction.
 */
float3 octahedron_decode(float2 p_f) {
    float3 n = float3(p_f.x, p_f.y, 1.0 - abs(p_f.x) - abs(p_f.y));
    float t = saturate(-n.z);
    n.x += n.x >= 0.0 ? -t : t;
    n.y += n.y >= 0.0 ? -t : t;
    return normalize(n);
}

// -----------------------------------------------------------------------------
// Color space helpers.
// -----------------------------------------------------------------------------

/**
 * @brief Convert a linear-space color to sRGB using the approximate gamma 2.2 curve.
 * @param p_color The linear-space color (non-negative components).
 * @return The sRGB-encoded color.
 */
float3 linear_to_srgb(float3 p_color) {
    return pow(max(p_color, float3(0.0)), float3(1.0 / 2.2));
}

/**
 * @brief Convert an sRGB-encoded color to linear space using the approximate gamma 2.2 curve.
 * @param p_color The sRGB-encoded color (non-negative components).
 * @return The linear-space color.
 */
float3 srgb_to_linear(float3 p_color) {
    return pow(max(p_color, float3(0.0)), float3(2.2));
}

/**
 * @brief Packs a non-negative float3 into unsigned 11/11/10-bit floats.
 * @param p_rgb The value to pack; negative components clamp to zero.
 * @return The packed value, with x in the lowest 11 bits and z in the highest 10 bits.
 */
uint pack_r11g11b10(float3 p_rgb) {
    p_rgb = max(p_rgb, 0.0);
    // Prevent becomming infinity after rounding.
    p_rgb = min(p_rgb, asfloat(0x477C0000));

    uint r = ((f32tof16(p_rgb.x) + 8)  >> 4)  & 0x000007FF;
    uint g = ((f32tof16(p_rgb.y) + 8)  << 7)  & 0x003FF800;
    uint b = ((f32tof16(p_rgb.z) + 16) << 17) & 0xFFC00000;

    return r | g | b;
}

/**
 * @brief Unpacks a value produced by pack_r11g11b10().
 * @param p_value The packed value.
 * @return The unpacked float3.
 */
float3 unpack_r11g11b10(uint p_value) {
    float r = f16tof32((p_value << 4)  & 0x7FF0);
    float g = f16tof32((p_value >> 7)  & 0x7FF0);
    float b = f16tof32((p_value >> 17) & 0x7FE0);

    return float3(r, g, b);
}

/**
 * @brief The smallest biased float exponent pack_float3_rgbe() stores; values whose largest magnitude has a smaller exponent,
 * below 2^-120, pack to zero, so that every scale the packing applies is a normal float.
 */
static const uint WBE_FLOAT3_RGBE_MIN_EXPONENT = 7;

/**
 * @brief Pack a finite signed float3 into a word of three 8-bit mantissas sharing one exponent.
 * @details Bits 0-7, 8-15, and 16-23 hold the two's-complement mantissas m of x, y, and z, and bits 24-31 the biased
 * exponent E; the component is m * 2^(E - 133). E is the smallest exponent for which every component rounds, half away
 * from zero, into [-128, 127], so each component keeps a precision of 1/128 of the value's largest power-of-two bound.
 * Scaling by powers of two is exact, so the result depends only on the value.
 * @param p_value The value to pack; every component must be finite.
 * @return The packed value; 0 when the value's largest magnitude is below 2^-120.
 */
uint pack_float3_rgbe(float3 p_value) {
    float max_magnitude = max(abs(p_value.x), max(abs(p_value.y), abs(p_value.z)));
    // The magnitude is below 2^(E - 126), so the components scaled by 2^(133 - E) lie in (-128, 128).
    uint exponent = (asuint(max_magnitude) >> 23) & 0xFF;
    if (exponent < WBE_FLOAT3_RGBE_MIN_EXPONENT) {
        return 0;
    }
    // Rounding the largest magnitude to 128 does not fit the mantissa, so it takes the next exponent.
    if (floor(max_magnitude * asfloat((260 - exponent) << 23) + 0.5) > 127.0) {
        exponent += 1;
    }
    int3 mantissa = int3(floor(abs(p_value) * asfloat((260 - exponent) << 23) + 0.5));
    mantissa = select(p_value < 0.0, -mantissa, mantissa);
    uint3 bits = uint3(mantissa) & 0xFF;
    return bits.x | (bits.y << 8) | (bits.z << 16) | (exponent << 24);
}

/**
 * @brief Unpack a value that pack_float3_rgbe() packed.
 * @param p_packed The packed value.
 * @return The value, m * 2^(E - 133) per component.
 */
float3 unpack_float3_rgbe(uint p_packed) {
    uint exponent = p_packed >> 24;
    if (exponent < WBE_FLOAT3_RGBE_MIN_EXPONENT) {
        return float3(0.0);
    }
    int3 mantissa = asint(uint3(p_packed << 24, p_packed << 16, p_packed << 8)) >> 24;
    return float3(mantissa) * asfloat((exponent - 6) << 23);
}

uint2 z_order_swizzle_8x8(uint2 p_group_id, uint2 p_group_thread_id) {
    uint linear_index = p_group_thread_id.y * 8 + p_group_thread_id.x;
    uint swizzled_x = ((linear_index >> 0) & 0x1) | ((linear_index >> 1) & 0x2) | ((linear_index >> 2) & 0x4);
    uint swizzled_y = ((linear_index >> 1) & 0x1) | ((linear_index >> 2) & 0x2) | ((linear_index >> 3) & 0x4);
    return p_group_id * 8 + uint2(swizzled_x, swizzled_y);
}

/**
 * @brief Map a thread of a 16x16 workgroup to its pixel, visiting the workgroup's 16x16 tile in Z order.
 * @details The thread's row-major index within the workgroup is read as a Morton code: its even bits are the x offset
 * within the tile and its odd bits the y offset.
 * @param p_group_id Workgroup id; each workgroup covers one 16x16 tile.
 * @param p_group_thread_id Thread id within the workgroup, each component in [0, 16).
 * @return The pixel the thread processes.
 */
uint2 z_order_swizzle_16x16(uint2 p_group_id, uint2 p_group_thread_id) {
    uint linear_index = p_group_thread_id.y * 16 + p_group_thread_id.x;
    uint swizzled_x = ((linear_index >> 0) & 0x1) | ((linear_index >> 1) & 0x2) | ((linear_index >> 2) & 0x4)
        | ((linear_index >> 3) & 0x8);
    uint swizzled_y = ((linear_index >> 1) & 0x1) | ((linear_index >> 2) & 0x2) | ((linear_index >> 3) & 0x4)
        | ((linear_index >> 4) & 0x8);
    return p_group_id * 16 + uint2(swizzled_x, swizzled_y);
}

/**
 * @brief Spreads the low 10 bits of a value so that two zero bits separate each pair of consecutive bits.
 * @param p_value The value to spread. Bits above bit 9 are discarded.
 * @return The spread value, with input bit i at output bit 3 * i.
 */
uint morton_spread_bits_3d(uint p_value) {
    uint result = p_value & 0x000003FF;
    result = (result | (result << 16)) & 0x030000FF;
    result = (result | (result << 8)) & 0x0300F00F;
    result = (result | (result << 4)) & 0x030C30C3;
    result = (result | (result << 2)) & 0x09249249;
    return result;
}

/**
 * @brief Swizzles a 3D coordinate into a 30-bit Morton (Z-order) code.
 * @param p_coordinate The coordinate to encode. Each component must be less than 1024; higher bits are discarded.
 * @return The Morton code, interleaved as ...z1 y1 x1 z0 y0 x0 with x in the least significant bit.
 */
uint morton_encode_3d(uint3 p_coordinate) {
    return morton_spread_bits_3d(p_coordinate.x)
        | (morton_spread_bits_3d(p_coordinate.y) << 1)
        | (morton_spread_bits_3d(p_coordinate.z) << 2);
}

/**
 * @brief Linear indexing of 2D grid coordinates, with x varying fastest and y slowest.
 */
extension uint2 {
    /**
     * @brief Flattens the coordinate into a linear index.
     * @param p_width The grid's extent along x; x must be less than it.
     * @return x + p_width * y.
     */
    uint flatten(uint p_width) {
        return this.x + p_width * this.y;
    }

    /**
     * @brief Recovers the coordinate of a linear index, inverting flatten().
     * @param p_index The linear index.
     * @param p_width The grid's extent along x; must be nonzero.
     * @return The coordinate whose flattened index is p_index.
     */
    static uint2 unflatten(uint p_index, uint p_width) {
        return uint2(p_index % p_width, p_index / p_width);
    }
}

/**
 * @brief Linear indexing of 3D grid coordinates, with x varying fastest and z slowest.
 */
extension uint3 {
    /**
     * @brief Flattens the coordinate into a linear index.
     * @param p_width The grid's extent along x; x must be less than it.
     * @param p_height The grid's extent along y; y must be less than it.
     * @return x + p_width * (y + p_height * z).
     */
    uint flatten(uint p_width, uint p_height) {
        return this.x + p_width * (this.y + p_height * this.z);
    }

    /**
     * @brief Recovers the coordinate of a linear index, inverting flatten().
     * @param p_index The linear index.
     * @param p_width The grid's extent along x; must be nonzero.
     * @param p_height The grid's extent along y; must be nonzero.
     * @return The coordinate whose flattened index is p_index.
     */
    static uint3 unflatten(uint p_index, uint p_width, uint p_height) {
        return uint3(p_index % p_width, (p_index / p_width) % p_height, p_index / (p_width * p_height));
    }
}

/**
 * @brief Recovers the 3D coordinate of a linear index like uint3::unflatten(), checking it against the grid's depth.
 * @details In shader-debug builds, an index past the grid's cell count reports p_overflow_error; the result is not clamped
 * otherwise.
 * @param p_index The linear index.
 * @param p_extent The grid's extent along each axis; x and y must be nonzero.
 * @param p_overflow_error Error reported when p_index lies past the grid.
 * @param p_frame_slot Renderer frame slot receiving the error.
 * @return The coordinate whose flattened index is p_index.
 */
uint3 unflatten_index_checked(uint p_index, uint3 p_extent, ShaderDebugError p_overflow_error, uint p_frame_slot) {
    uint3 coordinate = uint3::unflatten(p_index, p_extent.x, p_extent.y);
    WBE_SHADER_DEBUG_ASSERT(coordinate.z < p_extent.z, p_overflow_error, p_frame_slot);
    return coordinate;
}

uint morton_delta(uint p_code1, uint p_code2) {
    return firstbithigh(p_code1 ^ p_code2);
}

float random(float2 p_seed) {
    return frac(sin(dot(p_seed, float2(12.9898, 78.233))) * 43758.5453123);
}

#endif
