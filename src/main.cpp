#include "backend.h"
#include "desktop.h"
#include "discord.h"
#include "gamepad.h"
#include "headset.h"
#include "keepawake.h"
#include "player.h"

#include <QCommandLineParser>
#include <QDir>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QNetworkDiskCache>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlNetworkAccessManagerFactory>
#include <QQuickWindow>
#include <QStandardPaths>
#include <clocale>

// Channel logos come from the network; keep them on disk between runs.
class LogoCacheFactory : public QQmlNetworkAccessManagerFactory
{
    QNetworkAccessManager *create(QObject *parent) override
    {
        auto *net = new QNetworkAccessManager(parent);
        auto *cache = new QNetworkDiskCache(net);
        cache->setCacheDirectory(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/logos");
        cache->setMaximumCacheSize(64 * 1024 * 1024);
        net->setCache(cache);
        return net;
    }
};

int main(int argc, char *argv[])
{
    // libmpv renders with OpenGL, and VA-API frame sharing needs EGL rather than GLX.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    if (qEnvironmentVariableIsEmpty("QT_XCB_GL_INTEGRATION"))
        qputenv("QT_XCB_GL_INTEGRATION", "xcb_egl");

    QGuiApplication app(argc, argv);
    std::setlocale(LC_NUMERIC, "C"); // required by libmpv
    app.setApplicationName("zapper");
    app.setOrganizationName("zapper");
    app.setApplicationDisplayName("Zapper");
    app.setApplicationVersion(APP_VERSION);
    app.setDesktopFileName(APP_ID);
    app.setWindowIcon(QIcon::fromTheme(APP_ID));

    QCommandLineParser parser;
    parser.setApplicationDescription("Live TV for the couch");
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption windowed("windowed", "Start in a window instead of full screen.");
    parser.addOption(windowed);
    parser.process(app);

    const int fontId = QFontDatabase::addApplicationFont(":/qt/qml/Zapper/assets/GoogleSansFlex.ttf");
    if (const QStringList families = QFontDatabase::applicationFontFamilies(fontId); !families.isEmpty())
        app.setFont(QFont(families.first()));

    Backend backend;
    KeepAwake keepAwake;
    Headset headset;
    Desktop desktop(!keepAwake.gamescope() && !Headset::isSteamFrame());
    Gamepad gamepad(Headset::isSteamFrame(), desktop.active()); // a Frame's right controller works on its own
    QObject::connect(&gamepad, &Gamepad::activity, &headset, &Headset::noteInput);
    Discord discord;
    LogoCacheFactory logos;

    QQmlApplicationEngine engine;
    engine.setNetworkAccessManagerFactory(&logos);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("keepAwake", &keepAwake);
    engine.rootContext()->setContextProperty("desktop", &desktop);
    engine.rootContext()->setContextProperty("discord", &discord);
    engine.rootContext()->setContextProperty("headset", &headset);
    engine.rootContext()->setContextProperty("gamepad", &gamepad);
    engine.rootContext()->setContextProperty("startWindowed", parser.isSet(windowed));
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("Zapper", "Main");
    return app.exec();
}
