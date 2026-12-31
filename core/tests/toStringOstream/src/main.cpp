#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../../../addons/tcxMidi/src/tcxMidiConstants.h"

#include <cstdio>
#include <sstream>

using namespace tc;

namespace {
int failures = 0;
void check(const char* name, bool passed) {
    std::printf("%s: %s\n", name, passed ? "PASS" : "FAIL");
    if (!passed) ++failures;
}
template <class T>
void checkValue(const char* name, const T& value, const char* expected) {
    std::ostringstream out;
    out << value;
    check(name, out.str() == expected && toString(value) == expected);
}
template <class T>
concept Streamable = requires(std::ostream& out, const T& value) { out << value; };
static_assert(!Streamable<Mat3> && !Streamable<Mat4>);
} // namespace

// Outside the anonymous namespace: clang's enum reflection does not name
// enumerators of an enum declared in one.
enum class Reflected { Below = -2, Above = 7 };
enum class Labeled { First, Second, Missing };
TC_ENUM_LABELS(Labeled, "custom first", "custom second", nullptr)
enum Numbered { Seven = 7 };
enum class Custom { A };
std::ostream& operator<<(std::ostream& out, Custom) { return out << "app's own"; }

TC_CORE_TEST_MAIN() {
    checkValue("Vec2", Vec2{1, 2}, "(1, 2)");
    checkValue("Vec3", Vec3{1, 2, 3}, "(1, 2, 3)");
    checkValue("Vec4", Vec4{1, 2, 3, 4}, "(1, 2, 3, 4)");
    checkValue("IVec2", IVec2{1, -2}, "(1, -2)");
    checkValue("IVec3", IVec3{1, -2, 3}, "(1, -2, 3)");
    checkValue("Color", Color{1, 0.5f, 0, 0.25f}, "(1, 0.5, 0, 0.25)");
    checkValue("ColorHSB", ColorHSB{0.5f, 1, 0.25f, 0}, "(0.5, 1, 0.25, 0)");
    checkValue("ColorLinear", ColorLinear{2, 0.5f, 0, 1}, "(2, 0.5, 0, 1)");
    checkValue("ColorOKLab", ColorOKLab{0.5f, -0.25f, 0.125f, 1}, "(0.5, -0.25, 0.125, 1)");
    checkValue("ColorOKLCH", ColorOKLCH{0.5f, 0.25f, 0.125f, 1}, "(0.5, 0.25, 0.125, 1)");
    checkValue("Quaternion member order", Quaternion{1, 2, 3, 4}, "(1, 2, 3, 4)");
    checkValue("Rect", Rect{1, 2, 3, 4}, "(1, 2, 3, 4)");
    check("precision applies to every vector component", toString(Vec2{120, 45}, 1) == "(120.0, 45.0)");
    check("width pads first component", toString(Vec2{1, 2}, 3, '0') == "(001, 2)");
    check("precision plus width", toString(Vec2{1, 2}, 1, 5, '0') == "(001.0, 2.0)");
    check("vector of Vec2", toString(std::vector<Vec2>{{1, 2}, {3, 4}}) == "{(1, 2), (3, 4)}");
    check("empty vector", toString(std::vector<Vec2>{}) == "{}");
    check("bool", toString(true) == "true" && toString(false) == "false");
    check("bool formatting overloads", toString(true, 1) == "true" && toString(false, 7, '_') == "__false" && toString(true, 1, 6, '_') == "__true");
    check("numeric bool conversion", toString(int(true)) == "1");
    check("reflected enum", toString(Reflected::Below) == "Below" && toString(Reflected::Above) == "Above");
    check("built-in enums", toString(BlendMode::Add) == "Add" && toString(EaseType::Cubic) == "Cubic");
    check("explicit enum labels win", toString(Labeled::First) == "custom first");
    check("unknown enum values", toString(static_cast<Reflected>(10000)) == "?" && toString(static_cast<Labeled>(10000)) == "?" && toString(Labeled::Missing) == "?");
    check("enum formatting overloads", toString(Labeled::Second, 1) == "custom second" && toString(Reflected::Above, 7, '_') == "__Above" && toString(Reflected::Above, 1, 7, '_') == "__Above");
    check("unscoped enum remains numeric", toString(Seven) == "7");
    check("enum with its own operator<< keeps it", toString(Custom::A) == "app's own");
    const fs::path path = utf8ToPath("folder with spaces/日本語.txt");
    const std::string pathText = internal::pathToDisplayUtf8(path);
    check("path without quotes", toString(path) == pathText);
    check("path formatting overloads", toString(path, 1) == pathText && toString(path, 1, '_') == pathText && toString(path, 1, 1, '_') == pathText);
    check("path vector", toString(std::vector<fs::path>{path}) == "{" + pathText + "}");
    check("bool vector", toString(std::vector<bool>{true, false}) == "{true, false}");
    check("enum vector", toString(std::vector<Labeled>{Labeled::First}) == "{custom first}");
    using tc::toString;
    using tcx::midi::toString;
    check("addon non-template overload", std::string(toString(tcx::midi::Status::NoteOn)) == "NoteOn");
    std::string message;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& event) { message = event.message; });
    logNotice() << true;
    check("LogStream bool remains 1", message == "1");
    logNotice() << false;
    check("LogStream bool remains 0", message == "0");
    logNotice() << EaseType::Cubic << ' ' << Labeled::First << ' ' << static_cast<Labeled>(10000) << ' ' << Seven;
    check("LogStream enums", message == "Cubic custom first ? 7");
    logNotice() << Custom::A;
    check("LogStream enum with its own operator<< keeps it", message == "app's own");
    logNotice() << path;
    check("LogStream path matches toString", message == pathText);
    logNotice() << Vec2{1, 2} << ' ' << Color{1, 0.5f, 0, 1};
    check("LogStream math and color", message == "(1, 2) (1, 0.5, 0, 1)");
    std::ostringstream standard;
    standard << true << ' ' << false;
    check("standard bool stream unchanged", standard.str() == "1 0");
    return failures ? 1 : 0;
}
