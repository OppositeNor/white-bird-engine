# White Bird Engine

> A free game engine.
>
> Licensed under [Apache License Version 2.0](https://github.com/OppositeNor/white-bird-engine/blob/main/LICENSE).

- [简体中文](./README.zh-Hans.md)

## How to build

Clone the repository:

```sh
git clone https://github.com/OppositeNor/white-bird-engine.git --recursive
cd white-bird-engine
```

Or:

```sh
git clone https://github.com/OppositeNor/white-bird-engine.git
cd white-bird-engine
git submodule update --init --recursive
```

Install build dependencies:

```sh
sudo pacman -S cmake clang ninja spirv-tools
```

On Windows, install Visual Studio 2022 or newer with the "Desktop development with C++" workload, CMake, the Vulkan SDK
1.4.340 or newer (required for `VK_EXT_descriptor_heap`), LLVM (clang is used only for the reflection metaparser; the
engine itself is built with MSVC), and Git for Windows (its Git Bash runs KTX's version script). Also install
[Slang](https://github.com/shader-slang/slang) from [PR #13027](https://github.com/shader-slang/slang/pull/13027), which
fixes [issue #13022](https://github.com/shader-slang/slang/issues/13022): release 2026.22.1 emits invalid SPIR-V for
descriptor-heap `ConstantBuffer` loads. From an x64 Visual Studio Developer Command Prompt, build it and set `SLANG_DIR` to
the install directory and add `%SLANG_DIR%\bin` to `PATH`:

```sh
git clone --branch fix/issue-13022 --recurse-submodules --shallow-submodules https://github.com/shader-slang/slang.git
cd slang
cmake --preset default -DCMAKE_C_FLAGS="/utf-8" -DCMAKE_CXX_FLAGS="/utf-8" -DCMAKE_INSTALL_PREFIX=<install-dir> -DSLANG_ENABLE_TESTS=OFF -DSLANG_ENABLE_EXAMPLES=OFF -DSLANG_ENABLE_SLANG_RHI=OFF -DSLANG_ENABLE_GFX=OFF -DSLANG_ENABLE_SLANGD=OFF -DSLANG_ENABLE_SLANGI=OFF -DSLANG_ENABLE_REPLAYER=OFF -DSLANG_ENABLE_RECORD_REPLAY=OFF -DSLANG_ENABLE_DXIL=OFF -DSLANG_INSTALL_USER_SKILLS=OFF
cmake --build --preset release --target copy-slang-llvm
cmake --build --preset release --target install
cmake --build --preset release --target spirv-val
copy external\spirv-tools\tools\Release\spirv-val.exe <install-dir>\bin\
```

Install [Miniforge](https://github.com/conda-forge/miniforge) to manage the build environment with Conda.

### Setting up build environment

From the repository root, create and activate the build environment. On Linux:

```sh
conda env create -f environment.yml
conda activate white-bird-engine
uv pip install --python python -r requirements.txt
```

On Windows:

```powershell
conda env create -f environment-windows.yml
conda activate white-bird-engine
uv pip install --python python -r requirements.txt
```

To update an existing environment:

```sh
conda env update -n white-bird-engine -f environment.yml
conda activate white-bird-engine
uv pip install --python python -r requirements.txt
```

Use `environment-windows.yml` instead of `environment.yml` on Windows. The environment files install the conda-forge
Python dependencies and `uv`; `uv` installs the pip-only `mesh-to-sdf` package from `requirements.txt`.
`environment.yml` also requests `libstdcxx-ng>=16` from conda-forge on Linux.
The runtime provides `GLIBCXX_3.4.35`, required by the native model compiler when built with the current system toolchain.
Updating the environment resolves the older Conda `libstdc++.so.6` mismatch without an `LD_PRELOAD` workaround.

The build script builds the local `wbe-utils-model-compiler` and pyktx bindings automatically; no separate package
installation is needed. Keep the environment activated when running `build.py`, `./build-debug`, or `validation.py`.

The first build fetches Slang and its submodules and builds the revision pinned in
`build_script/build_dependency/build_dependency_slang.py`. All targets share the compiler under
`build/dependencies/slang` for shader compilation, reflection, and slangpy. You only need `spirv-val` from
`spirv-tools` on your path for shader validation.

The C++ runtime is licensed under GPLv3 **with the GCC Runtime Library Exception 3.1**. For ordinary GCC/Clang builds,
this exception permits linking the runtime while keeping this project's Apache-2.0 license. Redistributing the runtime
library itself still requires complying with its license, including applicable notices and source requirements.
See the [GCC runtime licensing FAQ](https://www.gnu.org/licenses/gcc-exception-3.1-faq.html).

### Build

```sh
python ./build.py
```

You can also indicate the build target.

```sh
python ./build.py -t debug          # Debug target
python ./build.py -t release        # Release target
python ./build.py -t deploy         # Deploy target (default)
python ./build.py -t debug-gcc      # Debug target with GCC compiler
python ./build.py -t release-gcc    # Release target with GCC compiler
python ./build.py -t deploy         # Deploy target with GCC compiler
```

On Windows, the build targets use MSVC (`cl`) through CMake's default Visual Studio generator and build the engine
statically (Perfetto's SDK does not support DLL data imports); the GCC and Ninja targets are Linux-only. The reflection
metaparser still uses clang/libclang from the environment. Remove existing build directories created with another CMake
generator before building.

### Using the engine from another repository

A game lives in its own repository and builds against the engine as a project. Add the engine (for example as a git
submodule), then put a `wbe_project.toml` and a `CMakeLists.txt` at the game's root:

```toml
# wbe_project.toml
[project]
name = "my_game"
include_dirs = ["include"]   # public headers; reflected and added to the include path
source_dirs = ["src"]        # private headers here are reflected too
resource_dir = "res"         # laid out like the engine's res directory (res_chunks/, assets/, config/)
```

```cmake
# CMakeLists.txt, added by the engine's CMakeLists.txt
wbe_add_project_sources(src/my_component.cpp)   # code behind reflected types, compiled into the engine library
wbe_add_executable(my_game src/main.cpp)
```

```sh
python ./engine/build.py -t debug --project .
./build/debug/bin/my_game
```

The game's headers are reflected together with the engine's, so its components, render tasks, and serializables are
registered like the engine's own. Its resources are compiled into the same `res` directory; its shaders can include the
engine's shaders, and its scripts can `require` the engine's modules.

### Static model categories

Static models in `res/assets/models/models.json` use `source_files` to combine models into shared geometry.
The compiler emits one `<id>.mesh` resource with `opaque_instances`, `masked_instances`, and `double_sided_opaque_instances`
categories. Opaque glTF materials with `doubleSided: true` enter the third category. The deferred test draws this category
with its own pipeline, without face culling, and reverses back-face
lighting normals. See the [model compiler documentation](dependencies/wbe-utils-model-compiler/README.md) for the manifest contract.

## Contribution

### Use of AI

Use of AI assistants is allowed and encouraged for this project. At the start of every new AI session, please have the
agent read [AGENTS.md](./AGENTS.md) first. That file is a compact, high-density reference written
specifically for AI agents and covers the project's layered architecture, build workflow, test layout, memory model, and
naming rules.

After the AI finishes editing, **carefully review** every change and make sure you understand exactly what it did before
committing.
