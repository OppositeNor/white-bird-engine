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
#include "function/rend_vk/queue_timeline_vk.hh"
#include "function/rend_vk/rend_context_vk.hh"
#include "function/rend_vk/rend_graph_sync_vk.hh"
#include "function/rend_vk/rg_resource_history_vk.hh"
#include "function/render/rend_defs.hh"
#include "utils/defs.hh"
#include <array>
#include <cstdint>
#include <gtest/gtest.h>
#include <vulkan/vulkan_core.h>

using namespace WhiteBirdEngine;

TEST(WBERendGraphSync, ReadersAccumulateUntilWriteAndWaitsMergeByQueue) {
    constexpr auto COMPUTE = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    constexpr auto TRANSFER = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    const RGAccessVK write{.stage = COMPUTE, .reads = 0, .writes = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
    const RGAccessVK read{.stage = COMPUTE, .reads = VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
    const RGAccessVK copy{.stage = TRANSFER, .reads = VK_ACCESS_2_TRANSFER_READ_BIT};
    const RGAccessVK update{.stage = COMPUTE, .reads = VK_ACCESS_2_SHADER_STORAGE_READ_BIT, .writes = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
    RGResourceHistoryVK first, second;
    first.record(0, 8, write);
    second.record(0, 8, write);
    first.record(0, 9, read);
    RGQueueWaitsVK waits{};
    auto barrier = first.dependencies(0, copy, waits);
    EXPECT_EQ(barrier.srcStageMask, COMPUTE);
    EXPECT_EQ(barrier.dstAccessMask, VK_ACCESS_2_TRANSFER_READ_BIT);
    first.record(0, 10, copy);

    // A second queue can read alongside both readers, waiting only for the original writer.
    EXPECT_EQ(first.dependencies(1, read, waits).srcStageMask, 0U);
    EXPECT_EQ(waits[0].value, 8U);
    first.record(1, 5, read);
    waits = {};
    EXPECT_EQ(first.dependencies(2, update, waits).srcStageMask, 0U);
    second.dependencies(2, {.stage = TRANSFER, .reads = 0, .writes = VK_ACCESS_2_TRANSFER_WRITE_BIT}, waits);
    EXPECT_EQ(waits[0].value, 10U);
    EXPECT_EQ(waits[0].stage, COMPUTE | TRANSFER);
    EXPECT_EQ(waits[1].value, 5U);
    EXPECT_EQ(waits[2].value, 0U);

    waits = {};
    barrier = first.dependencies(0, update, waits);
    EXPECT_EQ(barrier.srcStageMask, COMPUTE | TRANSFER);
    EXPECT_EQ(barrier.srcAccessMask, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    EXPECT_EQ(barrier.dstAccessMask, update.reads | update.writes);
    EXPECT_EQ(waits[0].value, 0U);
    EXPECT_EQ(waits[1].value, 5U);
    first.record(0, 11, update);
    waits = {};
    first.dependencies(2, write, waits);
    EXPECT_EQ(waits[0].value, 11U);
    EXPECT_EQ(waits[1].value, 0U);
}

TEST(WBERendGraphSync, IndependentReadersOrderTheNextWriteWithoutAPriorWriter) {
    RGResourceHistoryVK history;
    RGQueueWaitsVK waits{};
    const RGAccessVK read{.stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .reads = VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
    const RGAccessVK write{.stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT, .reads = 0, .writes = VK_ACCESS_2_TRANSFER_WRITE_BIT};
    history.record(0, 6, read);
    EXPECT_EQ(history.dependencies(1, read, waits).srcStageMask, 0U);
    EXPECT_EQ(waits[0].value, 0U);
    history.record(1, 9, read);
    const auto barrier = history.dependencies(0, write, waits);
    EXPECT_EQ(barrier.srcStageMask, read.stage);
    EXPECT_EQ(barrier.srcAccessMask, VK_ACCESS_2_NONE);
    EXPECT_EQ(waits[1].value, 9U);
    EXPECT_EQ(waits[1].stage, write.stage);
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
    EXPECT_EQ(timeline.reserve(), 1U);
    EXPECT_EQ(timeline.reserve(), 2U);
}

TEST(WBERendGraphSync, FrameCompletionJoinsTrailingAndIndependentQueuesAcrossRebuilds) {
    std::array<QueueTimelineVK, MAX_GRAPH_QUEUES> timelines{};
    RGResourceHistoryVK color;
    RGQueueWaitsVK completion{};
    const auto draw = timelines[0].reserve();
    color.record(0, draw, {.stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .reads = 0, .writes = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT});
    add_completion_wait(completion, 0, draw);
    add_completion_wait(completion, 1, timelines[1].reserve());
    add_completion_wait(completion, 2, timelines[2].reserve());

    RGQueueWaitsVK waits{};
    color.dependencies(1, {.stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .reads = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT}, waits);
    EXPECT_EQ(waits[0].value, draw);
    add_completion_wait(completion, 1, timelines[1].reserve());
    EXPECT_EQ(completion[0].value, 0U);
    EXPECT_EQ(completion[1].value, 2U);
    EXPECT_EQ(completion[1].stage, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    EXPECT_EQ(completion[2].value, 1U);

    // The next execution uses only one compute queue and keeps its absolute signal sequence.
    completion = {};
    add_completion_wait(completion, 1, timelines[1].reserve());
    EXPECT_EQ(completion[1].value, 3U);
    EXPECT_EQ(completion[2].value, 0U);
}
