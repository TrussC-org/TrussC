#include <TrussC.h>
#include "tc/utils/internal/tcAsyncDialog.h"
#include "../../common/tcCoreTest.h"
#include <cstdio>
#include <fstream>

using namespace tc;
namespace {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
int failures = 0;
int presentations = 0;
internal::DialogInputs inputs;
internal::DialogCompletion reply;
void check(const char* label, bool okay) {
    std::printf("saveFileDialog: %s: %s\n", label, okay ? "PASS" : "FAIL");
    if (!okay) ++failures;
}
internal::DialogDismiss present(const internal::DialogInputs& value, internal::DialogCompletion completion) {
    ++presentations;
    inputs = value;
    reply = std::move(completion);
    return {};
}
void prelude() { internal::HostTurnScope turn; }
std::string read(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
#endif
}
TC_CORE_TEST_MAIN() {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IOS)
    internal::beginRuntimeRun();
    internal::beginFrameworkLifetime();
    internal::setDialogPresenterForTests(present);
    const auto folder = fs::current_path() / "save-file-dialog-test";
    fs::create_directories(folder);
    const auto previousDataRoot = getDataPathRoot();
    setDataPathRoot(folder.string());
    const auto source = folder / "source.txt";
    std::ofstream(source, std::ios::binary) << "source bytes\n";
    const auto destination = folder / "copied.txt";
    std::ofstream(destination) << "old bytes";
    int calls = 0;
    FileDialogResult received;
    bool callbacksOnMain = true;
    auto completed = [&](const FileDialogResult& result) {
        ++calls;
        callbacksOnMain = callbacksOnMain && isMainThread();
        received = result;
    };
    saveFileDialogAsync("Copy", "message", source, completed);
    prelude();
    check("existing save picker gets source name and extension",
          presentations == 1 && inputs.kind == internal::DialogKind::Save &&
          inputs.defaultName == "source.txt" && inputs.extensions == std::vector<std::string>{"txt"});
    reply({destination, destination.filename(), true});
    prelude();
    check("copies and overwrites destination before callback", calls == 1 && received.success &&
          received.filePath == destination && read(destination) == "source bytes\n");
    saveFileDialogAsync("Relative", "", "source.txt", completed);
    prelude();
    const auto relativeDestination = folder / "relative.txt";
    reply({relativeDestination, relativeDestination.filename(), true});
    prelude();
    check("relative source uses data folder", calls == 2 && received.success && read(relativeDestination) == read(source));
    saveFileDialogAsync("Same", "", source, completed);
    prelude();
    reply({source, source.filename(), true});
    prelude();
    check("saving onto source succeeds without truncation", calls == 3 && received.success && read(source) == "source bytes\n");
    const int beforeMissing = presentations;
    saveFileDialogAsync("Missing", "", "missing.txt", completed);
    prelude();
    check("missing source fails without presentation", calls == 4 && !received.success && presentations == beforeMissing);
    saveFileDialogAsync("Failure", "", source, completed);
    prelude();
    reply({folder / "absent" / "file.txt", "file.txt", true});
    prelude();
    check("copy failure returns empty failed result", calls == 5 && !received.success && received.filePath.empty());
    saveFileDialogAsync("Cancel", "", source, completed);
    prelude();
    reply({});
    prelude();
    check("cancel does not modify source", calls == 6 && !received.success && read(source) == "source bytes\n");
    check("all completions run on main", callbacksOnMain);
    reply = {};
    internal::setDialogPresenterForTests(nullptr);
    setDataPathRoot(previousDataRoot);
    fs::remove_all(folder);
    internal::shutdownRuntime();
    return failures ? 1 : 0;
#else
    return 77;
#endif
}
