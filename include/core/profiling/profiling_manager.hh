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
#ifndef WBE_FILE_PROFILLING_MANAGER_HH
#define WBE_FILE_PROFILLING_MANAGER_HH

#include "platform/file_system/path.hh"
#include "utils/interface/i_singleton.hh"
#include <memory>

namespace perfetto {
class TracingSession;
} // namespace perfetto

namespace WhiteBirdEngine {

struct EngineConfigOptions;

/**
 * @class ProfilingManager
 * @brief Owns the in-process Perfetto tracing session that records WBE_START_PROFILE trace points.
 *
 * A session runs only when EngineConfigOptions::profiling_trace_path is set. It starts at construction and is stopped and
 * written to the trace file at destruction; open the file in ui.perfetto.dev.
 *
 * Construct and destroy the manager on the thread that owns the EngineCore, after every traced thread has exited. Trace
 * points may fire from any thread. Neither copyable nor movable.
 */
class ProfilingManager : public ISingleton<ProfilingManager> {
public:
    ProfilingManager() = delete;
    /**
     * @brief Start a tracing session if the configuration names a trace file.
     *
     * Throws std::runtime_error if a trace path is set while profiling is compiled out, or if the trace file cannot be
     * created.
     *
     * @param p_config_options The engine configuration supplying the trace path and buffer size.
     */
    explicit ProfilingManager(const EngineConfigOptions& p_config_options);
    /**
     * @brief Stop the tracing session, if any, and write its trace file.
     *
     * Throws std::runtime_error, terminating the program, if the trace file cannot be written.
     */
    virtual ~ProfilingManager() override;
    ProfilingManager(const ProfilingManager&) = delete;
    ProfilingManager(ProfilingManager&&) = delete;
    ProfilingManager& operator=(const ProfilingManager&) = delete;
    ProfilingManager& operator=(ProfilingManager&&) = delete;

    /**
     * @brief Whether a tracing session runs.
     *
     * @return True if trace points are recorded.
     */
    bool is_tracing() const {
        return tracing_session != nullptr;
    }

    /**
     * @brief Get the resolved trace file path.
     *
     * @return The trace file path, empty when not tracing.
     */
    const Path& get_trace_path() const {
        return trace_path;
    }

private:
    Path trace_path;
    // Perfetto hands out sessions only as std::unique_ptr; the session lives as long as the manager.
    std::unique_ptr<perfetto::TracingSession> tracing_session;
};

} // namespace WhiteBirdEngine

#endif
