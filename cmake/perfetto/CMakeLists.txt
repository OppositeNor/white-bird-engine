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

# Builds the vendored Perfetto SDK amalgamation (dependencies/perfetto). Add this directory before the engine's warning
# flags, since the subdirectory keeps the CMAKE_CXX_FLAGS it was added with.
find_package(Threads REQUIRED)

# The SDK headers, included as system headers so that their warnings do not fail the engine's -Werror builds.
add_library(wbe_perfetto_headers INTERFACE)
target_include_directories(wbe_perfetto_headers SYSTEM INTERFACE
    ${PROJECT_SOURCE_DIR}/dependencies/perfetto
)

# The SDK implementation. Link it into exactly one library, so that Perfetto's global state exists once.
add_library(wbe_perfetto STATIC
    ${PROJECT_SOURCE_DIR}/dependencies/perfetto/perfetto.cc
)
if (MSVC)
    target_compile_options(wbe_perfetto PRIVATE /bigobj)
endif()
target_link_libraries(wbe_perfetto PUBLIC
    wbe_perfetto_headers
    Threads::Threads
)
if (WIN32)
    target_link_libraries(wbe_perfetto PUBLIC ws2_32)
endif()
