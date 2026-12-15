// SPDX-License-Identifier: Apache-2.0
//
// tool_budget_test.cpp — every tools/list request ships each tool's
// description + JSON input schema to the model, on every turn. This pins a
// byte budget on that advertisement so it can't creep back up: per tool
// (description + compact schema JSON) and in total, over the full toolset
// with every host backend present.
//
// Set MCP_TOOL_BUDGET_REPORT=1 to print the per-tool table, or
// MCP_TOOL_BUDGET_DUMP=<tool> to print one tool's description and schema.

#include "support/disk_files.hpp"
#include <mcp/tools/toolset.hpp>
#include <mcp/tools/host.hpp>

#include "agtest.hpp"
#include "test_exec.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

using namespace mcp::tools;

namespace {

struct NullStore : MemoryStore {
    std::vector<std::string> scopes() const override { return {"project", "user"}; }
    MemoryAppendResult append(const MemoryAppendRequest&) override { return {}; }
    std::size_t forget_by_id(const std::string&) override { return 0; }
    std::size_t forget_by_substring(const std::string&) override { return 0; }
    std::vector<MemoryRecord> preview_forget(const std::string&) override { return {}; }
    std::optional<std::size_t> preview_wipe(const std::string&) override { return 0; }
    std::optional<std::size_t> wipe(const std::string&) override { return 0; }
};
struct NullTodo : TodoSink {
    std::string set(std::vector<TodoItem>) override { return {}; }
};
struct NullSkills : SkillResolver {
    std::optional<std::string> load(const Call&, const std::string&, std::string& err) override {
        err = "none"; return std::nullopt;
    }
};
struct NullRetriever : DocRetriever {
    std::vector<DocPassage> retrieve(const DocQuery&, std::string&, std::string&) override { return {}; }
};
struct NullRunner : SubagentRunner {
    std::string unavailable_reason(const Call&) const override { return {}; }
    std::string run(const Call&, const SubagentRequest&, bool& e) override { e = true; return {}; }
};
struct NullHttp : HttpClient {
    HttpResponse send(const HttpRequest&) override { HttpResponse r; r.error = "offline"; return r; }
};

} // namespace

// Bytes one tool costs on the wire: description + compact input schema.
struct ToolCost { std::string name; std::size_t desc = 0, schema = 0; };

static std::vector<ToolCost> measure_toolset() {
    HostServices svc;
    svc.memory = std::make_shared<NullStore>();
    svc.todo = std::make_shared<NullTodo>();
    svc.skills = std::make_shared<NullSkills>();
    svc.retriever = std::make_shared<NullRetriever>();
    svc.code_retriever = std::make_shared<NullRetriever>();
    svc.subagent = std::make_shared<NullRunner>();
    svc.http = std::make_shared<NullHttp>();
#if !defined(_WIN32)
    svc.exec = std::make_shared<mcp::test::PopenExec>();
#endif
    svc.files = std::make_shared<mcp::test::DiskFiles>();
    auto p = make_provider(std::move(svc), ToolsetConfig{});
    std::vector<ToolCost> out;
    for (const auto& t : p->list()) {
        ToolCost c;
        c.name = t.name;
        c.desc = t.description ? t.description->size() : 0;
        c.schema = mcp::to_json(t.inputSchema).dump().size();
        if (const char* d = std::getenv("MCP_TOOL_BUDGET_DUMP"); d && t.name == d)
            std::printf("%s\n%s\n", t.description.value_or("").c_str(),
                        mcp::to_json(t.inputSchema).dump().c_str());
        out.push_back(std::move(c));
    }
    std::ranges::sort(out, [](const ToolCost& a, const ToolCost& b) {
        return a.desc + a.schema > b.desc + b.schema;
    });
    return out;
}

TEST_CASE("tool budget: descriptions + schemas stay small") {
    constexpr std::size_t kPerTool = 1200;
    constexpr std::size_t kTotal   = 26000;

    const auto costs = measure_toolset();
    REQUIRE(costs.size() > 20);

    std::size_t total = 0;
    std::string offenders, table;
    for (const auto& c : costs) {
        const auto sum = c.desc + c.schema;
        total += sum;
        char line[160];
        std::snprintf(line, sizeof line, "%6zu desc=%5zu schema=%5zu %s\n",
                      sum, c.desc, c.schema, c.name.c_str());
        table += line;
        if (sum > kPerTool) offenders += line;
    }
    table += "tools " + std::to_string(costs.size()) + " total " + std::to_string(total) + "\n";
    if (const char* e = std::getenv("MCP_TOOL_BUDGET_REPORT"); e && *e)
        std::fputs(table.c_str(), stdout);

    CHECK_MESSAGE(offenders.empty(), "tools over " << kPerTool << " bytes:\n" << offenders);
    CHECK_MESSAGE(total <= kTotal, "toolset advertises " << total << " bytes (budget "
                                   << kTotal << "):\n" << table);
}
