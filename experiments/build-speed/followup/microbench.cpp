#include <TrussC.h>
#include <chrono>
#include <iostream>
#include <cstdlib>
// Model applications that spawn/destroy Nodes every frame: intentionally
// bounded empty Nodes, not drawing, async callbacks, or JSON I/O.
int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "abi") {
        std::cout << "Color " << sizeof(trussc::Color) << " " << alignof(trussc::Color)
                  << " Node " << sizeof(trussc::Node) << " " << alignof(trussc::Node)
                  << " App " << sizeof(trussc::App) << " " << alignof(trussc::App)
                  << " JsonWriteReflector " << sizeof(trussc::JsonWriteReflector)
                  << " " << alignof(trussc::JsonWriteReflector) << '\n';
        return 0;
    }
    const int count = argc > 1 ? std::atoi(argv[1]) : 100000;
    if (argc > 2 && std::string(argv[2]) == "json") {
        trussc::JsonWriteReflector writer;
        auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < count; ++i) {
            float value = float(i);
            writer.visit("value", value);
        }
        std::cout << std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()
                  << " " << writer.members.dump() << '\n';
        return 0;
    }
    auto start = std::chrono::steady_clock::now();
    uint64_t sum = 0;
    for (int i = 0; i < count; ++i) {
        auto node = std::make_shared<trussc::Node>();
        sum += node->getInstanceId();
    }
    std::cout << std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()
              << " " << sum << '\n';
}
