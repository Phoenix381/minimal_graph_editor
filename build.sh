#!/bin/sh
# Сборка редактора графов на Linux.
# Использует локально собранную FLTK из third_party/fltk-install,
# иначе — системную.
set -eu
cd "$(dirname "$0")"

if [ -x third_party/fltk-install/bin/fltk-config ]; then
  FLTK_CONFIG=third_party/fltk-install/bin/fltk-config
elif command -v fltk-config >/dev/null 2>&1; then
  FLTK_CONFIG=fltk-config
else
  echo "FLTK не найдена. Соберите её в third_party или установите системный пакет." >&2
  exit 1
fi

echo "FLTK: $FLTK_CONFIG"
$FLTK_CONFIG --use-images --compile graph.cpp
echo "Готово: ./graph"
