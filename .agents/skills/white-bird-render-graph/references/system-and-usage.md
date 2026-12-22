# Render Graph System and Usage

## Pipeline map

1. The application calls `RendererVK::acquire_rend_graph(definition_key, bindings)`. On a miss it loads the
   `RURendGraph` definition, creates a `RendGraphVK`, compiles it immediately through `build_from_recipe()`,
   notifies plugins, and only then caches it weakly in `GlobalRendCache` under
   `RendGraphInstanceCache::make_cache_key(definition, instance)`; a live instance with the same identity and bindings
   object is returned instead.
2. A build prepares the bindings (`IRendGraphBindingsVK::prepare()`) for the renderer facts of the current
   `RendGraphContextVK` (`swap_chain_extent`), runs the recipe's `build(context, parameters)`, builds the descriptor with
   `RendGraphRecipeBuilderVK` (supplying the swap chain when the recipe imports it), and applies it: it diffs resources
   against the current graph, creates or keeps containers, calls task factories, compiles synchronization in order,
   and allocates command buffers. Each build logs `Compiling render graph '<name>' from recipe '<key>'`.
3. `execute()` first calls `update_context(RendGraphContextVK::from_rend_data(...))`, which rebuilds when the context
   changed and otherwise runs no script. `rebuild()` forces a rebuild (for example after state the bindings read changed
   structurally).
4. Each frame the renderer acquires the swap-chain image, updates the current slot of the swap-chain view container,
   records and submits the active graph's nodes in insertion order to their queues, presents, and waits for the frame.
5. `activate_rend_graph(graph)` retains the graph until another is activated or `MEM_NULL` clears it. A graph is
   destroyed when its last reference is released; callers release theirs before the renderer shuts down.

When the graph has a name and a global render cache, graph-owned objects are cached there as `<graph name>.<resource id>`
(the definition key, followed by `[<instance key>]` for other instances),
with `[slot]` appended for per-frame copies. Every graph-owned object is named `<graph name>.<debug name>` (same suffix),
its resource's debug name (`RendGraphDescVK::set_debug_name()`, from the recipe's `name`) or else its id.

## Core APIs

- `function/rend_vk/rend_graph_desc_vk.hh`: `RendGraphDescVK` (tasks, resources, `add_*`, `set_debug_name`,
  `add_export`, `add_task`, `get_task`, `contains_resource`), `RendTaskDescVK` (`task_id`, `debug_name`, `factory`, `alias()`), and the
  factory typedefs.
- `function/render/rend_task_resource_map.hh`: `RendTaskResourceMap`, the task-local to graph id map behind `alias()`;
  `require_bindings()` makes it strict, as recipe tasks' maps are, so every identifier the task uses must be mapped.
- `function/render/rend_resource_unit.hh` (`RURendGraph`), `function/render/i_rend_graph_bindings.hh`,
  `function/rend_vk/i_rend_graph_bindings_vk.hh`, `function/rend_vk/rend_graph_bindings_function_vk.hh`, and
  `function/render/rend_graph_instance_cache.hh`: definitions, bindings, and instance identity.
- `function/rend_vk/rend_graph_vk.hh`: `build_from_recipe()`, `build_from_desc()`, `update_context()`, `rebuild()`, `acquire_resource(export_name)`,
  `list_descs()`.
- `function/rend_vk/rend_graph_resource_diff_vk.hh`: rebuild diff planning.
- `function/rend_vk/i_rend_task_vk.hh`: `QueueFamilyVK`, `RendResUsageVK`, `ResAccessVK`, and the `IRendTaskVK`
  contract (`queue_family()`, `append_accesses()`, `record()`).
- `function/rend_vk/rend_task_registry_vk.hh`: registered task types (see the recipes reference).
- `function/rend_vk/rend_resource_list_vk.hh`: CPU-side aggregate of render objects bound under one key; binding it
  registers `<key>[<index>]` entries, and accesses on the aggregate expand to all entries
  (`MeshResourcesVK::acquire_textures()` uses it).

## Descriptor pattern (C++, compiler tests only)

`RendTaskDescVK` holds a `RendTaskFactoryVK` (`Unique<IRendTaskVK>(const RendGraphContextVK&)`). It is copyable and
movable; copies share the factory's captures. The graph keeps the descriptors and calls each factory on every build, and
throws when a factory is missing or returns null. Applications only build `RendTaskDescVK`s for native tasks their bindings
import; complete C++ descriptors (`RendGraphVK::build_from_desc()`) are for focused compiler tests.

```cpp
// A compiler test's desc, bound to the graph it is built for.
RendGraphDescVK graph_desc(rend_alloc, &graph);
graph_desc.add_resource(REND_RES_SWAP_CHAIN, swap_chain_container)
    .add_image("shadow_depth_image",
        [=](const RendGraphContextVK& /*p_context*/) {
            return RendImageDescVK{
                .usage = RendResPrimaryUsageVK::IMAGE_DEPTH_TARGET,
                .format = VK_FORMAT_D32_SFLOAT,
                .extent = shadow_extent,
            };
        })
    .add_image_view("shadow_depth", "shadow_depth_image");

RendTaskDescVK task_desc(rend_alloc);
task_desc.task_id = "run_lighting";
task_desc.alias(RendTargetsVK::color_id(0), REND_RES_SWAP_CHAIN);
task_desc.factory = [=](const RendGraphContextVK& p_context) {
    return RTRunGraphicsPipelineVK::Builder(rend_alloc)
        .set_pipeline(lighting_pipeline)
        .set_rend_extent(p_context.swap_chain_extent)
        .create_unique(rend_context);
};
graph_desc.add_task(std::move(task_desc));
```

Resource factories return `RendBufferDescVK`, `RendImageDescVK`, `RendImageViewDescVK`, or `RendSamplerDescVK`; view and
sampler factories may be null to take defaults. The primary usage (`RendResPrimaryUsageVK`) selects Vulkan usage flags
(`additional_usage` adds more). Images are device-local; buffers take a `DeviceDomain`, `per_frame`, and optional initial
data. Unset view fields follow the viewed image, and depth formats default to the depth aspect. Size swap-chain-dependent
resources from the context. Ids are unique lower-snake-case strings across imports and graph-owned resources.

Every import is an `IBindableRendResourceVK` or a container passed as `Ref<IRendObjectContainer>`; null containers are rejected. When an import varies by frame, bind one
stable container (`ROCMultislots`) and mutate the objects inside it. Swap-chain-style containers use `p_flush = false`. The
renderer replaces the swap-chain container when `frames_in_flight` changes, so the graph acquires it again on every build.

Update graph-owned buffers through `acquire_resource(export_name)` on the rendering thread, and re-acquire after a rebuild
that replaced the container. Only exported resources (`add_export()`, a recipe's `g:add_export(name, resource)`) can be
acquired, since recipe resource ids are generated.

## Rebuild diffing

Each resource has a `RendResSignatureVK`: kind, evaluated description, `image_id`, `per_frame`, and import identity.
`RendGraphResourceDiffVK::plan()` returns one action per id:

- `CREATE`: new id.
- `KEEP`: same kind, per-frame layout, and description; imports bind the same object; views view the same, kept image.
  Content is preserved.
- `RECREATE`: the description changed; objects are recreated in place in the same container, losing content.
- `REPLACE`: kind, per-frame layout, or import identity changed; a new container is created.

Views of recreated images are recreated, ids missing from the new descriptor are released, and every task is recreated.
Rebuilding frees existing command buffers after `vkDeviceWaitIdle`.

## Resource dependencies

Tasks run in insertion order on each physical queue. Different queues may overlap independent work.
The compiler resolves aliases, expands resource lists, groups views of the same image and merges each task's accesses.
A read depends on the last writer. A write or read-write depends on the last writer and all outstanding readers.
Read-only consumers can overlap. Every task must report all uses through `append_accesses()`, including render targets,
fixed-function buffers and shader accesses. Invalid usages and undeclared resources fail compilation.

Within a physical queue, each consuming task records merged barriers before recording its commands. Across queues,
it waits for the highest required submission on each producer queue at the union of the consuming stages.
Logical queues that share a Vulkan queue share a timeline. The renderer reserves consecutive values for each execution,
so frames, rebuilds and graph switches never reuse a signal value. Disabled tasks still submit their synchronization.
The compiler analyzes a single execution. Keep explicit full memory barriers for persistent state that spans frames.

## Queue behavior

`GRAPHICS` selects the graphics queue. `COMPUTE_1` and `COMPUTE_2` select two queues of the compute family, sharing its
command pool. They can also share a compute-capable graphics queue.

`ROImageVK` and `ROBufferVK` default to all renderer-selected queue families with `VK_SHARING_MODE_CONCURRENT`. An explicit
exclusive override needs ownership transfers the graph does not generate.

## Presentation and frame completion

The first graphics task waits for swap-chain acquisition. A final graphics submission waits for the last signal on
each participating asynchronous queue, transitions the image for presentation and signals the per-image binary
semaphore and frame fence. This covers trailing compute work even when no draw consumes its output.

## Built-in task types

All in `include/function/rend_vk/`. Registered types are usable from recipes by their recipe type name; the
constructor column names the generated `graph.<constructor>()`.

| Class | Recipe type | Constructor | Purpose |
| --- | --- | --- | --- |
| `RTRunComputePipelineVK` | `run_compute_pipeline` | `compute` | One compute dispatch; queue configurable, default graphics |
| `RTRunComputePipelineIndirectVK` | `run_compute_pipeline_indirect` | `compute_indirect` | Dispatch with counts read from a buffer |
| `RTRunComputePipelinesSequentialVK` | `run_compute_pipelines_sequential` | `compute_sequential` | Ordered compute passes in one command buffer |
| `RTPingPongVK` | `ping_pong` | `ping_pong` | Alternates two compute pipelines for N iterations |
| `RTMaxDownsampleVK` | `max_downsample` | — | Mip chain by 2x2 max, one view per mip |
| `RTRunGraphicsPipelineVK` | `run_graphics_pipeline` | `draw` | One graphics pipeline draw (`Builder`) |
| `RTRunGraphicsPipelineIndirectVK` | `run_graphics_pipeline_indirect` | `draw_indirect` | Indexed indirect draws for non-mesh geometry |
| `RTGraphicsDrawMeshVK` | `graphics_draw_mesh` | `draw_mesh` | Draws parts of a compiled mesh; imports and aliases it |
| `RTGenerateMipmapsVK` | `generate_mipmaps` | `generate_mipmaps` | Color mip chain with filtered blits |
| `RTFullMemoryBarrierVK` | `full_memory_barrier` | `full_memory_barrier` | Orders a frame's persistent-state mutation after the previous frame's consumers |
| `RTCPUInFlightAcquireVK` | `cpu_acquire_image` | `cpu_acquire_image` | Async image readback, emitted through `EventManager` under the params' `event` |
| `RTCPUInFlightBufferAcquireVK` | `cpu_acquire_buffer` | — | Async buffer readback, emitted through `EventManager` under the params' `event` |
| `RTRunGraphicsPipelinesSequentialVK` | — | — | Ordered graphics passes in one command buffer |
| `RTBuildAccelerationStructuresVK` | — | — | Records a prepared acceleration-structure build |
| `RTTriggeredVK` | task `trigger` option | — | Records its child on triggered or enabled frames |
| `RTToggleVK` | task `toggle` option | — | Records its child while enabled |

Types without a constructor are created with `task.custom(type, params, options?)`, whose params name no resource. Compute tasks default to `GRAPHICS`; graphics
tasks always run on graphics. Prefer an existing type before adding one.

## Debug output

- The timestamp plugin writes flat task and queue statistics, including task names, to `gpu_timestamp_report.json`.
- `write_desc_debug_output(name, graph->list_descs())` dumps descriptor rows (to `test_env/desc_debug/` in
  tests).

## Failure checklist

- Every name a recipe task uses is bound to a resource handle (recipe task maps are strict), every id a C++ task accesses
  is declared, imported, or aliased to one, and every import is supplied with a non-null container.
- Producer tasks precede consumers and their accesses resolve to the same object.
- Storage resources that are only read are annotated `read`; otherwise they count as writes.
- The bindings do not compile pipelines or snapshot initial data; they recreate native task factories on every `prepare()`.
- After a rebuild, re-acquire containers that were `REPLACE`d.
- Concurrent sharing is preserved for resources crossing queue families.

## Canonical examples

- `tests/executable/function/render/vulkan_draw_triangle_test.cpp`: the smallest definition, with bindings that supply nothing.
- `vulkan_draw_cube_test.cpp`, `vulkan_draw_sponza_test.cpp`: application-owned buffers with initial data, shadow maps, and a
  derived context; `vulkan_draw_skinned_mesh_test.cpp`: an imported native ImGui task.
- `vulkan_pixel_sorting_test.cpp`: one instance per orientation, switched by activation, reading its result image back
  through an export;
  `deferred_test/deferred_rend_graph.cpp`: two definitions differing in parameters, feature modules, and rebuilds.
- `src/function/rend_vk/rend_graph_vk.cpp`: authoritative build, diff, validation, barrier, and submission behavior.
- `src/function/rend_vk/renderer_vk.cpp`: acquisition, activation, swap-chain container, execution, presentation, delayed
  destruction.
- `tests/unit/function/rend_graph_vk_test.cpp`, `rend_graph_instance_cache_test.cpp`, `rend_graph_desc_vk_test.cpp`,
  `rend_graph_resource_diff_vk_test.cpp`, `rend_resource_list_vk_test.cpp`.
