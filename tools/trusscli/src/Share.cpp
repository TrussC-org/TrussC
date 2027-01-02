#include "Share.h"
#include "PromptInput.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace share {
using namespace std;
using nlohmann::json;
namespace {
string read(const fs::path& path) {
    ifstream file(path, ios::binary);
    return {istreambuf_iterator<char>(file), {}};
}
void write(const fs::path& path, const string& data) {
    ofstream file(path, ios::binary);
    file << data;
    if (!file) throw runtime_error("cannot write " + path.string());
}
string trim(string text) {
    const auto end = text.find_last_not_of(" \t\r\n");
    if (end == string::npos) return "";
    text.erase(end + 1);
    text.erase(0, text.find_first_not_of(" \t\r\n"));
    return text;
}
string ask(const string& prompt) {
    cout << prompt << ' ' << flush;
    string answer;
    if (!trusscli::readPromptLine(answer)) return "";
    answer = trim(answer);
    transform(answer.begin(), answer.end(), answer.begin(), [](unsigned char c) { return tolower(c); });
    return answer;
}
bool yes(const string& prompt) {
    const string answer = ask(prompt);
    return answer == "y" || answer == "yes";
}
const char* internalEnv(const char* name) {
    const char* value = getenv(name);
    return value && *value ? value : nullptr;
}
struct Scratch {
    fs::path path;
    Scratch() {
        const auto stamp = chrono::steady_clock::now().time_since_epoch().count();
        for (int i = 0; i < 100; ++i) {
            path = fs::temp_directory_path() / ("trusscli-share-" + to_string(stamp) + "-" + to_string(i));
            if (fs::create_directory(path)) return;
        }
        throw runtime_error("cannot create share staging directory");
    }
    ~Scratch() { error_code ec; fs::remove_all(path, ec); }
};
void copyFile(const fs::path& source, const fs::path& target) {
    // A symlink could publish files outside the web output or project.
    if (fs::is_symlink(source)) throw runtime_error("cannot publish symlink: " + source.string());
    fs::create_directories(target.parent_path());
    fs::copy_file(source, target, fs::copy_options::overwrite_existing);
}
bool sharedMemory(string source) {
    // Generated JS can have very long whitespace runs; scan without regex recursion.
    source.erase(remove_if(source.begin(), source.end(), [](unsigned char c) { return isspace(c); }), source.end());
    if (source.find("newSharedArrayBuffer(") != string::npos) return true;
    size_t start = 0;
    while ((start = source.find("newWebAssembly.Memory({", start)) != string::npos) {
        const auto end = source.find('}', start);
        const string options = source.substr(start, end - start);
        for (const string key : {"shared:", "\"shared\":", "'shared':"}) {
            for (const string value : {"true", "!0", "1"}) {
                if (options.find(key + value) != string::npos) return true;
            }
        }
        start = end == string::npos ? source.size() : end + 1;
    }
    return false;
}
// Match Git's C-quoted output with core.quotePath=false, including control bytes.
string gitQuotedPath(const string& path) {
    string escaped;
    bool quoted = false;
    const string controls = "\a\b\t\n\v\f\r";
    for (unsigned char c : path) {
        if (c == '\\' || c == '"') {
            quoted = true;
            escaped += '\\';
            escaped += c;
        } else if (c < 32 || c == 127) {
            quoted = true;
            escaped += '\\';
            const auto control = controls.find(c);
            if (control != string::npos) escaped += "abtnvfr"[control];
            else {
                escaped += char('0' + (c >> 6));
                escaped += char('0' + ((c >> 3) & 7));
                escaped += char('0' + (c & 7));
            }
        } else escaped += c;
    }
    return quoted ? "\"" + escaped + "\"" : path;
}
void previewBundle(const fs::path& data, const string& name, const Services& services) {
    if (!fs::is_directory(data)) return;
    cout << "Bundled into " << name << ".data (from bin/data):\n";
    if (fs::is_symlink(data)) cout << "  data -> " << fs::read_symlink(data).generic_string() << "\n";
    vector<fs::path> files;
    // Like Emscripten's os.walk, do not follow directory symlinks.
    for (const auto& entry : fs::recursive_directory_iterator(data)) {
        if (entry.is_regular_file() || entry.is_symlink()) files.push_back(entry.path());
    }
    sort(files.begin(), files.end());
    set<string> ignored;
    bool ignoreFailed = false;
    if (!files.empty()) {
        vector<string> args{"git", "-C", data.parent_path().parent_path().string(), "-c", "core.quotePath=false", "check-ignore", "--"};
        for (const auto& file : files) args.push_back("bin/data/" + file.lexically_relative(data).generic_string());
        const auto result = services.command(args);
        // check-ignore exits 1 when none match. Git C-quotes unusual asset names.
        ignoreFailed = result.code != 0 && result.code != 1;
        if (!ignoreFailed) {
            istringstream paths(result.output);
            string path;
            while (getline(paths, path)) ignored.insert(path);
        }
    }
    size_t ignoredCount = 0;
    for (const auto& file : files) {
        cout << "  " << file.lexically_relative(data).generic_string();
        if (fs::is_regular_file(file)) cout << "  " << fs::file_size(file) << " bytes";
        if (fs::is_symlink(file)) {
            cout << " -> " << fs::read_symlink(file).generic_string();
            if (fs::is_directory(file)) cout << " (directory; not preloaded)";
        }
        if (ignored.count(gitQuotedPath("bin/data/" + file.lexically_relative(data).generic_string()))) {
            cout << " [git-ignored]";
            if (!fs::is_directory(file)) ++ignoredCount;
        }
        cout << '\n';
    }
    if (ignoreFailed) cout << "Git ignore check failed; bundled files are shown without tags; share continues.\n";
    else if (ignoredCount) cout << ignoredCount << " git-ignored " << (ignoredCount == 1 ? "file" : "files")
                                << " will be published in " << name << ".data.\n";
}
bool below(const string& file, const string& directory) {
    return directory.empty() || file.compare(0, directory.size() + 1, directory + "/") == 0;
}
}

int run(const fs::path& project, const string& name, const string& version,
        bool unshare, const Services& services) try {
    auto command = [&](vector<string> args) { return services.command(args); };
    auto required = [&](vector<string> args, const string& failure) {
        auto result = command(std::move(args));
        // Never echo subprocess output: git/gh errors can contain credential URLs.
        if (result.code != 0) throw runtime_error(failure);
        return trim(result.output);
    };
    auto gitProject = [&](vector<string> args) {
        args.insert(args.begin(), {"git", "-C", project.string()});
        return command(std::move(args));
    };
    const auto workingTree = gitProject({"rev-parse", "--is-inside-work-tree"});
    if (workingTree.code != 0 || trim(workingTree.output) != "true")
        throw runtime_error("share requires a git repo working tree");
    const auto root = gitProject({"rev-parse", "--show-toplevel"});
    if (root.code != 0) throw runtime_error("cannot find the repository root");
    const fs::path relative = fs::canonical(project).lexically_relative(fs::canonical(trim(root.output)));
    string directory;
    if (relative != ".") {
        // RFC 3986 unreserved ASCII only; no encoding or URL normalization.
        const regex segment("[A-Za-z0-9_.~-]+");
        for (const auto& part : relative) {
            const string value = part.generic_string();
            string lower = value;
            transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return tolower(c); });
            if (!regex_match(value, segment) || value.find_first_not_of('.') == string::npos || lower == ".git")
                throw runtime_error("project path segments must use only ASCII letters, digits, '-', '_', '.', '~'; dot-only and .git segments are refused: " + value);
        }
        directory = relative.generic_string();
    }
    const auto sitePath = [&](const string& file) { return directory.empty() ? file : directory + "/" + file; };
    auto remote = gitProject({"remote", "get-url", "origin"});
    if (remote.code != 0) throw runtime_error("share requires a GitHub origin remote");
    const string origin = trim(remote.output);
    smatch match;
    const regex github(R"(^(?:https://github\.com/|git@github\.com:|ssh://git@github\.com/)([A-Za-z0-9-]+)/([A-Za-z0-9_.-]+?)(?:\.git)?/?$)");
    if (!regex_match(origin, match, github))
        throw runtime_error("origin must be on github.com");
    const string owner = match[1], repo = match[2], slug = owner + "/" + repo;
    // Local fixtures keep the real GitHub URL for validation; only transport changes.
    const string transport = internalEnv("TRUSSC_INTERNAL_SHARE_REMOTE") ?
        internalEnv("TRUSSC_INTERNAL_SHARE_REMOTE") : origin;
    required({"gh", "auth", "status"}, "gh is missing or not logged in; run gh auth login");
    auto visibility = json::parse(required({"gh", "repo", "view", slug, "--json", "visibility"},
                                          "cannot read GitHub repo visibility"));
    if (visibility.value("visibility", "") != "PUBLIC") throw runtime_error("public repo required");
    const string endpoint = "repos/" + slug + "/pages";
    const string url = "https://" + owner + ".github.io/" + repo + "/" + (directory.empty() ? "" : directory + "/");
    Scratch scratch;
    const fs::path stage = scratch.path / "site";
    fs::create_directory(stage);
    auto git = [&](vector<string> args) {
        args.insert(args.begin(), {"git", "-C", stage.string()});
        return required(std::move(args), "git share operation failed (check credentials and git identity)");
    };
    git({"init", "-q"});
    // Preserve repo-local identity as well as normal environment/global credentials.
    for (const string key : {"user.name", "user.email"}) {
        auto value = gitProject({"config", "--get", key});
        if (value.code == 0) git({"config", key, trim(value.output)});
    }
    string inspected;
    vector<string> previousFiles;
    set<string> owned;
    auto loadOwnedBranch = [&]() {
        const auto refs = command({"git", "ls-remote", "--heads", transport, "refs/heads/gh-pages"});
        if (refs.code != 0) throw runtime_error("cannot inspect remote gh-pages");
        if (trim(refs.output).empty()) return false;
        git({"fetch", "-q", "--depth=1", transport, "refs/heads/gh-pages"});
        inspected = git({"rev-parse", "FETCH_HEAD"});
        istringstream tree(git({"ls-tree", "-rz", "FETCH_HEAD"}));
        string entry;
        while (getline(tree, entry, '\0')) {
            const auto tab = entry.find('\t');
            if (tab == string::npos) throw runtime_error("cannot read gh-pages tree");
            const string file = entry.substr(tab + 1);
            previousFiles.push_back(file);
            if (fs::path(file).filename() == ".trussc-share" && entry.substr(0, 6) == "100644" &&
                git({"show", "FETCH_HEAD:" + file}) == "generator: trusscli share")
                owned.insert(fs::path(file).parent_path().generic_string());
        }
        if (owned.empty())
            throw runtime_error("gh-pages looks hand-made: .trussc-share is missing or unrecognized; nothing pushed");
        // A marker owns only its directory's files, excluding independently marked descendants.
        for (const auto& file : previousFiles) {
            if (file == directory || below(directory, file))
                throw runtime_error("gh-pages target path is occupied by a file: " + file + "; nothing pushed");
            if (!below(file, directory) || owned.count(directory) || file == ".nojekyll") continue;
            bool childOwned = false;
            for (const auto& child : owned)
                if (child != directory && below(child, directory) && below(file, child)) childOwned = true;
            if (!childOwned)
                throw runtime_error("gh-pages target directory looks hand-made: .trussc-share is missing or unrecognized at " +
                    (directory.empty() ? string("/") : directory) + "; nothing pushed");
        }
        // Only load the index. Never materialize remote symlinks in the staging filesystem.
        git({"read-tree", "FETCH_HEAD"});
        return true;
    };
    vector<string> manifest;
    auto stageManifest = [&]() {
        vector<string> args{"add", "--force", "--"};
        for (const auto& file : manifest) args.push_back(":(literal)" + file);
        git(std::move(args));
    };
    auto publish = [&]() {
        // commit-tree without -p creates an orphan every time, including the listing pass.
        const string tree = git({"write-tree"});
        const string commit = git({"commit-tree", tree, "-m", "Publish with trusscli share"});
        git({"update-ref", "HEAD", commit});
        const auto pushed = command({"git", "-C", stage.string(), "push",
            "--force-with-lease=refs/heads/gh-pages:" + inspected, transport, "HEAD:refs/heads/gh-pages"});
        if (pushed.code != 0) throw runtime_error("gh-pages changed on GitHub during share; run `trusscli share --github-pages` again (or check git credentials)");
        inspected = commit;
    };
    auto updateTopic = [&]() {
        istringstream entries(git({"ls-files", "-z"}));
        string file;
        bool listed = false;
        while (getline(entries, file, '\0')) {
            if (fs::path(file).filename() == "trussc-share.json" &&
                owned.count(fs::path(file).parent_path().generic_string())) listed = true;
        }
        required({"gh", "repo", "edit", slug, listed ? "--add-topic" : "--remove-topic", "trussc-share"},
                 "cannot update listing topic");
    };
    const bool exists = loadOwnedBranch();
    if (unshare) {
        if (!exists || !owned.count(directory)) throw runtime_error("no owned gh-pages directory to unshare");
        git({"update-index", "--force-remove", "--", sitePath("trussc-share.json")});
        publish();
        updateTopic();
        cout << "Listing removed. Pages and gh-pages remain.\nPages: " << url << "\n"
             << "To delete Pages manually (all projects): gh api -X DELETE " << endpoint << "\n"
             << "To delete the branch manually (all projects): git push origin --delete gh-pages\n";
        return 0;
    }
    vector<string> retained;
    vector<string> remove{"update-index", "--force-remove", "--"};
    for (const auto& file : previousFiles) {
        bool keep = !below(file, directory);
        for (const auto& child : owned)
            if (child != directory && below(child, directory) && below(file, child)) keep = true;
        if (keep) retained.push_back(file);
        else remove.push_back(file);
    }
    if (remove.size() > 3) git(std::move(remove));
    auto checkDestination = [&](const string& file) {
        for (const auto& kept : retained)
            if (kept == file || below(kept, file) || below(file, kept))
                throw runtime_error("published file conflicts with another gh-pages directory: " + file + "; nothing pushed");
    };
    auto copyProduct = [&](const fs::path& source, const string& file) {
        const string target = sitePath(file);
        checkDestination(target);
        copyFile(source, stage / target);
        manifest.push_back(target);
    };
    fs::path web = project / "bin";
    if (const char* fixture = internalEnv("TRUSSC_INTERNAL_SHARE_WEB_DIR")) web = fs::absolute(fixture);
    else if (services.buildWeb() != 0) throw runtime_error("web build failed");
    if (!fs::is_regular_file(web / (name + ".html"))) throw runtime_error("web output HTML is missing");
    // These are the products emitted by trussc_app.cmake's Web target.
    for (const string ext : {".html", ".js", ".wasm", ".data"}) {
        const string file = name + ext;
        if (!fs::is_regular_file(web / file)) continue;
        // Optional feature probes/comments in non-threaded output are allowed.
        if ((ext == ".js" || ext == ".html") && sharedMemory(read(web / file)))
            throw runtime_error("web build needs COOP/COEP headers (pthreads/SharedArrayBuffer); GitHub Pages cannot set them");
        const string published = ext == ".html" ? "index.html" : file;
        copyProduct(web / file, published);
    }
    write(stage / ".nojekyll", "");
    checkDestination(sitePath(".trussc-share"));
    checkDestination(sitePath("trussc-share.json"));
    write(stage / sitePath(".trussc-share"), "generator: trusscli share\n");
    manifest.insert(manifest.end(), {".nojekyll", sitePath(".trussc-share")});
    owned.insert(directory);
    string screenshot;
    fs::path candidate;
    bool approvedCapture = false;
    if (fs::is_regular_file(project / "screenshot.png")) candidate = project / "screenshot.png";
    else if (fs::is_regular_file(project / "screenshot.jpg")) candidate = project / "screenshot.jpg";
    while (true) {
        bool captured = false;
        if (candidate.empty()) {
            candidate = scratch.path / "capture.png";
            string error;
            if (const char* fixture = internalEnv("TRUSSC_INTERNAL_SHARE_CAPTURE")) {
                if (fs::is_regular_file(fixture)) { copyFile(fixture, candidate); captured = true; }
                else error = "test capture failed";
            } else captured = services.capture(candidate, error);
            if (!captured) {
                cout << "Screenshot failed: " << error << "\n";
                cout << "A screenshot is required; publication canceled. Add screenshot.png or screenshot.jpg and run `trusscli share --github-pages` again.\n";
                return 1;
            }
        }
        cout << "Screenshot: " << candidate.string() << "\n";
        if (!internalEnv("TRUSSC_INTERNAL_SHARE_NO_VIEWER")) services.view(candidate);
        const string answer = ask("Use this screenshot? [y / retake / skip (cancel)]");
        if (answer == "retake") { candidate.clear(); continue; }
        if (answer == "y" || answer == "yes") {
            approvedCapture = captured;
            screenshot = captured ? "screenshot.png" : candidate.filename().string();
            copyProduct(candidate, screenshot);
        }
        if (screenshot.empty()) {
            cout << "A screenshot is required; publication canceled.\n";
            return 0;
        }
        break;
    }
    stageManifest();
    // Preview the new files from the index; other projects retain their existing blobs.
    uintmax_t total = 0;
    for (const auto& file : manifest) {
        const auto size = stoull(git({"cat-file", "-s", ":" + file}));
        cout << file << "  " << size << " bytes\n";
        total += size;
    }
    cout << "Total: " << total << " bytes\n";
    if (fs::is_regular_file(stage / sitePath(name + ".data"))) previewBundle(project / "bin" / "data", name, services);
    if (!yes("Publish these files to GitHub Pages at " + url + " ? [y/N]")) {
        cout << "Publish canceled; nothing pushed.\n";
        return 0;
    }
    if (approvedCapture) copyFile(candidate, project / "screenshot.png");
    publish();
    auto pages = command({"gh", "api", endpoint});
    bool checkSource = true;
    if (pages.code != 0) {
        // Only create for a missing endpoint; auth/server errors are not absence.
        if (pages.output.find("404") == string::npos) throw runtime_error("cannot check Pages configuration");
        const auto created = command({"gh", "api", "-X", "POST", endpoint,
                                      "-f", "source[branch]=gh-pages", "-f", "source[path]=/"});
        if (created.code != 0) {
            // A gh-pages push can race another Pages enablement. Check the actual
            // configuration rather than depending on a particular POST error/status.
            pages = command({"gh", "api", endpoint});
            if (pages.code != 0)
                throw runtime_error("published gh-pages but could not enable Pages: " + trim(created.output));
        } else checkSource = false;
    }
    // Do not depend on the POST response shape. Existing configurations,
    // including those found after a failed POST, must use the approved source.
    if (checkSource) {
        const auto config = json::parse(pages.output);
        const auto source = config.value("source", json::object());
        const string served = config.value("build_type", "") == "workflow" ? "workflow" :
            (source.is_object() ? source.value("branch", "unknown") + ":" + source.value("path", "unknown") : "unknown");
        if (served != "gh-pages:/")
            throw runtime_error("Pages is configured to serve " + served +
                "; change it to gh-pages:/ in the repo settings, or run: gh api -X PUT " + endpoint +
                " -f build_type=legacy -f 'source[branch]=gh-pages' -f 'source[path]=/'");
    }
    cout << "Pages: " << url << "\nThe first deploy takes about a minute.\n";
    if (yes("List this app on trussc.org/share? [y/N]")) {
        const auto details = json::parse(required({"gh", "repo", "view", slug, "--json", "description"},
                                                 "cannot read repo description"));
        json marker{{"schema", 1}, {"generator", "trusscli share"}, {"title", name},
                    {"description", details.value("description", json()).is_string() ? details["description"] : json("")},
                    {"author", owner}, {"trussc_version", version}};
        if (!screenshot.empty()) marker["screenshot"] = screenshot;
        checkDestination(sitePath("trussc-share.json"));
        write(stage / sitePath("trussc-share.json"), marker.dump(2) + "\n");
        git({"add", "--force", "--", ":(literal)" + sitePath("trussc-share.json")});
        publish();
    }
    updateTopic();
    return 0;
} catch (const exception& error) {
    cerr << "Error: " << error.what() << "\n";
    return 1;
}
} // namespace share
