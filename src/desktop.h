#pragma once
#include <QObject>
#include <QQuickWindow>
#include <QVariantList>

// What only a normal desktop has: windows, several monitors and a mouse. Not active in SteamOS Game
// Mode or on a Steam Frame, where the system decides all of that.
class Desktop : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active CONSTANT)
    Q_PROPERTY(QVariantList monitors READ monitors NOTIFY monitorsChanged) // name, info
public:
    explicit Desktop(bool active, QObject *parent = nullptr);
    bool active() const { return m_active; }
    QVariantList monitors() const;
    // An empty or missing monitor leaves the choice to the desktop.
    Q_INVOKABLE void fullScreen(QQuickWindow *window, const QString &monitor);
    Q_INVOKABLE void windowed(QQuickWindow *window, const QSize &size);

signals:
    void monitorsChanged();

private:
    const bool m_active;
};
