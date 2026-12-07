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
#ifndef WBE_FILE_PROFILER_TEST_HH
#define WBE_FILE_PROFILER_TEST_HH

#include "core/profiling/profiler.hh"
#include "utils/defs.hh"

#if WBE_ENABLE_PROFILING

#include <chrono>
#include <cstdint>
#include <fstream>
#include <gtest/gtest.h>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "core/engine_core.hh"
#include "core/profiling/profiling_manager.hh"
#include "global/global.hh"
#include "platform/file_system/path.hh"
#include "test_global.hh"

namespace WBE = WhiteBirdEngine;

namespace WhiteBirdEngine {

/**
 * @struct TestTraceSlice
 * @brief A complete slice decoded from a Perfetto trace file.
 */
struct TestTraceSlice {
    /**
     * @brief The slice name.
     */
    std::string name;
    /**
     * @brief The slice's first category.
     */
    std::string category;
    /**
     * @brief The slice duration in nanoseconds.
     */
    uint64_t duration_ns = 0;
};

/**
 * @brief Decode the complete track event slices of a Perfetto trace file, in the order they end.
 *
 * @param p_trace_path The trace file.
 * @return The decoded slices.
 */
inline std::vector<TestTraceSlice> decode_test_trace_slices(const Path& p_trace_path) {
    namespace pbzero = perfetto::protos::pbzero;
    constexpr uint32_t CLOCK_ID_INCREMENTAL = 64;

    std::ifstream input(p_trace_path, std::ios::binary);
    const std::vector<char> trace_data{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};

    // Interned strings by (sequence, iid).
    std::map<std::pair<uint32_t, uint64_t>, std::string> event_names;
    std::map<std::pair<uint32_t, uint64_t>, std::string> event_categories;
    // Incremental clock value by sequence.
    std::map<uint32_t, uint64_t> sequence_times;
    struct OpenSlice {
        TestTraceSlice slice;
        uint64_t begin_ns = 0;
    };
    // Open slices by (sequence, track).
    std::map<std::pair<uint32_t, uint64_t>, std::vector<OpenSlice>> open_slices;
    std::vector<TestTraceSlice> result;

    pbzero::Trace_Decoder trace(reinterpret_cast<const uint8_t*>(trace_data.data()), trace_data.size());
    for (auto packet_iterator = trace.packet(); packet_iterator; ++packet_iterator) {
        pbzero::TracePacket_Decoder packet(*packet_iterator);
        const uint32_t sequence = packet.trusted_packet_sequence_id();
        if (packet.has_clock_snapshot()) {
            pbzero::ClockSnapshot_Decoder snapshot(packet.clock_snapshot());
            for (auto clock_iterator = snapshot.clocks(); clock_iterator; ++clock_iterator) {
                pbzero::ClockSnapshot_Clock_Decoder clock(*clock_iterator);
                if (clock.clock_id() == CLOCK_ID_INCREMENTAL) {
                    sequence_times[sequence] = clock.timestamp();
                }
            }
        }
        if (packet.has_interned_data()) {
            pbzero::InternedData_Decoder interned(packet.interned_data());
            for (auto name_iterator = interned.event_names(); name_iterator; ++name_iterator) {
                pbzero::EventName_Decoder event_name(*name_iterator);
                event_names[{sequence, event_name.iid()}] = event_name.name().ToStdString();
            }
            for (auto category_iterator = interned.event_categories(); category_iterator; ++category_iterator) {
                pbzero::EventCategory_Decoder event_category(*category_iterator);
                event_categories[{sequence, event_category.iid()}] = event_category.name().ToStdString();
            }
        }
        if (!packet.has_track_event()) {
            continue;
        }
        uint64_t timestamp = packet.timestamp();
        if (!packet.has_timestamp_clock_id() || packet.timestamp_clock_id() == CLOCK_ID_INCREMENTAL) {
            sequence_times[sequence] += timestamp;
            timestamp = sequence_times[sequence];
        }
        pbzero::TrackEvent_Decoder event(packet.track_event());
        const std::pair<uint32_t, uint64_t> track{sequence, event.has_track_uuid() ? event.track_uuid() : 0};
        if (event.type() == pbzero::TrackEvent_Type::TYPE_SLICE_BEGIN) {
            OpenSlice open_slice;
            open_slice.begin_ns = timestamp;
            open_slice.slice.name =
                event.has_name() ? event.name().ToStdString() : event_names[{sequence, event.name_iid()}];
            if (event.has_categories()) {
                open_slice.slice.category = (*event.categories()).ToStdString();
            } else if (event.has_category_iids()) {
                open_slice.slice.category = event_categories[{sequence, *event.category_iids()}];
            }
            open_slices[track].push_back(std::move(open_slice));
        } else if (event.type() == pbzero::TrackEvent_Type::TYPE_SLICE_END) {
            std::vector<OpenSlice>& stack = open_slices[track];
            if (stack.empty()) {
                continue;
            }
            OpenSlice open_slice = std::move(stack.back());
            stack.pop_back();
            open_slice.slice.duration_ns = timestamp - open_slice.begin_ns;
            result.push_back(std::move(open_slice.slice));
        }
    }
    return result;
}

/**
 * @brief Get the decoded slices of a name.
 *
 * @param p_slices The decoded slices.
 * @param p_name The slice name.
 * @return The slices named p_name, in order.
 */
inline std::vector<TestTraceSlice> filter_test_trace_slices(const std::vector<TestTraceSlice>& p_slices, const std::string& p_name) {
    std::vector<TestTraceSlice> result;
    for (const TestTraceSlice& slice : p_slices) {
        if (slice.name == p_name) {
            result.push_back(slice);
        }
    }
    return result;
}

} // namespace WhiteBirdEngine

TEST(WBEProfilerTest, RecordsSlices) {
    const WBE::Path trace_path = WBE::Path(testing::TempDir()) / "wbe_profiler_test.perfetto-trace";
    std::unique_ptr<WBE::Global> global = WBE::make_test_global({.profiling_trace_path = trace_path.string()});
    ASSERT_TRUE(global->engine_core->profiling_manager->is_tracing());
    ASSERT_EQ(global->engine_core->profiling_manager->get_trace_path(), trace_path);
    {
        WBE_START_PROFILE(WBE::PROFILE_CATEGORY_GLOBAL, "Test profile");
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    {
        WBE_START_PROFILE(WBE::PROFILE_CATEGORY_GLOBAL, "Test profile");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    global.reset();

    const std::vector<WBE::TestTraceSlice> slices =
        WBE::filter_test_trace_slices(WBE::decode_test_trace_slices(trace_path), "Test profile");
    ASSERT_EQ(slices.size(), 2);
    EXPECT_EQ(slices[0].category, WBE::PROFILE_CATEGORY_GLOBAL);
    EXPECT_EQ(slices[1].category, WBE::PROFILE_CATEGORY_GLOBAL);
    EXPECT_GE(slices[0].duration_ns, 499'900'000U);
    EXPECT_GE(slices[1].duration_ns, 99'000'000U);
    EXPECT_LT(slices[1].duration_ns, 499'900'000U);
}

TEST(WBEProfilerTest, SessionPerEngineCore) {
    const WBE::Path first_trace_path = WBE::Path(testing::TempDir()) / "wbe_profiler_test_first.perfetto-trace";
    const WBE::Path second_trace_path = WBE::Path(testing::TempDir()) / "wbe_profiler_test_second.perfetto-trace";
    {
        std::unique_ptr<WBE::Global> global = WBE::make_test_global({.profiling_trace_path = first_trace_path.string()});
        {
            WBE_START_PROFILE(WBE::PROFILE_CATEGORY_LOGIC, "First session");
        }
    }
    {
        std::unique_ptr<WBE::Global> global = WBE::make_test_global({.profiling_trace_path = second_trace_path.string()});
        {
            WBE_START_PROFILE(WBE::PROFILE_CATEGORY_RENDER, "Second session");
        }
    }

    const std::vector<WBE::TestTraceSlice> first_slices = WBE::decode_test_trace_slices(first_trace_path);
    const std::vector<WBE::TestTraceSlice> second_slices = WBE::decode_test_trace_slices(second_trace_path);
    const std::vector<WBE::TestTraceSlice> first_named = WBE::filter_test_trace_slices(first_slices, "First session");
    ASSERT_EQ(first_named.size(), 1);
    EXPECT_EQ(first_named[0].category, WBE::PROFILE_CATEGORY_LOGIC);
    EXPECT_TRUE(WBE::filter_test_trace_slices(first_slices, "Second session").empty());
    const std::vector<WBE::TestTraceSlice> second_named = WBE::filter_test_trace_slices(second_slices, "Second session");
    ASSERT_EQ(second_named.size(), 1);
    EXPECT_EQ(second_named[0].category, WBE::PROFILE_CATEGORY_RENDER);
    EXPECT_TRUE(WBE::filter_test_trace_slices(second_slices, "First session").empty());
}

TEST(WBEProfilerTest, DisabledWithoutPath) {
    std::unique_ptr<WBE::Global> global = WBE::make_test_global();
    EXPECT_FALSE(global->engine_core->profiling_manager->is_tracing());
    EXPECT_TRUE(global->engine_core->profiling_manager->get_trace_path().empty());
    {
        WBE_START_PROFILE(WBE::PROFILE_CATEGORY_GLOBAL, "Untraced profile");
    }
}

#endif

#endif
