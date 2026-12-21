#include "tc/utils/tcFileDialog.h"
#include "tc/utils/tcLog.h"

#ifndef __EMSCRIPTEN__
namespace trussc {

void saveFileDialogAsync(const std::string& title, const std::string& message,
                         const fs::path& sourcePath,
                         std::function<void(const FileDialogResult&)> callback) {
    const auto source = sourcePath.is_absolute() ? sourcePath : getDataPath(sourcePath);
    std::error_code error;
    if (!fs::is_regular_file(source, error)) {
        logWarning("tcFileDialog") << "saveFileDialogAsync: source is not a readable file: " << source;
        if (callback) callback({});
        return;
    }
    std::vector<std::string> extensions;
    const auto extension = source.extension().string();
    if (extension.size() > 1) extensions.push_back(extension.substr(1));
    saveDialogAsync(title, message, {}, sourcePath.filename(), extensions,
        [source, callback = std::move(callback)](const FileDialogResult& selected) {
            FileDialogResult result = selected;
            if (result.success) {
                std::error_code error;
                const bool same = fs::equivalent(source, result.filePath, error);
                if (!same) {
                    error.clear();
                    if (!fs::copy_file(source, result.filePath, fs::copy_options::overwrite_existing, error)) {
                        logWarning("tcFileDialog") << "saveFileDialogAsync: could not copy file: " << error.message();
                        result = {};
                    }
                }
            }
            if (callback) callback(result);
        });
}

} // namespace trussc
#endif
