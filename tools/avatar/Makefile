# The keepers: render in Blender, convert for LVGL, make the README art.
#
#   make -C tools/avatar                  the lighthouse (v2): render + convert
#   make -C tools/avatar STYLE=v1         the original lantern
#   make -C tools/avatar MOODS=alarm      just one frame, while iterating
#   make -C tools/avatar lvgl             re-convert BOTH keepers' renders
#   make -C tools/avatar readme           banner, strips and the keeper GIF
#
# Then `idf.py build`. The renders, the .blends and the generated C are all
# committed, so a firmware build never needs Blender.
BLENDER ?= /Applications/Blender.app/Contents/MacOS/Blender
PYTHON  ?= python3
ROOT    := ../..
STYLE   ?= v2
MOODS   ?=

all: render
	cd $(ROOT) && $(PYTHON) tools/avatar/to_lvgl.py $(STYLE)

render:
	cd $(ROOT) && KEEPER_STYLE=$(STYLE) $(BLENDER) -b -P tools/avatar/build_avatar.py -- $(MOODS)

lvgl:
	cd $(ROOT) && $(PYTHON) tools/avatar/to_lvgl.py v1 && $(PYTHON) tools/avatar/to_lvgl.py v2

readme:
	cd $(ROOT) && $(PYTHON) tools/avatar/make_banner.py && $(PYTHON) tools/avatar/make_gif.py v2

.PHONY: all render lvgl readme
