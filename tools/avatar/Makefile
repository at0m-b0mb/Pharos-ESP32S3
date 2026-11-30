# The keeper: render in Blender, convert for LVGL.
#
#   make -C tools/avatar            every mood (a few minutes on the GPU)
#   make -C tools/avatar MOODS=alarm   just one, while iterating
#   make -C tools/avatar lvgl       re-convert existing renders only
#
# Then `idf.py build`. The renders, the .blend and the generated C are all
# committed, so a firmware build never needs Blender.
BLENDER ?= /Applications/Blender.app/Contents/MacOS/Blender
PYTHON  ?= python3
ROOT    := ../..
MOODS   ?=

all: render lvgl

render:
	cd $(ROOT) && $(BLENDER) -b -P tools/avatar/build_avatar.py -- $(MOODS)

lvgl:
	cd $(ROOT) && $(PYTHON) tools/avatar/to_lvgl.py

.PHONY: all render lvgl
