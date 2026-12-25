#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p ../modules
cc -shared -fPIC -O2 -Wall -Wextra \
	-o ../modules/power.so power.c \
	$(pkg-config --cflags --libs gtk+-3.0 gmodule-export-2.0)
echo "built: $(cd ../modules && pwd)/power.so"
