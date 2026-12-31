#include <TrussC.h>
#include <tcxImGui.h>
#include <cstdio>

using namespace tc;
using namespace tcx::imgui;
namespace {
bool pixelPerfect = false, highDpi = true;
WindowSettings settings(const char* title) {
    return WindowSettings{}.setTitle(title).setSize(900, 420)
        .setPixelPerfect(pixelPerfect).setHighDpi(highDpi);
}
struct ImeApp : App {
    bool primary, enabled = true, closeOnComposition = false, movePanel = true;
    int position = 0;
    char text[4096] = {};
    std::weak_ptr<App> peer;
    std::shared_ptr<Window> companion;
    EventListener keys, composition;
    explicit ImeApp(bool first = true, std::weak_ptr<App> other = {}) : primary(first), peer(other) {}
    void setup() override {
        getWindow()->setQuitOnClose(false);
        tcx::imgui::setup();
        ImGui::GetIO().IniFilename = nullptr;
#ifdef _WIN32
        // Installed Windows Japanese font; no bundled font or download needed.
        const auto font = systemFontPath("Meiryo");
        if (!font.empty()) ImGui::GetIO().FontDefault =
            ImGui::GetIO().Fonts->AddFontFromFileTTF(pathToUtf8(font).c_str(), 18);
        else std::printf("%s: Meiryo unavailable; Japanese glyphs may be missing\n", getWindow()->getTitle().c_str());
#endif
        // Run before ImGui's keyboard consumption, including while InputText is active.
        keys = events().keyPressed.listen([this](KeyEventArgs& e) {
            if (e.key == SAPP_KEYCODE_F2) { enabled = !enabled; getWindow()->setImeEnabled(enabled); }
            if (e.key == SAPP_KEYCODE_F3) { position = (position + 1) % 3; movePanel = true; }
            if (e.key == SAPP_KEYCODE_F4) {
                auto owner = peer.lock();
                auto* other = primary ? companion.get() : (owner ? owner->getWindow() : nullptr);
                if (other && other->isOpen()) {
                    auto app = std::dynamic_pointer_cast<ImeApp>(other->getApp());
                    if (app) { app->enabled = !app->enabled; other->setImeEnabled(app->enabled); }
                }
            }
            if (e.key == SAPP_KEYCODE_F5) closeOnComposition = !closeOnComposition;
        }, -30);
        composition = events().imeComposition.listen([this](ImeCompositionEventArgs& e) {
            if (closeOnComposition && !e.text.empty()) getWindow()->close();
        });
        if (primary) {
            companion = createWindow(settings("ImGui IME B"));
            if (companion) { companion->setApp<ImeApp>(false, getWindow()->getApp()); }
        }
    }
    void draw() override {
        clear(0.08f, 0.09f, 0.12f);
        tcx::imgui::begin();
        if (movePanel) {
            ImGui::SetNextWindowPos(ImVec2(position == 1 ? 320.0f : 8.0f, position == 0 ? 8.0f : 180.0f));
            movePanel = false;
        }
        ImGui::SetNextWindowSize(ImVec2(550, 220), ImGuiCond_FirstUseEver);
        ImGui::Begin(getWindow()->getTitle().c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings);
        ImGui::Text("System | enabled=%d | close-on-snapshot=%d", enabled, closeOnComposition);
        ImGui::TextUnformatted("F2 IME on/off | F3 move panel | F4 toggle OTHER IME | F5 arm close");
        ImGui::TextUnformatted("Click Text; type, use Left/Right, drag panel, resize native window.");
        if (ImGui::InputText("Text", text, sizeof(text))) {
            std::printf("%s InputText=\"%s\"\n", getWindow()->getTitle().c_str(), text);
            std::fflush(stdout);
        }
        ImGui::End();
        tcx::imgui::end(); // tcxImGui forwards InputText's caret to the owning Window.
        // Keep the manual off switch effective after ImGui's text-input hint.
        if (!enabled) getWindow()->setImeEnabled(false);
    }
};
}
int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--pixel-perfect") pixelPerfect = true;
        if (std::string(argv[i]) == "--no-high-dpi") highDpi = false;
    }
    return TC_RUN_APP(ImeApp, settings("ImGui IME A"));
}
