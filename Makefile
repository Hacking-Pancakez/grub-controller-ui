CC ?= cc
CFLAGS ?= -O2 -g
CPPFLAGS += -Itests/include -Iinclude
WARNINGS = -std=c99 -Wall -Wextra -Werror -pedantic

.PHONY: all test clean theme package grub-syntax

all: test theme

build/test_gamepad_parser: tests/test_gamepad_parser.c grub-core/term/gamepad_parser.c include/grub/gamepad_parser.h
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARNINGS) \
		tests/test_gamepad_parser.c grub-core/term/gamepad_parser.c \
		-o $@

test: build/test_gamepad_parser
	./build/test_gamepad_parser
	bash -n scripts/apply-to-grub.sh scripts/install-theme.sh tests/check-grub-syntax.sh
	sh -n config/06_controller_input config/41_controller_theme

grub-syntax:
	@test -n "$(GRUB_SRC)" || { echo "Set GRUB_SRC=/path/to/grub-source" >&2; exit 2; }
	./tests/check-grub-syntax.sh "$(GRUB_SRC)"

theme: theme/controller-deck/background.png

theme/controller-deck/background.png: theme/controller-deck/background.svg
	@if command -v rsvg-convert >/dev/null 2>&1; then \
		rsvg-convert -o "$@" "$<"; \
	elif command -v inkscape >/dev/null 2>&1; then \
		inkscape "$<" --export-filename="$@" >/dev/null; \
	elif command -v magick >/dev/null 2>&1; then \
		magick "$<" "$@"; \
	elif command -v convert >/dev/null 2>&1; then \
		convert -background none "$<" "$@"; \
	else \
		echo "Install Inkscape, ImageMagick, or librsvg to render the theme." >&2; exit 1; \
	fi

package: all
	rm -f build/grub-controller-ui.zip
	cd .. && zip -qr grub-controller-ui/build/grub-controller-ui.zip grub-controller-ui \
		-x 'grub-controller-ui/build/*' \
		-x 'grub-controller-ui/tests/grub-build/*' \
		-x 'grub-controller-ui/.git/*'

clean:
	rm -rf build theme/controller-deck/background.png
