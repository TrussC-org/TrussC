// AUTO-GENERATED usertype bindings from reference-data.json by luagen-types.js
#include "tcxLua.h"
#include "TrussC.h"
using namespace trussc;
using namespace std;
// Abstract bases (e.g. VideoPlayerBase) expose members but cannot be constructed.
// An empty guarded constructor list must not enable sol2's automatic default ctor.
namespace {
template<typename Owner, typename... Signatures>
auto tcxLuaConstructors() {
    if constexpr (std::is_abstract_v<Owner> || sizeof...(Signatures) == 0) return sol::no_constructor;
    else return sol::constructors<Signatures...>();
}
}
namespace { struct TcxLuaColorsTable {}; }   // tag for the `colors` constant table
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4996)
#else
#pragma GCC diagnostic push
#pragma clang diagnostic push
// Lua retains deprecated compatibility names, including inherited ones.
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
void tcxLuaGenShard_00(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_01(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_02(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_03(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_04(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_05(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_06(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_07(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_08(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_09(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_10(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_11(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_12(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_13(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_14(const std::shared_ptr<sol::state>& lua);
void tcxLuaGenShard_15(const std::shared_ptr<sol::state>& lua);
void tcx::lua::Bindings::setGeneratedTypeBindings(const std::shared_ptr<sol::state>& lua) {
    tcxLuaGenShard_00(lua);
    tcxLuaGenShard_01(lua);
    tcxLuaGenShard_02(lua);
    tcxLuaGenShard_03(lua);
    tcxLuaGenShard_04(lua);
    tcxLuaGenShard_05(lua);
    tcxLuaGenShard_06(lua);
    tcxLuaGenShard_07(lua);
    tcxLuaGenShard_08(lua);
    tcxLuaGenShard_09(lua);
    tcxLuaGenShard_10(lua);
    tcxLuaGenShard_11(lua);
    tcxLuaGenShard_12(lua);
    tcxLuaGenShard_13(lua);
    tcxLuaGenShard_14(lua);
    tcxLuaGenShard_15(lua);
    // constants
    (*lua)["Baseline"] = trussc::Baseline;
    (*lua)["Bottom"] = trussc::Bottom;
    (*lua)["Center"] = trussc::Center;
    (*lua)["EVENT_DRIVEN"] = trussc::EVENT_DRIVEN;
    (*lua)["HALF_TAU"] = trussc::HALF_TAU;
    (*lua)["KEY_BACKSPACE"] = trussc::KEY_BACKSPACE;
    (*lua)["KEY_DELETE"] = trussc::KEY_DELETE;
    (*lua)["KEY_DOWN"] = trussc::KEY_DOWN;
    (*lua)["KEY_ENTER"] = trussc::KEY_ENTER;
    (*lua)["KEY_ESCAPE"] = trussc::KEY_ESCAPE;
    (*lua)["KEY_F1"] = trussc::KEY_F1;
    (*lua)["KEY_F10"] = trussc::KEY_F10;
    (*lua)["KEY_F11"] = trussc::KEY_F11;
    (*lua)["KEY_F12"] = trussc::KEY_F12;
    (*lua)["KEY_F2"] = trussc::KEY_F2;
    (*lua)["KEY_F3"] = trussc::KEY_F3;
    (*lua)["KEY_F4"] = trussc::KEY_F4;
    (*lua)["KEY_F5"] = trussc::KEY_F5;
    (*lua)["KEY_F6"] = trussc::KEY_F6;
    (*lua)["KEY_F7"] = trussc::KEY_F7;
    (*lua)["KEY_F8"] = trussc::KEY_F8;
    (*lua)["KEY_F9"] = trussc::KEY_F9;
    (*lua)["KEY_LEFT"] = trussc::KEY_LEFT;
    (*lua)["KEY_LEFT_ALT"] = trussc::KEY_LEFT_ALT;
    (*lua)["KEY_LEFT_CONTROL"] = trussc::KEY_LEFT_CONTROL;
    (*lua)["KEY_LEFT_SHIFT"] = trussc::KEY_LEFT_SHIFT;
    (*lua)["KEY_LEFT_SUPER"] = trussc::KEY_LEFT_SUPER;
    (*lua)["KEY_RIGHT"] = trussc::KEY_RIGHT;
    (*lua)["KEY_RIGHT_ALT"] = trussc::KEY_RIGHT_ALT;
    (*lua)["KEY_RIGHT_CONTROL"] = trussc::KEY_RIGHT_CONTROL;
    (*lua)["KEY_RIGHT_SHIFT"] = trussc::KEY_RIGHT_SHIFT;
    (*lua)["KEY_RIGHT_SUPER"] = trussc::KEY_RIGHT_SUPER;
    (*lua)["KEY_SPACE"] = trussc::KEY_SPACE;
    (*lua)["KEY_TAB"] = trussc::KEY_TAB;
    (*lua)["KEY_UP"] = trussc::KEY_UP;
    (*lua)["Left"] = trussc::Left;
    (*lua)["MOUSE_BUTTON_LEFT"] = trussc::MOUSE_BUTTON_LEFT;
    (*lua)["MOUSE_BUTTON_MIDDLE"] = trussc::MOUSE_BUTTON_MIDDLE;
    (*lua)["MOUSE_BUTTON_RIGHT"] = trussc::MOUSE_BUTTON_RIGHT;
    (*lua)["PI"] = trussc::PI;
    (*lua)["QUARTER_TAU"] = trussc::QUARTER_TAU;
    (*lua)["Right"] = trussc::Right;
    (*lua)["TAU"] = trussc::TAU;
    (*lua)["Top"] = trussc::Top;
    (*lua)["VSYNC"] = trussc::VSYNC;
    {
        sol::usertype<TcxLuaColorsTable> t = lua->new_usertype<TcxLuaColorsTable>("colors");
        t["white"] = sol::var(trussc::colors::white);
        t["black"] = sol::var(trussc::colors::black);
        t["red"] = sol::var(trussc::colors::red);
        t["green"] = sol::var(trussc::colors::green);
        t["blue"] = sol::var(trussc::colors::blue);
        t["yellow"] = sol::var(trussc::colors::yellow);
        t["cyan"] = sol::var(trussc::colors::cyan);
        t["magenta"] = sol::var(trussc::colors::magenta);
        t["transparent"] = sol::var(trussc::colors::transparent);
        t["gray"] = sol::var(trussc::colors::gray);
        t["grey"] = sol::var(trussc::colors::grey);
        t["darkGray"] = sol::var(trussc::colors::darkGray);
        t["darkGrey"] = sol::var(trussc::colors::darkGrey);
        t["dimGray"] = sol::var(trussc::colors::dimGray);
        t["dimGrey"] = sol::var(trussc::colors::dimGrey);
        t["lightGray"] = sol::var(trussc::colors::lightGray);
        t["lightGrey"] = sol::var(trussc::colors::lightGrey);
        t["silver"] = sol::var(trussc::colors::silver);
        t["gainsboro"] = sol::var(trussc::colors::gainsboro);
        t["whiteSmoke"] = sol::var(trussc::colors::whiteSmoke);
        t["darkRed"] = sol::var(trussc::colors::darkRed);
        t["fireBrick"] = sol::var(trussc::colors::fireBrick);
        t["crimson"] = sol::var(trussc::colors::crimson);
        t["indianRed"] = sol::var(trussc::colors::indianRed);
        t["lightCoral"] = sol::var(trussc::colors::lightCoral);
        t["salmon"] = sol::var(trussc::colors::salmon);
        t["darkSalmon"] = sol::var(trussc::colors::darkSalmon);
        t["lightSalmon"] = sol::var(trussc::colors::lightSalmon);
        t["orange"] = sol::var(trussc::colors::orange);
        t["darkOrange"] = sol::var(trussc::colors::darkOrange);
        t["orangeRed"] = sol::var(trussc::colors::orangeRed);
        t["tomato"] = sol::var(trussc::colors::tomato);
        t["coral"] = sol::var(trussc::colors::coral);
        t["gold"] = sol::var(trussc::colors::gold);
        t["goldenRod"] = sol::var(trussc::colors::goldenRod);
        t["darkGoldenRod"] = sol::var(trussc::colors::darkGoldenRod);
        t["paleGoldenRod"] = sol::var(trussc::colors::paleGoldenRod);
        t["lightGoldenRodYellow"] = sol::var(trussc::colors::lightGoldenRodYellow);
        t["khaki"] = sol::var(trussc::colors::khaki);
        t["darkKhaki"] = sol::var(trussc::colors::darkKhaki);
        t["lime"] = sol::var(trussc::colors::lime);
        t["limeGreen"] = sol::var(trussc::colors::limeGreen);
        t["lightGreen"] = sol::var(trussc::colors::lightGreen);
        t["paleGreen"] = sol::var(trussc::colors::paleGreen);
        t["darkGreen"] = sol::var(trussc::colors::darkGreen);
        t["forestGreen"] = sol::var(trussc::colors::forestGreen);
        t["seaGreen"] = sol::var(trussc::colors::seaGreen);
        t["mediumSeaGreen"] = sol::var(trussc::colors::mediumSeaGreen);
        t["darkSeaGreen"] = sol::var(trussc::colors::darkSeaGreen);
        t["lightSeaGreen"] = sol::var(trussc::colors::lightSeaGreen);
        t["springGreen"] = sol::var(trussc::colors::springGreen);
        t["mediumSpringGreen"] = sol::var(trussc::colors::mediumSpringGreen);
        t["greenYellow"] = sol::var(trussc::colors::greenYellow);
        t["yellowGreen"] = sol::var(trussc::colors::yellowGreen);
        t["chartreuse"] = sol::var(trussc::colors::chartreuse);
        t["lawnGreen"] = sol::var(trussc::colors::lawnGreen);
        t["olive"] = sol::var(trussc::colors::olive);
        t["oliveDrab"] = sol::var(trussc::colors::oliveDrab);
        t["darkOliveGreen"] = sol::var(trussc::colors::darkOliveGreen);
        t["aqua"] = sol::var(trussc::colors::aqua);
        t["aquamarine"] = sol::var(trussc::colors::aquamarine);
        t["mediumAquaMarine"] = sol::var(trussc::colors::mediumAquaMarine);
        t["darkCyan"] = sol::var(trussc::colors::darkCyan);
        t["teal"] = sol::var(trussc::colors::teal);
        t["lightCyan"] = sol::var(trussc::colors::lightCyan);
        t["turquoise"] = sol::var(trussc::colors::turquoise);
        t["mediumTurquoise"] = sol::var(trussc::colors::mediumTurquoise);
        t["darkTurquoise"] = sol::var(trussc::colors::darkTurquoise);
        t["paleTurquoise"] = sol::var(trussc::colors::paleTurquoise);
        t["navy"] = sol::var(trussc::colors::navy);
        t["darkBlue"] = sol::var(trussc::colors::darkBlue);
        t["mediumBlue"] = sol::var(trussc::colors::mediumBlue);
        t["royalBlue"] = sol::var(trussc::colors::royalBlue);
        t["steelBlue"] = sol::var(trussc::colors::steelBlue);
        t["blueSteel"] = sol::var(trussc::colors::blueSteel);
        t["lightSteelBlue"] = sol::var(trussc::colors::lightSteelBlue);
        t["dodgerBlue"] = sol::var(trussc::colors::dodgerBlue);
        t["deepSkyBlue"] = sol::var(trussc::colors::deepSkyBlue);
        t["skyBlue"] = sol::var(trussc::colors::skyBlue);
        t["lightSkyBlue"] = sol::var(trussc::colors::lightSkyBlue);
        t["lightBlue"] = sol::var(trussc::colors::lightBlue);
        t["powderBlue"] = sol::var(trussc::colors::powderBlue);
        t["cornflowerBlue"] = sol::var(trussc::colors::cornflowerBlue);
        t["cadetBlue"] = sol::var(trussc::colors::cadetBlue);
        t["midnightBlue"] = sol::var(trussc::colors::midnightBlue);
        t["aliceBlue"] = sol::var(trussc::colors::aliceBlue);
        t["purple"] = sol::var(trussc::colors::purple);
        t["darkMagenta"] = sol::var(trussc::colors::darkMagenta);
        t["darkViolet"] = sol::var(trussc::colors::darkViolet);
        t["blueViolet"] = sol::var(trussc::colors::blueViolet);
        t["indigo"] = sol::var(trussc::colors::indigo);
        t["slateBlue"] = sol::var(trussc::colors::slateBlue);
        t["darkSlateBlue"] = sol::var(trussc::colors::darkSlateBlue);
        t["mediumSlateBlue"] = sol::var(trussc::colors::mediumSlateBlue);
        t["mediumPurple"] = sol::var(trussc::colors::mediumPurple);
        t["darkOrchid"] = sol::var(trussc::colors::darkOrchid);
        t["mediumOrchid"] = sol::var(trussc::colors::mediumOrchid);
        t["orchid"] = sol::var(trussc::colors::orchid);
        t["violet"] = sol::var(trussc::colors::violet);
        t["plum"] = sol::var(trussc::colors::plum);
        t["thistle"] = sol::var(trussc::colors::thistle);
        t["lavender"] = sol::var(trussc::colors::lavender);
        t["fuchsia"] = sol::var(trussc::colors::fuchsia);
        t["pink"] = sol::var(trussc::colors::pink);
        t["lightPink"] = sol::var(trussc::colors::lightPink);
        t["hotPink"] = sol::var(trussc::colors::hotPink);
        t["deepPink"] = sol::var(trussc::colors::deepPink);
        t["mediumVioletRed"] = sol::var(trussc::colors::mediumVioletRed);
        t["paleVioletRed"] = sol::var(trussc::colors::paleVioletRed);
        t["brown"] = sol::var(trussc::colors::brown);
        t["maroon"] = sol::var(trussc::colors::maroon);
        t["saddleBrown"] = sol::var(trussc::colors::saddleBrown);
        t["sienna"] = sol::var(trussc::colors::sienna);
        t["chocolate"] = sol::var(trussc::colors::chocolate);
        t["peru"] = sol::var(trussc::colors::peru);
        t["sandyBrown"] = sol::var(trussc::colors::sandyBrown);
        t["burlyWood"] = sol::var(trussc::colors::burlyWood);
        t["tan"] = sol::var(trussc::colors::tan);
        t["rosyBrown"] = sol::var(trussc::colors::rosyBrown);
        t["snow"] = sol::var(trussc::colors::snow);
        t["honeyDew"] = sol::var(trussc::colors::honeyDew);
        t["mintCream"] = sol::var(trussc::colors::mintCream);
        t["azure"] = sol::var(trussc::colors::azure);
        t["ghostWhite"] = sol::var(trussc::colors::ghostWhite);
        t["floralWhite"] = sol::var(trussc::colors::floralWhite);
        t["ivory"] = sol::var(trussc::colors::ivory);
        t["antiqueWhite"] = sol::var(trussc::colors::antiqueWhite);
        t["linen"] = sol::var(trussc::colors::linen);
        t["lavenderBlush"] = sol::var(trussc::colors::lavenderBlush);
        t["mistyRose"] = sol::var(trussc::colors::mistyRose);
        t["oldLace"] = sol::var(trussc::colors::oldLace);
        t["seaShell"] = sol::var(trussc::colors::seaShell);
        t["beige"] = sol::var(trussc::colors::beige);
        t["cornsilk"] = sol::var(trussc::colors::cornsilk);
        t["lemonChiffon"] = sol::var(trussc::colors::lemonChiffon);
        t["lightYellow"] = sol::var(trussc::colors::lightYellow);
        t["wheat"] = sol::var(trussc::colors::wheat);
        t["moccasin"] = sol::var(trussc::colors::moccasin);
        t["peachPuff"] = sol::var(trussc::colors::peachPuff);
        t["papayaWhip"] = sol::var(trussc::colors::papayaWhip);
        t["blanchedAlmond"] = sol::var(trussc::colors::blanchedAlmond);
        t["bisque"] = sol::var(trussc::colors::bisque);
        t["navajoWhite"] = sol::var(trussc::colors::navajoWhite);
        t["slateGray"] = sol::var(trussc::colors::slateGray);
        t["slateGrey"] = sol::var(trussc::colors::slateGrey);
        t["lightSlateGray"] = sol::var(trussc::colors::lightSlateGray);
        t["lightSlateGrey"] = sol::var(trussc::colors::lightSlateGrey);
        t["darkSlateGray"] = sol::var(trussc::colors::darkSlateGray);
        t["darkSlateGrey"] = sol::var(trussc::colors::darkSlateGrey);
    }
}
#ifdef _MSC_VER
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#pragma clang diagnostic pop
#endif
