#!/bin/sh
# Runs the recorder as the user that owns shares on the server, so that its files can be moved and deleted there.
umask "${UMASK:-000}"
[ "$(id -u)" = 0 ] || exec zapframe-recorder
chown "${PUID:-99}:${PGID:-100}" /config
exec setpriv --reuid="${PUID:-99}" --regid="${PGID:-100}" --clear-groups zapframe-recorder
