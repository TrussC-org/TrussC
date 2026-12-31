#include "ProjectAddons.h"
#include "GeneratedFile.h"
#include "picker.h"
#include <fstream>
#include <iostream>
#include <thread>
#include <nlohmann/json.hpp>
using Json = nlohmann::json;
void writeGeneratedFile(const std::filesystem::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}
void removeBuildDirectory(const std::filesystem::path& path) { std::filesystem::remove_all(path); }
int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "sleep") {
        std::this_thread::sleep_for(std::chrono::seconds(10));
        return 0;
    }
    if (argc < 4) return 2;
    projectOps::UpdateInput input;
    input.tcRoot = argv[1];
    input.projectPath = argv[2];
    std::string mode = argv[3];
    Json report;
    std::vector<std::string> warnings;
    projectOps::ScopedDiagnostics diagnostics([&](const std::string& message, projectOps::MessageKind kind) {
        if (kind == projectOps::MessageKind::Warning) warnings.push_back(message);
    });
    if (mode == "add-configure") {
        report["configure"] = Json::array();
        input.configureOutput = [&](const std::string&, const std::string&, const std::string& output, int) {
            report["configure"].push_back(output);
        };
    }
    try {
        if (mode == "can-pull" && argc == 5) {
            std::string reason;
            bool enabled = projectOps::canPullAddon(input.tcRoot, argv[4], &reason);
            report = {{"enabled", enabled}, {"reason", reason}};
        } else if (mode == "list" || mode == "list-diagnostics") {
            report = Json::array();
            for (const auto& row : projectOps::listAddons(input.projectPath, input.tcRoot)) {
                report.push_back({{"name", row.name}, {"owner", row.owner}, {"ref", row.ref},
                    {"displayRef", row.displayRef}, {"pinned", row.pinned}, {"commit", row.resolvedCommit},
                    {"kind", static_cast<int>(row.kind)}, {"state", static_cast<int>(row.state)},
                    {"explicit", row.explicitSelection}, {"requiredBy", row.requiredBy},
                    {"path", row.path}, {"localPath", row.localPath}, {"supported", row.supportedHere},
                    {"platforms", row.platforms}, {"description", row.description},
                    {"pickerSupported", pickerSupported(row)}});
            }
            if (mode == "list-diagnostics") {
                // Repeat metadata reads as nested operations do within one command.
                projectOps::ScopedDiagnostics nested(projectOps::diagnosticCallback);
                projectOps::listAddons(input.projectPath, input.tcRoot);
                projectOps::officialAddons(input.tcRoot);
                report = {{"rows", report}, {"warnings", warnings}};
            }
        } else if (mode == "registry") {
            auto cache = projectOps::readRegistryCache();
            report = {{"count", cache.entries.size()}, {"mtime", cache.mtime.time_since_epoch().count()}, {"official", Json::array()}};
            for (const auto& entry : projectOps::officialAddons(input.tcRoot)) report["official"].push_back(entry.name);
            report["cloned"] = Json::array();
            for (const auto& entry : projectOps::clonedAddons(input.tcRoot)) report["cloned"].push_back(entry.name);
        } else {
            projectOps::Result result;
            if (mode == "process-timeout") {
                projectOps::ProcessOptions options;
                options.timeout = std::chrono::seconds(1);
                auto process = projectOps::runProcess({argv[0], "sleep"}, {}, options);
                report["timedOut"] = process.timedOut;
                result.success = process.exitCode == 0;
            } else if (mode == "clean") result = projectOps::clean(input, true);
            else if (mode == "unknown-update" || mode == "unknown-build") {
                input.fetchVersion = false;
                input.addonLookup = [](const addonVersions::Spec&, bool) { return addonVersions::Source{}; };
                if (mode == "unknown-update") result = projectOps::update(input);
                else {
                    try { projectOps::resolveAddons(input.projectPath, input.tcRoot, false, input.addonLookup); }
                    catch (const std::exception& error) { result.failureReason = error.what(); }
                }
            }
            else if (mode == "pull" && argc == 5) result = projectOps::pullAddon(input.tcRoot, argv[4]);
            else if (mode == "refresh-registry") result = projectOps::refreshRegistry();
            else if (mode == "ref" && argc == 6) result = projectOps::setAddonRef(input, argv[4], argv[5]);
            else if (mode == "local" && argc == 6) result = projectOps::setAddonLocal(input, argv[4], argv[5]);
            else if (mode == "remove" && argc == 5) result = projectOps::removeAddons(input, {argv[4]});
            else if (mode == "add-no-deps" && argc == 5) result = projectOps::addAddons(input, {argv[4]}, false);
            else if ((mode == "add" || mode == "add-configure") && argc == 5) result = projectOps::addAddons(input, {argv[4]}, true);
            else if (mode == "refresh") result = projectOps::refreshAddons(input, argc == 5 ? std::vector<std::string>{argv[4]} : std::vector<std::string>{});
            else if (mode == "tags" && argc == 6) {
                auto tags = projectOps::listAddonTags(argv[4], argv[5]);
                report["tags"] = tags.tags;
                result = tags;
            } else return 2;
            report["success"] = result.success;
            report["error"] = result.failureReason;
            report["message"] = result.message;
            report["logs"] = result.logLines;
        }
        std::cout << report.dump() << '\n';
    } catch (const std::exception& error) {
        std::cout << Json{{"exception", error.what()}}.dump() << '\n';
        return 1;
    }
}
