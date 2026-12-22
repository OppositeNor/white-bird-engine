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
#ifndef WBE_FILE_BINARY_SEMAPHORE_VK_HH
#define WBE_FILE_BINARY_SEMAPHORE_VK_HH

#include "function/rend_vk/semaphore_vk.hh"

namespace WhiteBirdEngine {

/**
 * @class BinarySemaphoreVK
 * @brief Provides a single signal consumed by one wait for swap-chain acquisition or presentation.
 */
class BinarySemaphoreVK final : public SemaphoreVK {
public:
    /**
     * @brief Create an unsignaled binary semaphore.
     * @param p_rend_data Context that must outlive the semaphore and deferred destruction.
     * @throws std::invalid_argument if the context or device is null.
     * @throws std::runtime_error if Vulkan cannot create the semaphore.
     */
    explicit BinarySemaphoreVK(const RendContextVK* p_rend_data);

    /**
     * @brief Defer native destruction through the renderer after the last use of the binary signal.
     */
    virtual ~BinarySemaphoreVK() override = default;
};

} // namespace WhiteBirdEngine

#endif
