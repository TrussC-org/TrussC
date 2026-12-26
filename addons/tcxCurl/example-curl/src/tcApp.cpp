// =============================================================================
// curlExample - Fetch and display a JSON post over HTTPS with tcxCurl HttpClient.
// =============================================================================
// Fetches data from a public JSON API and displays the results.
// Press SPACE to fetch a new random entry.
// =============================================================================

#include <TrussC.h>
#include <tcxCurl.h>
#include <fstream>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

using namespace std;
using namespace tc;
using namespace tcx;

class tcApp : public tc::App {
public:
    tcx::curl::HttpClient client;
    string title = "Press SPACE to fetch data";
    string body;
    string status = "Ready";
    int entryId = 1;
    bool nestedCalled = false, nestedPassed = false;
    bool loopbackMode = false;

    void setup() override {
#ifdef __EMSCRIPTEN__
        // Optional loopback fixture for the browser regression check.
        const char* loopback = emscripten_run_script_string(
            "new URLSearchParams(location.search).get('tcCurlLoopback') || ''");
        if (loopback && *loopback) {
            client.setBaseUrl(loopback);
            loopbackMode = true;
            title = "Press T to run loopback checks";
            return;
        }
#endif
        // JSONPlaceholder: free fake API for testing
        client.setBaseUrl("https://jsonplaceholder.typicode.com");
        fetchEntry();
    }

    void fetchEntry() {
        status = "Fetching...";
        auto res = client.get("/posts/" + to_string(entryId));

        if (res.ok()) {
            auto data = res.json();
            title = data.value("title", "(no title)");
            body = data.value("body", "");
            status = "OK (status " + to_string(res.statusCode) + ")";
        } else {
            title = "Error";
            body = res.error.empty() ? "HTTP " + to_string(res.statusCode) : res.error;
            status = "Failed";
        }
    }

    void draw() override {
        clear(0.1f);

        setColor(0.5f);
        drawBitmapString("tcxCurl Example - HTTPS GET", 20, 24);
        drawBitmapString("Status: " + status, 20, 48);

        setColor(1.0f, 0.85f, 0.4f);
        drawBitmapString("Post #" + to_string(entryId), 20, 80);

        setColor(1.0f);
        drawBitmapString(title, 20, 108);

        setColor(0.7f);
        drawBitmapString(body, 20, 136);

        setColor(0.4f);
        drawBitmapString("[SPACE] Fetch next  [R] Refetch current", 20, getHeight() - 24);
    }

    void checkLoopback() {
        bool passed = true;
        auto check = [&](const string& name, bool success) {
            logNotice("tcxCurl Web") << name << (success ? " PASS" : " FAIL");
            passed = passed && success;
        };
        auto response = client.get("/200");
        check("200 body", response.statusCode == 200 && response.body == "tcxCurl loopback OK");
        check("404", client.get("/404").statusCode == 404);
        check("redirect", client.get("/redirect").body == "tcxCurl loopback OK");
        for (const auto* method : {"POST", "PUT", "PATCH", "DELETE"}) {
            response = client.request(method, "/echo", string("a\0b", 3));
            check(method, response.ok() && response.body == string("a\0b", 3));
        }
#ifdef __EMSCRIPTEN__
        response = client.get("/no-cors");
        check("CORS", response.statusCode == 0 && response.body.empty() && response.error.find("CORS") != string::npos);
        logNotice("tcxCurl Web") << response.error;
#endif
        client.setResponseLimit(131072);
        response = client.get("/over-limit");
        check("over-limit", response.statusCode == 0 && response.body.empty() &&
            response.error == "HTTP response exceeded its memory limit");
        logNotice("tcxCurl Web") << response.error;
        client.setResponseLimit(64 * 1024 * 1024);
        const string uploadPath = "tcxcurl-loopback-upload.bin";
        { ofstream file(uploadPath, ios::binary); file << "upload bytes"; }
        response = client.uploadFile("/echo", uploadPath);
        check("upload", response.ok() && response.body.find("upload bytes") != string::npos);
        std::remove(uploadPath.c_str());
        client.setTimeout(1);
#ifdef __EMSCRIPTEN__
        nestedCalled = nestedPassed = false;
        emscripten_async_call([](void* context) {
            auto& test = *static_cast<tcApp*>(context);
            const auto result = test.client.get("/200");
            test.nestedCalled = true;
            test.nestedPassed = result.statusCode == 0 && result.error.find("Asyncify wait") != string::npos;
        }, this, 0);
#endif
        response = client.get("/slow");
        check("timeout", response.statusCode == 0 && !response.error.empty());
#ifdef __EMSCRIPTEN__
        check("nested wait", nestedCalled && nestedPassed);
#endif
        client.setTimeout(30);
#ifdef __EMSCRIPTEN__
        size_t warnings = 0;
        string warning;
        auto listener = getLogger().onLog.listen([&](LogEventArgs& event) {
            if (event.level == LogLevel::Warning) {
                ++warnings;
                warning = event.message;
            }
        });
        client.setVerbose(true);
        response = client.get("/200");
        check("verbose options", response.ok() && response.body == "tcxCurl loopback OK" &&
            warnings == 1 && warning.find("verbose mode has no effect on Web") != string::npos);
        { ofstream file(uploadPath, ios::binary); file << "upload bytes"; }
        warnings = 0;
        response = client.uploadFile("/echo", uploadPath);
        check("verbose upload options", response.ok() && response.body.find("upload bytes") != string::npos &&
            warnings == 1 && warning.find("verbose mode has no effect on Web") != string::npos);
        std::remove(uploadPath.c_str());
        for (bool verbose : {false, true}) {
            client.setVerbose(verbose);
            for (int options : {1, 2, 3}) {
                client.setTlsCACertificate(options & 1 ? "test PEM" : "");
                client.setFollowRedirects(!(options & 2));
                auto rejected = [&]() {
                    return response.statusCode == 0 && response.body.empty() &&
                        response.error.find("Web HTTP does not support:") != string::npos &&
                        (response.error.find("CA certificate") != string::npos) == bool(options & 1) &&
                        (response.error.find("setFollowRedirects(false)") != string::npos) == bool(options & 2) &&
                        response.error.find("verbose") == string::npos && warnings == 1 &&
                        warning.find("request rejected before sending") != string::npos &&
                        (warning.find("verbose mode has no effect on Web") != string::npos) == verbose;
                };
                warnings = 0;
                response = client.get("/200");
                check("unsupported options", rejected());
                warnings = 0;
                response = client.uploadFile("/echo", "missing-file");
                check("unsupported upload options", rejected());
            }
        }
        client.setTlsCACertificate("");
        client.setFollowRedirects(true);
        client.setVerbose(false);
#endif
        check("recovery", client.get("/200").ok());
        status = passed ? "tcxCurl loopback PASS" : "tcxCurl loopback FAIL";
        logNotice("tcxCurl Web") << status;
    }

    void keyPressed(int key) override {
        if ((key == 't' || key == 'T') && loopbackMode) { checkLoopback(); return; }
        if (key == ' ') {
            entryId = (entryId % 100) + 1;
            fetchEntry();
        } else if (key == 'r' || key == 'R') {
            fetchEntry();
        }
    }
};

int main() {
    WindowSettings settings;
    settings.width = 640;
    settings.height = 320;
    settings.title = "curlExample";

    return TC_RUN_APP(tcApp, settings);
}
