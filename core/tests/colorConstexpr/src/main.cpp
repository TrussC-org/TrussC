#include <TrussC.h>
#include "../../common/tcCoreTest.h"

using namespace tc;

namespace {
constexpr Color defaultColor;
constexpr Color rgba(0.25f, 0.5f, 0.75f, 0.125f);
constexpr Color gray(0.5f);
constexpr Color grayAlpha(0.25f, 0.75f);
constexpr Color bg = colors::red;
static_assert(defaultColor.r == 0 && defaultColor.g == 0 &&
              defaultColor.b == 0 && defaultColor.a == 1);
static_assert(rgba.r == 0.25f && rgba.g == 0.5f && rgba.b == 0.75f && rgba.a == 0.125f);
static_assert(gray.r == 0.5f && gray.g == gray.r && gray.b == gray.r && gray.a == 1);
static_assert(grayAlpha.r == 0.25f && grayAlpha.g == grayAlpha.r &&
              grayAlpha.b == grayAlpha.r && grayAlpha.a == 0.75f);
static_assert(bg.r == 1 && bg.g == 0 && bg.b == 0 && bg.a == 1);
static_assert(colors::transparent.a == 0 && colors::white.a == 1);
static_assert(colors::gray.r == colors::grey.r && colors::gray.r == 0.501961f);
} // namespace

TC_CORE_TEST_MAIN() {
    return 0; // The assertions are checked when the test is compiled.
}
