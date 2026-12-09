/* SPDX-License-Identifier: GPL-3.0-only */
/* Target selection and transition arithmetic on a 48 kHz fixture track. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "azmod-timestamps.h"
#include "guide.h"

#define CHECK(x)                                        \
    do {                                                \
        if (!(x)) {                                     \
            printf("FAIL line %d: %s\n", __LINE__, #x); \
            return 1;                                   \
        }                                               \
    } while (0)
#define TRACK_RATE 48000

static int same_time(uint64_t first, uint64_t second, unsigned rate)
{
    int order = compare_timestamps(first, second, 1000, rate, 1);
    if (order == AZ_TIME_INVALID) return 0;
    return order == AZ_TIME_EQUAL;
}

static an_deck_t deck(uint32_t pos, int playing)
{
    an_deck_t d;
    memset(&d, 0, sizeof d);
    d.loaded = 1;
    d.playing = playing;
    d.pos_ms = pos;
    d.bpm = 120.0;
    d.rate = 1.0;
    d.sample_rate = TRACK_RATE;
    return d;
}

static int fallback_targets(void)
{
    an_beat_t beats[257];
    for (unsigned i = 0; i < 257; i++) beats[i] = (an_beat_t){ i * 500, 12000, i % 4 + 1 };
    an_analysis_t grid = { .beats = beats, .nbeats = 257 };
    an_target_opts_t opts = { .rule = AN_RULE_GRID16 };
    an_cand_t target, candidates[4];
    CHECK(an_auto_target(&grid, 1000, &opts, &target) == 0);
    CHECK(same_time(target.ms, 32000, TRACK_RATE) && !strcmp(target.label, "16-BAR"));
    CHECK(an_candidates(&grid, 1000, TRACK_RATE, &opts, candidates, 4) == 3);
    for (unsigned i = 0; i < 3; i++) CHECK(same_time(candidates[i].ms, (i + 1) * 32000, TRACK_RATE));
    opts.rule = AN_RULE_GRID32;
    CHECK(an_auto_target(&grid, 1000, &opts, &target) == 0);
    CHECK(same_time(target.ms, 64000, TRACK_RATE));
    CHECK(an_auto_target(&grid, 128000, &opts, &target) < 0);
    grid.nbeats = 0;
    CHECK(an_auto_target(&grid, 0, &opts, &target) < 0);
    const an_cue_t cues[] = { { .time_ms = 1000, .slot = 1, .label = "DROP" },
                              { .time_ms = 5000, .label = "BREAK" } };
    an_analysis_t cue_only = { .cues = cues, .ncues = 2 };
    CHECK(an_find_drop(&cue_only, 0, &target) == 0);
    CHECK(same_time(target.ms, 1000, TRACK_RATE) && !strcmp(target.label, "HC1 DROP"));
    CHECK(an_find_drop(&cue_only, 2000, &target) == 0);
    CHECK(same_time(target.ms, 5000, TRACK_RATE) && !strcmp(target.label, "CUE BREAK"));
    CHECK(an_find_drop(&cue_only, 6000, &target) < 0);
    static const char *const names[] = { "PHRASE", "INTRO", "BUILD", "BREAK", "CHORUS", "OUTRO", "VERSE", "BRIDGE" };
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) CHECK(!strcmp(an_category_name(i), names[i]));
    CHECK(an_phrase_category(1, 2) == AN_CAT_BUILD && an_phrase_category(2, 2) == AN_CAT_VERSE);
    CHECK(an_phrase_category(3, 9) == AN_CAT_CHORUS && an_phrase_category(0, 5) == AN_CAT_CHORUS);
    CHECK(an_phrase_category(1, 40) == AN_CAT_OTHER && an_phrase_category(0, 2) == AN_CAT_OTHER);
    static const int high[] = { 0, 1, 2, 3, 0, 4, 5, 0, 0, 0, 0 };
    static const int other[] = { 0, 1, 6, 6, 6, 6, 6, 6, 7, 4, 5 };
    static const int unknown[] = { 0, 1, 0, 0, 0, 4, 5, 0, 7, 4, 5 };
    for (unsigned kind = 0; kind < 11; ++kind) {
        CHECK(an_phrase_category(1, kind) == high[kind]);
        CHECK(an_phrase_category(2, kind) == other[kind]);
        CHECK(an_phrase_category(3, kind) == other[kind]);
        CHECK(an_phrase_category(0, kind) == unknown[kind]);
        CHECK(an_phrase_category(99, kind) == unknown[kind]);
    }
    return 0;
}

static int unavailable_and_phase_errors(void)
{
    an_deck_t a = deck(1000, 1), b = deck(1000, 1);
    an_loop_t loop = { .valid = 1, .in_ms = 0, .out_ms = 8000, .len_ms = 8000 };
    an_cand_t target = { .ms = 8000, .label = "DROP" };
    an_plan_t p;
    an_plan_target(NULL, &b, &loop, 16000, "TARGET", &target, 0, &p);
    CHECK(p.state == AN_ST_NEED_TRACKS && !p.action && !p.valid);
    a.loaded = 0;
    an_plan_target(&a, &b, &loop, 16000, "TARGET", &target, 0, &p);
    CHECK(p.state == AN_ST_NEED_TRACKS && strstr(p.line2, "LOAD A AND B"));
    a = deck(2000, 1);
    an_plan_target(&a, &b, &loop, 16000, "TARGET", &target, 0, &p);
    CHECK(p.state == AN_ST_OFF && strstr(p.line2, "LATE BY 1000"));
    a.pos_ms = 0;
    an_plan_target(&a, &b, &loop, 16000, "TARGET", &target, 0, &p);
    CHECK(p.state == AN_ST_OFF && strstr(p.line2, "EARLY BY 1000"));
    a.pos_ms = 1000;
    target.ms = 32000;
    an_plan_target(&a, &b, &loop, 8000, "TARGET", &target, 0, &p);
    CHECK(p.state == AN_ST_MISSED && strstr(p.line2, "NEXT WINDOW"));
    return 0;
}

static int offset_grid_targets(void)
{
    an_beat_t beats[260];
    an_analysis_t grid = { .beats = beats, .nbeats = 260 };
    an_target_opts_t opts = { .rule = AN_RULE_GRID16 };
    an_cand_t target, candidates[4];
    /* An analysed track can start on any beat of the bar. */
    for (unsigned first = 2; first <= 4; first++) {
        for (unsigned i = 0; i < 260; i++)
            beats[i] = (an_beat_t){ i * 500, 12000, (i + first - 1) % 4 + 1 };
        uint32_t origin = (5 - first) * 500;
        opts.rule = AN_RULE_GRID16;
        CHECK(an_auto_target(&grid, 2000, &opts, &target) == 0);
        CHECK(same_time(target.ms, origin + 32000, TRACK_RATE));
        CHECK(an_candidates(&grid, 2000, TRACK_RATE, &opts, candidates, 4) == 3);
        for (unsigned i = 0; i < 3; i++)
            CHECK(same_time(candidates[i].ms, origin + (i + 1) * 32000, TRACK_RATE));
        opts.rule = AN_RULE_GRID32;
        CHECK(an_auto_target(&grid, 2000, &opts, &target) == 0);
        CHECK(same_time(target.ms, origin + 64000, TRACK_RATE));
    }
    for (unsigned i = 0; i < 260; i++) beats[i].beat_in_bar = 0;
    CHECK(an_auto_target(&grid, 0, &opts, &target) < 0);
    return 0;
}

static int variable_bar_targets(void)
{
    an_beat_t beats[260];
    int count = 0;
    for (int bar = 0; bar <= 64; ++bar) {
        int length = bar == 4 ? 3 : 4;
        for (int beat = 1; beat <= length; ++beat) {
            beats[count] = (an_beat_t){(uint32_t)count * 500, 12000, beat};
            ++count;
        }
    }
    const an_analysis_t grid = {.beats = beats, .nbeats = count};
    an_target_opts_t opts = {.rule = AN_RULE_GRID16};
    an_cand_t target, candidates[4];
    CHECK(an_auto_target(&grid, 1000, &opts, &target) == 0);
    CHECK(same_time(target.ms, 31500, TRACK_RATE));
    CHECK(an_candidates(&grid, 1000, TRACK_RATE, &opts, candidates, 4) == 3);
    for (unsigned i = 0; i < 3; ++i)
        CHECK(same_time(candidates[i].ms, 32000 * (i + 1) - 500, TRACK_RATE));
    opts.rule = AN_RULE_GRID32;
    CHECK(an_auto_target(&grid, 1000, &opts, &target) == 0);
    CHECK(same_time(target.ms, 63500, TRACK_RATE));
    return 0;
}

static int long_loop_countdowns(void)
{
    an_deck_t a = deck(0, 1), b = deck(0, 1);
    an_loop_t loop = { .valid = 1, .in_ms = 0, .out_ms = 500, .len_ms = 500 };
    an_cand_t target = { .ms = 8000, .label = "DROP" };
    an_plan_t p;
    const uint64_t now = UINT64_C(5000000000);
    /* A one-beat loop can need hundreds of passes before a distant target. */
    an_plan_target(&a, &b, &loop, 128000, "TARGET", &target, now, &p);
    CHECK(p.state == AN_ST_WAIT && !p.window_open);
    CHECK(same_time(p.out_wall_ms, now + 120500, 1000));
    CHECK(fabs(p.bars_action - 60.0) < 0.000001);
    b.playing = 0;
    an_plan_target(&a, &b, &loop, 128000, "TARGET", &target, now, &p);
    CHECK(p.state == AN_ST_START && p.play_now && p.loops == 241);
    CHECK(same_time(p.action_wall_ms, now, 1000));

    /* Playback rates and travel after OUT are still included. */
    a.rate = b.rate = 1.25;
    b.playing = 1;
    an_plan_target(&a, &b, &loop, 128000, "TARGET", &target, now, &p);
    CHECK(p.state == AN_ST_WAIT);
    CHECK(same_time(p.out_wall_ms, now + 96400, 1000));
    b.playing = 0;
    an_plan_target(&a, &b, &loop, 128000, "TARGET", &target, now, &p);
    CHECK(p.state == AN_ST_START && p.play_now && p.loops == 241);
    CHECK(same_time(p.action_wall_ms, now, 1000));

    a.rate = b.rate = 1.0;
    b.playing = 1;
    a.pos_ms = 119999;
    b.pos_ms = 499;
    an_plan_target(&a, &b, &loop, 128000, "TARGET", &target, now, &p);
    CHECK(p.state == AN_ST_WAIT && !p.window_open && p.bars_action > 0);
    a.pos_ms = 120000;
    b.pos_ms = 0;
    an_plan_target(&a, &b, &loop, 128000, "TARGET", &target, now + 1, &p);
    CHECK(p.state == AN_ST_OPEN && p.window_open);
    CHECK(same_time(p.out_wall_ms, now + 501, 1000));

    /* A phase exactly between two passes continues to prefer the earlier pass. */
    a.pos_ms = 0;
    an_plan_target(&a, &b, &loop, 8250, "TARGET", &target, now, &p);
    CHECK(p.state == AN_ST_OFF && strstr(p.line2, "EARLY BY 250"));
    CHECK(same_time(p.action_wall_ms, now + 500, 1000));

    /* A paused head before IN includes the approach before the repeated passes. */
    b.playing = 0;
    loop.in_ms = 1000;
    loop.out_ms = 1500;
    an_plan_target(&a, &b, &loop, 128000, "TARGET", &target, now, &p);
    CHECK(p.state == AN_ST_START && p.play_now && p.loops == 241);
    CHECK(same_time(p.action_wall_ms, now, 1000));
    return 0;
}

static int retry_windows(void)
{
    const an_phrase_t phrases[] = {
        { 0, 4000, AN_CAT_BUILD, 0 },
        { 4000, 8000, AN_CAT_BREAK, 1 },
        { 8000, 12000, AN_CAT_BUILD, 1 },
        { 12000, 16000, AN_CAT_CHORUS, 1 },
        { 16000, 20000, AN_CAT_BUILD, 1 },
        { 20000, 24000, AN_CAT_BUILD, 1 },
    };
    an_analysis_t map = { .phrases = phrases, .nphrases = 6 };
    an_target_opts_t opts = { .phrase_cat = -1, .consolidate = 1 };
    an_cand_t first, target, drop = { .ms = 16000 };
    an_deck_t a = deck(1000, 1), b = deck(0, 0);
    an_plan_t p;
    CHECK(an_auto_target(&map, a.pos_ms, &opts, &first) == 0);
    /* Even the second build is too soon. The next two form one section. */
    target = first;
    CHECK(an_plan_phrase(&map, &opts, &a, &b, NULL, &target, &drop, 2000, &p));
    CHECK(p.state == AN_ST_SINGLE && same_time(p.target_ms, 24000, TRACK_RATE));
    CHECK(same_time(p.action_wall_ms, 9000, 1000));
    opts.consolidate = 0;
    target = first;
    CHECK(an_plan_phrase(&map, &opts, &a, &b, NULL, &target, &drop, 2000, &p));
    CHECK(same_time(target.ms, 20000, TRACK_RATE));
    a.pos_ms = 4200;
    CHECK(an_plan_phrase(&map, &opts, &a, &b, NULL, &target, &drop, 5200, &p));
    CHECK(same_time(target.ms, 24000, TRACK_RATE));

    /* Loop exits every 3 s. Only the build ending at 24 s can line up. */
    an_loop_t loop = { .valid = 1, .in_ms = 0, .out_ms = 3000, .len_ms = 3000 };
    b.playing = 1;
    a.pos_ms = 2000;
    target = first;
    CHECK(an_plan_phrase(&map, &opts, &a, &b, &loop, &target, &drop, 2000, &p));
    CHECK(p.state == AN_ST_WAIT && same_time(p.target_ms, 24000, TRACK_RATE));
    CHECK(same_time(p.out_wall_ms, 11000, 1000));
    return 0;
}

int main(void)
{
    int regressions = offset_grid_targets();
    regressions += variable_bar_targets();
    regressions += long_loop_countdowns();
    CHECK(regressions == 0);
    CHECK(fallback_targets() == 0);
    CHECK(unavailable_and_phase_errors() == 0);
    CHECK(retry_windows() == 0);
    an_beat_t beats[40];
    for (unsigned i = 0; i < 40; i++) beats[i] = (an_beat_t){ i * 500, 12000, i % 4 + 1 };
    const an_phrase_t phrases[] = {
        { 0, 4000, AN_CAT_INTRO, 0 },
        { 4000, 8000, AN_CAT_BUILD, 1 },
        { 8000, 12000, AN_CAT_CHORUS, 1 },
        { 12000, 16000, AN_CAT_CHORUS, 1 },
        { 16000, 19500, AN_CAT_OUTRO, 1 },
    };
    const an_cue_t cues[] = { { .time_ms = 10000, .slot = 1 } };
    const an_analysis_t a = {
        .beats = beats,
        .nbeats = 40,
        .phrases = phrases,
        .nphrases = 5,
        .cues = cues,
        .ncues = 1,
    };

    an_target_opts_t o = { AN_RULE_PHRASE, AN_CAT_CHORUS, AN_POINT_END, 1, 1, 1 };
    an_cand_t c;
    an_group_t groups[16];
    CHECK(an_phrase_groups(&a, 1, groups, 16) == 4); /* the two choruses join */
    CHECK(an_phrase_groups(&a, 0, groups, 16) == 5);
    CHECK(an_phrase_groups(&a, 1, groups, 16) == 4 && same_time(groups[2].start_ms, 8000, TRACK_RATE) &&
          same_time(groups[2].end_ms, 16000, TRACK_RATE));
    CHECK(an_auto_target(&a, 9000, &o, &c) == 0);
    CHECK(same_time(c.ms, 16000, TRACK_RATE));
    CHECK(strcmp(c.label, "CHORUS END") == 0);
    o.consolidate = 0;
    CHECK(an_auto_target(&a, 9000, &o, &c) == 0 && same_time(c.ms, 12000, TRACK_RATE));
    o.consolidate = 1;
    o.phrase_point = AN_POINT_START;
    CHECK(an_auto_target(&a, 1000, &o, &c) == 0 && same_time(c.ms, 8000, TRACK_RATE));
    CHECK(strcmp(c.label, "CHORUS START") == 0);
    o.rule = AN_RULE_HOTCUE;
    o.hotcue_any = 1;
    CHECK(an_auto_target(&a, 1000, &o, &c) == 0 && same_time(c.ms, 10000, TRACK_RATE));
    CHECK(strcmp(c.label, "HC1") == 0);
    o.hotcue_any = 0;
    o.hotcue_slot = 1;
    CHECK(an_auto_target(&a, 1000, &o, &c) == 0 && same_time(c.ms, 10000, TRACK_RATE));
    o.hotcue_slot = 2;
    CHECK(an_auto_target(&a, 1000, &o, &c) != 0);
    CHECK(an_find_drop(&a, 0, &c) == 0 && same_time(c.ms, 8000, TRACK_RATE));

    o.rule = AN_RULE_PHRASE;
    o.phrase_cat = -1; /* the default: the section playing now */
    o.phrase_point = AN_POINT_END;
    o.consolidate = 1;
    CHECK(an_auto_target(&a, 9000, &o, &c) == 0 && same_time(c.ms, 16000, TRACK_RATE));
    o.consolidate = 0;
    CHECK(an_auto_target(&a, 9000, &o, &c) == 0 && same_time(c.ms, 12000, TRACK_RATE));
    o.phrase_cat = AN_CAT_INTRO; /* no intro start ahead: fall back to the next phrase start */
    o.phrase_point = AN_POINT_START;
    o.consolidate = 1;
    CHECK(an_auto_target(&a, 1000, &o, &c) == 0 && same_time(c.ms, 4000, TRACK_RATE));
    CHECK(strcmp(c.label, "BUILD START") == 0);
    o.phrase_cat = AN_CAT_CHORUS;
    o.phrase_point = AN_POINT_END;
    an_cand_t cands[14];
    int cn = an_candidates(&a, 1000, TRACK_RATE, &o, cands, 14);
    CHECK(cn >= 4);
    CHECK(cands[0].ms <= cands[cn - 1].ms);
    int saw_cue = 0, saw_chorus_end = 0;
    for (int i = 0; i < cn; i++) {
        if (same_time(cands[i].ms, 10000, TRACK_RATE)) saw_cue = 1;
        if (same_time(cands[i].ms, 16000, TRACK_RATE)) saw_chorus_end = 1;
    }
    CHECK(saw_cue && saw_chorus_end);

    /* A target 16 s; B paused at 0, B drop 8 s: play at 8 s. */
    an_deck_t A = deck(1000, 1), B = deck(0, 0);
    an_loop_t loop;
    memset(&loop, 0, sizeof loop);
    an_plan_t p;
    const an_cand_t destination = { .ms = 8000, .label = "CHORUS" };
    an_plan_target(&A, &B, &loop, 16000, "CHORUS END", &destination, 0, &p);
    CHECK(p.state == AN_ST_SINGLE);
    CHECK(p.action == 1);
    CHECK(same_time(p.action_wall_ms, 7000, 1000));

    /* The single and paused-loop starts share a 150 ms window. Use 1 ms
     * steps at both boundaries so small early or late cues are detected. */
    const struct { int offset; int play_now; int missed; } play_window[] = {
        { -1, 0, 0 }, { 0, 1, 0 }, { 149, 1, 0 }, { 150, 1, 0 }, { 151, 0, 1 },
    };
    for (unsigned i = 0; i < sizeof play_window / sizeof play_window[0]; ++i) {
        const int offset = play_window[i].offset;
        A.pos_ms = 8000 + offset;
        an_plan_target(&A, &B, &loop, 16000, "CHORUS END", &destination, 7000 + offset, &p);
        CHECK(p.state == (play_window[i].missed ? AN_ST_MISSED : AN_ST_SINGLE));
        CHECK(p.play_now == play_window[i].play_now);
        if (offset < 0) CHECK(p.bars_action > 0);
        if (!offset) CHECK(p.accent == 4);
    }
    A = deck(1000, 1);
    an_plan_target(&A, &B, &loop, 16000, "CHORUS END", &destination, UINT64_C(5000000000), &p);
    CHECK(same_time(p.action_wall_ms, UINT64_C(5000007000), 1000));

    /* 4-bar loop out at the drop: the start window is the same 7 s, with one loop. */
    loop.valid = 1;
    loop.in_ms = 0;
    loop.out_ms = 8000;
    loop.len_ms = 8000;
    an_plan_target(&A, &B, &loop, 16000, "CHORUS END", &destination, 0, &p);
    CHECK(p.state == AN_ST_START);
    CHECK(p.loops == 1);

    /* A paused loop must show the cue before rolling to the next start slot. */
    for (unsigned i = 0; i < sizeof play_window / sizeof play_window[0]; ++i) {
        const int offset = play_window[i].offset;
        A.pos_ms = 8000 + offset;
        an_plan_target(&A, &B, &loop, 16000, "CHORUS END", &destination, 7000 + offset, &p);
        CHECK(p.state == (play_window[i].missed ? AN_ST_MISSED : AN_ST_START));
        CHECK(p.play_now == play_window[i].play_now);
        if (offset < 0) CHECK(p.bars_action > 0);
    }
    A = deck(1000, 1);

    /* B looping at 1 s: the aligned pass ends at 15 s, so its window opens at 7 s. */
    B = deck(1000, 1);
    an_plan_target(&A, &B, &loop, 16000, "CHORUS END", &destination, 0, &p);
    CHECK(p.state == AN_ST_WAIT);
    CHECK(p.window_open == 0);
    CHECK(fabs(p.bars_action - 3.5) < 0.6); /* 7 s at 120 BPM = 3.5 bars */

    /* At 7 s the pass that ends at 14 s is the aligned one, and its window is open. */
    A.pos_ms = 1000;
    B = deck(1000, 1);
    an_plan_target(&A, &B, &loop, 8000, "CHORUS END", &destination, 7000, &p);
    CHECK(p.state == AN_ST_OPEN);
    CHECK(p.window_open == 1);

    /* EXIT NOW must not appear in the preceding pass, even 25 ms before loop-out. */
    A = deck(7975, 1);
    B = deck(7975, 1);
    an_plan_target(&A, &B, &loop, 16000, "CHORUS END", &destination, 0, &p);
    CHECK(p.state == AN_ST_WAIT && !p.window_open && p.bars_action > 0);
    A = deck(8000, 1);
    B = deck(0, 1);
    an_plan_target(&A, &B, &loop, 16000, "CHORUS END", &destination, 25, &p);
    CHECK(p.state == AN_ST_OPEN && p.window_open);

    /* A loop after the drop cannot be used. */
    loop.out_ms = 20000;
    an_plan_target(&A, &B, &loop, 16000, "CHORUS END", &destination, 0, &p);
    CHECK(p.state == AN_ST_OFF);

    /* No time left for the single start: a missed target. */
    memset(&loop, 0, sizeof loop);
    A = deck(9000, 1);
    B = deck(0, 0);
    an_plan_target(&A, &B, &loop, 12000, "CHORUS END", &destination, 0, &p);
    CHECK(p.state == AN_ST_MISSED);

    /* The loop was released and the drop is being waited for. */
    memset(&loop, 0, sizeof loop);
    loop.released = 1;
    A = deck(1000, 1);
    B = deck(7600, 1);
    an_plan_target(&A, &B, &loop, 16000, "CHORUS END", &destination, 0, &p);
    CHECK(p.state == AN_ST_RELEASED);

    printf("all anchor host tests passed\n");
    return 0;
}
