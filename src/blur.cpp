// axeTerm - what lies behind a see-through window, out of focus. GPL-3.0-or-later.
#include "blur.h"
#include <QEvent>
#include <QGuiApplication>
#include <QPlatformSurfaceEvent>
#include <QQuickWindow>
#include <dlfcn.h>
#include <utility>

#if defined(AXETERM_BLUR) && QT_CONFIG(wayland)
#include "ext-background-effect-v1.h"
#include <wayland-client.h>

namespace {
// Qt has no public way to the surface of a window. This one is looked up by its name and never linked to: should a later Qt
// be without it, there is no blur, and axeTerm starts all the same.
wl_surface *surfaceOf(QWindow *w)
{
    using Ask = void *(*)(void *, const QByteArray &, QWindow *);
    static const Ask ask = [] {
        void *lib = dlopen("libQt6WaylandClient.so.6", RTLD_LAZY | RTLD_NOLOAD);
        return lib ? reinterpret_cast<Ask>(dlsym(lib, "_ZN15QtWaylandClient23QWaylandNativeInterface23nativeResourceForWindowERK10QByteArrayP7QWindow")) : nullptr;
    }();
    void *native = QGuiApplication::platformNativeInterface();
    return ask && native && w->handle() ? static_cast<wl_surface *>(ask(native, "surface", w)) : nullptr;
}

ext_background_effect_manager_v1 *manager(const QNativeInterface::QWaylandApplication *app)
{
    static ext_background_effect_manager_v1 *found = nullptr;
    static bool looked = false;
    if (std::exchange(looked, true)) return found;
    // Asked on a queue of its own, or events of Qt's would be handled in here.
    wl_event_queue *queue = wl_display_create_queue(app->display());
    auto *display = static_cast<wl_display *>(wl_proxy_create_wrapper(app->display()));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(display), queue);
    wl_registry *registry = wl_display_get_registry(display);
    wl_proxy_wrapper_destroy(display);
    static const wl_registry_listener hears = {
        [](void *, wl_registry *r, uint32_t name, const char *what, uint32_t) {
            if (qstrcmp(what, ext_background_effect_manager_v1_interface.name) == 0)
                found = static_cast<ext_background_effect_manager_v1 *>(wl_registry_bind(r, name, &ext_background_effect_manager_v1_interface, 1));
        },
        [](void *, wl_registry *, uint32_t) {}};
    wl_registry_add_listener(registry, &hears, nullptr);
    wl_display_roundtrip_queue(app->display(), queue);
    wl_registry_destroy(registry);
    return found;
}

// A surface may have one effect only, and Qt makes a new surface whenever a window is shown again.
class Blur : public QObject {
public:
    explicit Blur(QQuickWindow *w) : QObject(w), m_window(w) { setObjectName("axeterm-blur"); w->installEventFilter(this); }
    ~Blur() override { drop(); }
    void set(bool on) { m_on = on; if (on) put(); else drop(); m_window->update(); }
    bool eventFilter(QObject *, QEvent *e) override
    {
        if (e->type() == QEvent::Expose && m_window->isExposed()) put();
        else if (e->type() == QEvent::Hide) drop();
        else if (e->type() == QEvent::PlatformSurface && static_cast<QPlatformSurfaceEvent *>(e)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) drop();
        return false;
    }

private:
    void put()
    {
        const auto *app = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        wl_surface *surface = m_on && app && app->display() ? surfaceOf(m_window) : nullptr;
        if (!surface || (m_effect && surface == m_surface)) return;
        drop();
        auto *effects = manager(app);
        if (!effects) return;
        m_surface = surface;
        m_effect = ext_background_effect_manager_v1_get_background_effect(effects, surface);
        wl_region *all = wl_compositor_create_region(app->compositor());
        wl_region_add(all, 0, 0, INT32_MAX, INT32_MAX); // cut down to the window, whatever its size
        ext_background_effect_surface_v1_set_blur_region(m_effect, all);
        wl_region_destroy(all);
        m_window->update(); // it counts from the next frame on
    }
    void drop()
    {
        if (m_effect && qGuiApp) ext_background_effect_surface_v1_destroy(m_effect);
        m_effect = nullptr;
        m_surface = nullptr;
    }

    QQuickWindow *m_window;
    ext_background_effect_surface_v1 *m_effect = nullptr;
    wl_surface *m_surface = nullptr;
    bool m_on = false;
};
}

void blurBehind(QQuickWindow *window, bool on)
{
    if (!window) return;
    auto *blur = static_cast<Blur *>(window->findChild<QObject *>("axeterm-blur", Qt::FindDirectChildrenOnly));
    if (!blur && on) blur = new Blur(window);
    if (blur) blur->set(on);
}

#elif defined(Q_OS_MACOS)
#include <objc/message.h>
#include <objc/runtime.h>

// As iTerm2 and Ghostty do it. Apple has no public function for it, so these are looked up, too.
void blurBehind(QQuickWindow *window, bool on)
{
    if (!window || QGuiApplication::platformName() != "cocoa") return;
    static const auto connection = reinterpret_cast<void *(*)()>(dlsym(RTLD_DEFAULT, "CGSDefaultConnectionForThread"));
    static const auto blur = reinterpret_cast<int (*)(void *, long, int)>(dlsym(RTLD_DEFAULT, "CGSSetWindowBackgroundBlurRadius"));
    const auto view = reinterpret_cast<id>(window->winId());
    if (!connection || !blur || !view) return;
    const id cocoa = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(view, sel_registerName("window"));
    if (cocoa) blur(connection(), reinterpret_cast<long (*)(id, SEL)>(objc_msgSend)(cocoa, sel_registerName("windowNumber")), on ? 20 : 0);
}

#else
void blurBehind(QQuickWindow *, bool) {}
#endif
