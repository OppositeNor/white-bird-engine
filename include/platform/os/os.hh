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
#ifndef WBE_FILE_OS_HH
#define WBE_FILE_OS_HH

#include <cstddef>
#if defined(_WIN32)
using PIDType = unsigned long;
#elif defined(__unix__)
#include <unistd.h>
#endif

namespace WhiteBirdEngine {

#if defined(__unix__)
using PIDType = pid_t;
#else
#error "PID type not declared"
#endif
/**
 * @class OS
 * @brief Interface to operating system utilities.
 *
 */
class OS {
public:
    OS() = delete;

    static PIDType get_pid();

    /**
     * @brief Allocate memory with the requested alignment.
     *
     * @param p_alignment The alignment, a power of two.
     * @param p_size The allocation size in bytes.
     * @return The allocated memory, or nullptr if the allocation failed.
     */
    static void* aligned_alloc(size_t p_alignment, size_t p_size);

    /**
     * @brief Free memory allocated by aligned_alloc().
     *
     * @param p_memory The memory to free.
     */
    static void aligned_free(void* p_memory);
};

} // namespace WhiteBirdEngine

#endif
