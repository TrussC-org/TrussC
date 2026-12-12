#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <limits>

using namespace tc;

namespace {
int failures = 0;
void check(const char* name, bool passed) {
    std::printf("%s: %s\n", name, passed ? "PASS" : "FAIL");
    if (!passed) ++failures;
}

template<class T>
void checkType(const char* name, const char* schemaType, T value) {
    mcp::tool(name, "Argument schema regression")
        .arg<T>("value", "Value")
        .bind(std::function<json(T)>([](T received) { return json(received); }));
    auto& server = mcp::internal::Server::instance();
    const auto listed = json::parse(server.processMessage(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"));
    bool found = false;
    for (const auto& tool : listed.at("result").at("tools")) {
        if (tool.at("name") != name) continue;
        found = tool.at("inputSchema").at("properties").at("value").at("type") == schemaType;
    }
    check(name, found);
    const auto reply = json::parse(server.processMessage(json{
        {"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/call"},
        {"params", {{"name", name}, {"arguments", {{"value", value}}}}}}.dump()));
    const auto& result = reply.at("result");
    check("advertised input reaches typed handler and round-trips",
        !result.value("isError", false) &&
        json::parse(result.at("content").at(0).at("text").get<std::string>()) == json(value));
}
} // namespace

TC_CORE_TEST_MAIN() {
#if defined(_WIN32)
    _putenv_s("TRUSSC_MCP", "0");
#else
    setenv("TRUSSC_MCP", "0", 1);
#endif
    getMainThreadId();
    mcp::setToolLevel(mcp::ToolLevel::Control);
    const auto listed = json::parse(mcp::internal::Server::instance().processMessage(
        R"({"jsonrpc":"2.0","id":3,"method":"tools/list"})"));
    bool logsSinceIsInteger = false;
    for (const auto& tool : listed.at("result").at("tools")) {
        if (tool.at("name") == "tc_get_logs")
            logsSinceIsInteger = tool.at("inputSchema").at("properties").at("since").at("type") == "integer";
    }
    check("tc_get_logs since advertises an integer", logsSinceIsInteger);
    checkType<int8_t>("arg_i8", "integer", -100);
    checkType<uint8_t>("arg_u8", "integer", 200);
    checkType<int16_t>("arg_i16", "integer", -30000);
    checkType<uint16_t>("arg_u16", "integer", 60000);
    checkType<int32_t>("arg_i32", "integer", -2000000000);
    checkType<uint32_t>("arg_u32", "integer", 4000000000U);
    checkType<int64_t>("arg_i64", "integer", std::numeric_limits<int64_t>::lowest());
    checkType<uint64_t>("arg_u64", "integer", UINT64_MAX);
    checkType<size_t>("arg_size", "integer", SIZE_MAX);
    checkType<char>("arg_char", "integer", 65);
    checkType<wchar_t>("arg_wchar", "integer", 65);
    checkType<char16_t>("arg_char16", "integer", 65);
    checkType<char32_t>("arg_char32", "integer", 65);
    checkType<long long>("arg_ll", "integer", -9000000000LL);
    checkType<unsigned long long>("arg_ull", "integer", 9000000000ULL);
    checkType<float>("arg_float", "number", 1.25f);
    checkType<double>("arg_double", "number", 2.5);
    checkType<bool>("arg_bool", "boolean", true);
    checkType<std::string>("arg_string", "string", "hello");
    checkType<json>("arg_json", "object", json{{"key", 42}});
    return failures ? 1 : 0;
}
