#include <TrussC.h>
#include "tc/app/internal/tcAppearance.h"
#include <gio/gio.h>
#include <X11/Xlib.h>
#include <thread>

namespace trussc::internal {
namespace {
GMainContext* context = nullptr;
GMainLoop* loop = nullptr;
GCancellable* cancellable = nullptr;
std::thread watcher;
Appearance portalAppearance(GVariant* value) {
    if (!value) return Appearance::Light;
    GVariant* current = g_variant_ref(value);
    while (g_variant_is_of_type(current, G_VARIANT_TYPE_VARIANT) ||
            g_variant_is_of_type(current, G_VARIANT_TYPE_TUPLE)) {
        if (g_variant_n_children(current) != 1) break;
        auto* inner = g_variant_get_child_value(current, 0);
        g_variant_unref(current);
        current = inner;
    }
    const bool dark = g_variant_is_of_type(current, G_VARIANT_TYPE_UINT32) && g_variant_get_uint32(current) == 1;
    g_variant_unref(current);
    return dark ? Appearance::Dark : Appearance::Light;
}
Appearance readAppearance(GDBusConnection* bus) {
    // Keep auto-start enabled: the session portal may be activated on demand.
    for (const char* method : {"ReadOne", "Read"}) {
        auto* reply = g_dbus_connection_call_sync(bus, "org.freedesktop.portal.Desktop",
            "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", method,
            g_variant_new("(ss)", "org.freedesktop.appearance", "color-scheme"),
            nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, cancellable, nullptr);
        if (!reply) {
            if (g_cancellable_is_cancelled(cancellable)) return Appearance::Light;
            continue;
        }
        auto appearance = portalAppearance(reply);
        g_variant_unref(reply);
        return appearance;
    }
    return Appearance::Light;
}
}
Appearance startNativeAppearanceWatcher(AppearanceToken token) {
    context = g_main_context_new();
    loop = g_main_loop_new(context, FALSE);
    cancellable = g_cancellable_new();
    watcher = std::thread([token]() mutable {
        g_main_context_push_thread_default(context);
        // A private connection avoids sharing another thread's dispatch context.
        gchar* address = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, cancellable, nullptr);
        GDBusConnection* bus = address ? g_dbus_connection_new_for_address_sync(address,
            GDBusConnectionFlags(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION), nullptr, cancellable, nullptr) : nullptr;
        g_free(address);
        guint subscription = 0;
        if (bus) {
            g_dbus_connection_set_exit_on_close(bus, FALSE);
            subscription = g_dbus_connection_signal_subscribe(bus, "org.freedesktop.portal.Desktop",
                "org.freedesktop.portal.Settings", "SettingChanged", "/org/freedesktop/portal/desktop",
                "org.freedesktop.appearance", G_DBUS_SIGNAL_FLAGS_NONE,
                [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*,
                        GVariant* parameters, gpointer data) {
                    const gchar* space;
                    const gchar* key;
                    GVariant* value;
                    if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(ssv)"))) return;
                    g_variant_get(parameters, "(&s&sv)", &space, &key, &value);
                    if (std::string_view(space) == "org.freedesktop.appearance" && std::string_view(key) == "color-scheme")
                        postSystemAppearance(portalAppearance(value), *static_cast<AppearanceToken*>(data));
                    g_variant_unref(value);
                }, &token, nullptr);
        }
        postSystemAppearance(bus ? readAppearance(bus) : Appearance::Light, token, true);
        g_main_loop_run(loop);
        if (bus) {
            g_dbus_connection_signal_unsubscribe(bus, subscription);
            // Closing is asynchronous; shutdown never waits on a remote peer.
            g_dbus_connection_close(bus, nullptr, nullptr, nullptr);
            g_object_unref(bus);
        }
        g_main_context_pop_thread_default(context);
    });
    return Appearance::Light;
}
void stopNativeAppearanceWatcher() noexcept {
    if (cancellable) g_cancellable_cancel(cancellable);
    if (context) {
        // Always enqueue: invoke() may run inline before g_main_loop_run starts.
        auto* source = g_idle_source_new();
        g_source_set_priority(source, G_PRIORITY_HIGH);
        g_source_set_callback(source, [](gpointer data) -> gboolean {
            g_main_loop_quit(static_cast<GMainLoop*>(data));
            return G_SOURCE_REMOVE;
        }, loop, nullptr);
        g_source_attach(source, context);
        g_source_unref(source);
    }
    if (watcher.joinable()) watcher.join();
    if (loop) g_main_loop_unref(loop);
    if (context) g_main_context_unref(context);
    if (cancellable) g_object_unref(cancellable);
    loop = nullptr;
    context = nullptr;
    cancellable = nullptr;
}
void applyNativeWindowAppearance(Window& window) {
    auto* display = (Display*)sapp_x11_get_display();
    if (!display) return;
    auto handle = WindowRequestAccess::binding(window).handle;
    auto xid = (::Window)(uintptr_t)sapp_tc_window_x11_get_window(handle);
    if (!xid) return;
    auto appearance = window.getAppearance();
    // Never wait here: window creation must not block on the portal; the first answer re-applies.
    if (appearance == Appearance::Auto) appearance = cachedSystemAppearance();
    const char* value = appearance == Appearance::Dark ? "dark" : "light";
    XChangeProperty(display, xid, XInternAtom(display, "_GTK_THEME_VARIANT", False),
        XInternAtom(display, "UTF8_STRING", False), 8, PropModeReplace,
        reinterpret_cast<const unsigned char*>(value), appearance == Appearance::Dark ? 4 : 5);
    XFlush(display);
}
} // namespace trussc::internal
