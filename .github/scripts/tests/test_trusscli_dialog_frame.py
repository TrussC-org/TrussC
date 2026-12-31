"""Exercise the real Hub frame draw list at every Hub zoom and HiDPI density."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


@unittest.skipUnless(shutil.which('c++'), 'needs a C++ compiler')
class DialogFrameTests(unittest.TestCase):
    def test_physical_pixels_padding_and_corner_coverage(self):
        with tempfile.TemporaryDirectory(prefix='hub-frame-') as scratch:
            source = Path(scratch) / 'frame.cpp'
            source.write_text(r'''
#include "imgui.h"
#include "imgui_internal.h"
#include "Card.h"
#include <cassert>
#include <map>
#include <utility>
void ImGuiTcHook_ItemValue(const ImGuiTcItemValue*) {}
unsigned int ImGuiTcHook_ItemEntry(ImGuiTcItemValue*) { return 0; }
int main() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1200, 1200);
    unsigned char* data; int width, height;
    io.Fonts->GetTexDataAsRGBA32(&data, &width, &height);
    for (float dpi : {1.f, 1.25f, 1.5f, 2.f}) {
        io.DisplayFramebufferScale = ImVec2(dpi, dpi);
        for (float zoom : {.8f, .9f, 1.f, 1.1f, 1.25f, 1.5f}) {
            for (bool large : {false, true}) {
                for (bool title : {false, true}) {
                    auto& style = ImGui::GetStyle();
                    style = ImGuiStyle();
                    style.ScaleAllSizes(zoom * (large ? 1.25f : 1.f));
                    style.FontScaleMain = zoom * (large ? 1.5f : 1.f);
                    style.WindowBorderSize = style.FrameBorderSize = 0;
                    ImGui::NewFrame();
                    ImGui::SetNextWindowPos(ImVec2(100.3f, 100.7f));
                    ImGui::SetNextWindowSize(ImVec2(400 * zoom, 300 * zoom));
                    ImGui::Begin("frame", nullptr, title ? 0 : ImGuiWindowFlags_NoTitleBar);
                    auto* window = ImGui::GetCurrentWindow();
                    auto* draw = window->DrawList;
                    const auto cursor = ImGui::GetCursorScreenPos();
                    const auto size = window->Size;
                    const auto padding = window->WindowPadding;
                    const int start = draw->VtxBuffer.Size;
                    gui2::dialogFrame();
                    assert(cursor.x == ImGui::GetCursorScreenPos().x && cursor.y == ImGui::GetCursorScreenPos().y);
                    assert(size.x == window->Size.x && size.y == window->Size.y);
                    assert(padding.x == window->WindowPadding.x && padding.y == window->WindowPadding.y);
                    // Four background strips + eight border strips (+ title rule).
                    if (draw->VtxBuffer.Size - start != (title ? 13 : 12) * 4) {
                        fprintf(stderr, "dpi %f zoom %f title %d vertices %d\n", dpi, zoom, title, draw->VtxBuffer.Size - start);
                        return 1;
                    }
                    std::map<std::pair<int, int>, int> coverage;
                    const auto ink = ImGui::GetColorU32(gui2::theme().palette.cardBorder);
                    for (int i = start; i < draw->VtxBuffer.Size; i += 4) {
                        const auto& a = draw->VtxBuffer[i];
                        const auto& b = draw->VtxBuffer[i + 2];
                        const float x0 = a.pos.x * dpi, y0 = a.pos.y * dpi;
                        const float x1 = b.pos.x * dpi, y1 = b.pos.y * dpi;
                        for (float edge : {x0, y0, x1, y1})
                            assert(std::abs(edge - std::round(edge)) < .001f);
                        if (a.col != ink) continue;
                        assert(std::abs(x1 - x0 - 1) < .001f || std::abs(y1 - y0 - 1) < .001f);
                        for (int y = std::lround(y0); y < std::lround(y1); ++y)
                            for (int x = std::lround(x0); x < std::lround(x1); ++x)
                                assert((++coverage[{x, y}] == 1)); // no doubled corners or rule joints
                    }
                    // Clear pixels between the outer and inner top-left corners.
                    const int x = std::lround(window->Pos.x * dpi);
                    const int y = std::lround(window->Pos.y * dpi);
                    const int step = int(gui2::dialogFrameGap) + 1;
                    assert(coverage.count({x, y}) && coverage.count({x - step, y - step}));
                    for (int d = 1; d < step; ++d) assert(!coverage.count({x - d, y - d}));
                    ImGui::End();
                    ImGui::Render();
                }
            }
        }
    }
    ImGui::DestroyContext();
}
''', encoding='utf-8')
            imgui = ROOT / 'addons/tcxImGui/src/imgui'
            binary = Path(scratch) / 'frame'
            result = subprocess.run(['c++', '-std=c++17', '-O0', '-I' + str(imgui),
                                     '-I' + str(ROOT / 'tools/trusscli/src/hub'), str(source),
                                     *[str(imgui / (name + '.cpp')) for name in
                                       ('imgui', 'imgui_draw', 'imgui_tables', 'imgui_widgets')],
                                     '-o', str(binary)], capture_output=True, text=True, encoding='utf-8')
            self.assertEqual(result.returncode, 0, result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True, encoding='utf-8')
            self.assertEqual(result.returncode, 0, result.stderr)
