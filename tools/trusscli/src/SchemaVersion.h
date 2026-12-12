#pragma once

#include "OperationLog.h"
#include <nlohmann/json.hpp>
#include <string>

namespace manifestSchema {
// Missing versions are the original schema, version 1. Continue reading newer
// manifests using known fields, with a warning for the caller.
inline std::string warning(const nlohmann::json& data, const std::string& filename) {
    if (!data.is_object()) return {};
    const auto version = data.find("schemaVersion");
    if (version != data.end() && version->is_number() &&
        (version->is_number_unsigned()
            ? version->get<nlohmann::json::number_unsigned_t>() > 1u
            : version->get<double>() > 1.0)) {
        return filename + ": schemaVersion " + version->dump() +
            " is newer than supported version 1; reading known fields";
    }
    return {};
}
inline void warn(const nlohmann::json& data, const std::string& filename) {
    const auto message = warning(data, filename);
    if (!message.empty()) projectOps::diagnostic(message, projectOps::MessageKind::Warning);
}
}
