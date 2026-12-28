# Shortcuts around Meson. `make help` lists them.
BUILD  ?= build
PREFIX ?= /usr/local

.PHONY: help build test run install uninstall clean deb deb-check

help: ## Show this list
	@grep -E '^[a-z-]+:.*## ' $(MAKEFILE_LIST) | awk -F ':.*## ' '{printf "  make %-10s %s\n", $$1, $$2}'

$(BUILD)/build.ninja:
	meson setup $(BUILD) --prefix=$(PREFIX)

build: $(BUILD)/build.ninja ## Compile into ./build
	meson compile -C $(BUILD)

test: build ## Run the tests
	meson test -C $(BUILD) --print-errorlogs

run: build ## Compile and start the program
	$(BUILD)/manzolo-disks

install: build ## Install under PREFIX (default /usr/local; may need sudo)
	meson install -C $(BUILD)

uninstall: ## Remove what `make install` installed
	ninja -C $(BUILD) uninstall

VERSION = $(shell sed -n "s/^  version: '\(.*\)',$$/\1/p" meson.build)
WINDOW  = $(firstword $(wildcard dist/manzolo-disks_$(VERSION)_*.deb))

deb: ## Build the two Debian packages, window and tool, in a clean Debian 13 container (dist/)
	packaging/build-deb.sh

deb-check: ## Install the two packages of dist/ in clean containers and start them
	packaging/check-deb.sh "$(WINDOW)" debian:13
	packaging/check-deb.sh "$(WINDOW)" ubuntu:26.04

clean: ## Delete the build folder
	rm -rf $(BUILD)
