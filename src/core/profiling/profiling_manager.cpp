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
#include "core/profiling/profiling_manager.hh"
#include "core/engine_config/engine_config_options.hh"
#include "core/logging/log.hh"
#include "core/profiling/profiler.hh"
#include "platform/file_system/file_system.hh"
#include "platform/file_system/path.hh"
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <memory>
#include <stdexcept>
#include <vector>

#if WBE_ENABLE_PROFILING
#include <mutex>
#endif

namespace WhiteBirdEngine {

namespace {

#if WBE_ENABLE_PROFILING
// Perfetto cannot be initialized twice in a process, while tests construct many engine cores.
std::once_flag perfetto_init_flag; // NOLINT

void init_perfetto() {
    std::call_once(perfetto_init_flag, [] {
        if (!perfetto::Tracing::IsInitialized()) {
            perfetto::TracingInitArgs init_args;
            init_args.backends = perfetto::kInProcessBackend;
            perfetto::Tracing::Initialize(init_args);
        }
        WhiteBirdEngine::TrackEvent::Register();
    });
}

void write_trace(perfetto::TracingSession& p_session, const Path& p_trace_path) {
    WhiteBirdEngine::TrackEvent::Flush();
    p_session.StopBlocking();
    std::vector<char> trace_data = p_session.ReadTraceBlocking();
    std::ofstream output(p_trace_path, std::ios::binary | std::ios::trunc);
    output.write(trace_data.data(), static_cast<std::streamsize>(trace_data.size()));
    output.close();
    if (!output) {
        throw std::runtime_error(std::format("Failed to write Perfetto trace: {}.", p_trace_path.generic_string()));
    }
    stdout_log(WBE_CHANNEL_GLOBAL)->message(std::format("Perfetto trace written to {}.", p_trace_path.generic_string()));
}
#endif

} // namespace

ProfilingManager::ProfilingManager(const EngineConfigOptions& p_config_options) {
    if (p_config_options.profiling_trace_path.empty()) {
        return;
    }
#if WBE_ENABLE_PROFILING
    trace_path = FileSystem::get_executable_dir() / Path(p_config_options.profiling_trace_path);
    if (trace_path.has_parent_path()) {
        std::filesystem::create_directories(trace_path.parent_path());
    }
    {
        // Fail at startup rather than after the run if the trace file cannot be written.
        std::ofstream output(trace_path, std::ios::binary | std::ios::trunc);
        if (!output) {
            throw std::runtime_error(std::format("Failed to create Perfetto trace file: {}.", trace_path.generic_string()));
        }
    }
    init_perfetto();

    perfetto::TraceConfig trace_config;
    auto* buffer_config = trace_config.add_buffers();
    buffer_config->set_size_kb(static_cast<uint32_t>(p_config_options.profiling_buffer_size_kb));
    buffer_config->set_fill_policy(perfetto::TraceConfig::BufferConfig::RING_BUFFER);
    auto* data_source_config = trace_config.add_data_sources()->mutable_config();
    data_source_config->set_name("track_event");

    tracing_session = perfetto::Tracing::NewTrace(perfetto::kInProcessBackend);
    tracing_session->Setup(trace_config);
    tracing_session->StartBlocking();
#else
    throw std::runtime_error("Failed to start profiling: profiling_trace_path is set but this build compiles profiling out.");
#endif
}

ProfilingManager::~ProfilingManager() {
#if WBE_ENABLE_PROFILING
    if (tracing_session != nullptr) {
        write_trace(*tracing_session, trace_path);
    }
#endif
}

} // namespace WhiteBirdEngine
