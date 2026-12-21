# Copyright 2025 OppositeNor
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
from __future__ import annotations

import os
from pathlib import Path
import subprocess
from typing import Any

from build_script.build_dependency.build_dependency import BuildDependency


# Includes the descriptor-heap ConstantBuffer access-chain fix for shader-slang/slang#13022.
SLANG_COMMIT = "9962e07644286f2317a8f9c078225662d40b3394"


def get_slang_source_dir(p_build_root_dir: Path) -> Path:
    """Return the checkout containing the public and prelude headers."""
    return p_build_root_dir / "slang" / "src"


def get_slang_dir(p_build_root_dir: Path) -> Path:
    """Return the shared Slang SDK built for both ACP and slangpy."""
    return p_build_root_dir / "slang" / "cmake" / "Release"


class BuildDependencySlang(BuildDependency):
    """Build the pinned Slang compiler and its SPIR-V support libraries."""

    def __init__(self, p_build_root_dir: Path, p_build_info: dict[str, Any]) -> None:
        self._source_dir = get_slang_source_dir(p_build_root_dir)
        self._build_dir = get_slang_dir(p_build_root_dir).parent
        self._build_info = p_build_info

    def get_name(self) -> str:
        return f"Slang {SLANG_COMMIT}"

    def _prepare_source(self) -> None:
        if not (self._source_dir / ".git").is_dir():
            subprocess.run(["git", "clone", "--no-checkout", "https://github.com/shader-slang/slang.git",
                self._source_dir], check=True)
        git = ["git", "-C", str(self._source_dir)]
        if subprocess.run([*git, "cat-file", "-e", SLANG_COMMIT], check=False).returncode != 0:
            subprocess.run([*git, "fetch", "origin", SLANG_COMMIT], check=True)
        subprocess.run([*git, "checkout", "--quiet", "--detach", SLANG_COMMIT], check=True)
        subprocess.run([*git, "submodule", "update", "--init", "--recursive", "--depth", "1"], check=True)

    def compile(self) -> None:
        self._prepare_source()
        generator = self._build_info.get("generator")
        self._discard_cmake_cache_on_generator_change(self._build_dir, generator)
        configure = [
            "cmake", "-S", self._source_dir, "-B", self._build_dir,
            "-DCMAKE_BUILD_TYPE=Release",
            # Recompute the versioned library names when the pinned commit changes.
            "-USLANG_VERSION_FULL", "-USLANG_VERSION_NUMERIC",
            f"-DCMAKE_C_COMPILER={self._build_info['c-compiler']}",
            f"-DCMAKE_CXX_COMPILER={self._build_info['cpp-compiler']}",
            "-DSLANG_ENABLE_TESTS=OFF", "-DSLANG_ENABLE_EXAMPLES=OFF", "-DSLANG_ENABLE_GFX=OFF",
            "-DSLANG_ENABLE_SLANG_RHI=OFF", "-DSLANG_ENABLE_DXIL=OFF", "-DSLANG_SLANG_LLVM_FLAVOR=DISABLE",
        ]
        if generator is not None:
            configure.extend(["-G", generator])
        if os.name == "nt":
            # Slang's sources contain non-ASCII characters that MSVC rejects under some system code pages.
            configure.extend(["-DCMAKE_C_FLAGS=/utf-8", "-DCMAKE_CXX_FLAGS=/utf-8"])
        subprocess.run(configure, check=True)
        subprocess.run(["cmake", "--build", self._build_dir, "--config", "Release",
            "--target", "slangc", "slang-glslang", "slang-glsl-module", "-j", str(os.cpu_count() or 1)], check=True)
