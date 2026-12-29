.PHONY: check fmt fmt-check third-party-check qt-modules-check build test core-only docs docs-check docs-index docs-index-check firmware-test clean

CLANG_FORMAT ?= clang-format
# Our own C++ only: third_party/ and firmware/ keep their upstream style.
FORMAT_DIRS := $(wildcard src tests)
FORMAT_FIND := find $(FORMAT_DIRS) -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' \) -print0

# Everything that must pass before showing a diff for review (01-architecture §7).
check: fmt-check third-party-check qt-modules-check build test core-only

# Vendored files must match the hashes pinned in third_party/SHA256SUMS.
third-party-check:
	cd third_party && sha256sum --check --strict --quiet SHA256SUMS

# Only whitelisted Qt modules (01-architecture §4); the CI job `qt-modules` runs the same script.
qt-modules-check:
	python3 -I scripts/check_qt_modules.py

fmt:
	@[ -z "$(FORMAT_DIRS)" ] || $(FORMAT_FIND) | xargs -0 -r $(CLANG_FORMAT) -i

fmt-check:
	@[ -z "$(FORMAT_DIRS)" ] || $(FORMAT_FIND) | xargs -0 -r $(CLANG_FORMAT) --dry-run -Werror

build:
	cmake --preset dev
	cmake --build --preset dev

test: build
	ctest --preset dev

# No Qt, no devices: the CI `core-only` job.
core-only:
	cmake --preset core-only
	cmake --build --preset core-only
	ctest --preset core-only

# Node reference generated from the registry (docs/nodes.md) and the help patches (examples/help/).
# `hyd` is built from M3 on; until then this target stops with a message.
HYD ?= build/dev/bin/hyd
docs:
	@[ -x "$(HYD)" ] || { echo "$(HYD) not found: build it first (hyd appears in M3)"; exit 1; }
	$(HYD) docs --out docs/nodes.md --patches examples/help

# The generated reference against the committed one: every node the C++ build has must match byte for
# byte; the rest (devices, cv, Python: M7, M9, M10) is still the Rust reference. Replaces `make docs`
# + "tree unchanged" in the docs-in-sync job until the registries match.
docs-check:
	python3 -I scripts/ci/docs_subset.py $(HYD) .

# Documentation index (docs/INDEX.md); the CI job runs the --check form.
docs-index:
	python3 -I docs/tools/gen_index.py

docs-index-check:
	python3 -I docs/tools/gen_index.py --check

# The user guide: its check against the program, its pictures, its web site (build/site).
.PHONY: guide-check guide-shots guide-nodes guide-node-shots site
guide-check:
	python3 -I docs/tools/check_guide.py $(HYD)
guide-shots:
	python3 docs/tools/guide_shots.py
# The pages of the nodes (docs/node_texts → docs/guide/nodes) and their pictures (NODES="a b": only these).
guide-nodes:
	python3 docs/tools/build_nodes.py
guide-node-shots:
	python3 docs/tools/guide_shots.py nodes $(NODES)
site:
	python3 docs/tools/build_site.py

# Host checks of the ESP32 library (OSC codec test + type check against ESP32 API stand-ins).
firmware-test:
	mkdir -p build/firmware
	g++ -std=c++17 -Wall -Wextra -Werror -I firmware/esp32/test -I firmware/esp32/HydridaeLink/src \
		firmware/esp32/test/osc_test.cpp firmware/esp32/HydridaeLink/src/OscMessage.cpp -o build/firmware/osc_test
	./build/firmware/osc_test
	g++ -std=c++17 -Wall -Wextra -Werror -fsyntax-only -I firmware/esp32/test -I firmware/esp32/HydridaeLink/src \
		firmware/esp32/HydridaeLink/src/HydridaeLink.cpp

clean:
	rm -rf build
