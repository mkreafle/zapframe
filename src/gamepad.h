#pragma once
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointF>
#include <QTimer>
#include <QVariantMap>

// Reads controllers through SDL and turns them into key presses for the focused window, so the
// whole UI has a single input path. Directions repeat while held.
class Gamepad : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool inUse READ inUse NOTIFY inUseChanged) // last input came from a controller
    Q_PROPERTY(QVariantMap glyphs READ glyphs NOTIFY glyphsChanged) // what is printed on A, B, X, Y, L1, R1, L2, R2 and ☰
    Q_PROPERTY(QVariantMap words READ words NOTIFY glyphsChanged) // the same for use in a sentence, where it differs
    Q_PROPERTY(bool swallow MEMBER m_swallow NOTIFY swallowChanged) // the next press only wakes the screen
    Q_PROPERTY(bool oneHanded READ oneHanded CONSTANT) // the right half alone reaches everything
public:
    Gamepad(bool oneHanded, bool mouse, QObject *parent = nullptr);
    ~Gamepad() override;
    bool inUse() const { return m_inUse; }
    QVariantMap glyphs() const;
    QVariantMap words() const;
    bool oneHanded() const { return m_oneHanded; }
    Q_INVOKABLE void tap(int key); // as if it had been pressed; for on-screen buttons
    bool eventFilter(QObject *object, QEvent *event) override;

signals:
    void inUseChanged();
    void swallowChanged();
    void glyphsChanged();
    void activity(); // any input: controller, keyboard, mouse or touch

private:
    enum Labels { Steam, Xbox360, Xbox, PlayStation3, PlayStation4, PlayStation5, Nintendo };
    static Labels labelsOf(unsigned pad);
    void setLabels(Labels labels);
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
    const bool m_mouse; // moving it counts as activity
    QPointF m_pointer;
    Labels m_labels = Steam; // of the controller used last
    unsigned m_pad = 0; // the event being handled came from this one
    bool m_inUse = false;
    bool m_sending = false;
    bool m_swallow = false;
    bool m_ok = false;
    unsigned m_virtualId = 0; // test-only controller, see ZAPFRAME_TEST_PAD
};
