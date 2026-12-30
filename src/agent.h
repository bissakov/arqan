#ifndef AGENT_H
#define AGENT_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdalign.h>
#include <signal.h>
#include <stdio.h>

#include "highlight_protocol.h"


typedef int8_t i8;
typedef int16_t i16;
typedef int32_t i32;
typedef int64_t i64;
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef float f32;
typedef double f64;
typedef bool b8;

#define AGENT_VERSION "0.13.0"
#ifndef AGENT_BUILD_REV
#define AGENT_BUILD_REV ""
#endif
#define AGENT_BUILD_VERSION AGENT_VERSION AGENT_BUILD_REV

#define AGENT_NAME       "arqan"
#define AGENT_ENV_PREFIX "ARQAN_"


#define AGENT_ARENA_BYTES        (1u << 27)
#define AGENT_PERSIST_BYTES      (1u << 26)
#define AGENT_SCREEN_BYTES       (1u << 15)
#define AGENT_MAX_MESSAGES       16384
#define AGENT_MAX_TOKENS         32768
#define AGENT_MAX_TOOLS          64
#define AGENT_MAX_TOOL_CALLS     1024
#define AGENT_MAX_TOOL_ARGS      8
#define AGENT_MAX_JSON_DEPTH     64
#define AGENT_MAX_PATH           4096
#define AGENT_MAX_COMMAND        (1u << 16)
#define AGENT_MAX_FILE_BYTES     (16u << 20)
#define AGENT_MAX_PDF_BYTES      (64u << 20)
#define AGENT_MAX_IMAGE_BYTES    (5u << 20)
#define AGENT_MAX_IMAGE_SIDE     8000u
#define AGENT_MAX_MEDIA          64
#define AGENT_MAX_MEDIA_PER_TURN 4
#define AGENT_TOOL_IMAGES_NOTE   "Images from the tool results above, in order:"
#define AGENT_TOOL_RESULT_BYTES  (8u << 10)
#define AGENT_MAX_BATCH_STEPS    8u
#define AGENT_BATCH_RESULT_BYTES \
    (AGENT_MAX_BATCH_STEPS * (6u * AGENT_TOOL_RESULT_BYTES + 512u) + 128u)
#define AGENT_READ_LINES 2000

#define AGENT_IMAGE_BUDGET_MB     16
#define AGENT_MIN_IMAGE_BUDGET_MB 8
#define AGENT_MAX_IMAGE_BUDGET_MB 64
#define AGENT_MAX_REQUEST_IMAGES  20
_Static_assert((AGENT_MAX_IMAGE_BYTES + 2) / 3 * 4 + 1024
                   < (AGENT_MIN_IMAGE_BUDGET_MB << 20),
               "the smallest image budget must hold the largest image");

#define AGENT_READ_BYTES (AGENT_TOOL_RESULT_BYTES - 256u)

#define AGENT_SHELL_OUT_BYTES \
    (AGENT_TOOL_RESULT_BYTES - 256u - AGENT_SPILL_NOTE_BYTES)
#define AGENT_IGNORE_PATTERNS     512
#define AGENT_IGNORE_BYTES        (1u << 14)
#define AGENT_MAX_PATCH_FILES     32
#define AGENT_MAX_PATCH_HUNKS     512
#define AGENT_MAX_PATCH_NOTES     4
#define AGENT_MAX_TOUCHED         256
#define AGENT_MAX_VERSIONS        32
#define AGENT_MAX_VERSION_ROWS    2048
#define AGENT_MAX_VERSION_BYTES   (8u << 20)
#define AGENT_PATCH_CONTEXT_LINES 5
#define AGENT_PATCH_AROUND_LINES  2
#define AGENT_PATCH_FIT_ANCHORS   8
#define AGENT_PATCH_FIT_TRIES     4096
#define AGENT_TOOL_ERR            1024

#define AGENT_SPILL_BYTES        (16u << 20)
#define AGENT_SPILL_PATH_MAX     128
#define AGENT_SPILL_NOTE_BYTES   256
#define AGENT_ELIDE_TURNS        2
#define AGENT_ELIDE_ROUNDS       4
#define AGENT_ELIDE_BYTES        512
#define AGENT_ELIDE_AT           75
#define AGENT_ELIDE_AT_MIN       20
#define AGENT_ELIDE_AT_MAX       94
#define AGENT_ELIDE_MIN_GAIN_PCT 13
#define AGENT_CACHE_TTL_S        300.0
#define AGENT_ROUND_WAIT_S       280
#define AGENT_CACHE_HISTORY      3
#define AGENT_ELIDE_NOTE_BYTES   76
#define AGENT_COMPACT_RESERVE    16384
#define AGENT_COMPACT_KEEP_PCT   30
#define AGENT_COMPACT_HEAD_PCT   50
#define AGENT_COMPACT_AT         85

#define AGENT_RETRIES               4
#define AGENT_RETRY_DELAY_MS        2000
#define AGENT_MAX_RETRY_DELAY_MS    30000
#define AGENT_STREAM_TIMEOUT_MS     300000
#define AGENT_MAX_STREAM_TIMEOUT_MS 3600000
#define AGENT_MAX_PROVIDER_MSG      200
#define AGENT_MAX_ERROR_BODY        2048

#define AGENT_ASK_TIMEOUT_MS 180000

#define AGENT_SHELL_TIMEOUT_MS 120000

#define AGENT_JOB_WAIT_MS     120000
#define AGENT_JOB_WAIT_MAX_MS 240000
#define AGENT_MAX_JOBS        8

#define AGENT_SUB_BYTES          (4u << 20)
#define AGENT_SUB_MESSAGES       512
#define AGENT_TASK_SLICE_MS      120000
#define AGENT_TASK_LIMIT         1
#define AGENT_TASK_PROMPT_MAX    8192
#define AGENT_TASK_LABEL_MAX     64
#define AGENT_TASK_MODEL_MAX     96
#define AGENT_TASK_PROVIDER_MAX  48
#define AGENT_TASK_LOG_BYTES     (4u << 20)
#define AGENT_TASK_LINE_MAX      (64u << 10)
#define AGENT_TASK_WAIT_MAX_MS   AGENT_JOB_WAIT_MAX_MS
#define AGENT_TASK_DELTA_MS      50
#define AGENT_TASK_GRACE_MS      200
#define AGENT_MAX_TASKS          AGENT_MAX_JOBS
#define AGENT_SUB_REPORT_BYTES   (AGENT_TOOL_RESULT_BYTES - 1024u)
#define AGENT_SUB_PROGRESS_BYTES 500

#define AGENT_JOB_CMD_CHARS      96
#define AGENT_MAX_COMMANDS       32
#define AGENT_LINE_BUF           (1u << 20)
#define AGENT_RESP_BUF           (1u << 22)
#define AGENT_MAX_HISTORY        500
#define AGENT_HISTORY_BYTES      (1u << 20)
#define AGENT_MAX_HISTORY_LINE   (1u << 16)
#define AGENT_MAX_HISTORY_BYTES  (8u << 20)
#define AGENT_MAX_CONFIG_FILES   8
#define AGENT_MAX_PROJECT_FILES  8
#define AGENT_MAX_SETTINGS       512
#define AGENT_MAX_SETTINGS_BYTES (1u << 20)
#define AGENT_MAX_SET_KEYS       8
#define AGENT_MAX_TOOL_LIST      256

#define AGENT_CONFIG_NAME      STR("config.toml")
#define AGENT_STATE_NAME       STR("state.toml")
#define AGENT_CREDENTIALS_NAME STR("credentials.toml")

#define AGENT_PROJECT_DIR       STR("." AGENT_NAME)
#define AGENT_MAX_PROMPT_FILE   (1u << 16)
#define AGENT_MAX_AGENTS_FILES  8
#define AGENT_MAX_SESSIONS      64
#define AGENT_MAX_SESSION_BYTES (32u << 20)
#define AGENT_MAX_TITLE         64

#define AGENT_MAX_POPUP  4096
#define AGENT_MAX_MODELS AGENT_MAX_POPUP

#define AGENT_MAX_FAVORITES          64
#define AGENT_MAX_KEY_ROWS           160
#define AGENT_MAX_ENDPOINTS          32
#define AGENT_MAX_ENDPOINT_NAME      64
#define AGENT_MAX_URL                512
#define AGENT_MAX_MODEL_NAME         128
#define AGENT_MAX_API_KEY            512
#define AGENT_MAX_SECRET_ARGV        16
#define AGENT_MAX_SECRET_CMD         512
#define AGENT_SECRET_TIMEOUT_MS      15000
#define AGENT_CLIPBOARD_TIMEOUT_MS   3000
#define AGENT_DIFF_TIMEOUT_MS        10000
#define AGENT_MAX_REASONING_LIST     1024
#define AGENT_MAX_NOTIFY_TEXT        128
#define AGENT_MAX_NOTIFY_CMD         512
#define AGENT_MAX_NOTIFY_ARGV        16
#define AGENT_MAX_REASONING_TEMPLATE (16u << 10)
#define AGENT_MAX_MODEL_BYTES        (1u << 20)

#define AGENT_MAX_MCP_SERVERS       8
#define AGENT_MAX_MCP_TOOLS         32
#define AGENT_MCP_NAME_BYTES        32
#define AGENT_MCP_TOOL_NAME_BYTES   64
#define AGENT_MCP_MAX_ARGS          16
#define AGENT_MCP_MAX_ENV           16
#define AGENT_MCP_MAX_PARAM_HEADERS 16
#define AGENT_MCP_ARGV_BYTES        2048
#define AGENT_MCP_ENV_BYTES         2048
#define AGENT_MCP_MSG_BYTES         (256u << 10)
#define AGENT_MCP_LARGE_MSG_BYTES   (AGENT_MAX_IMAGE_BYTES / 3 * 4 + (1u << 20))
#define AGENT_MCP_DESC_BYTES        1024
#define AGENT_MCP_SCHEMA_BYTES      4096
#define AGENT_MCP_CONFIG_BYTES      (64u << 10)
#define AGENT_MCP_PAGES             8
#define AGENT_MCP_TIMEOUT_MS        30000
#define AGENT_MCP_PROTOCOL          "2025-11-25"
#define AGENT_MCP_PROTOCOL_MODERN   "2026-07-28"
#define AGENT_MCP_META_PREFIX       "io.modelcontextprotocol/"
#define AGENT_MCP_ERR_HEADER        (-32020)
#define AGENT_MCP_ERR_CAPABILITY    (-32021)
#define AGENT_MCP_ERR_VERSION       (-32022)
#define AGENT_MCP_PROBE_MS          8000
#define AGENT_MCP_CONFIG_NAME       STR("mcp.json")
#define AGENT_MCP_URL_BYTES         1024
#define AGENT_MCP_SESSION_BYTES     128
#define AGENT_MCP_VERSION_BYTES     32
#define AGENT_MCP_HTTP_BYTES        AGENT_MCP_LARGE_MSG_BYTES
#define AGENT_MCP_TOOL_STORE_BYTES  (2u << 20)
#define AGENT_MCP_ARENA_BYTES                                                \
    (AGENT_MCP_LARGE_MSG_BYTES + AGENT_MAX_MCP_SERVERS * AGENT_MCP_MSG_BYTES \
     + AGENT_MCP_TOOL_STORE_BYTES)

#define AGENT_MAX_CONTEXT_WINDOW         ((size_t)1 << 31)
#define AGENT_WEB_BODY_BYTES             (2u << 20)
#define AGENT_WEB_URL_BYTES              4096
#define AGENT_WEB_QUERY_BYTES            1025
#define AGENT_WEB_TYPE_BYTES             128
#define AGENT_WEB_SEARCH_INTERVAL_MS     10000
#define AGENT_WEB_CACHE_SECONDS          900
#define AGENT_WEB_SEARCH_PAUSE_MS        3600000
#define AGENT_WEB_SEARCH_PAUSE_FIRST_MS  120000
#define AGENT_WEB_SEARCH_PAUSE_SECOND_MS 600000

#define AGENT_WEB_USER_AGENT \
    "Mozilla/5.0 (X11; Linux x86_64; rv:140.0) Gecko/20100101 Firefox/140.0"
#define AGENT_STATUS_FIELDS 12

// ---- arenas -------------------------------------------------------------
typedef struct {
    u8 *base;
    size_t cap;
    size_t off;
} Arena;

void arena_init(Arena *a, void *mem, size_t cap);
void *arena_alloc(Arena *a, size_t n, size_t align);
void *arena_alloc_array(Arena *a, size_t count, size_t size, size_t align);
void arena_reset(Arena *a);
size_t arena_used(const Arena *a);

#define arena_new(a, T, n) \
    ((T *)arena_alloc_array((a), (n), sizeof(T), alignof(T)))


typedef struct {
    const char *p;
    size_t n;
} Str;
#define STR(lit) ((Str){(lit), sizeof(lit) - 1})

Str str_c(const char *z);
Str str_dup(Arena *a, Str s);
Str str_dup_opt(Arena *a, Str s);
b8 str_eq(Str a, Str b);
b8 str_eq_ci(Str a, Str b);
b8 str_starts(Str s, Str prefix);
Str str_trim(Str s);
Str str_take(Str s, size_t n);
Str str_drop(Str s, size_t n);

b8 str_line(Str s, size_t *off, Str *line);
size_t str_lines(Str s);

Str str_clip_utf8(Str s, size_t max);
size_t utf8_decode(const char *s, size_t n, u32 *cp);

i32 agent_width(u32 cp);
i64 str_int(Str s, b8 *ok);

/* NOTE: FNV-1a collisions can be built on purpose. Pin trust with sha256. */
u64 str_hash64(Str s);

#define SHA256_BYTES 32
void sha256(const void *p, size_t n, u8 out[SHA256_BYTES]);

b8 pipe_cloexec(i32 fds[2]);
void child_close_fds(i32 keep_from);

typedef enum { CHILD_ENV_PLAIN, CHILD_ENV_READ_ONLY } ChildEnv;
/* INVARIANT: call in the parent before fork; the child sets `environ` to the
 * result or passes it to execve. */
char **child_env(ChildEnv kind);

/* INVARIANT: `out` holds 2n + 1 bytes: 2n hex digits and a NUL. */
void hex_encode(const u8 *p, size_t n, char *out);

typedef struct {
    char *p;
    size_t n, cap;
    Arena *a;
    b8 oom;
} Buf;
void buf_init(Buf *b, Arena *a, size_t cap);
b8 buf_ok(const Buf *b);
void buf_adopt(Buf *b, Arena *a, Str s);
b8 buf_reserve(Buf *b, size_t need);
void buf_putc(Buf *b, char c);
void buf_put(Buf *b, const void *p, size_t n);
void buf_puts(Buf *b, Str s);
void buf_putf(Buf *b, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
void buf_json_str(Buf *b, Str s);

void buf_json_chars(Buf *b, Str s);
void buf_base64(Buf *b, const void *p, size_t n);
Str buf_finish(Buf *b);

typedef enum { B64_OK, B64_MALFORMED, B64_TOO_LARGE, B64_NO_MEMORY } B64Status;

B64Status base64_decode(Arena *a, Str text, size_t max, Str *out);

/* ---- files ---------------------------------------------------------------
 * The one reader every file arqan owns goes through, so a size that comes from
 * the filesystem is checked in one place rather than at each caller.
 */
typedef enum {
    FILE_OK,
    FILE_MISSING,
    FILE_NOT_REGULAR,
    FILE_TOO_LARGE,
    FILE_NO_MEMORY,
    FILE_UNREADABLE
} FileStatus;


FileStatus file_read(Arena *a, const char *path, size_t max, size_t head,
                     Str *out, u64 *size_out);

typedef b8 (*FileWriteFn)(FILE *f, void *ud);
b8 file_write_atomic(const char *path, u32 mode, b8 sync_parent,
                     FileWriteFn write_fn, void *ud);
b8 file_write_atomic_str(const char *path, Str data, u32 mode, b8 sync_parent);


enum { AGENT_LOG_DEBUG, AGENT_LOG_INFO, AGENT_LOG_WARN, AGENT_LOG_ERROR };
void agent_log(i32 level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
void agent_log_local(i32 level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
void agent_log_set_level(i32 level);

typedef void (*AgentLogSink)(i32 level, Str msg, void *ud);
void agent_log_set_sink(AgentLogSink sink, void *ud);


typedef struct {
    char buf[1024];
    size_t n;
    b8 full, live;
} TelEvent;


void telemetry_init(Arena *scratch, b8 on);
b8 telemetry_on(void);

void telemetry_bind(Str session_path);

void telemetry_detach(void);

void telemetry_close(void);
typedef void (*TelHeader)(void *ud);
void telemetry_set_header(TelHeader fn, void *ud);

b8 telemetry_set(b8 on, Arena *scratch);

void telemetry_log(i32 level, Str msg);

void tel_open(TelEvent *e, const char *ev);
void tel_int(TelEvent *e, const char *key, i64 v);
void tel_bool(TelEvent *e, const char *key, b8 v);

void tel_bucket(TelEvent *e, const char *key, u64 v);

void tel_str(TelEvent *e, const char *key, Str v);

void tel_shape(TelEvent *e, const char *key, Str text);
void tel_arg_keys(TelEvent *e, const char *key, Str args, Arena *scratch);

void tel_hash_field(TelEvent *e, const char *key, Str v);
void tel_send(TelEvent *e);


f64 agent_now_seconds(void);


typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;
typedef struct JVal JVal;
struct JVal {
    Str key;
    JType type;
    union {
        b8 b;
        f64 n;
        Str s;
        struct {
            JVal *items;
            size_t n;
        } arr;
        struct {
            JVal *head;
        } obj;
    } u;
    JVal *next;
};

typedef struct {
    Arena *a;
    const char *src;
    size_t pos, len;
    i32 depth;
    b8 oom;
    b8 strict;
} JParser;

JVal *json_parse(Arena *a, Str s);
JVal *json_parse_strict(Arena *a, Str s);
JVal *json_parse_error(Arena *a, Str s, char *err, size_t err_cap);
void json_write(Buf *b, const JVal *v);
const JVal *json_get(const JVal *obj, Str key);
const JVal *json_at(const JVal *arr, size_t i);
Str json_str(const JVal *obj, Str key);

b8 json_bool(const JVal *obj, Str key);

/* ---- XDG base directories ------------------------------------------------
 * Every file arqan owns is resolved here; none sits directly in $HOME. A
 * relative XDG_* value is invalid and ignored, as the spec requires.
 */
typedef enum {
    AGENT_DIR_CONFIG,
    AGENT_DIR_DATA,
    AGENT_DIR_STATE,
    AGENT_DIR_CACHE
} AgentDir;

#define AGENT_SLUG_MAX 200

Str paths_dir(AgentDir kind, Arena *a);
Str paths_file(AgentDir kind, Str name, Arena *a);
b8 paths_ensure_dir(Str dir);

size_t paths_cwd_slug(char *out, size_t cap);

size_t paths_config_files(Str name, Arena *a, Str *out, size_t max);

size_t paths_project_files(Str name, Arena *a, Str *out, size_t max);

b8 paths_project_trusted(const char *path);

/* ---- settings files ------------------------------------------------------
 * One syntax for every setting arqan owns, a subset of TOML: "key = value"
 * lines grouped under optional "[section]" headers, with '#' comments. A
 * value may be quoted or bare; reading accepts both and writing quotes
 * anything that is not an integer or a boolean, so the result parses as TOML
 * and an editor highlights it.
 *
 * Parsed Strs point into the arena copy of the file, so they live as long as
 * the arena they were read into. A quoted value is unescaped in place in
 * that copy.
 */
typedef struct {
    Str section[AGENT_MAX_SETTINGS];
    Str key[AGENT_MAX_SETTINGS];
    Str val[AGENT_MAX_SETTINGS];
    size_t n;
} Settings;


b8 settings_load(Settings *s, Str path, Arena *a);

Str settings_get(const Settings *s, Str section, Str key);

size_t settings_sections(const Settings *s, Str prefix, Str *out, size_t max);
b8 settings_set(Str path, Str section, const Str *keys, const Str *vals,
                size_t n, u32 mode, Arena *scratch);
b8 settings_set_one(Str path, Str section, Str key, Str val, u32 mode,
                    Arena *scratch);

b8 settings_remove_section(Str path, Str section, Arena *scratch);
b8 settings_write(Str path, Str data, u32 mode);


b8 state_set(Str key, Str val, Arena *scratch);

b8 state_set_many(const Str *keys, const Str *vals, size_t n, Arena *scratch);

b8 state_set_in(Str section, Str key, Str val, Arena *scratch);

/* ---- colour themes -------------------------------------------------------
 * Every colour the TUI paints is a slot that the active theme fills. A theme
 * is built in, or a themes/<name>.toml file in the XDG config dirs that
 * starts from a built-in base. A theme value is parsed into a colour and the
 * SGR sequence is built from that, so no theme text reaches the terminal.
 */
#define AGENT_MAX_THEME_NAME 32
#define AGENT_MAX_THEMES     64

typedef enum {
    THEME_PAGE_FG,
    THEME_PAGE_BG,
    THEME_TEXT,
    THEME_MUTED,
    THEME_SUBTLE,
    THEME_ACCENT,
    THEME_MARKER,
    THEME_SUCCESS,
    THEME_WARNING,
    THEME_ERROR,
    THEME_THINKING,
    THEME_MONO,
    THEME_STRIKE,
    THEME_USER_RULE,
    THEME_LINK,
    THEME_LINK_HOVER,
    THEME_PANEL_BG,
    THEME_USER_BG,
    THEME_CODE_BG,
    THEME_USER_CODE_BG,
    THEME_POPUP_BG,
    THEME_POPUP_SELECTED_BG,
    THEME_FIND_BG,
    THEME_FIND_CURRENT_BG,
    THEME_FIND_CURRENT_FG,
    THEME_SYNTAX_COMMENT,
    THEME_SYNTAX_STRING,
    THEME_SYNTAX_NUMBER,
    THEME_SYNTAX_KEYWORD,
    THEME_SYNTAX_TYPE,
    THEME_SYNTAX_FUNCTION,
    THEME_SYNTAX_BUILTIN,
    THEME_DIFF_ADD_BG,
    THEME_DIFF_DEL_BG,
    THEME_DIFF_ADD_CHANGED_BG,
    THEME_DIFF_DEL_CHANGED_BG,
    THEME_SLOT_N
} ThemeSlot;

typedef enum {
    THEME_COLOUR_DEFAULT,
    THEME_COLOUR_INDEX,
    THEME_COLOUR_RGB
} ThemeColourKind;

typedef struct {
    u8 kind;
    u8 index;
    u8 r, g, b;
} ThemeColour;

b8 theme_colour_parse(Str v, ThemeColour *out);
u8 theme_nearest_256(u8 r, u8 g, u8 b);
b8 theme_load(Str name, Arena *scratch);
const char *theme_sgr(ThemeSlot s);
const char *theme_page(void);
const char *theme_cursor(void);
Str theme_current(void);
size_t theme_list(Str *names, Str *where, size_t max, Arena *a);

/* ---- prompt history ------------------------------------------------------
 * A ring of past prompts, mirrored to $XDG_STATE_HOME/arqan/history as they
 * are submitted. `cursor` is the browse position; cursor == n is the live
 * draft the composer restores on the way back down.
 *
 * Entries need an arena of their own because /clear rewinds the session's. A
 * full one is compacted in place: a bump allocator hands entries out in
 * ascending address order, so the move never overlaps forward.
 */
typedef struct {
    Str *entry;
    size_t n, cap;
    size_t cursor;
    Str path;
    Arena *a;
    size_t base_off;
} History;

b8 history_init(History *h, Arena *own, size_t cap);
Str history_path(Arena *a, Arena *scratch);
void history_load(History *h, Str path, Arena *scratch);
void history_rewrite(const History *h);
void history_add(History *h, Str line);
b8 history_prev(History *h, Str *out);

b8 history_next(History *h, Str *out);
void history_reset_cursor(History *h);
b8 history_browsing(const History *h);

/* ---- provider API shapes -------------------------------------------------
 * The two wire formats an endpoint may speak. They differ in the request
 * path, the header the key rides in and the shape of a message, and in
 * nothing above provider.c: a turn, a tool call and a transcript are the
 * same either way.
 */
typedef enum { API_OPENAI = 0, API_ANTHROPIC } ApiKind;

ApiKind api_from_str(Str s);
Str api_name(ApiKind k);


typedef enum {
    SECRET_STORED = 0,
    SECRET_SERVICE,
    SECRET_PASS,
    SECRET_KEYCHAIN,
    SECRET_COMMAND,
} SecretSource;

SecretSource secret_source_from_str(Str s, b8 *known);
Str secret_source_name(SecretSource src);
b8 secret_source_external(SecretSource src);
b8 secret_source_can_store(SecretSource src);


Str secret_lookup(SecretSource src, Str account, Str command, Arena *out,
                  char *err, size_t err_cap);
b8 secret_store(SecretSource src, Str account, Str key, char *err,
                size_t err_cap);

b8 secret_erase(SecretSource src, Str account, char *err, size_t err_cap);

/* ---- endpoints -----------------------------------------------------------
 * The providers /provider creates: a name, a base URL and the API that URL
 * speaks. A provider is a connection and nothing else. It is not switched
 * between and it does not own the conversation: /model offers the models of
 * every provider at once, and choosing one selects the connection that serves
 * it. The `provider` setting records which provider serves the chosen model,
 * beside the `model` that names it.
 *
 * Each is a "[providers.<name>]" section of a config file, and its key alone
 * lives under the same section of $XDG_STATE_HOME/arqan/credentials.toml, so
 * a shared configuration cannot carry a secret. An oversized field is dropped
 * on load rather than truncated, since a cut URL names a different service.
 *
 * A project file may add a provider but may not redefine one that a user or
 * system file names. A provider that only a project defines gets no key.
 *
 * `enabled = false` in a provider's section disables it: /model neither
 * lists nor asks it, and its key, model settings and pins stay. Unlike the
 * other fields, `enabled` may be set by a nearer file on a provider that a
 * farther one defines. A provider named by the `provider` or
 * `small_provider` setting still connects.
 */
typedef struct {
    Str name[AGENT_MAX_ENDPOINTS];
    Str base_url[AGENT_MAX_ENDPOINTS];

    Str model[AGENT_MAX_ENDPOINTS];

    Str small_model[AGENT_MAX_ENDPOINTS];
    ApiKind api[AGENT_MAX_ENDPOINTS];
    b8 from_project[AGENT_MAX_ENDPOINTS];
    b8 disabled[AGENT_MAX_ENDPOINTS];
    size_t n;
} Endpoints;

#define ENDPOINT_NONE ((size_t)-1)


size_t endpoints_load(Endpoints *e, Arena *a);
size_t endpoints_find(const Endpoints *e, Str name);

b8 endpoint_name_ok(Str name);

b8 endpoints_put(Endpoints *e, Str name, Str base_url, ApiKind api, Arena *a);

b8 endpoints_save_one(Str name, Str base_url, ApiKind api, Arena *scratch);

b8 endpoints_set_enabled(Str name, b8 on, Arena *scratch);
Str endpoints_small_model(Str name, Arena *scratch);
Str endpoints_key(const Endpoints *e, size_t i, Arena *out, Arena *scratch,
                  char *err, size_t err_cap);

SecretSource endpoints_key_source(Str name, Arena *scratch);

b8 endpoints_set_key(Str name, Str key, SecretSource src, Arena *scratch,
                     char *err, size_t err_cap);

b8 endpoints_delete(Str name, Arena *scratch, char *err, size_t err_cap);

/* ---- favorite models -----------------------------------------------------
 * The models pinned to the top of the /model picker: (provider, model) pairs
 * kept in the state file as one "[favorites.<provider>]" section per
 * provider, and "[favorites]" for the endpoint a run names with a base URL
 * alone. A pin is a pair because a model is: the same id at two providers is
 * two models, and only one of them may be pinned.
 *
 * Order is the order they were pinned in, provider by provider.
 */
typedef struct {
    Str provider[AGENT_MAX_FAVORITES];
    Str model[AGENT_MAX_FAVORITES];
    size_t n;
} Favorites;


size_t favorites_load(Favorites *f, const Endpoints *e, Arena *a);
b8 favorites_has(const Favorites *f, Str provider, Str model);
b8 favorites_toggle(Favorites *f, Str provider, Str model, Arena *scratch,
                    b8 *on, char *err, size_t err_cap);

b8 favorites_forget(Str provider, Arena *scratch);

typedef struct {
    Str reasoning_efforts, reasoning_effort, reasoning_template;
    size_t context_window;
    u32 elide_at;
    b8 configured;
} ModelProfile;

void model_profile_load(ModelProfile *p, Str provider, Str model, Arena *out,
                        Arena *scratch);
b8 model_profile_save(Str provider, Str model, const ModelProfile *p,
                      Arena *scratch);

b8 model_profiles_delete(Str provider, Arena *scratch);

/* ---- agent modes ---------------------------------------------------------
 * Build carries the work out; Plan reads and proposes, handing over through
 * the submit_plan tool; Chat talks, with the web tools only, and keeps other
 * versions of the last reply. The mode decides which system prompt slot 0
 * holds and which tools the registry offers, so "read-only" is a property of
 * the registry rather than a request made in the prompt.
 */
typedef enum { MODE_BUILD = 0, MODE_PLAN, MODE_CHAT } AgentMode;


typedef enum { PERMISSION_ASK = 0, PERMISSION_FREE } PermissionPolicy;

typedef enum {
    TOOL_APPROVAL_NONE = 0,
    TOOL_APPROVAL_BASH,
    TOOL_APPROVAL_WRITE,
    TOOL_APPROVAL_PATCH,
    TOOL_APPROVAL_MCP,
    TOOL_APPROVAL_OUTSIDE,
} ToolApprovalClass;


typedef enum { TOOL_AUTH_DENIED = 0, TOOL_AUTH_GRANTED } ToolAuthorization;


typedef struct {
    Str primary, primary_label, primary_path;
    Str agents[AGENT_MAX_AGENTS_FILES];
    Str agent_paths[AGENT_MAX_AGENTS_FILES];
    size_t n_agents;
} PromptSources;


typedef enum {
    CONF_PROVIDER,
    CONF_BASE_URL,
    CONF_MODEL,
    CONF_API,
    CONF_API_KEY,
    CONF_MAX_TOKENS,
    CONF_MAX_MESSAGES,
    CONF_TEMPERATURE,
    CONF_STREAM,
    CONF_MODE,
    CONF_PERMISSIONS,
    CONF_RETRIES,
    CONF_RETRY_DELAY_MS,
    CONF_STREAM_TIMEOUT_MS,
    CONF_DISABLE_TOOLS,
    CONF_VERBOSE_TOOLS,
    CONF_RAW_MARKDOWN,
    CONF_SHOW_IGNORED,
    CONF_SHOW_INSTRUCTIONS,
    CONF_WRAP,
    CONF_DIFF_LAYOUT,
    CONF_STATUS_FIELDS,
    CONF_THEME,
    CONF_TELEMETRY,
    CONF_NOTIFY,
    CONF_NOTIFY_COMMAND,
    CONF_NOTIFY_MIN_MS,
    CONF_SEARCH_BACKEND,
    CONF_SEARCH_ENDPOINT,
    CONF_SEARCH_API_KEY,
    CONF_SEARCH_ENGINE_ID,
    CONF_SMALL_MODEL,
    CONF_SMALL_PROVIDER,
    CONF_AUTO_TITLE,
    CONF_ASK_TIMEOUT_MS,
    CONF_ASK_TIMEOUT_NOTE,
    CONF_SHELL_TIMEOUT_MS,
    CONF_IMAGES,
    CONF_IMAGE_BUDGET_MB,
    CONF_RESUME_LAST,
    CONF_COMPACT,
    CONF_COMPACT_AT,
    CONF_ELIDE_AT,
    CONF_COMPACT_MODEL,
    CONF_CACHE_GUARD,
    CONF_SUBAGENTS,
    CONF_SUBAGENT_MODEL,
    CONF_SUBAGENT_TASKS,
    CONF_SUBAGENT_SLICE_MS,
    CONF_MCP,
    CONF_MCP_TIMEOUT_MS,
    CONF_N
} ConfKey;


typedef enum {
    CONF_FROM_DEFAULT,
    CONF_FROM_SYSTEM,
    CONF_FROM_USER,
    CONF_FROM_PROJECT,
    CONF_FROM_STATE,
    CONF_FROM_ENDPOINT,
    CONF_FROM_ENV
} ConfOrigin;

typedef struct {
    Str val[CONF_N];
    u8 origin[CONF_N];
    ModelProfile model_profile;
    b8 project_provider_keyless;
} Conf;

void conf_resolve(Conf *c, Arena *persist, Arena *scratch);
Str conf_key_name(ConfKey k);
Str conf_str(const Conf *c, ConfKey k);
i64 conf_num(const Conf *c, ConfKey k);
b8 conf_bool(const Conf *c, ConfKey k);

b8 conf_value_ok(ConfKey k, Str val);

b8 conf_remember(ConfKey k, Str val, Arena *scratch);

b8 conf_remember_pair(ConfKey a, Str va, ConfKey b, Str vb, Arena *scratch);
b8 conf_remember_bool(ConfKey k, b8 on, Arena *scratch);

typedef struct {
    b8 verbose_tools;
    b8 raw_markdown;
    b8 show_ignored;
    b8 show_instructions;
    b8 justify;
    b8 side_by_side;
    b8 telemetry;
    u64 status_fields;
    Str theme;
} UiPrefs;

void ui_prefs_load(UiPrefs *p, const Conf *conf);


typedef struct {
    const char *pat[AGENT_IGNORE_PATTERNS];
    u8 flag[AGENT_IGNORE_PATTERNS];
    u16 base[AGENT_IGNORE_PATTERNS];
    size_t n;
    char buf[AGENT_IGNORE_BYTES];
    size_t buf_n;
} AgentIgnore;

typedef struct {
    size_t n, buf_n;
} AgentIgnoreMark;

void agent_ignore_build(AgentIgnore *ig, Str dir);
void agent_ignore_push(AgentIgnore *ig, const char *dir, size_t dir_n,
                       size_t path_n);
b8 agent_ignore_match(const AgentIgnore *ig, const char *rel, size_t rel_n,
                      b8 is_dir);
AgentIgnoreMark agent_ignore_mark(const AgentIgnore *ig);
void agent_ignore_restore(AgentIgnore *ig, AgentIgnoreMark mark);

void agent_ignore_set_show(b8 on);
b8 agent_ignore_show(void);

/* ---- notifications ------------------------------------------------------
 * What arqan tells the user about once they have looked away. The terminal
 * owns the bridge to the desktop, so nothing here links an OS notification
 * API: an escape goes out through the paint buffer, and anything more (a
 * headless session, an unsupported terminal, tmux without passthrough) is
 * the user's own notify_command, which is a route of its own rather than a
 * fallback: it runs whether or not `notify` sends an escape.
 */
typedef enum {
    NOTIFY_TURN_DONE,
    NOTIFY_TURN_FAILED,
    NOTIFY_INPUT_NEEDED,
    NOTIFY_INTERRUPTED,
} NotifyKind;

void notify_init(const Conf *c, Arena *persist);

void notify_event(NotifyKind kind, Str detail, f64 elapsed_ms);


typedef enum { COMPACT_OFF = 0, COMPACT_MANUAL, COMPACT_AUTO } CompactMode;

typedef enum {
    CACHE_GUARD_STOP = 0,
    CACHE_GUARD_WARN,
    CACHE_GUARD_OFF,
} CacheGuardMode;

typedef struct {
    Str base_url;
    Str model;
    Str api_key;
    ApiKind api;
    Str provider;

    Str small_model;

    Str small_provider;
    Str reasoning_efforts, reasoning_effort;
    Str reasoning_template;
    size_t context_window;
    b8 base_url_set;
    b8 model_set;
    Str system_prompt;
    Str plan_prompt;
    Str chat_prompt;
    PromptSources system_sources, plan_sources, chat_sources;
    AgentMode mode;
    b8 mode_from_project;
    PermissionPolicy permissions;
    i32 max_tokens;
    i32 temperature_centi;

    size_t max_messages;
    b8 stream;

    i32 retries;
    i32 retry_delay_ms;
    i32 stream_timeout_ms;
    Str disable_tools;

    b8 auto_title;

    b8 images;
    size_t image_budget;
    b8 resume_last;
    CompactMode compact;
    u32 compact_at;
    u32 elide_at;
    u32 model_elide_at;
    b8 elide_from_env;
    b8 compact_small;
    CacheGuardMode cache_guard;
    b8 subagents;
    b8 subagent_small;
    i32 subagent_tasks;
    i32 subagent_slice_ms;
    b8 mcp;
    i32 mcp_timeout_ms;

    i32 ask_timeout_ms;
    b8 ask_timeout_note;

    i32 shell_timeout_ms;

    char owned_base_url[AGENT_MAX_URL + 1];
    char owned_model[AGENT_MAX_MODEL_NAME + 1];
    char owned_small_model[AGENT_MAX_MODEL_NAME + 1];
    char owned_small_provider[AGENT_MAX_ENDPOINT_NAME + 1];
    char owned_api_key[AGENT_MAX_API_KEY + 1];
    char owned_provider[AGENT_MAX_ENDPOINT_NAME + 1];
    char owned_reasoning_efforts[AGENT_MAX_REASONING_LIST + 1];
    char owned_reasoning_effort[AGENT_MAX_REASONING_LIST + 1];
    char owned_reasoning_template[AGENT_MAX_REASONING_TEMPLATE + 1];
} Config;

b8 config_load(Config *c, const Conf *conf, Arena *persist);
b8 config_remember_model(Str provider, Str model, Arena *scratch);

b8 config_set_model(Config *c, Str model);

b8 config_set_small_model(Config *c, Str model, Str provider);
b8 config_set_connection(Config *c, Str name, Str base_url, ApiKind api,
                         Str key);
b8 config_set_endpoint(Config *c, Str name, Str base_url, Str model,
                       ApiKind api, Str key);
b8 config_set_model_profile(Config *c, const ModelProfile *p);
b8 config_set_reasoning(Config *c, Str effort);
u32 config_elide_at(const Config *c);


typedef struct {
    Str base_url, model, api_key, system_prompt;
    Str api;
    Str disable_tools;
    Str prompt;
    b8 have_prompt;
    i32 max_tokens;
    b8 task_worker;
    i32 task_log_fd, task_ctl_fd;
} CliOpts;

typedef enum {
    CLI_RUN,
    CLI_DONE,
    CLI_ERROR,
} CliStatus;

CliStatus cli_parse(i32 argc, char **argv, CliOpts *out);
void cli_apply(const CliOpts *o, Config *c);


#include <curl/curl.h>

#if AGENT_CURL_DLOPEN
typedef struct {
    CURL *(*easy_init)(void);
    CURLcode (*easy_setopt)(CURL *, CURLoption, ...);
    CURLcode (*easy_getinfo)(CURL *, CURLINFO, ...);
    CURLcode (*easy_perform)(CURL *);
    void (*easy_cleanup)(CURL *);
    const char *(*easy_strerror)(CURLcode);
    struct curl_slist *(*slist_append)(struct curl_slist *, const char *);
    void (*slist_free_all)(struct curl_slist *);
    CURLU *(*url)(void);
    CURLUcode (*url_set)(CURLU *, CURLUPart, const char *, unsigned);
    CURLUcode (*url_get)(CURLU *, CURLUPart, char **, unsigned);
    void (*url_cleanup)(CURLU *);
    void (*free)(void *);
    CURLM *(*multi_init)(void);
    CURLMcode (*multi_add_handle)(CURLM *, CURL *);
    CURLMcode (*multi_remove_handle)(CURLM *, CURL *);
    CURLMcode (*multi_perform)(CURLM *, i32 *);
    CURLMcode (*multi_poll)(CURLM *, struct curl_waitfd *, unsigned, i32,
                            i32 *);
    CURLMsg *(*multi_info_read)(CURLM *, i32 *);
    CURLMcode (*multi_cleanup)(CURLM *);
    const char *(*multi_strerror)(CURLMcode);
} CurlApi;

extern CurlApi g_curl;
b8 curl_load(char *err, size_t err_cap);


#undef curl_easy_setopt
#undef curl_easy_getinfo
#define curl_easy_init           g_curl.easy_init
#define curl_easy_setopt         g_curl.easy_setopt
#define curl_easy_getinfo        g_curl.easy_getinfo
#define curl_easy_perform        g_curl.easy_perform
#define curl_easy_cleanup        g_curl.easy_cleanup
#define curl_easy_strerror       g_curl.easy_strerror
#define curl_slist_append        g_curl.slist_append
#define curl_slist_free_all      g_curl.slist_free_all
#define curl_url                 g_curl.url
#define curl_url_set             g_curl.url_set
#define curl_url_get             g_curl.url_get
#define curl_url_cleanup         g_curl.url_cleanup
#define curl_free                g_curl.free
#define curl_multi_init          g_curl.multi_init
#define curl_multi_add_handle    g_curl.multi_add_handle
#define curl_multi_remove_handle g_curl.multi_remove_handle
#define curl_multi_perform       g_curl.multi_perform
#define curl_multi_poll          g_curl.multi_poll
#define curl_multi_info_read     g_curl.multi_info_read
#define curl_multi_cleanup       g_curl.multi_cleanup
#define curl_multi_strerror      g_curl.multi_strerror
#else
#define curl_load(err, cap) ((void)(err), (void)(cap), true)
#endif

typedef struct {
    const char *base_url;
    const char *api_key;

    ApiKind api;

    b8 (*on_line)(Str line, void *ud);
    void *ud;
    Arena *line_arena;

    Buf *body_out;
    const char *body;
    const volatile sig_atomic_t *interrupt_flag;
    i32 idle_fd;
    void (*on_idle)(void *ud);
    void *idle_ud;
    i32 stream_timeout_ms;

    char *fail_out;
    size_t fail_cap;

    char *err_body_out;
    size_t err_body_cap;
} HttpReq;

i32 http_post(const HttpReq *r);
i32 http_get(const char *base_url, const char *path, const char *api_key,
             ApiKind api, Buf *out, char *fail_out, size_t fail_cap);

typedef enum {
    HTTP_FAIL_NONE,
    HTTP_FAIL_DNS,
    HTTP_FAIL_CONNECT,
    HTTP_FAIL_TLS,
    HTTP_FAIL_TIMEOUT,
    HTTP_FAIL_TOO_LARGE,
    HTTP_FAIL_NOT_PUBLIC,
    HTTP_FAIL_REDIRECT,
    HTTP_FAIL_INTERRUPTED,
    HTTP_FAIL_OTHER,
} HttpFailure;

typedef struct {
    const char *url;
    const char *operation;
    Buf *out;
    size_t max_bytes;
    i32 connect_timeout_ms;
    i32 timeout_ms;
    i32 max_redirects;
    b8 public_only;
    const char *accept;
    const char *header[2];
    const volatile sig_atomic_t *interrupt_flag;
    i32 idle_fd;
    void (*on_idle)(void *ud);
    void *idle_ud;

    char effective_url[AGENT_WEB_URL_BYTES];
    char content_type[AGENT_WEB_TYPE_BYTES];
    char failure[256];
    HttpFailure kind;
    i64 status;
    i32 result;
} HttpUrlReq;

#define AGENT_HTTP_URL_MANY 4
i32 http_url_get(HttpUrlReq *r);
i32 http_url_get_many(HttpUrlReq *reqs, size_t n);

typedef struct {
    const char *url;
    const char *method;
    const char *body;
    const char *const *headers;
    size_t header_n;
    i32 timeout_ms;
    size_t max_bytes;

    Buf *out;
    Arena *line_arena;
    b8 (*on_event)(Str data, void *ud);
    void (*on_header)(Str name, Str value, void *ud);
    void *ud;

    const volatile sig_atomic_t *interrupt_flag;
    i32 idle_fd;
    void (*on_idle)(void *ud);
    void *idle_ud;

    b8 sse;
    b8 too_large;
    i64 status;
    char failure[256];
} HttpRpc;

i32 http_rpc(HttpRpc *r);

#ifdef AGENT_TESTING

void http_print_ca_trust(void);
#endif

/* ---- spilled tool output -------------------------------------------------
 * The full output of a tool whose result is a page, written to
 * "$TMPDIR/arqan-<tool>-<hash>.<ext>" at mode 0600 so a later call can
 * narrow it without replaying it. The hash covers the call and a secret of
 * the process, so a rerun replaces its own file and never another run's; a
 * name it cannot replace moves on to the next of a few candidates. Best
 * effort throughout: every entry point is a no-op once the spill has failed
 * or was never opened, and the tool answers as it would without one. No
 * arena: a Spill owns only its file. */
typedef struct {
    char path[AGENT_SPILL_PATH_MAX];
    i32 fd;
    size_t written;
    size_t buf_n;
    b8 full;
    char buf[4096];
} Spill;


void spill_open(Spill *s, const char *tool, const char *ext, Str key);
void spill_put(Spill *s, const char *p, size_t n);
void spill_finish(Spill *s, Buf *out, b8 keep);
b8 spill_close(Spill *s, char *path, size_t path_cap, size_t *written);
void spill_note(Buf *out, const char *path, size_t written, b8 full);
i32 spill_release(Spill *s, char *path, size_t path_cap, size_t *written);
b8 spill_move(char *path, size_t path_cap, const char *tool, const char *ext,
              Str key);

void spill_size_text(char *z, size_t cap, size_t n);
b8 spill_path_ours(const char *resolved);
/* TMPDIR when it is absolute, else /tmp, with no trailing slash. */
Str spill_dir(void);


typedef b8 (*ToolRun)(Str args_json, Arena *scratch, Buf *out, char *err,
                      size_t err_cap);


#define TOOL_IN_BUILD 1u
#define TOOL_IN_PLAN  2u
#define TOOL_FIXED    4u

#define TOOL_INTERACTIVE 8u
#define TOOL_IN_SUB      16u
#define TOOL_IN_CHAT     32u

typedef enum { TOOL_FOR_MAIN, TOOL_FOR_SUB } ToolAudience;

typedef enum { TOOL_SRC_BUILTIN = 0, TOOL_SRC_MCP } ToolSource;

typedef struct {
    Str *name;
    Str *desc;
    Str *desc_sub;
    Str *brief;
    Str *schema;
    Str *batch_schema;
    ToolRun *run;
    u8 *modes;
    u8 *approval;
    u8 *source;
    u16 *ext;
    b8 *off;
    size_t n;
    b8 read_images;
} ToolRegistry;


#define TOOL_NONE ((size_t)-1)

void tools_init(ToolRegistry *r, Arena *persist, Arena *scratch,
                i32 shell_timeout_ms, b8 subagents, i32 subagent_tasks);

void tools_set_subagents(ToolRegistry *r, b8 on);

void tools_set_images(ToolRegistry *r, b8 on);

void tools_round_begin(const ToolRegistry *r);

void tools_set_task_limit(ToolRegistry *r, i32 tasks);

void tools_set_mode(AgentMode mode);

void tools_set_permissions(PermissionPolicy permissions);

void tools_set_interactive(b8 interactive);

b8 tools_available(const ToolRegistry *r, size_t id, AgentMode mode);
b8 tools_available_to(const ToolRegistry *r, size_t id, AgentMode mode,
                      ToolAudience audience);
u8 tools_mode_bit(AgentMode mode);
b8 tools_any_available(const ToolRegistry *r, ToolAudience audience);
Str tools_desc_for(const ToolRegistry *r, size_t id, AgentMode mode,
                   ToolAudience audience);
size_t tools_find(const ToolRegistry *r, Str name);
b8 tools_batchable(const ToolRegistry *r, size_t id);
ToolApprovalClass tools_approval_class(const ToolRegistry *r, size_t id);
ToolApprovalClass tools_call_approval(const ToolRegistry *r, size_t id,
                                      Str args, Arena *scratch);

Str tools_approval_name(ToolApprovalClass approval);

b8 tools_can_disable(const ToolRegistry *r, size_t id);
b8 tools_disabled(const ToolRegistry *r, size_t id);
void tools_set_disabled(ToolRegistry *r, size_t id, b8 off);

b8 tools_disable_list(ToolRegistry *r, Str names, char *err, size_t err_cap);

b8 tools_add_mcp(ToolRegistry *r, Str name, Str desc, Str brief, Str schema,
                 u16 server);
size_t tools_mcp_count(const ToolRegistry *r);
size_t tools_remove_mcp(ToolRegistry *r, u16 server);

b8 tools_run(const ToolRegistry *r, size_t id, Str args,
             ToolAuthorization authorization, Arena *scratch, Buf *out,
             char *err, size_t err_cap, ToolAudience audience);

typedef struct {
    b8 pending;
    u32 job_id;
    i32 exit_code;
} ToolExecution;

b8 tools_run_report(const ToolRegistry *r, size_t id, Str args,
                    ToolAuthorization authorization, Arena *scratch, Buf *out,
                    char *err, size_t err_cap, ToolAudience audience,
                    ToolExecution *execution);

typedef struct {
    size_t tool;
    Str name, args, result, status;
    ToolExecution execution;
    u32 ms;
} BatchStep;

typedef struct {
    BatchStep steps[AGENT_MAX_BATCH_STEPS];
    size_t n, attempted;
} ToolBatch;

b8 batch_parse(ToolBatch *batch, const ToolRegistry *r, AgentMode mode,
               Str args, Arena *scratch, char *err, size_t err_cap);
void batch_write_schema(Buf *out, const ToolRegistry *r, AgentMode mode,
                        ToolAudience audience);
size_t batch_schema_bytes(const ToolRegistry *r, AgentMode mode,
                          ToolAudience audience);
Str batch_compact_schema(Str schema, Arena *persist, Arena *scratch);
void batch_write(Buf *out, const ToolBatch *batch, Str status, size_t shown);
void batch_summary(Buf *out, Str status, size_t attempted, size_t total);

void tools_write_schemas(Buf *b, const ToolRegistry *r, ApiKind api,
                         ToolAudience audience);
size_t tools_schema_bytes(const ToolRegistry *r, ToolAudience audience);

/* ---- MCP servers -------------------------------------------------------- */
typedef enum { MCP_STDIO = 0, MCP_HTTP } McpTransport;

typedef enum { MCP_ERA_MODERN = 0, MCP_ERA_LEGACY } McpEra;

typedef enum {
    MCP_PENDING = 0,
    MCP_READY,
    MCP_FAILED,
    MCP_DISABLED,
    MCP_UNAPPROVED,
    MCP_REJECTED,
} McpStatus;

typedef enum { MCP_FROM_USER = 0, MCP_FROM_PROJECT } McpOrigin;

typedef struct {
    Str name;
    Str command;
    McpTransport transport;
    McpEra era;
    Str protocol;
    McpStatus status;
    McpOrigin origin;
    size_t tools;
    Str err;
} McpInfo;

void mcp_init(ToolRegistry *r, Arena *persist, Arena *scratch, b8 enabled,
              i32 timeout_ms, Str disable_tools);
void mcp_set_idle(void (*fn)(void *ud), void *ud, i32 idle_fd);
void mcp_set_interrupt_flag(volatile sig_atomic_t *flag);

b8 mcp_enabled(void);
size_t mcp_configured(void);
b8 mcp_may_disable(Str tool);

b8 mcp_refresh(Arena *scratch, void (*starting)(Str name, void *ud), void *ud);

b8 mcp_call(u16 server, Str tool, Str args, Arena *scratch, Buf *out, char *err,
            size_t err_cap);

size_t mcp_list(McpInfo *out, size_t max);
Str mcp_status_name(McpStatus s);
Str mcp_tool_short_name(Str tool, u16 server);

typedef enum {
    MCP_DO_APPROVE,
    MCP_DO_REJECT,
    MCP_DO_RESTART,
    MCP_DO_DISABLE,
} McpAction;

b8 mcp_manage(McpAction what, Str name, Arena *scratch, char *err,
              size_t err_cap);
Str mcp_argv_text(Str name, Arena *a);
b8 mcp_prompt_list(Arena *scratch, Buf *out, char *err, size_t err_cap);
b8 mcp_prompt_get(Str server, Str name, Str args, Arena *scratch, Buf *out,
                  char *err, size_t err_cap);
void mcp_shutdown(void);

void web_set_idle(void (*fn)(void *ud), void *ud, i32 idle_fd,
                  const volatile sig_atomic_t *interrupt_flag);
void web_search_init(const Conf *c, Arena *persist);
b8 internet_search_run(Str args, Arena *scratch, Buf *out, char *err,
                       size_t err_cap);
b8 page_fetch_run(Str args, Arena *scratch, Buf *out, char *err,
                  size_t err_cap);
void web_cache_clear(void);

// ---- passages -------------------------------------------------------------
#define AGENT_PASSAGE_TERMS 16

typedef struct {
    char text[AGENT_WEB_QUERY_BYTES];
    u32 off[AGENT_PASSAGE_TERMS];
    u32 len[AGENT_PASSAGE_TERMS];
    b8 phrase[AGENT_PASSAGE_TERMS];
    size_t n;
} PassageQuery;

typedef struct {
    size_t matched;
    size_t shown;
    size_t first_line;
    size_t last_line;
} PassageReport;

void passage_query(Str query, PassageQuery *q);
Str passage_term(const PassageQuery *q, size_t i);
b8 passage_write(Str body, const PassageQuery *q, size_t budget, Arena *scratch,
                 Buf *out, PassageReport *report);
size_t passage_outline(Str body, size_t budget, Buf *out);

typedef enum {
    SHELL_WRITES,
    SHELL_READS_OUTSIDE,
    SHELL_READS_INSIDE
} ShellClass;
ShellClass shell_classify(Str cmd, b8 contained);
b8 shell_capture(Str cmd, Buf *out, char *err, size_t err_cap);
typedef enum {
    PROGRAM_DONE,
    PROGRAM_FAILED,
    PROGRAM_INTERRUPTED,
    PROGRAM_STOPPED
} ProgramEnd;
/* Runs argv[0], an absolute path, with no shell, under the sandbox and the
 * environment of a read-only command; the sandbox lets it read outside the
 * project only when `reads` is outside it. Its stdout and stderr together go
 * to `put` as they arrive. PROGRAM_STOPPED: killed at timeout_ms.
 * NOTE: a program cannot become a job, so a message the user sends waits for
 * it instead of ending it. */
ProgramEnd shell_run_program(const char *const *argv,
                             void (*put)(void *ud, const char *p, size_t n),
                             void *ud, Str reads, i32 timeout_ms,
                             i32 *exit_code, Arena *scratch, char *err,
                             size_t err_cap);
b8 code_search_available(void);
b8 code_search_run(Str args, Arena *scratch, Buf *out, char *err,
                   size_t err_cap);
typedef struct {
    char label[16];
    u32 start_line, end_line;
} CodeDefinition;
/* The definitions of `name` in the file at `path`, as code_search finds
 * them, in line order. Fills at most `cap` and sets `n` to how many there
 * are; finding none is an error that names the languages it knows. Leaves
 * scratch as it found it. */
b8 code_search_definitions(const char *path, Str name, Arena *scratch,
                           CodeDefinition *defs, size_t cap, size_t *n,
                           char *err, size_t err_cap);
void shell_set_idle(void (*fn)(void *ud), void *ud);
void shell_set_interrupt_flag(volatile sig_atomic_t *flag);
/* Asked while a command or a job is waited on. True ends the wait early and
 * leaves the command running as a job. */
void shell_set_yield(b8 (*fn)(void));
/* Called with the path of every file `write` and `patch` create, replace or
 * delete, after the change reaches disk. */
void tools_set_touch(void (*fn)(void *ud, Str path), void *ud);

void shell_set_timeout(i32 ms);
/* The waits of one response share one deadline, so the next request reaches
 * the provider before its prompt cache expires. Past the expiry there is
 * nothing left to keep, and waits run in full. A zero deadline turns it off. */
typedef struct {
    f64 deadline_s;
    f64 expires_s;
    f64 wait_s;
} RoundDeadline;
RoundDeadline round_deadline_after(f64 request_sent_s);
/* Installs `next` and returns the deadline it replaces, to restore after. */
RoundDeadline shell_swap_round_deadline(RoundDeadline next);
/* `want_ms` cut to the round deadline; `cut` says whether it was. */
size_t shell_round_wait_ms(size_t want_ms, b8 *cut);
/* "this response's N seconds of waiting ran out" */
void shell_round_spent_text(char *z, size_t cap);
void jobs_stop(void);
/* Names each job that ended since the model last saw its state, once.
 * INVARIANT: append it after todo_note_stale and before progress_note, the
 * reverse of the order the transcript strips them in. */
void jobs_note(Buf *out);
Str jobs_note_strip(Str result);
size_t jobs_running(u32 *ids, size_t cap);
/* The next job that ended without the model being told.
 * NOTE: marks the job as told, so jobs_note does not name it again. */
b8 jobs_take_ended(u32 *id, char *state, size_t cap);
/* 0 unless the job call in `args` waits on one running job. */
f64 jobs_wait_started(Str args, Arena *scratch, u32 *id);


Str prompt_build(const ToolRegistry *tools, Str configured, Arena *persist,
                 Arena *scratch, PromptSources *sources, char *err,
                 size_t err_cap);

Str prompt_build_plan(const ToolRegistry *tools, Arena *persist, Arena *scratch,
                      PromptSources *sources, char *err, size_t err_cap);
Str prompt_build_chat(const ToolRegistry *tools, Arena *persist, Arena *scratch,
                      PromptSources *sources, char *err, size_t err_cap);
Str prompt_compact(void);
Str prompt_compact_chat(void);
Str prompt_sub(const ToolRegistry *tools, AgentMode mode, Arena *a);
Str prompt_compact_ask(void);
Str prompt_compact_ask_chat(void);

Str prompt_title(void);

Str prompt_title_ask(void);

/* ---- media (SoA) ---------------------------------------------------------
 * Images attached to a turn. The bytes are kept as they were read and are
 * base64-encoded on the first request that carries them. The encoding is
 * kept beside them, since the request is rebuilt from the whole conversation
 * for every turn and every tool round after it, but only while the session
 * arena stays at least half free. That arena never shrinks, so past that
 * point an image is encoded straight into each request instead, and the room
 * is left for the conversation and for new images.
 *
 * An entry whose `bytes` are empty is one a resumed session could not read
 * back. It keeps its place so the numbering in the transcript still matches
 * the text, and every writer skips it.
 */
typedef struct {
    Str *mime;
    Str *bytes;
    Str *b64;
    Str *label;

    Str *file;
    u32 *w, *h;
    size_t n, cap;
    Arena *arena;
} MediaSet;

#define MEDIA_NONE ((size_t)-1)

b8 media_init(MediaSet *m, Arena *persist, size_t cap);

b8 media_sniff(Str bytes, Str *mime, u32 *w, u32 *h);

Str media_ext(Str mime);
size_t media_add(MediaSet *m, Arena *persist, Str bytes, Str label, char *err,
                 size_t err_cap);
size_t media_add_file(MediaSet *m, Arena *persist, Arena *scratch, Str path,
                      char *err, size_t err_cap);

size_t media_add_missing(MediaSet *m, Arena *persist, Str label, Str mime,
                         Str file);
b8 media_live(const MediaSet *m, size_t id);
size_t media_encoded_size(const MediaSet *m, size_t id);

size_t media_keep(MediaSet *m, size_t base, const size_t *ids, size_t n);

void media_describe(char *out, size_t cap, const MediaSet *m, size_t id);

b8 media_tag_at(Str text, size_t i, size_t max_num, size_t *num, size_t *len);
size_t media_tags_end(Str text, size_t max_num);

void media_write_openai(Buf *b, const MediaSet *m, size_t id);
void media_write_anthropic(Buf *b, const MediaSet *m, size_t id);
void mcp_set_media(MediaSet *m);
MediaSet *tools_set_media(MediaSet *m);

/* ---- thumbnails ----------------------------------------------------------
 * thumb_png writes `png` scaled down to fit `max_w` by `max_h` pixels, as a
 * PNG, keeping its aspect. THUMB_FITS when it already fits, THUMB_BAD when
 * it does not decode, THUMB_TOO_BIG when it has too many pixels to decode,
 * and THUMB_NO_ROOM when `a` cannot hold the work. Every buffer, `out`
 * included, is taken from `a`: save `a->off` before and restore it once `out`
 * is no longer needed, whatever the result.
 *
 * thumb_size is the size thumb_png scales `w` by `h` to: never larger, and
 * never below one pixel.
 */
typedef enum {
    THUMB_SCALED,
    THUMB_FITS,
    THUMB_BAD,
    THUMB_TOO_BIG,
    THUMB_NO_ROOM,
} ThumbStatus;

ThumbStatus thumb_png(Arena *a, Str png, u32 max_w, u32 max_h, Str *out,
                      u32 *out_w, u32 *out_h);
void thumb_size(u32 w, u32 h, u32 max_w, u32 max_h, u32 *out_w, u32 *out_h);

/* ---- PDF text -------------------------------------------------------------
 * pdf_sniff is true when `bytes` look like a PDF file: "%PDF-" within the
 * first kilobyte, since the format allows junk before it.
 *
 * pdf_text appends the text of each page of the PDF in `bytes` to `out` as
 * UTF-8 lines, with a "--- page N of M ---" line before each page. A glyph
 * whose font says nothing about its meaning shows as U+FFFD. Every buffer,
 * the growth of `out` included, comes from `a`: save `a->off` before and
 * restore it once the text is no longer needed. False with `err` filled in,
 * as a clause such as "it is protected by a password", when the file cannot
 * be opened at all. A page that fails is noted in the text and counted in
 * `stats` instead.
 */
typedef struct {
    u32 pages, pages_with_text, pages_failed, unmapped;
} PdfStats;

b8 pdf_sniff(Str bytes);
b8 pdf_text(Str bytes, Arena *a, Buf *out, PdfStats *stats, char *err,
            size_t err_cap);

/* ---- clipboard ----------------------------------------------------------
 * The image the system clipboard holds, read through the first helper that
 * is installed (wl-paste, xclip, pngpaste) and returned as the bytes it
 * gave, in `scratch`. False with `err` filled in when no helper is
 * installed, the clipboard holds no image, or it holds more bytes than an
 * image may have. The bytes are not validated here: the caller hands them
 * to media_add, which refuses a format or a size the same way it would from
 * a file. Blocks for at most AGENT_CLIPBOARD_TIMEOUT_MS and does not pump
 * the UI, so it is safe to call from inside input handling.
 *
 * clipboard_tmux_write hands text to `tmux load-buffer -w -`, which fills a
 * tmux buffer and sets the outer terminal's clipboard whatever
 * `set-clipboard` says. False when tmux is missing, refuses the command
 * (older than 3.2) or misses the same deadline.
 *
 * clipboard_tmux_query runs `tmux display-message -p format` and puts its
 * output in `out`. False when tmux is missing, fails, prints nothing or more
 * than `cap` bytes, or misses the same deadline.
 */
b8 clipboard_image(Arena *scratch, Str *out, char *err, size_t err_cap);
b8 clipboard_tmux_write(Str text);
b8 clipboard_tmux_query(const char *format, char *out, size_t cap, size_t *n);

/* ---- editor --------------------------------------------------------------
 * `text` edited in vi, vim or nvim, with the cursor placed at byte `cursor`.
 * VISUAL, then EDITOR, is used when its first word names one of them;
 * otherwise the first of nvim, vim and vi on PATH runs. The terminal is
 * handed over with tui_suspend and taken back with tui_resume. EDITOR_SAVED
 * puts the saved text, one trailing newline dropped, in `out` in `scratch`.
 * EDITOR_UNCHANGED means the file holds what it was given. EDITOR_TOO_BIG
 * means the file is over AGENT_LINE_BUF. EDITOR_FAILED fills `err`. Only
 * EDITOR_SAVED should change the draft.
 */
typedef enum {
    EDITOR_SAVED,
    EDITOR_UNCHANGED,
    EDITOR_TOO_BIG,
    EDITOR_FAILED
} EditorResult;
EditorResult editor_edit(Str text, size_t cursor, Arena *scratch, Str *out,
                         char *err, size_t err_cap);


typedef enum { M_SYSTEM = 0, M_USER, M_ASSISTANT, M_TOOL } MRole;


#define CONV_NONE ((size_t)-1)

struct ConvVersions;

typedef struct {
    MRole *role;
    Str *text;
    Str *anthropic_thinking;
    Str *tool_name;
    Str *tool_call_id;
    Str *shell_out;
    b8 *has_tool_call;
    b8 *expanded;
    b8 *args_object;

    u32 *ms;
    i64 *sent_at;
    u32 *media_off;
    u16 *media_n;
    MediaSet *media;
    Str *touched;
    size_t touched_n, touched_cap;
    b8 touched_overflow;
    size_t elide_start;
    size_t elide_prev;
    size_t image_cut;
    u16 image_cut_k;
    size_t checkpoint;
    struct ConvVersions *versions;
    size_t n, cap;
} Conv;

b8 conv_init(Conv *c, Arena *persist, size_t cap);
size_t conv_add(Conv *c, MRole role, Str text);
/* Records a file the session wrote. True when `path` is stored or already
 * there; false, with `touched_overflow` set, when the list is full. The list
 * survives rewind, fork and compaction, since the files on disk stay changed,
 * and resets with the conversation when fewer than two slots are kept. */
b8 conv_touch(Conv *c, Arena *persist, Str path);

void conv_set_media(Conv *c, MediaSet *m);
void conv_attach_media(Conv *c, size_t i, size_t off, size_t n);
void conv_truncate(Conv *c, size_t keep);

size_t conv_add_assistant_calls(Conv *c, Str content);
size_t conv_add_call(Conv *c, Arena *scratch, Str id, Str name, Str args);
size_t conv_add_tool(Conv *c, Str tool_call_id, Str text);
/* The result slot of the call at `call`, or CONV_NONE before it has one.
 * INVARIANT: pairs calls and results as call_slot in main.c does: a result
 * belongs to the nearest earlier call with its id, which matters for empty
 * ids. */
size_t conv_result_slot(const Conv *c, size_t call);
size_t conv_add_shell(Conv *c, Str cmd, Str out);
b8 conv_is_shell(const Conv *c, size_t i);
size_t conv_add_note(Conv *c, Str text);
b8 conv_is_note(const Conv *c, size_t i);
b8 conv_is_call(const Conv *c, size_t i);
size_t conv_room(const Conv *c);
b8 conv_clone_head(Conv *dst, const Conv *src, size_t keep, Arena *a,
                   size_t extra);

void conv_write_json(Buf *b, const Conv *c, const ToolRegistry *reg);
void conv_write_json_anthropic(Buf *b, const Conv *c);

size_t conv_elide_start(const Conv *c);
size_t conv_elide_next(const Conv *c);
b8 conv_elide_advance(Conv *c);
b8 conv_result_elided(const Conv *c, size_t i, size_t recent);
b8 conv_slot_dropped(const Conv *c, size_t i, size_t recent);
b8 conv_media_elided(const Conv *c, size_t i, size_t recent);
/* ---- images per request --------------------------------------------------
 * conv_media_fit picks the oldest image a request carries, so the images sent
 * stay within `budget` encoded bytes and AGENT_MAX_REQUEST_IMAGES. An older
 * image is withheld and its slot says so. Images of elided tool results do
 * not count. Moving the cut rewrites the prompt cache, so it moves only when
 * the images go over the limit, down to a quarter of it, or when
 * `cache_cold` is set, down to half. It keeps the newest slot with images
 * while that fits and never moves back. Resume and compaction reset it.
 * True when the cut moved.
 */
b8 conv_media_fit(Conv *c, size_t budget, b8 cache_cold);
b8 conv_image_sent(const Conv *c, size_t i, size_t k);
b8 conv_args_elided(const Conv *c, size_t i, size_t recent);
b8 conv_args_are_stub(Str args, Arena *scratch);

b8 conv_round_start(const Conv *c, size_t i);

b8 conv_compact_head(Conv *c, size_t keep, Str checkpoint);
void conv_set_checkpoint(Conv *c, size_t i);

/* ---- reply versions ------------------------------------------------------
 * Chat mode keeps other versions of the last reply. A version is the run of
 * rows from `at`, the slot after the last message the user typed. Stored
 * versions sit back to back in `rows`; the shown one is also live in the
 * Conv. While `generating`, the version at `shown` is being written and is
 * not stored yet. `cut` marks a live run at `at` that ended early before any
 * version was stored.
 *
 * INVARIANT: the Strs in `rows` point into the persist arena. Anything that
 * rewinds that arena truncates the Conv below `at` first, which drops them.
 */
typedef struct {
    size_t first[AGENT_MAX_VERSIONS];
    size_t count[AGENT_MAX_VERSIONS];
    b8 interrupted[AGENT_MAX_VERSIONS];
    size_t n, shown, at, bytes;
    b8 generating, cut;
} VersionSet;

typedef struct ConvVersions {
    Conv rows;
    VersionSet set;
} ConvVersions;

typedef enum {
    VERSION_KEPT = 0,
    VERSION_OFF,
    VERSION_TOO_MANY,
    VERSION_TOO_BIG,
    VERSION_TOO_LONG,
} VersionStatus;

b8 versions_init(ConvVersions *v, Arena *persist);
void conv_set_versions(Conv *c, ConvVersions *v);
size_t versions_total(const Conv *c);
b8 versions_generating(const Conv *c);
b8 versions_kept_at(const Conv *c, size_t at);
void versions_drop(Conv *c);
size_t versions_run_start(const Conv *c);
b8 versions_mark_cut(Conv *c, size_t at);
VersionStatus versions_begin(Conv *c, size_t at);
VersionStatus versions_end(Conv *c, b8 interrupted);
b8 versions_show(Conv *c, size_t k);
b8 conv_is_reply(const Conv *c, size_t i);
/* Sets the text of reply `i`, and of its stored copy when it is part of the
 * version on screen. */
void conv_set_reply(Conv *c, size_t i, Str text);

/* ---- /diff ---------------------------------------------------------------
 * The unified diff git reports for the files in `Conv.touched`: tracked files
 * through `git diff`, and the rest against /dev/null. The text lands in
 * `scratch`, bounded by AGENT_RESP_BUF. False with `err` filled in when
 * nothing was written, git is missing or fails, the deadline passes, or the
 * diff is too large. The idle hook runs while git works so the screen stays
 * responsive. */
b8 diff_capture(const Conv *c, Arena *scratch, Str *out, char *err,
                size_t err_cap);
void diff_set_idle(void (*fn)(void *ud), void *ud);

/* ---- todo list -----------------------------------------------------------
 * The step list the model keeps for work that spans several rounds. The tool
 * takes the whole list on every call, so the arguments of the last todo call
 * in `Conv` are the state, and replay, resume and rewind rebuild it through
 * todo_rebuild rather than persisting anything of their own. A TodoList owns
 * its text and holds no arena pointers, so it can be assigned whole.
 * The schema asks for AGENT_TODO_TEXT_ASKED characters per item, but models
 * miscount and a character can take several bytes, so an item may take up
 * to AGENT_MAX_TODO_TEXT bytes.
 */
#define AGENT_MAX_TODOS        20
#define AGENT_TODO_TEXT_ASKED  100
#define AGENT_MAX_TODO_TEXT    160
#define AGENT_TODO_NONE        ((size_t)-1)
#define AGENT_TODO_STALE_CALLS 8
#define AGENT_TODO_COLD_CALLS  12

typedef enum {
    TODO_PENDING = 0,
    TODO_ACTIVE,
    TODO_DONE,
    TODO_WAITING
} TodoStatus;

typedef struct {
    char text[AGENT_MAX_TODOS][AGENT_MAX_TODO_TEXT];
    u8 len[AGENT_MAX_TODOS];
    u8 status[AGENT_MAX_TODOS];
    size_t n;
} TodoList;
_Static_assert(AGENT_MAX_TODO_TEXT <= 255, "TodoList.len is a u8");

b8 todo_parse(Str args_json, Arena *scratch, TodoList *out, char *err,
              size_t err_cap);
Str todo_text(const TodoList *l, size_t i);
size_t todo_active(const TodoList *l);
size_t todo_done(const TodoList *l);
size_t todo_waiting(const TodoList *l);
b8 todo_same_items(const TodoList *a, const TodoList *b);
b8 todo_prev(const Conv *c, size_t slot, Arena *scratch, TodoList *out);
void todo_summary(Buf *b, const TodoList *l);
void todo_write_md(Buf *b, const TodoList *l);
b8 todo_parse_md(Str doc, TodoList *out);

b8 todo_run(Str args_json, Arena *scratch, Buf *out, char *err, size_t err_cap);
const TodoList *todo_current(void);
void todo_clear(void);
/* Appends a line asking for the current list to the result of the tool named
 * `tool`, once AGENT_TODO_STALE_CALLS results have answered other tools with
 * work unfinished. Writes nothing when there is no list, when every item is
 * done, or when the count is short. INVARIANT: the count lives here, so every
 * tool result must pass through this, and a `todo` result resets it. */
void todo_note_stale(Str tool, Buf *out);
/* Drops a trailing note written by todo_note_stale. The note is addressed to
 * the model and stays in the conversation, so the transcript strips it rather
 * than reading it as part of what the tool answered. */
Str todo_note_strip(Str result);
/* Asks for a first list instead, once a turn with no list has run
 * AGENT_TODO_COLD_CALLS results and changed something. Silent for a session
 * that has ever called the tool, and asks at most once, since a model that
 * declined has answered. INVARIANT: the turn count resets in todo_turn_begin,
 * which every turn must call. */
void todo_turn_begin(void);
void todo_telemetry(TelEvent *e);
/* Derives the current list from the last todo call in `c`, clearing it when
 * there is none. Cheap when the call it last read is still the last one, so
 * every path that changes history can call it: resume, /clear, rewind,
 * compaction. INVARIANT: nothing else writes the list except todo_run, which
 * marks it for rederivation, so a missed call goes stale for at most one
 * conversation change. Borrows `scratch` and restores it. */
void todo_sync(const Conv *c, Arena *scratch);

/* ---- run ledger ----------------------------------------------------------
 * A run is the work since the user's last message. The ledger counts its
 * tool calls, failures, compactions and the failing bash commands, and
 * reports them to the model in a note appended to a tool result and in the
 * sections a checkpoint carries that the model does not write. Nothing here
 * goes into the system prompt, so the prompt cache stays valid.
 */
#define AGENT_PROGRESS_CALLS            40
#define AGENT_PROGRESS_REPEAT_FAILS     3
#define AGENT_PROGRESS_FAIL_SLOTS       16
#define AGENT_PROGRESS_CMD_SHOWN        60
#define AGENT_PROGRESS_NOTE_BYTES       400
#define AGENT_CHECKPOINT_REQUESTS_BYTES 8192

/* INVARIANT: every turn calls this when the user's message is added, and it
 * assigns the whole ledger, so a new field resets with the run. */
void progress_run_begin(i64 sent_at);
/* Counts one tool call. A call failed when `ok` is false or its command
 * exited nonzero; a failed bash call also counts its command in a fixed
 * table. Borrows `scratch` and restores it. */
void progress_record(Str tool, Str args, b8 ok, i32 exit_code, Arena *scratch);
void progress_todo_done_count(size_t done, size_t total);
void progress_compacted(void);
/* Appends one bracketed note when one is due: every AGENT_PROGRESS_CALLS
 * calls, on the first result after a compaction, and each time one command
 * has failed another AGENT_PROGRESS_REPEAT_FAILS times. INVARIANT: append it
 * after todo_note_stale, so the transcript strips this note first. */
void progress_note(Buf *out);
Str progress_note_strip(Str result);
void progress_telemetry(TelEvent *e);
/* The run line a checkpoint carries, naming its place in the chain. */
void progress_line(Buf *out, u32 compaction);
/* Reads back the quoted requests under the last User requests heading of an
 * earlier checkpoint. Returns how many there are and fills at most `cap`. */
size_t progress_requests_parse(Str checkpoint, Str *out, size_t cap,
                               size_t *dropped);
/* Appends the User requests and Run sections: the requests the earlier
 * checkpoint `prior` carried, then `fresh` quoted, newest kept whole within
 * AGENT_CHECKPOINT_REQUESTS_BYTES. */
b8 progress_checkpoint(Buf *b, Str prior, const Str *fresh, size_t n_fresh,
                       Arena *scratch);

/* ---- sessions ------------------------------------------------------------
 * The conversation as it happened, one JSON object per line under
 * $XDG_DATA_HOME/arqan/sessions/<cwd>/<timestamp>.jsonl, keyed by the
 * directory arqan was launched in so browsing from one project never surfaces
 * another's.
 *
 * Paths live in the struct instead of an arena because /clear rewinds the
 * session arena and the file the next message appends to has to outlive it.
 *
 * One instance at a time appends to a session. While a session is live its
 * instance holds an advisory lock on a file named after it under
 * $XDG_STATE_HOME/arqan/locks/<cwd>/, so a second instance that resumes the
 * same transcript gets `read_only`: it renders and exports the conversation
 * but appends nothing. The lock sits beside the data rather than on the
 * session file because a title write replaces that file. The lock file is
 * removed when its session stops being live; one left by a killed process is
 * pruned when sessions are listed or an instance ends.
 */
typedef struct {
    char dir_buf[AGENT_MAX_PATH];
    char lock_dir_buf[AGENT_MAX_PATH];
    char path_buf[AGENT_MAX_PATH];
    char name_buf[32];

    char title_buf[AGENT_MAX_TITLE + 1];
    Str dir;
    Str lock_dir;
    Str path;
    Str name;
    Str title;

    i32 lock_fd;
    b8 read_only;
    b8 resumed;
    b8 title_tried;
    b8 save_blocked;
    b8 sync_dir;
    b8 cleared;
    size_t written;
    size_t elide_written;
    size_t touched_written;
} Session;

typedef struct {
    Str *name;
    Str *path;
    Str *preview;
    Str *title;
    b8 *live;
    size_t n;
} SessionList;

b8 session_init(Session *s, Arena *scratch);
b8 session_begin(Session *s);
void session_end(Session *s);
void session_set_cleared(Session *s, b8 cleared);
b8 session_save(Session *s, const Conv *c, char *err, size_t err_cap);
typedef enum {
    VERSION_OP_NONE = 0,
    VERSION_OP_NEW,
    VERSION_OP_END,
    VERSION_OP_SHOW,
    VERSION_OP_CUT
} VersionOp;
b8 session_save_version(Session *s, const Conv *c, VersionOp op, char *err,
                        size_t err_cap);
b8 session_save_edit(Session *s, const Conv *c, size_t slot, char *err,
                     size_t err_cap);
b8 session_update_tool(Session *s, const Conv *c, size_t slot, char *err,
                       size_t err_cap);

b8 session_fork(Session *s, const Conv *c, char *err, size_t err_cap);
b8 session_rewind(Session *s, const Conv *c, char *err, size_t err_cap);

b8 session_export_markdown(const Conv *c, Str requested, char *path,
                           size_t path_cap, char *err, size_t err_cap);

size_t session_list(const Session *s, Arena *a, SessionList *out, size_t max);
b8 session_delete(const Session *s, Str path);
Str session_read(Str path, Arena *scratch);
b8 session_apply(Session *s, Str src, Str path, Str name, Conv *c,
                 Arena *persist, Arena *scratch);

b8 session_set_title(Session *s, Str title);


typedef enum {
    PROVIDER_STOP_END = 0,
    PROVIDER_STOP_MAX_TOKENS,
    PROVIDER_STOP_REFUSAL,
    PROVIDER_STOP_CONTEXT,
} ProviderStop;

typedef struct {
    const Config *cfg;
    const ToolRegistry *tools;
    Conv *conv;
    Arena *persist;
    Arena *scratch;
    ToolAudience audience;
    void (*on_text)(Str delta, void *ud);

    void (*on_reason)(Str delta, void *ud);
    void (*on_tool_call)(i32 index, Str id, Str name, Str args_delta,
                         size_t received, void *ud);
    void (*on_usage)(const Conv *conv, size_t prompt_tokens,
                     size_t completion_tokens, void *ud);

    void (*on_retry)(i32 attempt, i32 attempts, i32 delay_ms, Str reason,
                     void *ud);
    void *ud;

    void (*on_idle)(void *ud);
    i32 idle_fd;
    const volatile sig_atomic_t *interrupt_flag;
    b8 cache_cold;
    b8 chat_reply;
    Str partial_text;
    size_t prompt_tokens;
    size_t completion_tokens;
    size_t cache_creation_tokens;
    size_t cache_read_tokens;
    size_t total_tokens;
    b8 usage_valid;
    b8 image_cut_moved;
    ProviderStop stop;
    char status_msg[AGENT_MAX_PROVIDER_MSG + 1];
} Provider;


#define PROVIDER_EMPTY (-2)
i32 provider_run(Provider *p, char *err, size_t err_cap);
const char *provider_stop_text(ProviderStop stop);

/* ---- subagents -----------------------------------------------------------
 * A nested agent the `task` tool answers with: its own conversation, its own
 * system prompt and the read-only slice of the registry. The parent's
 * transcript keeps one call and one result, and the parent's context gauge
 * measures the parent's conversation alone; what the delegate does reaches
 * the caller through the SubRun hooks.
 *
 * A run is cut into slices at round boundaries. An unfinished subagent is
 * parked rather than discarded, its conversation kept whole in its own arena,
 * and the parent polls it with another `task` call. Nothing is re-run, and
 * each poll is a cheap parent request that re-warms the prefix.
 */
typedef struct {
    Arena a;
    Conv conv;
    u32 id, rounds, tool_calls, slices;
    size_t prompt_tokens, completion_tokens;
    f64 started;
    f64 slowest_round_s;
    Str last_tool;
    b8 live;
    b8 kept;
    b8 small;
    char label[AGENT_TASK_LABEL_MAX];
    char model[AGENT_TASK_MODEL_MAX];
    char provider[AGENT_TASK_PROVIDER_MAX];
} Subagent;

typedef struct {
    const Config *cfg;
    const ToolRegistry *tools;
    Arena *scratch;
    PermissionPolicy permissions;
    u8 permission_grants;
    f64 deadline_s;
    const volatile sig_atomic_t *interrupt_flag;
    i32 idle_fd;
    void (*on_idle)(void *ud);
    void (*on_retry)(i32 attempt, i32 attempts, i32 delay_ms, Str reason,
                     void *ud);
    void (*on_step)(const Conv *c, size_t slot, u32 round, void *ud);
    void (*on_result)(const Conv *c, size_t slot, u32 ms, void *ud);
    void (*on_round_begin)(u32 round, void *ud);
    void (*on_round_end)(const Conv *c, size_t first, void *ud);
    void (*on_text)(Str delta, void *ud);
    void (*on_reason)(Str delta, void *ud);
    void *ud;
} SubRun;

typedef enum {
    SUB_REPORTED,
    SUB_PARKED,
    SUB_INTERRUPTED,
    SUB_EXHAUSTED,
    SUB_FAILED
} SubOutcome;

void subagent_release(Subagent *s);
void subagent_retire(Subagent *s);
void subagent_set_model(Subagent *s, Str model, Str provider, b8 small);
b8 subagent_begin(Subagent *s, void *mem, size_t cap, u32 id, Str system,
                  Str task, Str label, char *err, size_t err_cap);
SubOutcome subagent_slice(Subagent *s, const SubRun *r, Buf *out, char *err,
                          size_t err_cap);
void subagent_cost(Buf *out, const Subagent *s);
void subagent_label(Buf *out, const Subagent *s);
void subagent_progress(Buf *out, const Subagent *s);

/* ---- task workers ------------------------------------------------------ */
typedef enum {
    TASK_EV_NONE,
    TASK_EV_START,
    TASK_EV_ROUND,
    TASK_EV_MSG,
    TASK_EV_CALL,
    TASK_EV_RESULT,
    TASK_EV_USAGE,
    TASK_EV_END,
} TaskEventKind;

typedef struct {
    TaskEventKind kind;
    u32 id, n, slot, ms, rounds, tool_calls;
    size_t prompt_tokens, completion_tokens;
    b8 small, assistant;
    Str label, model, provider, task, name, args, text, outcome;
} TaskEvent;

typedef struct {
    i32 fd;
    size_t written;
    b8 full;
} TaskLog;

typedef struct {
    i32 fd;
    size_t line_n;
    b8 overflow;
    char line[AGENT_TASK_LINE_MAX];
} TaskReader;

typedef void (*TaskOnEvent)(const TaskEvent *e, void *ud);

void tasklog_init(TaskLog *l, i32 fd);
void tasklog_write(TaskLog *l, const TaskEvent *e, Arena *scratch);

void tasklog_reader_init(TaskReader *r, i32 fd);
b8 tasklog_parse(Str line, Arena *scratch, TaskEvent *out);
size_t tasklog_read(TaskReader *r, Arena *scratch, TaskOnEvent on, void *ud);

/* INVARIANT: `reader` and `report` sit last, and a slot is cleared only once
 * it has run. A slot is 72KB, so clearing all of them would dirty 580KB of
 * `.bss` in a session that never delegates. */
typedef struct {
    Subagent sub;
    pid_t pid;
    i32 lifeline;
    f64 started;
    b8 running, ended;
    b8 fallback;
    SubOutcome outcome;
    u32 round;
    size_t report_n;
    char path[AGENT_SPILL_PATH_MAX];
    TaskReader reader;
    char report[AGENT_TOOL_RESULT_BYTES];
} TaskWorker;

size_t provider_models(const Config *cfg, Arena *scratch, Str *out, size_t max,
                       char *err, size_t err_cap);

/* ---- model catalog -------------------------------------------------------
 * Every model every enabled provider serves, in one list: what /model offers.
 * An entry is a (provider, model) pair, because that is what a choice
 * is. One id may be served by several providers, and picking an entry picks
 * the connection that serves it.
 *
 * `provider` is empty for this run's own endpoint, which a base URL from a
 * flag, the environment or a config file names without naming a provider.
 * That endpoint is listed only when no provider was chosen, so a session
 * never sees the same models twice under two labels.
 *
 * Listing is one request per provider, made where the picker opens rather
 * than at startup: nothing is asked of an endpoint until the user asks for
 * the list. A provider that cannot be listed lands in `failed` with the
 * reason, and keeps whatever was pinned from it, since pins are local state.
 *
 * Entry providers are the names of `e`, kept by reference, so the Endpoints a
 * catalog was built from must outlive it.
 */
typedef struct {
    Str *provider;
    Str *model;
    size_t n, cap;
    Str failed[AGENT_MAX_ENDPOINTS];
    Str reason[AGENT_MAX_ENDPOINTS];
    size_t n_failed;
    b8 full;
} Catalog;


b8 catalog_init(Catalog *c, size_t cap, Arena *a);
b8 catalog_add(Catalog *c, Str provider, Str model);

size_t catalog_endpoints(const Config *cfg, const Endpoints *e, Str *out,
                         size_t max);
typedef void (*CatalogProgress)(Str provider, void *ud);


size_t catalog_load(Catalog *c, const Config *cfg, const Endpoints *e,
                    size_t cap, Arena *out, CatalogProgress progress, void *ud);

/* ---- context gauge ------------------------------------------------------
 * What the status line's context field reports.
 *
 * A provider states the tokens a request carried, so an exact figure exists
 * only for the conversation as it stood when a response arrived. Everything
 * appended since is estimated from conversation bytes through a fit the
 * current model's own measurements supply: `slope` is what a byte is worth
 * in this model's tokens, `offset` what a request carries beyond the
 * conversation, which is the system prompt and the tool schemas.
 *
 * Before this model has measured anything the field still answers, from the
 * same bytes at a default slope with the tool schemas counted directly. A
 * resumed session holds a conversation whose cost is no mystery, and saying
 * nothing about it until a reply arrives is worse than saying it roughly.
 * Such a figure is never exact, and the first measurement replaces it.
 *
 * The bytes are the ones a request carries rather than the ones the
 * conversation holds: an old tool result the writer elides is charged its
 * note. Counting the full text instead would fit the slope against bytes
 * that were never sent, and would hold the field high over a conversation
 * whose next request is far smaller than its last.
 *
 * The fit describes one model. A model change keeps it as a starting point
 * but drops exactness and the discovered window, so the field reads as an
 * estimate until the new model has measured itself, rather than reporting
 * one tokenizer's count as another's.
 *
 * An image is not bytes of conversation: it is billed by its pixels, and its
 * base64 never appears in what the slope is fitted to. Its estimate is added
 * after the slope and taken back out of a measurement before the slope sees
 * it, so attaching one neither distorts the fit nor goes uncounted.
 */
typedef struct {
    f64 slope;
    f64 offset;
    size_t fit_tokens;

    f64 fit_text;
    f64 fit_media;
    f64 fit_bytes;
    size_t exact_slots;
    size_t window;
    const ToolRegistry *tools;
    b8 measured;
    b8 basis;
} CtxGauge;


void ctx_init(CtxGauge *g);
void ctx_set_tools(CtxGauge *g, const ToolRegistry *tools);
void ctx_note_usage(CtxGauge *g, const Conv *c, size_t prompt_tokens);

void ctx_model_changed(CtxGauge *g);

void ctx_set_window(CtxGauge *g, size_t window);

b8 ctx_over(const CtxGauge *g, const Conv *c, u32 percent);

size_t ctx_compact_split(const CtxGauge *g, const Conv *c);

b8 ctx_compact_worth(const CtxGauge *g, const Conv *c, size_t keep);

b8 ctx_elide_due(const CtxGauge *g, const Conv *c, u32 percent, size_t *gain);


/* ---- prompt cache guard --------------------------------------------------
 * The provider replays the whole conversation on every request and keeps the
 * prefix of the previous one, matched from the first byte. Anything that
 * rewrites text already sent throws that prefix away and rebuilds it at
 * 12.5x what reading it back would have cost, so every rewrite is deliberate
 * and every miss has a name.
 *
 * A miss whose cause was stamped is the price of a rewrite that paid for
 * itself. A miss with no cause is a defect: something is rewriting the
 * conversation that nobody declared, and the tool loop stops rather than
 * spend a session's budget rebuilding the same prefix round after round.
 */
typedef enum {
    CACHE_CAUSE_NONE = 0,
    CACHE_CAUSE_FIRST,
    CACHE_CAUSE_ELIDE,
    CACHE_CAUSE_COMPACT,
    CACHE_CAUSE_MODE,
    CACHE_CAUSE_PERMISSIONS,
    CACHE_CAUSE_TOOLS,
    CACHE_CAUSE_MODEL,
    CACHE_CAUSE_MEDIA,
    CACHE_CAUSE_RESUME,
    CACHE_CAUSE_TTL,
    CACHE_CAUSE_TRAIL,
    CACHE_CAUSE_VERSION,
    CACHE_CAUSE_EDIT,
} CacheCause;

typedef struct {
    size_t expect_tokens;
    size_t older_tokens[AGENT_CACHE_HISTORY];
    f64 last_send_s;
    CacheCause cause;
    size_t freed_tokens;
    size_t misses;
    size_t wasted_tokens;
    b8 armed;
    b8 warm;
    f64 last_request_s;
    b8 cached;
} CacheGuard;

Str cache_cause_name(CacheCause cause);

void ctx_sync(const CtxGauge *g, const Conv *c);


typedef enum {
    TUI_PLAIN = 0,
    TUI_HEADING,
    TUI_CODE,
    TUI_QUOTE,
    TUI_BOLD,
    TUI_EMPH,
    TUI_MONO,
    TUI_MARKER,
    TUI_STRIKE,
    TUI_REASON
} TuiStyle;

typedef enum {
    YHL_HINT_MARKDOWN_ALIAS = YHL_HINT_ALIAS,
    YHL_HINT_PATH = YHL_HINT_FILENAME,
} YhlHintKind;

typedef struct {
    u32 start, end;
    u8 semantic;
} YhlRun;
typedef struct {
    YhlRun run[YHL_RUN_MAX];
    size_t n;
} YhlResult;

void highlight_init(const char *argv0);
b8 highlight_request(YhlHintKind kind, Str hint, Str source, YhlResult *result);
void highlight_close(void);
typedef struct {
    Str name;
    Str desc;
} TuiCmd;

TuiCmd tui_separator(Str label);
typedef struct {
    size_t off, n;
} TuiMark;
void tui_set_commands(const TuiCmd *cmds, size_t n);

typedef struct {
    Str alias;
    Str name;
} TuiAlias;
void tui_set_aliases(const TuiAlias *aliases, size_t n);

typedef enum { TUI_PICK_FIRST = 0, TUI_PICK_LAST } TuiPickAnchor;

typedef enum {
    TUI_STATUS_STATE,
    TUI_STATUS_MODEL,
    TUI_STATUS_REASONING,
    TUI_STATUS_PROVIDER,
    TUI_STATUS_CWD,
    TUI_STATUS_CONTEXT,
    TUI_STATUS_COPY,
    TUI_STATUS_PERMISSIONS,
    TUI_STATUS_TODO,
    TUI_STATUS_CACHE,
    TUI_STATUS_N
} TuiStatusItem;

#define TUI_PICK_NONE ((size_t)-1)

void tui_keep_visible(size_t off);
b8 tui_pick(Str title, const TuiCmd *items, size_t n, TuiPickAnchor anchor,
            size_t start, size_t *out);

b8 tui_pick_timed(Str title, const TuiCmd *items, size_t n,
                  TuiPickAnchor anchor, size_t start, i32 timeout_ms,
                  size_t *out, b8 *expired, b8 *amended);

typedef enum {
    TUI_PICK_FAVORITE,
    TUI_PICK_CONFIGURE,
    TUI_PICK_OTHER_VALUE,
    TUI_PICK_DELETE,
    TUI_PICK_SMALL,
    TUI_PICK_KEY_N
} TuiPickKey;

#define TUI_KEY_ENTER          "Enter"
#define TUI_KEY_ESC            "Esc"
#define TUI_KEY_TAB            "Tab"
#define TUI_KEY_SPACE          "Space"
#define TUI_KEY_UP             "Up"
#define TUI_KEY_DOWN           "Down"
#define TUI_KEY_LEFT           "Left"
#define TUI_KEY_RIGHT          "Right"
#define TUI_KEY_FIND           "Ctrl-R"
#define TUI_KEY_EDITOR         "Ctrl-G"
#define TUI_KEY_ATTACH         "Ctrl-V"
#define TUI_KEY_TASK           "Ctrl-O"
#define TUI_KEY_REASONING_NEXT "Alt-T"
#define TUI_KEY_REASONING_PREV "Alt-Shift-T"
#define TUI_KEY_MODEL_NEXT     "Alt-M"
#define TUI_KEY_MODEL_PREV     "Alt-Shift-M"
#define TUI_KEY_FAVORITE       "Ctrl-F"
#define TUI_KEY_CONFIGURE      "Ctrl-E"
#define TUI_KEY_OTHER_VALUE    "Ctrl-O"
#define TUI_KEY_DELETE         "Ctrl-X"
#define TUI_KEY_SMALL          "Ctrl-S"

typedef struct {
    size_t (*act)(void *ud, size_t row, size_t *moved);
    void *ud;
    TuiPickKey key;
} TuiPickBinding;
typedef struct {
    TuiCmd *rows;
    size_t max;
    const TuiPickBinding *bindings;
    size_t n_bindings;
    Str hint;
} TuiPickAction;

b8 tui_pick_action(Str title, size_t n, size_t search_n, TuiPickAnchor anchor,
                   size_t start, const TuiPickAction *act, size_t *out);
typedef struct {
    TuiCmd *rows;
    TuiMark *marks;
    size_t max;
    size_t (*build)(void *ud);
    void (*act)(void *ud, size_t row, i32 delta);
    void *ud;
} TuiSettings;
void tui_settings(Str title, const TuiSettings *set);
b8 tui_settings_open(Str title, const TuiSettings *set);
void tui_info(Str title, const TuiCmd *rows, size_t n);

b8 tui_info_open(Str title, const TuiCmd *rows, size_t n);

typedef struct {
    Str text;
    const YhlResult *syntax;
    b8 diff;
    b8 muted;
} TuiViewPart;
b8 tui_view_open(Str title, const TuiViewPart *parts, size_t n, size_t start);
size_t tui_key_rows(TuiCmd *rows, size_t max);

b8 tui_ask(Str question, b8 secret, char *out, size_t cap);

b8 tui_ask_edit(Str question, b8 allow_empty, char *inout, size_t cap);

void tui_set_show_ignored(b8 on);
b8 tui_show_ignored(void);

void tui_set_justify(b8 on);
b8 tui_justify(void);

void tui_set_history(History *h);

void tui_start(Str model, Str base_url, b8 missing_key, b8 setup,
               size_t tool_count, b8 show_ignored, b8 justify,
               u64 status_fields, AgentMode mode, b8 plain);
void tui_set_model(Str model);
void tui_set_mode(AgentMode mode);
void tui_set_permissions(PermissionPolicy policy);
void tui_set_provider(Str name);
void tui_set_reasoning(Str effort, b8 has_levels);

void tui_set_setup(b8 on);

void tui_restyle(void);

b8 tui_status_visible(TuiStatusItem item);
void tui_set_status_visible(TuiStatusItem item, b8 visible);
u64 tui_status_fields(void);

#define NO_PROVIDER_HINT \
    STR("no provider yet: type /provider, then \"+ add a provider\"")
#define NO_MODEL_HINT STR("no model yet: type /model and pick one")
void tui_set_setup_hint(Str hint);

typedef enum {
    TUI_COPY_TOO_LARGE = 0,
    TUI_COPY_DONE,
    TUI_COPY_TMUX_UNCONFIRMED,
} TuiCopyResult;
TuiCopyResult tui_copy(Str text);
#define AGENT_TMUX_COPY_NOTICE \
    STR("copied; tmux needs `set -s set-clipboard on` to pass it on")
void tui_desktop_notify(Str text);
void tui_bell(void);
void tui_stop(void);
void tui_set_status(const char *status);
void tui_set_context(size_t tokens, b8 known, b8 exact, size_t window);
void tui_set_todo(size_t done, size_t total);
void tui_set_cache_window(f64 opened_s);
void tui_clear(void);

void tui_clear_transcript(void);

void tui_transcript_detach(void);
void tui_transcript_attach(void);
b8 tui_transcript_detached(void);

void tui_zone_begin(u32 id);
void tui_zone_end(void);

void tui_pin(u32 id);

void tui_anchor_zone(u32 id);
void tui_anchor_view(void);
void tui_restore_anchor(void);

void tui_scroll_to_bottom(void);
void tui_batch_begin(void);
void tui_batch_end(void);
void tui_notice(Str msg);

void tui_find_open(void);

void tui_set_find_expand(void (*fn)(void *ud), void *ud);
void tui_width_fitted(void);
void tui_set_reflow(void (*fn)(void *ud), void *ud);
void tui_set_image_arena(Arena *work);
void tui_block(void);
void tui_tool_nest_begin(void);
void tui_tool_nest_end(void);
void tui_write(Str s);

/* A PNG drawn in the transcript on its own rows, through the kitty graphics
 * protocol. False, with nothing written, when the terminal is not known to
 * draw images, the transcript is detached, or `png` is not a PNG. The image
 * is sent after the first frame that paints one of its rows, so `png` must
 * stay valid until the transcript is reset. Inside tmux, the first call asks
 * tmux whether it passes images on to the terminal. */
b8 tui_image(Str png, u32 w, u32 h);
b8 tui_images_shown(void);

void tui_write_text(Str s);

void tui_write_source(Str s);
void tui_write_muted(Str s);
void tui_write_dim(Str s);
void tui_write_reason(Str s);
void tui_write_tool(Str s);
void tui_write_result(Str s);
void tui_write_error(Str s);
void tui_write_diff_add(Str s);
void tui_write_diff_del(Str s);
void tui_write_diff_add_changed(Str s);
void tui_write_diff_del_changed(Str s);
void tui_write_diff_add_sign(Str s);
void tui_write_diff_del_sign(Str s);

void tui_user_begin(Str timestamp);
void tui_user_end(void);

void tui_write_styled(Str s, TuiStyle style);

size_t tui_body_cols(void);

size_t tui_row_cols(void);

size_t tui_text_cells(Str s);

size_t tui_text_fit(Str s, size_t cells, size_t *used);

b8 tui_is_fullscreen(void);

b8 tui_highlight_enabled(void);
size_t tui_transcript_pos(void);
u64 tui_transcript_epoch(void);
void tui_syntax_add(size_t start, size_t end, u8 semantic);
void tui_syntax_commit(void);

void tui_set_interrupt_flag(volatile sig_atomic_t *flag);
void tui_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

b8 tui_readline(const char *prompt, char *buf, size_t cap, size_t *out_n);

void tui_set_input(Str s);
/* The draft replaced by `s`, with the cursor at byte `cur`, or at the end
 * when `cur` is past it. */
void tui_set_input_at(Str s, size_t cur);
Str tui_input(void);
/* The draft replaced by `s`, cleaned the way a paste is: CRLF to LF, a tab to
 * spaces, control bytes dropped. False, and the draft untouched, when the
 * result does not fit the composer. */
b8 tui_load_input(Str s);
size_t tui_input_cursor(void);
/* The terminal handed to a child that draws on it, and taken back. Nothing
 * paints in between. */
void tui_suspend(void);
void tui_resume(void);
void tui_set_busy(b8 busy);
b8 tui_busy(void);
b8 tui_queued_pending(void);
Str tui_queued_take(void);
void tui_set_busy_command(b8 (*fn)(Str line, void *ud), void *ud);
void tui_activity(Str label);
void tui_activity_since(Str label, f64 since);
void tui_tool_call_progress(size_t received);
void tui_activity_end(void);
void tui_poll_input(void);
void tui_set_tick(b8 (*fn)(void *ud), void *ud);
i32 tui_input_fd(void);

/* ---- markdown ------------------------------------------------------------
 * Renders a message into the transcript: headings, lists, tables, rules,
 * block quotes and fenced code become shapes, inline markup becomes styles,
 * and its markers are dropped. Rendering is incremental except for bounded
 * lines waiting to prove they start a table; `md_end` closes whatever the
 * message left unterminated.
 *
 * `md_set_raw` sends the text through untouched, and so does the absence of
 * a fullscreen UI, where the output is a message rather than a view. */
void md_write(Str delta);
void md_end(void);

void md_set_muted(b8 on);
void md_set_raw(b8 on);
b8 md_raw(void);
b8 md_muted(void);


void render_tool_call(Str name, Str args, Arena *scratch, u32 id, b8 expanded,
                      const Conv *c, size_t slot);
Str render_patch_target(Str patch, Arena *scratch);
/* True for a write or patch call whose result says it failed or was denied:
 * such a call draws the capped preview instead of the whole content. */
b8 render_unapplied(Str name, Str result);
/* True when a call drawn before its result looks different once the result
 * is in: an unapplied write or patch, or a patch that now has line numbers. */
b8 render_call_changes(Str name, Str result);
void render_batch_child_call(Str name, Str args, Arena *scratch, u32 id,
                             b8 expanded, const Conv *c, size_t slot);

void render_shell_call(Str cmd, u32 id, b8 expanded);

void render_tool_result(Str name, Str args, Str result, Arena *scratch, u32 id,
                        b8 expanded, u32 ms);
void render_batch_child_result(Str name, Str args, Str result, Arena *scratch,
                               u32 id, b8 expanded, u32 ms);

void render_plan(Str plan);
void render_question(Str question);
void render_note(Str note);
void render_versions(size_t shown, size_t total, b8 interrupted);
void render_task_header(u32 id, Str label, Str model, Str provider, b8 small,
                        b8 live);
Str render_call_text(Str name, Str args, Arena *scratch, size_t *shown,
                     YhlResult *syntax, b8 unapplied);
Str render_result_text(Str name, Str args, Str result, Arena *scratch,
                       size_t *shown, YhlResult *syntax);
Str render_shell_text(Str cmd, size_t *shown, YhlResult *syntax);
/* Syntax runs for a unified diff, file by file, keyed by the +++ path. */
void render_diff_syntax(Str diff, Arena *scratch, YhlResult *out);

void render_set_verbose(b8 on);
b8 render_verbose(void);
void render_set_side_by_side(b8 on);
b8 render_side_by_side(void);

#endif
