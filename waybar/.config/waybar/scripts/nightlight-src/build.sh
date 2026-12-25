#!/usr/bin/env bash
# Сборка nightlight — минимального демона ночного освещения
# (wlr-gamma-control-unstable-v1). Бинарник кладётся рядом с waybar-скриптами.
set -euo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT="${SRC_DIR}/../nightlight"

cd "$SRC_DIR"

if ! command -v wayland-scanner >/dev/null 2>&1; then
  echo "wayland-scanner не найден (пакет wayland)" >&2
  exit 1
fi
if ! pkg-config --exists wayland-client; then
  echo "wayland-client не найден (пакеты wayland, libwayland)" >&2
  exit 1
fi

wayland-scanner client-header gamma.xml gamma.h
wayland-scanner private-code gamma.xml gamma.c

gcc -O2 -Wall -Wextra nightlight.c gamma.c \
  -o "$OUT" $(pkg-config --cflags --libs wayland-client) -lm

echo "Собрано: $OUT"
