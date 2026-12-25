#pragma once
#include <QObject>
#include <QTimer>
#include <QUdpSocket>

// Asks the local network for HDHomeRun tuners.
class TunerFinder : public QObject
{
    Q_OBJECT
public:
    explicit TunerFinder(QObject *parent = nullptr);
    void search();

signals:
    void found(const QString &baseUrl); // may repeat for the same tuner

private:
    void ask();
    QUdpSocket m_socket;
    QTimer m_again;
    int m_left = 0;
};
