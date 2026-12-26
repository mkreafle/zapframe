#include "desktop.h"

#include <QGuiApplication>
#include <QScreen>

Desktop::Desktop(bool active, QObject *parent) : QObject(parent), m_active(active)
{
    connect(qGuiApp, &QGuiApplication::screenAdded, this, &Desktop::monitorsChanged);
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, &Desktop::monitorsChanged);
}

QVariantList Desktop::monitors() const
{
    QVariantList list;
    for (const QScreen *s : QGuiApplication::screens()) {
        const QSize size = s->size() * s->devicePixelRatio();
        const QString maker = QStringLiteral("%1 %2").arg(s->manufacturer(), s->model()).trimmed();
        list << QVariantMap{{"name", s->name()},
                            {"info", QStringLiteral("%1%2×%3").arg(maker.isEmpty() ? QString() : maker + ", ").arg(size.width()).arg(size.height())}};
    }
    return list;
}

void Desktop::fullScreen(QQuickWindow *window, const QString &monitor)
{
    for (QScreen *s : QGuiApplication::screens()) {
        if (monitor.isEmpty() || s->name() != monitor)
            continue;
        // Wayland only takes a monitor along with the request to go full screen, and Qt only passes
        // the chosen one for a window that isn't shown yet.
        if (window->isVisible() && (window->screen() != s || window->visibility() == QWindow::FullScreen))
            window->hide();
        window->setScreen(s);
        if (QGuiApplication::platformName() == u"xcb")
            window->setGeometry(s->geometry());
        break;
    }
    window->showFullScreen();
    window->requestActivate();
}

void Desktop::windowed(QQuickWindow *window, const QSize &size)
{
    // Before showing it too: a window that opens as big as the screen may be maximised.
    const QSize fits = size.boundedTo(window->screen()->availableSize());
    if (!window->isVisible())
        window->resize(fits);
    window->showNormal();
    window->resize(fits);
}
