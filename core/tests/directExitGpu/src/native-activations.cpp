#ifndef TC_DIRECT_EXIT_GPU_MAIN_COMPARISON
#include "../native-activations.h"
#include "tc/app/internal/tcAtexitState.h"
#include "tc/app/backend/tc_app.h"

unsigned nativeContextActivations = 0;
unsigned nativeContextActivationsWhileEnding = 0;

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
namespace {
void recordActivation() {
    ++nativeContextActivations;
    if (trussc::internal::atexitState().ending) ++nativeContextActivationsWhileEnding;
}
}
#if defined(SOKOL_GLES3)
#include <EGL/egl.h>
extern "C" EGLBoolean __real_eglMakeCurrent(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
extern "C" EGLBoolean __wrap_eglMakeCurrent(EGLDisplay d, EGLSurface draw, EGLSurface read, EGLContext c) {
    recordActivation();
    return __real_eglMakeCurrent(d, draw, read, c);
}
#elif defined(SOKOL_GLCORE)
#include <GL/glx.h>
extern "C" Bool __real_glXMakeCurrent(Display*, GLXDrawable, GLXContext);
extern "C" Bool __wrap_glXMakeCurrent(Display* d, GLXDrawable draw, GLXContext c) {
    recordActivation();
    return __real_glXMakeCurrent(d, draw, c);
}
extern "C" Bool __real_glXMakeContextCurrent(Display*, GLXDrawable, GLXDrawable, GLXContext);
extern "C" Bool __wrap_glXMakeContextCurrent(Display* d, GLXDrawable draw, GLXDrawable read, GLXContext c) {
    recordActivation();
    return __real_glXMakeContextCurrent(d, draw, read, c);
}
#endif
#endif
#endif
