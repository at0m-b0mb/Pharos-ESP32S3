#ifndef PHAROS_TEST_SUPPORT_H
#define PHAROS_TEST_SUPPORT_H

#include <math.h>

/* M_PI is POSIX, not ISO C, and gcc -std=c11 therefore does not define it.
 * Apple's libc does regardless, so this only ever breaks in CI. */
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <stdio.h>
#include <string.h>

extern unsigned g_checks, g_fails;
void banner(const char *s);

#define CHECK(cond, fmt, ...)                                                     \
    do {                                                                          \
        g_checks++;                                                               \
        if (!(cond)) {                                                            \
            g_fails++;                                                            \
            printf("  FAIL %s:%d  " fmt "\n", __FILE__, __LINE__, ##__VA_ARGS__); \
        }                                                                         \
    } while (0)

#define CHECK_EQ(a, b) CHECK((long)(a) == (long)(b), "%ld != %ld", (long)(a), (long)(b))
#define CHECK_NEAR(a, b, tol) \
    CHECK(fabs((double)(a) - (double)(b)) <= (tol), "%g vs %g", (double)(a), (double)(b))

/* THE WORDS NO BAND, GRADE OR STATE MAY BE CALLED.
 *
 * docs/POLICY.md section 5: nothing this device shows may say "safe",
 * "clear" or "secure". Each suite used to spell out its own version of this
 * check, and the versions drifted: most looked for SAFE, some for SECURE,
 * two for CLEAR - and three engines shipped a lowest band named CLEAR,
 * which none of their own suites was looking for. One function, used by
 * every suite that names a band, so the next engine cannot be checked
 * against a shorter list than the last. Case does not matter. */
static inline const char *band_word_forbidden(const char *name)
{
    static const char *const k_words[] = { "SAFE", "CLEAR", "SECURE" };
    char up[48];
    size_t n = 0;
    for (; name && name[n] && n + 1 < sizeof(up); n++) {
        const char c = name[n];
        up[n] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
    }
    up[n] = '\0';
    for (size_t i = 0; i < sizeof(k_words) / sizeof(k_words[0]); i++) {
        if (strstr(up, k_words[i])) {
            return k_words[i];
        }
    }
    return NULL;
}
#define CHECK_BAND_WORD(name)                                                \
    CHECK(band_word_forbidden(name) == NULL, "\"%s\" says %s: no band may", \
          (name), band_word_forbidden(name) ? band_word_forbidden(name) : "")

/* Suites defined in test_engines.c */
void test_census(void);
void test_twin(void);
void test_report(void);
void test_dial(void);

/* Suites defined in test_privacy.c */
void test_probe_classify(void);
void test_probe_an_ambiguous_match_links_nobody(void);
void test_probe_grading(void);
void test_probe_link_needs_recency(void);
void test_power(void);

/* Suite defined in test_region.c */
void test_region(void);

/* Suites defined in test_range.c */
void test_range_determinism(void);
void test_range_flood(void);
void test_range_proven(void);
void test_range_calm_and_roaming(void);
void test_range_probe_leak(void);
void test_range_beacon_flood(void);
void test_range_karma(void);
void test_range_pair_spam(void);
void test_range_hs_grab(void);
void test_range_pmkid(void);
void test_range_vocabulary(void);

/* Suites defined in test_chain.c */
void test_sha256(void);
void test_chain(void);
void test_karma(void);

/* Suites defined in test_redteam.c */
void test_flood(void);
void test_opsec(void);

/* Suite defined in test_locate.c */
void test_locate(void);

/* Suites defined in test_console.c */
void test_console_tokenise(void);
void test_console_dispatch(void);
void test_console_help_and_safety(void);

/* Suite defined in test_sentinel.c */
void test_sentinel(void);

/* Suite defined in test_harvest.c */
void test_harvest(void);

/* Suite defined in test_aegis.c */
void test_aegis(void);

/* Suite defined in test_squall.c */
void test_squall(void);

/* Suite defined in test_vigil.c */
void test_vigil(void);

/* Suite defined in test_acoustic.c */
void test_acoustic(void);

/* Suite defined in test_attrib.c */
void test_attrib(void);

/* Suite defined in test_pulse.c */
void test_pulse(void);

/* Suite defined in test_skew.c */
void test_skew(void);

/* Suite defined in test_theme.c */
void test_theme(void);

/* Suite defined in test_style.c */
void test_style(void);

/* Suite defined in test_halo.c */
void test_halo(void);

/* Suite defined in test_catalogue.c */
void test_catalogue(void);

/* Suite defined in test_tower.c */
void test_tower(void);

/* Suite defined in test_survey.c */
void test_survey(void);

/* Suite defined in test_ring.c */
void test_ring(void);

/* Suite defined in test_motion.c */
void test_motion(void);

/* Suite defined in test_roster.c */
void test_roster(void);

/* Suite defined in test_wps.c */
void test_wps(void);
/* Suite defined in test_frame.c */
void test_frame(void);

/* Suite defined in test_vigil_page.c */
void test_vigil_page(void);

/* Suite defined in test_rival.c */
void test_rival(void);

/* Suite defined in test_watch.c */
void test_watch(void);

/* Suite defined in test_air.c */
void test_air(void);

/* Suite defined in test_fan.c */
void test_fan(void);
void test_fix_watch(void);
void test_fix_harvest(void);
void test_fix_tags(void);
void test_fix_names(void);
void test_fix_estate(void);
void test_fix_plumbing(void);

/* Suite defined in test_ward11.c */
void test_ward11(void);

/* Suite defined in test_tamper.c */
void test_tamper(void);

#endif /* PHAROS_TEST_SUPPORT_H */
