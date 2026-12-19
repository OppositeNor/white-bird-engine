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
#include <cstdlib>
#include <unistd.h>

namespace WhiteBirdEngine {

PIDType OS::get_pid() {
    return getpid();
}

void* OS::aligned_alloc(size_t p_size, size_t p_alignment) {
    return std::aligned_alloc(p_alignment, p_size);
}

void OS::aligned_free(void* p_memory) {
    std::free(p_memory);
}

} // namespace WhiteBirdEngine
