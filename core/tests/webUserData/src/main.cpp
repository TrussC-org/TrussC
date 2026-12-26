#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <fstream>
#include <limits>

using namespace tc;
namespace {
class UserDataProbe : public App {
public:
    void setup() override {
        const auto path = getUserDataPath("counter.txt");
        unsigned counter = 0;
        {
            std::ifstream input(path);
            if (input && (!(input >> counter) || counter == std::numeric_limits<unsigned>::max())) {
                logError("webUserData") << "FAIL invalid counter";
                return;
            }
        }
        ++counter;
        if (!saveTextFile(path, std::to_string(counter))) {
            logError("webUserData") << "FAIL write counter";
            return;
        }
        logNotice("webUserData") << "RUN " << counter;
        logNotice("webUserData") << "PASS counter saved";
    }
};
} // namespace
TC_CORE_TEST_MAIN() {
#ifdef __EMSCRIPTEN__
    return runApp<UserDataProbe>();
#else
    logNotice("webUserData") << "SKIP reload check requires a Web browser";
    return 0;
#endif
}
