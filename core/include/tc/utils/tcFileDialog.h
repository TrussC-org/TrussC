#pragma once
#include "tc/utils/tcAnnotations.h"

// =============================================================================
// File dialog
// Display OS-native file selection dialog
// =============================================================================
// All dialog functions follow unified parameter order:
//   (title, message, ..., callback for async)
// =============================================================================
// NOTE: Sync dialogs can't block on iOS. There they compile, log an error and
//       return a failed result (false / success == false); use the async
//       versions instead (alertDialogAsync, confirmDialogAsync, etc.)
// =============================================================================

#include <string>
#include "tc/utils/tcFileIO.h"   // fs alias
#include <vector>
#include <functional>

namespace trussc {

// Dialog result for load/save dialogs
struct FileDialogResult {
    fs::path filePath;      // Full path (Web saves: filename only)
    fs::path fileName;      // Filename only
    bool success = false;   // true if not canceled
};

// -----------------------------------------------------------------------------
// Alert dialog
// title: Bold header text
// message: Body text
// -----------------------------------------------------------------------------
TC_PLATFORMS("macos, windows, linux, web") void alertDialog(const std::string& title, const std::string& message);

TC_PLATFORMS("macos, windows, linux, ios, web") void alertDialogAsync(const std::string& title,
                      const std::string& message,
                      std::function<void()> callback = nullptr);

// -----------------------------------------------------------------------------
// Confirm dialog (Yes/No)
// Returns true if user clicked Yes
// -----------------------------------------------------------------------------
TC_PLATFORMS("macos, windows, linux, web") bool confirmDialog(const std::string& title, const std::string& message);

TC_PLATFORMS("macos, windows, linux, ios, web") void confirmDialogAsync(const std::string& title,
                        const std::string& message,
                        std::function<void(bool)> callback);

// -----------------------------------------------------------------------------
// File open dialog
// folderSelection: true for folder selection mode
// -----------------------------------------------------------------------------
TC_PLATFORMS("macos, windows, linux") FileDialogResult loadDialog(const std::string& title = "",
                            const std::string& message = "",
                            const fs::path& defaultPath = {},
                            bool folderSelection = false);

TC_PLATFORMS("macos, windows, linux, ios, web") void loadDialogAsync(const std::string& title,
                     const std::string& message,
                     const fs::path& defaultPath,
                     bool folderSelection,
                     std::function<void(const FileDialogResult&)> callback);

// -----------------------------------------------------------------------------
// File save dialog
// defaultName: Initial filename
// -----------------------------------------------------------------------------
TC_PLATFORMS("macos, windows, linux") FileDialogResult saveDialog(const std::string& title = "",
                            const std::string& message = "",
                            const fs::path& defaultPath = {},
                            const fs::path& defaultName = {});

TC_PLATFORMS("macos, windows, linux, ios, web") void saveDialogAsync(const std::string& title,
                     const std::string& message,
                     const fs::path& defaultPath,
                     const fs::path& defaultName,
                     std::function<void(const FileDialogResult&)> callback);

// Saves a file already written by the app. Relative sources use getDataPath().
// Web reports the saved filename; native platforms report the destination path.
TC_PLATFORMS("macos, windows, linux, ios, web") void saveFileDialogAsync(
    const std::string& title, const std::string& message,
    const fs::path& sourcePath,
    std::function<void(const FileDialogResult&)> callback);

// Extension filters use names without dots (for example, {"png", "jpg"}).
// Matching ignores case. Empty lists preserve the unfiltered behavior.
// Folder selection ignores extensions. Save appends the first extension when
// none matches, before confirming replacement of an existing destination.
TC_PLATFORMS("macos, windows, linux") FileDialogResult loadDialog(
    const std::string& title, const std::string& message,
    const fs::path& defaultPath, bool folderSelection,
    const std::vector<std::string>& extensions);

TC_PLATFORMS("macos, windows, linux, ios, web") void loadDialogAsync(const std::string& title, const std::string& message,
    const fs::path& defaultPath, bool folderSelection,
    const std::vector<std::string>& extensions,
    std::function<void(const FileDialogResult&)> callback);

TC_PLATFORMS("macos, windows, linux") FileDialogResult saveDialog(
    const std::string& title, const std::string& message,
    const fs::path& defaultPath, const fs::path& defaultName,
    const std::vector<std::string>& extensions);

TC_PLATFORMS("macos, windows, linux, ios, web") void saveDialogAsync(const std::string& title, const std::string& message,
    const fs::path& defaultPath, const fs::path& defaultName,
    const std::vector<std::string>& extensions,
    std::function<void(const FileDialogResult&)> callback);

} // namespace trussc

// Alias
namespace tc = trussc;
