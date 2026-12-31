#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace projectOps {
struct ProfileView;
// Pure parsers are platform independent so tests never need Apple's tools.
std::optional<std::string> parseAtosSymbol(const std::string& line);
std::optional<uint64_t> unnamedProfileOffset(const std::string& name, const std::string& module);
class AddressSymbolizer {
public:
    AddressSymbolizer();
    ~AddressSymbolizer();
    std::optional<std::string> lookup(const std::string& modulePath, uint64_t offset);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
bool symbolizeProfile(ProfileView& profile, AddressSymbolizer& symbolizer);
}
