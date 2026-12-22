/* Pharos console - the watches: which run, what they found, and the drill. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "console_cmds.h"
#include "pharos_hud.h"
#include "pharos_lens.h"
#include "pharos_range.h"
#include "pharos_survey.h"
#include "pharos_survey_hook.h"
#include "pharos_tower.h"
#include "pharos_ui.h"

/* Provided by the Roster lens component. */
unsigned pharos_lens_roster_export(char *buf, unsigned cap, bool redact);
unsigned pharos_lens_roster_count(void);

/* `lens` - switch lenses from the CLI, same order as the touch zones. */
int cli_lens(int argc, char **argv)
{
    if (argc < 2) {
        for (unsigned i = 0; i < pharos_lens_count(); i++) {
            const pharos_lens_t *l = pharos_lens_at(i);
            const pharos_lens_t *a = pharos_lens_active();
            /* 16, not 14: "train.footprint" is fifteen characters, so a
             * 14-wide column swallowed the separator and the summaries after
             * it lost their alignment - and anything parsing this list on two
             * spaces lost that lens entirely. */
            printf("  %c %-16s %s\n", (a && a == l) ? '*' : ' ', l->id, l->summary);
        }
        return 0;
    }
    printf(pharos_ui_request_lens(argv[1]) ? "starting: %s\n" : "no such lens: %s\n",
           argv[1]);
    return 0;
}

/* Print exactly what the DETAIL page is showing.
 *
 * The screen is the product, and until now the only way to check what was on
 * it was to photograph it. This asks the active lens for the same rows the HUD
 * asks for, through the same callback, so a wrong column or a truncated name
 * shows up in a log instead of in somebody's hand. */
int cli_rows(int argc, char **argv)
{
    (void)argc; (void)argv;
    const pharos_lens_t *l = pharos_lens_active();
    if (!l) {
        printf("no lens running\n");
        return 1;
    }
    if (!l->row) {
        printf("%s has no detail page\n", l->id);
        return 0;
    }
    printf("%s detail - %s | %s\n", l->id,
           l->row_head_left ? l->row_head_left : "",
           l->row_head_right ? l->row_head_right : "");
    static const char *tone[] = { "", "dim", "GOOD", "WARN", "BAD" };
    int opened = -1;
    const int cursor = pharos_ui_detail_cursor(&opened);
    struct pharos_lens_row r;
    unsigned i = 0;
    for (; i < 240u; i++) {
        memset(&r, 0, sizeof(r));
        if (!l->row(i, &r)) {
            break;
        }
        /* The marker is the point of printing this at all: which row the
         * centre tap would act on is the thing a photograph cannot settle. */
        printf("%s %2u  %-26s %-11s %s\n", ((int)i == cursor) ? " >" : "  ", i,
               r.left, r.right, (r.tone < 5) ? tone[r.tone] : "");
    }
    printf("  (%u rows, %u page(s) of %u)\n", i,
           i ? (i + PHAROS_HUD_ROWS - 1u) / PHAROS_HUD_ROWS : 1u, PHAROS_HUD_ROWS);
    if (cursor < 0) {
        printf("  detail page is not up (nav detail to open it)\n");
    } else if (l->row_edit || l->row_expand) {
        printf("  centre tap: %s row %d\n",
               l->row_edit ? "changes or opens" : "opens", cursor);
    }

    /* And what the opened row is showing, since that is a second page nothing
     * else can print. */
    if (opened >= 0 && l->row_expand) {
        printf("  -- row %d opened --\n", opened);
        for (unsigned k = 0; k < 240u; k++) {
            memset(&r, 0, sizeof(r));
            if (!l->row_expand((unsigned)opened, k, &r)) {
                break;
            }
            printf("     %2u  %-26s %-11s %s\n", k, r.left, r.right,
                   (r.tone < 5) ? tone[r.tone] : "");
        }
    }
    return 0;
}

/* `ring` - which watches the home screen carries, and how often each has its
 * turn. */
int cli_ring(int argc, char **argv)
{
    const unsigned n = pharos_ui_ring_count();
    if (argc >= 2 && strcmp(argv[1], "reset") == 0) {
        pharos_ui_ring_reset();
        printf("ring: back to defaults\n");
        return 0;
    }
    if (argc >= 2) {
        const int i = atoi(argv[1]);
        if (i < 0 || (unsigned)i >= n) {
            printf("watch out of range (0-%u)\n", n ? n - 1u : 0u);
            return 1;
        }
        if (argc >= 3) {
            const int p = atoi(argv[2]);
            for (int k = 0; k < 8; k++) {
                uint8_t cur = 1;
                pharos_ui_ring_at((unsigned)i, NULL, NULL, &cur, NULL);
                if ((int)cur == p) {
                    break;
                }
                pharos_ui_ring_cycle_period((unsigned)i);
            }
        } else if (!pharos_ui_ring_toggle((unsigned)i)) {
            printf("refused: that is the last watch armed\n");
            return 1;
        }
    }
    printf("ring: %ums a lap, rotation %s\n", (unsigned)pharos_ui_ring_lap_ms(),
           pharos_ui_ring_running() ? "running" : "PAUSED");
    for (unsigned i = 0; i < n; i++) {
        const char *name = NULL;
        bool armed = false;
        uint8_t period = 1, st = 0;
        if (!pharos_ui_ring_at(i, &name, &armed, &period, &st)) {
            break;
        }
        printf("  %2u  %-9s %-3s  every %u lap(s)\n", i, name ? name : "?",
               armed ? "on" : "off", (unsigned)period);
    }
    printf("  ring <n> toggles; ring <n> <1-%u> sets how often\n",
           (unsigned)PTW_MAX_PERIOD);
    return 0;
}

/* `tower` - whose turn it is, and what each watch found. */
int cli_tower(int argc, char **argv)
{
    (void)argc; (void)argv;
    /* Sixteen watches at about a hundred bytes each, plus the header - 1024
     * cut the list off around the twelfth and said nothing about it. */
    static char buf[2560];
    pharos_ui_tower_dump(buf, sizeof(buf));
    printf("%s", buf);
    return 0;
}

/* `survey` - what this place is like: everything seen this session. */
int cli_survey(int argc, char **argv)
{
    (void)argc; (void)argv;
    psv_report_t r;
    if (!pharos_survey_read((struct psv_report *)&r)) {
        printf("no survey yet\n");
        return 1;
    }
    printf("survey: %s  (%u min%s)\n", r.headline, (unsigned)r.minutes,
           r.truncated ? ", counts are a floor" : "");
    char line[40];
    for (unsigned i = 0; i < 16 && psv_line(&r, i, line, sizeof(line)); i++) {
        printf("  %s\n", line);
    }
    printf("  --\n");
    printf("  networks %u  open %u  no-MFP %u  WPS %u  weak %u  modern %u\n",
           r.networks, r.open, r.no_mfp, r.wps, r.weak, r.modern);
    printf("  devices %u naming %u networks (%u followable)\n", r.devices,
           r.names_leaked, r.trackable);
    printf("  tools seen %u, here now %u\n", r.tools, r.tools_present);
    return 0;
}

/* THE HONEST ROUTE TO CVEs.
 *
 * Pharos cannot reach a device to test it and cannot reach the internet to
 * look one up - it holds a transmit fence, and that fence is the whole reason
 * the device can be trusted in somebody else's building. So the inventory
 * leaves here as text, and a machine that IS allowed to talk to the network
 * and to a CVE database finishes the job.
 *
 * Redacted by default: the vendor half of each address is public and carries
 * the device class, and the host half is hashed, so the export can be pasted
 * into a ticket without naming anyone's specific hardware. */
int cli_devices(int argc, char **argv)
{
    const bool raw = (argc >= 2 && strcmp(argv[1], "full") == 0);
    static char buf[3072];
    const unsigned n = pharos_lens_roster_export(buf, sizeof(buf), !raw);
    if (!n) {
        printf("no devices heard yet (run `lens net.roster` and give it a minute)\n");
        return 0;
    }
    printf("# vendor\tmodel\tclass\taddress\texposure  (%u devices%s)\n",
           pharos_lens_roster_count(), raw ? "" : ", redacted");
    fwrite(buf, 1, n, stdout);
    printf("# exposure bits: 1=open 2=WEP 4=WPA1 8=WPS 10=fixed-MAC "
           "20=probes-open 40=no-MFP 80=name-leak 100=WPS-PIN\n");
    printf("# models come from the AP's own WPS beacon - feed them to a CVE\n"
           "# database from a machine that is allowed to talk to one.\n");
    printf("# `devices full` for unredacted addresses\n");
    return 0;
}

/* `drill` - the device tests itself: a training scenario played through the
 * real detection and alert path, nothing transmitted. `drill` lists them,
 * `drill <n>` plays one, `drill stop` ends it and clears what it left. */
int cli_drill(int argc, char **argv)
{
    if (argc < 2) {
        printf("drill: play an attack to myself (nothing is transmitted)\n");
        for (unsigned i = 0; i < (unsigned)PR_SCENARIO_COUNT; i++) {
            printf("  drill %u   %s - %s\n", i, pr_scenario_name((pr_scenario_t)i),
                   pr_scenario_teaches((pr_scenario_t)i));
        }
        printf("  drill stop   end it and clear its findings\n");
        return 0;
    }
    if (strcmp(argv[1], "stop") == 0) {
        pharos_ui_drill_stop();
        printf("drill: stopped\n");
        return 0;
    }
    const unsigned n = (unsigned)strtoul(argv[1], NULL, 10);
    if (!pharos_ui_drill_start(n)) {
        printf("drill: no such scenario (try `drill`)\n");
        return 1;
    }
    printf("drill: playing '%s' - everything it raises is marked DRILL\n",
           pr_scenario_name((pr_scenario_t)n));
    return 0;
}
