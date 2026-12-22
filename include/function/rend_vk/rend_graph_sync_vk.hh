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
#ifndef WBE_FILE_REND_GRAPH_SYNC_VK_HH
#define WBE_FILE_REND_GRAPH_SYNC_VK_HH

#include "function/rend_vk/rend_context_vk.hh"
#include <span>

namespace WhiteBirdEngine {

struct RGBarrierVK {
    std::string res_id;
    VkPipelineStageFlags2 src_stage = 0;
    VkAccessFlags2 src_access = 0;
    VkPipelineStageFlags2 dst_stage = 0;
    VkAccessFlags2 dst_access = 0;
};

struct RGSubmissionVK {
    size_t queue_index = 0;
    uint64_t submission_index = 0;
    VkPipelineStageFlags2 stage = 0;
    VkAccessFlags2 writes = 0;
};

struct RGAccessVK {
    VkPipelineStageFlags2 stage = 0;
    VkAccessFlags2 reads = 0;
    VkAccessFlags2 writes = 0;
};

// Inputs are merged by resource identity within each task. No device or Vulkan calls are needed.
struct RGTaskSyncVK {
    explicit RGTaskSyncVK(RendAlloc* p_alloc) : barriers(p_alloc), waits(p_alloc) {}
    size_t queue_index = 0;
    uint64_t submission_index = 0;
    Vector<RGBarrierVK, RendAlloc> barriers;
    Vector<RGSubmissionVK, RendAlloc> waits;
};

struct RGSyncInputVK {
    RGTaskSyncVK* task;
    Map<std::string, RGAccessVK, RendAlloc> accesses;
};

// Queue zero is graphics. Frame completion waits for the last signal on every other active queue.
struct RGFrameSyncVK {
    explicit RGFrameSyncVK(RendAlloc* p_alloc) : counts(p_alloc), waits(p_alloc) {}
    Vector<uint64_t, RendAlloc> counts;
    Vector<RGSubmissionVK, RendAlloc> waits;
};

void compile_graph_sync(RendAlloc* p_alloc, std::span<const RGSyncInputVK> p_tasks, RGFrameSyncVK& p_frame);
size_t graph_queue_index(const RendContextVK& p_context, VkQueue p_queue);

} // namespace WhiteBirdEngine

#endif
