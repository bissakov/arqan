/* Unit tests for the modules that carry no terminal or network dependency.
 *
 * The end-to-end suite drives the built binary, so it cannot exhaust an arena
 * or force a short allocation on purpose. Those paths are the ones AGENTS.md
 * calls normal, and they are what this binary exists to cover. Keep cases here
 * to modules that compile standalone; anything needing a terminal belongs in
 * tests/cases instead.
 *
 * Built by `make test-unit` into bin/arqan-unit. No release target reads it.
 */

#define _XOPEN_SOURCE   700
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE 1

#include "agent.h"

void telemetry_log(i32 level, Str msg) {
    (void)level;
    (void)msg;
}

void tel_int(TelEvent *e, const char *key, i64 v) {
    (void)e;
    (void)key;
    (void)v;
}

void tel_open(TelEvent *e, const char *ev) {
    (void)e;
    (void)ev;
}

void tel_bool(TelEvent *e, const char *key, b8 v) {
    (void)e;
    (void)key;
    (void)v;
}

void tel_str(TelEvent *e, const char *key, Str v) {
    (void)e;
    (void)key;
    (void)v;
}

void tel_shape(TelEvent *e, const char *key, Str text) {
    (void)e;
    (void)key;
    (void)text;
}

void tel_send(TelEvent *e) {
    (void)e;
}

void tools_write_schemas(Buf *b, const ToolRegistry *r, ApiKind api,
                         ToolAudience audience) {
    (void)b;
    (void)r;
    (void)api;
    (void)audience;
}

i32 http_post(const HttpReq *r) {
    (void)r;
    return -1;
}

i32 http_get(const char *base_url, const char *path, const char *api_key,
             ApiKind api, Buf *out, char *fail_out, size_t fail_cap) {
    (void)base_url;
    (void)path;
    (void)api_key;
    (void)api;
    (void)out;
    (void)fail_out;
    (void)fail_cap;
    return -1;
}

size_t tools_schema_bytes(const ToolRegistry *r, ToolAudience audience) {
    (void)r;
    (void)audience;
    return 0;
}

void tui_set_context(size_t tokens, b8 known, b8 exact, size_t window) {
    (void)tokens;
    (void)known;
    (void)exact;
    (void)window;
}

#include "core.c"
#include "width.c"
#include "json.c"
#include "tasklog.c"
#include "spill.c"
#include "media.c"
#include "paths.c"
#include "settings.c"
#include "theme.c"
#include "progress.c"
#include "provider.c"
#include "context.c"
#include "versions.c"
#include "thumb.c"
#include "passage.c"
#include "pdf.c"

#include <fcntl.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int g_fail;
static int g_ran;
static const char *g_case;

#define CHECK(cond)                                           \
    do {                                                      \
        if (!(cond)) {                                        \
            printf("  %s:%d: %s\n", g_case, __LINE__, #cond); \
            g_fail++;                                         \
        }                                                     \
    } while (0)

#define RUN(fn)       \
    do {              \
        g_case = #fn; \
        g_ran++;      \
        fn();         \
    } while (0)

#define WITH_ARENA(name, bytes)              \
    static alignas(64) u8 name##_mem[bytes]; \
    Arena name;                              \
    arena_init(&name, name##_mem, sizeof name##_mem)

/* ---- arenas ------------------------------------------------------------ */

static void arena_reports_exhaustion(void) {
    WITH_ARENA(a, 128);
    CHECK(arena_alloc(&a, 64, 1) != NULL);
    size_t used = arena_used(&a);
    CHECK(arena_alloc(&a, 1024, 1) == NULL);
    CHECK(arena_used(&a) == used);
    CHECK(arena_alloc(&a, 8, 1) != NULL);
}

static void arena_honours_alignment(void) {
    WITH_ARENA(a, 512);
    CHECK(arena_alloc(&a, 1, 1) != NULL);
    void *p = arena_alloc(&a, 8, 64);
    CHECK(p != NULL);
    CHECK(((uintptr_t)p % 64) == 0);
    CHECK(arena_alloc(&a, 8, 0) == NULL);
    CHECK(arena_alloc(&a, 8, 3) == NULL);
}

static void arena_array_refuses_overflow(void) {
    WITH_ARENA(a, 4096);
    size_t huge = SIZE_MAX / 2 + 2;
    CHECK(arena_alloc_array(&a, huge, 4, 1) == NULL);
    CHECK(arena_alloc_array(&a, 4, huge, 1) == NULL);
    CHECK(arena_used(&a) == 0);
    CHECK(arena_alloc_array(&a, 4, 8, 1) != NULL);
}

static void arena_reset_reclaims(void) {
    WITH_ARENA(a, 256);
    CHECK(arena_alloc(&a, 200, 1) != NULL);
    CHECK(arena_used(&a) >= 200);
    arena_reset(&a);
    CHECK(arena_used(&a) == 0);
    CHECK(arena_alloc(&a, 200, 1) != NULL);
}

static void arena_mark_restores(void) {
    WITH_ARENA(a, 512);
    CHECK(arena_alloc(&a, 32, 1) != NULL);
    size_t mark = a.off;
    CHECK(arena_alloc(&a, 128, 1) != NULL);
    a.off = mark;
    CHECK(arena_used(&a) == mark);
}

/* ---- buffers ----------------------------------------------------------- */

static void buf_latches_on_exhaustion(void) {
    WITH_ARENA(a, 512);
    Buf b;
    buf_init(&b, &a, 16);
    buf_puts(&b, STR("short"));
    CHECK(buf_ok(&b));
    for (int i = 0; i < 1000; i++) buf_puts(&b, STR("padding padding padding"));
    CHECK(!buf_ok(&b));
    buf_puts(&b, STR("more"));
    CHECK(!buf_ok(&b));
    buf_putc(&b, 'x');
    CHECK(!buf_ok(&b));
}

static void buf_reserve_reports_failure(void) {
    WITH_ARENA(a, 128);
    Buf b;
    buf_init(&b, &a, 8);
    CHECK(!buf_reserve(&b, SIZE_MAX / 2));
    CHECK(!buf_ok(&b));
}

static void buf_grows_in_place_at_the_arena_tail(void) {
    WITH_ARENA(a, 4096);
    Buf b;
    buf_init(&b, &a, 16);
    char *start = b.p;
    for (int i = 0; i < 100; i++) buf_puts(&b, STR("0123456789"));
    CHECK(buf_ok(&b));
    CHECK(b.p == start);
    CHECK(b.n == 1000);
    CHECK(a.off == b.cap);
    CHECK(!memcmp(b.p + 990, "0123456789", 10));
}

static void buf_copies_when_another_allocation_follows(void) {
    WITH_ARENA(a, 4096);
    Buf b;
    buf_init(&b, &a, 16);
    buf_puts(&b, STR("0123456789"));
    char *start = b.p;
    CHECK(arena_alloc(&a, 8, 1) != NULL);
    buf_puts(&b, STR("0123456789"));
    CHECK(buf_ok(&b));
    CHECK(b.p != start);
    CHECK(!memcmp(b.p, "01234567890123456789", 20));
    CHECK(!memcmp(start, "0123456789", 10));
}

static void buf_takes_the_rest_of_the_arena_in_place(void) {
    WITH_ARENA(a, 1024);
    Buf b;
    buf_init(&b, &a, 600);
    char *start = b.p;
    char chunk[700];
    memset(chunk, 'x', sizeof chunk);
    buf_put(&b, chunk, sizeof chunk);
    CHECK(buf_ok(&b));
    CHECK(b.p == start);
    CHECK(b.cap == 1024);
    CHECK(a.off == 1024);
    buf_put(&b, chunk, 400);
    CHECK(!buf_ok(&b));
    CHECK(b.n == 700);
}

static void buf_json_str_escapes(void) {
    WITH_ARENA(a, 4096);
    Buf b;
    buf_init(&b, &a, 64);
    buf_json_str(&b, STR("a\"b\\c\nd\te"));
    CHECK(buf_ok(&b));
    CHECK(str_eq((Str){b.p, b.n}, STR("\"a\\\"b\\\\c\\nd\\te\"")));
}

static void buf_json_str_escapes_control(void) {
    WITH_ARENA(a, 4096);
    Buf b;
    buf_init(&b, &a, 64);
    buf_json_str(&b, (Str){"\x01", 1});
    CHECK(buf_ok(&b));
    CHECK(str_eq((Str){b.p, b.n}, STR("\"\\u0001\"")));
}

static void base64_round_trips(void) {
    WITH_ARENA(a, 8192);
    u8 raw[256];
    for (size_t i = 0; i < sizeof raw; i++) raw[i] = (u8)i;
    for (size_t n = 0; n <= sizeof raw; n += n < 8 ? 1 : 37) {
        size_t mark = a.off;
        Buf b;
        buf_init(&b, &a, 16);
        buf_base64(&b, raw, n);
        Str text = buf_finish(&b);
        Str back = {0};
        CHECK(base64_decode(&a, text, sizeof raw, &back) == B64_OK);
        CHECK(back.n == n);
        CHECK(n == 0 || memcmp(back.p, raw, n) == 0);
        a.off = mark;
    }
}

static void base64_accepts_missing_padding(void) {
    WITH_ARENA(a, 1024);
    Str out = {0};
    CHECK(base64_decode(&a, STR("aGk"), 16, &out) == B64_OK);
    CHECK(str_eq(out, STR("hi")));
    CHECK(base64_decode(&a, STR("aA"), 16, &out) == B64_OK);
    CHECK(str_eq(out, STR("h")));
}

static void base64_rejects_malformed(void) {
    WITH_ARENA(a, 1024);
    static const char *const bad[] = {
        "a",    "aGk=a",  "aG=k", "aGk==", "a===", "aGk!",
        "aG k", "aGk=\n", "=",    "====",  "aGl-", "aGl_",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        Str out = {0};
        CHECK(base64_decode(&a, str_c(bad[i]), 64, &out) == B64_MALFORMED);
    }
}

static void base64_refuses_before_allocating(void) {
    WITH_ARENA(a, 64);
    Str out = {0};
    size_t used = arena_used(&a);
    CHECK(base64_decode(&a, STR("aGVsbG8gd29ybGQ="), 10, &out)
          == B64_TOO_LARGE);
    CHECK(arena_used(&a) == used);
    CHECK(base64_decode(&a, STR("aGVsbG8gd29ybGQ="), 11, &out) == B64_OK);
    CHECK(str_eq(out, STR("hello world")));

    WITH_ARENA(tiny, 8);
    CHECK(base64_decode(&tiny, STR("aGVsbG8gd29ybGQ="), 64, &out)
          == B64_NO_MEMORY);
}

/* ---- json -------------------------------------------------------------- */

static void json_rejects_malformed(void) {
    WITH_ARENA(a, 8192);
    static const char *const bad[] = {
        "",
        "{",
        "}",
        "[",
        "[,]",
        "{\"a\"}",
        "{\"a\":}",
        "{a:1}",
        "\"unterminated",
        "tru",
        "--1",
        "1e",
        "1-2-3",
        "1.2.3",
        "1e+",
        "{\"v\":--1}",
        "[1.2.3]",
        "[1",
        "{\"a\":1",
        "{\"a\":[1}",
        "[{\"a\":1 x]",
        "{\"a\":{\"b\":1}",
        "[[1] 2]",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        arena_reset(&a);
        Str s = (Str){bad[i], strlen(bad[i])};
        if (json_parse(&a, s) != NULL) {
            printf("  %s:%d: parsed malformed input: %s\n", g_case, __LINE__,
                   bad[i]);
            g_fail++;
        }
    }
}

static void json_accepts_wellformed(void) {
    WITH_ARENA(a, 8192);
    static const char *const good[] = {
        "{}",
        "[]",
        "null",
        "true",
        "false",
        "0",
        "-1.5e3",
        "\"\"",
        "{\"a\":[1,2,{\"b\":null}]}",
        " \t\r\n{} \t\r\n",
        "1e5",
        "-0",
        "0.0",
        "1E+5",
        "1e-5",
        "123456789012345678901234567890",
    };
    for (size_t i = 0; i < sizeof good / sizeof *good; i++) {
        arena_reset(&a);
        Str s = (Str){good[i], strlen(good[i])};
        if (json_parse(&a, s) == NULL) {
            printf("  %s:%d: rejected valid input: %s\n", g_case, __LINE__,
                   good[i]);
            g_fail++;
        }
    }
}

static void json_tolerates_trailing_commas(void) {
    WITH_ARENA(a, 8192);
    CHECK(json_parse(&a, STR("[1,]")) != NULL);
    CHECK(json_parse(&a, STR("{\"a\":1,}")) != NULL);
}

static void json_strict_refuses_trailing_commas(void) {
    WITH_ARENA(a, 8192);
    CHECK(json_parse_strict(&a, STR("[1,]")) == NULL);
    CHECK(json_parse_strict(&a, STR("{\"a\":1,}")) == NULL);
    CHECK(json_parse_strict(&a, STR("{\"a\":[1,2,],\"b\":1}")) == NULL);
    CHECK(json_parse_strict(&a, STR("{\"a\":[1,2],\"b\":{}}")) != NULL);
}

static void json_survives_a_short_arena(void) {
    static u8 mem[4096];
    Str doc = STR("{\"a\":[1,2,3],\"b\":{\"c\":\"dddddddddddddddddddd\"}}");
    for (size_t cap = 8; cap <= sizeof mem; cap += 8) {
        Arena a;
        arena_init(&a, mem, cap);
        JVal *v = json_parse(&a, doc);
        if (!v) continue;
        CHECK(v->type == J_OBJ);
        CHECK(str_eq(json_str(json_get(v, STR("b")), STR("c")),
                     STR("dddddddddddddddddddd")));
    }
}

static void json_reads_missing_members_as_absent(void) {
    WITH_ARENA(a, 4096);
    JVal *v = json_parse(&a, STR("{\"s\":\"x\",\"n\":1,\"b\":true}"));
    CHECK(v != NULL);
    CHECK(json_str(v, STR("nope")).n == 0);
    CHECK(json_str(v, STR("n")).n == 0);
    CHECK(json_get(v, STR("nope")) == NULL);
    CHECK(json_bool(v, STR("b")));
    CHECK(!json_bool(v, STR("nope")));
    CHECK(json_str(NULL, STR("s")).n == 0);
    CHECK(json_get(NULL, STR("s")) == NULL);
}

static void json_decodes_escapes(void) {
    WITH_ARENA(a, 4096);
    JVal *v = json_parse(&a, STR("{\"k\":\"a\\\"b\\\\c\\nd\\u00e9\"}"));
    CHECK(v != NULL);
    CHECK(str_eq(json_str(v, STR("k")), STR("a\"b\\c\nd\xc3\xa9")));
}

static void json_decodes_surrogate_pairs(void) {
    WITH_ARENA(a, 4096);
    JVal *v = json_parse(&a, STR("{\"k\":\"\\ud83d\\ude00\"}"));
    CHECK(v != NULL);
    CHECK(str_eq(json_str(v, STR("k")), STR("\xf0\x9f\x98\x80")));
}

static void json_bounds_nesting(void) {
    WITH_ARENA(a, 1 << 20);
    Buf b;
    buf_init(&b, &a, 4096);
    for (int i = 0; i < 4096; i++) buf_putc(&b, '[');
    for (int i = 0; i < 4096; i++) buf_putc(&b, ']');
    CHECK(buf_ok(&b));
    CHECK(json_parse(&a, (Str){b.p, b.n}) == NULL);
}

static void json_round_trips(void) {
    WITH_ARENA(a, 1 << 16);
    JVal *v =
        json_parse(&a, STR("{\"a\":[1,true,null,\"x\"],\"b\":{\"c\":-2.5}}"));
    CHECK(v != NULL);
    Buf b;
    buf_init(&b, &a, 256);
    json_write(&b, v);
    CHECK(buf_ok(&b));
    JVal *again = json_parse(&a, (Str){b.p, b.n});
    CHECK(again != NULL);
    const JVal *arr = json_get(again, STR("a"));
    CHECK(arr && arr->type == J_ARR);
    CHECK(json_at(arr, 3) != NULL);
    CHECK(json_at(arr, 99) == NULL);
    CHECK(json_at(NULL, 0) == NULL);
}

static void json_error_names_a_position(void) {
    WITH_ARENA(a, 4096);
    char err[128] = {0};
    CHECK(json_parse_error(&a, STR("{\"a\": }"), err, sizeof err) == NULL);
    CHECK(err[0] != '\0');
    char ok[128] = "untouched";
    CHECK(json_parse_error(&a, STR("{}"), ok, sizeof ok) != NULL);
    CHECK(strcmp(ok, "untouched") == 0);
}

/* ---- strings ----------------------------------------------------------- */

static void str_handles_empty(void) {
    Str e = (Str){0};
    CHECK(str_eq(e, e));
    CHECK(!str_eq(e, STR("x")));
    CHECK(str_trim(e).n == 0);
    CHECK(str_trim(STR("   \t\r\n  ")).n == 0);
    CHECK(str_eq(str_trim(STR("  ab  ")), STR("ab")));
    CHECK(str_drop(STR("abc"), 99).n == 0);
    CHECK(str_eq(str_drop(STR("abc"), 1), STR("bc")));
}

static void str_compares_ascii_without_case(void) {
    CHECK(str_eq_ci(STR("Content-Type"), STR("content-type")));
    CHECK(str_eq_ci(STR("MCP"), STR("mcp")));
    CHECK(!str_eq_ci(STR("mcp"), STR("mcpx")));
    CHECK(!str_eq_ci(STR("mcp"), STR("map")));
}

/* ---- display width ----------------------------------------------------- */

static void width_classifies_glyphs(void) {
    CHECK(agent_width('a') == 1);
    CHECK(agent_width(0x4E00) == 2);
    CHECK(agent_width(0x1F600) == 2);
    CHECK(agent_width(0x0301) == 0);
}

/* ---- the task worker log ----------------------------------------------- */

typedef struct {
    i32 w, r;
    char path[64];
} LogPair;

static b8 log_pair(LogPair *p) {
    snprintf(p->path, sizeof p->path, "/tmp/arqan-unit-log-%d", (i32)getpid());
    p->w = open(p->path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    p->r = open(p->path, O_RDONLY);
    unlink(p->path);
    return p->w >= 0 && p->r >= 0;
}

static void log_pair_close(LogPair *p) {
    if (p->w >= 0) close(p->w);
    if (p->r >= 0) close(p->r);
}

static struct {
    size_t n;
    TaskEventKind kind[16];
    char text[16][64];
    u32 slot[16];
} g_seen;

static void seen(const TaskEvent *e, void *ud) {
    (void)ud;
    if (g_seen.n >= 16) return;
    g_seen.kind[g_seen.n] = e->kind;
    g_seen.slot[g_seen.n] = e->slot;
    Str t = str_clip_utf8(e->text, sizeof g_seen.text[0] - 1);
    if (t.n) memcpy(g_seen.text[g_seen.n], t.p, t.n);
    g_seen.text[g_seen.n][t.n] = '\0';
    g_seen.n++;
}

static void raw_line(i32 fd, const char *s) {
    ssize_t rc = write(fd, s, strlen(s));
    (void)rc;
}

static void tasklog_round_trips(void) {
    WITH_ARENA(a, 1 << 20);
    LogPair p;
    if (!log_pair(&p)) {
        CHECK(false);
        return;
    }
    TaskLog l;
    tasklog_init(&l, p.w);
    TaskEvent call = {.kind = TASK_EV_CALL,
                      .slot = 3,
                      .name = STR("grep"),
                      .args = STR("{\"pattern\":\"a\\\"b\"}")};
    tasklog_write(&l, &call, &a);
    TaskEvent end = {.kind = TASK_EV_END,
                     .outcome = STR("reported"),
                     .rounds = 2,
                     .text = STR("line one\nline two")};
    tasklog_write(&l, &end, &a);

    TaskReader r;
    tasklog_reader_init(&r, p.r);
    memset(&g_seen, 0, sizeof g_seen);
    CHECK(tasklog_read(&r, &a, seen, NULL) == 2);
    CHECK(g_seen.n == 2);
    CHECK(g_seen.kind[0] == TASK_EV_CALL);
    CHECK(g_seen.slot[0] == 3);
    CHECK(g_seen.kind[1] == TASK_EV_END);
    CHECK(strcmp(g_seen.text[1], "line one\nline two") == 0);
    log_pair_close(&p);
}

static void tasklog_keeps_a_partial_tail(void) {
    WITH_ARENA(a, 1 << 20);
    LogPair p;
    if (!log_pair(&p)) {
        CHECK(false);
        return;
    }
    TaskReader r;
    tasklog_reader_init(&r, p.r);
    memset(&g_seen, 0, sizeof g_seen);

    raw_line(p.w, "{\"e\":\"msg\",\"text\":\"half");
    CHECK(tasklog_read(&r, &a, seen, NULL) == 0);
    CHECK(g_seen.n == 0);

    raw_line(p.w, " and half\"}\n");
    CHECK(tasklog_read(&r, &a, seen, NULL) == 1);
    CHECK(g_seen.n == 1);
    CHECK(strcmp(g_seen.text[0], "half and half") == 0);
    log_pair_close(&p);
}

static void tasklog_skips_what_it_cannot_read(void) {
    WITH_ARENA(a, 1 << 20);
    LogPair p;
    if (!log_pair(&p)) {
        CHECK(false);
        return;
    }
    raw_line(p.w, "not json at all\n");
    raw_line(p.w, "{\"e\":\"nonsense\"}\n");
    raw_line(p.w, "{\"e\":\"msg\",\"text\":\"kept\"}\n");

    TaskReader r;
    tasklog_reader_init(&r, p.r);
    memset(&g_seen, 0, sizeof g_seen);
    CHECK(tasklog_read(&r, &a, seen, NULL) == 1);
    CHECK(g_seen.n == 1);
    CHECK(strcmp(g_seen.text[0], "kept") == 0);
    log_pair_close(&p);
}

static void tasklog_resynchronizes_after_a_huge_line(void) {
    WITH_ARENA(a, 1 << 20);
    LogPair p;
    if (!log_pair(&p)) {
        CHECK(false);
        return;
    }
    size_t huge = AGENT_TASK_LINE_MAX + 4096;
    char *fat = malloc(huge + 2);
    CHECK(fat != NULL);
    if (!fat) return;
    memset(fat, 'x', huge);
    fat[huge] = '\n';
    fat[huge + 1] = '\0';
    raw_line(p.w, fat);
    free(fat);
    raw_line(p.w, "{\"e\":\"msg\",\"text\":\"after\"}\n");

    TaskReader r;
    tasklog_reader_init(&r, p.r);
    memset(&g_seen, 0, sizeof g_seen);
    CHECK(tasklog_read(&r, &a, seen, NULL) == 1);
    CHECK(g_seen.n == 1);
    CHECK(strcmp(g_seen.text[0], "after") == 0);
    log_pair_close(&p);
}

static void tasklog_writes_the_end_past_the_cap(void) {
    WITH_ARENA(a, 1 << 20);
    LogPair p;
    if (!log_pair(&p)) {
        CHECK(false);
        return;
    }
    TaskLog l;
    tasklog_init(&l, p.w);
    l.written = AGENT_TASK_LOG_BYTES;
    l.full = true;

    TaskEvent msg = {.kind = TASK_EV_MSG, .text = STR("dropped")};
    tasklog_write(&l, &msg, &a);
    TaskEvent end = {
        .kind = TASK_EV_END, .outcome = STR("reported"), .text = STR("kept")};
    tasklog_write(&l, &end, &a);

    TaskReader r;
    tasklog_reader_init(&r, p.r);
    memset(&g_seen, 0, sizeof g_seen);
    CHECK(tasklog_read(&r, &a, seen, NULL) == 1);
    CHECK(g_seen.n == 1);
    CHECK(g_seen.kind[0] == TASK_EV_END);
    CHECK(strcmp(g_seen.text[0], "kept") == 0);
    log_pair_close(&p);
}

static void media_refuses_a_short_label_allocation(void) {
    WITH_ARENA(storage, 4096);
    WITH_ARENA(payload, 17);
    MediaSet m;
    CHECK(media_init(&m, &storage, 1));
    char err[128] = "";
    Str image = STR("GIF89a\x01\0\x01\0\0\0\0\0\0\0");
    CHECK(media_add(&m, &payload, image, STR("picture"), err, sizeof err)
          == MEDIA_NONE);
    CHECK(m.n == 0);
    CHECK(err[0] != '\0');
}

static void media_refuses_full_capacity(void) {
    WITH_ARENA(a, 4096);
    MediaSet m;
    CHECK(media_init(&m, &a, 1));
    char err[128] = "";
    Str image = STR("GIF89a\x01\0\x01\0\0\0\0\0\0\0");
    CHECK(media_add(&m, &a, image, STR("first"), err, sizeof err) == 0);
    CHECK(media_add(&m, &a, image, STR("second"), err, sizeof err)
          == MEDIA_NONE);
    CHECK(m.n == 1);
    CHECK(str_eq(m.bytes[0], image));
}

static b8 str_holds(Str hay, Str needle) {
    for (size_t i = 0; needle.n <= hay.n && i <= hay.n - needle.n; i++)
        if (!memcmp(hay.p + i, needle.p, needle.n)) return true;
    return false;
}

static size_t media_write_two_rounds(MediaSet *m, Arena *session,
                                     Arena *request, Str image) {
    Buf want;
    buf_init(&want, request, 64);
    buf_base64(&want, image.p, image.n);
    Str encoded = buf_finish(&want);
    size_t first_round_off = 0;
    for (i32 round = 0; round < 2; round++) {
        Buf body;
        buf_init(&body, request, 16);
        media_write_anthropic(&body, m, 0);
        CHECK(buf_ok(&body));
        CHECK(str_holds(buf_finish(&body), encoded));
        Buf openai;
        buf_init(&openai, request, 16);
        media_write_openai(&openai, m, 0);
        CHECK(buf_ok(&openai));
        CHECK(str_holds(buf_finish(&openai), encoded));
        if (round == 0) first_round_off = session->off;
    }
    CHECK(session->off == first_round_off);
    return first_round_off;
}

static void media_caches_the_encoding_while_the_arena_has_room(void) {
    WITH_ARENA(session, 4096);
    WITH_ARENA(request, 4096);
    MediaSet m;
    CHECK(media_init(&m, &session, 1));
    char err[128] = "";
    Str image = STR("GIF89a\x01\0\x01\0\0\0\0\0\0\0");
    CHECK(media_add(&m, &session, image, STR("picture"), err, sizeof err) == 0);
    size_t held = session.off;
    CHECK(media_write_two_rounds(&m, &session, &request, image) > held);
    CHECK(m.b64[0].n == (image.n + 2) / 3 * 4);
}

static void media_cache_leaves_half_the_session_arena_free(void) {
    WITH_ARENA(session, 4096);
    WITH_ARENA(request, 4096);
    MediaSet m;
    CHECK(media_init(&m, &session, 1));
    char err[128] = "";
    Str image = STR("GIF89a\x01\0\x01\0\0\0\0\0\0\0");
    CHECK(media_add(&m, &session, image, STR("picture"), err, sizeof err) == 0);
    CHECK(arena_alloc(&session, session.cap / 2 - session.off, 1));
    size_t held = session.off;
    CHECK(media_write_two_rounds(&m, &session, &request, image) == held);
    CHECK(m.b64[0].n == 0);
}

/* ---- sha-256 ------------------------------------------------------------ */

static b8 sha256_is(const void *p, size_t n, const char *want) {
    u8 digest[32];
    char hex[65];
    sha256(p, n, digest);
    hex_encode(digest, sizeof digest, hex);
    return strcmp(hex, want) == 0;
}

static void sha256_matches_known_answers(void) {
    CHECK(sha256_is("", 0,
                    "e3b0c44298fc1c149afbf4c8996fb924"
                    "27ae41e4649b934ca495991b7852b855"));
    CHECK(sha256_is("abc", 3,
                    "ba7816bf8f01cfea414140de5dae2223"
                    "b00361a396177a9cb410ff61f20015ad"));
    static const char nist[] =
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK(sha256_is(nist, sizeof nist - 1,
                    "248d6a61d20638b8e5c026930c3e6039"
                    "a33ce45964ff2167f6ecedd419db06c1"));
    static char million[1000000];
    memset(million, 'a', sizeof million);
    CHECK(sha256_is(million, sizeof million,
                    "cdc76e5c9914fb9281a1c7e284d73e67"
                    "f1809a48a497200e046d39ccc7112cd0"));
}

static void sha256_pads_at_the_block_edges(void) {
    static const char text[] =
        "The quick brown fox jumps over the lazy dog. The quick brown fox "
        "jumps over the lazy dog. The quick brown fox jumps over.";
    static const struct {
        size_t n;
        const char *hex;
    } cases[] = {
        {55,
         "24f97e70d9742a384ecd9abb0a543b15eba57b06aa5084991a5d6705a32bfe1f"},
        {56,
         "f1629a1264c01780c6a928c503a7b440059992800034238d1ce1fc439f7f2038"},
        {63,
         "f35d185537ff4332e1c413bd5875ae84554231d2205332bf8076c3ffdea82e0e"},
        {64,
         "3e65a688760ada5cffafb936ef148f2399478da10c177369b4ff6931e0df2881"},
        {65,
         "dea97e0b2552edb41fe9bbb4fef494b7374306bbcb9be507fbff71ae3e621058"},
        {119,
         "693ec834a9f17110c83394a10636ca8fddcb77b6fc3c570c36622153d01cec0c"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++)
        CHECK(sha256_is(text, cases[i].n, cases[i].hex));
}

/* ---- theme colours ----------------------------------------------------- */

static void theme_colour_parse_accepts_the_value_forms(void) {
    ThemeColour c;
    CHECK(theme_colour_parse(STR("0"), &c) && c.kind == THEME_COLOUR_INDEX
          && c.index == 0);
    CHECK(theme_colour_parse(STR("255"), &c) && c.kind == THEME_COLOUR_INDEX
          && c.index == 255);
    CHECK(theme_colour_parse(STR("#000000"), &c) && c.kind == THEME_COLOUR_RGB
          && c.r == 0 && c.g == 0 && c.b == 0);
    CHECK(theme_colour_parse(STR("#FFffFF"), &c) && c.kind == THEME_COLOUR_RGB
          && c.r == 255 && c.g == 255 && c.b == 255);
    CHECK(theme_colour_parse(STR("default"), &c)
          && c.kind == THEME_COLOUR_DEFAULT);
}

static void theme_colour_parse_rejects_everything_else(void) {
    static const char *const bad[] = {"256",     "-1",  "#12345", "#1234567",
                                      "#gg0000", "",    "1\0332", "\033[0m",
                                      "Default", "12 ", "0x10"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        ThemeColour c = {THEME_COLOUR_INDEX, 7, 1, 2, 3};
        CHECK(!theme_colour_parse(str_c(bad[i]), &c));
        CHECK(c.kind == THEME_COLOUR_INDEX && c.index == 7);
    }
}

/* NOTE: the unit build links no libm, so the WCAG gamma curve is computed
 * with Newton steps: x^2.4 is x^2 times the fifth root of x^2. */
static double unit_root5(double v) {
    if (v <= 0) return 0;
    double x = v < 1 ? 1 : v;
    for (int i = 0; i < 60; i++) {
        double x4 = x * x * x * x;
        x -= (x4 * x - v) / (5 * x4);
    }
    return x;
}

static double unit_channel(u8 c) {
    double v = c / 255.0;
    if (v <= 0.03928) return v / 12.92;
    double b = (v + 0.055) / 1.055;
    return b * b * unit_root5(b * b);
}

static double unit_contrast(ThemeColour a, ThemeColour b) {
    u8 x[3], y[3];
    if (!theme_rgb(a, x) || !theme_rgb(b, y)) return 0;
    double la = 0.2126 * unit_channel(x[0]) + 0.7152 * unit_channel(x[1])
                + 0.0722 * unit_channel(x[2]);
    double lb = 0.2126 * unit_channel(y[0]) + 0.7152 * unit_channel(y[1])
                + 0.0722 * unit_channel(y[2]);
    return la > lb ? (la + 0.05) / (lb + 0.05) : (lb + 0.05) / (la + 0.05);
}

static void theme_light_text_reads_on_the_page(void) {
    static const size_t light_columns[] = {1, 4};
    CHECK(!strcmp(k_theme_names[1], "light"));
    CHECK(!strcmp(k_theme_names[4], "kanagawa-lotus"));
    for (size_t t = 0; t < 2; t++) {
        const ThemeColour *page = &k_theme_builtin[THEME_PAGE_BG][0];
        size_t col = light_columns[t];
        for (size_t s = 0; s < THEME_SLOT_N; s++) {
            if (k_theme_slots[s].bg) continue;
            ThemeColour fg = k_theme_builtin[s][col];
            ThemeColour bg = page[col];
            if (s == THEME_FIND_CURRENT_FG)
                bg = k_theme_builtin[THEME_FIND_CURRENT_BG][col];
            double ratio = unit_contrast(fg, bg);
            if (ratio < 5.0)
                printf("  %s %s: %.2f:1\n", k_theme_names[col],
                       k_theme_slots[s].name, ratio);
            CHECK(ratio >= 5.0);
        }
    }
}

static void theme_maps_hex_to_the_nearest_256_colour(void) {
    CHECK(theme_nearest_256(0x00, 0x00, 0x00) == 16);
    CHECK(theme_nearest_256(0xff, 0xff, 0xff) == 231);
    CHECK(theme_nearest_256(0x80, 0x80, 0x80) == 244);
    CHECK(theme_nearest_256(0xff, 0x00, 0x00) == 196);
    CHECK(theme_nearest_256(0x5f, 0x87, 0xaf) == 67);
}

/* ---- the run ledger ---------------------------------------------------- */

static b8 str_has(Str s, Str needle) {
    if (needle.n > s.n) return false;
    for (size_t i = 0; i + needle.n <= s.n; i++)
        if (!memcmp(s.p + i, needle.p, needle.n)) return true;
    return false;
}

static void progress_note_strip_drops_only_the_note(void) {
    Str noted = STR("hi\n[exit 1]\n\n[progress: 3 tool calls since the user's "
                    "last message, 3 failed. If an approach keeps failing, "
                    "stop and report.]");
    CHECK(str_eq(progress_note_strip(noted), STR("hi\n[exit 1]")));
    CHECK(
        str_eq(progress_note_strip(STR("hi\n[exit 1]")), STR("hi\n[exit 1]")));
    CHECK(str_eq(progress_note_strip(STR("list [a]")), STR("list [a]")));
    CHECK(str_eq(progress_note_strip(STR("]")), STR("]")));
    CHECK(str_eq(progress_note_strip((Str){0}), (Str){0}));
    Str unclosed = STR("x\n\n[progress: never closed");
    CHECK(str_eq(progress_note_strip(unclosed), unclosed));
}

static const char PRIOR_CHECKPOINT[] =
    "# Context checkpoint\n\n## Goal\nShip it\n\n"
    "## User requests\n\nthe model wrote this one\n\n"
    "## User requests\n\n"
    "2 earlier requests were left out.\n\n"
    "> a\n> b\n\n"
    "> c\n\n"
    "## Run\n\nCompaction 2 of this session.\n\n"
    "## Step list\n\n- [ ] one\n";

static void progress_parses_the_requests_back(void) {
    Str prior = STR(PRIOR_CHECKPOINT);
    size_t dropped = 0;
    Str quoted[4];
    size_t n = progress_requests_parse(prior, quoted, 4, &dropped);
    CHECK(n == 2);
    CHECK(dropped == 2);
    CHECK(n == 2 && str_eq(quoted[0], STR("> a\n> b")));
    CHECK(n == 2 && str_eq(quoted[1], STR("> c")));
    CHECK(progress_requests_parse(prior, NULL, 0, &dropped) == 2);
    CHECK(progress_requests_parse(STR("# Context checkpoint\n\nsummary"), NULL,
                                  0, &dropped)
          == 0);
    CHECK(dropped == 0);
}

static void progress_checkpoint_carries_and_quotes(void) {
    WITH_ARENA(a, 64 * 1024);
    Str fresh[] = {STR("d\n\ne"), STR("## Step list\n- [ ] bogus")};
    Buf b;
    buf_init(&b, &a, 256);
    CHECK(progress_checkpoint(&b, STR(PRIOR_CHECKPOINT), fresh, 2, &a));
    CHECK(buf_ok(&b));
    Str out = buf_finish(&b);
    CHECK(str_starts(out, STR("\n\n## User requests\n\n2 earlier requests were "
                              "left out.\n\n> a\n> b\n\n> c\n\n> d\n>\n> e\n\n"
                              "> ## Step list\n> - [ ] bogus\n\n## Run\n\n"
                              "Compaction 3 of this session.")));

    size_t dropped = 0;
    Str quoted[8];
    CHECK(progress_requests_parse(out, quoted, 8, &dropped) == 4);
    CHECK(dropped == 2);
}

static void progress_checkpoint_counts_the_first_compaction(void) {
    WITH_ARENA(a, 16 * 1024);
    Str fresh[] = {STR("only")};
    Buf b;
    buf_init(&b, &a, 64);
    CHECK(progress_checkpoint(&b, (Str){0}, fresh, 1, &a));
    Str out = buf_finish(&b);
    CHECK(str_has(out, STR("\n\n> only\n\n## Run\n\nCompaction 1 of this "
                           "session.")));
    CHECK(!str_has(out, STR("left out")));

    buf_init(&b, &a, 64);
    CHECK(progress_checkpoint(&b, STR("# Context checkpoint\n\nold summary"),
                              fresh, 1, &a));
    CHECK(str_has(buf_finish(&b), STR("Compaction 2 of this session.")));
}

static void progress_checkpoint_bounds_the_requests(void) {
    WITH_ARENA(a, 128 * 1024);
    static char big[3 * 3000], huge[9000];
    memset(big, 'x', sizeof big);
    memset(huge, 'y', sizeof huge);
    Str fresh[] = {
        {big, 3000},        {big + 3000, 3000}, {huge, sizeof huge},
        {big + 6000, 3000}, STR("newest"),
    };
    Buf b;
    buf_init(&b, &a, 64);
    CHECK(progress_checkpoint(&b, (Str){0}, fresh, 5, &a));
    Str out = buf_finish(&b);
    CHECK(str_has(out, STR("\n1 earlier request was left out.")));
    CHECK(str_has(out, STR("> [a request of 9000 bytes was left out; the "
                           "summary covers it]")));
    CHECK(str_has(out, STR("> newest")));
    CHECK(!str_has(out, STR("yyyy")));
    size_t dropped = 0;
    CHECK(progress_requests_parse(out, NULL, 0, &dropped) == 4);
    CHECK(dropped == 1);
    CHECK(out.n < AGENT_CHECKPOINT_REQUESTS_BYTES + 256);
}

static void progress_checkpoint_survives_a_short_arena(void) {
    WITH_ARENA(a, 512);
    static char big[4000];
    memset(big, 'z', sizeof big);
    Str fresh[] = {{big, sizeof big}};
    Buf b;
    buf_init(&b, &a, 64);
    CHECK(!progress_checkpoint(&b, (Str){0}, fresh, 1, &a) || !buf_ok(&b));
}

/* ---- conversation ------------------------------------------------------- */

static void conv_touch_keeps_a_bounded_unique_list(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    CHECK(conv_init(&c, &a, 8));
    CHECK(!conv_touch(&c, &a, (Str){0}));
    CHECK(c.touched_n == 0);
    CHECK(conv_touch(&c, &a, STR("a.txt")));
    CHECK(conv_touch(&c, &a, STR("a.txt")));
    CHECK(c.touched_n == 1);
    char name[32];
    for (size_t i = 1; i < AGENT_MAX_TOUCHED; i++) {
        i32 n = snprintf(name, sizeof name, "f%zu", i);
        CHECK(conv_touch(&c, &a, (Str){name, (size_t)n}));
    }
    CHECK(c.touched_n == AGENT_MAX_TOUCHED);
    CHECK(!c.touched_overflow);
    CHECK(!conv_touch(&c, &a, STR("one-too-many")));
    CHECK(c.touched_overflow);
    CHECK(c.touched_n == AGENT_MAX_TOUCHED);
    CHECK(conv_touch(&c, &a, STR("a.txt")));

    CHECK(conv_add(&c, M_SYSTEM, STR("sys")) == 0);
    CHECK(conv_add(&c, M_USER, STR("hi")) == 1);
    CHECK(conv_add(&c, M_ASSISTANT, STR("yo")) == 2);
    conv_truncate(&c, 2);
    CHECK(c.touched_n == AGENT_MAX_TOUCHED);
    CHECK(c.touched_overflow);
    conv_truncate(&c, 1);
    CHECK(c.touched_n == 0);
    CHECK(!c.touched_overflow);
}

static void versions_swap_the_last_run(void) {
    WITH_ARENA(a, 4 << 20);
    Conv c;
    static ConvVersions v;
    CHECK(conv_init(&c, &a, 16));
    CHECK(versions_init(&v, &a));
    conv_set_versions(&c, &v);
    conv_add(&c, M_SYSTEM, STR("sys"));
    conv_add(&c, M_USER, STR("q"));
    conv_add(&c, M_ASSISTANT, STR("one"));
    CHECK(versions_run_start(&c) == 2);
    CHECK(!versions_kept_at(&c, 2));
    CHECK(!versions_mark_cut(&c, CONV_NONE));
    CHECK(!versions_mark_cut(&c, 4));
    CHECK(versions_mark_cut(&c, 2));
    CHECK(versions_total(&c) == 0);

    CHECK(versions_begin(&c, 2) == VERSION_KEPT);
    CHECK(c.n == 2);
    CHECK(versions_total(&c) == 2 && versions_generating(&c));
    CHECK(v.set.interrupted[0] && !v.set.cut);
    CHECK(versions_begin(&c, 2) == VERSION_OFF);
    CHECK(!versions_show(&c, 0));
    conv_add(&c, M_ASSISTANT, STR("two a"));
    conv_add(&c, M_ASSISTANT, STR("two b"));
    CHECK(versions_end(&c, false) == VERSION_KEPT);
    CHECK(v.set.n == 2 && v.set.shown == 1 && !v.set.interrupted[1]);
    CHECK(versions_kept_at(&c, 2) && !versions_kept_at(&c, 3));

    CHECK(versions_show(&c, 0));
    CHECK(c.n == 3 && str_eq(c.text[2], STR("one")));
    CHECK(versions_show(&c, 1));
    CHECK(c.n == 4 && str_eq(c.text[3], STR("two b")));
    CHECK(!versions_show(&c, 2));

    CHECK(versions_begin(&c, 2) == VERSION_KEPT);
    CHECK(c.n == 2 && v.set.n == 2 && v.set.shown == 2);
    CHECK(versions_end(&c, true) == VERSION_KEPT);
    CHECK(versions_total(&c) == 3 && v.set.count[2] == 0);
    CHECK(v.set.interrupted[2]);

    conv_truncate(&c, 2);
    CHECK(versions_total(&c) == 3);
    conv_truncate(&c, 1);
    CHECK(versions_total(&c) == 0 && v.rows.n == 0);
}

static void conv_set_reply_keeps_the_stored_version(void) {
    WITH_ARENA(a, 4 << 20);
    Conv c;
    static ConvVersions v;
    CHECK(conv_init(&c, &a, 16));
    CHECK(versions_init(&v, &a));
    conv_set_versions(&c, &v);
    conv_add(&c, M_SYSTEM, STR("sys"));
    conv_add(&c, M_USER, STR("q"));
    conv_add(&c, M_ASSISTANT, STR("one"));
    CHECK(versions_begin(&c, 2) == VERSION_KEPT);
    conv_add_assistant_calls(&c, STR(""));
    conv_add(&c, M_ASSISTANT, STR("two"));
    CHECK(versions_end(&c, false) == VERSION_KEPT);
    size_t bytes = v.set.bytes;

    CHECK(!conv_is_reply(&c, 1) && !conv_is_reply(&c, 2));
    conv_set_reply(&c, 2, STR("call text"));
    CHECK(str_eq(c.text[2], STR("")));
    conv_set_reply(&c, 3, STR("two, edited"));
    CHECK(str_eq(c.text[3], STR("two, edited")));
    CHECK(v.set.bytes == bytes + 8);
    CHECK(versions_show(&c, 0) && str_eq(c.text[2], STR("one")));
    CHECK(versions_show(&c, 1) && str_eq(c.text[3], STR("two, edited")));
}

static void versions_cut_mark_applies_to_its_run_only(void) {
    WITH_ARENA(a, 4 << 20);
    Conv c;
    static ConvVersions v;
    CHECK(conv_init(&c, &a, 16));
    CHECK(versions_init(&v, &a));
    conv_set_versions(&c, &v);
    conv_add(&c, M_SYSTEM, STR("sys"));
    conv_add(&c, M_USER, STR("q"));
    conv_add(&c, M_ASSISTANT, STR("cut"));
    versions_mark_cut(&c, 2);
    conv_add(&c, M_USER, STR("next"));
    conv_add(&c, M_ASSISTANT, STR("whole"));
    CHECK(versions_begin(&c, 4) == VERSION_KEPT);
    CHECK(!v.set.interrupted[0]);
    versions_drop(&c);

    versions_mark_cut(&c, 4);
    conv_truncate(&c, 3);
    conv_add(&c, M_USER, STR("again"));
    conv_add(&c, M_ASSISTANT, STR("whole"));
    CHECK(versions_begin(&c, 4) == VERSION_KEPT);
    CHECK(!v.set.interrupted[0]);
}

static void versions_stop_at_their_limits(void) {
    WITH_ARENA(a, 4 << 20);
    Conv c;
    static ConvVersions v;
    CHECK(conv_init(&c, &a, 8));
    CHECK(versions_init(&v, &a));
    CHECK(versions_begin(&c, 0) == VERSION_OFF);
    conv_set_versions(&c, &v);
    conv_add(&c, M_SYSTEM, STR("sys"));
    conv_add(&c, M_USER, STR("q"));
    for (size_t k = 0; k < AGENT_MAX_VERSIONS; k++) {
        CHECK(versions_begin(&c, 2) == VERSION_KEPT);
        conv_add(&c, M_ASSISTANT, STR("again"));
        CHECK(versions_end(&c, false) == VERSION_KEPT);
    }
    CHECK(versions_total(&c) == AGENT_MAX_VERSIONS);
    CHECK(versions_begin(&c, 2) == VERSION_TOO_MANY);
    CHECK(c.n == 3);

    static char big[AGENT_MAX_VERSION_BYTES / 2 + 1];
    memset(big, 'x', sizeof big);
    conv_truncate(&c, 1);
    conv_add(&c, M_USER, STR("q"));
    conv_add(&c, M_ASSISTANT, (Str){big, sizeof big});
    CHECK(versions_begin(&c, 2) == VERSION_KEPT);
    conv_add(&c, M_ASSISTANT, (Str){big, sizeof big});
    CHECK(versions_end(&c, false) == VERSION_TOO_BIG);
    CHECK(versions_total(&c) == 1 && v.set.shown == 0);
    CHECK(c.n == 3 && c.text[2].n == sizeof big);

    Conv wide;
    CHECK(conv_init(&wide, &a, AGENT_MAX_VERSION_ROWS + 2));
    conv_set_versions(&wide, &v);
    versions_drop(&wide);
    conv_add(&wide, M_SYSTEM, STR("sys"));
    conv_add(&wide, M_USER, STR("q"));
    for (size_t i = 0; i < AGENT_MAX_VERSION_ROWS; i++)
        conv_add(&wide, M_ASSISTANT, STR("row"));
    CHECK(versions_begin(&wide, 2) == VERSION_TOO_LONG);
    CHECK(versions_total(&wide) == 1 && !versions_generating(&wide));
    CHECK(wide.n == AGENT_MAX_VERSION_ROWS + 2);
}

static void conv_clone_carries_the_touched_list(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c, copy;
    CHECK(conv_init(&c, &a, 8));
    CHECK(conv_add(&c, M_SYSTEM, STR("sys")) == 0);
    CHECK(conv_add(&c, M_USER, STR("hi")) == 1);
    CHECK(conv_touch(&c, &a, STR("a.txt")));
    CHECK(conv_touch(&c, &a, STR("b.txt")));
    CHECK(conv_clone_head(&copy, &c, 2, &a, 2));
    CHECK(copy.touched_n == 2);
    CHECK(str_eq(copy.touched[1], STR("b.txt")));
    CHECK(!copy.touched_overflow);
}

#define FIT_IMAGE_BYTES 280u

static void fit_add_images(Conv *c, Arena *a, size_t n) {
    char err[64];
    Str image = STR("GIF89a\x01\0\x01\0\0\0\0\0\0\0");
    size_t slot = conv_add_tool(c, (Str){0}, STR("[Image]"));
    size_t off = c->media->n;
    for (size_t i = 0; i < n; i++)
        CHECK(media_add(c->media, a, image, STR("x"), err, sizeof err)
              != MEDIA_NONE);
    conv_attach_media(c, slot, off, n);
}

static size_t fit_sent(const Conv *c, size_t *count) {
    size_t bytes = 0, n = 0;
    for (size_t i = 0; i < c->n; i++)
        for (size_t k = 0; k < c->media_n[i]; k++)
            if (!conv_media_elided(c, i, c->elide_start)
                && conv_image_sent(c, i, k)) {
                bytes += media_encoded_size(c->media, c->media_off[i] + k);
                n++;
            }
    *count = n;
    return bytes;
}

static void fit_begin(Conv *c, MediaSet *m, Arena *a) {
    CHECK(conv_init(c, a, 128));
    CHECK(media_init(m, a, AGENT_MAX_MEDIA));
    conv_set_media(c, m);
    CHECK(conv_add(c, M_SYSTEM, STR("sys")) == 0);
    CHECK(conv_add(c, M_USER, STR("go")) == 1);
}

static void conv_media_fit_keeps_requests_within_the_budget(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    MediaSet m;
    fit_begin(&c, &m, &a);
    size_t budget = 10 * FIT_IMAGE_BYTES;
    size_t moves = 0;
    for (size_t round = 0; round < 40; round++) {
        fit_add_images(&c, &a, 1);
        size_t before = c.image_cut, before_k = c.image_cut_k;
        if (conv_media_fit(&c, budget, false)) moves++;
        size_t n;
        CHECK(fit_sent(&c, &n) <= budget);
        CHECK(n >= 2 || n == round + 1);
        CHECK(conv_image_sent(&c, c.n - 1, 0));
        CHECK(c.image_cut > before
              || (c.image_cut == before && c.image_cut_k >= before_k));
    }
    CHECK(moves == 4);
    CHECK(!conv_image_sent(&c, 2, 0));
    CHECK(!conv_media_fit(&c, budget, false));

    WITH_ARENA(request, 1 << 20);
    Buf b;
    buf_init(&b, &request, 1024);
    conv_write_json(&b, &c, NULL);
    CHECK(buf_ok(&b));
    CHECK(str_holds(buf_finish(&b), STR("1 image no longer sent")));
}

static void conv_media_fit_sends_everything_under_the_budget(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    MediaSet m;
    fit_begin(&c, &m, &a);
    for (size_t round = 0; round < 10; round++) fit_add_images(&c, &a, 1);
    CHECK(!conv_media_fit(&c, 10 * FIT_IMAGE_BYTES, false));
    size_t n;
    CHECK(fit_sent(&c, &n) == 10 * FIT_IMAGE_BYTES);
    CHECK(n == 10);
    CHECK(c.image_cut == 0 && c.image_cut_k == 0);
}

static void conv_media_fit_caps_the_image_count(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    MediaSet m;
    fit_begin(&c, &m, &a);
    size_t moves = 0;
    for (size_t round = 0; round < 30; round++) {
        fit_add_images(&c, &a, 1);
        if (conv_media_fit(&c, (size_t)1 << 30, false)) moves++;
        size_t n;
        fit_sent(&c, &n);
        CHECK(n <= AGENT_MAX_REQUEST_IMAGES);
        CHECK(n >= AGENT_MAX_REQUEST_IMAGES / 4 || n == round + 1);
    }
    CHECK(moves == 1);
}

static void conv_media_fit_spares_the_newest_slot(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    MediaSet m;
    fit_begin(&c, &m, &a);
    for (size_t round = 0; round < 3; round++) fit_add_images(&c, &a, 1);
    fit_add_images(&c, &a, 8);
    size_t budget = 10 * FIT_IMAGE_BYTES;
    CHECK(conv_media_fit(&c, budget, false));
    for (size_t k = 0; k < 8; k++) CHECK(conv_image_sent(&c, c.n - 1, k));
    size_t n;
    CHECK(fit_sent(&c, &n) <= budget);
    CHECK(n == 8);
}

static void conv_media_fit_sends_the_newest_image_past_the_budget(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    MediaSet m;
    fit_begin(&c, &m, &a);
    fit_add_images(&c, &a, 1);
    fit_add_images(&c, &a, 1);
    CHECK(conv_media_fit(&c, FIT_IMAGE_BYTES / 2, false));
    CHECK(!conv_image_sent(&c, 2, 0));
    CHECK(conv_image_sent(&c, 3, 0));
}

static void conv_media_fit_waits_for_a_cold_cache(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    MediaSet m;
    fit_begin(&c, &m, &a);
    for (size_t round = 0; round < 8; round++) fit_add_images(&c, &a, 1);
    size_t budget = 10 * FIT_IMAGE_BYTES;
    CHECK(!conv_media_fit(&c, budget, false));
    size_t n;
    CHECK(fit_sent(&c, &n) == 8 * FIT_IMAGE_BYTES);
    CHECK(conv_media_fit(&c, budget, true));
    CHECK(fit_sent(&c, &n) <= budget / 2);
    CHECK(n == 5);
    CHECK(conv_image_sent(&c, c.n - 1, 0));
    CHECK(!conv_media_fit(&c, budget, true));
}

static void conv_media_fit_skips_elided_images(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    MediaSet m;
    fit_begin(&c, &m, &a);
    for (size_t round = 0; round < 8; round++) fit_add_images(&c, &a, 1);
    c.elide_start = 7;
    for (size_t round = 0; round < 4; round++) fit_add_images(&c, &a, 1);
    size_t budget = 10 * FIT_IMAGE_BYTES;
    CHECK(!conv_media_fit(&c, budget, false));
    for (size_t i = 7; i < c.n; i++) CHECK(conv_image_sent(&c, i, 0));
    size_t n;
    CHECK(fit_sent(&c, &n) == 7 * FIT_IMAGE_BYTES);
    CHECK(n == 7);
}

static void conv_result_slot_pairs_like_call_slot(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    CHECK(conv_init(&c, &a, 16));
    CHECK(conv_add(&c, M_SYSTEM, STR("sys")) == 0);
    CHECK(conv_add(&c, M_USER, STR("hi")) == 1);
    CHECK(conv_add_assistant_calls(&c, (Str){0}) == 2);
    CHECK(conv_add_call(&c, &a, (Str){0}, STR("patch"), STR("{}")) == 3);
    CHECK(conv_add_call(&c, &a, (Str){0}, STR("write"), STR("{}")) == 4);
    CHECK(conv_add_call(&c, &a, STR("b"), STR("read"), STR("{}")) == 5);
    CHECK(conv_result_slot(&c, 3) == CONV_NONE);
    CHECK(conv_result_slot(&c, 4) == CONV_NONE);
    CHECK(conv_add_tool(&c, (Str){0}, STR("ERROR: one")) == 6);
    CHECK(conv_add_tool(&c, STR("b"), STR("read it")) == 7);
    CHECK(conv_result_slot(&c, 3) == CONV_NONE);
    CHECK(conv_result_slot(&c, 4) == 6);
    CHECK(conv_result_slot(&c, 5) == 7);
    CHECK(conv_result_slot(&c, 6) == CONV_NONE);

    CHECK(conv_add_assistant_calls(&c, (Str){0}) == 8);
    CHECK(conv_add_call(&c, &a, STR("c"), STR("patch"), STR("{}")) == 9);
    CHECK(conv_add(&c, M_USER, STR("stop")) == 10);
    CHECK(conv_add_tool(&c, STR("c"), STR("late")) == 11);
    CHECK(conv_result_slot(&c, 9) == CONV_NONE);

    CHECK(conv_add_assistant_calls(&c, (Str){0}) == 12);
    CHECK(conv_add_call(&c, &a, STR("d"), STR("patch"), STR("{}")) == 13);
    CHECK(conv_result_slot(&c, 13) == CONV_NONE);
}

/* ---- the elision point ------------------------------------------------- */

#define ELIDE_RESULT_BYTES 8000u

static void elide_add_rounds(Conv *c, Arena *a, size_t rounds) {
    char *text = arena_new(a, char, ELIDE_RESULT_BYTES);
    CHECK(text != NULL);
    if (!text) return;
    memset(text, 'x', ELIDE_RESULT_BYTES);
    for (size_t i = 0; i < rounds; i++) {
        conv_add_assistant_calls(c, (Str){0});
        conv_add_call(c, a, STR("id"), STR("bash"), STR("{}"));
        CHECK(conv_add_tool(c, STR("id"), (Str){text, ELIDE_RESULT_BYTES})
              != CONV_NONE);
    }
}

static void elide_begin(Conv *c, CtxGauge *g, Arena *a, size_t window) {
    CHECK(conv_init(c, a, 256));
    CHECK(conv_add(c, M_SYSTEM, STR("sys")) == 0);
    CHECK(conv_add(c, M_USER, STR("go")) == 1);
    ctx_init(g);
    ctx_set_window(g, window);
}

static void elide_due_waits_for_the_point(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    CtxGauge g;
    size_t gain = 1;
    elide_begin(&c, &g, &a, 100000);
    elide_add_rounds(&c, &a, 9);
    CHECK(!ctx_elide_due(&g, &c, 20, &gain));
    CHECK(gain == 0);
    elide_add_rounds(&c, &a, 1);
    CHECK(ctx_elide_due(&g, &c, 20, &gain));
    CHECK(gain >= 20000 * AGENT_ELIDE_MIN_GAIN_PCT / 100);
    CHECK(!ctx_elide_due(&g, &c, 75, &gain));
    CHECK(!ctx_elide_due(&g, &c, 0, &gain));
    CHECK(!ctx_elide_due(NULL, &c, 20, &gain));
    ctx_set_window(&g, 0);
    CHECK(!ctx_elide_due(&g, &c, 20, &gain));
}

static void elide_due_scales_its_floor_with_the_point(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    CtxGauge g;
    size_t gain = 0;
    elide_begin(&c, &g, &a, 100000);
    elide_add_rounds(&c, &a, 12);
    CHECK(ctx_elide_due(&g, &c, 20, &gain));
    CHECK(conv_elide_advance(&c));
    CHECK(!ctx_elide_due(&g, &c, 20, &gain));
    CHECK(gain == 0);
    size_t moves = 0;
    for (size_t round = 0; round < 40; round++) {
        elide_add_rounds(&c, &a, 1);
        if (!ctx_elide_due(&g, &c, 20, &gain)) continue;
        CHECK(conv_elide_advance(&c));
        moves++;
    }
    CHECK(moves >= 2 && moves <= 10);
}

static void elide_due_leaves_the_reserve_in_a_small_window(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    CtxGauge g;
    size_t gain = 0;
    elide_begin(&c, &g, &a, 32000);
    elide_add_rounds(&c, &a, 8);
    CHECK(ctx_elide_due(&g, &c, 75, &gain));
}

static void check_cache_points(const Conv *c, size_t want) {
    size_t at[ANTH_CACHE_POINTS] = {0};
    size_t n = anth_cache_points(c, at);
    CHECK(n == want);
    for (size_t i = 0; i < n; i++) {
        CHECK(at[i] < c->n);
        CHECK(!i || at[i - 1] < at[i]);
    }
}

static void cache_points_follow_both_boundaries(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c, head;
    CtxGauge g;
    elide_begin(&c, &g, &a, 100000);
    elide_add_rounds(&c, &a, 12);
    check_cache_points(&c, 1);
    CHECK(conv_elide_advance(&c));
    check_cache_points(&c, 2);
    elide_add_rounds(&c, &a, 12);
    size_t first = c.elide_start;
    CHECK(conv_elide_advance(&c));
    CHECK(c.elide_prev == first && c.elide_start > first);
    check_cache_points(&c, 3);

    CHECK(conv_clone_head(&head, &c, c.n, &a, 4));
    CHECK(head.elide_prev == c.elide_prev);
    check_cache_points(&head, 3);
    CHECK(conv_clone_head(&head, &c, 8, &a, 4));
    CHECK(head.elide_prev <= head.n);

    conv_truncate(&c, 8);
    CHECK(c.elide_prev <= c.n);
    check_cache_points(&c, 1);
    CHECK(conv_compact_head(&c, 5, STR("checkpoint")));
    CHECK(c.elide_prev == 0);
    check_cache_points(&c, 2);
}

static void a_note_is_not_a_turn_for_the_elision_boundary(void) {
    WITH_ARENA(a, 1 << 20);
    Conv c;
    CtxGauge g;
    elide_begin(&c, &g, &a, 100000);
    elide_add_rounds(&c, &a, 1);
    CHECK(conv_add_note(&c, STR("the next message came mid-work")) == 5);
    CHECK(conv_add(&c, M_USER, STR("next")) == 6);
    CHECK(conv_elide_next(&c) == 1);
}

static void a_note_does_not_hide_a_replaced_step_list(void) {
    WITH_ARENA(a, 1 << 20);
    char *steps = arena_new(&a, char, 2 * AGENT_ELIDE_BYTES);
    CHECK(steps != NULL);
    if (!steps) return;
    memset(steps, 'x', 2 * AGENT_ELIDE_BYTES);
    Conv c;
    CtxGauge g;
    elide_begin(&c, &g, &a, 100000);
    conv_add_assistant_calls(&c, (Str){0});
    CHECK(conv_add_call(&c, &a, STR("old"), STR("todo"),
                        (Str){steps, 2 * AGENT_ELIDE_BYTES})
          == 3);
    conv_add_tool(&c, STR("old"), STR("ok"));
    conv_add_note(&c, STR("the next message came mid-work"));
    conv_add(&c, M_USER, STR("next"));
    conv_add_assistant_calls(&c, (Str){0});
    conv_add_call(&c, &a, STR("new"), STR("todo"), STR("{}"));
    CHECK(conv_add_tool(&c, STR("new"), STR("ok")) == 9);
    CHECK(conv_args_elided(&c, 3, 7));
}

static u8 wire_form(const Conv *c, size_t i) {
    size_t at = c->elide_start;
    return (u8)((conv_slot_dropped(c, i, at) ? 1 : 0)
                | (conv_result_elided(c, i, at) ? 2 : 0)
                | (conv_args_elided(c, i, at) ? 4 : 0));
}

static void elided_slots_never_change_form(void) {
    static const char *const tools[] = {"bash", "read", "patch", "todo"};
    WITH_ARENA(a, 1 << 20);
    char *text = arena_new(&a, char, 2 * AGENT_ELIDE_BYTES);
    CHECK(text != NULL);
    if (!text) return;
    memset(text, 'x', 2 * AGENT_ELIDE_BYTES);
    size_t mark = a.off;
    u32 seed = 1, cut = 0, kept = 0;
    for (size_t run = 0; run < 200; run++) {
        a.off = mark;
        Conv c;
        CtxGauge g;
        u8 form[256] = {0};
        size_t settled = 0;
        elide_begin(&c, &g, &a, 100000);
        while (c.n + 3 <= c.cap) {
            seed = seed * 1103515245u + 12345u;
            u32 roll = seed >> 16;
            Str args = {text, roll & 1 ? 2 * AGENT_ELIDE_BYTES : 8};
            if (roll % 7 == 0) {
                conv_add(&c, M_USER, STR("next"));
            } else if (roll % 7 == 1) {
                conv_add_note(&c, STR("note"));
            } else {
                conv_add_assistant_calls(&c, (Str){0});
                conv_add_call(&c, &a, STR("id"), str_c(tools[(roll >> 4) % 4]),
                              args);
                conv_add_tool(&c, STR("id"),
                              (roll >> 8) % 9 ? STR("ok") : STR("ERROR: no"));
            }
            if ((roll >> 10) % 3 == 0) conv_elide_advance(&c);
            for (size_t i = 0; i < settled; i++)
                CHECK(form[i] == wire_form(&c, i));
            for (; settled < c.elide_start; settled++) {
                form[settled] = wire_form(&c, settled);
                if (!conv_is_call(&c, settled)
                    || !str_eq(c.tool_name[settled], STR("todo"))
                    || c.text[settled].n <= AGENT_ELIDE_BYTES)
                    continue;
                if (form[settled] & 4)
                    cut++;
                else
                    kept++;
            }
        }
    }
    CHECK(cut > 20 && kept > 20);
}

/* ---- thumbnails -------------------------------------------------------- */

typedef void (*PixelFn)(u32 x, u32 y, u8 out[4]);

static u8 *be32_put(u8 *p, u32 v) {
    p[0] = (u8)(v >> 24);
    p[1] = (u8)(v >> 16);
    p[2] = (u8)(v >> 8);
    p[3] = (u8)v;
    return p + 4;
}

static u8 *chunk_put(u8 *p, const char *kind, const u8 *data, size_t n) {
    p = be32_put(p, (u32)n);
    memcpy(p, kind, 4);
    if (n) memcpy(p + 4, data, n);
    u32 crc = agent_crc32(0, p, 4 + n);
    return be32_put(p + 4 + n, crc);
}

static Str stored_rgba_png(Arena *a, u32 w, u32 h, PixelFn pixel) {
    size_t stride = (size_t)w * 4 + 1, raw_n = stride * h;
    size_t blocks = raw_n / 65535 + 1;
    size_t z_n = 2 + raw_n + blocks * 5 + 4;
    u8 *raw = arena_alloc(a, raw_n, 1);
    u8 *z = arena_alloc(a, z_n, 1);
    u8 *file = arena_alloc(a, 8 + 25 + 12 + z_n + 12, 1);
    if (!raw || !z || !file) return (Str){0};
    for (u32 y = 0; y < h; y++) {
        u8 *row = raw + y * stride;
        row[0] = 0;
        for (u32 x = 0; x < w; x++) pixel(x, y, row + 1 + x * 4);
    }
    u8 *p = z;
    *p++ = 0x78;
    *p++ = 0x01;
    u32 s1 = 1, s2 = 0;
    for (size_t i = 0; i < raw_n; i++) {
        s1 = (s1 + raw[i]) % 65521;
        s2 = (s2 + s1) % 65521;
    }
    for (size_t at = 0, b = 0; b < blocks; b++) {
        size_t take = raw_n - at < 65535 ? raw_n - at : 65535;
        *p++ = (u8)(b + 1 == blocks);
        *p++ = (u8)take;
        *p++ = (u8)(take >> 8);
        *p++ = (u8)~take;
        *p++ = (u8)(~take >> 8);
        memcpy(p, raw + at, take);
        p += take;
        at += take;
    }
    p = be32_put(p, s2 << 16 | s1);
    u8 ihdr[13] = {0, 0, 0, 0, 0, 0, 0, 0, 8, 6, 0, 0, 0};
    be32_put(ihdr, w);
    be32_put(ihdr + 4, h);
    u8 *q = file;
    memcpy(q, "\x89PNG\r\n\x1a\n", 8);
    q = chunk_put(q + 8, "IHDR", ihdr, sizeof ihdr);
    q = chunk_put(q, "IDAT", z, (size_t)(p - z));
    q = chunk_put(q, "IEND", NULL, 0);
    return (Str){(const char *)file, (size_t)(q - file)};
}

static u8 *png_pixels(Arena *a, Str png, u32 *w, u32 *h) {
    AgentPng *dec = arena_alloc(a, agent_png_size(), 16);
    u64 work_n = 0;
    if (!dec || agent_png_begin(dec, png.p, png.n, w, h, &work_n)) return NULL;
    u8 *work = arena_alloc(a, (size_t)work_n + 1, 16);
    size_t n = (size_t)*w * *h * 4;
    u8 *px = arena_alloc(a, n, 16);
    if (!work || !px || agent_png_finish(dec, work, (size_t)work_n, px, n))
        return NULL;
    return px;
}

static void red(u32 x, u32 y, u8 out[4]) {
    (void)x;
    (void)y;
    out[0] = 255;
    out[1] = out[2] = 0;
    out[3] = 255;
}

static void checker(u32 x, u32 y, u8 out[4]) {
    u8 v = (x + y) % 2 ? 255 : 0;
    out[0] = out[1] = out[2] = v;
    out[3] = 255;
}

static void red_or_clear(u32 x, u32 y, u8 out[4]) {
    (void)y;
    b8 on = x % 2 == 0;
    out[0] = on ? 255 : 0;
    out[1] = out[2] = 0;
    out[3] = on ? 255 : 0;
}

static void ramps(u32 x, u32 y, u8 out[4]) {
    for (u32 c = 0; c < 3; c++) {
        u32 v = 0;
        for (u32 k = 0; k <= x; k++) v += (3 * k + c) * 7 + y * 3;
        out[c] = (u8)v;
    }
    out[3] = 255;
}

static void thumb_size_keeps_the_aspect(void) {
    u32 w, h;
    thumb_size(2000, 1000, 960, 480, &w, &h);
    CHECK(w == 960 && h == 480);
    thumb_size(100, 2000, 1000, 480, &w, &h);
    CHECK(w == 24 && h == 480);
    thumb_size(300, 150, 960, 480, &w, &h);
    CHECK(w == 300 && h == 150);
    thumb_size(8000, 1, 10, 10, &w, &h);
    CHECK(w == 10 && h == 1);
}

static void thumb_leaves_a_fitting_png_alone(void) {
    WITH_ARENA(a, 1 << 20);
    Str png = stored_rgba_png(&a, 40, 20, red);
    Str out = {0};
    u32 w = 0, h = 0;
    CHECK(png.n > 0);
    CHECK(thumb_png(&a, png, 40, 20, &out, &w, &h) == THUMB_FITS);
    CHECK(out.n == 0);
}

static void thumb_scales_a_png_down(void) {
    WITH_ARENA(a, 4 << 20);
    Str png = stored_rgba_png(&a, 400, 200, red);
    Str out = {0};
    u32 w = 0, h = 0;
    CHECK(thumb_png(&a, png, 100, 100, &out, &w, &h) == THUMB_SCALED);
    CHECK(w == 100 && h == 50);
    u32 pw = 0, ph = 0;
    u8 *px = png_pixels(&a, out, &pw, &ph);
    CHECK(px != NULL && pw == 100 && ph == 50);
    b8 all_red = px != NULL;
    for (size_t i = 0; px && i < (size_t)pw * ph; i++)
        all_red &= px[i * 4] == 255 && px[i * 4 + 1] == 0 && px[i * 4 + 2] == 0
                   && px[i * 4 + 3] == 255;
    CHECK(all_red);
    CHECK(out.n > 33 && (u8)out.p[25] == 2);
}

static void thumb_averages_each_box(void) {
    WITH_ARENA(a, 1 << 20);
    Str png = stored_rgba_png(&a, 8, 8, checker);
    Str out = {0};
    u32 w = 0, h = 0;
    CHECK(thumb_png(&a, png, 4, 4, &out, &w, &h) == THUMB_SCALED);
    u32 pw = 0, ph = 0;
    u8 *px = png_pixels(&a, out, &pw, &ph);
    CHECK(px != NULL && pw == 4 && ph == 4);
    b8 grey = px != NULL;
    for (size_t i = 0; px && i < 16; i++)
        grey &= px[i * 4] == 128 && px[i * 4 + 3] == 255;
    CHECK(grey);
}

static void thumb_output_decodes_when_nothing_repeats(void) {
    WITH_ARENA(a, 1 << 20);
    Str png = stored_rgba_png(&a, 40, 30, ramps);
    Str out = {0};
    u32 w = 0, h = 0;
    CHECK(thumb_png(&a, png, 8, 6, &out, &w, &h) == THUMB_SCALED);
    u32 pw = 0, ph = 0;
    CHECK(png_pixels(&a, out, &pw, &ph) != NULL && pw == 8 && ph == 6);
}

static void thumb_averages_over_premultiplied_alpha(void) {
    WITH_ARENA(a, 1 << 20);
    Str png = stored_rgba_png(&a, 8, 2, red_or_clear);
    Str out = {0};
    u32 w = 0, h = 0;
    CHECK(thumb_png(&a, png, 4, 1, &out, &w, &h) == THUMB_SCALED);
    CHECK(out.n > 33 && (u8)out.p[25] == 6);
    AgentPng *dec = arena_alloc(&a, agent_png_size(), 16);
    u64 work_n = 0;
    u32 pw = 0, ph = 0;
    CHECK(dec && !agent_png_begin(dec, out.p, out.n, &pw, &ph, &work_n));
    u8 *work = arena_alloc(&a, (size_t)work_n + 1, 16);
    u8 px[4 * 4 * 1];
    CHECK(work && !agent_png_finish(dec, work, (size_t)work_n, px, sizeof px));
    for (size_t i = 0; i < 4; i++) {
        CHECK(px[i * 4 + 3] == 128);
        CHECK(px[i * 4] == 128 && px[i * 4 + 1] == 0);
    }
}

static void thumb_refuses_what_it_cannot_decode(void) {
    WITH_ARENA(a, 1 << 20);
    Str out = {0};
    u32 w = 0, h = 0;
    CHECK(thumb_png(&a, STR("not a png"), 10, 10, &out, &w, &h) == THUMB_BAD);
    Str png = stored_rgba_png(&a, 64, 64, red);
    Str cut = {png.p, png.n - 300};
    CHECK(thumb_png(&a, cut, 10, 10, &out, &w, &h) == THUMB_BAD);
    CHECK(thumb_png(&a, png, 0, 10, &out, &w, &h) == THUMB_BAD);
}

static void thumb_refuses_too_many_pixels(void) {
    WITH_ARENA(a, 1 << 20);
    u8 ihdr[13] = {0, 0, 0, 0, 0, 0, 0, 0, 8, 6, 0, 0, 0};
    be32_put(ihdr, 5000);
    be32_put(ihdr + 4, 4000);
    u8 file[64];
    memcpy(file, "\x89PNG\r\n\x1a\n", 8);
    u8 *end = chunk_put(file + 8, "IHDR", ihdr, sizeof ihdr);
    end = chunk_put(end, "IDAT", NULL, 0);
    end = chunk_put(end, "IEND", NULL, 0);
    Str png = {(const char *)file, (size_t)(end - file)};
    Str out = {0};
    u32 w = 0, h = 0;
    CHECK(thumb_png(&a, png, 100, 100, &out, &w, &h) == THUMB_TOO_BIG);
}

static void thumb_checks_room_before_taking_it(void) {
    WITH_ARENA(big, 4 << 20);
    Str png = stored_rgba_png(&big, 400, 200, red);
    static alignas(64) u8 mem[256 << 10];
    Arena a;
    arena_init(&a, mem, sizeof mem);
    Str out = {0};
    u32 w = 0, h = 0;
    CHECK(thumb_png(&a, png, 100, 100, &out, &w, &h) == THUMB_NO_ROOM);
    CHECK(arena_used(&a) <= agent_png_size() + 16);
    Arena tiny;
    arena_init(&tiny, mem, 64);
    CHECK(thumb_png(&tiny, png, 100, 100, &out, &w, &h) == THUMB_NO_ROOM);
    CHECK(arena_used(&tiny) == 0);
}

static void thumb_survives_every_short_arena(void) {
    WITH_ARENA(big, 1 << 20);
    Str png = stored_rgba_png(&big, 64, 32, checker);
    static alignas(64) u8 mem[1 << 20];
    b8 scaled = false;
    for (size_t cap = 0; cap <= sizeof mem && !scaled; cap += 4096) {
        Arena a;
        arena_init(&a, mem, cap);
        Str out = {0};
        u32 w = 0, h = 0;
        ThumbStatus st = thumb_png(&a, png, 16, 16, &out, &w, &h);
        CHECK(st == THUMB_SCALED || st == THUMB_NO_ROOM);
        CHECK(arena_used(&a) <= cap);
        scaled = st == THUMB_SCALED;
    }
    CHECK(scaled);
}

/* ---- config paths ------------------------------------------------------ */

typedef struct {
    const char *name;
    b8 set;
    char value[512];
} SavedEnv;

static void env_save(SavedEnv *e, const char *name) {
    const char *v = getenv(name);
    e->name = name;
    e->set = v && strlen(v) < sizeof e->value;
    if (e->set) memcpy(e->value, v, strlen(v) + 1);
}

static void env_restore(const SavedEnv *e) {
    if (e->set)
        setenv(e->name, e->value, 1);
    else
        unsetenv(e->name);
}

static void config_files_keep_the_user_file_past_many_system_dirs(void) {
    WITH_ARENA(a, 1 << 16);
    SavedEnv dirs, home;
    env_save(&dirs, "XDG_CONFIG_DIRS");
    env_save(&home, "XDG_CONFIG_HOME");
    setenv("XDG_CONFIG_DIRS", "/s1:/s2:/s3:/s4:/s5:/s6:/s7:/s8:/s9", 1);
    setenv("XDG_CONFIG_HOME", "/user", 1);

    Str files[AGENT_MAX_CONFIG_FILES];
    size_t n = paths_config_files(STR("config.toml"), &a, files,
                                  AGENT_MAX_CONFIG_FILES);
    CHECK(n == AGENT_MAX_CONFIG_FILES);
    CHECK(n && str_eq(files[n - 1], STR("/user/" AGENT_NAME "/config.toml")));
    CHECK(n && str_eq(files[n - 2], STR("/s1/" AGENT_NAME "/config.toml")));
    CHECK(str_eq(files[0], STR("/s7/" AGENT_NAME "/config.toml")));

    n = paths_config_files(STR("config.toml"), &a, files, 1);
    CHECK(n == 1);
    CHECK(n && str_eq(files[0], STR("/user/" AGENT_NAME "/config.toml")));

    setenv("XDG_CONFIG_DIRS", "/s1:/s2", 1);
    n = paths_config_files(STR("config.toml"), &a, files,
                           AGENT_MAX_CONFIG_FILES);
    CHECK(n == 3);
    CHECK(str_eq(files[0], STR("/s2/" AGENT_NAME "/config.toml")));
    CHECK(n == 3 && str_eq(files[2], STR("/user/" AGENT_NAME "/config.toml")));

    env_restore(&dirs);
    env_restore(&home);
}

/* ---- passages ---------------------------------------------------------- */

static b8 query_has(const PassageQuery *q, const char *term, b8 phrase) {
    for (size_t i = 0; i < q->n; i++)
        if (q->phrase[i] == phrase && str_eq(passage_term(q, i), str_c(term)))
            return true;
    return false;
}

static Str passages_for(Arena *a, const char *body, const char *query,
                        size_t budget, PassageReport *report) {
    static PassageQuery q;
    passage_query(str_c(query), &q);
    Buf b;
    buf_init(&b, a, 256);
    b8 ok = passage_write(str_c(body), &q, budget, a, &b, report);
    CHECK(ok);
    Str out = buf_finish(&b);
    CHECK(out.n <= budget);
    return out;
}

static b8 text_has(Str s, const char *needle) {
    size_t n = strlen(needle);
    for (size_t i = 0; n <= s.n && i <= s.n - n; i++)
        if (!memcmp(s.p + i, needle, n)) return true;
    return false;
}

static void passage_query_drops_operators_and_keeps_phrases(void) {
    static PassageQuery q;
    passage_query(STR("site:example.com \"Exact  Phrase\" -excluded OR the "
                      "Timeout timeout intitle:x config:value std::vector"),
                  &q);
    CHECK(q.n == 8);
    CHECK(query_has(&q, "exact phrase", true));
    CHECK(query_has(&q, "exact", false) && query_has(&q, "phrase", false));
    CHECK(query_has(&q, "timeout", false));
    CHECK(query_has(&q, "config", false) && query_has(&q, "value", false));
    CHECK(query_has(&q, "std", false) && query_has(&q, "vector", false));
    CHECK(!query_has(&q, "excluded", false) && !query_has(&q, "site", false));
    CHECK(!query_has(&q, "or", false) && !query_has(&q, "the", false));
    CHECK(!query_has(&q, "x", false) && !query_has(&q, "example", false));

    passage_query(STR("a1 a2 a3 a4 a5 a6 a7 a8 a9 a10 a11 a12 a13 a14 a15 "
                      "a16 a17 a18 a19 a20"),
                  &q);
    CHECK(q.n == AGENT_PASSAGE_TERMS);
    CHECK(query_has(&q, "a16", false) && !query_has(&q, "a17", false));

    passage_query(STR("the of -x site:y"), &q);
    CHECK(q.n == 0);
}

static void passage_heading_match_outranks_the_body(void) {
    WITH_ARENA(a, 1u << 20);
    PassageReport r;
    Str out = passages_for(&a,
                           "# Intro\n\nGeneral timeout words, timeout.\n\n"
                           "# Timeout settings\n\nThe timeout is set here.\n",
                           "timeout", 100, &r);
    CHECK(r.matched == 2 && r.shown == 1);
    CHECK(text_has(out, "[lines 5-7, under \"Timeout settings\"]\n"));
    CHECK(!text_has(out, "General words"));
}

static void passage_phrase_hit_outranks_scattered_words(void) {
    WITH_ARENA(a, 1u << 20);
    PassageReport r;
    Str out = passages_for(&a,
                           "# One\nreset the connection, reset it, connection "
                           "pool reset, connection again\n"
                           "# Two\na connection reset happened\n",
                           "\"connection reset\"", 90, &r);
    CHECK(r.matched == 2 && r.shown == 1);
    CHECK(text_has(out, "a connection reset happened"));
    CHECK(!text_has(out, "pool"));
}

static void passage_labels_carry_line_ranges(void) {
    WITH_ARENA(a, 1u << 20);
    PassageReport r;
    Str out = passages_for(&a,
                           "plain start\n\n# First\n\nnothing\n\n## Second\n"
                           "needle one\nneedle two\n\n# Third\nmore\n",
                           "needle", 4096, &r);
    CHECK(r.matched == 1 && r.shown == 1);
    CHECK(str_eq(out, STR("[lines 7-9, under \"Second\"]\n"
                          "## Second\nneedle one\nneedle two\n")));

    out = passages_for(&a, "first needle\n\nsecond\n", "needle", 4096, &r);
    CHECK(str_eq(out, STR("[lines 1-3]\nfirst needle\n\nsecond\n")));
}

static void passage_neighbours_merge_into_one_range(void) {
    WITH_ARENA(a, 1u << 20);
    PassageReport r;
    Str out = passages_for(&a, "# A\nneedle a\n# B\nneedle b\n# C\nnothing\n",
                           "needle", 4096, &r);
    CHECK(r.matched == 2 && r.shown == 2);
    CHECK(str_eq(out, STR("[lines 1-4, under \"A\"]\n# A\nneedle a\n\n"
                          "# B\nneedle b\n")));
}

static void passage_output_stays_within_the_budget(void) {
    WITH_ARENA(a, 4u << 20);
    Buf body;
    buf_init(&body, &a, 1u << 16);
    for (i32 i = 0; i < 200; i++)
        buf_putf(&body,
                 "%s# Part %d\n\nneedle %d and some filler words "
                 "that pad the passage out a little\n\n",
                 i % 7 ? "" : "```\n# fenced\n```\n\n", i, i);
    Str text = buf_finish(&body);
    CHECK(buf_ok(&body));
    char z[1u << 16];
    CHECK(text.n < sizeof z);
    memcpy(z, text.p, text.n);
    z[text.n] = '\0';
    for (size_t budget = 0; budget < 3000; budget += 37) {
        size_t mark = arena_used(&a);
        PassageReport r;
        passages_for(&a, z, "needle \"some filler\"", budget, &r);
        CHECK(r.matched == 200);
        a.off = mark;
    }
}

static void passage_handles_empty_flat_and_long_bodies(void) {
    WITH_ARENA(a, 1u << 20);
    PassageReport r;
    Str out = passages_for(&a, "", "needle", 4096, &r);
    CHECK(out.n == 0 && r.matched == 0 && r.shown == 0);

    out = passages_for(&a, "no headings here\n\nbut a needle here\n", "needle",
                       4096, &r);
    CHECK(r.shown == 1 && text_has(out, "[lines 1-3]\n"));
    CHECK(!text_has(out, "under"));

    char line[2100];
    memset(line, 'x', sizeof line - 1);
    memcpy(line, "needle ", 7);
    line[sizeof line - 1] = '\0';
    out = passages_for(&a, line, "needle", 500, &r);
    CHECK(r.matched == 1 && r.shown == 1);
    CHECK(text_has(out, "[line 1, clipped]\nneedle xxx"));
    CHECK(out.n <= 500 && out.n > 400);

    out = passages_for(&a, line, "needle", 20, &r);
    CHECK(r.matched == 1 && r.shown == 0 && out.n == 0);
}

static void passage_keeps_invalid_utf8(void) {
    WITH_ARENA(a, 1u << 20);
    PassageReport r;
    Str out = passages_for(&a, "# H\n\nbad \xff\xfe bytes needle\n", "needle",
                           4096, &r);
    CHECK(text_has(out, "bad \xff\xfe bytes needle\n"));
}

static void passage_fences_hide_fake_headings(void) {
    WITH_ARENA(a, 1u << 20);
    PassageReport r;
    const char *body = "```\n# not a heading\nneedle in code\n```\n\n"
                       "# Real\n\ntext\n";
    Str out = passages_for(&a, body, "needle", 4096, &r);
    CHECK(text_has(out, "[lines 1-4]\n"));
    Buf b;
    buf_init(&b, &a, 256);
    CHECK(passage_outline(str_c(body), 1024, &b) == 1);
    CHECK(str_eq(buf_finish(&b), STR("6: # Real\n")));

    buf_init(&b, &a, 256);
    CHECK(passage_outline(STR("#hashtag\nplain\n"), 1024, &b) == 0);
    CHECK(buf_finish(&b).n == 0);
}

static void passage_outline_prefers_top_levels(void) {
    WITH_ARENA(a, 1u << 20);
    Buf body;
    buf_init(&body, &a, 4096);
    for (i32 i = 1; i <= 20; i++)
        buf_putf(&body, "## Section %d\ntext\n#### Detail %d\ntext\n", i, i);
    Str text = buf_finish(&body);
    Buf b;
    buf_init(&b, &a, 256);
    CHECK(passage_outline(text, 1024, &b) == 20);
    Str out = buf_finish(&b);
    CHECK(out.n <= 1024);
    CHECK(text_has(out, "1: ## Section 1\n") && !text_has(out, "Detail"));
    CHECK(text_has(out, "[20 more headings]\n"));

    buf_init(&b, &a, 256);
    size_t written = passage_outline(text, 200, &b);
    out = buf_finish(&b);
    CHECK(written > 0 && written < 20 && out.n <= 200);
}

/* ---- child processes --------------------------------------------------- */

static void child_close_fds_reaches_past_the_fallback_cap(void) {
    enum { LOW_FD = 100, HIGH_FD = 65536 + 8 };
    struct rlimit saved;
    if (getrlimit(RLIMIT_NOFILE, &saved) != 0) {
        CHECK(!"getrlimit");
        return;
    }
    if (saved.rlim_max != RLIM_INFINITY && saved.rlim_max <= (rlim_t)HIGH_FD) {
        printf("  %s: skipped, the descriptor limit is below %d\n", g_case,
               HIGH_FD + 1);
        return;
    }
    struct rlimit raised = saved;
    if (raised.rlim_cur != RLIM_INFINITY && raised.rlim_cur <= (rlim_t)HIGH_FD)
        raised.rlim_cur = (rlim_t)HIGH_FD + 1;
    if (setrlimit(RLIMIT_NOFILE, &raised) != 0) {
        CHECK(!"setrlimit");
        return;
    }
    int null_fd = open("/dev/null", O_RDONLY);
    b8 low_placed = null_fd >= 0 && dup2(null_fd, LOW_FD) == LOW_FD;
    b8 high_placed = null_fd >= 0 && dup2(null_fd, HIGH_FD) == HIGH_FD;
    CHECK(low_placed && high_placed);
    if (low_placed && high_placed) {
        pid_t pid = fork();
        CHECK(pid >= 0);
        if (pid == 0) {
            child_close_fds(3);
            b8 closed =
                fcntl(LOW_FD, F_GETFD) == -1 && fcntl(HIGH_FD, F_GETFD) == -1;
            _exit(closed ? 0 : 1);
        }
        if (pid > 0) {
            int status = 0;
            CHECK(waitpid(pid, &status, 0) == pid && WIFEXITED(status)
                  && WEXITSTATUS(status) == 0);
        }
    }
    if (high_placed) close(HIGH_FD);
    if (low_placed) close(LOW_FD);
    if (null_fd >= 0) close(null_fd);
    CHECK(setrlimit(RLIMIT_NOFILE, &saved) == 0);
}

/* ---- PDF text ---------------------------------------------------------- */

static alignas(64) u8 g_pdf_mem[1u << 24];

typedef struct {
    Buf b;
    size_t off[16];
    u32 n;
} PdfDoc;

static void pdoc_begin(PdfDoc *d, Arena *a) {
    buf_init(&d->b, a, 8192);
    buf_puts(&d->b, STR("%PDF-1.4\n"));
    d->n = 0;
}

static void pdoc_obj(PdfDoc *d, const char *body) {
    if (d->n + 1 >= 16) return;
    d->off[++d->n] = d->b.n;
    buf_putf(&d->b, "%u 0 obj\n%s\nendobj\n", d->n, body);
}

static void pdoc_stream(PdfDoc *d, const char *dict, Str data) {
    if (d->n + 1 >= 16) return;
    d->off[++d->n] = d->b.n;
    buf_putf(&d->b, "%u 0 obj\n<< %s /Length %zu >>\nstream\n", d->n, dict,
             data.n);
    buf_put(&d->b, data.p, data.n);
    buf_puts(&d->b, STR("\nendstream\nendobj\n"));
}

static Str pdoc_end(PdfDoc *d, const char *trailer) {
    size_t xref = d->b.n;
    buf_putf(&d->b, "xref\n0 %u\n0000000000 65535 f \n", d->n + 1);
    for (u32 i = 1; i <= d->n; i++)
        buf_putf(&d->b, "%010zu 00000 n \n", d->off[i]);
    buf_putf(
        &d->b,
        "trailer\n<< /Size %u /Root 1 0 R %s >>\nstartxref\n%zu\n%%%%EOF\n",
        d->n + 1, trailer, xref);
    return (Str){d->b.p, d->b.n};
}

static void pdoc_page(PdfDoc *d, const char *font, Str content) {
    pdoc_obj(d, "<< /Type /Catalog /Pages 2 0 R >>");
    pdoc_obj(d, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdoc_obj(d, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
                "/Resources << /Font << /F1 5 0 R >> >> /Contents 4 0 R >>");
    pdoc_stream(d, "", content);
    pdoc_obj(d, font);
}

static Str pdf_simple(Arena *a, const char *font, const char *content) {
    PdfDoc d;
    pdoc_begin(&d, a);
    pdoc_page(&d, font, str_c(content));
    return pdoc_end(&d, "");
}

#define HELVETICA                                                    \
    "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding " \
    "/WinAnsiEncoding >>"

static Str pdf_run(Str pdf, b8 *ok, PdfStats *stats, char *err,
                   size_t err_cap) {
    Arena a;
    arena_init(&a, g_pdf_mem, sizeof g_pdf_mem);
    Buf out;
    buf_init(&out, &a, 4096);
    err[0] = '\0';
    *ok = pdf_text(pdf, &a, &out, stats, err, err_cap) && buf_ok(&out);
    return (Str){out.p, out.n};
}

static Str pdf_page_text(Str pdf) {
    b8 ok;
    PdfStats stats;
    char err[256];
    Str text = pdf_run(pdf, &ok, &stats, err, sizeof err);
    if (!ok) printf("  pdf_text failed: %s\n", err);
    return ok ? text : (Str){0};
}

static b8 pdf_has(Str text, const char *needle) {
    return pdf_find(text, 0, str_c(needle)) != PDF_NOT_FOUND;
}

static Str pdf_zlib_stored(Arena *a, Str raw) {
    u8 *z = arena_alloc(a, raw.n + 11, 1);
    if (!z || raw.n > 65535) return (Str){0};
    u32 s1 = 1, s2 = 0;
    for (size_t i = 0; i < raw.n; i++) {
        s1 = (s1 + (u8)raw.p[i]) % 65521;
        s2 = (s2 + s1) % 65521;
    }
    u8 *p = z;
    *p++ = 0x78;
    *p++ = 0x01;
    *p++ = 1;
    *p++ = (u8)raw.n;
    *p++ = (u8)(raw.n >> 8);
    *p++ = (u8)~raw.n;
    *p++ = (u8)(~raw.n >> 8);
    memcpy(p, raw.p, raw.n);
    p = be32_put(p + raw.n, s2 << 16 | s1);
    return (Str){(const char *)z, (size_t)(p - z)};
}

static Str pdf_hex_encode(Arena *a, Str raw) {
    Buf b;
    buf_init(&b, a, raw.n * 2 + 2);
    for (size_t i = 0; i < raw.n; i++) buf_putf(&b, "%02x", (u8)raw.p[i]);
    buf_putc(&b, '>');
    return (Str){b.p, b.n};
}

static Str pdf_a85_encode(Arena *a, Str raw) {
    Buf b;
    buf_init(&b, a, raw.n * 2 + 8);
    for (size_t i = 0; i < raw.n; i += 4) {
        size_t take = raw.n - i < 4 ? raw.n - i : 4;
        u32 v = 0;
        for (size_t k = 0; k < 4; k++)
            v = v << 8 | (k < take ? (u8)raw.p[i + k] : 0u);
        if (!v && take == 4) {
            buf_putc(&b, 'z');
            continue;
        }
        char group[5];
        for (i32 k = 4; k >= 0; k--) {
            group[k] = (char)('!' + v % 85);
            v /= 85;
        }
        buf_put(&b, group, take + 1);
    }
    buf_puts(&b, STR("~>"));
    return (Str){b.p, b.n};
}

static Str pdf_lzw_encode(Arena *a, Str raw) {
    Buf b;
    buf_init(&b, a, raw.n * 2 + 8);
    u32 acc = 0, have = 0;
    for (size_t i = 0; i <= raw.n + 1; i++) {
        u32 code = i == 0 ? 256 : i <= raw.n ? (u8)raw.p[i - 1] : 257;
        acc = acc << 9 | code;
        have += 9;
        while (have >= 8) {
            buf_putc(&b, (char)(acc >> (have - 8)));
            have -= 8;
        }
    }
    if (have) buf_putc(&b, (char)(acc << (8 - have)));
    return (Str){b.p, b.n};
}

static Str pdf_rle_encode(Arena *a, Str raw) {
    Buf b;
    buf_init(&b, a, raw.n * 2 + 8);
    buf_putc(&b, (char)(257 - 3));
    buf_putc(&b, ' ');
    for (size_t i = 0; i < raw.n; i += 100) {
        size_t take = raw.n - i < 100 ? raw.n - i : 100;
        buf_putc(&b, (char)(take - 1));
        buf_put(&b, raw.p + i, take);
    }
    buf_putc(&b, (char)128);
    return (Str){b.p, b.n};
}

static b8 pdf_utf8_valid(Str s) {
    for (size_t i = 0; i < s.n;) {
        u8 c = (u8)s.p[i];
        size_t len = c < 0x80         ? 1
                     : (c >> 5) == 6  ? 2
                     : (c >> 4) == 14 ? 3
                     : (c >> 3) == 30 ? 4
                                      : 0;
        if (!len || len > s.n - i) return false;
        for (size_t k = 1; k < len; k++)
            if (((u8)s.p[i + k] & 0xC0) != 0x80) return false;
        i += len;
    }
    return true;
}

static void pdf_places_lines_and_spaces(void) {
    WITH_ARENA(a, 1u << 16);
    Str pdf = pdf_simple(&a, HELVETICA,
                         "BT /F1 10 Tf 72 700 Td (Hello,) Tj ( world) Tj "
                         "0 -14 Td [(Next)-300(line)-20(s)] TJ "
                         "0 -40 Td (Far) Tj ET");
    CHECK(str_eq(pdf_page_text(pdf), STR("--- page 1 of 1 ---\nHello, world\n"
                                         "Next lines\n\nFar\n")));
}

static void pdf_numbers_each_page(void) {
    WITH_ARENA(a, 1u << 16);
    PdfDoc d;
    pdoc_begin(&d, &a);
    pdoc_obj(&d, "<< /Type /Catalog /Pages 2 0 R >>");
    pdoc_obj(&d, "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 "
                 "/Resources << /Font << /F1 5 0 R >> >> >>");
    pdoc_obj(&d, "<< /Type /Page /Parent 2 0 R /Contents 6 0 R >>");
    pdoc_obj(&d, "<< /Type /Page /Parent 2 0 R /Contents [7 0 R 8 0 R] >>");
    pdoc_obj(&d, HELVETICA);
    pdoc_stream(&d, "", STR("BT /F1 10 Tf 72 700 Td (One) Tj ET"));
    pdoc_stream(&d, "", STR("BT /F1 10 Tf 72 700 Td"));
    pdoc_stream(&d, "", STR("(Two) Tj ET"));
    Str text = pdf_page_text(pdoc_end(&d, ""));
    CHECK(str_eq(text, STR("--- page 1 of 2 ---\nOne\n\n"
                           "--- page 2 of 2 ---\nTwo\n")));
}

static void pdf_decodes_each_filter(void) {
    WITH_ARENA(a, 1u << 18);
    Str content = STR("BT /F1 10 Tf 72 700 Td (Filtered text) Tj ET");
    struct {
        const char *dict;
        Str data;
    } cases[] = {
        {"/Filter /FlateDecode", pdf_zlib_stored(&a, content)},
        {"/Filter [/ASCIIHexDecode /FlateDecode]",
         pdf_hex_encode(&a, pdf_zlib_stored(&a, content))},
        {"/Filter /ASCII85Decode", pdf_a85_encode(&a, content)},
        {"/Filter /LZWDecode", pdf_lzw_encode(&a, content)},
        {"/Filter /RunLengthDecode", pdf_rle_encode(&a, content)},
        {"/Filter [/AHx /A85]",
         pdf_hex_encode(&a, pdf_a85_encode(&a, content))},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        PdfDoc d;
        pdoc_begin(&d, &a);
        pdoc_obj(&d, "<< /Type /Catalog /Pages 2 0 R >>");
        pdoc_obj(&d, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
        pdoc_obj(&d,
                 "<< /Type /Page /Parent 2 0 R "
                 "/Resources << /Font << /F1 5 0 R >> >> /Contents 4 0 R >>");
        pdoc_stream(&d, cases[i].dict, cases[i].data);
        pdoc_obj(&d, HELVETICA);
        Str text = pdf_page_text(pdoc_end(&d, ""));
        if (!pdf_has(text, "Filtered text")) printf("  filter case %zu\n", i);
        CHECK(pdf_has(text, "Filtered text"));
    }
}

static void pdf_reads_xref_and_object_streams(void) {
    WITH_ARENA(a, 1u << 18);
    Buf f;
    buf_init(&f, &a, 8192);
    buf_puts(&f, STR("%PDF-1.5\n"));
    size_t off3 = f.n;
    buf_puts(&f, STR("3 0 obj\n<< /Type /Page /Parent 2 0 R /Resources "
                     "<< /Font << /F1 5 0 R >> >> /Contents 4 0 R >>\n"
                     "endobj\n"));
    size_t off4 = f.n;
    Str content = STR("BT /F1 10 Tf 72 700 Td (From streams) Tj ET");
    buf_putf(&f, "4 0 obj\n<< /Length %zu >>\nstream\n", content.n);
    buf_puts(&f, content);
    buf_puts(&f, STR("\nendstream\nendobj\n"));
    const char *o1 = "<< /Type /Catalog /Pages 2 0 R >>";
    const char *o2 = "<< /Type /Pages /Kids [3 0 R] /Count 1 >>";
    char head[64];
    i32 head_n = snprintf(head, sizeof head, "1 0 2 %zu 5 %zu ", strlen(o1) + 1,
                          strlen(o1) + strlen(o2) + 2);
    size_t off6 = f.n;
    Buf body;
    buf_init(&body, &a, 512);
    buf_putf(&body, "%s%s\n%s\n%s", head, o1, o2, HELVETICA);
    Str packed = pdf_zlib_stored(&a, (Str){body.p, body.n});
    buf_putf(&f,
             "6 0 obj\n<< /Type /ObjStm /N 3 /First %d /Filter /FlateDecode "
             "/Length %zu >>\nstream\n",
             head_n, packed.n);
    buf_puts(&f, packed);
    buf_puts(&f, STR("\nendstream\nendobj\n"));
    size_t off7 = f.n;
    u8 rows[8][4] = {{0, 0, 0, 0},
                     {2, 0, 6, 0},
                     {2, 0, 6, 1},
                     {1, (u8)(off3 >> 8), (u8)off3, 0},
                     {1, (u8)(off4 >> 8), (u8)off4, 0},
                     {2, 0, 6, 2},
                     {1, (u8)(off6 >> 8), (u8)off6, 0},
                     {1, (u8)(off7 >> 8), (u8)off7, 0}};
    u8 up[8 * 5];
    for (u32 r = 0; r < 8; r++) {
        up[r * 5] = 2;
        for (u32 c = 0; c < 4; c++)
            up[r * 5 + 1 + c] = (u8)(rows[r][c] - (r ? rows[r - 1][c] : 0));
    }
    Str xref = pdf_zlib_stored(&a, (Str){(const char *)up, sizeof up});
    buf_putf(&f,
             "7 0 obj\n<< /Type /XRef /Size 8 /W [1 2 1] /Root 1 0 R "
             "/Filter /FlateDecode /DecodeParms << /Predictor 12 /Columns 4 "
             ">> /Length %zu >>\nstream\n",
             xref.n);
    buf_puts(&f, xref);
    buf_putf(&f, "\nendstream\nendobj\nstartxref\n%zu\n%%%%EOF\n", off7);
    CHECK(off7 < 65536);
    Str text = pdf_page_text((Str){f.p, f.n});
    CHECK(pdf_has(text, "From streams"));
}

static void pdf_rebuilds_a_broken_xref(void) {
    WITH_ARENA(a, 1u << 16);
    Str pdf =
        pdf_simple(&a, HELVETICA, "BT /F1 10 Tf 72 700 Td (Recovered) Tj ET");
    char *p = (char *)pdf.p;
    size_t xref = pdf_find(pdf, 0, STR("xref\n0 6\n"));
    CHECK(xref != PDF_NOT_FOUND);
    for (size_t i = xref + 9; i < pdf.n && memcmp(p + i, "trailer", 7); i++)
        if (p[i] >= '1' && p[i] <= '9') p[i] = '7';
    CHECK(pdf_has(pdf_page_text(pdf), "Recovered"));
    size_t start = pdf_find(pdf, 0, STR("startxref"));
    CHECK(start != PDF_NOT_FOUND);
    memcpy(p + start, "startxyz!", 9);
    CHECK(pdf_has(pdf_page_text(pdf), "Recovered"));
}

static void pdf_maps_type0_through_tounicode(void) {
    WITH_ARENA(a, 1u << 16);
    PdfDoc d;
    pdoc_begin(&d, &a);
    pdoc_page(&d,
              "<< /Type /Font /Subtype /Type0 /BaseFont /X /Encoding "
              "/Identity-H /DescendantFonts [<< /Type /Font /Subtype "
              "/CIDFontType2 /DW 500 >>] /ToUnicode 6 0 R >>",
              STR("BT /F1 10 Tf 72 700 Td "
                  "<0001 0003 0010 0011 0012 0020 0021 0099> Tj ET"));
    pdoc_stream(&d, "",
                STR("begincmap 1 begincodespacerange <0000> <FFFF> "
                    "endcodespacerange 2 beginbfchar <0001> <0048> "
                    "<0003> <00660069> endbfchar 2 beginbfrange "
                    "<0010> <0012> <0061> <0020> <0021> [<0041> <0042>] "
                    "endbfrange endcmap"));
    b8 ok;
    PdfStats stats;
    char err[256];
    Str text = pdf_run(pdoc_end(&d, ""), &ok, &stats, err, sizeof err);
    CHECK(ok);
    CHECK(pdf_has(text, "HfiabcAB\xEF\xBF\xBD\n"));
    CHECK(stats.unmapped == 1);
}

static void pdf_maps_differences_and_glyph_names(void) {
    WITH_ARENA(a, 1u << 16);
    Str pdf = pdf_simple(
        &a,
        "<< /Type /Font /Subtype /Type1 /BaseFont /Custom /Encoding "
        "<< /BaseEncoding /WinAnsiEncoding /Differences [65 /alpha /uni03B2 "
        "/f_i /g123 /parenleftbig] >> >>",
        "BT /F1 10 Tf 72 700 Td (ABCDEa) Tj ET");
    CHECK(pdf_has(pdf_page_text(pdf), "\xCE\xB1\xCE\xB2"
                                      "fi\xEF\xBF\xBD(a\n"));
}

static void pdf_composes_an_accent_over_a_letter(void) {
    WITH_ARENA(a, 1u << 16);
    Str pdf = pdf_simple(&a,
                         "<< /Type /Font /Subtype /Type1 /BaseFont "
                         "/Times-Roman /Encoding /WinAnsiEncoding >>",
                         "BT /F1 10 Tf 1 0 0 1 100 700 Tm (Appliqu) Tj "
                         "1 0 0 1 132.78 700 Tm (\\264) Tj "
                         "1 0 0 1 132.78 700 Tm (e) Tj ET");
    CHECK(pdf_has(pdf_page_text(pdf), "Appliqu\xC3\xA9\n"));
}

static Str pdf_hex_bytes(Arena *a, const char *hex) {
    Str raw = str_c(hex);
    return pdf_str_decode(a, raw, true);
}

#define PDF_FIXTURE_O \
    "566fa873ee33c797cd3b904fdadf814afa34df9a38f6ed41b984e2c6da2aa6f5"
#define PDF_FIXTURE_U \
    "6a377f14504be9f1aba99e13933760ac00000000000000000000000000000000"

/* Encrypted with an empty user password by an independent writer, and
 * checked against poppler's pdftotext. */
static Str pdf_encrypted(Arena *a, b8 aes, const char *u) {
    Str stream =
        aes ? pdf_hex_bytes(a,
                            "6465666768696a6b6c6d6e6f70717273dc1518fe806ebf59"
                            "f17bd7f665acb5e04e7600a2f8bc76325b646a726adffaec"
                            "7b7303c5e5a77653ccc73ea59a012c027eebcd6a7fd8ba3d"
                            "a37828ad67b32420")
            : pdf_hex_bytes(a,
                            "40d5f4040e631048d46f5bf002b904ad5652b8f122de3a65"
                            "dfc5960f0987398d23796626174a08e9f734e03ea85ec940"
                            "b990a93da7");
    PdfDoc d;
    pdoc_begin(&d, a);
    pdoc_obj(&d, "<< /Type /Catalog /Pages 2 0 R >>");
    pdoc_obj(&d, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pdoc_obj(&d, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
                 "/Resources << /Font << /F1 5 0 R >> >> /Contents 4 0 R >>");
    pdoc_stream(&d, "/Filter /FlateDecode", stream);
    pdoc_obj(&d, HELVETICA);
    char dict[512];
    snprintf(dict, sizeof dict,
             "<< /Filter /Standard %s /O <" PDF_FIXTURE_O "> /U <%s> "
             "/P -3904 >>",
             aes ? "/V 4 /R 4 /Length 128 /CF << /StdCF << /CFM /AESV2 "
                   "/AuthEvent /DocOpen /Length 16 >> >> /StmF /StdCF "
                   "/StrF /StdCF"
                 : "/V 2 /R 3 /Length 128",
             u);
    pdoc_obj(&d, dict);
    return pdoc_end(&d, "/Encrypt 6 0 R /ID [<000102030405060708090a0b0c0d0e0f>"
                        " <000102030405060708090a0b0c0d0e0f>]");
}

static void pdf_decrypts_rc4_and_aes(void) {
    WITH_ARENA(a, 1u << 16);
    CHECK(pdf_has(pdf_page_text(pdf_encrypted(&a, false, PDF_FIXTURE_U)),
                  "Secret text 42"));
    CHECK(pdf_has(pdf_page_text(pdf_encrypted(&a, true, PDF_FIXTURE_U)),
                  "Secret text 42"));
}

static void pdf_refuses_a_password(void) {
    WITH_ARENA(a, 1u << 16);
    Str pdf = pdf_encrypted(&a, false,
                            "7a377f14504be9f1aba99e13933760ac0000000000000000"
                            "0000000000000000");
    b8 ok;
    PdfStats stats;
    char err[256];
    pdf_run(pdf, &ok, &stats, err, sizeof err);
    CHECK(!ok);
    CHECK(strstr(err, "password") != NULL);
}

static void pdf_crypto_matches_reference_vectors(void) {
    u8 sum[16];
    Md5 m;
    md5_init(&m);
    md5_update(&m, "abc", 3);
    md5_final(&m, sum);
    static const u8 abc[16] = {0x90, 0x01, 0x50, 0x98, 0x3c, 0xd2, 0x4f, 0xb0,
                               0xd6, 0x96, 0x3f, 0x7d, 0x28, 0xe1, 0x7f, 0x72};
    CHECK(!memcmp(sum, abc, 16));
    u8 key[16], block[16] = {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30,
                             0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a};
    for (u32 i = 0; i < 16; i++) key[i] = (u8)i;
    Aes s;
    aes_init(&s, key, 16);
    aes_decrypt_block(&s, block);
    for (u32 i = 0; i < 16; i++) CHECK(block[i] == (u8)(i * 0x11));
}

static void pdf_reports_pages_without_text(void) {
    WITH_ARENA(a, 1u << 16);
    Str pdf = pdf_simple(&a, HELVETICA, "0 0 m 100 100 l S");
    b8 ok;
    PdfStats stats;
    char err[256];
    Str text = pdf_run(pdf, &ok, &stats, err, sizeof err);
    CHECK(ok);
    CHECK(stats.pages == 1 && stats.pages_with_text == 0);
    CHECK(pdf_has(text, "[no text on this page]"));
}

static void pdf_stops_cycles_and_deep_nesting(void) {
    WITH_ARENA(a, 1u << 18);
    PdfDoc d;
    pdoc_begin(&d, &a);
    pdoc_obj(&d, "<< /Type /Catalog /Pages 2 0 R >>");
    pdoc_obj(&d, "<< /Type /Pages /Kids [2 0 R 3 0 R] /Count 1 >>");
    pdoc_obj(&d, "<< /Type /Page /Parent 2 0 R /Resources << /Font << /F1 5 "
                 "0 R /F2 7 0 R /F3 8 0 R >> /XObject << /X0 6 0 R >> >> "
                 "/Contents 4 0 R >>");
    pdoc_stream(&d, "",
                STR("/X0 Do BT /F2 10 Tf /F3 10 Tf /F1 10 Tf 72 700 Td "
                    "(Still here) Tj ET"));
    pdoc_obj(&d, HELVETICA);
    pdoc_stream(&d,
                "/Type /XObject /Subtype /Form /BBox [0 0 9 9] /Resources "
                "<< /XObject << /X0 6 0 R >> >>",
                STR("q /X0 Do Q"));
    pdoc_obj(&d, "7 0 R");
    char *deep = arena_alloc(&a, 200001, 1);
    CHECK(deep != NULL);
    if (!deep) return;
    memset(deep, '[', 100000);
    memset(deep + 100000, ']', 100000);
    deep[200000] = '\0';
    pdoc_obj(&d, deep);
    CHECK(pdf_has(pdf_page_text(pdoc_end(&d, "")), "Still here"));
}

static void pdf_survives_truncation_and_corruption(void) {
    WITH_ARENA(a, 1u << 18);
    Str inputs[] = {
        pdf_simple(
            &a, HELVETICA,
            "BT /F1 10 Tf 72 700 Td [(A)-300(B)] TJ (\\050x\\051) Tj ET"),
        pdf_encrypted(&a, true, PDF_FIXTURE_U),
    };
    char *copy = arena_alloc(&a, 4096, 1);
    CHECK(copy != NULL);
    if (!copy) return;
    u32 seed = 12345;
    for (size_t k = 0; k < sizeof inputs / sizeof inputs[0]; k++) {
        Str in = inputs[k];
        CHECK(in.n <= 4096);
        if (in.n > 4096) continue;
        for (size_t n = 0; n <= in.n; n++) {
            memcpy(copy, in.p, n);
            b8 ok;
            PdfStats stats;
            char err[256];
            Str text = pdf_run((Str){copy, n}, &ok, &stats, err, sizeof err);
            if (ok) CHECK(pdf_utf8_valid(text));
        }
        for (u32 round = 0; round < 3000; round++) {
            memcpy(copy, in.p, in.n);
            for (u32 flips = 0; flips < 1 + round % 4; flips++) {
                seed = seed * 1103515245u + 12345u;
                size_t at = (seed >> 8) % in.n;
                seed = seed * 1103515245u + 12345u;
                copy[at] = (char)(seed >> 16);
            }
            b8 ok;
            PdfStats stats;
            char err[256];
            Str text = pdf_run((Str){copy, in.n}, &ok, &stats, err, sizeof err);
            if (ok) CHECK(pdf_utf8_valid(text));
        }
    }
}

static void pdf_fails_cleanly_in_a_small_arena(void) {
    WITH_ARENA(a, 1u << 16);
    Str pdf = pdf_simple(&a, HELVETICA, "BT /F1 10 Tf 72 700 Td (Fits) Tj ET");
    b8 any_ok = false;
    for (size_t cap = 64; cap <= sizeof g_pdf_mem; cap *= 2) {
        Arena small;
        arena_init(&small, g_pdf_mem, cap);
        Buf out;
        buf_init(&out, &small, 64);
        PdfStats stats;
        char err[256];
        b8 ok = pdf_text(pdf, &small, &out, &stats, err, sizeof err);
        CHECK(small.off <= cap);
        if (ok && buf_ok(&out)) {
            any_ok = true;
            CHECK(pdf_has((Str){out.p, out.n}, "Fits"));
        } else if (!ok) {
            CHECK(err[0] != '\0');
        }
    }
    CHECK(any_ok);
}

static void pdf_sniff_finds_the_header(void) {
    CHECK(pdf_sniff(STR("%PDF-1.7\n")));
    CHECK(pdf_sniff(STR("junk before\n%PDF-1.4\n")));
    CHECK(!pdf_sniff(STR("plain text about %PDF")));
    CHECK(!pdf_sniff(STR("")));
}

/* A CFF font with glyphs asteriskmath and dagger at codes 3 and 'y', as an
 * embedded TeX CMSY font has them. */
#define PDF_CFF_HEX                                                          \
    "01000401000101010241000101010d1c002e0f1c0033101c003711000101010d617374" \
    "657269736b6d6174680000000187007000020379000301010203040e0e0e"

/* A TrueType font whose cmap maps 'A' and 'B' to glyphs 1 and 2. */
#define PDF_TTF_HEX                                                          \
    "000100000002002000010000636d6170000000000000002c0000002c6d617870000000" \
    "00000000580000000600000001000300010000000c0004002000000004000400010000" \
    "0042ffff00000041ffffffc0000100000000000050000003"

static void pdf_reads_the_encoding_of_an_embedded_cff_font(void) {
    WITH_ARENA(a, 1u << 16);
    PdfDoc d;
    pdoc_begin(&d, &a);
    pdoc_page(&d,
              "<< /Type /Font /Subtype /Type1 /BaseFont /ABCDEF+CMSY7 "
              "/FontDescriptor << /FontFile3 6 0 R >> >>",
              STR("BT /F1 10 Tf 72 700 Td (\\003y) Tj ET"));
    pdoc_stream(&d, "/Subtype /Type1C", pdf_hex_bytes(&a, PDF_CFF_HEX));
    CHECK(
        pdf_has(pdf_page_text(pdoc_end(&d, "")), "\xE2\x88\x97\xE2\x80\xA0\n"));
}

static void pdf_maps_a_cid_truetype_font_through_its_cmap(void) {
    WITH_ARENA(a, 1u << 16);
    PdfDoc d;
    pdoc_begin(&d, &a);
    pdoc_page(&d,
              "<< /Type /Font /Subtype /Type0 /BaseFont /X /Encoding "
              "/Identity-H /DescendantFonts [<< /Type /Font /Subtype "
              "/CIDFontType2 /CIDToGIDMap /Identity /FontDescriptor "
              "<< /FontFile2 6 0 R >> >>] >>",
              STR("BT /F1 10 Tf 72 700 Td <00020001> Tj ET"));
    pdoc_stream(&d, "", pdf_hex_bytes(&a, PDF_TTF_HEX));
    CHECK(pdf_has(pdf_page_text(pdoc_end(&d, "")), "BA\n"));
}

static void pdf_type3_glyphs_fall_back_to_their_codes(void) {
    WITH_ARENA(a, 1u << 16);
    Str pdf = pdf_simple(&a,
                         "<< /Type /Font /Subtype /Type3 /FontMatrix [0.001 0 "
                         "0 0.001 0 0] /FirstChar 60 /LastChar 61 /Widths "
                         "[500 500] /Encoding << /Differences [60 /g7 /a1] >> "
                         "/CharProcs << >> >>",
                         "BT /F1 10 Tf 72 700 Td (<) Tj ET");
    CHECK(pdf_has(pdf_page_text(pdf), "<\n"));
}

static void pdf_drops_brace_tips_and_breaks_lines_going_back(void) {
    WITH_ARENA(a, 1u << 16);
    Str brace = pdf_simple(&a,
                           "<< /Type /Font /Subtype /Type1 /BaseFont /CMEX10 "
                           "/Encoding << /Differences [65 /bracehtipdownleft "
                           "/x] >> >>",
                           "BT /F1 10 Tf 72 700 Td (BAAB) Tj ET");
    CHECK(str_eq(pdf_page_text(brace), STR("--- page 1 of 1 ---\nxx\n")));
    Str lines = pdf_simple(&a, HELVETICA,
                           "BT /F1 30 Tf 72 700 Td (Big) Tj /F1 8 Tf "
                           "-10 -14 Td (small) Tj ET");
    CHECK(
        str_eq(pdf_page_text(lines), STR("--- page 1 of 1 ---\nBig\nsmall\n")));
}

int main(void) {
    agent_log_set_level(AGENT_LOG_ERROR + 1);

    RUN(arena_reports_exhaustion);
    RUN(arena_honours_alignment);
    RUN(arena_array_refuses_overflow);
    RUN(arena_reset_reclaims);
    RUN(arena_mark_restores);

    RUN(buf_latches_on_exhaustion);
    RUN(buf_reserve_reports_failure);
    RUN(buf_grows_in_place_at_the_arena_tail);
    RUN(buf_copies_when_another_allocation_follows);
    RUN(buf_takes_the_rest_of_the_arena_in_place);
    RUN(buf_json_str_escapes);
    RUN(buf_json_str_escapes_control);
    RUN(base64_round_trips);
    RUN(base64_accepts_missing_padding);
    RUN(base64_rejects_malformed);
    RUN(base64_refuses_before_allocating);

    RUN(json_rejects_malformed);
    RUN(json_accepts_wellformed);
    RUN(json_tolerates_trailing_commas);
    RUN(json_strict_refuses_trailing_commas);
    RUN(json_survives_a_short_arena);
    RUN(json_reads_missing_members_as_absent);
    RUN(json_decodes_escapes);
    RUN(json_decodes_surrogate_pairs);
    RUN(json_bounds_nesting);
    RUN(json_round_trips);
    RUN(json_error_names_a_position);

    RUN(str_handles_empty);
    RUN(str_compares_ascii_without_case);
    RUN(width_classifies_glyphs);
    RUN(sha256_matches_known_answers);
    RUN(sha256_pads_at_the_block_edges);

    RUN(tasklog_round_trips);
    RUN(tasklog_keeps_a_partial_tail);
    RUN(tasklog_skips_what_it_cannot_read);
    RUN(tasklog_resynchronizes_after_a_huge_line);
    RUN(tasklog_writes_the_end_past_the_cap);
    RUN(media_refuses_a_short_label_allocation);
    RUN(media_refuses_full_capacity);
    RUN(media_caches_the_encoding_while_the_arena_has_room);
    RUN(media_cache_leaves_half_the_session_arena_free);

    RUN(theme_colour_parse_accepts_the_value_forms);
    RUN(theme_colour_parse_rejects_everything_else);
    RUN(theme_maps_hex_to_the_nearest_256_colour);
    RUN(theme_light_text_reads_on_the_page);

    RUN(progress_note_strip_drops_only_the_note);
    RUN(progress_parses_the_requests_back);
    RUN(progress_checkpoint_carries_and_quotes);
    RUN(progress_checkpoint_counts_the_first_compaction);
    RUN(progress_checkpoint_bounds_the_requests);
    RUN(progress_checkpoint_survives_a_short_arena);

    RUN(conv_touch_keeps_a_bounded_unique_list);
    RUN(versions_swap_the_last_run);
    RUN(versions_cut_mark_applies_to_its_run_only);
    RUN(conv_set_reply_keeps_the_stored_version);
    RUN(versions_stop_at_their_limits);
    RUN(conv_clone_carries_the_touched_list);
    RUN(conv_media_fit_keeps_requests_within_the_budget);
    RUN(conv_media_fit_sends_everything_under_the_budget);
    RUN(conv_media_fit_caps_the_image_count);
    RUN(conv_media_fit_spares_the_newest_slot);
    RUN(conv_media_fit_sends_the_newest_image_past_the_budget);
    RUN(conv_media_fit_waits_for_a_cold_cache);
    RUN(conv_media_fit_skips_elided_images);
    RUN(conv_result_slot_pairs_like_call_slot);
    RUN(elide_due_waits_for_the_point);
    RUN(elide_due_scales_its_floor_with_the_point);
    RUN(elide_due_leaves_the_reserve_in_a_small_window);
    RUN(cache_points_follow_both_boundaries);
    RUN(a_note_is_not_a_turn_for_the_elision_boundary);
    RUN(a_note_does_not_hide_a_replaced_step_list);
    RUN(elided_slots_never_change_form);

    RUN(config_files_keep_the_user_file_past_many_system_dirs);

    RUN(thumb_size_keeps_the_aspect);
    RUN(thumb_leaves_a_fitting_png_alone);
    RUN(thumb_scales_a_png_down);
    RUN(thumb_averages_each_box);
    RUN(thumb_output_decodes_when_nothing_repeats);
    RUN(thumb_averages_over_premultiplied_alpha);
    RUN(thumb_refuses_what_it_cannot_decode);
    RUN(thumb_refuses_too_many_pixels);
    RUN(thumb_checks_room_before_taking_it);
    RUN(thumb_survives_every_short_arena);

    RUN(child_close_fds_reaches_past_the_fallback_cap);

    RUN(passage_query_drops_operators_and_keeps_phrases);
    RUN(passage_heading_match_outranks_the_body);
    RUN(passage_phrase_hit_outranks_scattered_words);
    RUN(passage_labels_carry_line_ranges);
    RUN(passage_neighbours_merge_into_one_range);
    RUN(passage_output_stays_within_the_budget);
    RUN(passage_handles_empty_flat_and_long_bodies);
    RUN(passage_keeps_invalid_utf8);
    RUN(passage_fences_hide_fake_headings);
    RUN(passage_outline_prefers_top_levels);
    RUN(pdf_places_lines_and_spaces);
    RUN(pdf_numbers_each_page);
    RUN(pdf_decodes_each_filter);
    RUN(pdf_reads_xref_and_object_streams);
    RUN(pdf_rebuilds_a_broken_xref);
    RUN(pdf_maps_type0_through_tounicode);
    RUN(pdf_maps_differences_and_glyph_names);
    RUN(pdf_composes_an_accent_over_a_letter);
    RUN(pdf_decrypts_rc4_and_aes);
    RUN(pdf_refuses_a_password);
    RUN(pdf_crypto_matches_reference_vectors);
    RUN(pdf_reports_pages_without_text);
    RUN(pdf_stops_cycles_and_deep_nesting);
    RUN(pdf_survives_truncation_and_corruption);
    RUN(pdf_fails_cleanly_in_a_small_arena);
    RUN(pdf_sniff_finds_the_header);
    RUN(pdf_reads_the_encoding_of_an_embedded_cff_font);
    RUN(pdf_maps_a_cid_truetype_font_through_its_cmap);
    RUN(pdf_type3_glyphs_fall_back_to_their_codes);
    RUN(pdf_drops_brace_tips_and_breaks_lines_going_back);
    if (g_fail) {
        printf("%d failure(s) in %d cases\n", g_fail, g_ran);
        return 1;
    }
    printf("%d/%d unit cases passed\n", g_ran, g_ran);
    return 0;
}
