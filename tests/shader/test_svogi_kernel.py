# Copyright 2026 OppositeNor
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
from typing import Callable

import numpy as np
import pytest
import slangpy as spy

from test_large_prefix_scan import run_large_prefix_scan, segmented_counted_float3x3_element
from test_svo_common import (LEAF_DTYPE, STATE_BIT_OFFSET, STATE_LEAF, StaticSVO, Voxel, build_static_svo,
    make_buffer, random_voxels, read_buffer, voxel_prefix)
from test_svogi_utils import (UNWRITTEN, add_unallocated_leaf_block, injection_leaves, make_static_tree_info,
    occupancy_count, pack_radiance, read_occupancy_buffer, supersede_leaf_block, unpack_radiance)


RANDOM_SEED = 20261124

KernelFunctionLoader = Callable[[str, str, dict[str, str | int]], spy.ComputeKernel]
KernelLoader = Callable[[str, dict[str, str | int]], spy.ComputeKernel]

KERNEL_SOURCE = "svogi/svogi_kernel.slang"
# The workgroup size of inject_svo_occupancy().
INJECTION_WORKGROUP_SIZE = 256


@pytest.fixture
def rng() -> np.random.Generator:
    return np.random.default_rng(RANDOM_SEED)


def svo_info(tree_info: np.ndarray) -> dict[str, object]:
    """The SVOInfo constant buffer of a tree info record."""
    record = tree_info[0]
    return {name: (record[name].tolist() if name == "origin" else record[name].item()) for name in tree_info.dtype.names}


def run_occupancy_injection(device: spy.Device, load_kernel_function: KernelFunctionLoader, nodes: np.ndarray,
        leaves: np.ndarray, tree_info: np.ndarray, element_count: int, workgroup_count: int) -> np.ndarray:
    occupancy = make_buffer(device, np.full(element_count, UNWRITTEN, dtype=np.float32))
    load_kernel_function(KERNEL_SOURCE, "inject_svo_occupancy", {}).dispatch(
        thread_count=[workgroup_count * INJECTION_WORKGROUP_SIZE, 1, 1], vars={
        "svo_info": svo_info(tree_info), "tree_nodes": make_buffer(device, nodes),
        "tree_leaves": make_buffer(device, leaves), "atlas": occupancy, "frame_slot": 0})
    return read_occupancy_buffer(occupancy, element_count)


def expected_injection(tree: StaticSVO, nodes: np.ndarray, leaves: np.ndarray, element_count: int) -> np.ndarray:
    """Every occupied static leaf holds 1, and every leaf parent the fraction of its occupied sectors."""
    expected = np.full(element_count, UNWRITTEN, dtype=np.float32)
    for leaf_index in tree.leaf_of_voxel.values():
        expected[leaves[leaf_index]["data_index"]] = 1.0
    for node_index, (children_data, _, _) in enumerate(tree.nodes):
        if children_data >> STATE_BIT_OFFSET == STATE_LEAF:
            expected[nodes[node_index]["data_index"]] = occupancy_count(children_data) / 8.0
    return expected


@pytest.mark.parametrize("max_depth", [2, 4])
def test_inject_svo_occupancy_injects_leaves_and_their_parents(device: spy.Device,
        load_kernel_function: KernelFunctionLoader, rng: np.random.Generator, max_depth: int) -> None:
    voxels = random_voxels(rng, 400, max_depth)
    tree = build_static_svo(voxels, max_depth)
    nodes = tree.node_array()
    leaves = injection_leaves(tree, np.zeros(0, dtype=LEAF_DTYPE), len(nodes))
    # A block past the allocated leaves, which only the SVO's totals keep from being injected.
    nodes, leaves = add_unallocated_leaf_block(nodes, leaves)
    element_count = len(nodes) + len(leaves) + 1
    # One workgroup more than the leaves need: its invocations lie past every leaf and block.
    workgroup_count = -(-len(leaves) // INJECTION_WORKGROUP_SIZE) + 1
    result = run_occupancy_injection(device, load_kernel_function, nodes, leaves, make_static_tree_info(tree),
        element_count, workgroup_count)
    np.testing.assert_array_equal(result, expected_injection(tree, nodes, leaves, element_count))


def test_inject_svo_occupancy_injects_dynamic_blocks_in_place_of_superseded_ones(device: spy.Device,
        load_kernel_function: KernelFunctionLoader, rng: np.random.Generator) -> None:
    max_depth = 3
    voxels = random_voxels(rng, 100, max_depth)
    tree = build_static_svo(voxels, max_depth)
    dynamic_leaves, parent, static_block = supersede_leaf_block(tree, voxels[0])
    nodes = tree.node_array(len(tree.nodes) + 8)
    leaves = injection_leaves(tree, dynamic_leaves, len(nodes))
    tree_info = make_static_tree_info(tree)
    tree_info["dynamic_node_count"] = 8
    tree_info["dynamic_leaves_count"] = 8
    element_count = len(nodes) + len(leaves)
    result = run_occupancy_injection(device, load_kernel_function, nodes, leaves, tree_info, element_count,
        -(-len(leaves) // INJECTION_WORKGROUP_SIZE))
    expected = expected_injection(tree, nodes, leaves, element_count)
    # The superseded static block writes nothing; its parent now owns the dynamic block, whose only occupied leaf is the
    # moved voxel's.
    for offset in range(8):
        expected[leaves[static_block + offset]["data_index"]] = UNWRITTEN
    expected[leaves[len(tree.leaves) + tree.leaf_of_voxel[voxels[0]] % 8]["data_index"]] = 1.0
    expected[nodes[parent]["data_index"]] = 1.0 / 8.0
    np.testing.assert_array_equal(result, expected)


# The workgroup extent of inject_svogi_radiance(), one invocation per shadow-map UV.
RADIANCE_WORKGROUP_SIZE = 16
# The SVO the radiance tests inject into: a unit tree scaled to [0, SVO_WIDTH) cubed at the origin.
RADIANCE_SVO_WIDTH = 8.0
RADIANCE_MAX_DEPTH = 2
# Sub-voxels per leaf, the stride of a leaf's data index in a radiance key.
SUBVOXEL_COUNT = 27
# Words of one GPU vector element: a (key, entry) pair, and a SegmentedWrapper<float3x3> (9 floats and a break).
INDEX_WORDS = 2
STAGED_WORDS = 10
# The words of one SegmentedWrapper<Counted<float3x3>> element of the radiance scan buffer: the matrix, the count, and
# the break.
SCAN_WORDS = 11
SCAN_COUNT_WORD = 9
GPU_VECTOR_HEADER_WORDS = 4
SENTINEL = 0xFFFFFFFF
# The flux of the light inside the SVO; powers of two, so the radiance rows are exact multiples of one another.
INSIDE_FLUX = (0.25, 0.5, 1.0)
LIGHT_POSITION = (4.0, 4.0, 4.0)


def make_gpu_vector(device: spy.Device, word_count: int, size: int, capacity: int) -> spy.Buffer:
    """A GPU vector of capacity elements of word_count words, holding size elements, every element word SENTINEL."""
    data = np.full(GPU_VECTOR_HEADER_WORDS + capacity * word_count, SENTINEL, dtype=np.uint32)
    data[:GPU_VECTOR_HEADER_WORDS] = 0
    data[0] = size * word_count * 4
    usage = spy.BufferUsage.shader_resource | spy.BufferUsage.unordered_access
    return device.create_buffer(element_count=len(data), struct_size=4, usage=usage, data=data)


def read_gpu_vector(buffer: spy.Buffer, word_count: int) -> tuple[int, np.ndarray]:
    """The element count of a GPU vector and all of its capacity's elements, as (capacity, word_count) words."""
    words = buffer.to_numpy().view(np.uint32)
    return int(words[0]) // (word_count * 4), words[GPU_VECTOR_HEADER_WORDS:].reshape(-1, word_count)


def constant_texture(device: spy.Device, format: spy.Format, value: list[float], size: int = 32) -> spy.Texture:
    data = np.tile(np.array(value, dtype=np.float32), (size, size, 1))
    return device.create_texture(format=format, width=size, height=size, usage=spy.TextureUsage.shader_resource,
        data=data)


def make_light_infos(device: spy.Device, kernel: spy.ComputeKernel, ranges: list[float]) -> spy.Buffer:
    """
    The spot light table: one light per range at LIGHT_POSITION, with identity matrices, so the texel at UV (u, v) sees
    along the direction from the light to (2u - 1, 2v - 1, 1), at the range times the shadow depth.
    """
    layout = next(parameter for parameter in kernel.program.layout.parameters if parameter.name == "light_infos")
    element_layout = layout.type_layout.element_type_layout
    usage = spy.BufferUsage.shader_resource | spy.BufferUsage.unordered_access
    buffer = device.create_buffer(size=element_layout.stride, usage=usage)
    cursor = spy.BufferCursor(element_layout, buffer)
    for index, light_range in enumerate(ranges):
        light = cursor[0]["spot_light_info"][index]
        light["view"] = spy.float4x4.identity()
        light["proj"] = spy.float4x4.identity()
        light["inv_view_proj"] = spy.float4x4.identity()
        light["position"] = spy.float3(*LIGHT_POSITION)
        light["direction"] = spy.float3(0.0, 0.0, 1.0)
        light["color"] = spy.float3(1.0, 1.0, 1.0)
        light["range"] = light_range
    cursor[0]["spot_light_count"] = len(ranges)
    cursor.apply()
    return buffer


def run_radiance_injection(device: spy.Device, load_kernel_function: KernelFunctionLoader, voxels: list[Voxel],
        ranges: list[float], workgroup_count: int, index_size: int, staged_size: int,
        capacity: int) -> tuple[StaticSVO, tuple[int, np.ndarray], tuple[int, np.ndarray]]:
    """
    Inject the radiance of one light per range into a static SVO of voxels with a workgroup_count by workgroup_count
    dispatch. Every light's shadow depth is 1; the first light's flux is INSIDE_FLUX and the others' white.
    """
    tree = build_static_svo(voxels, RADIANCE_MAX_DEPTH)
    tree_info = make_static_tree_info(tree)
    info = svo_info(tree_info)
    info["origin"] = [0.0, 0.0, 0.0]
    info["width"] = RADIANCE_SVO_WIDTH
    kernel = load_kernel_function(KERNEL_SOURCE, "inject_svogi_radiance", {})
    moments = constant_texture(device, spy.Format.rg32_float, [1.0, 1.0])
    fluxes = [constant_texture(device, spy.Format.rgba32_float, [*INSIDE_FLUX, 1.0]),
        constant_texture(device, spy.Format.rgba32_float, [1.0, 1.0, 1.0, 1.0])]
    normals = constant_texture(device, spy.Format.rg32_float, [0.0, 0.0])
    sampler = device.create_sampler()
    lights = [{"shadowmap": moments.descriptor_handle_ro, "rsm_flux": fluxes[min(index, 1)].descriptor_handle_ro,
        "rsm_octa_normal": normals.descriptor_handle_ro, "shadowmap_sampler": sampler.descriptor_handle}
        for index in range(4)]
    index_buffer = make_gpu_vector(device, INDEX_WORDS, index_size, capacity)
    staged_buffer = make_gpu_vector(device, STAGED_WORDS, staged_size, capacity)
    thread_count = workgroup_count * RADIANCE_WORKGROUP_SIZE
    kernel.dispatch(thread_count=[thread_count, thread_count, 1], vars={"svo_info": info,
        "tree_nodes": make_buffer(device, tree.node_array()), "tree_leaves": make_buffer(device, tree.leaf_array()),
        "index_buffer": index_buffer, "staged_buffer": staged_buffer,
        "light_infos": make_light_infos(device, kernel, ranges), "frame_slot": 0, "lights": lights})
    return tree, read_gpu_vector(index_buffer, INDEX_WORDS), read_gpu_vector(staged_buffer, STAGED_WORDS)


def all_voxels() -> list[Voxel]:
    side = 1 << RADIANCE_MAX_DEPTH
    return [(x, y, z) for x in range(side) for y in range(side) for z in range(side)]


@pytest.mark.parametrize("workgroup_count", [1, 2])
def test_inject_svogi_radiance_appends_each_located_sample(device: spy.Device,
        load_kernel_function: KernelFunctionLoader, workgroup_count: int) -> None:
    # Every texel of the first light sees a point at distance 1 from the light, inside the fully occupied SVO; the second
    # light's points, at distance 100, lie outside it and are skipped.
    index_size = 3
    sample_count = (workgroup_count * RADIANCE_WORKGROUP_SIZE) ** 2
    tree, (index_count, indices), (staged_count, staged) = run_radiance_injection(device, load_kernel_function,
        all_voxels(), [1.0, 100.0], workgroup_count, index_size, 0, index_size + sample_count + 8)
    assert index_count == index_size + sample_count
    # The staged buffer grows to the index buffer's size, so its entries pair with the indices.
    assert staged_count == index_count
    np.testing.assert_array_equal(indices[:index_size], SENTINEL)
    np.testing.assert_array_equal(staged[:index_size], SENTINEL)
    np.testing.assert_array_equal(indices[index_count:], SENTINEL)
    entries = indices[index_size:index_count]
    radiance = staged[index_size:index_count]
    # Each sample is paired with the index of its staged radiance, which is its own position in the vectors; every
    # invocation located one sample.
    np.testing.assert_array_equal(entries[:, 1], np.arange(index_size, index_count))
    # Staged entries start unsegmented.
    np.testing.assert_array_equal(radiance[:, 9], 0)
    rows = np.ascontiguousarray(radiance[:, :9]).view(np.float32).reshape(-1, 3, 3)
    # Row c is the position in the sample's leaf scaled by the flux's channel c.
    leaf_positions = rows[:, 2] / np.float32(INSIDE_FLUX[2])
    np.testing.assert_array_equal(rows[:, 0], leaf_positions * np.float32(INSIDE_FLUX[0]))
    np.testing.assert_array_equal(rows[:, 1], leaf_positions * np.float32(INSIDE_FLUX[1]))
    assert np.all((leaf_positions >= -1e-6) & (leaf_positions < 1.0 + 1e-6))
    # Each key names an occupied leaf's sub-voxel, which holds the position; with the leaf it rebuilds the world position,
    # which lies at the light's range times the shadow depth from the light.
    leaves = tree.leaf_array()
    voxel_of_data_index = {int(leaves[leaf]["data_index"]): voxel for voxel, leaf in tree.leaf_of_voxel.items()}
    keys = entries[:, 0]
    assert set(int(key) // SUBVOXEL_COUNT for key in keys) <= set(voxel_of_data_index)
    subvoxel_indices = keys % SUBVOXEL_COUNT
    subvoxels = np.stack([subvoxel_indices % 3, subvoxel_indices // 3 % 3, subvoxel_indices // 9], axis=1)
    np.testing.assert_array_equal(np.minimum((leaf_positions * 2.0 + 0.5).astype(np.int64), 2), subvoxels)
    voxel_coordinates = np.array([voxel_of_data_index[int(key) // SUBVOXEL_COUNT] for key in keys], dtype=np.float32)
    leaf_width = RADIANCE_SVO_WIDTH / (1 << RADIANCE_MAX_DEPTH)
    world_positions = (voxel_coordinates + leaf_positions) * leaf_width
    np.testing.assert_allclose(np.linalg.norm(world_positions - np.array(LIGHT_POSITION), axis=1), 1.0, atol=1e-5)


def test_inject_svogi_radiance_keeps_a_larger_staged_size(device: spy.Device,
        load_kernel_function: KernelFunctionLoader) -> None:
    index_size = 5
    staged_size = 600
    sample_count = RADIANCE_WORKGROUP_SIZE ** 2
    _, (index_count, indices), (staged_count, staged) = run_radiance_injection(device, load_kernel_function,
        all_voxels(), [1.0], 1, index_size, staged_size, staged_size + 8)
    assert index_count == index_size + sample_count
    assert staged_count == staged_size
    # The samples are still staged at their indices' positions; the rest of the staged elements are untouched.
    assert np.all(staged[index_size:index_count, 9] == 0)
    np.testing.assert_array_equal(staged[:index_size], SENTINEL)
    np.testing.assert_array_equal(staged[index_count:], SENTINEL)


def test_inject_svogi_radiance_skips_samples_outside_occupied_leaves(device: spy.Device,
        load_kernel_function: KernelFunctionLoader) -> None:
    # The first light's points all lie in voxel (1, 1, 1), within distance 1 of the light's corner at (4, 4, 4); the
    # second light's lie outside the SVO.
    voxels = [voxel for voxel in all_voxels() if voxel != (1, 1, 1)]
    index_size = 7
    _, (index_count, indices), (staged_count, staged) = run_radiance_injection(device, load_kernel_function, voxels,
        [1.0, 100.0], 1, index_size, 2, 64)
    assert index_count == index_size
    assert staged_count == index_size
    np.testing.assert_array_equal(indices, SENTINEL)
    np.testing.assert_array_equal(staged, SENTINEL)


# The header word of the radix sort's local sort count, and the radix sort's local sort sizing, in radix_sort_utils.slang.
RADIX_SORT_LOCAL_SORT_NUM_WORD = 1
RADIX_SORT_ELEMENTS_PER_WORKGROUP = 256
RADIX_SORT_MAX_WORKGROUP_COUNT = 16384


@pytest.mark.parametrize("pair_count", [0, 1, 256, 257, 1000])
def test_prepare_svogi_radiance_sort_writes_the_local_sort_count(device: spy.Device,
        load_kernel_function: KernelFunctionLoader, pair_count: int) -> None:
    keys = make_gpu_vector(device, INDEX_WORDS, pair_count, max(pair_count, 1))
    load_kernel_function(KERNEL_SOURCE, "prepare_svogi_radiance_sort", {}).dispatch(thread_count=[1, 1, 1],
        vars={"keys": keys, "frame_slot": 0})
    words = keys.to_numpy().view(np.uint32)
    expected = min(max(-(-pair_count // RADIX_SORT_ELEMENTS_PER_WORKGROUP), 1), RADIX_SORT_MAX_WORKGROUP_COUNT)
    assert int(words[RADIX_SORT_LOCAL_SORT_NUM_WORD]) == expected
    # The count and the pairs are untouched.
    count, pairs = read_gpu_vector(keys, INDEX_WORDS)
    assert count == pair_count
    np.testing.assert_array_equal(pairs, SENTINEL)


# The workgroup size of the radiance gather and write, and of the leaf radiance clear and leaf parent injection.
RADIANCE_PAIR_WORKGROUP_SIZE = 256
# The words of one SVOGIPackedRadiance of the reduced radiance buffer, one packed row each, and the word of an element
# no kernel writes.
REDUCED_WORDS = 3
UNWRITTEN_REDUCED_WORD = 0xFFFFFFFF


def check_reduced_layout(kernel: spy.ComputeKernel) -> None:
    """Check that a kernel's reduced radiance buffer has elements of REDUCED_WORDS words."""
    layout = next(parameter for parameter in kernel.program.layout.parameters if parameter.name == "reduced_radiance")
    assert layout.type_layout.element_type_layout.stride == REDUCED_WORDS * 4


def random_symmetric_radiance(rng: np.random.Generator, count: int) -> np.ndarray:
    """
    count symmetric float3x3 radiance matrices of quarter-integer entries, so that their float sums are exact and the
    result does not depend on whether the buffers store them row or column major.
    """
    values = rng.integers(0, 64, (count, 3, 3)).astype(np.float32) / np.float32(4.0)
    return (values + values.transpose(0, 2, 1)).astype(np.float32)


def make_reduced_radiance(device: spy.Device, words: np.ndarray) -> spy.Buffer:
    """A reduced radiance buffer of the (count, 3) packed words."""
    return make_buffer(device, words.astype(np.uint32))


def unwritten_radiance(count: int) -> np.ndarray:
    return np.full((count, REDUCED_WORDS), UNWRITTEN_REDUCED_WORD, dtype=np.uint32)


def read_reduced_radiance(buffer: spy.Buffer, count: int) -> np.ndarray:
    """The (count, 3) packed words of the first count elements of a reduced radiance buffer."""
    return read_buffer(buffer, np.uint32).reshape(-1, REDUCED_WORDS)[:count]


def assert_packed_radiance_close(words: np.ndarray, expected: np.ndarray) -> None:
    """
    Check that the (count, 3) packed words unpack to the (count, 3, 3) expected radiance within half a mantissa step of
    each row, at most 1/127 of the row's largest magnitude, with a margin for the inexact float division of averages.
    """
    unpacked = unpack_radiance(words)
    bound = np.max(np.abs(expected), axis=2, keepdims=True) / np.float32(127.0) * np.float32(1.0 + 1e-5)
    assert np.all(np.abs(unpacked - expected) <= bound)


def run_radiance_reduction(device: spy.Device, load_kernel: KernelLoader, load_kernel_function: KernelFunctionLoader,
        sorted_keys: np.ndarray, staged: np.ndarray, reduced: np.ndarray, capacity: int) -> tuple[int, np.ndarray]:
    """
    Gather staged (count, 3, 3) through the sorted (key, entry) pairs, scan the segments, and write the reduced radiance
    over the packed words reduced, as the radiance reduction does after its leaf clear, with a dispatch for capacity
    pairs; return the scanned count and the packed reduced radiance.
    """
    keys = make_gpu_vector(device, INDEX_WORDS, len(sorted_keys), capacity)
    key_words = keys.to_numpy().view(np.uint32).copy()
    key_words[GPU_VECTOR_HEADER_WORDS:GPU_VECTOR_HEADER_WORDS + sorted_keys.size] = sorted_keys.ravel()
    keys.copy_from_numpy(key_words)
    staged_buffer = make_gpu_vector(device, STAGED_WORDS, len(staged), max(len(staged), 1))
    staged_words = staged_buffer.to_numpy().view(np.uint32).copy()
    elements = np.zeros((len(staged), STAGED_WORDS), dtype=np.uint32)
    elements[:, :9] = staged.reshape(-1, 9).view(np.uint32)
    staged_words[GPU_VECTOR_HEADER_WORDS:GPU_VECTOR_HEADER_WORDS + elements.size] = elements.ravel()
    staged_buffer.copy_from_numpy(staged_words)
    # The scan buffer starts with a stale count, which the gather overwrites.
    scan_buffer = make_gpu_vector(device, SCAN_WORDS, capacity, capacity)
    thread_count = -(-capacity // RADIANCE_PAIR_WORKGROUP_SIZE) * RADIANCE_PAIR_WORKGROUP_SIZE
    load_kernel_function(KERNEL_SOURCE, "gather_svogi_radiance", {}).dispatch(thread_count=[thread_count, 1, 1], vars={
        "keys": keys, "staged_buffer": staged_buffer, "scan_buffer": scan_buffer, "frame_slot": 0})
    scanned_count, gathered = read_gpu_vector(scan_buffer, SCAN_WORDS)
    # Every gathered sample counts once.
    np.testing.assert_array_equal(gathered[:scanned_count, SCAN_COUNT_WORD], 1)
    run_large_prefix_scan(device, load_kernel, scan_buffer, scanned_count, segmented_counted_float3x3_element(0.0))
    write = load_kernel_function(KERNEL_SOURCE, "write_svogi_reduced_radiance", {})
    check_reduced_layout(write)
    reduced_buffer = make_reduced_radiance(device, reduced)
    write.dispatch(thread_count=[thread_count, 1, 1],
        vars={"keys": keys, "scan_buffer": scan_buffer, "reduced_radiance": reduced_buffer, "frame_slot": 0})
    return scanned_count, read_reduced_radiance(reduced_buffer, len(reduced))


@pytest.mark.parametrize("pair_count", [0, 1, 700])
def test_svogi_radiance_reduction_averages_each_data_index(device: spy.Device, load_kernel: KernelLoader,
        load_kernel_function: KernelFunctionLoader, rng: np.random.Generator, pair_count: int) -> None:
    # Samples of a few data indices, across sub-voxels of each, so that segments span the scan's 256-element blocks and
    # differing sub-voxels of one data index are averaged together.
    data_index_count = 40
    data_indices = rng.choice(np.arange(3, 3 + data_index_count * 2, 2), pair_count)
    keys = (data_indices * SUBVOXEL_COUNT + rng.integers(0, SUBVOXEL_COUNT, pair_count)).astype(np.uint32)
    entries = rng.permutation(pair_count).astype(np.uint32)
    staged = random_symmetric_radiance(rng, pair_count)
    order = np.argsort(keys, kind="stable")
    sorted_keys = np.stack([keys[order], entries[order]], axis=1)
    element_count = 3 + data_index_count * 2 + 4
    scanned_count, result = run_radiance_reduction(device, load_kernel, load_kernel_function, sorted_keys, staged,
        unwritten_radiance(element_count), pair_count + 13)
    assert scanned_count == pair_count
    # Only the data indices with samples are written, each with the average of its samples packed once.
    written = np.unique(data_indices)
    unwritten = np.setdiff1d(np.arange(element_count), written)
    np.testing.assert_array_equal(result[unwritten], unwritten_radiance(len(unwritten)))
    averages = np.array([staged[entries[data_indices == data_index]].mean(axis=0) for data_index in written],
        dtype=np.float32).reshape(-1, 3, 3)
    assert_packed_radiance_close(result[written], averages)


def leaf_radiance_tree(rng: np.random.Generator, max_depth: int) -> tuple[StaticSVO, list[Voxel], np.ndarray,
        np.ndarray, dict[str, object]]:
    """A static SVO of random voxels, its nodes and its leaves, data indexed after the nodes, and its SVOInfo."""
    voxels = random_voxels(rng, 40, max_depth)
    tree = build_static_svo(voxels, max_depth)
    nodes = tree.node_array()
    leaves = injection_leaves(tree, np.zeros(0, dtype=LEAF_DTYPE), len(nodes))
    return tree, voxels, nodes, leaves, svo_info(make_static_tree_info(tree))


def test_clear_svogi_leaf_radiance_zeroes_occupied_leaves(device: spy.Device,
        load_kernel_function: KernelFunctionLoader, rng: np.random.Generator) -> None:
    tree, _, nodes, leaves, info = leaf_radiance_tree(rng, 3)
    element_count = len(nodes) + len(leaves)
    clear = load_kernel_function(KERNEL_SOURCE, "clear_svogi_leaf_radiance", {})
    check_reduced_layout(clear)
    reduced = make_reduced_radiance(device, unwritten_radiance(element_count))
    clear.dispatch(
        thread_count=[-(-len(leaves) // RADIANCE_PAIR_WORKGROUP_SIZE) * RADIANCE_PAIR_WORKGROUP_SIZE, 1, 1], vars={
        "svo_info": info, "tree_nodes": make_buffer(device, nodes), "tree_leaves": make_buffer(device, leaves),
        "reduced_radiance": reduced, "frame_slot": 0})
    expected = unwritten_radiance(element_count)
    for leaf_index in tree.leaf_of_voxel.values():
        expected[leaves[leaf_index]["data_index"]] = 0
    np.testing.assert_array_equal(read_reduced_radiance(reduced, element_count), expected)


@pytest.mark.parametrize("max_depth", [3, 4])
def test_svogi_radiance_propagation_averages_the_children_below(device: spy.Device,
        load_kernel_function: KernelFunctionLoader, rng: np.random.Generator, max_depth: int) -> None:
    tree, voxels, nodes, leaves, info = leaf_radiance_tree(rng, max_depth)
    element_count = len(nodes) + len(leaves)
    leaf_radiance = pack_radiance(random_symmetric_radiance(rng, len(voxels)))
    initial = unwritten_radiance(element_count)
    for voxel, radiance in zip(voxels, leaf_radiance):
        initial[leaves[tree.leaf_of_voxel[voxel]]["data_index"]] = radiance
    leaf_parent_injection = load_kernel_function(KERNEL_SOURCE, "inject_svogi_leaf_parent_radiance", {})
    check_reduced_layout(leaf_parent_injection)
    reduced = make_reduced_radiance(device, initial)
    buffers = {"svo_info": info, "tree_nodes": make_buffer(device, nodes), "tree_leaves": make_buffer(device, leaves),
        "reduced_radiance": reduced, "frame_slot": 0}
    block_count = -(-len(leaves) // 8)
    leaf_parent_injection.dispatch(
        thread_count=[-(-block_count // RADIANCE_PAIR_WORKGROUP_SIZE) * RADIANCE_PAIR_WORKGROUP_SIZE, 1, 1],
        vars=buffers)
    propagation = load_kernel_function(KERNEL_SOURCE, "propagate_svogi_radiance", {})
    for child_depth in range(max_depth - 1, 1, -1):
        propagation.dispatch(thread_count=[-(-len(nodes) // 8), 1, 1], vars={**buffers, "child_depth": child_depth})
    result = read_reduced_radiance(reduced, element_count)
    # Every node with children holds the average of its children's unpacked radiance, as the GPU wrote them, packed once:
    # the occupied leaves of a leaves' parent, and the nodes with children of every further level. The leaves are kept.
    data_index_of: dict[tuple[int, Voxel], int] = {
        (max_depth, voxel): int(leaves[tree.leaf_of_voxel[voxel]]["data_index"]) for voxel in voxels}
    # The nodes with children are those on a voxel's path; the tree also holds their empty siblings.
    for voxel in voxels:
        for depth in range(1, max_depth):
            prefix = voxel_prefix(voxel, depth, max_depth)
            data_index_of[(depth, prefix)] = int(nodes[tree.node_of_prefix[(depth, prefix)]]["data_index"])
    children: dict[tuple[int, Voxel], list[int]] = {}
    for (depth, prefix), data_index in data_index_of.items():
        if depth > 1:
            parent = (depth - 1, (prefix[0] >> 1, prefix[1] >> 1, prefix[2] >> 1))
            children.setdefault(parent, []).append(data_index)
    parents = sorted(children)
    parent_indices = np.array([data_index_of[parent] for parent in parents], dtype=np.int64)
    averages = np.array([unpack_radiance(result[children[parent]]).mean(axis=0) for parent in parents],
        dtype=np.float32).reshape(-1, 3, 3)
    assert_packed_radiance_close(result[parent_indices], averages)
    kept = np.setdiff1d(np.arange(element_count), parent_indices)
    np.testing.assert_array_equal(result[kept], initial[kept])
