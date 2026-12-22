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
#ifndef WBE_FILE_QUEUE_VK_HH
#define WBE_FILE_QUEUE_VK_HH

#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {

class CommandBufferVK;
class ROFenseVK;

/**
 * @class QueueVK
 * @brief Borrows a physical Vulkan queue. The rendering thread serializes submissions.
 * Copies and moves refer to the same device-owned queue.
 */
class QueueVK {
public:
    /**
     * @brief Bind to a queue for the lifetime of the device.
     * @param p_queue Queue borrowed from the renderer.
     * @throws std::invalid_argument if the queue is null.
     */
    explicit QueueVK(VkQueue p_queue);

    /**
     * @brief Submit one finished recording with all accumulated waits and signals.
     * @param p_command_buffer Recording from a compatible pool. Keep it alive until execution completes.
     * @param p_fence Optional unsignaled fence. Keep it alive until the submission completes.
     * @throws std::logic_error if the recording is unfinished, moved or already submitted.
     * @throws std::runtime_error if Vulkan rejects the submission.
     */
    void submit(CommandBufferVK& p_command_buffer, const ROFenseVK* p_fence = nullptr) const;

private:
    VkQueue queue;
};

} // namespace WhiteBirdEngine

#endif
