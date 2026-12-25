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
    Q_PROPERTY(bool swallow MEMBER m_swallow NOTIFY swallowChanged) // the next press only wakes the screen
    Q_PROPERTY(bool oneHanded READ oneHanded CONSTANT) // the right half alone reaches everything
public:
    explicit Gamepad(bool oneHanded, QObject *parent = nullptr);
    ~Gamepad() override;
    bool inUse() const { return m_inUse; }
    bool oneHanded() const { return m_oneHanded; }
    bool eventFilter(QObject *object, QEvent *event) override;

signals:
    void inUseChanged();
    void swallowChanged();
    void activity(); // any input: controller, keyboard, mouse or touch

private:
    void poll();
    void press(int key);
    void releaseKey(int key);
    void send(int key, bool down, bool repeat);
    void onAxis(int id, int value);
    void axis(int id, int positive, int negative, int value, int threshold);
    void setInUse(bool inUse);

    struct Held { qint64 nextRepeat; };
    QHash<int, Held> m_held;
    QHash<int, int> m_axisKey; // SDL axis -> key currently held
    QElapsedTimer m_clock;
    QTimer m_timer;
    const bool m_oneHanded;
    bool m_inUse = false;
    bool m_sending = false;
    bool m_swallow = false;
    bool m_ok = false;
    unsigned m_virtualId = 0; // test-only controller, see ZAPPER_TEST_PAD
};
