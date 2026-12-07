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
#ifndef WBE_FILE_PROFILLER_HH
#define WBE_FILE_PROFILLER_HH

namespace WhiteBirdEngine {

/**
 * @brief Perfetto trace category of engine-wide scopes.
 */
inline constexpr const char* PROFILE_CATEGORY_GLOBAL = "wbe.global";
/**
 * @brief Perfetto trace category of logic-thread scopes.
 */
inline constexpr const char* PROFILE_CATEGORY_LOGIC = "wbe.logic";
/**
 * @brief Perfetto trace category of rendering-thread scopes.
 */
inline constexpr const char* PROFILE_CATEGORY_RENDER = "wbe.render";

} // namespace WhiteBirdEngine

#if WBE_ENABLE_PROFILING

#include <perfetto.h>

PERFETTO_DEFINE_CATEGORIES_IN_NAMESPACE(
    WhiteBirdEngine,
    perfetto::Category(WhiteBirdEngine::PROFILE_CATEGORY_GLOBAL).SetDescription("Engine-wide scopes."),
    perfetto::Category(WhiteBirdEngine::PROFILE_CATEGORY_LOGIC).SetDescription("Logic-thread scopes."),
    perfetto::Category(WhiteBirdEngine::PROFILE_CATEGORY_RENDER).SetDescription("Rendering-thread scopes."));

/**
 * @brief Record a Perfetto trace slice covering the rest of the enclosing scope.
 *
 * The slice is recorded only while a ProfilingManager tracing session runs; otherwise the trace point costs a few
 * nanoseconds. Thread-safe. Compiles to nothing when WBE_ENABLE_PROFILING is 0.
 *
 * @param CATEGORY One of the PROFILE_CATEGORY_* constants.
 * @param NAME The slice name, a string literal.
 */
#define WBE_START_PROFILE(CATEGORY, NAME)                                                                                   \
    PERFETTO_USE_CATEGORIES_FROM_NAMESPACE_SCOPED(::WhiteBirdEngine);                                                     \
    TRACE_EVENT(CATEGORY, NAME)

#else

/**
 * @brief Record a Perfetto trace slice covering the rest of the enclosing scope. Profiling is compiled out.
 *
 * @param CATEGORY One of the PROFILE_CATEGORY_* constants.
 * @param NAME The slice name, a string literal.
 */
#define WBE_START_PROFILE(CATEGORY, NAME) static_cast<void>(0)

#endif

#endif
