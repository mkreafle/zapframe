#!/bin/bash
# Builds the app in a container. Usage: ./build.sh [gradle tasks]
mkdir -p "$HOME/.cache/zapper-tv-gradle/android-home" "$HOME/zapper-tv-key"
cd "$(dirname "$(readlink -f "$0")")" && exec podman run --rm --security-opt label=disable -v "$PWD:/src" -v "$HOME/Android/Sdk:/sdk:ro" \
    -v "$HOME/.cache/zapper-tv-gradle:/gradle" -v "$HOME/.cache/zapper-tv-gradle/android-home:/root/.android" -v "$HOME/zapper-tv-key:/key:ro" -e ANDROID_HOME=/sdk -e GRADLE_USER_HOME=/gradle -w /src zapper-android \
    sh ./gradlew --no-daemon -q "${@:-assembleDebug}"
