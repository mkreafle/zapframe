#pragma once
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QTimer>

// Reads controllers through SDL and turns them into key presses for the focused window, so the
// whole UI has a single input path. Directions repeat while held.
class Gamepad : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool inUse READ inUse NOTIFY inUseChanged) // last input came from a controller
public:
    explicit Gamepad(QObject *parent = nullptr);
    ~Gamepad() override;
    bool inUse() const { return m_inUse; }
    bool eventFilter(QObject *object, QEvent *event) override;

signals:
    void inUseChanged();

private:
    void poll();
    void press(int key);
    void releaseKey(int key);
    void send(int key, bool down, bool repeat);
    void axis(int positive, int negative, int value, int threshold);
    void setInUse(bool inUse);

    struct Held { qint64 nextRepeat; };
    QHash<int, Held> m_held;
    QHash<int, int> m_axisKey; // axis pair (by positive key) -> key currently held
    QElapsedTimer m_clock;
    QTimer m_timer;
    bool m_inUse = false;
    bool m_sending = false;
    bool m_ok = false;
    unsigned m_virtualId = 0; // test-only controller, see ZAPPER_TEST_PAD
};
