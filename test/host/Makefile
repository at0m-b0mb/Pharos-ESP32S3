# Host test build. No ESP-IDF, no toolchain, no board.
#
#   make            build and run
#   make clean
#
# Everything under test here is deliberately free of ESP-IDF: the detection
# engines, the ingest ring and the round-screen geometry are plain C, so they
# can be developed and regression-tested on a laptop and only then flashed.

ROOT := ../..
CC ?= cc
CFLAGS ?= -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter \
          -fno-strict-aliasing
INCLUDES := \
  -I$(ROOT)/components/pharos_core/include \
  -I$(ROOT)/components/pharos_engine/include \
  -I$(ROOT)/components/pharos_radio/include \
  -I$(ROOT)/components/pharos_ui/include \
  -I$(ROOT)/components/pharos_audio/include \
  -I$(ROOT)/components/pharos_engine/include

SRCS := \
  test_pharos.c \
  test_engines.c \
  test_privacy.c \
  test_region.c \
  test_range.c \
  test_chain.c \
  test_redteam.c \
  test_locate.c \
  test_console.c \
  test_sentinel.c \
  test_harvest.c \
  test_aegis.c \
  test_squall.c \
  test_vigil.c \
  test_vigil_page.c \
  test_watch.c \
  test_rival.c \
  test_acoustic.c test_attrib.c test_pulse.c test_skew.c \
  test_theme.c \
  test_style.c \
  test_halo.c \
  test_catalogue.c \
  test_tower.c \
  test_survey.c \
  test_ring.c \
  test_motion.c \
  test_roster.c \
  test_wps.c \
  test_frame.c \
  test_air.c \
  test_fan.c \
  test_fix_watch.c \
  test_fix_harvest.c \
  test_fix_tags.c \
  test_fix_names.c \
  test_fix_estate.c \
  test_fix_plumbing.c \
  test_ward11.c \
  test_tamper.c \
  $(ROOT)/components/pharos_ui/pharos_theme.c \
  $(ROOT)/components/pharos_ui/pharos_style.c \
  $(ROOT)/components/pharos_ui/pharos_halo.c \
  $(ROOT)/components/pharos_core/pharos_conf.c \
  $(ROOT)/components/pharos_engine/pharos_catalogue.c \
  $(ROOT)/components/pharos_engine/pharos_sight.c \
  $(ROOT)/components/pharos_engine/pharos_tower.c \
  $(ROOT)/components/pharos_engine/pharos_survey.c \
  $(ROOT)/components/pharos_engine/pharos_motion.c \
  $(ROOT)/components/pharos_engine/pharos_roster.c \
  $(ROOT)/components/pharos_engine/pharos_wps.c \
  $(ROOT)/components/pharos_engine/pharos_frame.c \
  $(ROOT)/components/pharos_core/pharos_bus.c \
  $(ROOT)/components/pharos_core/pharos_caps.c \
  $(ROOT)/components/pharos_core/pharos_lens.c \
  $(ROOT)/components/pharos_core/pharos_fan.c \
  $(ROOT)/components/pharos_engine/pharos_air.c \
  $(ROOT)/components/pharos_engine/pharos_acoustic.c \
  $(ROOT)/components/pharos_engine/pharos_attrib.c \
  $(ROOT)/components/pharos_engine/pharos_pulse.c \
  $(ROOT)/components/pharos_engine/pharos_skew.c \
  $(ROOT)/components/pharos_engine/pharos_aegis.c \
  $(ROOT)/components/pharos_engine/pharos_census.c \
  $(ROOT)/components/pharos_engine/pharos_console.c \
  $(ROOT)/components/pharos_engine/pharos_chain.c \
  $(ROOT)/components/pharos_engine/pharos_dot11.c \
  $(ROOT)/components/pharos_engine/pharos_flood.c \
  $(ROOT)/components/pharos_engine/pharos_harvest.c \
  $(ROOT)/components/pharos_engine/pharos_karma.c \
  $(ROOT)/components/pharos_engine/pharos_locate.c \
  $(ROOT)/components/pharos_engine/pharos_power.c \
  $(ROOT)/components/pharos_engine/pharos_opsec.c \
  $(ROOT)/components/pharos_engine/pharos_probe.c \
  $(ROOT)/components/pharos_engine/pharos_range.c \
  $(ROOT)/components/pharos_engine/pharos_report.c \
  $(ROOT)/components/pharos_engine/pharos_rival.c \
  $(ROOT)/components/pharos_engine/pharos_sentinel.c \
  $(ROOT)/components/pharos_engine/pharos_sha256.c \
  $(ROOT)/components/pharos_engine/pharos_squall.c \
  $(ROOT)/components/pharos_engine/pharos_twin.c \
  $(ROOT)/components/pharos_engine/pharos_vigil.c \
  $(ROOT)/components/pharos_engine/pharos_vigil_page.c \
  $(ROOT)/components/pharos_engine/pharos_ward11.c \
  $(ROOT)/components/pharos_engine/pharos_tamper.c \
  $(ROOT)/components/pharos_engine/pharos_watch.c \
  $(ROOT)/components/pharos_ui/pharos_dial.c \
  $(ROOT)/components/pharos_radio/pharos_region.c \
  $(ROOT)/components/pharos_ui/pharos_round.c

BIN := test_pharos

.PHONY: all run clean
all: run

# HEADERS ARE PREREQUISITES TOO.
#
# This rule used to list only $(SRCS), so editing a header did NOT rebuild -
# make saw every .c file older than the binary and did nothing. A rename in
# pharos_style.h then "passed" locally against a stale binary and failed in CI,
# which is the worst possible order to find out. Everything under the audited
# include dirs is a prerequisite now; a full rebuild here takes seconds.
HEADERS := $(wildcard \
  $(ROOT)/components/*/include/*.h \
  $(ROOT)/test/host/*.h)

# ALWAYS RELINK, AND THE REASON IS NOT PARANOIA.
#
# make compares modification times with one-second granularity. An edit that
# lands in the same second as the previous build looks no newer than the
# binary, so make skips the compile and runs the OLD executable - which then
# prints "0 failures" about code that is not what is on disk. That happened
# three times in one session, twice right after restoring a file to check that
# a test actually catches the bug it claims to: the suite reported green for a
# reverted fix.
#
# A false green on the project's main correctness gate is far more expensive
# than the few seconds a full relink costs here, and the whole suite is one cc
# invocation anyway.
.PHONY: FORCE
FORCE:

$(BIN): $(SRCS) $(HEADERS) FORCE
	$(CC) $(CFLAGS) $(INCLUDES) $(SRCS) -lm -o $@

run: $(BIN)
	./$(BIN)

clean:
	rm -rf $(BIN) $(BIN).dSYM
