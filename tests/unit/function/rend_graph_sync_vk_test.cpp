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
#include "function/rend_vk/semaphore_vk.hh"
#include <array>
#include <gtest/gtest.h>

using namespace WhiteBirdEngine;

TEST(WBERendGraphSync, ReadersAccumulateUntilWriteAndWaitsMergeByQueue) {
    RendAlloc alloc(WBE_KI_B(64));
    RGFrameSyncVK frame(&alloc);
    RGTaskSyncVK writer(&alloc), reader(&alloc), second(&alloc), remote(&alloc), overwrite(&alloc);
    remote.queue_index = 1;
    overwrite.queue_index = 2;
    Vector<RGSyncInputVK, RendAlloc> tasks(&alloc);
    for (auto* task : {&writer, &reader, &second, &remote, &overwrite}) {
        tasks.push_back({task, Map<std::string, RGAccessVK, RendAlloc>(&alloc)});
    }
    constexpr auto compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    constexpr auto transfer = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    tasks[0].accesses["a"] = {compute, 0, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
    tasks[0].accesses["b"] = tasks[0].accesses["a"];
    tasks[1].accesses["a"] = {compute, VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
    tasks[2].accesses["a"] = {transfer, VK_ACCESS_2_TRANSFER_READ_BIT};
    tasks[3].accesses["a"] = tasks[1].accesses["a"];
    tasks[4].accesses["a"] = {compute, VK_ACCESS_2_SHADER_STORAGE_READ_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
    tasks[4].accesses["b"] = {transfer, 0, VK_ACCESS_2_TRANSFER_WRITE_BIT};
    compile_graph_sync(&alloc, tasks, frame);
    EXPECT_EQ(writer.submission_index, 1U);
    ASSERT_EQ(second.barriers.size(), 1U);
    EXPECT_EQ(second.barriers.front().src_stage, compute);
    ASSERT_EQ(remote.waits.size(), 1U);
    EXPECT_EQ(remote.waits.front().submission_index, 1U);
    ASSERT_EQ(overwrite.waits.size(), 2U);
    EXPECT_EQ(overwrite.waits[0].submission_index, 3U);
    EXPECT_EQ(overwrite.waits[0].stage, compute | transfer);
    EXPECT_EQ(overwrite.waits[1].queue_index, 1U);
    overwrite.queue_index = 0;
    compile_graph_sync(&alloc, tasks, frame);
    ASSERT_EQ(overwrite.barriers.size(), 2U);
    EXPECT_EQ(overwrite.barriers.front().src_stage, compute | transfer);
    EXPECT_EQ(overwrite.barriers.front().src_access, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    EXPECT_EQ(overwrite.waits.size(), 1U);
    EXPECT_EQ(frame.counts[0], 4U);
    EXPECT_EQ(frame.counts[2], 0U);
}

TEST(WBERendGraphSync, PhysicalQueueAliasesShareMonotonicReservations) {
    RendAlloc alloc(WBE_KI_B(64));
    RendContextVK context(&alloc);
    context.graphics_queue = reinterpret_cast<VkQueue>(uintptr_t{1});
    context.compute_queue_1 = context.graphics_queue;
    context.compute_queue_2 = reinterpret_cast<VkQueue>(uintptr_t{2});
    EXPECT_EQ(graph_queue_index(context, context.compute_queue_1), 0U);
    EXPECT_EQ(graph_queue_index(context, context.compute_queue_2), 1U);
    QueueTimelineVK timeline{};
    EXPECT_EQ(timeline.reserve(3), 0U);
    EXPECT_EQ(timeline.reserve(1), 3U);
    EXPECT_EQ(timeline.reserve(3), 4U);
}

TEST(WBERendGraphSync, FrameCompletionJoinsTrailingAndIndependentQueuesAcrossRebuilds) {
    RendAlloc alloc(WBE_KI_B(64));
    RGFrameSyncVK frame(&alloc);
    RGTaskSyncVK draw(&alloc), compute(&alloc), last(&alloc), independent(&alloc);
    compute.queue_index = 1;
    last.queue_index = 1;
    independent.queue_index = 2;
    Vector<RGSyncInputVK, RendAlloc> tasks(&alloc);
    for (auto* task : {&draw, &compute, &independent, &last}) {
        tasks.push_back({task, Map<std::string, RGAccessVK, RendAlloc>(&alloc)});
    }
    tasks.front().accesses["color"] = {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    tasks.back().accesses["color"] = {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
    compile_graph_sync(&alloc, tasks, frame);
    ASSERT_EQ(last.waits.size(), 1U);
    EXPECT_EQ(last.waits.front().queue_index, 0U);
    ASSERT_EQ(frame.waits.size(), 2U);
    EXPECT_EQ(frame.waits[0].queue_index, 1U);
    EXPECT_EQ(frame.waits[0].submission_index, 2U);
    EXPECT_EQ(frame.waits[0].stage, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    EXPECT_EQ(frame.waits[1].queue_index, 2U);
    EXPECT_EQ(frame.waits[1].submission_index, 1U);
    QueueTimelineVK timeline{};
    EXPECT_EQ(timeline.reserve(frame.counts[1]) + frame.waits[0].submission_index, 2U);
    EXPECT_EQ(timeline.reserve(frame.counts[1]) + frame.waits[0].submission_index, 4U);
    tasks.pop_back();
    tasks.pop_back();
    compile_graph_sync(&alloc, tasks, frame);
    ASSERT_EQ(frame.waits.size(), 1U);
    EXPECT_EQ(timeline.reserve(frame.counts[1]) + frame.waits[0].submission_index, 5U);
}
