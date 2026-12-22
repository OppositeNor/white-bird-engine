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
#include "function/rend_vk/rend_graph_sync_vk.hh"
#include "function/rend_vk/i_rend_task_vk.hh"
#include "generated/enum_reflection.gen.hh"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace WhiteBirdEngine {
namespace {

constexpr size_t QUEUE_COUNT = EnumReflection<QueueFamilyVK>::ENUMERATORS.size();

struct History {
    RGSubmissionVK writer;
    std::array<RGSubmissionVK, QUEUE_COUNT> readers{};
};

void add_dependency(RGTaskSyncVK& p_task, const RGSubmissionVK& p_source, RGBarrierVK& p_barrier) {
    if (p_source.submission_index == 0) {
        return;
    }
    if (p_source.queue_index == p_task.queue_index) {
        p_barrier.src_stage |= p_source.stage;
        p_barrier.src_access |= p_source.writes;
        return;
    }
    auto wait = std::ranges::find(p_task.waits, p_source.queue_index, &RGSubmissionVK::queue_index);
    if (wait == p_task.waits.end()) {
        p_task.waits.push_back({p_source.queue_index, p_source.submission_index, p_barrier.dst_stage});
    } else {
        wait->submission_index = std::max(wait->submission_index, p_source.submission_index);
        wait->stage |= p_barrier.dst_stage;
    }
}

} // namespace

size_t graph_queue_index(const RendContextVK& p_context, VkQueue p_queue) {
    std::array<VkQueue, QUEUE_COUNT> queues{};
    size_t count = 0;
    for (VkQueue queue : {p_context.graphics_queue, p_context.compute_queue_1, p_context.compute_queue_2}) {
        if (std::find(queues.begin(), queues.begin() + count, queue) == queues.begin() + count) {
            queues[count++] = queue;
        }
        if (queue == p_queue) {
            return count - 1;
        }
    }
    throw std::runtime_error("Unknown graph queue.");
}

void compile_graph_sync(RendAlloc* p_alloc, std::span<const RGSyncInputVK> p_tasks, RGFrameSyncVK& p_frame) {
    Map<std::string, History, RendAlloc> histories(p_alloc);
    p_frame.counts.assign(QUEUE_COUNT, 0);
    p_frame.waits.clear();
    for (const auto& input : p_tasks) {
        WBE_DEBUG_ASSERT(input.task != nullptr);
        auto& task = *input.task;
        if (task.queue_index >= QUEUE_COUNT) {
            throw std::runtime_error("Invalid graph queue index.");
        }
        task.submission_index = ++p_frame.counts[task.queue_index];
        task.barriers.clear();
        task.waits.clear();
        for (const auto& [id, access] : input.accesses) {
            auto& history = histories[id];
            RGBarrierVK barrier{.res_id = id, .dst_stage = access.stage, .dst_access = access.reads | access.writes};
            add_dependency(task, history.writer, barrier);
            if (access.writes != 0) {
                for (auto& reader : history.readers) {
                    add_dependency(task, reader, barrier);
                    reader = {};
                }
                history.writer = {task.queue_index, task.submission_index, access.stage, access.writes};
            } else {
                auto& reader = history.readers[task.queue_index];
                reader = {task.queue_index, task.submission_index, reader.stage | access.stage};
            }
            if (barrier.src_stage != 0) {
                task.barriers.push_back(std::move(barrier));
            }
        }
    }
    for (size_t q = 1; q < QUEUE_COUNT; ++q) {
        if (p_frame.counts[q] != 0) {
            p_frame.waits.push_back({q, p_frame.counts[q], VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT});
        }
    }
}

} // namespace WhiteBirdEngine
