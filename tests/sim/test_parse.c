/* Score Box — model/parser/goal/guard unit tests (no UI, no network). */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "score_model.h"

static char *load(const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", SCORE_TEST_FIXTURES, name);
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    fseek(f, 0, SEEK_END);
    const long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)len + 1u);
    assert(buf != NULL);
    const size_t got = fread(buf, 1, (size_t)len, f);
    fclose(f);
    buf[got] = '\0';
    return buf;
}

static void test_teams(void)
{
    assert(sc_team_count() == 8);
    assert(sc_team_index_by_id("86") == 0);
    assert(sc_team_index_by_id("364") == 7);
    assert(sc_team_index_by_id("9999") == -1);
    for (int i = 0; i < SC_TEAM_COUNT; ++i) {
        for (int j = i + 1; j < SC_TEAM_COUNT; ++j) {
            assert(strcmp(sc_teams()[i].espn_id, sc_teams()[j].espn_id) != 0);
        }
    }
}

static void test_parse_live(void)
{
    char *json = load("espn_esp1_live.json");
    sc_match_t out[SC_MAX_MATCHES];
    const int n = sc_parse_league(json, strlen(json), 1, out, SC_MAX_MATCHES);
    assert(n == 1); /* only the match with Real Madrid survives the filter */

    assert(strcmp(out[0].id, "401882763") == 0);
    assert(strcmp(out[0].league_tag, "西甲") == 0);
    /* Chinese abbreviations replaced the ESPN three-letter codes, and teams
     * outside the eight tracked clubs resolve through k_zh rather than k_teams,
     * so abbr and name are the same string here. */
    assert(strcmp(out[0].home_abbr, "拉科") == 0);
    assert(strcmp(out[0].away_abbr, "皇马") == 0);
    assert(strcmp(out[0].home_name, "拉科") == 0);
    assert(strcmp(out[0].away_name, "皇家马德里") == 0);
    assert(strcmp(out[0].away_id, "86") == 0);
    assert(out[0].home_score == 1 && out[0].away_score == 2);
    assert(out[0].state == SC_STATE_LIVE);
    assert(out[0].minute == 63);
    assert(strcmp(out[0].detail, "63'") == 0);
    assert(out[0].start_epoch > 0);
    free(json);
}

static void test_parse_ft(void)
{
    char *json = load("espn_esp1_ft.json");
    sc_match_t out[SC_MAX_MATCHES];
    const int n = sc_parse_league(json, strlen(json), 1, out, SC_MAX_MATCHES);
    assert(n == 1);
    assert(out[0].state == SC_STATE_FINAL);
    assert(strcmp(out[0].detail, "FT") == 0);
    assert(out[0].minute == -1);
    free(json);
}

static void test_parse_unrelated_and_empty(void)
{
    char *live = load("espn_esp1_live.json");
    /* Filtering: the Elche/Alaves match has no tracked club. When only that
     * match is present, nothing is emitted. */
    const char *only_unrelated =
        "{\"events\":[{\"id\":\"1\",\"competitions\":[{\"competitors\":["
        "{\"homeAway\":\"home\",\"score\":\"0\",\"team\":{\"id\":\"96\",\"abbreviation\":\"ALA\",\"shortDisplayName\":\"Alaves\"}},"
        "{\"homeAway\":\"away\",\"score\":\"0\",\"team\":{\"id\":\"3751\",\"abbreviation\":\"ELC\",\"shortDisplayName\":\"Elche\"}}]}]}]}";
    sc_match_t out[SC_MAX_MATCHES];
    assert(sc_parse_league(only_unrelated, strlen(only_unrelated), 1, out, SC_MAX_MATCHES) == 0);

    char *empty = load("espn_empty.json");
    assert(sc_parse_league(empty, strlen(empty), 0, out, SC_MAX_MATCHES) == 0);

    /* A truncated payload must not read past the buffer or crash. */
    const size_t cut = strlen(live) / 2u;
    (void)sc_parse_league(live, cut, 1, out, SC_MAX_MATCHES);
    free(empty);
    free(live);
}

static void test_board_and_goals(void)
{
    char *live = load("espn_esp1_live.json");
    char *goal = load("espn_esp1_goal.json");
    char *ft = load("espn_esp1_ft.json");

    sc_board_t board;
    sc_board_init(&board);
    assert(board.count == 0);

    sc_match_t list[SC_MAX_MATCHES];
    int n = sc_parse_league(live, strlen(live), 1, list, SC_MAX_MATCHES);
    sc_board_t prev = board;
    sc_board_merge_league(&board, 1, list, n, 1000u);
    assert(board.count == 1);
    assert(board.live_mask == (1u << 1));
    assert(sc_board_live_count(&board) == 1);
    assert(sc_league_poll_interval_ms(&board, 1) == SC_POLL_LIVE_MS);
    assert(sc_league_poll_interval_ms(&board, 0) == SC_POLL_IDLE_MS);

    sc_goal_t goals[4];
    assert(sc_detect_goals(&prev, &board, goals, 4) == 0); /* first sighting is not a goal */

    prev = board;
    n = sc_parse_league(goal, strlen(goal), 1, list, SC_MAX_MATCHES);
    sc_board_merge_league(&board, 1, list, n, 40000u);
    assert(board.count == 1);
    assert(sc_detect_goals(&prev, &board, goals, 4) == 1);
    assert(strcmp(goals[0].team_abbr, "皇马") == 0);
    assert(goals[0].home_score == 1 && goals[0].away_score == 3);
    assert(goals[0].minute == 71);

    prev = board;
    n = sc_parse_league(ft, strlen(ft), 1, list, SC_MAX_MATCHES);
    sc_board_merge_league(&board, 1, list, n, 60000u);
    assert(board.m[0].state == SC_STATE_FINAL);
    assert(board.live_mask == 0);
    assert(sc_league_poll_interval_ms(&board, 1) == SC_POLL_IDLE_MS);
    assert(sc_detect_goals(&prev, &board, goals, 4) == 0); /* no alert on the final whistle */

    /* An empty league payload clears that league's stale rows. */
    sc_board_merge_league(&board, 1, NULL, 0, 70000u);
    assert(board.count == 0);

    free(live);
    free(goal);
    free(ft);
}

static void test_guard(void)
{
    sc_guard_t g;
    sc_guard_init(&g, 0u);
    assert(sc_guard_update(&g, 0u) == SC_GUARD_NORMAL);
    assert(g.dx == 0 && g.dy == 0);

    /* While someone is watching, the card holds still. */
    (void)sc_guard_update(&g, 1000u);
    assert(g.dx == 0 && g.dy == 0);

    assert(sc_guard_update(&g, SC_GUARD_DIM_AFTER_MS + 1u) == SC_GUARD_DIM);
    assert(sc_guard_dim_alpha(SC_GUARD_DIM) > 0);
    /* DIM keeps the full-bleed board, so it may not move: a drifted board is a
     * cut board, and a wrapped stamp puts half of "利物浦" back on the left edge
     * next to half of another name. The board holds still; only the night face
     * (SAVER) travels. */
    for (uint32_t t = SC_GUARD_DIM_AFTER_MS + 1u; t < SC_GUARD_SAVER_AFTER_MS; t += 250u) {
        assert(sc_guard_update(&g, t) == SC_GUARD_DIM);
        assert(g.dx == 0 && g.dy == 0);
    }
    assert(sc_guard_update(&g, SC_GUARD_SAVER_AFTER_MS + 1u) == SC_GUARD_SAVER);
    /* Auto guard never enters the near-black one-dot DEEP face, even idle for
     * far longer than the legacy 10 min threshold. */
    assert(sc_guard_update(&g, SC_GUARD_DEEP_AFTER_MS + 1u) == SC_GUARD_SAVER);
    assert(sc_guard_update(&g, 3600000u) == SC_GUARD_SAVER);

    /* Drift stays inside the SAVER night-face orbit amplitude (72 px). */
    for (uint32_t t = 0; t < 300000u; t += 500u) {
        (void)sc_guard_update(&g, t);
        assert(g.dx >= -72 && g.dx <= 72);
        assert(g.dy >= -72 && g.dy <= 72);
    }

    sc_guard_touch(&g, 300001u);
    assert(g.mode == SC_GUARD_NORMAL);
    assert(g.dx == 0 && g.dy == 0);

    /* The saver has to actually walk. A dimmer picture that never moves is not
     * a screen saver: on an AMOLED it burns in exactly as fast as a bright one.
     * Same mode, later clock, different offset. */
    {
        sc_guard_t s;
        sc_guard_init(&s, 0);
        bool have = false, moved = false;
        int16_t fx = 0, fy = 0;
        for (uint32_t t = SC_GUARD_SAVER_AFTER_MS + 1000u; t < SC_GUARD_DEEP_AFTER_MS;
             t += 2000u) {
            if (sc_guard_update(&s, t) != SC_GUARD_SAVER) continue;
            if (!have) { fx = s.dx; fy = s.dy; have = true; }
            else if (s.dx != fx || s.dy != fy) { moved = true; }
        }
        assert(have);
        assert(moved);
    }

    /* Continuous orbit: at the 200 ms app frame tick the offset never jumps by
     * more than 1 px per axis (old table-index stepping jumped up to 14 px). */
    {
        sc_guard_t s;
        sc_guard_init(&s, 0u);
        const uint32_t t0 = SC_GUARD_SAVER_AFTER_MS + 1000u;
        assert(sc_guard_update(&s, t0) == SC_GUARD_SAVER);
        int16_t px = s.dx, py = s.dy;
        int32_t minx = s.dx, maxx = s.dx;
        for (uint32_t t = t0 + 200u; t < t0 + 600000u; t += 200u) {
            assert(sc_guard_update(&s, t) == SC_GUARD_SAVER);
            const int32_t jx = (int32_t)s.dx - (int32_t)px;
            const int32_t jy = (int32_t)s.dy - (int32_t)py;
            assert(jx >= -1 && jx <= 1);
            assert(jy >= -1 && jy <= 1);
            assert(s.dx >= -72 && s.dx <= 72);
            assert(s.dy >= -72 && s.dy <= 72);
            if (s.dx < minx) minx = s.dx;
            if (s.dx > maxx) maxx = s.dx;
            px = s.dx;
            py = s.dy;
        }
        assert(maxx - minx > 40); /* wide travel, not a tiny wobble */
    }
}

/* S赛临时工单：扁平数组、过期即丢、标记位不占联赛槽。 */
static void test_parse_extra(void)
{
    char *json = load("extra_events.json");
    sc_match_t out[SC_MAX_MATCHES];
    const int n = sc_parse_extra(json, strlen(json), out, SC_MAX_MATCHES);
    assert(n == 1); /* 第二条 expires 在 2020，必须被丢 */

    assert(strcmp(out[0].home_name, "桑托斯") == 0);
    assert(strcmp(out[0].away_name, "克鲁塞罗") == 0);
    assert(strcmp(out[0].home_abbr, "SAN") == 0);
    assert(strcmp(out[0].away_abbr, "CRU") == 0);
    assert(out[0].league_idx == SC_EXTRA_LEAGUE_IDX);
    /* SC_TAG_CAP=10 字节，中文三字节一字，"内马尔告别赛" 只留下 "内马尔" */
    assert(strcmp(out[0].league_tag, "内马尔") == 0);
    assert(out[0].home_score == 1 && out[0].away_score == 0);
    assert(out[0].state == SC_STATE_LIVE);
    assert(strcmp(out[0].detail, "67'") == 0);
    assert(out[0].start_epoch > 0);
    /* 临时工单接口：图、实时源、项目类型、主色、rev 必须原样进模型，
     * 少一个渲染层就画不出真队徽，也开不了实时比分。 */
    assert(strcmp(out[0].home_crest, "nmar-farewell-home") == 0);
    assert(strcmp(out[0].away_crest, "nmar-farewell-away") == 0);
    assert(out[0].feed[0] == '\0');
    assert(out[0].rev == 1);
    assert(out[0].sport == SC_SPORT_FOOTBALL);
    assert(out[0].color_home != 0 && out[0].color_away != 0);
    free(json);
}

/* 临时层并入 board：排最前，且不碰联赛位掩码。 */
static void test_board_extra(void)
{
    sc_board_t b;
    sc_board_init(&b);

    char *json = load("extra_events.json");
    sc_match_t list[SC_MAX_MATCHES];
    const int n = sc_parse_extra(json, strlen(json), list, SC_MAX_MATCHES);
    assert(n == 1);

    /* 先塞一场联赛，确认 extra 不把它挤掉、也不会被它挤掉 */
    sc_match_t lge;
    memset(&lge, 0, sizeof(lge));
    lge.minute = -1;
    lge.ev_minute = -1;
    lge.league_idx = 1;
    lge.state = SC_STATE_LIVE;
    snprintf(lge.home_name, sizeof(lge.home_name), "%s", "皇家马德里");
    sc_board_merge_league(&b, 1, &lge, 1, 1000u);
    assert(b.count == 1);

    sc_board_merge_extra(&b, list, n, 2000u);
    assert(b.count == 2);
    assert(b.m[0].league_idx == SC_EXTRA_LEAGUE_IDX); /* 临时层在最前 */
    assert(b.m[1].league_idx == 1);                   /* 联赛场次保留 */

    /* 清空临时层（线上把文件改成 []），联赛场次必须还在 */
    sc_board_merge_extra(&b, NULL, 0, 3000u);
    assert(b.count == 1);
    assert(b.m[0].league_idx == 1);
    free(json);
}

int main(void)
{
    test_teams();
    test_parse_live();
    test_parse_ft();
    test_parse_unrelated_and_empty();
    test_parse_extra();
    test_board_extra();
    test_board_and_goals();
    test_guard();
    printf("score_logic: ok\n");
    return 0;
}
