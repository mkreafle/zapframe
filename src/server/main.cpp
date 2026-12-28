#include "server.h"
#include <QCoreApplication>
#include <QSocketNotifier>
#include <csignal>
#include <sys/socket.h>
#include <unistd.h>

static int s_signal[2];

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName("zapframe-recorder");
    app.setApplicationVersion(APP_VERSION);
    qSetMessagePattern("%{time yyyy-MM-dd hh:mm:ss}  %{message}");
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, s_signal) == 0) { // a recording goes on after a restart
        auto *n = new QSocketNotifier(s_signal[1], QSocketNotifier::Read, &app);
        QObject::connect(n, &QSocketNotifier::activated, &app, [n] { n->setEnabled(false); QCoreApplication::quit(); });
        for (const int s : {SIGTERM, SIGINT})
            std::signal(s, [](int) { [[maybe_unused]] const auto r = write(s_signal[0], "x", 1); });
    }
    const QString config = qEnvironmentVariable("ZAPFRAME_CONFIG", "/config"), recordings = qEnvironmentVariable("ZAPFRAME_RECORDINGS", "/recordings");
    qInfo("Zapframe Recorder %s", APP_VERSION);
    Server server(config, recordings);
    const int port = qEnvironmentVariableIntValue("ZAPFRAME_PORT") > 0 ? qEnvironmentVariableIntValue("ZAPFRAME_PORT") : Server::kPort;
    if (!server.listen(quint16(port))) {
        qCritical("Port %d is in use.", port);
        return 1;
    }
    qInfo("Listening on port %d", port);
    return app.exec();
}
