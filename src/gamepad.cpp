#include "gamepad.h"

#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QWindow>
#include <SDL3/SDL.h>

namespace {
constexpr int kFirstRepeat = 380, kRepeat = 95; // ms
constexpr int kStick = 18000, kTrigger = 12000;

int keyFor(int button)
{
    switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return Qt::Key_Up;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return Qt::Key_Down;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return Qt::Key_Left;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return Qt::Key_Right;
    case SDL_GAMEPAD_BUTTON_SOUTH: return Qt::Key_Select;
    case SDL_GAMEPAD_BUTTON_EAST: return Qt::Key_Escape;
    case SDL_GAMEPAD_BUTTON_WEST: return Qt::Key_F;
    case SDL_GAMEPAD_BUTTON_NORTH: return Qt::Key_G;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return Qt::Key_BracketLeft;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return Qt::Key_BracketRight;
    case SDL_GAMEPAD_BUTTON_START: return Qt::Key_Menu;
    case SDL_GAMEPAD_BUTTON_BACK: return Qt::Key_I;
    }
    return 0;
}

bool repeats(int key)
{
    return key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_Left || key == Qt::Key_Right
        || key == Qt::Key_PageUp || key == Qt::Key_PageDown || key == Qt::Key_F;
}
}

Gamepad::Gamepad(bool oneHanded, QObject *parent) : QObject(parent), m_oneHanded(oneHanded)
{
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    // SDL has no window of its own here, so it would otherwise discard everything as unfocused.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    // SDL hides Steam's virtual controller unless Steam started the app with this set. In the Flatpak
    // that controller is the only one visible in Game Mode, so always accept it.
    SDL_SetHint("SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD", "1");
    m_ok = SDL_Init(SDL_INIT_GAMEPAD);
    if (!m_ok) {
        qWarning() << "Controller support unavailable:" << SDL_GetError();
        return;
    }
    if (qEnvironmentVariableIsSet("ZAPPER_TEST_PAD")) {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = "Zapper test pad";
        m_virtualId = SDL_AttachVirtualJoystick(&desc);
    }
    m_clock.start();
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.callOnTimeout(this, &Gamepad::poll);
    m_timer.start(16);
    qGuiApp->installEventFilter(this);
}

Gamepad::~Gamepad()
{
    if (m_ok)
        SDL_Quit();
}

bool Gamepad::eventFilter(QObject *object, QEvent *event)
{
    switch (event->type()) {
    case QEvent::KeyPress:
        if (static_cast<QKeyEvent *>(event)->nativeScanCode() == 202) // the wake lock's own F24
            return false;
        if (!m_sending)
            setInUse(false);
        break;
    case QEvent::MouseButtonPress:
    case QEvent::TouchBegin:
        break;
    default:
        return false;
    }
    if (!object->isWindowType())
        return false;
    const bool eat = m_swallow;
    emit activity();
    return eat;
}

void Gamepad::setInUse(bool inUse)
{
    if (m_inUse != inUse) {
        m_inUse = inUse;
        emit inUseChanged();
    }
}

void Gamepad::poll()
{
    // Test hook: a file of "button-name [ms]" or "axis-name+ [ms]" lines drives the virtual controller.
    if (m_virtualId) {
        static QStringList script = [] {
            QFile f(qEnvironmentVariable("ZAPPER_TEST_PAD"));
            return f.open(QFile::ReadOnly) ? QString::fromUtf8(f.readAll()).split(u'\n', Qt::SkipEmptyParts) : QStringList();
        }();
        static qint64 due = 3000;
        constexpr int kAxis = 100; // held axes are numbered from here
        static int down = -1;
        SDL_Joystick *joystick = SDL_GetJoystickFromID(m_virtualId);
        if (joystick && m_clock.elapsed() >= due) {
            if (down >= 0) {
                if (down >= kAxis)
                    SDL_SetJoystickVirtualAxis(joystick, down - kAxis, // a trigger rests at the far end
                                               down - kAxis >= SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? -32768 : 0);
                else
                    SDL_SetJoystickVirtualButton(joystick, down, false);
                down = -1;
                due = m_clock.elapsed() + 40;
            } else if (!script.isEmpty()) {
                const QStringList step = script.takeFirst().split(u' ');
                const int ms = step.value(1, "40").toInt();
                if (step[0].endsWith(u'+') || step[0].endsWith(u'-')) {
                    down = SDL_GetGamepadAxisFromString(step[0].chopped(1).toLatin1().constData()) + kAxis;
                    SDL_SetJoystickVirtualAxis(joystick, down - kAxis, step[0].endsWith(u'+') ? 32767 : -32767);
                } else if (step[0] != u"wait") {
                    down = SDL_GetGamepadButtonFromString(step[0].toLatin1().constData());
                    SDL_SetJoystickVirtualButton(joystick, down, true);
                }
                due = m_clock.elapsed() + ms;
            }
        }
    }

    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_EVENT_GAMEPAD_ADDED:
            if (SDL_Gamepad *pad = SDL_OpenGamepad(e.gdevice.which)) {
                qInfo() << "Controller connected:" << SDL_GetGamepadName(pad);
                setInUse(true);
            }
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            SDL_CloseGamepad(SDL_GetGamepadFromID(e.gdevice.which));
            for (int key : m_held.keys())
                releaseKey(key);
            m_axisKey.clear();
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            if (const int key = keyFor(e.gbutton.button))
                press(key);
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            if (const int key = keyFor(e.gbutton.button))
                releaseKey(key);
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            onAxis(e.gaxis.axis, e.gaxis.value);
            break;
        }
    }

    const qint64 now = m_clock.elapsed();
    for (int key : m_held.keys()) {
        auto it = m_held.find(key);
        if (it != m_held.end() && repeats(key) && now >= it->nextRepeat) {
            it->nextRepeat = now + kRepeat;
            send(key, true, true);
        }
    }
}

void Gamepad::onAxis(int id, int value)
{
    switch (id) {
    case SDL_GAMEPAD_AXIS_LEFTX: return axis(id, Qt::Key_Right, Qt::Key_Left, value, kStick);
    case SDL_GAMEPAD_AXIS_LEFTY: return axis(id, Qt::Key_Down, Qt::Key_Up, value, kStick);
    case SDL_GAMEPAD_AXIS_RIGHTX:
        if (m_oneHanded)
            axis(id, Qt::Key_Right, Qt::Key_Left, value, kStick);
        return;
    case SDL_GAMEPAD_AXIS_RIGHTY:
        return m_oneHanded ? axis(id, Qt::Key_Down, Qt::Key_Up, value, kStick)
                           : axis(id, Qt::Key_PageDown, Qt::Key_PageUp, value, kStick);
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: return axis(id, Qt::Key_Home, 0, value, kTrigger);
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: return axis(id, m_oneHanded ? Qt::Key_Home : Qt::Key_End, 0, value, kTrigger);
    }
}

void Gamepad::axis(int id, int positive, int negative, int value, int threshold)
{
    const int current = m_axisKey.value(id);
    // Once held, the stick must fall well below the threshold to let go, so it cannot chatter.
    const int limit = current ? threshold * 2 / 3 : threshold;
    const int wanted = value > limit ? positive : value < -limit ? negative : 0;
    if (wanted == current)
        return;
    if (current)
        releaseKey(current);
    m_axisKey[id] = wanted;
    if (wanted)
        press(wanted);
}

void Gamepad::press(int key)
{
    if (m_held.contains(key))
        return;
    m_held.insert(key, {m_clock.elapsed() + kFirstRepeat});
    setInUse(true);
    send(key, true, false);
}

void Gamepad::releaseKey(int key)
{
    if (m_held.remove(key))
        send(key, false, false);
}

void Gamepad::send(int key, bool down, bool repeat)
{
    QWindow *window = QGuiApplication::focusWindow(); // null when another app has focus
    if (!window)
        return;
    QKeyEvent event(down ? QEvent::KeyPress : QEvent::KeyRelease, key, Qt::NoModifier, QString(), repeat);
    m_sending = true;
    QCoreApplication::sendEvent(window, &event);
    m_sending = false;
}
