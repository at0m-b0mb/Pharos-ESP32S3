# The keepers: render in Blender, convert for LVGL, make the README art.
#
#   make -C tools/avatar                  the lighthouse (v2): render + convert
#   make -C tools/avatar STYLE=v1         the original lantern
#   make -C tools/avatar MOODS=alarm      just one frame, while iterating
#   make -C tools/avatar lvgl             re-convert BOTH keepers' renders and the props
#   make -C tools/avatar readme           banner, strips and the keeper GIF
#   make -C tools/avatar props            the things it finds: render + convert
#   make -C tools/avatar props PROPS=drone  just one, while iterating
#
# Then `idf.py build`. The renders, the .blends and the generated C are all
# committed, so a firmware build never needs Blender.
BLENDER ?= /Applications/Blender.app/Contents/MacOS/Blender
PYTHON  ?= python3
ROOT    := ../..
STYLE   ?= v2
MOODS   ?=
PROPS   ?=

all: render
	cd $(ROOT) && $(PYTHON) tools/avatar/to_lvgl.py $(STYLE)

render:
	cd $(ROOT) && KEEPER_STYLE=$(STYLE) $(BLENDER) -b -P tools/avatar/build_avatar.py -- $(MOODS)

lvgl:
	cd $(ROOT) && $(PYTHON) tools/avatar/to_lvgl.py v1 && $(PYTHON) tools/avatar/to_lvgl.py v2 && $(PYTHON) tools/avatar/props_to_lvgl.py

props:
	cd $(ROOT) && $(BLENDER) -b -P tools/avatar/build_props.py -- $(PROPS)
	cd $(ROOT) && $(PYTHON) tools/avatar/props_to_lvgl.py

readme:
	cd $(ROOT) && $(PYTHON) tools/avatar/make_banner.py && $(PYTHON) tools/avatar/make_gif.py v2

.PHONY: all render lvgl props readme
