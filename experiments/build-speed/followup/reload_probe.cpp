#include <TrussC.h>
#include <dlfcn.h>
#include <cstdio>
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    for (int generation = 0; generation < 3; ++generation) {
        void* handle = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
        if (!handle) { std::fprintf(stderr, "%s\n", dlerror()); return 1; }
        auto create = reinterpret_cast<trussc::App*(*)()>(dlsym(handle,"tcHotReloadCreateApp"));
        auto destroy = reinterpret_cast<void(*)(trussc::App*)>(dlsym(handle,"tcHotReloadDestroyApp"));
        if (!create || !destroy) return 1;
        trussc::internal::AppConstructionTicket ticket;
        trussc::App* raw = nullptr;
        {
            trussc::internal::AppConstructionScope construction(ticket);
            raw = create();
            if (raw) trussc::internal::completeAppConstruction(*raw);
        }
        if (!raw) return 1;
        auto app = trussc::internal::adoptConstructedApp(raw, destroy);
        trussc::JsonWriteReflector writer;
        float value = float(generation);
        writer.visit("generation", value);
        if (writer.members["generation"] != value) return 1;
        app.reset();
        if (dlclose(handle)) return 1;
        if (void* retained = dlopen(argv[1], RTLD_NOW | RTLD_NOLOAD)) {
            dlclose(retained);
            std::fprintf(stderr, "guest remained loaded after dlclose\n");
            return 1;
        }
        std::printf("generation %d: RTLD_NOW / create / JSON / destroy / dlclose passed\n", generation);
    }
}
