#include "gamepad.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QWindow>
#include <SDL3/SDL.h>

namespace {
constexpr int kFirstRepeat = 380, kRepeat = 95; // ms
constexpr int kStick = 18000, kTrigger = 12000;

// The four face buttons go by what is printed on them, because Nintendo has A and B, and X and Y, the
// other way round. Steam already swaps those on its virtual controller.
int faceButton(unsigned pad, int button)
{
    SDL_Gamepad *gamepad = SDL_GetGamepadFromID(pad);
    if (!gamepad || SDL_GetGamepadSteamHandle(gamepad))
        return button;
    switch (SDL_GetGamepadButtonLabel(gamepad, SDL_GamepadButton(button))) {
    case SDL_GAMEPAD_BUTTON_LABEL_A: return SDL_GAMEPAD_BUTTON_SOUTH;
    case SDL_GAMEPAD_BUTTON_LABEL_B: return SDL_GAMEPAD_BUTTON_EAST;
    case SDL_GAMEPAD_BUTTON_LABEL_X: return SDL_GAMEPAD_BUTTON_WEST;
    case SDL_GAMEPAD_BUTTON_LABEL_Y: return SDL_GAMEPAD_BUTTON_NORTH;
    default: return button;
    }
}

int keyFor(unsigned pad, int button)
{
    button = faceButton(pad, button);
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

Gamepad::Gamepad(bool oneHanded, bool mouse, QObject *parent) : QObject(parent), m_oneHanded(oneHanded), m_mouse(mouse)
{
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    // SDL has no window of its own here, so it would otherwise discard everything as unfocused.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    // SDL hides Steam's virtual controller unless Steam started the app with this set. In the Flatpak
    // that controller is the only one visible in Game Mode, so always accept it.
    SDL_SetHint("SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD", "1");
    // Steam says here which real controller is behind its virtual one. SDL reads it.
    if (!qEnvironmentVariableIsSet("SteamVirtualGamepadInfo"))
        qputenv("SteamVirtualGamepadInfo", (QDir::homePath() + "/.local/share/Steam/config/virtualgamepadinfo.txt").toUtf8());
    m_ok = SDL_Init(SDL_INIT_GAMEPAD);
    if (!m_ok) {
        qWarning() << "Controller support unavailable:" << SDL_GetError();
        return;
    }
    if (qEnvironmentVariableIsSet("ZAPFRAME_TEST_PAD")) {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = "Zapframe test pad";
        const QStringList id = qEnvironmentVariable("ZAPFRAME_TEST_PAD_ID").split(u':');
        desc.vendor_id = id.value(0).toUShort(nullptr, 16);
        desc.product_id = id.value(1).toUShort(nullptr, 16);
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
    case QEvent::MouseMove: {
        // Also sent when something moves under a pointer that is still.
        const QPointF at = static_cast<QMouseEvent *>(event)->globalPosition();
        if (m_mouse && object->isWindowType() && at != m_pointer) {
            m_pointer = at;
            setInUse(false);
            emit activity();
        }
        return false;
    }
    case QEvent::MouseButtonPress:
    case QEvent::Wheel:
        if (m_mouse)
            setInUse(false);
        break;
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

Gamepad::Labels Gamepad::labelsOf(unsigned pad)
{
    SDL_Gamepad *gamepad = SDL_GetGamepadFromID(pad);
    // Steam's virtual controller claims to be an Xbox one, but on a Deck or Frame it isn't.
    if (!gamepad || SDL_GetGamepadVendor(gamepad) == 0x28de)
        return Steam;
    switch (SDL_GetGamepadType(gamepad)) {
    case SDL_GAMEPAD_TYPE_XBOX360: return Xbox360;
    case SDL_GAMEPAD_TYPE_XBOXONE: return Xbox;
    case SDL_GAMEPAD_TYPE_PS3: return PlayStation3;
    case SDL_GAMEPAD_TYPE_PS4: return PlayStation4;
    case SDL_GAMEPAD_TYPE_PS5: return PlayStation5;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return Nintendo;
    default: return Steam;
    }
}

void Gamepad::setLabels(Labels labels)
{
    if (m_labels != labels) {
        m_labels = labels;
        emit glyphsChanged();
    }
}

QVariantMap Gamepad::glyphs() const // only what differs from the Deck's
{
    switch (m_labels) {
    case Steam: break;
    case Xbox360:
    case Xbox: {
        QVariantMap map{{"L1", "LB"}, {"R1", "RB"}, {"L2", "LT"}, {"R2", "RT"}};
        if (m_labels == Xbox360)
            map["☰"] = "Start";
        return map;
    }
    case PlayStation3:
    case PlayStation4:
    case PlayStation5: { // these are drawn, see Hints.qml
        QVariantMap map{{"A", "ps_cross"}, {"B", "ps_circle"}, {"X", "ps_square"}, {"Y", "ps_triangle"}};
        if (m_labels != PlayStation5)
            map["☰"] = m_labels == PlayStation4 ? "OPTIONS" : "Start";
        return map;
    }
    case Nintendo: return {{"L1", "L"}, {"R1", "R"}, {"L2", "ZL"}, {"R2", "ZR"}, {"☰", "+"}};
    }
    return {};
}

QVariantMap Gamepad::words() const
{
    if (m_labels == PlayStation3 || m_labels == PlayStation4 || m_labels == PlayStation5)
        return {{"A", "Cross"}, {"X", "Square"}};
    return {};
}

void Gamepad::poll()
{
    // Test hook: a file of "button-name [ms]" or "axis-name+ [ms]" lines drives the virtual controller.
    if (m_virtualId) {
        static QStringList script = [] {
            QFile f(qEnvironmentVariable("ZAPFRAME_TEST_PAD"));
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
                setLabels(labelsOf(e.gdevice.which));
                qInfo() << "Controller connected:" << SDL_GetGamepadName(pad) << "labels" << m_labels;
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
            m_pad = e.gbutton.which;
            if (const int key = keyFor(e.gbutton.which, e.gbutton.button))
                press(key);
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            if (const int key = keyFor(e.gbutton.which, e.gbutton.button))
                releaseKey(key);
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            m_pad = e.gaxis.which;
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
    setLabels(labelsOf(m_pad));
    setInUse(true);
    send(key, true, false);
}

void Gamepad::releaseKey(int key)
{
    if (m_held.remove(key))
        send(key, false, false);
}

void Gamepad::tap(int key)
{
    send(key, true, false);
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
