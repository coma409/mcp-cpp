// SPDX-License-Identifier: Apache-2.0
#include "child_env.hpp"

#include <cstdlib>   // std::getenv, for the PATH carry-over below

namespace mcp::tools::util {

EnvList non_interactive_env(const EnvList& extra) {
    EnvList env = {
        {"NO_COLOR", "1"},              // https://no-color.org
        {"CLICOLOR", "0"},
        {"CLICOLOR_FORCE", "0"},
        {"TERM", "dumb"},               // discourages cursor/colour escapes
        {"PAGER", "cat"},
        {"GIT_PAGER", "cat"},
        {"GIT_TERMINAL_PROMPT", "0"},   // never block on a credential prompt
        {"GIT_OPTIONAL_LOCKS", "0"},
        {"DEBIAN_FRONTEND", "noninteractive"},
        {"PYTHONUNBUFFERED", "1"},      // stream python output to the idle watchdog
        // Python 3 picks its filesystem/stdio codec from the console page
        // (936 on Chinese Windows), so a script printing Chinese emitted GBK
        // into a stream the host decodes as UTF-8.
        {"PYTHONUTF8", "1"},
        {"PYTHONIOENCODING", "utf-8"},
    };
    for (const auto& kv : extra) env.push_back(kv);
#ifdef _WIN32
    // PATH is not optional here: cmd.exe resolves `python`, `git`, etc. by
    // walking it; a child handed an environment without PATH inherits only
    // the loader's bare default. Carried over verbatim so ordering survives.
    if (const char* path = std::getenv("PATH"); path && *path)
        env.push_back({"PATH", path});
#endif
    return env;
}

}  // namespace mcp::tools::util
