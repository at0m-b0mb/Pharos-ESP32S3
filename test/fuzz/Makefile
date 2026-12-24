# Pharos - the fuzz harness for the parsers that read hostile input.
#
# Built with ASan and UBSan ON BY DEFAULT, because without them this only
# proves the parsers return - the sanitizers are what detect the fault. A
# build without them is almost pointless, so it is not the default.
#
#   make            # a short run of both, what CI does
#   make long       # a million iterations
#   make replay SEED=12345         # one input, for a reported failure
#   make replay-state SEED=12345   # one verdict stream, likewise
#   make replay-listen SEED=12345  # one stream to the listeners, likewise
#
# There are three harnesses. fuzz.c drives the PARSERS with hostile bytes,
# the radio callback's frame reader (pfr_read) first among them;
# fuzz_state.c drives six SCORING ENGINES with hostile event streams and
# checks that the verdicts stay honest - that no number ever exceeds the
# ceiling its evidence earned. fuzz_listen.c does the same for every other
# engine that is handed what a stranger transmits (Watch, Rival, Karma,
# Ward's checks, Tamper, Probe, Squall, Skew, Locate, the attribution,
# Sentinel, the report writer), for those fed by the board's own senses and
# flash (the microphone, the motion sensor, the survey, the sightings book,
# the saved ring), and for the console.
#
# Not in any of the three, because nothing a stranger chooses reaches them:
# the drill generator, the battery arithmetic, SHA-256 and the custody chain
# built on it. They have host tests and no fuzzer.
#
# The seed sequence is deterministic: the same seed gives the same bytes on
# every machine, so a failure is replayable with one number rather than with a
# corpus file.

ROOT := ../..

CFLAGS ?= -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter \
          -fno-strict-aliasing \
          -fsanitize=undefined,address -fno-sanitize-recover=all \
          -I$(ROOT)/components/pharos_core/include \
          -I$(ROOT)/components/pharos_engine/include

# Only the pure engines. Anything that includes esp_*.h cannot build here, and
# does not need to: the parsers are deliberately free of the platform.
SRCS := fuzz.c \
  $(ROOT)/components/pharos_engine/pharos_dot11.c \
  $(ROOT)/components/pharos_engine/pharos_frame.c \
  $(ROOT)/components/pharos_engine/pharos_air.c \
  $(ROOT)/components/pharos_engine/pharos_wps.c \
  $(ROOT)/components/pharos_engine/pharos_vigil.c \
  $(ROOT)/components/pharos_engine/pharos_roster.c

HDRS := $(wildcard $(ROOT)/components/pharos_engine/include/*.h) \
        $(wildcard $(ROOT)/components/pharos_core/include/*.h) \
        $(wildcard ../host/*.inc)

# The scoring engines, for the verdict harness.
STATE_SRCS := fuzz_state.c \
  $(ROOT)/components/pharos_engine/pharos_aegis.c \
  $(ROOT)/components/pharos_engine/pharos_census.c \
  $(ROOT)/components/pharos_engine/pharos_twin.c \
  $(ROOT)/components/pharos_engine/pharos_flood.c \
  $(ROOT)/components/pharos_engine/pharos_harvest.c \
  $(ROOT)/components/pharos_engine/pharos_vigil.c \
  $(ROOT)/components/pharos_engine/pharos_vigil_page.c \
  $(ROOT)/components/pharos_engine/pharos_motion.c

# Everything else that listens.
E := $(ROOT)/components/pharos_engine
LISTEN_SRCS := fuzz_listen.c \
  $(E)/pharos_watch.c $(E)/pharos_ward11.c $(E)/pharos_tamper.c \
  $(E)/pharos_karma.c $(E)/pharos_probe.c $(E)/pharos_skew.c \
  $(E)/pharos_locate.c $(E)/pharos_attrib.c $(E)/pharos_rival.c \
  $(E)/pharos_squall.c $(E)/pharos_air.c $(E)/pharos_pulse.c \
  $(E)/pharos_acoustic.c $(E)/pharos_motion.c $(E)/pharos_survey.c \
  $(E)/pharos_sight.c $(E)/pharos_catalogue.c $(E)/pharos_tower.c \
  $(E)/pharos_report.c $(E)/pharos_sentinel.c $(E)/pharos_census.c \
  $(E)/pharos_console.c $(E)/pharos_opsec.c \
  $(ROOT)/components/pharos_core/pharos_conf.c

ITERS ?= 200000
STATE_ITERS ?= 50000
LISTEN_ITERS ?= 20000
SEED  ?= 1

.PHONY: all long replay replay-state replay-listen clean

all: fuzz fuzz_state fuzz_listen
	./fuzz $(ITERS) $(SEED)
	./fuzz_state $(STATE_ITERS) $(SEED)
	./fuzz_listen $(LISTEN_ITERS) $(SEED)

long: fuzz fuzz_state fuzz_listen
	./fuzz 1000000 $(SEED)
	./fuzz_state 250000 $(SEED)
	./fuzz_listen 250000 $(SEED)

replay: fuzz
	./fuzz 1 $(SEED)

replay-state: fuzz_state
	./fuzz_state 1 $(SEED)

replay-listen: fuzz_listen
	./fuzz_listen 1 $(SEED)

fuzz: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(SRCS) -lm -o $@

fuzz_state: $(STATE_SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(STATE_SRCS) -lm -o $@

fuzz_listen: $(LISTEN_SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(LISTEN_SRCS) -lm -o $@

clean:
	rm -rf fuzz fuzz_state fuzz_listen fuzz.dSYM fuzz_state.dSYM fuzz_listen.dSYM
