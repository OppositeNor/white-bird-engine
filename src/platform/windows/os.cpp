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

#include "platform/os/os.hh"
#include <malloc.h>
#include <windows.h>

namespace WhiteBirdEngine {

PIDType OS::get_pid() {
    return GetCurrentProcessId();
}

void* OS::aligned_alloc(size_t p_alignment, size_t p_size) {
    return ::_aligned_malloc(p_size, p_alignment); // NOLINT
}

void OS::aligned_free(void* p_memory) {
    ::_aligned_free(p_memory); // NOLINT
}

} // namespace WhiteBirdEngine
