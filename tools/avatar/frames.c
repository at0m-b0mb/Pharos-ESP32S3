/* Print the keeper's frame sequence exactly as the firmware animates it.
 *
 *   frames <mood> <start_ms> <duration_ms> <step_ms>
 *
 * One frame name per line, from ph_mood_frame() - the same function the
 * device calls every repaint. tools/avatar/make_gif.py turns the list into
 * the README animation, so the GIF cannot show the keeper doing anything the
 * device does not. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pharos_halo.h"

int main(int argc, char **argv)
{
    if (argc < 5) {
        fprintf(stderr, "usage: frames <mood> <start_ms> <dur_ms> <step_ms>\n");
        return 2;
    }
    ph_mood_t base = PH_MOOD_N;
    for (unsigned m = 0; m < PH_MOOD_N; m++) {
        if (strcmp(ph_mood_name((ph_mood_t)m), argv[1]) == 0) base = (ph_mood_t)m;
    }
    if (base == PH_MOOD_N) {
        fprintf(stderr, "no mood %s\n", argv[1]);
        return 2;
    }
    const unsigned t0 = (unsigned)atoi(argv[2]);
    const unsigned dur = (unsigned)atoi(argv[3]);
    const unsigned step = (unsigned)atoi(argv[4]);
    for (unsigned t = t0; t < t0 + dur; t += step) {
        printf("%s\n", ph_mood_name(ph_mood_frame(base, t)));
    }
    return 0;
}
