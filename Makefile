# SPDX-FileCopyrightText: 2026 syunnPC
# SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

SHELL := /bin/sh
OUTPUT_DIR ?= build
GUEST_ISO ?= $(OUTPUT_DIR)/ctr-wec7-guest.iso
SOURCE_ARCHIVE ?= $(OUTPUT_DIR)/wec7-for-3ds-source.tar.gz
XORRISO ?= xorriso

design_dir := ce/guest/WinCE7ForCtr
project_dir := $(design_dir)/WinCE7ForCtr
guest_sources := $(wildcard ce/guest/*.c ce/guest/*.cpp ce/guest/*.s \
	ce/guest/*.ps1 ce/guest/*.cmd ce/guest/*.h ce/guest/*.def)
design_sources := $(design_dir)/WinCE7ForCtr.sln \
	$(project_dir)/WinCE7ForCtr.pbxml $(project_dir)/CEBASE.bat \
	$(project_dir)/OSDesign.bib $(project_dir)/OSDesign.db \
	$(project_dir)/OSDesign.reg $(project_dir)/OSDesign.dat
design_sidecars := $(wildcard $(addsuffix .license,$(design_sources)))
license_files := LICENSE NOTICE Licenses/MIT-font.txt fonts/ConsoleFont.bin.license \
	$(wildcard Licenses/LicenseRef-*.txt)
guest_files := $(filter-out ce/guest/ConsoleFontData.h,$(guest_sources)) \
	$(design_sources) $(design_sidecars) fonts/ConsoleFont.bin $(license_files) \
	EFI/BOOT/CTRBOOT.CFG EFI/BOOT/CTRBOOT.CFG.license
archive_files := $(guest_files) tools/font-editor/FontEditor.cs \
	tools/font-editor/Build-FontEditor.cmd README.md Makefile .gitignore .gitattributes

.PHONY: all guest-iso source-archive clean
all: guest-iso

guest-iso:
	@set -eu; \
	mkdir -p -- "$(dir $(GUEST_ISO))"; \
	stage=$$(mktemp -d); \
	tmp=$$(mktemp "$(GUEST_ISO).XXXXXX"); \
	trap 'rm -rf -- "$$stage"; rm -f -- "$$tmp"' EXIT HUP INT TERM; \
	cp --parents -t "$$stage" -- $(guest_files); \
	$(XORRISO) -as mkisofs -J -R -joliet-long -V CTR_WEC7_GUEST -o "$$tmp" "$$stage"; \
	mv -f -- "$$tmp" "$(GUEST_ISO)"

source-archive:
	@set -eu; \
	mkdir -p -- "$(dir $(SOURCE_ARCHIVE))"; \
	work=$$(mktemp -d); \
	tmp=$$(mktemp "$(SOURCE_ARCHIVE).XXXXXX"); \
	trap 'rm -rf -- "$$work"; rm -f -- "$$tmp"' EXIT HUP INT TERM; \
	stage="$$work/wec7-for-3ds-source"; \
	mkdir -p -- "$$stage"; \
	cp --parents -t "$$stage" -- $(archive_files); \
	tar -czf "$$tmp" -C "$$work" wec7-for-3ds-source; \
	mv -f -- "$$tmp" "$(SOURCE_ARCHIVE)"

clean:
	rm -f -- "$(GUEST_ISO)" "$(SOURCE_ARCHIVE)"
