/* Score Box — bounded, allocation-free scanner for ESPN's scoreboard JSON.
 *
 * The board only needs a handful of fields out of a ~50 KB document, so this
 * walks the byte range directly instead of building a DOM. Every helper is
 * bounds-checked against [begin, end) and never reads past `end`, which keeps
 * a truncated or hostile payload from escaping the buffer. */
#include "score_model.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---- low level ------------------------------------------------------- */

static const char *jws(const char *p, const char *e)
{
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
    return p;
}

static const char *jstr_end(const char *p, const char *e)
{
    ++p; /* opening quote */
    while (p < e) {
        if (*p == '\\') { p += 2; continue; }
        if (*p == '"') return p + 1;
        ++p;
    }
    return e;
}

/* One past the end of the value that starts at p. */
static const char *jval_end(const char *p, const char *e)
{
    p = jws(p, e);
    if (p >= e) return e;
    if (*p == '"') return jstr_end(p, e);
    if (*p == '{' || *p == '[') {
        const char open = *p;
        const char close = (open == '{') ? '}' : ']';
        int depth = 0;
        bool in_str = false, esc = false;
        while (p < e) {
            const char c = *p++;
            if (in_str) {
                if (esc) esc = false;
                else if (c == '\\') esc = true;
                else if (c == '"') in_str = false;
                continue;
            }
            if (c == '"') in_str = true;
            else if (c == open) ++depth;
            else if (c == close && --depth == 0) return p;
        }
        return e;
    }
    while (p < e && *p != ',' && *p != '}' && *p != ']' && *p != '\n') ++p;
    return p;
}

/* First value for `key` whose key sits exactly at nesting depth `want_depth`.
 * Pass want_depth 0 with `b` just inside an object's opening brace, or 1 for a
 * whole document whose root is an object. */
static const char *jfind(const char *b, const char *e, const char *key, int want_depth)
{
    const size_t klen = strlen(key);
    int depth = 0;
    bool in_str = false, esc = false;
    for (const char *p = b; p < e; ++p) {
        const char c = *p;
        if (in_str) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') {
            if (depth == want_depth && (size_t)(e - p) > klen + 1u &&
                strncmp(p + 1, key, klen) == 0 && p[1 + klen] == '"') {
                const char *q = jws(p + 2 + klen, e);
                if (q < e && *q == ':') return jws(q + 1, e);
            }
            in_str = true;
            continue;
        }
        if (c == '{' || c == '[') ++depth;
        else if (c == '}' || c == ']') --depth;
    }
    return NULL;
}

static bool jget_str(const char *b, const char *e, const char *key, int depth,
                     char *dst, size_t cap)
{
    if (!dst || cap == 0) return false;
    dst[0] = '\0';
    const char *v = jfind(b, e, key, depth);
    if (!v || v >= e) return false;
    if (*v == 'n') return false; /* null */
    if (*v != '"') {
        /* Non-string primitives are still useful as text (numbers/bools). */
        const char *end = jval_end(v, e);
        size_t n = (size_t)(end - v);
        if (n >= cap) n = cap - 1;
        memcpy(dst, v, n);
        dst[n] = '\0';
        return n > 0;
    }
    ++v;
    size_t o = 0;
    while (v < e && *v != '"') {
        char ch = *v++;
        if (ch == '\\' && v < e) {
            const char esc = *v++;
            ch = (esc == 'n') ? '\n' : (esc == 'r') ? '\r' : (esc == 't') ? '\t' : esc;
        }
        if (o + 1u < cap) dst[o++] = ch;
    }
    dst[o] = '\0';
    return v < e && *v == '"';
}

static bool jget_int(const char *b, const char *e, const char *key, int depth, int32_t *out)
{
    if (!out) return false;
    const char *v = jfind(b, e, key, depth);
    if (!v || v >= e) return false;
    if (*v == '"') {
        ++v;
        if (v >= e || !(isdigit((unsigned char)*v) || *v == '-')) return false;
    } else if (!(isdigit((unsigned char)*v) || *v == '-' || *v == 't' || *v == 'f')) {
        return false;
    }
    if (*v == 't') { *out = 1; return true; }
    if (*v == 'f') { *out = 0; return true; }
    char *end = NULL;
    const long value = strtol(v, &end, 10);
    if (end == v) return false;
    *out = (int32_t)value;
    return true;
}

static bool jget_bool(const char *b, const char *e, const char *key, int depth, bool *out)
{
    int32_t v = 0;
    if (!jget_int(b, e, key, depth, &v)) return false;
    *out = v != 0;
    return true;
}

/* First object element of an array that starts at `arr`. */
static bool jarray_first_object(const char *arr, const char *e,
                                const char **ob, const char **oe)
{
    arr = jws(arr, e);
    if (arr >= e || *arr != '[') return false;
    const char *p = jws(arr + 1, e);
    if (p >= e || *p != '{') return false;
    const char *end = jval_end(p, e);
    *ob = p + 1;
    *oe = (end > p) ? end - 1 : e;
    return end > p;
}

/* Iterate object elements; `state` is advanced by the caller. */
static const char *jarray_next_object(const char *p, const char *e,
                                      const char **ob, const char **oe)
{
    p = jws(p, e);
    if (p >= e || *p == ']') return NULL;
    if (*p == ',') p = jws(p + 1, e);
    if (p >= e || *p != '{') return NULL;
    const char *end = jval_end(p, e);
    *ob = p + 1;
    *oe = (end > p) ? end - 1 : e;
    return end;
}

static void copy_trunc(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    for (; src[i] && i + 1u < cap; ++i) dst[i] = src[i];
    dst[i] = '\0';
}

static int16_t parse_minute(const char *text)
{
    const char *p = text;
    while (*p && !isdigit((unsigned char)*p)) ++p;
    if (!*p) return -1;
    int value = 0;
    while (isdigit((unsigned char)*p) && value < 1000) value = value * 10 + (*p++ - '0');
    return (int16_t)value;
}

/* Days from 1970-01-01 for a proleptic Gregorian date (Howard Hinnant). */
static int64_t days_from_civil(int y, int m, int d)
{
    y -= (m <= 2);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

/* "2026-12-20T20:00Z" -> seconds since epoch (0 when unparsable). */
static int64_t iso_to_epoch(const char *s)
{
    int y = 0, mo = 0, d = 0, hh = 0, mm = 0, ss = 0;
    if (!s || sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &hh, &mm, &ss) < 5) {
        return 0;
    }
    return days_from_civil(y, mo, d) * 86400 + hh * 3600 + mm * 60 + ss;
}

/* ---- ESPN event -> sc_match_t ---------------------------------------- */

typedef struct {
    char id[SC_ID_CAP];
    char abbr[SC_ABBR_CAP];
    char name[SC_NAME_CAP];
    int16_t score;
    bool home;
    bool seen;
} competitor_t;

static void read_competitors(const char *comp_b, const char *comp_e,
                             competitor_t out[2])
{
    memset(out, 0, sizeof(competitor_t) * 2);
    const char *arr = jfind(comp_b, comp_e, "competitors", 0);
    if (!arr) return;
    const char *p = jws(arr, comp_e);
    if (p >= comp_e || *p != '[') return;
    ++p;
    const char *ob = NULL, *oe = NULL;
    int slot = 0;
    while (slot < 2) {
        const char *next = jarray_next_object(p, comp_e, &ob, &oe);
        if (!next || !ob) break;
        competitor_t c;
        memset(&c, 0, sizeof(c));
        char side[8] = {0};
        if (jget_str(ob, oe, "homeAway", 0, side, sizeof(side))) {
            c.home = (strcmp(side, "home") == 0);
            int32_t score = 0;
            if (jget_int(ob, oe, "score", 0, &score)) c.score = (int16_t)score;
            const char *team = jfind(ob, oe, "team", 0);
            if (team) {
                const char *tb = team + 1;
                const char *te = jval_end(team, oe);
                if (te > tb) {
                    jget_str(tb, te - 1, "id", 0, c.id, sizeof(c.id));
                    jget_str(tb, te - 1, "abbreviation", 0, c.abbr, sizeof(c.abbr));
                    if (!jget_str(tb, te - 1, "shortDisplayName", 0, c.name, sizeof(c.name))) {
                        jget_str(tb, te - 1, "displayName", 0, c.name, sizeof(c.name));
                    }
                }
            }
            c.seen = c.id[0] != '\0';
            out[slot++] = c;
        }
        p = next;
    }
}

static void read_status(const char *ev_b, const char *ev_e,
                        const char *comp_b, const char *comp_e,
                        sc_match_t *m)
{
    const char *st = NULL, *st_e = NULL;
    if (comp_b) {
        st = jfind(comp_b, comp_e, "status", 0);
        if (st) st_e = jval_end(st, comp_e);
    }
    if (!st) {
        st = jfind(ev_b, ev_e, "status", 0);
        if (st) st_e = jval_end(st, ev_e);
    }
    m->state = SC_STATE_PRE;
    m->minute = -1;
    if (!st || *st != '{') return;
    const char *sb = st + 1;
    const char *se = (st_e > st) ? st_e - 1 : ev_e;

    const char *type = jfind(sb, se, "type", 0);
    const char *tb = NULL, *te = NULL;
    if (type && *type == '{') {
        tb = type + 1;
        const char *tend = jval_end(type, se);
        te = (tend > type) ? tend - 1 : se;
    }

    char state[12] = {0};
    bool completed = false;
    if (tb) {
        if (!jget_str(tb, te, "state", 0, state, sizeof(state))) {
            jget_str(tb, te, "name", 0, state, sizeof(state));
        }
        jget_bool(tb, te, "completed", 0, &completed);
        if (!jget_str(tb, te, "detail", 0, m->detail, sizeof(m->detail))) {
            jget_str(tb, te, "shortDetail", 0, m->detail, sizeof(m->detail));
        }
    }
    if (m->detail[0] == '\0') jget_str(sb, se, "displayClock", 0, m->detail, sizeof(m->detail));
    if (m->detail[0] == '\0') copy_trunc(m->detail, sizeof(m->detail), "直播中");

    if (strcmp(state, "in") == 0) {
        m->state = SC_STATE_LIVE;
    } else if (strcmp(state, "post") == 0 || completed) {
        m->state = SC_STATE_FINAL;
    } else {
        m->state = SC_STATE_PRE;
    }
    m->minute = parse_minute(m->detail);
    if (m->state != SC_STATE_LIVE) m->minute = -1;
    if (m->state == SC_STATE_PRE) {
        /* ESPN's PRE detail is a full English date; the UI renders the local
         * kickoff time from start_epoch instead. */
        m->detail[0] = '\0';
    } else if (m->detail[0] == '\0') {
        copy_trunc(m->detail, sizeof(m->detail),
                   (m->state == SC_STATE_FINAL) ? "完场" : "直播中");
    }
}

/* competitions[].details is the only place a penalty, an own goal or a red
 * card exists at all: the scoreline cannot express any of them. It ships in
 * the same response as the score, so reading it costs no extra request. */
static void read_details(const char *comp_b, const char *comp_e, sc_match_t *m)
{
    m->ev_kind = SC_EV_NONE;
    m->ev_minute = -1;
    m->red_home = 0;
    m->red_away = 0;
    if (!comp_b) return;

    const char *arr = jfind(comp_b, comp_e, "details", 0);
    if (!arr) return;
    const char *p = jws(arr, comp_e);
    if (p >= comp_e || *p != '[') return;
    ++p;

    const char *ob = NULL, *oe = NULL;
    const char *next = NULL;
    while ((next = jarray_next_object(p, comp_e, &ob, &oe)) != NULL && ob) {
        char text[40] = {0};
        char tid[SC_ID_CAP] = {0};
        char clock[16] = {0};
        bool red_flag = false;
        bool pk_flag = false;
        bool own_flag = false;

        const char *t = jfind(ob, oe, "type", 0);
        if (t && *t == '{') {
            const char *tb = t + 1;
            const char *tend = jval_end(t, oe);
            const char *te = (tend > t) ? tend - 1 : oe;
            if (te > tb) jget_str(tb, te, "text", 0, text, sizeof(text));
        }
        const char *tm = jfind(ob, oe, "team", 0);
        if (tm && *tm == '{') {
            const char *tb = tm + 1;
            const char *tend = jval_end(tm, oe);
            const char *te = (tend > tm) ? tend - 1 : oe;
            if (te > tb) jget_str(tb, te, "id", 0, tid, sizeof(tid));
        }
        const char *ck = jfind(ob, oe, "clock", 0);
        if (ck && *ck == '{') {
            const char *cb = ck + 1;
            const char *cend = jval_end(ck, oe);
            const char *ce = (cend > ck) ? cend - 1 : oe;
            if (ce > cb) jget_str(cb, ce, "displayValue", 0, clock, sizeof(clock));
        }
        /* The flags are the authoritative source; type.text is only used when
         * a payload omits them. */
        jget_bool(ob, oe, "redCard", 0, &red_flag);
        jget_bool(ob, oe, "penaltyKick", 0, &pk_flag);
        jget_bool(ob, oe, "ownGoal", 0, &own_flag);

        const bool is_red = red_flag || strstr(text, "Red Card") != NULL ||
                            strstr(text, "red card") != NULL;
        /* ESPN writes a converted penalty as "Penalty - Scored", which carries
         * no "Goal" substring at all -- testing only for Goal silently dropped
         * every penalty that went in. */
        const bool is_goal = strstr(text, "Goal") != NULL ||
                             strstr(text, "goal") != NULL ||
                             strstr(text, "Scored") != NULL ||
                             strstr(text, "scored") != NULL;
        const bool is_miss = strstr(text, "Missed") != NULL ||
                             strstr(text, "missed") != NULL ||
                             strstr(text, "Saved") != NULL ||
                             strstr(text, "saved") != NULL;

        if (is_red) {
            /* Second yellow is a sending-off too, and ESPN labels it as such
             * in the text while leaving redCard false on some payloads. */
            if (strstr(text, "Yellow") != NULL) {
                /* first yellow: nothing to send off */
            } else {
                if (tid[0] && m->home_id[0] && strcmp(tid, m->home_id) == 0) {
                    if (m->red_home < 9) ++m->red_home;
                } else if (tid[0] && m->away_id[0] && strcmp(tid, m->away_id) == 0) {
                    if (m->red_away < 9) ++m->red_away;
                }
                m->ev_kind = SC_EV_RED;
                copy_trunc(m->ev_team_id, sizeof(m->ev_team_id), tid);
                m->ev_minute = parse_minute(clock);
            }
        } else if (is_goal) {
            m->ev_kind = (pk_flag || strstr(text, "Penalty") != NULL) ? SC_EV_PENALTY
                        : (own_flag || strstr(text, "Own") != NULL) ? SC_EV_OWN
                        : SC_EV_GOAL;
            copy_trunc(m->ev_team_id, sizeof(m->ev_team_id), tid);
            m->ev_minute = parse_minute(clock);
        } else if (is_miss) {
            /* The strike happened and the ball did not go in. ESPN keeps
             * penaltyKick true on these too, so this branch must sit after the
             * goal test; it is the only event that changes nothing on the
             * scoreline yet still deserves a cue. */
            m->ev_kind = SC_EV_MISS;
            copy_trunc(m->ev_team_id, sizeof(m->ev_team_id), tid);
            m->ev_minute = parse_minute(clock);
        }
        p = next;
    }
}

/* ---- extra/events.json (S赛临时工单) -> sc_match_t -------------------- */

/* 顶层是扁平数组，字段由专人填写，结构比 ESPN 简单得多。
 * 约定：kickoff/expires 一律 +08:00；过期条目在此直接丢弃，板子上自然下屏。 */
/* ---- 临时工单字段解码 --------------------------------------------------
 * Everything below exists because a contributor-filled record cannot borrow a
 * single thing from ESPN: the sport decides whether a pitch is drawn, the
 * colour decides the accent, and the event word decides whether the panel wakes
 * up. Unknown words fall back to the neutral value instead of failing the whole
 * record -- a wrong sport tag must not cost the user the scoreline. */

static uint8_t extra_sport_of(const char *s)
{
    if (!s || !s[0]) return SC_SPORT_FOOTBALL;
    if (strcmp(s, "basketball") == 0 || strcmp(s, "nba") == 0 || strcmp(s, "cba") == 0)
        return SC_SPORT_BASKETBALL;
    if (strcmp(s, "snooker") == 0 || strcmp(s, "billiards") == 0 || strcmp(s, "tennis") == 0)
        return SC_SPORT_SNOOKER;
    if (strcmp(s, "football") == 0 || strcmp(s, "soccer") == 0) return SC_SPORT_FOOTBALL;
    return SC_SPORT_OTHER;
}

/* "#RRGGBB" -> RGB565. 0 means "no colour given"; the renderer then derives one
 * from the initials so two grey chips never sit facing each other. */
static uint16_t extra_color_of(const char *s)
{
    if (!s || s[0] != '#') return 0;
    uint32_t v = 0;
    int n = 0;
    for (const char *p = s + 1; *p && n < 6; ++p, ++n) {
        const char c = *p;
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return 0;
        v = (v << 4) | (uint32_t)d;
    }
    if (n != 6) return 0;
    const uint32_t r = (v >> 16) & 0xFFu, g = (v >> 8) & 0xFFu, b = v & 0xFFu;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* Event vocabulary of the temporary feed. Anything the client has no cue for
 * maps to SC_EV_NONE, which keeps a snooker "第 4 局" from firing the goal horn. */
static uint8_t extra_ev_of(const char *s)
{
    if (!s || !s[0]) return SC_EV_NONE;
    if (strcmp(s, "goal") == 0) return SC_EV_GOAL;
    if (strcmp(s, "penalty") == 0) return SC_EV_PENALTY;
    if (strcmp(s, "own") == 0 || strcmp(s, "own_goal") == 0) return SC_EV_OWN;
    if (strcmp(s, "red") == 0 || strcmp(s, "red_card") == 0) return SC_EV_RED;
    if (strcmp(s, "miss") == 0 || strcmp(s, "penalty_miss") == 0) return SC_EV_MISS;
    return SC_EV_NONE;
}

int sc_parse_extra(const char *json, size_t len, sc_match_t *out, int cap)
{
    if (!json || len == 0 || !out || cap <= 0) return 0;

    const char *e = json + len;
    const char *p = json;
    while (p < e && *p != '[') ++p;
    if (p >= e) return 0;
    ++p;

    const int64_t now = (int64_t)time(NULL);
    int written = 0;
    const char *ob = NULL, *oe = NULL;

    while (written < cap) {
        const char *next = jarray_next_object(p, e, &ob, &oe);
        if (!next || !ob) break;

        /* 过期即丢：不改文件也能让它消失 */
        char expires[32] = {0};
        if (jget_str(ob, oe, "expires", 0, expires, sizeof(expires)) && expires[0]) {
            int64_t exp = iso_to_epoch(expires);
            if (exp > 0 && now > 0 && exp < now) { p = next; continue; }
        }

        const char *hb = jfind(ob, oe, "home", 0);
        const char *ab = jfind(ob, oe, "away", 0);
        if (!hb || *hb != '{' || !ab || *ab != '{') { p = next; continue; }
        /* jfind(depth 0) 要求起点在对象大括号内侧，故 hb+1 */
        const char *he = jval_end(hb, oe);
        const char *ae = jval_end(ab, oe);
        const char *hbi = hb + 1;
        const char *abi = ab + 1;

        char hn[SC_NAME_CAP] = {0}, an[SC_NAME_CAP] = {0};
        if (!jget_str(hbi, he, "cn", 0, hn, sizeof(hn)) || hn[0] == '\0') { p = next; continue; }
        if (!jget_str(abi, ae, "cn", 0, an, sizeof(an)) || an[0] == '\0') { p = next; continue; }

        sc_match_t m;
        memset(&m, 0, sizeof(m));
        m.minute = -1;
        m.ev_minute = -1;
        m.league_idx = SC_EXTRA_LEAGUE_IDX;

        char id[SC_ID_CAP] = {0};
        if (jget_str(ob, oe, "id", 0, id, sizeof(id))) copy_trunc(m.id, sizeof(m.id), id);

        char comp[SC_TAG_CAP] = {0};
        if (jget_str(ob, oe, "comp", 0, comp, sizeof(comp)) && comp[0])
            copy_trunc(m.league_tag, sizeof(m.league_tag), comp);
        else
            copy_trunc(m.league_tag, sizeof(m.league_tag), "临时");

        copy_trunc(m.home_name, sizeof(m.home_name), hn);
        copy_trunc(m.away_name, sizeof(m.away_name), an);

        char hab[SC_ABBR_CAP] = {0}, aab[SC_ABBR_CAP] = {0};
        if (!jget_str(hbi, he, "abbr", 0, hab, sizeof(hab)) || hab[0] == '\0')
            copy_trunc(hab, sizeof(hab), hn);
        if (!jget_str(abi, ae, "abbr", 0, aab, sizeof(aab)) || aab[0] == '\0')
            copy_trunc(aab, sizeof(aab), an);
        copy_trunc(m.home_abbr, sizeof(m.home_abbr), hab);
        copy_trunc(m.away_abbr, sizeof(m.away_abbr), aab);

        char kick[32] = {0};
        if (jget_str(ob, oe, "kickoff", 0, kick, sizeof(kick)) && kick[0]) {
            m.start_epoch = iso_to_epoch(kick);
            /* events.json 用 +08:00，iso_to_epoch 按 UTC 解，补回 8 小时差 */
            if (strstr(kick, "+08:00") && m.start_epoch > 0) m.start_epoch -= 8 * 3600;
        }

        char st[16] = {0};
        if (jget_str(ob, oe, "state", 0, st, sizeof(st))) {
            if (strcmp(st, "live") == 0) m.state = SC_STATE_LIVE;
            else if (strcmp(st, "final") == 0) m.state = SC_STATE_FINAL;
            else m.state = SC_STATE_PRE;
        } else {
            m.state = SC_STATE_PRE;
        }

        const char *sb = jfind(ob, oe, "score", 0);
        if (sb && *sb == '{') {
            const char *se = jval_end(sb, oe);
            int32_t hs = 0, as = 0;
            if (jget_int(sb + 1, se, "home", 0, &hs)) m.home_score = (int16_t)hs;
            if (jget_int(sb + 1, se, "away", 0, &as)) m.away_score = (int16_t)as;
        }

        char det[SC_DETAIL_CAP] = {0};
        if (jget_str(ob, oe, "detail", 0, det, sizeof(det)) && det[0])
            copy_trunc(m.detail, sizeof(m.detail), det);
        else if (m.state == SC_STATE_LIVE)
            copy_trunc(m.detail, sizeof(m.detail), "LIVE");

        /* 提交方把 "67'" 写在 detail 里，渲染层的时钟/上下午半场读的是 minute，
         * 不从这里带过去，临时场次就会显示成 "--' 完场"。 */
        if (m.state == SC_STATE_LIVE) {
            m.minute = parse_minute(m.detail);
        }

        /* ---- 临时工单接口字段 ------------------------------------------ */
        char hc[SC_ASSET_KEY_CAP] = {0}, ac[SC_ASSET_KEY_CAP] = {0};
        if (jget_str(hbi, he, "crest", 0, hc, sizeof(hc)))
            copy_trunc(m.home_crest, sizeof(m.home_crest), hc);
        if (jget_str(abi, ae, "crest", 0, ac, sizeof(ac)))
            copy_trunc(m.away_crest, sizeof(m.away_crest), ac);

        char fd[SC_ASSET_KEY_CAP] = {0};
        if (jget_str(ob, oe, "feed", 0, fd, sizeof(fd)))
            copy_trunc(m.feed, sizeof(m.feed), fd);

        int32_t rev = 0;
        if (jget_int(ob, oe, "rev", 0, &rev) && rev > 0) m.rev = (uint16_t)rev;

        char sp[16] = {0};
        if (jget_str(ob, oe, "sport", 0, sp, sizeof(sp)))
            m.sport = extra_sport_of(sp);

        char col[16] = {0};
        if (jget_str(hbi, he, "color", 0, col, sizeof(col)))
            m.color_home = extra_color_of(col);
        if (jget_str(abi, ae, "color", 0, col, sizeof(col)))
            m.color_away = extra_color_of(col);

        /* 事件：足球进球/红牌靠它唤醒屏幕，非足球一般不给。 */
        const char *eb = jfind(ob, oe, "event", 0);
        if (eb && *eb == '{') {
            const char *ee = jval_end(eb, oe);
            char et[24] = {0};
            if (jget_str(eb + 1, ee, "type", 0, et, sizeof(et)))
                m.ev_kind = extra_ev_of(et);
            char tm[8] = {0};
            if (jget_str(eb + 1, ee, "team", 0, tm, sizeof(tm))) {
                const bool away_side = (strcmp(tm, "away") == 0);
                copy_trunc(m.ev_team_id, sizeof(m.ev_team_id), away_side ? "away" : "home");
            }
            int32_t em = -1;
            if (jget_int(eb + 1, ee, "minute", 0, &em)) m.ev_minute = (int16_t)em;
        }

        out[written++] = m;
        p = next;
    }
    return written;
}

int sc_parse_league(const char *json, size_t len, uint8_t league_idx,
                    sc_match_t *out, int cap)
{
    if (!json || len == 0 || !out || cap <= 0) return 0;
    const char *b = json;
    const char *e = json + len;

    const char *events = jfind(b, e, "events", 1);
    if (!events || *events != '[') return 0;

    const char *tag = sc_league_tag(league_idx);
    int written = 0;
    const char *p = events + 1;
    const char *ob = NULL, *oe = NULL;

    while (written < cap) {
        const char *next = jarray_next_object(p, e, &ob, &oe);
        if (!next || !ob) break;

        char id[SC_ID_CAP] = {0};
        if (!jget_str(ob, oe, "id", 0, id, sizeof(id)) || id[0] == '\0') {
            p = next;
            continue;
        }
        char date[32] = {0};
        jget_str(ob, oe, "date", 0, date, sizeof(date));

        const char *comp = jfind(ob, oe, "competitions", 0);
        const char *cb = NULL, *ce = NULL;
        if (comp) jarray_first_object(comp, oe, &cb, &ce);

        competitor_t teams[2];
        if (cb) read_competitors(cb, ce, teams);
        if (teams[0].seen == false && teams[1].seen == false) {
            p = next;
            continue;
        }

        /* Both competitors are recorded: keep only the tracked ones. */
        int tracked = 0;
        for (int i = 0; i < 2; ++i) {
            if (teams[i].seen && sc_team_index_by_id(teams[i].id) >= 0) ++tracked;
        }
        if (tracked == 0) {
            p = next;
            continue;
        }

        sc_match_t m;
        memset(&m, 0, sizeof(m));
        copy_trunc(m.id, sizeof(m.id), id);
        m.league_idx = league_idx;
        copy_trunc(m.league_tag, sizeof(m.league_tag), tag);
        for (int i = 0; i < 2; ++i) {
            if (!teams[i].seen) continue;
            /* The eight clubs the owner asked for are always shown by their
             * Chinese name, whatever ESPN calls them; rivals get the Chinese
             * name from the table and only fall back to English if the club is
             * not in it -- an ESPN code like "DEP" is unreadable on the panel. */
            const int idx = sc_team_index_by_id(teams[i].id);
            const char *zh = idx >= 0 ? NULL : sc_team_zh_name(teams[i].id);
            const char *abbr = idx >= 0 ? sc_teams()[idx].abbr : (zh ? zh : teams[i].abbr);
            const char *name = idx >= 0 ? sc_teams()[idx].name : (zh ? zh : teams[i].name);
            if (teams[i].home) {
                copy_trunc(m.home_abbr, sizeof(m.home_abbr), abbr);
                copy_trunc(m.home_name, sizeof(m.home_name), name);
                copy_trunc(m.home_id, sizeof(m.home_id), teams[i].id);
                m.home_score = teams[i].score;
            } else {
                copy_trunc(m.away_abbr, sizeof(m.away_abbr), abbr);
                copy_trunc(m.away_name, sizeof(m.away_name), name);
                copy_trunc(m.away_id, sizeof(m.away_id), teams[i].id);
                m.away_score = teams[i].score;
            }
        }
        read_status(ob, oe, cb, ce, &m);
        /* After the competitors, because counting red cards per side needs
         * home_id/away_id to already be in place. */
        read_details(cb, ce, &m);
        m.start_epoch = iso_to_epoch(date);
        out[written++] = m;
        p = next;
    }
    return written;
}
