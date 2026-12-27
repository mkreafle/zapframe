#pragma once
#include <QByteArray>
#include <cstring>

// One packet; its number is in the last bytes, so that a reader can tell where it is.
inline QByteArray packet(int pid, quint32 number, bool key = false, QByteArray body = {})
{
    QByteArray p(188, char(0));
    p[0] = 0x47;
    p[1] = char((pid >> 8) | (key || !body.isEmpty() ? 0x40 : 0));
    p[2] = char(pid);
    p[3] = key ? 0x30 : 0x10;
    if (key) {
        p[4] = 1; p[5] = 0x40;
        body = QByteArray("\x00\x00\x01\xe0", 4);
        p.replace(6, 4, body);
    } else if (!body.isEmpty()) {
        p.replace(5, body.size(), body); // after the pointer
    }
    memcpy(p.data() + 184, &number, 4);
    return p;
}
inline quint32 number(const QByteArray &p) { quint32 n; memcpy(&n, p.constData() + 184, 4); return n; }
