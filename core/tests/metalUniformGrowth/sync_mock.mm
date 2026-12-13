// CPU-only checks of the production transient-write and shutdown ordering.
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#define _SOKOL_PRIVATE static
#define SOKOL_ASSERT assert
#define _SOKOL_UNUSED(v) (void)(v)
#define _SG_OBJC_RELEASE(v) (v) = nil
#define nil ((id)0)
#define SG_NUM_INFLIGHT_FRAMES 2
#define SG_RESOURCESTATE_VALID 1
#define DISPATCH_TIME_FOREVER 0
extern "C" id class_createInstance(Class, size_t);
static bool acquired, encoderActive;
static int writes, commits, waits, signals;
@protocol MTLTexture @end
__attribute__((objc_root_class))
@interface Command { Class isa; }
+ (id)alloc;
- (void)commit;
- (void)endEncoding;
@end
@implementation Command
+ (id)alloc { return class_createInstance(self, 0); }
- (void)commit { assert(acquired && !encoderActive); ++commits; acquired = false; }
- (void)endEncoding { assert(encoderActive); encoderActive = false; }
@end
static struct {
    unsigned frame_index;
    struct {
        bool valid;
        Command *cmd_buffer, *blit_cmd_encoder, *render_cmd_encoder, *compute_cmd_encoder;
        id sem, device, cmd_queue, pending_drawables, managed_drawables;
        id uniform_buffers[SG_NUM_INFLIGHT_FRAMES];
    } mtl;
} _sg;
static void _sg_mtl_ensure_command_buffer() {
    if (!_sg.mtl.cmd_buffer) { acquired = true; _sg.mtl.cmd_buffer = [Command alloc]; }
}
static void dispatch_semaphore_wait(id, int) {
    // Model a pending buffer holding a permit: shutdown must submit it first.
    assert(!acquired); ++waits;
}
static void dispatch_semaphore_signal(id) { ++signals; }
static void _sg_mtl_garbage_collect(unsigned) { assert(!acquired); }
static void _sg_mtl_destroy_pool() {}
struct Resource {
    struct { int state = SG_RESOURCESTATE_VALID; } slot;
    struct { struct { bool write_transient = true; } usage; int active_slot = 0; } cmn;
    struct { id tex[1]{}; } mtl;
};
using _sg_buffer_t = Resource;
using _sg_image_t = Resource;
struct sg_write_buffer_desc {};
struct sg_write_image_desc {
    struct { struct { const void* ptr{}; size_t size{}; } data; int offset{}, bytes_per_row{}, bytes_per_slice{}; } src;
    struct { int mip_level{}, x{}, y{}, slice{}; } dst;
    struct { int width{}, height{}, num_slices{}; } size;
};
static void _sg_mtl_reset_buffer_write_range(Resource*) { assert(acquired); }
static void _sg_mtl_write_buffer_common(Resource*, const sg_write_buffer_desc*) { assert(acquired); ++writes; }
static id _sg_mtl_id(id value) { assert(acquired); return value; }
template<class... Args> static void _sg_mtl_write_miplevel_data(Args...) { assert(acquired); ++writes; }
#include "sync.inc"
int main() {
    _sg.mtl.valid = true;
    Resource buffer, image;
    sg_write_buffer_desc bufferWrite;
    sg_write_image_desc imageWrite;
    _sg_mtl_write_buffer_transient(&buffer, &bufferWrite, true);
    Command* first = _sg.mtl.cmd_buffer;
    _sg_mtl_write_image_transient(&image, &imageWrite, true);
    assert(writes == 2 && first == _sg.mtl.cmd_buffer && commits == 0);
    encoderActive = true;
    _sg.mtl.blit_cmd_encoder = [Command alloc];
    _sg_mtl_discard_backend();
    assert(commits == 1 && waits == 2 && signals == 2 && !_sg.mtl.valid);
    assert(!_sg.mtl.cmd_buffer && !_sg.mtl.blit_cmd_encoder);
    // Shutdown without any pending work must not manufacture a submission.
    _sg.mtl.valid = true;
    _sg_mtl_discard_backend();
    assert(commits == 1 && waits == 4 && signals == 4);
    std::puts("transient write acquisition and pending/idle shutdown: PASS");
}
