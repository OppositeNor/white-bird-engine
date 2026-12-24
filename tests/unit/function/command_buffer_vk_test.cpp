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
#include "core/alloc/i_alloc.hh"
#include "core/memory/reference_strong.hh"
#include "core/memory/reference_weak.hh"
#include "function/rend_vk/barrier_vk.hh"
#include "function/rend_vk/binary_semaphore_vk.hh"
#include "function/rend_vk/command_buffer_vk.hh"
#include "function/rend_vk/command_pool_vk.hh"
#include "function/rend_vk/queue_vk.hh"
#include "function/rend_vk/rend_context_vk.hh"
#include "function/rend_vk/ro_fense_vk.hh"
#include "function/rend_vk/ro_image_vk.hh"
#include "function/rend_vk/timeline_semaphore_vk.hh"
#include "function/render/rend_defs.hh"
#include "utils/defs.hh"
#include <cstdint>
#include <gtest/gtest.h>
#include <stdexcept>
#include <utility>
#include <vector>
#include <vulkan/vulkan_core.h>

namespace WhiteBirdEngine {
namespace {

/**
 * @class WBECommandBufferVKTest
 * @brief Exercises command submission on a headless Vulkan device with timeline and synchronization2 support.
 */
class WBECommandBufferVKTest : public ::testing::Test {
protected:
    /**
     * @brief Allocator that outlives all resources created by the fixture.
     */
    RendAlloc alloc{WBE_KI_B(128)};
    /**
     * @brief Device context with immediate cleanup after the test waits for completion.
     */
    RendContextVK context{&alloc};
    /**
     * @brief Vulkan instance owned by the fixture until device teardown.
     */
    VkInstance instance = VK_NULL_HANDLE;
    /**
     * @brief Graphics pool shared with each test command buffer.
     */
    Ref<CommandPoolVK> pool;

    /**
     * @brief Create a headless graphics queue or skip the test when the required Vulkan features are unavailable.
     */
    virtual void SetUp() override {
        VkApplicationInfo application{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3};
        VkInstanceCreateInfo instance_info{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &application};
        const auto result = vkCreateInstance(&instance_info, nullptr, &instance);
        if (result == VK_ERROR_INCOMPATIBLE_DRIVER) {
            GTEST_SKIP() << "No Vulkan 1.3 driver.";
        }
        ASSERT_EQ(result, VK_SUCCESS);
        uint32_t count = 0;
        ASSERT_EQ(vkEnumeratePhysicalDevices(instance, &count, nullptr), VK_SUCCESS);
        std::vector<VkPhysicalDevice> devices(count);
        ASSERT_EQ(vkEnumeratePhysicalDevices(instance, &count, devices.data()), VK_SUCCESS);
        for (auto* device : devices) {
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(device, &properties);
            if (properties.apiVersion < VK_API_VERSION_1_3) {
                continue;
            }
            VkPhysicalDeviceSynchronization2Features sync{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES};
            VkPhysicalDeviceTimelineSemaphoreFeatures timeline{
                .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES, .pNext = &sync};
            VkPhysicalDeviceFeatures2 features{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &timeline};
            vkGetPhysicalDeviceFeatures2(device, &features);
            if (!sync.synchronization2 || !timeline.timelineSemaphore) {
                continue;
            }
            vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
            std::vector<VkQueueFamilyProperties> families(count);
            vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
            for (uint32_t i = 0; i < count; ++i) {
                if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0) {
                    continue;
                }
                const float priority = 1.0F;
                VkDeviceQueueCreateInfo queue_info{
                    .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = i, .queueCount = 1, .pQueuePriorities = &priority};
                VkDeviceCreateInfo device_info{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                    .pNext = &timeline,
                    .queueCreateInfoCount = 1,
                    .pQueueCreateInfos = &queue_info};
                ASSERT_EQ(vkCreateDevice(device, &device_info, nullptr, &context.logic_device), VK_SUCCESS);
                vkGetDeviceQueue(context.logic_device, i, 0, &context.graphics_queue);
                pool = CommandPoolVK::create(context, i);
                context.register_delayed_call = [](auto&& p_destroy, uint32_t) {
                    p_destroy();
                };
                return;
            }
        }
        GTEST_SKIP() << "No graphics queue supporting synchronization2 and timeline semaphores.";
    }

    /**
     * @brief Release the command pool before the device and destroy the instance last.
     */
    virtual void TearDown() override {
        if (context.logic_device != VK_NULL_HANDLE) {
            pool = MEM_NULL;
            vkDestroyDevice(context.logic_device, nullptr);
        }
        vkDestroyInstance(instance, nullptr);
    }
};

TEST_F(WBECommandBufferVKTest, MovedCommandBufferRetainsPoolUntilFreed) {
    RefWeak<CommandPoolVK> observer = pool;
    {
        CommandBufferVK original(&alloc, pool);
        pool = MEM_NULL;
        ASSERT_TRUE(observer.is_valid());
        CommandBufferVK moved(std::move(original));
        ASSERT_TRUE(observer.is_valid());
        moved.begin_record();
        moved.end_record();
    }
    EXPECT_FALSE(observer.is_valid());
}

TEST_F(WBECommandBufferVKTest, BinaryAndTimelineSemaphoresShareSubmissionOperations) {
    QueueVK queue(context.graphics_queue);
    CommandBufferVK producer(&alloc, pool), consumer(&alloc, pool);
    ROFenseVK fence(&context);
    BinarySemaphoreVK ready(&context);
    TimelineSemaphoreVK completed(&context);
    constexpr auto STAGE = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    EXPECT_TRUE(ready.binary());
    EXPECT_FALSE(completed.binary());
    EXPECT_EQ(completed.get_counter_value(), 0U);

    producer.begin_record();
    producer.signal_semaphore(ready, STAGE);
    producer.end_record();
    queue.submit(producer);

    consumer.begin_record();
    consumer.wait_semaphore(ready, STAGE);
    consumer.signal_semaphore(completed, STAGE, 7);
    consumer.end_record();
    queue.submit(consumer, &fence);
    fence.wait();
    EXPECT_EQ(completed.get_counter_value(), 7U);
}

TEST_F(WBECommandBufferVKTest, AccumulatesDependenciesAndResetsForReuse) {
    QueueVK queue(context.graphics_queue);
    CommandBufferVK command(&alloc, pool);
    pool = MEM_NULL;
    ROFenseVK fence(&context);
    TimelineSemaphoreVK first(&context), second(&context), gate(&context);
    constexpr auto STAGE = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    BarrierVK barrier(&alloc);
    barrier.add_memory(STAGE, VK_ACCESS_2_MEMORY_WRITE_BIT, STAGE, VK_ACCESS_2_MEMORY_READ_BIT);
    EXPECT_THROW(command.add_barrier(barrier), std::logic_error);
    EXPECT_THROW(queue.submit(command), std::logic_error);

    for (uint64_t value = 1; value <= 2; ++value) {
        command.begin_record();
        EXPECT_THROW(command.begin_record(), std::logic_error);
        // Block on each wait position in turn. The other semaphore has already reached its value.
        command.wait_semaphore(value == 1 ? gate : first, STAGE, value == 1 ? value : value - 1);
        command.wait_semaphore((value == 2 ? gate : second).get_submit_info(STAGE, value == 2 ? value : value - 1));
        command.add_barrier(barrier);
        command.signal_semaphore(first, STAGE, value);
        command.signal_semaphore(second.get_submit_info(STAGE, value));
        command.end_record();
        EXPECT_THROW(command.signal_semaphore(first, STAGE, value), std::logic_error);
        queue.submit(command, &fence);
        auto* const handle = fence.get_fence();
        EXPECT_EQ(vkWaitForFences(context.logic_device, 1, &handle, VK_TRUE, 1000000), VK_TIMEOUT);
        EXPECT_EQ(first.get_counter_value(), value - 1);
        EXPECT_EQ(second.get_counter_value(), value - 1);
        VkSemaphoreSignalInfo release{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO, .semaphore = gate.get_semaphore(), .value = value};
        ASSERT_EQ(vkSignalSemaphore(context.logic_device, &release), VK_SUCCESS);
        fence.wait();
        EXPECT_THROW(queue.submit(command), std::logic_error);
        for (auto* semaphore : {&first, &second}) {
            EXPECT_EQ(semaphore->get_counter_value(), value);
        }
        fence.reset();
    }
}

TEST_F(WBECommandBufferVKTest, CommitsResourceImageLayoutWhenBarrierIsRecorded) {
    CommandBufferVK command(&alloc, pool);
    VkImageCreateInfo create_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = VkExtent3D{.width = 1, .height = 1, .depth = 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
    };
    VkImage handle = VK_NULL_HANDLE;
    ASSERT_EQ(vkCreateImage(context.logic_device, &create_info, nullptr, &handle), VK_SUCCESS);
    Ref<ROImageVK> image = make_ref<ROImageVK>(&alloc, &context, handle, VK_IMAGE_LAYOUT_UNDEFINED);
    BarrierVK barrier(&alloc);
    barrier.add_image(image,
        VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
        VK_ACCESS_2_NONE,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_READ_BIT,
        VK_IMAGE_LAYOUT_GENERAL,
        VkImageSubresourceRange{
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .baseMipLevel = 0, .levelCount = 1, .baseArrayLayer = 0, .layerCount = 1});
    EXPECT_EQ(image->fields().image_layout, VK_IMAGE_LAYOUT_UNDEFINED);
    command.begin_record();
    command.add_barrier(barrier);
    EXPECT_EQ(image->fields().image_layout, VK_IMAGE_LAYOUT_GENERAL);
    command.end_record();
    image = MEM_NULL;
    vkDestroyImage(context.logic_device, handle, nullptr);
}

} // namespace
} // namespace WhiteBirdEngine
