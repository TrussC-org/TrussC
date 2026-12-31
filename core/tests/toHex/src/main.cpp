#include <tc/utils/tcUtils.h>
#include "../../common/tcCoreTest.h"

#include <cstdio>
#include <cstdint>
#include <string>

namespace {
int failures = 0;
void check(const char* name, bool passed) {
    std::printf("%s: %s\n", name, passed ? "PASS" : "FAIL");
    if (!passed) ++failures;
}
} // namespace

TC_CORE_TEST_MAIN() {
    using trussc::toHex;
    check("uint8_t is numeric", toHex(uint8_t{0x41}) == "41");
    check("uint8_t is zero-padded", toHex(uint8_t{10}) == "0A");
    check("char is numeric", toHex('A') == "41");
    check("char is zero-padded", toHex(char{10}) == "0A");
    check("signed char is zero-padded", toHex(static_cast<signed char>(10)) == "0A");
    check("signed char uses byte value", toHex(static_cast<signed char>(-1)) == "FF");
    check("signed char high bit", toHex(static_cast<signed char>(-128)) == "80");
    check("char uses byte value", toHex(static_cast<char>(-1)) == "FF");
    const uint8_t byte = 10;
    check("const byte", toHex(byte) == "0A");
    check("all unsigned byte values", [] {
        constexpr char digits[] = "0123456789ABCDEF";
        for (unsigned int value = 0; value < 256; ++value) {
            const std::string expected{digits[value >> 4], digits[value & 15]};
            if (toHex(static_cast<unsigned char>(value)) != expected) return false;
        }
        return true;
    }());
    check("int unchanged", toHex(65) == "41" && toHex(10) == "A" && toHex(0) == "0");
    check("explicit int width unchanged", toHex(10, 4) == "000A" && toHex(0x123, 2) == "123");
    check("other numeric template unchanged", toHex(10u) == "A" && toHex(65LL) == "41");
    check("string bytes unchanged", toHex(std::string("AB")) == "4142" && toHex(std::string()) == "");
    check("string literal unchanged", toHex("AB") == "AB");
    return failures ? 1 : 0;
}
