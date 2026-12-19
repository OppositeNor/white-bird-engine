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
import os
from pathlib import Path
import subprocess
import tomllib
import traceback
from typing import Any
from build_script import on_build
import shutil
import build_config
from build_script.reflection.code_gen import GenFileInfo
import build_setup

windows_bash_executable: str | None = None

def _load_msvc_environment() -> None:
    """Load the Visual Studio x64 developer environment into this process on Windows.

    The CMake build uses MSVC with the Ninja generator, which needs cl.exe and the Windows SDK on PATH. Loading vcvars64
    from the latest Visual Studio installation makes `python build.py` work from an ordinary shell.

    :raises RuntimeError: If Visual Studio or its C++ toolchain cannot be found.
    """
    if os.name != "nt":
        return
    program_files = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
    vswhere = Path(program_files) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if not vswhere.is_file():
        raise RuntimeError("Failed to find vswhere.exe: install Visual Studio 2022 with the C++ workload.")
    result = subprocess.run(
        [str(vswhere), "-latest", "-prerelease", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
         "-property", "installationPath"],
        capture_output=True, text=True, check=False)
    installation_path = result.stdout.strip()
    if result.returncode != 0 or not installation_path:
        raise RuntimeError("Failed to locate a Visual Studio C++ toolchain.")
    vcvars_path = Path(installation_path) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
    if not vcvars_path.is_file():
        raise RuntimeError(f"Failed to find the Visual Studio developer environment: {vcvars_path}.")
    command = f'cmd.exe /d /s /c "chcp 65001>nul && call "{vcvars_path}" >nul && set"'
    environment = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace", check=False)
    if environment.returncode != 0 or "PATH=" not in environment.stdout:
        raise RuntimeError("Failed to load the Visual Studio developer environment.")
    for line in environment.stdout.splitlines():
        name, separator, value = line.partition("=")
        if name and separator:
            os.environ[name] = value

def _find_windows_bash() -> str:
    """Return a bash interpreter for Windows dependencies that generate files with a shell script.

    KTX runs its version script with bash. Windows ships a WSL launcher named bash that cannot run scripts without a
    distribution, so prefer a real Git Bash, MSYS2, or Cygwin installation.

    :raises RuntimeError: If no bash interpreter that reports a GNU bash version was found.
    """
    candidates: list[Path] = []
    for root in (os.environ.get("ProgramFiles", r"C:\Program Files"),
                 os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")):
        candidates.extend([Path(root) / "Git" / "bin" / "bash.exe", Path(root) / "Git" / "usr" / "bin" / "bash.exe"])
    local_app_data = os.environ.get("LOCALAPPDATA")
    if local_app_data:
        candidates.append(Path(local_app_data) / "Programs" / "Git" / "bin" / "bash.exe")
    candidates.extend([
        Path.home() / "scoop" / "apps" / "git" / "current" / "bin" / "bash.exe",
        Path.home() / "scoop" / "apps" / "git" / "current" / "usr" / "bin" / "bash.exe",
        Path.home() / "scoop" / "shims" / "bash.exe",
        Path(r"C:\msys64\usr\bin\bash.exe"),
        Path(r"C:\cygwin64\bin\bash.exe"),
    ])
    for path_entry in os.environ.get("PATH", "").split(os.pathsep):
        if path_entry and not path_entry.rstrip("\\/").lower().endswith(("system32", "windowsapps")):
            candidates.append(Path(path_entry) / "bash.exe")
    for candidate in candidates:
        if not candidate.is_file():
            continue
        result = subprocess.run([str(candidate), "--version"], capture_output=True, text=True, errors="replace",
                                check=False)
        if result.returncode == 0 and "GNU bash" in result.stdout:
            return str(candidate)
    raise RuntimeError("Failed to find bash for KTX: install Git for Windows with Git Bash or put bash on PATH.")

def _get_clang_resource_dir() -> str:
    """Return the resource directory of the system clang.

    The libclang Python package ships without clang's builtin headers (such as stddef.h). Without them the standard
    library fails to parse and every type that depends on it is reported as int.
    """
    result = subprocess.run(["clang", "-print-resource-dir"], capture_output=True, text=True, check=False)
    resource_dir = result.stdout.strip()
    if result.returncode != 0 or not os.path.isfile(os.path.join(resource_dir, "include", "stddef.h")):
        raise RuntimeError("Failed to locate clang's builtin headers for the metaparser: `clang -print-resource-dir` must name a "
                           "directory containing include/stddef.h.")
    return resource_dir

def _get_dependency_include_dirs(p_relative_dirs: list[str]) -> list[str]:
    """Resolve dependency include directories declared in build_config relative to the dependencies directory."""
    return [os.path.join(build_setup.dependencies_dir, relative_dir) for relative_dir in p_relative_dirs]

def _as_cmake_path(p_path: str) -> str:
    """Return a path in the forward-slash form CMake expects, since CMake strings interpret backslashes as escapes."""
    return Path(p_path).as_posix()

def _get_vulkan_include_dir() -> str | None:
    """Return the Vulkan SDK include directory, which is outside the vendored dependencies on Windows."""
    vulkan_sdk = os.environ.get("VULKAN_SDK")
    if not vulkan_sdk:
        return None
    for directory_name in ("Include", "include"):
        candidate = Path(vulkan_sdk) / directory_name
        if (candidate / "vulkan" / "vulkan.h").is_file():
            return str(candidate)
    return None

def _ensure_ktx_public_header() -> None:
    """Copy KTX's KHR/khr_df.h into generated includes.

    KTX.h includes KHR/khr_df.h. Dependencies/KTX-Software/external/dfdutils also contains an older Vulkan header that must
    not shadow the Vulkan SDK headers, so expose only the copied header, as the CMake build's ktx_public_include does.
    """
    source = Path(build_setup.dependencies_dir) / "KTX-Software" / "external" / "dfdutils" / "KHR" / "khr_df.h"
    if not source.is_file():
        raise RuntimeError(f"Failed to find the KTX dfdutils header: {source}.")
    destination = Path(build_setup.per_target_include_dir) / "KHR" / "khr_df.h"
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, destination)

_ensure_ktx_public_header()

# Every dependency include directory, declared once in build_config and shared with CMake.
metaparser_dependency_include_dirs: list[str] = _get_dependency_include_dirs(
    build_config.dependency_include_dirs + build_config.test_dependency_include_dirs)

metaparser_vulkan_include_dir = _get_vulkan_include_dir()
if os.name == "nt" and metaparser_vulkan_include_dir is None:
    raise RuntimeError("Failed to locate the Vulkan SDK headers for the metaparser: set VULKAN_SDK to the Vulkan SDK "
                       "installation directory.")

# Test include directories, mirroring tests/CMakeLists.txt and tests/executable/utilities/CMakeLists.txt.
metaparser_test_include_dirs: list[str] = [
    os.path.join(build_setup.root_dir, "tests", "unit"),
    os.path.join(build_setup.root_dir, "tests", "executable", "utilities"),
]

# Matches CMAKE_CXX_STANDARD.
metaparser_clang_args: list[str] = [
    "-std=c++23",
    "-resource-dir", _get_clang_resource_dir(),
    f"-I{build_setup.include_dir}",
    f"-I{build_setup.per_target_include_dir}",
    *[f"-I{include_dir}" for include_dir in metaparser_test_include_dirs],
    *[f"-I{include_dir}" for include_dir in (build_setup.project.include_dirs if build_setup.project is not None else [])],
    *[f"-isystem{include_dir}" for include_dir in metaparser_dependency_include_dirs],
    *([f"-isystem{metaparser_vulkan_include_dir}"] if metaparser_vulkan_include_dir is not None else []),
    *(["-D_MT"] if os.name == "nt" else []),
    "-DWBE_REFLECTION_PARSER"
]

# HELPER FUNCTIONS
def _get_cmake_command_from_info(build_info: dict[str, Any]) -> list[str]:
    """Helper function which converts the build info to cmake command"""
    result: list[str] = ["cmake"]
    result.append("-B")
    result.append(_as_cmake_path(build_setup.build_dir))
    result.append(f"-DWBE_BINARY_DIR={_as_cmake_path(build_setup.binary_dir)}")
    result.append(f"-DWBE_BUILD_SHARED={"ON" if build_info["build-shared"] else "OFF"}")
    if build_info.get("generator") is not None:
        result.append("-G")
        result.append(build_info["generator"])
    result.append(f"-DCMAKE_BUILD_TYPE={build_info["cmake-build-type"]}")
    result.append(f"-DWBE_BUILD_TARGET={build_setup.args.target}")
    result.append(f"-DWBE_INCLUDE_DIR={_as_cmake_path(build_setup.include_dir)}")
    result.append(f"-DWBE_PER_TARGET_INCLUDE_DIR={_as_cmake_path(build_setup.per_target_include_dir)}")
    result.append(f"-DWBE_GENERATED_SOURCE_DIR={_as_cmake_path(build_setup.generated_source_dir)}")
    if build_setup.project is not None:
        result.append(f"-DWBE_PROJECT_DIR={_as_cmake_path(build_setup.project.root_dir)}")
        result.append(f"-DWBE_PROJECT_NAME={build_setup.project.name}")
        result.append(f"-DWBE_PROJECT_INCLUDE_DIRS={';'.join(_as_cmake_path(d) for d in build_setup.project.include_dirs)}")
    if build_info.get("cpp-compiler") is not None:
        result.append(f"-DCMAKE_CXX_COMPILER={build_info["cpp-compiler"]}")
    if build_info.get("c-compiler") is not None:
        result.append(f"-DCMAKE_C_COMPILER={build_info["c-compiler"]}")
    if build_info["generate-tests"]:
        result.append("-DWBE_MAKE_TEST=ON")
    else:
        result.append("-DWBE_MAKE_TEST=OFF")
    result.append(f"-DWBE_ENABLE_TSAN={"ON" if build_info.get("enable-tsan", False) else "OFF"}")
    # CMake lists are semicolon-separated; the arguments are passed without a shell, so no quoting is needed.
    result.append(
        f"-DWBE_DEPENDENCY_INCLUDE_DIRS={';'.join(_as_cmake_path(d) for d in _get_dependency_include_dirs(build_config.dependency_include_dirs))}")
    result.append(
        f"-DWBE_TEST_DEPENDENCY_INCLUDE_DIRS={';'.join(_as_cmake_path(d) for d in _get_dependency_include_dirs(build_config.test_dependency_include_dirs))}")
    if build_info.get("additional-cmake-args") is not None:
        result.append(build_info["additional-cmake-args"])
    if windows_bash_executable is not None:
        result.append(f"-DBASH_EXECUTABLE={Path(windows_bash_executable).as_posix()}")
    return result

def _configure_cmake(build_info: dict[str, Any]) -> None:
    # Configure from the engine's source tree regardless of the working directory; projects are added from it.
    result = subprocess.run(_get_cmake_command_from_info(build_info) + ["-S", _as_cmake_path(build_setup.root_dir)], check=False)
    if result.returncode != 0:
        raise RuntimeError("Failed to setup cmake build.")

def _build_cmake_target(target: str | None = None) -> None:
    build_command = ["cmake", "--build", _as_cmake_path(build_setup.build_dir)]
    if target is not None:
        build_command.extend(["--target", target])
    if os.cpu_count() is not None:
        build_command.extend(["-j", str(os.cpu_count())])
    result = subprocess.run(build_command, check=False)
    if result.returncode != 0:
        target_description = target if target is not None else "project"
        raise RuntimeError(f"Failed to build CMake target {target_description}.")

def _gather_license() -> None:
    # Get white bird engine license
    shutil.copyfile(os.path.join(build_setup.root_dir, "LICENSE"), os.path.join(build_setup.licenses_output_dir, "white-bird-engine_LICENSE"))
    # Get licenses from dependencies
    deps_dir = Path(build_setup.dependencies_dir).resolve()
    output_dir = Path(build_setup.licenses_output_dir).resolve()

    for subdir in deps_dir.iterdir():
        if subdir.is_dir():
            license_files = [p for p in subdir.iterdir() 
                             if p.is_file() and ("license" in p.name.lower() or
                                                 "copying" in p.name.lower() or
                                                 "authors" in p.name.lower() or
                                                 "patents" in p.name.lower())]
            if not license_files:
                print(f"Warning: No LICENSE found in {subdir}")
                continue
            for lf in license_files:
                target_name = f"{subdir.name}_{lf.name}"
                target_path = os.path.join(output_dir, target_name)
                shutil.copy2(lf, target_path)

            # Apache license requires to also include a NOTICE file if exists:
            notice_files = [p for p in subdir.iterdir()
                if p.is_file() and "notice" in p.name.lower()]
            if notice_files:
                for nf in notice_files:
                    target_name = f"{subdir.name}_{nf.name}"
                    target_path = os.path.join(output_dir, target_name)
                    shutil.copy2(nf, target_path)

def _gather_gen_info_files() -> list[str]:
    """Return the generate.toml files of the build: the engine's, without its tests' when tests are not built, and the
    project's."""
    gen_info_files = build_config.gen_info_files
    if not build_setup.build_target["generate-tests"]:
        test_dir = Path(build_setup.test_dir)
        gen_info_files = [gen_info_file for gen_info_file in gen_info_files if not Path(gen_info_file).is_relative_to(test_dir)]
    if build_setup.project is not None:
        gen_info_files = gen_info_files + build_setup.project.gen_info_files
    return gen_info_files

def _gather_gen_infos() -> list[GenFileInfo]:
    gen_infos: list[GenFileInfo] = []
    for gen_info_file in _gather_gen_info_files():
        with open(gen_info_file, "rb") as f:
            data = tomllib.load(f)
        file_infos = [GenFileInfo(**info) for info in data["generate"]]
        for file_info in file_infos:
            if not file_info.out_dir:
                file_info.out_dir = os.path.dirname(gen_info_file)
        gen_infos.extend(file_infos)
    return gen_infos

# ENTRY
if __name__ == "__main__":
    # Gather sources for reflection
    try:
        _load_msvc_environment()
        if os.name == "nt":
            windows_bash_executable = _find_windows_bash()
            os.environ["PATH"] = str(Path(windows_bash_executable).parent) + os.pathsep + os.environ["PATH"]
        print(f"WBEBuilder: Building target: {build_setup.args.target}.")
        print("WBEBuilder: Building dependencies...")
        build_setup.build_dependencies.compile()
        print("WBEBuilder: Gathering sources...")
        if build_setup.build_target["generate-tests"]:
            headers = build_config.project_headers
        else:
            headers = build_config.project_headers_exclude_tests
        if build_setup.project is not None:
            print(f"WBEBuilder: Building project {build_setup.project.name} at {build_setup.project.root_dir}.")
            headers = headers + build_setup.project.get_headers()
        print("WBEBuilder: Gathering generate.toml...")
        gen_infos = _gather_gen_infos()

        # Run reflection script. It runs before the ACP, which type-checks Teal scripts against the generated declarations.
        print("WBEBuilder: Running reflections...")
        on_build.reflect(metaparser_clang_args, build_setup.metadata_path, build_setup.metadata_cache_dir, headers, gen_infos)

        build_setup.setup_acp_compilers()
        print("WBEBuilder: Running asset conditioning pipeline...")
        build_setup.acp.process_resources()
        if build_setup.build_target["generate-tests"]:
            print("WBEBuilder: Running asset conditioning pipeline with test resources...")
            build_setup.test_env_acp.process_resources()
        if build_setup.project_acp is not None:
            print("WBEBuilder: Running asset conditioning pipeline with project resources...")
            build_setup.project_acp.process_resources()
        print("WBEBuilder: Gathering licenses...")
        _gather_license()

        # Build project with CMake
        print("WBEBuilder: Running cmake...")
        _configure_cmake(build_setup.build_target)
        _build_cmake_target()

        # Keep compile database available in both conventional locations used by tooling.
        compile_commands_path = os.path.join(build_setup.build_dir, "compile_commands.json")
        shutil.copy(compile_commands_path, build_setup.build_root_dir)
        shutil.copy(compile_commands_path, os.path.join(build_setup.project_dir, "compile_commands.json"))
        print("WBEBuilder: Finished!")

    except Exception as e:
        print("Build failed! Message:", e)
        traceback.print_exc()
        exit(-1)
