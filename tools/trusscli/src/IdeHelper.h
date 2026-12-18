#pragma once

#include <string>
#include <filesystem>

namespace fs = std::filesystem;

// IDE selection types
enum class IdeType {
    CMakeOnly,
    VSCode,
    Cursor,
    Xcode,
    VisualStudio
};

// IDE integration helper
class IdeHelper {
public:
    // Open project in specified IDE
    // Observe launcher startup for up to five seconds; call on a worker thread.
    // Returns empty string on success, error message on failure
    static std::string openInIde(IdeType ideType, const std::string& path);

    // Open one file of a project. VS Code and Cursor open the project folder first
    // (reusing the window that already has it) and the file inside it, at `line`
    // when > 0. Other IDEs fall back to openInIde(file).
    static std::string openFileInProject(IdeType ideType, const std::string& projectPath,
        const std::string& filePath, int line = 0);

    // Generate Xcode Debug/Release schemes
    static void generateXcodeSchemes(const std::string& path);

    // Get IDE display name
    static const char* getIdeName(IdeType type);

    // Stable id of an IDE type, as used by `--ide <id>` and stored in
    // CMakePresets.json ("vendor": {"trussc": {"ide": <id>}}):
    // vscode, cursor, xcode, vs, cmake
    static const char* getIdeId(IdeType type);

    // Parse an id from getIdeId(). Returns false (and leaves `out` alone)
    // for anything else.
    static bool parseIdeId(const std::string& id, IdeType& out);
};
