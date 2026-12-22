# Render Graphs

A render graph is an ordered sequence of `IRendTaskVK` tasks. Applications compose complete
graphs only in Teal: a manifest **definition** names a recipe and its static parameters, and the application acquires an
**instance** of it with **bindings** that supply its runtime resources and native tasks.

## Definitions, Instances, and Rebuilds

A definition is a `rend_graph` resource (`RURendGraph`), declared in a manifest reachable from a root chunk; the
engine's are in `res/assets/rend_graphs/rend_graphs.manifest.lua`. It is immutable and holds no renderer state:

```lua
return {
    {
        id = "scene_graph",
        type = "rend_graph",
        recipe = "rend_graphs.scene",
        parameters = { bloom_blur_pass_count = 8 },
    },
}
```

The application acquires and activates an instance on the rendering thread:

```cpp
auto bindings = make_ref<RendGraphBindingsFunctionVK>(global_alloc(), "scene_graph",
    [this](const RendContextVK& /*p_rend_context*/, const RendRecipeContextVK& p_facts) {
        RendGraphPreparedBindingsVK result;
        result.imports.add("camera_info", *camera_info_ubo);
        return result;
    });
Ref<IRendGraph> graph = renderer->acquire_rend_graph("scene_graph", bindings);
renderer->activate_rend_graph(graph);
// Before shutdown: renderer->activate_rend_graph(MEM_NULL); graph = MEM_NULL;
```

Bindings (`IRendGraphBindingsVK`) carry an immutable instance key and, for every build, prepare the serialized recipe
context and the `RendGraphRecipeImportsVK`. They never see the descriptor or the graph, and must not retain the graph, which
retains them. The graph replaces the context's renderer facts with authoritative ones, and supplies the swap-chain container
when the recipe imports `swap_chain` and the bindings do not, acquiring it again for every build because the renderer
replaces it when the number of frames in flight changes.

Instances are cached weakly in `GlobalRendCache` under `RendGraphInstanceCache::make_cache_key(definition, instance)`.
Acquiring the same definition with the same instance key and bindings object returns the live graph; another bindings
object for a live identity throws; other instance keys compile independent graphs. A failed compilation caches nothing.
Applications, scenes, and the renderer's activation hold instances strongly; an instance is recompiled after its last
reference is released, and every reference must be released before the renderer shuts down. A `Scene` acquires one instance
per distinct world definition and instance key (`World::set_rend_graph_instance_key()`, defaulting to the definition key)
with the bindings given to `Scene::add_rend_graph_bindings()`, and queues acquisition, activation, and release through
`add_job()`.

The recipe runs for the first build, whenever the context changes (the swap-chain extent, checked when the graph executes),
and on `RendGraphVK::rebuild()`; a frame with an unchanged context runs no script and prepares no bindings. Keep one-time
setup outside the bindings: pipeline compiles, application-owned buffers, and initial-data snapshots. Make nonstructural
changes with buffer updates and trigger, toggle, or select events.

A rebuild diffs the new descriptor against the current graph (`RendGraphResourceDiffVK`):

- A graph-owned resource is **kept**, with its content, when its id, kind, per-frame layout, and evaluated description match
  and, for a view, its image is kept. Imports are kept when they bind the same object.
- A changed description is **recreated** in place in its container, losing its content.
- A changed kind, per-frame layout, or import identity is **replaced** with a new container; re-acquire an exported one
  with `acquire_resource()`.
- Every task is recreated from its factory, so task state that must survive a rebuild lives outside the task.

The diff relies on complete `operator==` on the description structs.

## Descriptors

`RendGraphDescVK` holds ordered tasks and resources.

- **Graph-owned resources** are declared with `add_buffer()`, `add_image()`, `add_image_view()`, and `add_sampler()`, each
  taking a factory of the context that returns `RendBufferDescVK`, `RendImageDescVK`, `RendImageViewDescVK`, or
  `RendSamplerDescVK`. The primary usage (`RendResPrimaryUsageVK`) selects Vulkan usage flags. Buffers take a memory domain,
  optional initial data, and `per_frame`. Per-frame resources live in an `ROCMultislots` with one slot per frame in flight,
  and others in an `ROCSingle`. `set_debug_name()` names the objects the graph creates for a resource
  (`<graph key>.<name>`, with `[<slot>]` per frame); unnamed ones are named by their id.
- **Exports** (`add_export(name, resource_id)`) are the names `RendGraphVK::acquire_resource()` takes, so C++ can reach
  a resource whose id it does not know, such as one a recipe generated.
- **Imports** are resources owned outside the graph: `add_resource(id, *bindable)` with any `IBindableRendResourceVK`.
  Composites such as compiled meshes register their members as `<id>.<member>`. A `RendResourceListVK` registers
  `<id>[<index>]` entries, and an access on the list expands to every entry.
- **Tasks** are `RendTaskDescVK` entries holding a `task_id`, a `debug_name` that diagnostics and profiles show, a factory
  (`Unique<IRendTaskVK>(const RendGraphContextVK&)`), and aliases added with `alias()`.
  Descriptors are copyable; copies share the factory's captures.

Frame-local data is held in resources and updated in place, never rebound. A graph-owned resource is reached through its
export:

```cpp
// The recipe calls g:add_export("camera_info", camera_info) before g:build().
Ref<ROCMultislots> camera_buffers = graph->acquire_resource("camera_info").dynamic_cast_ref<ROCMultislots>();
camera_buffers->publish_buffer_update(&camera_info, 0, sizeof(camera_info));
```

Each slot applies the newest bytes when it is next used. Publish on the rendering thread; other threads use
`IRenderer::add_job()`.

## Order and synchronization

Tasks run in insertion order on each physical queue. Different queues may overlap independent work.
At build time the graph validates every branch, resolves aliases, expands resource lists and groups views of the same image.
Each frame, as the graph reaches a node, `prepare_execution()` selects a path and merges its accesses by resource identity.
The graph uses `get_resource_access()` to resolve dependencies against earlier submissions.
A change from an earlier task can affect a later task in the same frame. Once prepared, a wrapper uses the same child
for synchronization and recording. A change to that wrapper takes effect the next time it is prepared.
A null access set skips the submission and its transitions. An empty access set still records commands.
A disabled outer toggle leaves a pending trigger untouched.
A read depends on the last writer. A write or read-write depends on the last writer and all outstanding readers.
Read-only consumers can overlap. Every task must report all uses through `append_accesses()`, including render targets,
fixed-function buffers and shader accesses. Invalid usages and undeclared resources fail compilation.

Within a physical queue, each consuming task records merged barriers before recording its commands. Across queues,
it waits for the highest required submission on each producer queue at the union of the consuming stages.
Logical queues that share a Vulkan queue share a timeline. Each active submission reserves one signal value.
The queue keeps its sequence across frames, rebuilds and graph switches.
Access history resets each execution. Keep explicit full memory barriers for persistent state that spans frames.

The render context holds a graphics pool and a compute pool shared by both compute queues.
Each `CommandBufferVK` retains a `Ref<CommandPoolVK>` until it frees its native buffer.
The graphics pool also supplies libktx and the renderer's GPU-job buffer. After GPU work completes and
libktx shuts down, the renderer releases both pools before destroying the device.

The graph owns one `CommandBufferVK` per task per frame slot and one for frame completion in each slot.
After the slot fence completes, `begin_record()` clears the previous submission's waits and signals.
`apply_pre_task_sync()` appends timeline waits and records the transitions and barriers for the task.
`add_barrier()` records a `BarrierVK` batch immediately, so its position relative to task commands matters.
`apply_post_task_sync()` appends the task's timeline signal and records its value in each accessed resource's history. After `end_record()`, `QueueVK::submit()`
submits the command buffer with all accumulated semaphore operations and an optional `ROFenseVK`.
The final graphics submission joins the other queues, signals the presentation semaphore and completes the frame fence.

Both `BinarySemaphoreVK` and `TimelineSemaphoreVK` use the `SemaphoreVK` wait and signal API on command buffers.
Swap-chain acquisition and presentation use binary semaphores. Queue and GPU-job submissions use timeline semaphores.
`TimelineSemaphoreVK::get_counter_value()` queries the current Vulkan counter without waiting for pending signals.
`QueueTimelineVK::reserve()` can reserve later values while the counter still reflects earlier work.

Tasks report every access themselves through `IRendTaskVK::append_accesses()`: reflected shader resources, render targets,
and fixed-function buffers. Map task-local identifiers to graph resources with
`alias()`; the graph rejects aliases the task never uses, except identity aliases. Unmapped identifiers resolve to
themselves only in C++-built descriptors and imported tasks; recipe tasks' maps are strict
(`RendTaskResourceMap::require_bindings()`), so every identifier they use must be mapped.

### Queues

`QueueFamilyVK::GRAPHICS` selects the graphics queue. `COMPUTE_1` and `COMPUTE_2` select two queues of the compute family,
which share one `VkQueue` when the family has too few queues. Compute tasks default to `GRAPHICS`; choose a compute queue to
overlap work.
Images and buffers default to concurrent sharing across queue families; the graph emits no queue-family ownership transfers.

The first graphics task waits for swap-chain acquisition. A final graphics submission waits for the last signal on
each participating asynchronous queue, transitions the image for presentation and signals the per-image binary
semaphore and frame fence. This covers trailing compute work even when no draw consumes its output.

## Recipes

A recipe is a Teal (or Lua) `script` resource whose module exports `build(context, parameters)` and returns a
`RendGraphRecipeVK`
(`rend_graph_recipe_params_vk.hh`). `RendGraphScriptVK::run()` executes it in a fresh sandbox, and
`RendGraphRecipeBuilderVK::build()` turns the result into a descriptor. Recipes only build descriptors; they never touch render
objects.

Recipes are pure descriptions written against three modules: `rend_graph_utils.res` makes resource handles,
`rend_graph_utils.task` makes task handles, and `rend_graph_utils.graph` supplies the builder.

```lua
local type wbe = require("wbe")
local res = require("rend_graph_utils.res")
local task = require("rend_graph_utils.task")
local graph = require("rend_graph_utils.graph")

local exports = {}

function exports.build(context: wbe.RendRecipeContextVK, _parameters: {string:any}): wbe.RendGraphRecipeVK
    local draw = task.draw_mesh({
        mesh = res.mesh("triangle", { mesh = "triangle" }),
        pipeline = { default = res.graphics_pipeline("draw_triangle_pipeline", {
            pipeline = "draw_triangle_pipeline",
            color_formats = { context.swap_chain_format },
        }) },
        parts = { "opaque" },
        clear_values = { { color = { 0.0, 0.0, 0.0, 1.0 } } },
    }, { name = "draw_triangle" }):color_target(0, res.import("swap_chain"))
    local g = graph.new()
    g:add_task(draw)
    return g:build()
end

return exports
```

### Resources

A resource is declared by the recipe, imported, or registered:

- Declarations take one descriptor table of the reflected parameters plus an optional debug `name`:
  `res.buffer{}` (`RendBufferParamsVK`), `res.storage_buffer{}` (usage `buffer_storage`), `res.image{}`
  (`RendImageParamsVK`; an image with no extent follows the swap chain), `res.storage_image{}` (usage
  `image_read_write`), `res.image_view(image, desc?)`, and `res.clamp_to_edge_sampler{}`. `image:view()` returns
  the image's cached default view, which takes the image's name; `image:view(desc)` makes a view of a mip, layer, or
  aspect range. A view keeps its image reachable.
- `res.import(id)` names a resource C++ supplies under `id` through `RendGraphRecipeImportsVK`; import handles of one id
  denote one import. `import:member(name)` names a member of an imported composite (`<id>.<name>`), such as a mesh entity's
  transform or `mesh_acceleration_structure`'s `top_level`.
- Registered handles carry their description: `res.mesh(key, description?)`, `res.compute_pipeline(key,
  description?)`, `res.graphics_pipeline(key, description?)`, `res.compute_pipeline_of(shader)` (compiled from the
  shader of that key, registered under it). The `res.<method>(key, description?)` constructors are generated from the
  `WBE_REFLECT_SCRIPT` description structs annotated `WBE_RECIPE_REGISTRATION(<method>, <RendObjectType>)` into
  `rend_graph_utils.res_types` and its installer `rend_graph_utils.rend_graph_res`; a custom description type is annotated
  the same way. Without a description a handle names an entry registered elsewhere. `res.registered_image(key,
  description)` registers an image and returns an import handle, which the builder resolves to the registered view.
  Registered handles are only valid in task params fields that name them, never as bindings, and the task checks
  their type.

The build generates declared resources' ids, `<kind>-<8 hex>`, from the kind, the name, and the declaration's ordinal among
those of that kind and name in the order the build reaches them. Rebuilds therefore keep every id and the resources'
contents, and a named resource keeps its id when others are added. The name becomes the Vulkan debug name of the objects
the graph creates (`RendGraphDescVK::set_debug_name()`, as `<graph key>.<name>`) and appears in diagnostics; the ids are
not meant to be read. Name every resource.

```lua
local shadow_depth = res.image({
    name = "shadowmap_depth",
    usage = "image_depth_target",
    format = context.shadow_depth_format,
    extent = shadow_extent,
}):view()
local column_offsets = res.storage_buffer({ name = "pixel_sort_column_offsets", size = offsets_size })
local shadow_sampler = res.clamp_to_edge_sampler({ name = "shadow_sampler" })
```

A registration is emitted, as a `registrations` entry, when a built task's params reach its handle; equal registrations of
a key merge and different ones fail. Recipes register on every build, which compiles nothing for an equal description.

### Tasks

The typed constructors are `task.compute`, `compute_indirect`, `compute_sequential`, `ping_pong`, `draw`,
`draw_indirect`, `draw_mesh`, `generate_mipmaps`, `full_memory_barrier`, and `cpu_acquire_image`, generated from the task
types that name them (see [Task types](#task-types)). Each is `task.<method>(params, options?)`, where `options` is
`{ name?, bindings?, trigger?, toggle? }`, and returns a task handle. Params type-check against `task.RTParams<Name>VK`,
whose resource fields take handles, and only handles. Params and options are copied, so one table can serve several tasks.

```lua
local count_mask = task.compute({
    pipeline = res.compute_pipeline_of("count_pixel_sort_mask_" .. orientation .. "_shader"),
    group_count_x = column_group_count,
    group_count_y = 1,
}, { name = "count_pixel_sort_mask", bindings = {
    pixel_sort_source = source,
    pixel_sort_contrast = contrast,
    pixel_sort_column_offsets = column_offsets,
} })
```

- **Bindings are explicit.** A task's `bindings` map every name its shaders reflect and its render targets use to a
  resource handle, imports included. Recipe tasks' resource maps are strict (`RendTaskResourceMap::require_bindings()`):
  an unbound name fails instead of resolving to a resource of the same id. A resource that a params field names is bound
  by the build.
- `task:bind(name, resource)` adds a binding; `task:color_target(index, resource)` and `task:depth_target(resource)` bind
  `rend_target_colors[<index>]` and `rend_target_depth`. A name binds once per task.
- A `compute_sequential` dispatch's `bindings` (and `task.indirect_dispatch(pipeline, buffer, offset, bindings?)`) bind
  the names of that dispatch's pipeline, so dispatches of one task can bind one shader name differently.
- `task.custom(type, params, options?)` creates a registered type without a constructor; its params name no resource.
- `task.import(id)` references a task built in C++ (see [Imports and C++ tasks](#imports-and-c-tasks)).

`g:build()` generates task ids, `<type>-<8 hex>` like resource ids, and emits `name` as the task's debug name
(`RendTaskDescVK::debug_name`), which profiles and diagnostics show. Task methods return the task, so calls chain.

### Building

Create an independent builder with `local g = graph.new()`. Task construction does not schedule work.
`g:add_task(handle)` appends and returns the handle. Insert producers before consumers, replacing explicit connections
with insertion order and keeping resource bindings on the tasks. Use `g:add_export(name, resource)` for resources
C++ acquires by name. Invalid handles, duplicate tasks or export names, repeated builds and changes to a finalized
builder are errors. Finalize once with `return g:build()`.

```lua
local g = graph.new()
g:add_task(count_mask)
g:add_task(prefix_sum)
g:add_task(register_keys)
g:add_task(radix_sort)
g:add_task(write_pixels)
g:add_task(post_processing)
g:add_task(present)
g:add_task(task.import("draw_imgui"))
g:add_export("post_processing_output_image", resources.post_processing_output_image)
return g:build()
```

### Imports and C++ tasks

- Every import is supplied through `RendGraphRecipeImportsVK`; a declared-but-missing or supplied-but-undeclared import is
  an error, except that an unsupplied import resolves to a bindable object registered on the graph under its id
  (`res.registered_image()`). Recipes cannot set initial data, so buffers that need it are application-owned imports.
- Tasks that need application objects (for example the ImGui overlay) are built in C++, supplied with
  `RendGraphRecipeImportsVK::add_task()`, referenced with `task.import(id)`, and appended like any task. An imported
  task keeps its id and sets no type, params, trigger, or toggle; `:bind()` aliases the identifiers the C++ task uses to
  recipe resources, and what it leaves unmapped resolves to itself:

  ```lua
  local build_acceleration_structure = task.import("build_mesh_acceleration_structure")
      :bind("top_level_acceleration_structure", res.import("mesh_acceleration_structure"):member("top_level"))
  ```
- Everything else the application owns that shaders name, such as the deferred test's acceleration structure and dynamic
  mesh entities, is an import too; nothing is added to a built descriptor in C++.

### Triggers, toggles, and multiplexers

- `trigger = { event, activate }` wraps the task with `RTTriggeredVK`, which records only on triggered or enabled frames.
  Work that runs once is a trigger activated while pending, which the application disables after the first recorded frame.
- `toggle = { event, enabled }` wraps it with `RTToggleVK`, outside any trigger. Rebuilds re-run the recipe, so pass a
  toggle's current state through the context.
- `task.multiplex{ name?, branches = { ... }, select = { event, branch }, bindings?, trigger?, toggle? }` records one of
  several typed branch tasks (`RTMultiplexerVK`). The graph validates every branch and synchronizes only the selected one.
  The branches share
  its bindings and one queue family, carry no triggers or toggles, and `RTMultiplexerVK::Command` events select the
  branch. Pass the current branch through the context.

```lua
local acquire_params: task.RTParamsCPUInFlightAcquireVK = { image_view = bloom_ping, event = context.bloom_image_event }
local acquire_bloom = task.cpu_acquire_image(acquire_params, {
    name = "acquire_bloom",
    trigger = { event = context.bloom_acquire_event },
})
local indirect_lighting = task.multiplex({
    name = "run_indirect_lighting",
    branches = branches,
    select = context.voxel_debug_view_toggles.lighting,
    bindings = indirect_lighting_bindings,
})
```

All three are driven by commands emitted through `EventManager`.

### Feature modules

Feature helpers expose `add_tasks(g, parameters, target)`. Pass the builder and typed resource handles directly.
Append each pass where the feature runs and apply any shared toggle or trigger to each affected task.
For example, the deferred recipe calls the pixel sort helper after lighting and before bloom.

### Emitted recipe

`g:build()` lowers handles to plain tables; nothing else crosses the Lua/C++ boundary:

- `imports`: the import ids.
- `registrations`: `{ key, type, description }`, where `type` is the reflected name of the description struct, applied
  before imports and tasks.
- `resources`: each has an `id`, an optional `name`, and exactly one of `buffer`, `image`, `image_view`, or `sampler`.
- `tasks`: an `id`, an optional `name`, a registered task `type` with strictly deserialized `params`, `aliases` (its
  bindings) and optional `trigger`, `toggle`, `branches` and `select`. Imported tasks carry `id`, `import = true` and `aliases`.
- `exports`: export names to resource ids.

### Context

`context` holds `RendRecipeContextVK` facts: `frames_in_flight`, `swap_chain_format`, and `swap_chain_extent`
(`RendGraphScriptVK::make_context()`). An application that adds entries declares a `WBE_REFLECT_SCRIPT` struct deriving from
`RendRecipeContextVK`, fills its base with the facts its bindings receive, and returns `serialize_context()` from
`prepare()`. `parameters` holds the definition's static choices (the deferred definitions differ only in
`DeferredRecipeParameters`). Size swap-chain-dependent resources and dispatches in Lua from `swap_chain_extent`.

### Task types

Recipes refer to task types by name. A type is registered by annotating its class
`WBE_META(WBE_REND_TASK(<method>), WBE_SERIALIZATION_ALIASES(<name>))` and declaring a reflected static
`create(const RendContextVK*, const <Params>&, const RendGraphContextVK&)`, or
`create(const RendContextVK*, IRendGraph*, const <Params>&, const RendGraphContextVK&)` when it resolves registered
resources. The params struct is `WBE_SERIALIZABLE_STATIC, WBE_STRICT_DESERIALIZATION, WBE_REFLECT_SCRIPT`. An optional static
`prepare_graph()` lets the type add imports and aliases when it is added (`RTGraphicsDrawMeshVK` uses it to import meshes). A
bare `WBE_REND_TASK` registers the type without a constructor.

Reflection generates the `RendTaskRegistryVK` implementation, the task declarations in `rend_graph_utils.task_types`
(including a `task.RTParams<Name>VK` interface for each params struct with resource fields), and, in
`rend_graph_utils.rend_graph_tasks`, the installer of each `task.<method>()` constructor. A constructor may not be named
after a function of the `task` module (`custom`, `import`, `multiplex`, `indirect_dispatch`).

Annotate the params fields that hold ids, so the constructor accepts handles there and lowers them to ids:

- `WBE_RECIPE_RESOURCE` for graph resources, which the build binds to themselves;
- `WBE_RECIPE_RESOURCE(registered, RendObjectType)` for keys registered on the graph, where `RendObjectType` is a
  `WBE_REND_OBJECT` class that the handle's type is checked against.

The field holds a `std::string`, optional or in a vector, or a `DataValue` map of ids, directly or in nested params.

| Type | Constructor | Task | Purpose |
| --- | --- | --- | --- |
| `run_compute_pipeline` | `compute` | `RTRunComputePipelineVK` | One compute dispatch |
| `run_compute_pipeline_indirect` | `compute_indirect` | `RTRunComputePipelineIndirectVK` | Dispatch with counts read from a buffer |
| `run_compute_pipelines_sequential` | `compute_sequential` | `RTRunComputePipelinesSequentialVK` | Ordered compute passes in one command buffer |
| `ping_pong` | `ping_pong` | `RTPingPongVK` | Alternates two compute pipelines for N iterations |
| `max_downsample` | — | `RTMaxDownsampleVK` | Mip chain by 2x2 maximum |
| `run_graphics_pipeline` | `draw` | `RTRunGraphicsPipelineVK` | One graphics pipeline draw |
| `run_graphics_pipeline_indirect` | `draw_indirect` | `RTRunGraphicsPipelineIndirectVK` | Non-mesh indexed indirect draws |
| `graphics_draw_mesh` | `draw_mesh` | `RTGraphicsDrawMeshVK` | Draws parts of a compiled mesh |
| `generate_mipmaps` | `generate_mipmaps` | `RTGenerateMipmapsVK` | Color mip chain with filtered blits |
| `full_memory_barrier` | `full_memory_barrier` | `RTFullMemoryBarrierVK` | Orders a frame's mutation of persistent state after the previous frame's consumers |
| `cpu_acquire_image` / `cpu_acquire_buffer` | `cpu_acquire_image` / — | `RTCPUInFlightAcquireVK` / `RTCPUInFlightBufferAcquireVK` | Asynchronous CPU readback, delivered through `EventManager` under the params' `event` |

Compute types take a `queue_family` param and a `push_constants` table.

### Scripts

Recipes and their modules are Teal sources under `res/assets/scripts/teal/` (see
[resource_standard.md](../resource/resource_standard.md#script-resources)). They import the generated declarations of the
`WBE_REFLECT_SCRIPT` types as types only (`local type wbe = require("wbe")`) and annotate `build(context: <context type>):
wbe.RendGraphRecipeVK`. Enums serialize as their canonical names; compare `graph.enum_name(value)` with the canonical
upper-case name, which also accepts the lowercase aliases.

Each module brings its own types: `res.Resource` and the descriptor interfaces (`res.BufferDesc`, `res.ImageDesc`, ...),
`task.Task`, `task.TaskOptions`, and `task.RTParams<Name>VK`, and `graph.Builder`. They are declared in
the generated `rend_graph_utils.res_types` and `rend_graph_utils.task_types`, and `rend_graph_utils.graph_types`, which
the implementations fill in; for types only, import those (`local type res = require("rend_graph_utils.res_types")`).
The implementations share the internal `rend_graph_utils.handles`, which recipes do not require.

Other graph helpers live next to it and take and return handles: `rend_graph_utils.sort` provides
`radix_sort_buffers({ name?, max_element_count, key_type? })` and `radix_sort_task(buffers, { name?, queue_family?,
begin_bit?, end_bit? })`, which sort `uint` keys, or `uint2` keys ordered by `x` and then `y`, by every bit or by a bit range
of an even number of 8-bit digits (bits `[32, 64)` of `uint2` keys sort by `x` and carry `y` as a payload, which
`radix_sort_key_value_task(buffers, options?)` does), and `radix_sort_dispatches(buffers, bits?)` for a longer
`compute_sequential` task; `rend_graph_utils.large_prefix_scan` and `rend_graph_utils.dedup_large` provide buffers and
dispatch sequences for a `compute_sequential` task; and `rend_graph_utils.svo_3` gathers and deduplicates the leaves of
the third sparse voxel octree construction.

## C++ Descriptors

`RendGraphVK::build_from_desc()` builds a fixed C++ `RendGraphDescVK`, which every rebuild applies again. It exists
for focused tests of the compiler (`tests/unit/function/rend_graph_vk_test.cpp`); applications build only the
`RendTaskDescVK`s of the native tasks their bindings import.

## Debugging

- `gpu_timestamp_report.json` lists flat queue and task statistics with graph keys, task ids and debug names.
- Graph-owned Vulkan objects carry their resources' debug names, which validation messages and debug tools show.
- `write_desc_debug_output(name, graph->list_descs())` dumps the bound descriptors.

## Examples

- `tests/executable/function/render/vulkan_draw_triangle_test.cpp` with `rend_graphs/draw_triangle.tl`: the minimal
  definition, whose bindings supply nothing.
- `vulkan_draw_cube_test.cpp` and `vulkan_draw_sponza_test.cpp` with `shadowed_mesh_recipe_context.hh`: application-owned
  buffers, a derived context, and shadow maps.
- `vulkan_pixel_sorting_test.cpp` with `pixel_sorting_recipe_context.hh` and `rend_graphs/pixel_sorting.tl`: one
  instance per orientation, an imported ImGui task, and an exported result image.
- `deferred_test/deferred_rend_graph.cpp` with `rend_graphs/deferred.tl` and `rend_graph_utils/features/`: two
  definitions of one recipe, feature triggers, toggles, native tasks, and rebuilds.
