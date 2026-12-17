# GRAPHIX (PPSA99420) - Native PS5 OpenGL 4.6 Core application.
# Built on ps5-native-app-boilerplate & ps5-opengl (same stack as ProsperoStore).
# SPDX-License-Identifier: GPL-3.0-or-later

APP_DEFINITIONS := GL_GLEXT_PROTOTYPES=1
APP_INCLUDE_PATHS := src src/third_party .deps/ps5-opengl/current/include
APP_STATIC_ARCHIVES := .deps/ps5-opengl/libps5opengl-group.a
APP_IMPORT_STUBS := .deps/ps5-opengl/current/lib/libSceAgc.so .deps/ps5-opengl/current/lib/libSceAgcDriver.so build/system-keyboard/libSceCommonDialog.so
APP_WRAP_SYMBOLS := malloc calloc realloc free posix_memalign malloc_usable_size sceSystemServiceHideSplashScreen
APP_HEAP_SIZE := 0x18000000
APP_LAPY_HELPER := 1
APP_ROOT_FILES :=

USE_CCACHE ?= 0

include Makefile

.PHONY: opengl system-keyboard-imports release-zip
opengl:
	@bash tools/prepare-opengl.sh

system-keyboard-imports:
	@bash examples/system-keyboard/build-import.sh >/dev/null

app: opengl system-keyboard-imports

# Rewrite release ZIP so every entry carries mode 0777 (required by PS5 to avoid CE-107750-0).
release-zip: app
	@python3 tools/store-zip-modes.py dist/PPSA99420.zip
