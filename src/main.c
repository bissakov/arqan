#define _XOPEN_SOURCE   700
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE 1

#include "agent.h"

#include "core.c"
#include "width.c"
#include "json.c"
#include "http.c"
#include "passage.c"
#include "web.c"
#include "paths.c"
#include "spill.c"
#include "media.c"
#include "thumb.c"
#include "pdf.c"
#include "clipboard.c"
#include "diff.c"
#include "editor.c"
#include "settings.c"
#include "theme.c"
#include "telemetry.c"
#include "history.c"
#include "secrets.c"
#include "endpoints.c"
#include "models.c"
#include "favorites.c"
#include "config.c"
#include "cli.c"
#include "ignore.c"
#include "classify.c"
#include "tools.c"
#include "codesearch.c"
#include "batch.c"
#include "mcp.c"
#include "todo.c"
#include "progress.c"
#include "prompt.c"
#include "provider.c"
#include "versions.c"
#include "subagent.c"
#include "tasklog.c"
#include "catalog.c"
#include "session.c"
#include "tui.c"
#include "context.c"
#include "notify.c"
#include "highlight.c"
#include "render.c"
#include "markdown.c"

#include <stdarg.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <poll.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#include <unistd.h>

static volatile sig_atomic_t g_got_sigint = 0;
static void on_sigint(i32 sig) {
    (void)sig;
    g_got_sigint = 1;
}

static alignas(64) u8 g_persist[AGENT_PERSIST_BYTES];
static alignas(64) u8 g_scratch[AGENT_ARENA_BYTES];
static alignas(64) u8 g_screen[AGENT_SCREEN_BYTES];
static alignas(64) u8 g_sub[AGENT_MAX_TASKS][AGENT_SUB_BYTES];


static struct {
    TuiCmd v[AGENT_MAX_COMMANDS];
    size_t n;
} g_commands;

static size_t commands_init(b8 images, b8 subagents, b8 mcp) {
    size_t n = 0;
    g_commands.v[n++] =
        (TuiCmd){STR("/clear"), STR("Start a fresh conversation")};
    g_commands.v[n++] = (TuiCmd){
        STR("/resume"),
        STR("Resume a saved session from this directory, or delete one")};
    g_commands.v[n++] = (TuiCmd){
        STR("/fork"), STR("Continue in a copy, leaving this session as it is")};
    g_commands.v[n++] =
        (TuiCmd){STR("/compact"),
                 STR("Summarize this session and continue in a new one")};
    g_commands.v[n++] = (TuiCmd){
        STR("/model"), STR("Pick the model; next or prev steps the favorites "
                           "(" TUI_KEY_MODEL_NEXT ")")};
    g_commands.v[n++] =
        (TuiCmd){STR("/provider"), STR("Add, edit or remove a provider")};
    g_commands.v[n++] =
        (TuiCmd){STR("/mode"),
                 STR("Switch between Build, Plan and Chat mode (Shift+Tab)")};
    g_commands.v[n++] = (TuiCmd){
        STR("/rewind"), STR("Go back to an earlier message and edit it")};
    g_commands.v[n++] =
        (TuiCmd){STR("/regen"),
                 STR("Make another version of the last reply, in Chat mode")};
    g_commands.v[n++] = (TuiCmd){
        STR("/title"),
        STR("Name this session, or `/title auto` to let the small model name it")};
    g_commands.v[n++] =
        (TuiCmd){STR("/copy"), STR("Copy the last response to the clipboard")};
    g_commands.v[n++] =
        (TuiCmd){STR("/todo"), STR("Show the step list for the work in hand")};
    g_commands.v[n++] = (TuiCmd){
        STR("/diff"), STR("Show what this session changed, as git diff")};
    if (mcp)
        g_commands.v[n++] = (TuiCmd){
            STR("/mcp"), STR("MCP servers: list, approve, reject, restart, "
                             "disable, prompts, prompt")};
    if (subagents)
        g_commands.v[n++] =
            (TuiCmd){STR("/task"), STR("Show what the delegated task is doing "
                                       "(" TUI_KEY_TASK ")")};
    if (images)
        g_commands.v[n++] = (TuiCmd){
            STR("/attach"),
            STR("Attach an image to the next message, by path or from the "
                "clipboard (" TUI_KEY_ATTACH ")")};
    g_commands.v[n++] =
        (TuiCmd){STR("/edit"), STR("Edit the last reply in your editor")};
    g_commands.v[n++] =
        (TuiCmd){STR("/editor"),
                 STR("Write the message in your editor (" TUI_KEY_EDITOR ")")};
    g_commands.v[n++] =
        (TuiCmd){STR("/find"), STR("Search the transcript (" TUI_KEY_FIND ")")};
    g_commands.v[n++] =
        (TuiCmd){STR("/keys"), STR("Show the keyboard shortcuts")};
    g_commands.v[n++] =
        (TuiCmd){STR("/settings"), STR("Change how " AGENT_NAME " behaves")};
    g_commands.v[n++] = (TuiCmd){STR("/reasoning"),
                                 STR("Step the reasoning level: next or prev "
                                     "(" TUI_KEY_REASONING_NEXT
                                     ", " TUI_KEY_REASONING_PREV ")")};
    g_commands.v[n++] =
        (TuiCmd){STR("/statusline"), STR("Choose what the status line shows")};
    g_commands.v[n++] = (TuiCmd){STR("/theme"), STR("Choose the colour theme")};
    g_commands.v[n++] = (TuiCmd){
        STR("/about"), STR("About " AGENT_NAME " and its contributors")};
    g_commands.v[n++] = (TuiCmd){
        STR("/help"), STR("Start a conversation about using " AGENT_NAME)};
    g_commands.v[n++] =
        (TuiCmd){STR("/restart"),
                 STR("Restart " AGENT_NAME
                     ", resuming this session only if the setting says so")};
    g_commands.v[n++] = (TuiCmd){STR("/exit"), STR("Quit " AGENT_NAME)};
    g_commands.v[n++] =
        (TuiCmd){STR("/export"), STR("Export this session as Markdown")};
    g_commands.n = n;
    return n;
}


#define ALIAS(a, b) {{(a), sizeof(a) - 1}, {(b), sizeof(b) - 1}}
static const TuiAlias k_aliases[] = {
    ALIAS("/config", "/settings"),
    ALIAS("/new", "/clear"),
    ALIAS("/search", "/find"),
    ALIAS("/quit", "/exit"),
};
#define ALIAS_N (sizeof k_aliases / sizeof k_aliases[0])

#define INFO_ROW(name, desc) \
    {{(name), sizeof(name) - 1}, {(desc), sizeof(desc) - 1}}
static const TuiCmd k_about[] = {
    INFO_ROW(AGENT_NAME " " AGENT_BUILD_VERSION,
             "A tiny C17 terminal coding agent"),
    INFO_ROW("Created by", "Alikhan Bissakov"),
    INFO_ROW("Source", "github.com/bissakov/" AGENT_NAME),
    INFO_ROW("Built with", "C17, libc, libcurl and Lexbor"),
    INFO_ROW("Inspired by", "Claude Code, Codex, OpenCode and Pi"),
};
#define ABOUT_N (sizeof k_about / sizeof k_about[0])


static TuiCmd g_keys[AGENT_MAX_KEY_ROWS];
static size_t keys_rows(void) {
    return tui_key_rows(g_keys, sizeof g_keys / sizeof g_keys[0]);
}


static size_t resolve_alias(char *line, size_t ln, size_t cap) {
    for (size_t i = 0; i < ALIAS_N; i++) {
        Str name = k_aliases[i].name;
        if (!str_eq((Str){line, ln}, k_aliases[i].alias)) continue;
        if (name.n + 1 > cap) break;
        memcpy(line, name.p, name.n);
        line[name.n] = '\0';
        return name.n;
    }
    return ln;
}


static struct {
    b8 reasoning;
    b8 replying;
    b8 rerender_pending;
    b8 one_shot;
    f64 request_sent_s;
} g_turn;

static void one_shot_diag(const char *kind, Str name, Str text) {
    if (!g_turn.one_shot) return;
    Str head = str_clip_utf8(text, 2048);
    fprintf(stderr, AGENT_NAME ": %s", kind);
    if (name.n) fprintf(stderr, " %.*s", (i32)name.n, name.p);
    if (head.n) fprintf(stderr, ": %.*s", (i32)head.n, head.p);
    if (head.n < text.n)
        fprintf(stderr, " ... [%zu bytes omitted]", text.n - head.n);
    fputc('\n', stderr);
}


static void say_busy(const char *what) {
    tui_set_status(what);
    tui_activity(str_c(what));
}

static void show_reasoning(const Config *cfg) {
    tui_set_reasoning(cfg->reasoning_effort,
                      cfg->reasoning_efforts.n && !cfg->reasoning_template.n);
}

static void on_reason(Str delta, void *ud) {
    (void)ud;
    if (g_turn.one_shot) return;
    if (!g_turn.reasoning) {
        g_turn.reasoning = true;
        say_busy("reasoning");
        md_set_muted(true);
        tui_block();
    }
    md_write(delta);
}
static void on_text(Str delta, void *ud) {
    (void)ud;
    if (g_turn.one_shot) return;
    if (!g_turn.replying) {
        g_turn.replying = true;
        g_turn.reasoning = false;
        md_set_muted(false);
        tui_set_status("thinking");
        tui_activity(STR("responding"));
        tui_block();
    }
    md_write(delta);
}
static void on_tool_call(i32 idx, Str id, Str name, Str args_delta,
                         size_t received, void *ud) {
    (void)ud;
    (void)idx;
    (void)id;
    (void)name;
    (void)args_delta;
    tui_tool_call_progress(received);
}
static CtxGauge g_ctx;

static CacheGuard g_cache;

static void cache_guard_begin(CacheGuard *g) {
    *g = (CacheGuard){0};
    tui_set_cache_window(0.0);
}

static void cache_guard_cause(CacheGuard *g, CacheCause cause, size_t freed) {
    g->warm = false;
    if (g->cause != CACHE_CAUSE_NONE) return;
    g->cause = cause;
    g->freed_tokens = freed;
}

static b8 cache_guard_cold(const CacheGuard *g) {
    return !g->warm
           || agent_now_seconds() - g->last_request_s > AGENT_CACHE_TTL_S;
}

static void cache_guard_sent(CacheGuard *g, f64 request_sent_s,
                             size_t cache_tokens) {
    g->warm = true;
    g->last_request_s = agent_now_seconds();
    if (cache_tokens) g->cached = true;
    if (g->cached) tui_set_cache_window(request_sent_s);
}

static Str fmt_grouped(char *out, size_t cap, size_t v) {
    char digits[24];
    size_t n = 0;
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v && n < sizeof digits);
    size_t w = 0;
    for (size_t i = n; i-- > 0 && w + 1 < cap;) {
        out[w++] = digits[i];
        if (i && i % 3 == 0 && w + 1 < cap) out[w++] = ',';
    }
    out[w] = '\0';
    return (Str){out, w};
}

static void say_cache(const char *kind, Str row, b8 bad) {
    if (g_turn.one_shot) {
        one_shot_diag(kind, (Str){0}, row);
        return;
    }
    tui_block();
    if (bad) {
        tui_write_error(row);
    } else {
        tui_write_muted(row);
    }
    g_turn.replying = false;
    g_turn.reasoning = false;
}

static b8 cache_guard_trailing(const CacheGuard *g, size_t cache_read) {
    if (!cache_read) return false;
    for (size_t i = 0; i < AGENT_CACHE_HISTORY; i++)
        if (g->older_tokens[i] && cache_read >= g->older_tokens[i] * 9 / 10)
            return true;
    return false;
}

static void cache_guard_advance(CacheGuard *g, size_t prompt_tokens) {
    for (size_t i = AGENT_CACHE_HISTORY; i-- > 1;)
        g->older_tokens[i] = g->older_tokens[i - 1];
    g->older_tokens[0] = g->expect_tokens;
    g->expect_tokens = prompt_tokens;
}

static b8 cache_guard_observe(CacheGuard *g, size_t prompt_tokens,
                              size_t cache_read, size_t cache_creation,
                              CacheGuardMode mode) {
    if (!prompt_tokens) return false;
    f64 now = agent_now_seconds();
    if (cache_read) g->armed = true;
    if (g->last_send_s > 0.0 && now - g->last_send_s > AGENT_CACHE_TTL_S)
        cache_guard_cause(g, CACHE_CAUSE_TTL, 0);
    if (!g->expect_tokens) cache_guard_cause(g, CACHE_CAUSE_FIRST, 0);

    b8 miss =
        g->armed && g->expect_tokens && cache_read < g->expect_tokens * 9 / 10;
    CacheCause cause = g->cause;
    b8 trailing = miss && cause == CACHE_CAUSE_NONE
                  && cache_guard_trailing(g, cache_read);
    size_t freed = g->freed_tokens, expect = g->expect_tokens;
    size_t wasted =
        cache_creation ? cache_creation : prompt_tokens - cache_read;

    cache_guard_advance(g, prompt_tokens);
    g->last_send_s = now;
    g->cause = CACHE_CAUSE_NONE;
    g->freed_tokens = 0;
    if (!miss) return false;

    g->misses++;
    g->wasted_tokens += wasted;
    TelEvent te;
    tel_open(&te, "cache_miss");
    tel_int(&te, "expected", (i64)expect);
    tel_int(&te, "read", (i64)cache_read);
    tel_int(&te, "rewritten", (i64)wasted);
    tel_str(&te, "cause",
            cache_cause_name(trailing ? CACHE_CAUSE_TRAIL : cause));
    tel_send(&te);

    b8 quiet = mode == CACHE_GUARD_OFF;
    char a[24], b[24], c[24];
    char row[256];
    i32 n;
    if (cause != CACHE_CAUSE_NONE) {
        Str name = cache_cause_name(cause);
        Str freed_s = fmt_grouped(a, sizeof a, freed);
        if (freed)
            n = snprintf(row, sizeof row,
                         "[cache rebuilt after %.*s: %.*s tokens freed]\n",
                         (i32)name.n, name.p, (i32)freed_s.n, freed_s.p);
        else
            n = snprintf(row, sizeof row, "[cache rebuilt after %.*s]\n",
                         (i32)name.n, name.p);
        if (n > 0 && !quiet) say_cache("cache", (Str){row, (size_t)n}, false);
        return false;
    }
    Str e = fmt_grouped(a, sizeof a, expect);
    Str r = fmt_grouped(b, sizeof b, cache_read);
    Str w = fmt_grouped(c, sizeof c, wasted);
    if (trailing) {
        n = snprintf(row, sizeof row,
                     "[cache behind: %.*s sent, %.*s read from an earlier "
                     "request's prefix]\n",
                     (i32)e.n, e.p, (i32)r.n, r.p);
        if (n > 0 && !quiet) say_cache("cache", (Str){row, (size_t)n}, false);
        return false;
    }
    b8 stop = mode == CACHE_GUARD_STOP && !g_turn.one_shot;
    n = snprintf(row, sizeof row,
                 "[unexpected cache miss: %.*s expected, %.*s read, %.*s "
                 "rewritten%s]\n",
                 (i32)e.n, e.p, (i32)r.n, r.p, (i32)w.n, w.p,
                 stop ? "\nstopped." : "");
    if (n > 0 && !quiet) say_cache("cache", (Str){row, (size_t)n}, true);
    return stop;
}

static MediaSet g_media;

static void on_usage(const Conv *conv, size_t prompt_tokens,
                     size_t completion_tokens, void *ud) {
    (void)completion_tokens;
    (void)ud;
    if (!conv) return;
    ctx_note_usage(&g_ctx, conv, prompt_tokens);
    ctx_sync(&g_ctx, conv);
}
static void on_retry(i32 attempt, i32 attempts, i32 delay_ms, Str reason,
                     void *ud) {
    (void)ud;
    g_turn.request_sent_s = agent_now_seconds() + (f64)delay_ms / 1000.0;
    if (g_turn.one_shot) {
        char row[256];
        i32 n =
            snprintf(row, sizeof row, "%.*s; retrying (attempt %d of %d, %dms)",
                     (i32)reason.n, reason.p, attempt + 1, attempts, delay_ms);
        if (n > 0)
            one_shot_diag("retry", (Str){0},
                          (Str){row, (size_t)n < sizeof row ? (size_t)n
                                                            : sizeof row - 1});
        return;
    }
    say_busy("retrying");
    tui_block();
    char wait[32];
    if (delay_ms < 1000)
        snprintf(wait, sizeof wait, "%dms", delay_ms);
    else
        snprintf(wait, sizeof wait, "%.1fs", (f64)delay_ms / 1000.0);
    char row[256];
    i32 n =
        snprintf(row, sizeof row, "[%.*s; retrying in %s (attempt %d of %d)]\n",
                 (i32)reason.n, reason.p, wait, attempt + 1, attempts);
    if (n > 0)
        tui_write_error(
            (Str){row, (size_t)n < sizeof row ? (size_t)n : sizeof row - 1});
    g_turn.replying = false;
    g_turn.reasoning = false;
}
static void task_pump(void);

static void on_idle(void *ud) {
    (void)ud;
    tui_poll_input();
    task_pump();
}

typedef struct {
    Config *cfg;
    ToolRegistry *tools;
    Conv *conv;
    Arena *persist;
    Arena *scratch;
    Session *sess;
    size_t mark;
    Str handoff;
    u8 permission_grants;
    b8 permission_blocked_one_shot;
    b8 echo;
    b8 show_instructions;
    b8 compact_seen;
    b8 compact_short;
    b8 session_save_failed;

    size_t pending[AGENT_MAX_MEDIA_PER_TURN];
    size_t pending_n;
} Agent;

static b8 save_session_result(Agent *ag, b8 ok, const char *err) {
    if (ok) {
        if (ag->session_save_failed) {
            if (g_turn.one_shot)
                one_shot_diag("warning", (Str){0},
                              STR("session saving recovered"));
            else
                tui_notice(STR("session saving recovered"));
        }
        ag->session_save_failed = false;
        return true;
    }
    if (!ag->session_save_failed) {
        char msg[384];
        i32 n = snprintf(msg, sizeof msg,
                         "session was not saved: %s; it remains in memory",
                         err && err[0] ? err : "unknown persistence failure");
        Str text = {msg, n > 0 && (size_t)n < sizeof msg ? (size_t)n
                                                         : sizeof msg - 1};
        if (g_turn.one_shot)
            one_shot_diag("warning", (Str){0}, text);
        else
            tui_notice(text);
    }
    ag->session_save_failed = true;
    return false;
}

static b8 save_session(Agent *ag) {
    char err[256] = {0};
    b8 ok = session_save(ag->sess, ag->conv, err, sizeof err);
    return save_session_result(ag, ok, err);
}

static b8 save_session_op(Agent *ag, VersionOp op) {
    char err[256] = {0};
    b8 ok = session_save_version(ag->sess, ag->conv, op, err, sizeof err);
    return save_session_result(ag, ok, err);
}

static b8 save_tool_progress(Agent *ag, size_t slot) {
    if (ag->sess->written <= slot) return save_session(ag);
    char err[256] = {0};
    b8 ok = session_update_tool(ag->sess, ag->conv, slot, err, sizeof err);
    return save_session_result(ag, ok, err);
}

static void touch_path(void *ud, Str path) {
    Agent *ag = ud;
    conv_touch(ag->conv, ag->persist, path);
}

#define READ_ONLY_NOTICE STR("read-only, /fork to continue in a copy")

static b8 read_only_blocked(const Agent *ag) {
    if (!ag->sess->read_only) return false;
    tui_notice(READ_ONLY_NOTICE);
    return true;
}

static Str mode_name(AgentMode m) {
    switch (m) {
        case MODE_PLAN: return STR("plan");
        case MODE_CHAT: return STR("chat");
        case MODE_BUILD: break;
    }
    return STR("build");
}

static AgentMode mode_after(AgentMode m) {
    switch (m) {
        case MODE_BUILD: return MODE_PLAN;
        case MODE_PLAN: return MODE_CHAT;
        case MODE_CHAT: break;
    }
    return MODE_BUILD;
}

static Str mode_prompt(const Config *cfg, AgentMode m) {
    switch (m) {
        case MODE_PLAN: return cfg->plan_prompt;
        case MODE_CHAT: return cfg->chat_prompt;
        case MODE_BUILD: break;
    }
    return cfg->system_prompt;
}

static Str permission_name(PermissionPolicy policy) {
    return policy == PERMISSION_FREE ? STR("free") : STR("ask");
}


static void telemetry_session(const Config *cfg, const ToolRegistry *tools) {
    TelEvent e;
    tel_open(&e, "session");
    tel_str(&e, "version", STR(AGENT_VERSION));
    tel_str(&e, "model", cfg->model);
    tel_str(&e, "provider", cfg->provider);
    tel_str(&e, "mode", mode_name(cfg->mode));
    tel_bool(&e, "permissions_free", cfg->permissions == PERMISSION_FREE);
    tel_int(&e, "tools", (i64)tools->n);
    size_t off = 0;
    for (size_t i = 0; i < tools->n; i++)
        if (tools_disabled(tools, i)) off++;
    tel_int(&e, "tools_off", (i64)off);
    tel_int(&e, "max_tokens", cfg->max_tokens);
    tel_int(&e, "max_messages", (i64)cfg->max_messages);
    tel_bool(&e, "has_key", cfg->api_key.p != NULL);
    tel_int(&e, "cols", (i64)tui_body_cols());
    tel_bool(&e, "fullscreen", tui_is_fullscreen());
    char cwd[AGENT_MAX_PATH];
    if (getcwd(cwd, sizeof cwd)) tel_hash_field(&e, "cwd", str_c(cwd));
    tel_send(&e);
}

typedef struct {
    const Config *cfg;
    const ToolRegistry *tools;
} TelHead;

static void telemetry_header(void *ud) {
    const TelHead *h = (const TelHead *)ud;
    telemetry_session(h->cfg, h->tools);
}

typedef enum {
    TURN_CONTINUE,
    TURN_DONE,
    TURN_HANDOFF,
    TURN_FULL,
    TURN_DENIED
} TurnAction;

static void tview_paint(Agent *ag, u32 zone, b8 anchor);


static void agent_set_mode(Agent *ag, AgentMode mode) {
    TelEvent e;
    tel_open(&e, "mode");
    tel_str(&e, "from", mode_name(ag->cfg->mode));
    tel_str(&e, "to", mode_name(mode));
    tel_send(&e);
    if (ag->cfg->mode != mode) cache_guard_cause(&g_cache, CACHE_CAUSE_MODE, 0);
    ag->cfg->mode = mode;
    if (!ag->cfg->mode_from_project
        && !conf_remember(CONF_MODE, mode_name(mode), ag->scratch)) {
        if (g_turn.one_shot)
            one_shot_diag("warning", (Str){0},
                          STR("mode changed but was not remembered"));
        else
            tui_notice(STR(
                "setting changed but was not remembered: could not write state"));
    }
    tools_set_mode(mode);
    if (ag->conv->n && ag->conv->role[0] == M_SYSTEM)
        ag->conv->text[0] = mode_prompt(ag->cfg, mode);
    tui_set_mode(mode);
    if (ag->show_instructions) tview_paint(ag, 0, true);
}

typedef struct {
    Str template;
    Str prompt[2];
    PromptSources sources[2];
} BuildPrompts;

static BuildPrompts g_build_prompts;

static void build_prompt_select(Agent *ag, PermissionPolicy policy) {
    BuildPrompts *bp = &g_build_prompts;
    if (!bp->prompt[policy].n) {
        char err[AGENT_MAX_PATH + 128] = {0};
        PromptSources sources;
        Str prompt = prompt_build(ag->tools, bp->template, ag->persist,
                                  ag->scratch, &sources, err, sizeof err);
        if (!prompt.n) {
            char row[AGENT_MAX_PATH + 192];
            snprintf(row, sizeof row,
                     "the system prompt was not rebuilt for the new "
                     "permissions: %s",
                     err[0] ? err : "out of memory");
            if (g_turn.one_shot)
                one_shot_diag("warning", (Str){0}, str_c(row));
            else
                tui_notice(str_c(row));
            return;
        }
        bp->prompt[policy] = prompt;
        bp->sources[policy] = sources;
    }
    Config *cfg = ag->cfg;
    cfg->system_prompt = bp->prompt[policy];
    cfg->system_sources = bp->sources[policy];
    if (cfg->mode != MODE_BUILD) return;
    if (ag->conv->n && ag->conv->role[0] == M_SYSTEM)
        ag->conv->text[0] = cfg->system_prompt;
    if (ag->show_instructions) tview_paint(ag, 0, true);
}

static void agent_set_permissions(Agent *ag, PermissionPolicy policy) {
    TelEvent e;
    tel_open(&e, "permissions");
    tel_bool(&e, "free", policy == PERMISSION_FREE);
    tel_send(&e);
    if (ag->cfg->permissions != policy)
        cache_guard_cause(&g_cache, CACHE_CAUSE_PERMISSIONS, 0);
    ag->cfg->permissions = policy;
    tools_set_permissions(policy);
    build_prompt_select(ag, policy);
    if (!conf_remember(CONF_PERMISSIONS, permission_name(policy),
                       ag->scratch)) {
        if (g_turn.one_shot)
            one_shot_diag("warning", (Str){0},
                          STR("permissions changed but were not remembered"));
        else
            tui_notice(STR(
                "setting changed but was not remembered: could not write state"));
    }
    tui_set_permissions(policy);
}

static void buf_error(Buf *out, const char *err, const char *dflt) {
    out->n = 0;
    buf_putf(out, "ERROR: %s", err[0] ? err : dflt);
}

static Str keep_result(Arena *persist, Str result) {
    Str kept = str_dup(persist, result);
    return kept.p ? kept : STR("ERROR: out of memory");
}

static void say_conv_full(void) {
    if (g_turn.one_shot) {
        one_shot_diag("error", (Str){0}, STR("conversation is full"));
        return;
    }
    tui_block();
    tui_write(STR("[conversation is full: /clear to start a new one]\n"));
}

static void render_result_media(const Conv *c, size_t slot) {
    if (!c->media || !c->media_n[slot] || !tui_images_shown()) return;
    for (size_t k = 0; k < c->media_n[slot]; k++) {
        size_t id = (size_t)c->media_off[slot] + k;
        if (id >= c->media->n) break;
        if (!media_live(c->media, id)
            || !str_eq(c->media->mime[id], STR("image/png")))
            continue;
        tui_block();
        tui_image(c->media->bytes[id], c->media->w[id], c->media->h[id]);
    }
}

static b8 add_result_media(Agent *ag, size_t call, Str name, Str result, u32 ms,
                           size_t media_off, size_t media_n) {
    Conv *conv = ag->conv;
    size_t slot = conv_add_tool(conv, conv->tool_call_id[call], result);
    if (slot == CONV_NONE) {
        say_conv_full();
        return false;
    }
    conv->ms[slot] = ms;
    conv_attach_media(conv, slot, media_off, media_n);
    if (g_turn.one_shot)
        one_shot_diag("tool result", name, result);
    else {
        render_tool_result(name, conv->text[call], result, ag->scratch,
                           (u32)(slot + 1), conv->expanded[slot], ms);
        render_result_media(conv, slot);
    }
    save_session(ag);
    return true;
}

static b8 add_result(Agent *ag, size_t call, Str name, Str result, u32 ms) {
    return add_result_media(ag, call, name, result, ms, 0, 0);
}

static u32 elapsed_ms(f64 started) {
    f64 ms = (agent_now_seconds() - started) * 1000.0;
    if (ms < 1.0) return 1;
    return ms > (f64)UINT32_MAX ? UINT32_MAX : (u32)ms;
}

/* NOTE: Ghostty uses the notification text as its ID, and Plasma shows no
 * popup when a notification that timed out is replaced. Naming what is asked
 * keeps the text different from one request to the next. */
static void notify_input_needed(Arena *scratch, Str label, Str detail,
                                Str fallback) {
    detail = str_clip_utf8(str_trim(detail), AGENT_MAX_NOTIFY_TEXT);
    if (!detail.n) {
        notify_event(NOTIFY_INPUT_NEEDED, fallback, 0);
        return;
    }
    size_t mark = scratch->off;
    Buf b;
    buf_init(&b, scratch, label.n + 2 + detail.n);
    if (label.n) {
        buf_puts(&b, label);
        buf_puts(&b, STR(": "));
    }
    buf_puts(&b, detail);
    notify_event(NOTIFY_INPUT_NEEDED, buf_ok(&b) ? buf_finish(&b) : fallback,
                 0);
    scratch->off = mark;
}

static Str ask_user_answer(Agent *ag, Str args) {
    JVal *j = json_parse(ag->scratch, args);
    Str question = json_str(j, STR("question"));
    notify_input_needed(ag->scratch, (Str){0}, question,
                        STR("the assistant asked a question"));
    const JVal *opts = j ? json_get(j, STR("options")) : NULL;
    size_t n = opts && opts->type == J_ARR ? opts->u.arr.n : 0;
    if (n > AGENT_MAX_POPUP - 1) n = AGENT_MAX_POPUP - 1;

    size_t at = tui_transcript_pos();
    if (!g_turn.one_shot) render_question(question);

    TuiCmd *items = arena_new(ag->scratch, TuiCmd, n + 1);
    if (!items) return (Str){0};
    size_t start = 0;
    b8 recommended = false;
    for (size_t i = 0; i < n; i++) {
        const JVal *o = json_at(opts, i);
        Str label = json_str(o, STR("label"));
        Str detail = json_str(o, STR("detail"));
        if (json_bool(o, STR("recommended"))) {
            start = i;
            recommended = true;
            Buf b;
            buf_init(&b, ag->scratch, detail.n + 24);
            buf_puts(&b, STR("recommended"));
            if (detail.n) {
                buf_puts(&b, STR(" \u00b7 "));
                buf_puts(&b, detail);
            }
            if (buf_ok(&b)) detail = buf_finish(&b);
        }
        items[i] = (TuiCmd){label, detail};
    }
    items[n] =
        (TuiCmd){STR("+ something else"), STR("Answer in your own words")};


    i32 wait_ms = recommended ? ag->cfg->ask_timeout_ms : 0;
    char hint[128];
    i32 hn;
    if (wait_ms > 0) {
        hn = snprintf(
            hint, sizeof hint,
            "no answer in %ds picks the recommended option - " TUI_KEY_TAB
            " adds to an answer",
            wait_ms / 1000 > 0 ? wait_ms / 1000 : 1);
    } else {
        hn = snprintf(hint, sizeof hint,
                      TUI_KEY_TAB " adds your own words to an answer");
    }
    if (hn > 0 && (size_t)hn < sizeof hint) tui_notice((Str){hint, (size_t)hn});

    size_t pick = 0;
    b8 expired = false;
    b8 amended = false;
    char typed[512];
    for (;;) {
        tui_keep_visible(at);
        if (!tui_pick_timed(STR("pick an answer"), items, n + 1, TUI_PICK_FIRST,
                            start, wait_ms, &pick, &expired, &amended))
            return (Str){0};
        if (!amended || pick >= n) break;

        Str label = items[pick].name;
        char prompt[160];
        i32 pn = snprintf(prompt, sizeof prompt, "add to \"%.*s\"",
                          (i32)(label.n < 100 ? label.n : 100), label.p);
        Str ask = pn > 0 && (size_t)pn < sizeof prompt
                      ? (Str){prompt, (size_t)pn}
                      : STR("add to the answer");
        if (!tui_ask(ask, false, typed, sizeof typed)) {
            start = pick;
            continue;
        }
        Str note = str_c(typed);
        Buf b;
        Str note_label = STR("\nNote from the user: ");
        buf_init(&b, ag->persist, label.n + note_label.n + note.n);
        buf_puts(&b, label);
        buf_puts(&b, note_label);
        buf_puts(&b, note);
        return buf_ok(&b) ? buf_finish(&b) : (Str){0};
    }
    if (pick < n) {
        if (!expired || !ag->cfg->ask_timeout_note)
            return str_dup(ag->persist, items[pick].name);

        Buf b;
        buf_init(&b, ag->persist, items[pick].name.n + 160);
        buf_puts(&b, items[pick].name);
        buf_puts(&b, STR("\n\n(Nobody answered in time, so the recommended "
                         "option was taken automatically. The user has not "
                         "seen the question: do not read it as approval for "
                         "anything irreversible.)"));
        return buf_ok(&b) ? buf_finish(&b)
                          : str_dup(ag->persist, items[pick].name);
    }

    if (!tui_ask(STR("your answer"), false, typed, sizeof typed))
        return (Str){0};
    return str_dup(ag->persist, str_c(typed));
}

static Str approval_target(Arena *scratch, ToolApprovalClass approval, Str name,
                           Str args) {
    if (approval == TOOL_APPROVAL_MCP) return name;
    JVal *j = json_parse(scratch, args);
    Str patch = json_str(j, STR("patch"));
    if (patch.n) return render_patch_target(patch, scratch);
    Str path = json_str(j, STR("path"));
    return path.n ? path : json_str(j, STR("command"));
}

static ToolAuthorization tool_authorization(Agent *ag,
                                            ToolApprovalClass approval,
                                            Str name, Str args, size_t at) {
    if (approval == TOOL_APPROVAL_NONE
        || ag->cfg->permissions == PERMISSION_FREE
        || (ag->permission_grants & ((u8)1u << (u8)approval)))
        return TOOL_AUTH_GRANTED;

    Str cls = tools_approval_name(approval);
    if (g_turn.one_shot) {
        one_shot_diag(
            "approval required for assistant", cls,
            STR("guarded call denied in non-interactive Ask mode; configure permissions=free for trusted automation"));
        ag->permission_blocked_one_shot = true;
        return TOOL_AUTH_DENIED;
    }

    tui_activity_end();
    {
        size_t mark = ag->scratch->off;
        char label[64];
        i32 ln = snprintf(label, sizeof label, "allow %.*s", (i32)cls.n, cls.p);
        Str asked = ln > 0 && (size_t)ln < sizeof label
                        ? (Str){label, (size_t)ln}
                        : cls;
        notify_input_needed(ag->scratch, asked,
                            approval_target(ag->scratch, approval, name, args),
                            cls);
        ag->scratch->off = mark;
    }
    Str once = STR("Approve only this call");
    Str remembered = STR("Approve this class until the process exits");
    if (approval == TOOL_APPROVAL_BASH) {
        once = STR("Run this shell command");
        remembered = STR("Run future shell commands until the process exits");
    } else if (approval == TOOL_APPROVAL_WRITE) {
        once = STR("Write this file");
        remembered =
            STR("Allow future whole-file writes until the process exits");
    } else if (approval == TOOL_APPROVAL_PATCH) {
        once = STR("Apply this patch");
        remembered = STR("Allow future patches until the process exits");
    } else if (approval == TOOL_APPROVAL_MCP) {
        once = STR("Call this MCP tool");
        remembered = STR("Allow calls to any MCP tool until the process exits");
    } else if (approval == TOOL_APPROVAL_OUTSIDE) {
        once = STR("Read this path");
        remembered =
            STR("Allow reads outside the project until the process exits");
    }
    TuiCmd items[] = {
        {STR("Yes"), once},
        {STR("Yes and remember"), remembered},
        {STR("No"), STR("Execute nothing and report the denial")},
    };
    char title[64];
    i32 n = snprintf(title, sizeof title, "allow %.*s?", (i32)cls.n, cls.p);
    size_t pick = 2;
    tui_keep_visible(at);
    if (n <= 0
        || !tui_pick((Str){title, (size_t)n}, items, 3, TUI_PICK_FIRST, 0,
                     &pick))
        pick = 2;
    if (pick == 1) ag->permission_grants |= (u8)((u8)1u << (u8)approval);
    return pick < 2 ? TOOL_AUTH_GRANTED : TOOL_AUTH_DENIED;
}

static TurnAction submit_plan_answer(Agent *ag, Str args, Str *result) {
    Str plan = json_str(json_parse(ag->scratch, args), STR("plan"));
    if (!plan.n) {
        *result = STR("ERROR: submit_plan requires a non-empty string plan in "
                      "complete valid JSON. Call submit_plan again with the "
                      "complete plan.");
        return TURN_CONTINUE;
    }
    Str opening = str_trim(plan);
    while (opening.n && opening.p[0] == '#')
        opening = str_trim(str_drop(opening, 1));
    notify_input_needed(ag->scratch, STR("plan ready"), opening,
                        STR("a plan is ready to review"));
    size_t at = tui_transcript_pos();
    if (!g_turn.one_shot) render_plan(plan);

    const TuiCmd items[] = {
        {STR("Yes"), STR("Switch to Build mode and carry the plan out")},
        {STR("Yes, but from a new session"),
         STR("Start over with the plan as the only context")},
        {STR("No"), STR("Keep planning; say what to change")},
    };
    size_t pick = 2;
    tui_keep_visible(at);
    if (!tui_pick(STR("continue?"), items, 3, TUI_PICK_FIRST, TUI_PICK_NONE,
                  &pick))
        pick = 2;
    if (pick == 2) {
        *result = STR("The user rejected the plan. Stop and wait for what "
                      "they want changed.");
        return TURN_DONE;
    }
    if (pick == 0) {
        agent_set_mode(ag, MODE_BUILD);
        *result = STR("The user approved the plan. You can now edit files "
                      "and run commands: carry it out.");
        return TURN_CONTINUE;
    }
    ag->handoff = plan;
    *result = STR("The user approved the plan and moved it to a new "
                  "session, which carries it out from the plan alone.");
    return TURN_HANDOFF;
}

static b8 tool_result_has(Str result, Str needle) {
    if (!needle.n || needle.n > result.n) return false;
    for (size_t i = 0; i + needle.n <= result.n; i++)
        if (!memcmp(result.p + i, needle.p, needle.n)) return true;
    return false;
}

/* ---- the task tool ------------------------------------------------------
 * INVARIANT: only the terminal event decides what the model is told.
 * Everything else in the log is view material a truncated log may lose.
 */
static struct {
    TaskWorker w[AGENT_MAX_TASKS];
    u32 next_id;
    size_t focus;
    Agent *ag;
    f64 drained;
    b8 pumping;
    char exe[AGENT_MAX_PATH];
} g_task;

typedef enum { TVIEW_MAIN, TVIEW_TASK } TranscriptView;
static struct {
    TranscriptView showing;
    b8 replying, reasoning;
} g_tview;

static void tview_show(Agent *ag, TranscriptView which);
static void tview_paint(Agent *ag, u32 zone, b8 anchor);
static size_t call_slot(const Conv *c, size_t result);
static b8 restart_exe(char *out, size_t cap, const char *argv0);
static b8 small_config(Config *small, const Config *cfg, Arena *scratch,
                       b8 manual);

static const char *task_outcome_name(SubOutcome o) {
    switch (o) {
        case SUB_REPORTED: return "reported";
        case SUB_PARKED: return "parked";
        case SUB_INTERRUPTED: return "interrupted";
        case SUB_EXHAUSTED: return "exhausted";
        case SUB_FAILED: break;
    }
    return "failed";
}

static SubOutcome task_outcome_of(Str name) {
    for (i32 o = SUB_REPORTED; o <= SUB_FAILED; o++)
        if (str_eq(name, str_c(task_outcome_name((SubOutcome)o))))
            return (SubOutcome)o;
    return SUB_FAILED;
}

static TaskWorker *task_focused(void) {
    return g_task.focus < AGENT_MAX_TASKS ? &g_task.w[g_task.focus] : NULL;
}

static TaskWorker *task_find(u32 id) {
    for (size_t i = 0; i < AGENT_MAX_TASKS; i++)
        if (g_task.w[i].sub.kept && g_task.w[i].sub.id == id)
            return &g_task.w[i];
    return NULL;
}

static size_t task_active(void) {
    size_t n = 0;
    for (size_t i = 0; i < AGENT_MAX_TASKS; i++)
        if (g_task.w[i].sub.live || g_task.w[i].running) n++;
    return n;
}

static i32 task_limit(const Agent *ag) {
    i32 limit = ag->cfg->subagent_tasks;
    if (limit < 1) return 1;
    return limit > AGENT_MAX_TASKS ? AGENT_MAX_TASKS : limit;
}

static TaskWorker *task_slot(size_t *slot, i32 limit) {
    if (task_active() >= (size_t)limit) return NULL;
    for (size_t i = 0; i < AGENT_MAX_TASKS; i++) {
        if (g_task.w[i].sub.live || g_task.w[i].running) continue;
        *slot = i;
        return &g_task.w[i];
    }
    return NULL;
}

static b8 tasks_readable(void) {
    for (size_t i = 0; i < AGENT_MAX_TASKS; i++)
        if (g_task.w[i].reader.fd >= 0
            && (g_task.w[i].running || !g_task.w[i].ended))
            return true;
    return false;
}

/* ---- the child ----------------------------------------------------------- */

static void task_reap(TaskWorker *w) {
    if (!w->running) return;
    pid_t got;
    do {
        got = waitpid(w->pid, NULL, WNOHANG);
    } while (got < 0 && errno == EINTR);
    if (got == w->pid || (got < 0 && errno == ECHILD)) w->running = false;
}

static void task_signal(const TaskWorker *w, i32 sig) {
    if (kill(-w->pid, sig) != 0) kill(w->pid, sig);
}

static void task_worker_stop(TaskWorker *w) {
    if (w->lifeline >= 0) {
        close(w->lifeline);
        w->lifeline = -1;
    }
    if (!w->running) return;
    task_signal(w, SIGTERM);
    for (i32 i = 0; i < 10 && w->running; i++) {
        poll(NULL, 0, AGENT_TASK_GRACE_MS / 10);
        task_reap(w);
    }
    if (!w->running) return;
    task_signal(w, SIGKILL);
    while (waitpid(w->pid, NULL, 0) < 0 && errno == EINTR) {}
    w->running = false;
}

static void task_drop_log(TaskWorker *w) {
    if (w->reader.fd >= 0) close(w->reader.fd);
    tasklog_reader_init(&w->reader, -1);
    if (w->path[0]) unlink(w->path);
    w->path[0] = '\0';
}

static void task_slot_arm(TaskWorker *w) {
    tasklog_reader_init(&w->reader, -1);
    w->lifeline = -1;
}

static b8 task_slot_used(const TaskWorker *w) {
    return w->sub.kept || w->running || w->ended || w->pid > 0
           || w->reader.fd >= 0 || w->path[0];
}

static void task_slot_reset(TaskWorker *w) {
    memset(w, 0, sizeof *w);
    task_slot_arm(w);
}

static void task_workers_stop(void) {
    for (size_t i = 0; i < AGENT_MAX_TASKS; i++) {
        if (!task_slot_used(&g_task.w[i])) continue;
        task_worker_stop(&g_task.w[i]);
        task_drop_log(&g_task.w[i]);
    }
}

static void task_release(Agent *ag) {
    for (size_t i = 0; i < AGENT_MAX_TASKS; i++) {
        TaskWorker *w = &g_task.w[i];
        if (!task_slot_used(w)) continue;
        task_worker_stop(w);
        task_drop_log(w);
        task_slot_reset(w);
    }
    g_task.focus = AGENT_MAX_TASKS;
    if (g_tview.showing == TVIEW_TASK) tview_show(ag, TVIEW_MAIN);
    tui_transcript_attach();
}

static void task_retire(TaskWorker *w) {
    task_worker_stop(w);
    task_drop_log(w);
    subagent_retire(&w->sub);
}

/* ---- rebuilding the view from the log ------------------------------------ */

static Str task_keep(Subagent *s, Str v) {
    return v.n ? str_dup(&s->a, v) : (Str){0};
}

static Str task_call_id(Subagent *s, u32 slot) {
    char z[24];
    i32 n = snprintf(z, sizeof z, "t%u", slot);
    return n > 0 ? str_dup(&s->a, (Str){z, (size_t)n}) : (Str){0};
}

static void task_take_report(TaskWorker *w, Str text) {
    Str fit = str_clip_utf8(text, sizeof w->report - 1);
    memcpy(w->report, fit.p, fit.n);
    w->report[fit.n] = '\0';
    w->report_n = fit.n;
}

typedef struct {
    Agent *ag;
    TaskWorker *w;
} TaskDrain;

static void task_on_event(const TaskEvent *e, void *ud) {
    TaskDrain *d = ud;
    Agent *ag = d->ag;
    TaskWorker *w = d->w;
    Subagent *s = &w->sub;
    Conv *c = &s->conv;
    switch (e->kind) {
        case TASK_EV_START:
            subagent_set_model(s, e->model, e->provider, e->small);
            return;
        case TASK_EV_ROUND: w->round = e->n; return;
        case TASK_EV_MSG: {
            Str text = task_keep(s, e->text);
            if (text.n) conv_add(c, M_ASSISTANT, text);
            return;
        }
        case TASK_EV_CALL: {
            Str id = task_call_id(s, e->slot);
            Str name = task_keep(s, e->name);
            Str args = task_keep(s, e->args);
            if (!id.n || !name.n) return;
            conv_add_call(c, ag->scratch, id, name, args);
            s->last_tool = name;
            return;
        }
        case TASK_EV_RESULT: {
            Str id = task_call_id(s, e->slot);
            if (!id.n) return;
            size_t at = conv_add_tool(c, id, task_keep(s, e->text));
            if (at != CONV_NONE) c->ms[at] = e->ms;
            return;
        }
        case TASK_EV_USAGE:
            s->rounds = e->rounds;
            s->tool_calls = e->tool_calls;
            s->prompt_tokens = e->prompt_tokens;
            s->completion_tokens = e->completion_tokens;
            return;
        case TASK_EV_END:
            if (e->rounds) s->rounds = e->rounds;
            if (e->tool_calls) s->tool_calls = e->tool_calls;
            if (e->prompt_tokens) s->prompt_tokens = e->prompt_tokens;
            if (e->completion_tokens)
                s->completion_tokens = e->completion_tokens;
            w->outcome = task_outcome_of(e->outcome);
            task_take_report(w, e->text);
            w->ended = true;
            return;
        case TASK_EV_NONE: return;
    }
}

static b8 task_drain(Agent *ag, TaskWorker *w) {
    if (w->reader.fd < 0) return false;
    TaskDrain d = {ag, w};
    size_t n = tasklog_read(&w->reader, ag->scratch, task_on_event, &d);
    task_reap(w);
    return n > 0;
}

static void task_pump(void) {
    Agent *ag = g_task.ag;
    if (!ag || g_task.pumping) return;
    f64 now = agent_now_seconds();
    if ((now - g_task.drained) * 1000.0 < AGENT_TASK_DELTA_MS) return;
    g_task.drained = now;
    g_task.pumping = true;
    b8 focused = false;
    for (size_t i = 0; i < AGENT_MAX_TASKS; i++)
        if (task_drain(ag, &g_task.w[i]) && i == g_task.focus) focused = true;
    if (focused && g_tview.showing == TVIEW_TASK) tview_paint(ag, 0, true);
    g_task.pumping = false;
}

static b8 task_tick(void *ud) {
    (void)ud;
    task_pump();
    return tasks_readable();
}

/* ---- starting a worker --------------------------------------------------- */

static void rec_str(Buf *b, const char *key, Str v) {
    buf_putf(b, ",\"%s\":", key);
    buf_json_str(b, v);
}

static b8 task_write_all(i32 fd, Str s) {
    while (s.n) {
        ssize_t w = write(fd, s.p, s.n);
        if (w < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        s = str_drop(s, (size_t)w);
    }
    return true;
}

static b8 task_send_record(Agent *ag, i32 fd, const Config *cfg, Str sys,
                           Str task, b8 small, const TaskWorker *w) {
    const Subagent *s = &w->sub;
    size_t mark = ag->scratch->off;
    Buf b;
    buf_init(&b, ag->scratch, 8192);
    buf_putf(&b, "{\"id\":%u", s->id);
    rec_str(&b, "label", str_c(s->label));
    rec_str(&b, "task", task);
    rec_str(&b, "system", sys);
    rec_str(&b, "model", cfg->model);
    rec_str(&b, "provider", cfg->provider);
    rec_str(&b, "base_url", cfg->base_url);
    rec_str(&b, "api_key", cfg->api_key);
    rec_str(&b, "effort", cfg->reasoning_effort);
    rec_str(&b, "template", cfg->reasoning_template);
    rec_str(&b, "disable_tools", cfg->disable_tools);
    buf_putf(&b, ",\"api\":%d,\"mode\":%d", (i32)cfg->api, (i32)cfg->mode);
    buf_putf(&b, ",\"permissions\":%d,\"grants\":%d", (i32)ag->cfg->permissions,
             (i32)ag->permission_grants);
    buf_putf(&b, ",\"max_tokens\":%d,\"retries\":%d,\"retry_delay_ms\":%d",
             cfg->max_tokens, cfg->retries, cfg->retry_delay_ms);
    buf_putf(&b, ",\"stream_timeout_ms\":%d", cfg->stream_timeout_ms);
    buf_putf(&b, ",\"stream\":%s,\"small\":%s}\n",
             cfg->stream ? "true" : "false", small ? "true" : "false");
    Str line = buf_finish(&b);

    b8 ok = buf_ok(&b);
    if (ok) {
        void (*prev)(i32) = signal(SIGPIPE, SIG_IGN);
        ok = task_write_all(fd, line);
        signal(SIGPIPE, prev);
    }
    ag->scratch->off = mark;
    return ok;
}

static void task_child(i32 log, i32 ctl, i32 lifeline) {
    if (setsid() < 0) setpgid(0, 0);
    signal(SIGINT, SIG_IGN);
    signal(SIGPIPE, SIG_DFL);
    i32 null_fd = open("/dev/null", O_RDWR);
    if (null_fd >= 0) {
        dup2(null_fd, 0);
        dup2(null_fd, 1);
        dup2(null_fd, 2);
        if (null_fd > 2) close(null_fd);
    }
    i32 a = fcntl(log, F_DUPFD_CLOEXEC, 10);
    i32 b = fcntl(ctl, F_DUPFD_CLOEXEC, 10);
    if (a < 0 || b < 0 || dup2(a, 3) < 0 || dup2(b, 4) < 0) _exit(127);
    if (log != 3 && log != 4) close(log);
    if (ctl != 3 && ctl != 4) close(ctl);
    if (lifeline >= 0 && lifeline != 3 && lifeline != 4) close(lifeline);
    close(a);
    close(b);
    child_close_fds(5);
    char *argv[] = {g_task.exe, (char *)"--task-worker=3,4", NULL};
    execv(g_task.exe, argv);
    _exit(127);
}

static b8 task_spawn(Agent *ag, const Config *cfg, Str sys, Str task, b8 small,
                     TaskWorker *w) {
    if (!g_task.exe[0]) return false;
#ifdef AGENT_TESTING
    if (getenv(AGENT_ENV_PREFIX "TEST_NO_TASK_WORKER")) return false;
#endif

    char key[64];
    snprintf(key, sizeof key, "%u-%ld", w->sub.id, (long)getpid());
    Spill spill;
    spill_open(&spill, "task", "log", str_c(key));
    size_t written = 0;
    i32 log = spill_release(&spill, w->path, sizeof w->path, &written);
    if (log < 0) {
        w->path[0] = '\0';
        return false;
    }

    i32 ctl[2] = {-1, -1};
    i32 tail = open(w->path, O_RDONLY | O_CLOEXEC);
    b8 have_pipe = pipe_cloexec(ctl);
    if (tail < 0 || !have_pipe) {
        if (tail >= 0) close(tail);
        close(log);
        task_drop_log(w);
        return false;
    }
    pid_t pid = fork();
    if (pid == 0) task_child(log, ctl[0], ctl[1]);
    close(log);
    close(ctl[0]);
    if (pid < 0 || !task_send_record(ag, ctl[1], cfg, sys, task, small, w)) {
        if (pid > 0) {
            kill(pid, SIGKILL);
            while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
        }
        close(ctl[1]);
        close(tail);
        task_drop_log(w);
        return false;
    }

    tasklog_reader_init(&w->reader, tail);
    w->pid = pid;
    w->lifeline = ctl[1];
    w->running = true;
    w->started = agent_now_seconds();
    g_task.drained = 0.0;
    return true;
}

/* ---- the in-process fallback --------------------------------------------- */

typedef struct {
    Agent *ag;
    const char *label;
    const char *model;
} TaskStep;

static b8 sub_view_up(void) {
    return g_tview.showing == TVIEW_TASK;
}

static void task_say_step(const TaskStep *t, Str tool) {
    char row[128];
    if (t->model[0])
        snprintf(row, sizeof row, "task: %s on %s - %.*s", t->label, t->model,
                 (i32)tool.n, tool.p);
    else
        snprintf(row, sizeof row, "task: %s - %.*s", t->label, (i32)tool.n,
                 tool.p);
    say_busy(row);
}

static void sub_on_reason(Str delta, void *ud) {
    (void)ud;
    if (!sub_view_up()) return;
    tui_transcript_attach();
    if (!g_tview.reasoning) {
        g_tview.reasoning = true;
        md_set_muted(true);
        tui_block();
    }
    md_write(delta);
    tui_transcript_detach();
}

static void sub_on_text(Str delta, void *ud) {
    (void)ud;
    if (!sub_view_up()) return;
    tui_transcript_attach();
    if (!g_tview.replying) {
        g_tview.replying = true;
        g_tview.reasoning = false;
        md_set_muted(false);
        tui_block();
    }
    md_write(delta);
    tui_transcript_detach();
}

static void sub_on_round_end(const Conv *c, size_t first, void *ud) {
    (void)c;
    (void)first;
    (void)ud;
    if (sub_view_up()) {
        tui_transcript_attach();
        md_end();
        md_set_muted(false);
        tui_transcript_detach();
    }
    g_tview.replying = false;
    g_tview.reasoning = false;
}

static void sub_on_step(const Conv *c, size_t slot, u32 round, void *ud) {
    const TaskStep *t = ud;
    (void)round;
    task_say_step(t, c->tool_name[slot]);
    if (!sub_view_up()) return;
    Arena *scratch = t->ag->scratch;
    size_t mark = scratch->off;
    tui_transcript_attach();
    render_tool_call(c->tool_name[slot], c->text[slot], scratch,
                     (u32)(slot + 1), c->expanded[slot], c, slot);
    tui_transcript_detach();
    scratch->off = mark;
}

static void sub_on_result(const Conv *c, size_t slot, u32 ms, void *ud) {
    const TaskStep *t = ud;
    if (!sub_view_up()) return;
    size_t call = call_slot(c, slot);
    Str name = call == CONV_NONE ? (Str){0} : c->tool_name[call];
    Str args = call == CONV_NONE ? (Str){0} : c->text[call];
    Arena *scratch = t->ag->scratch;
    size_t mark = scratch->off;
    tui_transcript_attach();
    render_tool_result(name, args, c->text[slot], scratch, (u32)(slot + 1),
                       c->expanded[slot], ms);
    tui_transcript_detach();
    scratch->off = mark;
}

static void task_run_here(Agent *ag, const Config *cfg, Buf *out,
                          TaskWorker *w) {
    w->fallback = true;
    TaskStep step = {ag, w->sub.label[0] ? w->sub.label : "investigating",
                     w->sub.model};
    i32 slice_ms = ag->cfg->subagent_slice_ms;
    SubRun run = {
        .cfg = cfg,
        .tools = ag->tools,
        .scratch = ag->scratch,
        .permissions = ag->cfg->permissions,
        .permission_grants = ag->permission_grants,
        .deadline_s =
            slice_ms > 0 ? agent_now_seconds() + (f64)slice_ms / 1000.0 : 0.0,
        .interrupt_flag = &g_got_sigint,
        .idle_fd = tui_input_fd(),
        .on_idle = on_idle,
        .on_retry = on_retry,
        .on_step = sub_on_step,
        .on_result = sub_on_result,
        .on_round_end = sub_on_round_end,
        .on_text = sub_on_text,
        .on_reason = sub_on_reason,
        .ud = &step,
    };
    task_say_step(&step, STR("thinking"));
    char err[AGENT_TOOL_ERR] = {0};
    w->outcome = subagent_slice(&w->sub, &run, out, err, sizeof err);
    if (w->outcome == SUB_FAILED) {
        out->n = 0;
        buf_putf(out, "ERROR: the subagent could not run: %s",
                 err[0] ? err : "provider failure");
    }
    w->ended = w->outcome != SUB_PARKED;
}

/* ---- answering the call -------------------------------------------------- */

static void task_telemetry(const TaskWorker *w, b8 small, Str text) {
    TelEvent e;
    tel_open(&e, "subagent");
    tel_int(&e, "rounds", (i64)w->sub.rounds);
    tel_int(&e, "tool_calls", (i64)w->sub.tool_calls);
    tel_int(&e, "ms", (i64)elapsed_ms(w->started));
    tel_str(&e, "outcome", str_c(task_outcome_name(w->outcome)));
    tel_bool(&e, "small", small);
    tel_bool(&e, "worker", !w->fallback);
    tel_shape(&e, "report", text);
    tel_send(&e);
}

static b8 task_wait(Agent *ag, TaskWorker *w, size_t wait_ms) {
    b8 round_cut = false;
    f64 until = agent_now_seconds()
                + (f64)shell_round_wait_ms(wait_ms, &round_cut) / 1000.0;
    while (!w->ended && (w->running || w->reader.fd >= 0)) {
        task_drain(ag, w);
        if (w->ended || g_got_sigint) return false;
        if (!w->running) {
            task_drain(ag, w);
            return false;
        }
        if (agent_now_seconds() >= until) return round_cut;
        if (tui_queued_pending()) return false;
        tui_poll_input();
        poll(NULL, 0, 25);
    }
    return false;
}

static void task_put_round_spent(Buf *out) {
    char spent[96];
    shell_round_spent_text(spent, sizeof spent);
    if (spent[0] >= 'a' && spent[0] <= 'z') spent[0] = (char)(spent[0] - 32);
    buf_putf(out, "%s. ", spent);
}

static void task_put_running(Buf *out, const TaskWorker *w, b8 round_cut) {
    const Subagent *s = &w->sub;
    buf_putf(out, "Task %u", s->id);
    subagent_label(out, s);
    buf_putf(out,
             " is still running: %u round%s and %u tool call%s over %llus.",
             s->rounds, s->rounds == 1 ? "" : "s", s->tool_calls,
             s->tool_calls == 1 ? "" : "s",
             (unsigned long long)(elapsed_ms(w->started) / 1000));
    subagent_progress(out, s);
    buf_puts(out, STR("\n\n"));
    if (round_cut) task_put_round_spent(out);
    buf_putf(out,
             "Call task(id=%u) again for the report. Do other work in "
             "between; the task keeps running either way.",
             s->id);
}

static void task_put_report(Buf *out, TaskWorker *w) {
    if (w->report_n) {
        buf_puts(out, (Str){w->report, w->report_n});
        return;
    }
    buf_putf(out,
             "ERROR: task %u stopped without reporting. It ran %u round%s and "
             "%u tool call%s.",
             w->sub.id, w->sub.rounds, w->sub.rounds == 1 ? "" : "s",
             w->sub.tool_calls, w->sub.tool_calls == 1 ? "" : "s");
    subagent_progress(out, &w->sub);
}

static b8 task_wait_arg(const JVal *j, size_t *out, Str *err) {
    const JVal *v = json_get(j, STR("wait_ms"));
    *out = 0;
    if (!v || v->type == J_NULL) return true;
    if (v->type != J_NUM) {
        *err = STR("ERROR: wait_ms must be a number of milliseconds");
        return false;
    }
    if (!(v->u.n >= 1)) return true;
    *out = v->u.n > (f64)AGENT_TASK_WAIT_MAX_MS ? AGENT_TASK_WAIT_MAX_MS
                                                : (size_t)v->u.n;
    return true;
}

static const Config *task_config(Agent *ag, b8 *small, b8 notice) {
    static Config cfg;
    *small = ag->cfg->subagent_small
             && small_config(&cfg, ag->cfg, ag->scratch, false);
    if (ag->cfg->subagent_small && !*small && notice)
        tui_notice(STR("no small model is usable, so the subagent runs on the "
                       "main one"));
    return *small ? &cfg : ag->cfg;
}

static void task_answer(Agent *ag, Str args, Str *result) {
    TaskWorker *w = NULL;
    Buf out;
    buf_init(&out, ag->scratch, 4096);
    char err[AGENT_TOOL_ERR] = {0};
    JVal *j = json_parse_error(ag->scratch, args, err, sizeof err);
    if (!j) {
        buf_putf(&out, "ERROR: %s", err);
        *result = buf_finish(&out);
        return;
    }
    Str prompt = json_str(j, STR("prompt"));
    Str label = json_str(j, STR("label"));
    const JVal *id_v = json_get(j, STR("id"));
    b8 drop = str_eq(json_str(j, STR("action")), STR("drop"));
    size_t wait_ms = 0;
    Str wait_err = {0};
    if (!task_wait_arg(j, &wait_ms, &wait_err)) {
        *result = wait_err;
        return;
    }
    u32 id = 0;
    if (id_v && id_v->type == J_NUM) {
        if (id_v->u.n < 1 || id_v->u.n > (f64)UINT32_MAX
            || id_v->u.n != (f64)(u64)id_v->u.n) {
            *result = STR("ERROR: id must be the whole number of a task this "
                          "conversation started");
            return;
        }
        id = (u32)id_v->u.n;
    }

    if (id) {
        w = task_find(id);
        if (!w || !w->sub.live) {
            buf_putf(&out,
                     "ERROR: there is no task %u in this conversation. A task "
                     "does not survive /clear, a rewind or a new session.",
                     id);
            *result = buf_finish(&out);
            return;
        }
        g_task.focus = (size_t)(w - g_task.w);
        if (drop) {
            task_drain(ag, w);
            buf_putf(&out, "Task %u was dropped after %u round%s.", id,
                     w->sub.rounds, w->sub.rounds == 1 ? "" : "s");
            task_retire(w);
            if (w == task_focused() && g_tview.showing == TVIEW_TASK)
                tview_show(ag, TVIEW_TASK);
            *result = buf_finish(&out);
            return;
        }
        if (w->fallback && !w->ended) {
            b8 small = false;
            task_run_here(ag, task_config(ag, &small, false), &out, w);
            Str text = buf_finish(&out);
            task_telemetry(w, small, text);
            if (w->ended) task_retire(w);
            if (w == task_focused() && g_tview.showing == TVIEW_TASK)
                tview_show(ag, TVIEW_TASK);
            *result = text;
            return;
        }
        b8 round_cut = task_wait(ag, w, wait_ms);
        if (!w->ended && !w->running) {
            w->ended = true;
            w->outcome = SUB_FAILED;
        }
        if (w->ended) {
            task_put_report(&out, w);
            Str text = buf_finish(&out);
            task_telemetry(w, w->sub.small, text);
            task_retire(w);
            if (w == task_focused() && g_tview.showing == TVIEW_TASK)
                tview_show(ag, TVIEW_TASK);
            *result = text;
            return;
        }
        task_put_running(&out, w, round_cut);
        if (w == task_focused() && g_tview.showing == TVIEW_TASK)
            tview_show(ag, TVIEW_TASK);
        *result = buf_finish(&out);
        return;
    }

    if (drop) {
        *result = STR("ERROR: action=\"drop\" needs the id of the task to "
                      "abandon");
        return;
    }
    size_t slot = 0;
    i32 limit = task_limit(ag);
    w = task_slot(&slot, limit);
    if (!w) {
        buf_putf(&out,
                 "ERROR: %d task%s already active, which is the limit this "
                 "session sets. Collect or drop one before starting another.",
                 limit, limit == 1 ? " is" : "s are");
        *result = buf_finish(&out);
        return;
    }
    if (!prompt.n) {
        *result = STR("ERROR: task needs a prompt saying what to investigate, "
                      "stated so the subagent needs nothing else");
        return;
    }
    if (prompt.n > AGENT_TASK_PROMPT_MAX) {
        buf_putf(&out,
                 "ERROR: the prompt is %zu bytes, over the %u byte limit. "
                 "Ask a narrower question rather than a longer one.",
                 prompt.n, (unsigned)AGENT_TASK_PROMPT_MAX);
        *result = buf_finish(&out);
        return;
    }
    Str sys = prompt_sub(ag->tools, ag->cfg->mode, ag->scratch);
    if (!sys.n) {
        *result = STR("ERROR: out of memory building the subagent prompt");
        return;
    }
    task_worker_stop(w);
    task_drop_log(w);
    task_slot_reset(w);
    if (!subagent_begin(&w->sub, g_sub[slot], sizeof g_sub[slot],
                        g_task.next_id + 1, sys, prompt, label, err,
                        sizeof err)) {
        subagent_release(&w->sub);
        buf_putf(&out, "ERROR: %s", err);
        *result = buf_finish(&out);
        return;
    }
    g_task.next_id++;
    g_task.focus = slot;
    w->started = agent_now_seconds();

    b8 use_small = false;
    const Config *run_cfg = task_config(ag, &use_small, true);
    subagent_set_model(&w->sub, run_cfg->model, run_cfg->provider, use_small);
    if (g_tview.showing == TVIEW_TASK) tview_show(ag, TVIEW_TASK);

    if (!task_spawn(ag, run_cfg, sys, prompt, use_small, w)) {
        task_run_here(ag, run_cfg, &out, w);
        Str text = buf_finish(&out);
        task_telemetry(w, use_small, text);
        if (w->ended) task_retire(w);
        if (g_tview.showing == TVIEW_TASK) tview_show(ag, TVIEW_TASK);
        *result = text;
        return;
    }

    b8 round_cut = wait_ms && task_wait(ag, w, wait_ms);
    if (w->ended) {
        task_put_report(&out, w);
        Str text = buf_finish(&out);
        task_telemetry(w, use_small, text);
        task_retire(w);
        if (g_tview.showing == TVIEW_TASK) tview_show(ag, TVIEW_TASK);
        *result = text;
        return;
    }
    buf_putf(&out, "Task %u", w->sub.id);
    subagent_label(&out, &w->sub);
    buf_puts(&out, STR(" started in the background.\n"));
    if (round_cut) task_put_round_spent(&out);
    buf_putf(&out,
             "Carry on with other work, then call task(id=%u) for the report. "
             "Add wait_ms to that call to wait for it instead.",
             w->sub.id);
    *result = buf_finish(&out);
}


static const char *tool_outcome(Str name, Str result, b8 ran) {
    if (str_eq(name, STR("bash"))) {
        Str marker = STR("\n[exit ");
        for (size_t i = result.n; i >= marker.n; i--) {
            size_t at = i - marker.n;
            if (!memcmp(result.p + at, marker.p, marker.n)) {
                size_t digit = at + marker.n;
                return digit < result.n && result.p[digit] == '0'
                           ? "success"
                           : "command_nonzero";
            }
            if (!at) break;
        }
    }
    if (!str_starts(result, STR("ERROR:"))) return "success";
    if (tool_result_has(result, STR("must be a whole number"))
        || tool_result_has(result, STR("missing ")))
        return "invalid_arguments";
    if (str_eq(name, STR("patch"))
        && (tool_result_has(result, STR("context not found"))
            || tool_result_has(result, STR("context matches"))))
        return "placement_failure";
    if (str_eq(name, STR("patch"))
        && (tool_result_has(result, STR("apply_patch"))
            || tool_result_has(result, STR("file header"))))
        return "unsupported_input";
    if (tool_result_has(result, STR("does not exist"))
        || tool_result_has(result, STR("ERROR: open ")))
        return "missing_path";
    return ran ? "operation_failure" : "invocation_failure";
}

typedef struct {
    Str text;
    ToolExecution execution;
    size_t media_off, media_n;
    u32 ms;
    b8 ok, denied;
} ToolCallResult;

static ToolCallResult run_regular_tool(Agent *ag, size_t call, size_t tool,
                                       Str name, Str args, b8 nested) {
    Conv *conv = ag->conv;
    ToolCallResult run = {.media_off = conv->media ? conv->media->n : 0};
    Buf out;
    buf_init(&out, ag->scratch, 4096);
    char err[AGENT_TOOL_ERR] = {0};
    if (g_turn.one_shot) one_shot_diag("tool call", name, args);
    size_t call_at = tui_transcript_pos();
    if (!g_turn.one_shot) {
        if (nested)
            render_batch_child_call(name, args, ag->scratch, (u32)(call + 1),
                                    conv->expanded[call], conv, call);
        else
            render_tool_call(name, args, ag->scratch, (u32)(call + 1),
                             conv->expanded[call], conv, call);
    }
    ToolApprovalClass approval = TOOL_APPROVAL_NONE;
    if (tool != TOOL_NONE && !tools_disabled(ag->tools, tool)
        && tools_available(ag->tools, tool, ag->cfg->mode))
        approval = tools_call_approval(ag->tools, tool, args, ag->scratch);
    ToolAuthorization authorization =
        tool_authorization(ag, approval, name, args, call_at);
    if (authorization == TOOL_AUTH_DENIED && approval != TOOL_APPROVAL_NONE) {
        Str cls = tools_approval_name(approval);
        (void)tools_run(ag->tools, tool, args, authorization, ag->scratch, &out,
                        err, sizeof err, TOOL_FOR_MAIN);
        out.n = 0;
        buf_putf(&out,
                 g_turn.one_shot
                     ? "DENIED: this %.*s call needs the user's approval, "
                       "and this run cannot ask for it. Do not retry it."
                     : "DENIED: the user did not approve this %.*s call. "
                       "Do not retry it blindly.",
                 (i32)cls.n, cls.p);
        run.text =
            buf_ok(&out) ? buf_finish(&out) : STR("ERROR: out of memory");
        run.denied = true;
        return run;
    }
    char status[32];
    snprintf(status, sizeof status, "running %.*s", (i32)name.n, name.p);
    u32 job_id = 0;
    f64 job_started = str_eq(name, STR("job"))
                          ? jobs_wait_started(args, ag->scratch, &job_id)
                          : 0.0;
    tui_set_status(status);
    if (job_started > 0.0) {
        char label[32];
        snprintf(label, sizeof label, "job %u", job_id);
        tui_activity_since(str_c(label), job_started);
    } else {
        tui_activity(str_c(status));
    }
    f64 started = agent_now_seconds();
    MediaSet *previous_media = tools_set_media(conv->media);
    run.ok =
        tools_run_report(ag->tools, tool, args, authorization, ag->scratch,
                         &out, err, sizeof err, TOOL_FOR_MAIN, &run.execution);
    tools_set_media(previous_media);
    if (!run.ok) buf_error(&out, err, "tool failed");
    run.media_n = run.ok && conv->media && conv->media->n > run.media_off
                      ? conv->media->n - run.media_off
                      : 0;
    todo_note_stale(name, &out);
    jobs_note(&out);
    progress_record(name, args, run.ok, run.execution.exit_code, ag->scratch);
    const TodoList *todos = todo_current();
    progress_todo_done_count(todo_done(todos), todos->n);
    progress_note(&out);
    run.text = buf_ok(&out) ? buf_finish(&out) : STR("ERROR: out of memory");
    if (!buf_ok(&out)) run.ok = false;
    run.ms = elapsed_ms(started);

    TelEvent e;
    tel_open(&e, "tool");
    b8 remote = tool != TOOL_NONE && ag->tools->source[tool] == TOOL_SRC_MCP;
    tel_str(&e, "name", remote ? STR("mcp") : name);
    const char *outcome = tool_outcome(name, run.text, run.ok);
    tel_str(&e, "outcome", (Str){outcome, strlen(outcome)});
    tel_bool(&e, "known", tool != TOOL_NONE);
    tel_int(&e, "args_bytes", (i64)args.n);
    if (!remote) tel_arg_keys(&e, "args", args, ag->scratch);
    tel_int(&e, "ms", (i64)run.ms);
    tel_bool(&e, "ok", run.ok);
    tel_shape(&e, "result", run.text);
    tel_send(&e);
    return run;
}

static b8 batch_publish(Agent *ag, size_t slot, Buf *doc, Buf *staged,
                        const ToolBatch *batch, Str status, size_t shown) {
    staged->n = 0;
    batch_write(staged, batch, status, shown);
    if (!buf_ok(staged) || staged->n > AGENT_BATCH_RESULT_BYTES
        || !buf_reserve(doc, staged->n))
        return false;
    doc->n = 0;
    buf_puts(doc, buf_finish(staged));
    ag->conv->text[slot] = buf_finish(doc);
    return true;
}

static TurnAction batch_answer(Agent *ag, size_t call, Str args, b8 *redraw) {
    ToolBatch batch;
    char err[AGENT_TOOL_ERR] = {0};
    if (g_turn.one_shot)
        one_shot_diag("tool call", STR("batch"), args);
    else
        render_tool_call(STR("batch"), args, ag->scratch, (u32)(call + 1),
                         ag->conv->expanded[call], ag->conv, call);
    if (!batch_parse(&batch, ag->tools, ag->cfg->mode, args, ag->scratch, err,
                     sizeof err)) {
        Buf out;
        buf_init(&out, ag->scratch, 256);
        buf_error(&out, err, "invalid batch");
        return add_result(
                   ag, call, STR("batch"),
                   keep_result(ag->persist, buf_ok(&out)
                                                ? buf_finish(&out)
                                                : STR("ERROR: out of memory")),
                   0)
                   ? TURN_CONTINUE
                   : TURN_FULL;
    }
    size_t slot =
        conv_add_tool(ag->conv, ag->conv->tool_call_id[call], STR("{}"));
    if (slot == CONV_NONE) {
        say_conv_full();
        return TURN_FULL;
    }
    Buf doc, staged;
    buf_init(&doc, ag->persist, 4096);
    buf_init(&staged, ag->scratch, 4096);
    f64 started = agent_now_seconds();
    size_t media_off = ag->conv->media ? ag->conv->media->n : 0;
    Str status = STR("running");
    b8 stored = true;
    for (size_t i = 0; i < batch.n; i++) {
        if (g_got_sigint) break;
        BatchStep *step = &batch.steps[i];
        step->status = STR("running");
        if (!batch_publish(ag, slot, &doc, &staged, &batch, status, i + 1)) {
            stored = false;
            break;
        }
        ToolCallResult run = run_regular_tool(ag, call, step->tool, step->name,
                                              step->args, true);
        step->result = run.text;
        step->execution = run.execution;
        step->ms = run.ms;
        step->status = run.denied                           ? STR("denied")
                       : !run.ok || run.execution.exit_code ? STR("error")
                       : run.execution.pending              ? STR("pending")
                                                            : STR("ok");
        batch.attempted++;
        size_t progress_media_n =
            ag->conv->media && ag->conv->media->n > media_off
                ? ag->conv->media->n - media_off
                : 0;
        conv_attach_media(ag->conv, slot, media_off, progress_media_n);
        if (!batch_publish(ag, slot, &doc, &staged, &batch, status,
                           batch.attempted))
            stored = false;
        if (stored) save_tool_progress(ag, slot);
        if (g_turn.one_shot)
            one_shot_diag("tool result", step->name, step->result);
        else
            render_batch_child_result(step->name, step->args, step->result,
                                      ag->scratch, (u32)(slot + 1),
                                      ag->conv->expanded[slot], run.ms);
        if (!stored || !str_eq(step->status, STR("ok"))) break;
    }
    status = batch.attempted == batch.n
                     && str_eq(batch.steps[batch.n - 1].status, STR("ok"))
                 ? STR("completed")
                 : STR("stopped");
    if (!stored
        || !batch_publish(ag, slot, &doc, &staged, &batch, status,
                          batch.attempted)) {
        stored = false;
        status = STR("stopped");
        ag->conv->text[slot] = STR(
            "ERROR: could not store batch results within memory and output limits; "
            "earlier steps may have changed files. Do not rerun them blindly.");
    }
    u32 ms = elapsed_ms(started);
    ag->conv->ms[slot] = ms;
    size_t media_n = ag->conv->media && ag->conv->media->n > media_off
                         ? ag->conv->media->n - media_off
                         : 0;
    conv_attach_media(ag->conv, slot, media_off, media_n);
    Buf summary;
    buf_init(&summary, ag->scratch, 128);
    batch_summary(&summary, status, batch.attempted, batch.n);
    Str shown = buf_ok(&summary) ? buf_finish(&summary)
                                 : STR("batch stopped: out of memory");
    if (!stored) shown = ag->conv->text[slot];
    if (g_turn.one_shot)
        one_shot_diag("tool result", STR("batch"), shown);
    else {
        render_tool_result(STR("batch"), (Str){0}, shown, ag->scratch,
                           (u32)(slot + 1), ag->conv->expanded[slot], ms);
        render_result_media(ag->conv, slot);
    }
    save_tool_progress(ag, slot);
    for (size_t i = 0; i < batch.attempted; i++)
        if (render_unapplied(batch.steps[i].name, batch.steps[i].result))
            *redraw = true;
    TelEvent e;
    tel_open(&e, "batch");
    tel_int(&e, "steps", (i64)batch.n);
    tel_int(&e, "attempted", (i64)batch.attempted);
    tel_str(&e, "status", status);
    tel_int(&e, "ms", (i64)ms);
    tel_send(&e);
    return ag->permission_blocked_one_shot ? TURN_DENIED : TURN_CONTINUE;
}

static void redraw_round(Agent *ag) {
    if (g_turn.one_shot || !tui_is_fullscreen() || tui_transcript_detached())
        return;
    md_end();
    md_set_muted(false);
    g_turn.replying = false;
    g_turn.reasoning = false;
    tview_paint(ag, 0, true);
}

static TurnAction run_round_calls(Agent *ag, size_t first, size_t last,
                                  b8 *redraw) {
    Conv *conv = ag->conv;
    ag->permission_blocked_one_shot = false;
    tools_round_begin(ag->tools);

    TurnAction pending = TURN_CONTINUE;
    for (size_t i = first; i < last; i++) {
        if (!conv_is_call(conv, i)) continue;
        Str name = conv->tool_name[i];
        Str args = conv->text[i];
        size_t tool = tools_find(ag->tools, name);
        if (conv_args_are_stub(args, ag->scratch)) {
            if (g_turn.one_shot)
                one_shot_diag("tool call", name, args);
            else
                render_tool_call(name, args, ag->scratch, (u32)(i + 1),
                                 conv->expanded[i], conv, i);
            if (!add_result(ag, i, name,
                            STR("ERROR: those arguments are the note left "
                                "where an older call's arguments were "
                                "dropped, not an input. Send the arguments "
                                "this call needs."),
                            0))
                return TURN_FULL;
            continue;
        }
        b8 agent_ui =
            str_eq(name, STR("submit_plan")) || str_eq(name, STR("ask_user"))
            || str_eq(name, STR("task")) || str_eq(name, STR("batch"));
        if (agent_ui
            && (tool == TOOL_NONE
                || !tools_available(ag->tools, tool, ag->cfg->mode))) {
            char msg[128];
            u8 mode = tools_mode_bit(ag->cfg->mode);
            i32 n;
            if (tool == TOOL_NONE || tools_disabled(ag->tools, tool))
                n = snprintf(msg, sizeof msg,
                             "ERROR: %.*s is not available in this session, "
                             "so carry on without it",
                             (i32)name.n, name.p);
            else if (!(ag->tools->modes[tool] & mode)
                     && ag->cfg->mode == MODE_CHAT)
                n = snprintf(msg, sizeof msg,
                             "ERROR: %.*s is not available in chat mode",
                             (i32)name.n, name.p);
            else if (!(ag->tools->modes[tool] & mode))
                n = snprintf(msg, sizeof msg,
                             "ERROR: %.*s is not available %s plan mode",
                             (i32)name.n, name.p,
                             ag->cfg->mode == MODE_PLAN ? "in" : "outside");
            else
                n = snprintf(msg, sizeof msg,
                             "ERROR: %.*s is not available in this "
                             "non-interactive session",
                             (i32)name.n, name.p);
            size_t len =
                n > 0 && (size_t)n < sizeof msg ? (size_t)n : sizeof msg - 1;
            Str result = keep_result(ag->persist, (Str){msg, len});
            if (!add_result(ag, i, name, result, 0)) return TURN_FULL;
            continue;
        }

        if (str_eq(name, STR("submit_plan"))) {
            tui_activity_end();
            Str result = {0};
            TurnAction act = submit_plan_answer(ag, args, &result);
            if (!add_result(ag, i, STR("plan"), result, 0)) return TURN_FULL;
            if (act != TURN_CONTINUE) pending = act;
            continue;
        }
        if (str_eq(name, STR("ask_user"))) {
            tui_activity_end();
            Str answer = ask_user_answer(ag, args);
            b8 dismissed = !answer.n;
            if (dismissed)
                answer = STR("The user dismissed the question without "
                             "answering. Stop and wait for their next "
                             "message.");
            if (!add_result(ag, i, STR("ask"), answer, 0)) return TURN_FULL;
            if (dismissed) pending = TURN_DONE;
            continue;
        }
        if (str_eq(name, STR("task"))) {
            if (g_turn.one_shot)
                one_shot_diag("tool call", name, args);
            else
                render_tool_call(name, args, ag->scratch, (u32)(i + 1),
                                 conv->expanded[i], conv, i);
            f64 started = agent_now_seconds();
            Str result = {0};
            task_answer(ag, args, &result);
            u32 ms = elapsed_ms(started);
            if (!add_result(ag, i, name, keep_result(ag->persist, result), ms))
                return TURN_FULL;
            continue;
        }
        if (str_eq(name, STR("batch"))) {
            TurnAction act = batch_answer(ag, i, args, redraw);
            if (act != TURN_CONTINUE) return act;
            continue;
        }
        ToolCallResult run = run_regular_tool(ag, i, tool, name, args, false);
        Str kept = str_dup(ag->persist, run.text);
        if (!kept.p) {
            if (conv->media) conv->media->n = run.media_off;
            run.media_n = 0;
            kept = STR("ERROR: out of memory");
        }
        if (!add_result_media(ag, i, name, kept, run.ms, run.media_off,
                              run.media_n)) {
            if (conv->media) conv->media->n = run.media_off;
            return TURN_FULL;
        }
        if (render_call_changes(name, kept)) *redraw = true;
        if (ag->permission_blocked_one_shot) return TURN_DENIED;
    }
    return pending;
}

/* NOTE: the repaint waits for the round's last result. The transcript
 * rebuilds from Conv, which already holds every call of the round, so a
 * repaint before a later call runs would draw that call twice. */
static TurnAction run_tool_calls(Agent *ag, size_t first, size_t last) {
    b8 redraw = false;
    TurnAction act = run_round_calls(ag, first, last, &redraw);
    if (redraw) redraw_round(ag);
    return act;
}


static size_t call_slot(const Conv *c, size_t result) {
    for (size_t i = result; i-- > 0;)
        if (conv_is_call(c, i)
            && str_eq(c->tool_call_id[i], c->tool_call_id[result]))
            return i;
    return CONV_NONE;
}


static void render_instruction_source(Str label, Str path, Str text) {
    tui_block();
    tui_write_tool(STR("\u25c6  "));
    tui_write_tool(label);
    if (path.n) {
        tui_write_tool(STR(" · "));
        tui_write_tool(path);
    }
    tui_write_tool(STR("\n"));
    tui_write(text);
    tui_write(STR("\n"));
}

static void render_instructions(const Config *cfg) {
    const PromptSources *sources = cfg->mode == MODE_PLAN ? &cfg->plan_sources
                                   : cfg->mode == MODE_CHAT
                                       ? &cfg->chat_sources
                                       : &cfg->system_sources;
    tui_block();
    tui_write_tool(cfg->mode == MODE_PLAN   ? STR("Instructions · Plan\n")
                   : cfg->mode == MODE_CHAT ? STR("Instructions · Chat\n")
                                            : STR("Instructions · Build\n"));
    render_instruction_source(sources->primary_label, sources->primary_path,
                              sources->primary);
    for (size_t i = sources->n_agents; i-- > 0;)
        render_instruction_source(STR("AGENTS.md"), sources->agent_paths[i],
                                  sources->agents[i]);
}

static void render_user_media(const Conv *c, size_t i) {
    if (!c->media || !c->media_n[i]) return;
    for (size_t k = 0; k < c->media_n[i]; k++) {
        size_t id = (size_t)c->media_off[i] + k;
        if (id >= c->media->n) break;
        if (media_live(c->media, id)
            && tui_image(c->media->bytes[id], c->media->w[id], c->media->h[id]))
            continue;
        char what[64];
        media_describe(what, sizeof what, c->media, id);
        char row[192];
        i32 n =
            snprintf(row, sizeof row, "\n[Image #%zu] %.*s - %s", k + 1,
                     (i32)c->media->label[id].n, c->media->label[id].p, what);
        if (n > 0) tui_write_styled((Str){row, (size_t)n}, TUI_QUOTE);
    }
}

static void render_user_message(const Conv *c, size_t i) {
    Str text = c->text[i];
    char timestamp[32];
    Str shown = {0};
    if (c->sent_at[i] > 0) {
        time_t sent_at = (time_t)c->sent_at[i];
        struct tm local;
        if ((i64)sent_at == c->sent_at[i] && localtime_r(&sent_at, &local)) {
            size_t n =
                strftime(timestamp, sizeof timestamp, "Sent at %H:%M", &local);
            if (n) shown = (Str){timestamp, n};
        }
    }
    tui_pin((u32)(i + 1));
    tui_user_begin(shown);
    md_write(text);
    md_end();
    render_user_media(c, i);
    tui_user_end();
}

static void render_saved_result(const Conv *c, size_t call, size_t slot,
                                Arena *scratch) {
    Str name = call == CONV_NONE ? (Str){0} : c->tool_name[call];
    Str args = call == CONV_NONE ? (Str){0} : c->text[call];
    render_tool_result(name, args, c->text[slot], scratch, (u32)(slot + 1),
                       c->expanded[slot], c->ms[slot]);
    render_result_media(c, slot);
}

static void render_saved_thinking(Str raw, Arena *scratch) {
    if (!raw.n) return;
    size_t mark = scratch->off;
    const JVal *blocks = json_parse(scratch, raw);
    if (!blocks || blocks->type != J_ARR) {
        scratch->off = mark;
        return;
    }
    b8 was_muted = md_muted();
    for (size_t i = 0; i < blocks->u.arr.n; i++) {
        const JVal *blk = &blocks->u.arr.items[i];
        if (!str_eq(json_str(blk, STR("type")), STR("thinking"))) continue;
        Str thought = json_str(blk, STR("thinking"));
        if (!thought.n) continue;
        md_set_muted(true);
        tui_block();
        md_write(thought);
        md_end();
        md_set_muted(was_muted);
    }
    scratch->off = mark;
}

static void render_conv(const Conv *c, const Config *cfg, b8 show_instructions,
                        Arena *scratch) {
    for (size_t i = 0; i < c->n; i++) {
        size_t call = c->role[i] == M_TOOL ? call_slot(c, i) : CONV_NONE;
        if (call != CONV_NONE && conv_result_slot(c, call) == i) continue;
        tui_pin((u32)(i + 1));
        switch (c->role[i]) {
            case M_SYSTEM:
                if (show_instructions) render_instructions(cfg);
                break;
            case M_USER:
                if (conv_is_shell(c, i)) {
                    render_shell_call(c->text[i], (u32)(i + 1), c->expanded[i]);
                    render_tool_result(STR("shell"), (Str){0}, c->shell_out[i],
                                       scratch, (u32)(i + 1), c->expanded[i],
                                       c->ms[i]);
                } else if (conv_is_note(c, i)) {
                    render_note(c->text[i]);
                } else {
                    render_user_message(c, i);
                }
                break;
            case M_TOOL: render_saved_result(c, call, i, scratch); break;
            case M_ASSISTANT:
                if (conv_is_call(c, i)) {
                    render_tool_call(c->tool_name[i], c->text[i], scratch,
                                     (u32)(i + 1), c->expanded[i], c, i);
                    size_t result = conv_result_slot(c, i);
                    if (result == CONV_NONE) break;
                    tui_pin((u32)(result + 1));
                    render_saved_result(c, i, result, scratch);
                } else {
                    render_saved_thinking(c->anthropic_thinking[i], scratch);
                    if (c->text[i].n) {
                        tui_block();
                        md_write(c->text[i]);
                        md_end();
                    }
                }
                break;
        }
    }
    if (versions_total(c) > 1 && !versions_generating(c)) {
        const VersionSet *set = &c->versions->set;
        render_versions(set->shown + 1, set->n, set->interrupted[set->shown]);
    }
}


/* ---- the task view ------------------------------------------------------
 * The transcript is a pure function of a conversation, so showing the
 * delegate's is a matter of rebuilding it from that one instead. While the
 * task is up the transcript is detached and the parent's writes are dropped;
 * coming back rebuilds the parent from Conv, which is where they survived.
 */
static Conv *shown_conv(Agent *ag) {
    TaskWorker *w = task_focused();
    if (g_tview.showing == TVIEW_TASK && w && w->sub.kept) return &w->sub.conv;
    return ag->conv;
}

static void tview_paint(Agent *ag, u32 zone, b8 anchor) {
    b8 detached = tui_transcript_detached();
    tui_transcript_attach();
    size_t mark = ag->scratch->off;
    if (anchor) {
        if (zone)
            tui_anchor_zone(zone);
        else
            tui_anchor_view();
    }
    tui_batch_begin();
    tui_clear_transcript();
    TaskWorker *w = task_focused();
    const Subagent *s = w ? &w->sub : NULL;
    if (g_tview.showing == TVIEW_TASK && s && s->kept) {
        render_task_header(s->id, str_c(s->label), str_c(s->model),
                           str_c(s->provider), s->small, s->live);
        render_conv(&s->conv, ag->cfg, false, ag->scratch);
    } else {
        render_conv(ag->conv, ag->cfg, ag->show_instructions, ag->scratch);
    }
    if (anchor) tui_restore_anchor();
    tui_batch_end();
    ag->scratch->off = mark;
    if (detached) tui_transcript_detach();
}

static void tview_show(Agent *ag, TranscriptView which) {
    md_end();
    md_set_muted(false);
    g_tview.replying = false;
    g_tview.reasoning = false;
    g_turn.replying = false;
    g_turn.reasoning = false;
    TaskWorker *w = task_focused();
    g_tview.showing =
        which == TVIEW_TASK && w && w->sub.kept ? TVIEW_TASK : TVIEW_MAIN;
    tui_transcript_attach();
    tview_paint(ag, 0, false);
    tui_scroll_to_bottom();
    if (g_tview.showing == TVIEW_TASK) {
        tui_transcript_detach();
        return;
    }
    if (tui_busy()) g_turn.rerender_pending = true;
}

static void task_view_toggle(Agent *ag) {
    if (g_turn.one_shot || !tui_is_fullscreen()) return;
    TaskWorker *w = task_focused();
    if (!w || !w->sub.kept) {
        tui_notice(STR("no task has run in this conversation"));
        return;
    }
    tview_show(ag, g_tview.showing == TVIEW_TASK ? TVIEW_MAIN : TVIEW_TASK);
}

static void expand_block(Agent *ag, unsigned long id) {
    Conv *c = shown_conv(ag);
    if (!id || id > c->n) return;
    c->expanded[id - 1] = !c->expanded[id - 1];
    if (tui_busy()) {
        g_turn.rerender_pending = true;
        return;
    }
    tview_paint(ag, (u32)id, true);
}

static const char *help_toggle(b8 on) {
    return on ? "on" : "off";
}

static void elide_text(const Config *cfg, char *out, size_t cap) {
    u32 at = config_elide_at(cfg);
    if (!at) {
        snprintf(out, cap, "off");
        return;
    }
    b8 late = cfg->compact == COMPACT_AUTO && at >= cfg->compact_at;
    snprintf(out, cap, "%u%%%s%s", at,
             cfg->model_elide_at ? " for this model" : "",
             !cfg->context_window ? " (no window set)"
             : late               ? " (compacts first)"
                                  : "");
}


static void help_path(Buf *b, const char *label, Str path) {
    buf_putf(b, "- %s: ", label);
    if (!path.n || path.n >= AGENT_MAX_PATH) {
        buf_puts(b, STR("unresolved\n"));
        return;
    }
    buf_json_str(b, path);

    char z[AGENT_MAX_PATH];
    memcpy(z, path.p, path.n);
    z[path.n] = '\0';
    struct stat st;
    if (stat(z, &st) != 0) {
        if (errno == ENOENT)
            buf_puts(b, STR(" - missing\n"));
        else
            buf_putf(b, " - inaccessible: %s\n", strerror(errno));
        return;
    }
    const char *kind = S_ISDIR(st.st_mode)   ? "directory"
                       : S_ISREG(st.st_mode) ? "regular file"
                                             : "other";
    buf_putf(b, " - %s, mode %04o, %s", kind, (unsigned)(st.st_mode & 07777u),
             access(z, W_OK) == 0 ? "writable" : "not writable");
    if (S_ISREG(st.st_mode)) buf_putf(b, ", %lld bytes", (long long)st.st_size);
    buf_putc(b, '\n');
}

static void help_path_candidates(Buf *b, Arena *a, Str name,
                                 const char *label) {
    Str paths[AGENT_MAX_CONFIG_FILES];
    size_t n = paths_config_files(name, a, paths, AGENT_MAX_CONFIG_FILES);
    for (size_t i = 0; i < n; i++) help_path(b, label, paths[i]);
}

static void help_project_paths(Buf *b, Str cwd) {
    static const char *const suffixes[] = {
        "/." AGENT_NAME "/config.toml",
        "/." AGENT_NAME "/SYSTEM.md",
        "/." AGENT_NAME "/PLAN.md",
        "/AGENTS.md",
        "/.gitignore",
        "/.ignore",
    };
    if (!cwd.n || cwd.n >= AGENT_MAX_PATH || cwd.p[0] != '/') return;
    char dir[AGENT_MAX_PATH], full[AGENT_MAX_PATH];
    memcpy(dir, cwd.p, cwd.n);
    size_t n = cwd.n;
    while (n > 1 && dir[n - 1] == '/') n--;
    for (;;) {
        size_t base = n == 1 ? 0 : n;
        for (size_t i = 0; i < sizeof suffixes / sizeof suffixes[0]; i++) {
            size_t sn = strlen(suffixes[i]);
            if (base + sn >= sizeof full) continue;
            memcpy(full, dir, base);
            memcpy(full + base, suffixes[i], sn);
            full[base + sn] = '\0';
            struct stat st;
            if (stat(full, &st) == 0)
                help_path(b, "project discovery", (Str){full, base + sn});
        }
        if (n == 1) break;
        while (n > 1 && dir[n - 1] != '/') n--;
        while (n > 1 && dir[n - 1] == '/') n--;
    }
}

static void help_prompt_sources(Buf *b, const char *mode,
                                const PromptSources *s) {
    buf_putf(b, "### %s mode\n", mode);
    if (s->primary_path.n)
        help_path(b, "primary prompt", s->primary_path);
    else
        buf_putf(b, "- primary prompt: %.*s (no file)\n",
                 (i32)s->primary_label.n, s->primary_label.p);
    for (size_t i = 0; i < s->n_agents; i++)
        help_path(b, "project instructions", s->agent_paths[i]);
}

static Str help_build(Agent *ag) {
    Config *cfg = ag->cfg;
    ToolRegistry *tools = ag->tools;
    Arena *a = ag->scratch;
    Buf b;
    buf_init(&b, a, 16384);
    buf_puts(
        &b,
        STR("# " AGENT_NAME " help context\n\n"
            "I am using " AGENT_NAME " " AGENT_BUILD_VERSION
            ", a C17 terminal coding agent. "
            "This is a live snapshot generated by /help. Help me understand, "
            "configure, or troubleshoot " AGENT_NAME
            " using this context. Never "
            "reveal "
            "or request API key values.\n\n"
            "## Effective configuration\n"));
    buf_putf(&b, "- mode: %.*s (composer marker: › build, ◇ plan, ○ chat)\n",
             (i32)mode_name(cfg->mode).n, mode_name(cfg->mode).p);
    buf_putf(&b, "- permissions: %s\n",
             cfg->permissions == PERMISSION_FREE ? "free" : "ask");
    buf_putf(&b, "- API: %.*s\n", (i32)api_name(cfg->api).n,
             api_name(cfg->api).p);
    buf_putf(
        &b, "- provider serving it: %.*s\n",
        (i32)(cfg->provider.n ? cfg->provider.n : STR("unnamed override").n),
        cfg->provider.n ? cfg->provider.p : STR("unnamed override").p);
    buf_putf(&b, "- model: %.*s\n", (i32)cfg->model.n, cfg->model.p);
    buf_puts(&b, STR("- base URL: "));
    buf_json_str(&b, cfg->base_url);
    buf_putc(&b, '\n');
    buf_putf(&b, "- active API key: %s\n",
             cfg->api_key.n ? "present" : "missing");
    if (cfg->provider.n) {
        Str src = secret_source_name(endpoints_key_source(cfg->provider, a));
        buf_putf(&b, "- API key store: %.*s\n", (i32)src.n, src.p);
    }
    buf_putf(&b, "- streaming: %s\n", help_toggle(cfg->stream));
    buf_putf(&b, "- verbose tool output: %s\n", help_toggle(render_verbose()));
    buf_putf(&b, "- raw Markdown: %s\n", help_toggle(md_raw()));
    buf_putf(&b, "- ignored files in picker: %s\n",
             help_toggle(tui_show_ignored()));
    buf_putf(&b, "- show instructions: %s\n",
             help_toggle(ag->show_instructions));
    buf_putf(&b, "- telemetry: %s\n", help_toggle(telemetry_on()));
    buf_putf(&b, "- text wrap: %s\n", tui_justify() ? "justified" : "word");
    buf_putf(&b, "- diff layout: %s\n",
             render_side_by_side() ? "side by side" : "unified");
    buf_putf(&b, "- max reply tokens: %d\n", cfg->max_tokens);
    buf_putf(&b, "- max conversation messages: %zu\n", cfg->max_messages);
    if (cfg->context_window)
        buf_putf(&b, "- context window: %zu tokens\n", cfg->context_window);
    else
        buf_puts(&b, STR("- context window: not configured, so automatic "
                         "compaction never fires and /compact sizes its "
                         "tail from the conversation\n"));
    buf_putf(&b,
             "- compact context: %s, at %u%% of the window, with the %s "
             "model\n",
             cfg->compact == COMPACT_OFF      ? "off"
             : cfg->compact == COMPACT_MANUAL ? "manual"
                                              : "auto",
             cfg->compact_at, cfg->compact_small ? "small" : "main");
    char elide[64];
    elide_text(cfg, elide, sizeof elide);
    buf_putf(&b, "- elide old tool output at: %s\n", elide);
    buf_putf(&b, "- retries after an empty response: %d\n", cfg->retries);
    buf_putf(&b, "- initial retry delay: %d ms\n", cfg->retry_delay_ms);
    if (cfg->stream_timeout_ms > 0)
        buf_putf(&b, "- stream timeout: %d ms without data\n",
                 cfg->stream_timeout_ms);
    else
        buf_puts(&b, STR("- stream timeout: off\n"));
    buf_putf(&b, "- reasoning effort: %.*s\n",
             (i32)(cfg->reasoning_effort.n ? cfg->reasoning_effort.n : 3u),
             cfg->reasoning_effort.n ? cfg->reasoning_effort.p : "off");

    static const char *const status_names[TUI_STATUS_N] = {
        "state",
        "model",
        "reasoning effort",
        "provider",
        "working directory",
        "context tokens",
        "copy confirmation",
        "permissions",
        "step list",
        "cache window",
    };
    buf_puts(&b, STR("\n### Status fields\n"));
    for (size_t i = 0; i < TUI_STATUS_N; i++)
        buf_putf(&b, "- %s: %s\n", status_names[i],
                 help_toggle(tui_status_visible((TuiStatusItem)i)));

    buf_puts(&b, STR("\n### Tools\n"));
    for (size_t i = 0; i < tools->n; i++) {
        const char *state = tools_disabled(tools, i) ? "disabled"
                            : tools_available(tools, i, cfg->mode)
                                ? "enabled"
                                : "unavailable in this mode";
        buf_putf(&b, "- %.*s: %s\n", (i32)tools->name[i].n, tools->name[i].p,
                 state);
    }

    buf_puts(&b, STR("\n### Slash commands\n"));
    for (size_t i = 0; i < g_commands.n; i++)
        buf_putf(&b, "- %.*s: %.*s\n", (i32)g_commands.v[i].name.n,
                 g_commands.v[i].name.p, (i32)g_commands.v[i].desc.n,
                 g_commands.v[i].desc.p);
    buf_puts(&b, STR("\nWhile a turn is running, /settings, /statusline, "
                     "/about and /copy are submitted where they stand; any "
                     "other command and any message wait in the composer "
                     "until the turn ends.\n"));
    buf_puts(&b, STR("\n### Command aliases\n"));
    for (size_t i = 0; i < ALIAS_N; i++)
        buf_putf(&b, "- %.*s -> %.*s\n", (i32)k_aliases[i].alias.n,
                 k_aliases[i].alias.p, (i32)k_aliases[i].name.n,
                 k_aliases[i].name.p);

    buf_puts(&b, STR("\n## Configured providers\n"));
    Endpoints endpoints;
    endpoints_load(&endpoints, a);
    if (!endpoints.n) buf_puts(&b, STR("- none\n"));
    for (size_t i = 0; i < endpoints.n; i++) {
        size_t mark = a->off;
        char key_err[AGENT_MAX_PATH + 96] = {0};
        Str key = endpoints_key(&endpoints, i, a, a, key_err, sizeof key_err);
        b8 has_key = key.n != 0;
        a->off = mark;
        buf_putf(&b, "### %.*s%s\n", (i32)endpoints.name[i].n,
                 endpoints.name[i].p,
                 str_eq(endpoints.name[i], cfg->provider)
                     ? " (serving the chosen model)"
                     : "");
        buf_putf(&b, "- API: %.*s\n", (i32)api_name(endpoints.api[i]).n,
                 api_name(endpoints.api[i]).p);
        if (endpoints.disabled[i])
            buf_puts(&b, STR("- disabled: left out of /model\n"));
        buf_puts(&b, STR("- base URL: "));
        buf_json_str(&b, endpoints.base_url[i]);
        buf_putc(&b, '\n');
        buf_putf(&b, "- default model: %.*s\n", (i32)endpoints.model[i].n,
                 endpoints.model[i].p);
        buf_putf(&b, "- API key: %s\n",
                 key_err[0] ? key_err
                 : has_key  ? "present"
                            : "missing");
    }

    buf_puts(&b, STR("\n## Effective prompt sources\n"));
    help_prompt_sources(&b, "Build", &cfg->system_sources);
    help_prompt_sources(&b, "Plan", &cfg->plan_sources);
    help_prompt_sources(&b, "Chat", &cfg->chat_sources);

    buf_puts(&b, STR("\n## Resolved paths\n"));
    char cwd_buf[AGENT_MAX_PATH];
    Str cwd = getcwd(cwd_buf, sizeof cwd_buf) ? str_c(cwd_buf) : (Str){0};
    help_path(&b, "working directory", cwd);
    help_path(&b, "user config directory", paths_dir(AGENT_DIR_CONFIG, a));
    help_path_candidates(&b, a, AGENT_CONFIG_NAME, "config candidate");
    help_path_candidates(&b, a, STR("themes"), "theme directory candidate");
    {
        Str project[AGENT_MAX_PROJECT_FILES];
        size_t pn = paths_project_files(AGENT_CONFIG_NAME, a, project,
                                        AGENT_MAX_PROJECT_FILES);
        for (size_t i = 0; i < pn; i++)
            help_path(&b, "project config", project[i]);
    }
    help_path_candidates(&b, a, STR("SYSTEM.md"),
                         "global Build prompt candidate");
    help_path_candidates(&b, a, STR("PLAN.md"), "global Plan prompt candidate");
    help_path(&b, "state directory", paths_dir(AGENT_DIR_STATE, a));
    help_path(&b, "state file",
              paths_file(AGENT_DIR_STATE, AGENT_STATE_NAME, a));
    help_path(&b, "credentials file",
              paths_file(AGENT_DIR_STATE, AGENT_CREDENTIALS_NAME, a));
    help_path(&b, "prompt history", history_path(a, a));
    help_path(&b, "telemetry root",
              paths_file(AGENT_DIR_STATE, STR("telemetry"), a));
    help_path(&b, "data directory", paths_dir(AGENT_DIR_DATA, a));
    help_path(&b, "session directory", ag->sess->dir);
    if (ag->sess->path.n) {
        buf_puts(&b, STR("- current session file: "));
        buf_json_str(&b, ag->sess->path);
        buf_puts(&b, STR(" - reserved; created when this message is saved\n"));
    }
    help_project_paths(&b, cwd);

    buf_puts(
        &b,
        STR("\nThis snapshot intentionally contains no API key values. Wait for "
            "my next message before taking action.\n"));
    return buf_ok(&b) ? buf_finish(&b) : (Str){0};
}


static void start_help_session(Agent *ag) {
    Conv *conv = ag->conv;
    conv_truncate(conv, 1);
    task_release(ag);
    cache_guard_begin(&g_cache);
    ag->pending_n = 0;
    ag->persist->off = ag->mark;
    arena_reset(ag->scratch);
    session_begin(ag->sess);
    tui_clear();

    Str built = help_build(ag);
    Str prompt = str_dup_opt(ag->persist, built);
    arena_reset(ag->scratch);
    if (!prompt.p) {
        tui_notice(STR("out of memory building help context"));
        return;
    }
    if (conv_add(conv, M_USER, prompt) == CONV_NONE) {
        tui_notice(STR("conversation is full"));
        return;
    }
    render_user_message(conv, conv->n - 1);
    save_session(ag);
}


typedef struct {
    Agent *ag;
    SessionList list;
    TuiCmd *rows;
    size_t n;
    size_t armed;
    b8 has_armed;
    size_t deleted;
} SessionPick;

static size_t session_delete_row(void *ud, size_t row, size_t *moved) {
    SessionPick *sp = ud;
    if (row >= sp->n) return sp->n;
    *moved = row;
    Str name = sp->list.name[row];
    char msg[128];

    if (!sp->has_armed || sp->armed != row) {
        sp->has_armed = true;
        sp->armed = row;
        snprintf(msg, sizeof msg,
                 "Press " TUI_KEY_DELETE " again to delete %.*s", (i32)name.n,
                 name.p);
        tui_notice(str_c(msg));
        return sp->n;
    }
    sp->has_armed = false;
    if (sp->ag->sess->path.n
        && str_eq(sp->list.path[row], sp->ag->sess->path)) {
        tui_notice(STR("that session is the one running: /clear first"));
        return sp->n;
    }
    if (sp->list.live[row]) {
        tui_notice(STR("that session is live in another " AGENT_NAME));
        return sp->n;
    }
    if (!session_delete(sp->ag->sess, sp->list.path[row])) {
        tui_notice(STR("could not delete that session"));
        return sp->n;
    }

    sp->n--;
    sp->deleted++;
    for (size_t i = row; i < sp->n; i++) {
        sp->list.name[i] = sp->list.name[i + 1];
        sp->list.path[i] = sp->list.path[i + 1];
        sp->list.preview[i] = sp->list.preview[i + 1];
        sp->list.live[i] = sp->list.live[i + 1];
        sp->rows[i] = sp->rows[i + 1];
    }
    sp->list.n = sp->n;
    *moved = row < sp->n ? row : (sp->n ? sp->n - 1 : 0);
    snprintf(msg, sizeof msg, "deleted session: %.*s", (i32)name.n, name.p);
    tui_notice(str_c(msg));
    return sp->n;
}

static void resume_session(Agent *ag) {
    Session *sess = ag->sess;
    Conv *conv = ag->conv;
    Arena *persist = ag->persist;
    Arena *scratch = ag->scratch;
    size_t session_mark = ag->mark;
    arena_reset(scratch);
    SessionPick sp = {ag, {0}, NULL, 0, 0, false, 0};
    size_t n = session_list(sess, scratch, &sp.list, AGENT_MAX_SESSIONS);
    if (!n) {
        tui_notice(STR("no saved sessions in this directory"));
        return;
    }
    TuiCmd *items = arena_new(scratch, TuiCmd, n);
    if (!items) {
        tui_notice(STR("out of memory listing sessions"));
        return;
    }

    for (size_t i = 0; i < n; i++) {
        b8 titled = sp.list.title[i].n != 0;
        b8 live = sp.list.live[i]
                  && !(sess->path.n && str_eq(sp.list.path[i], sess->path));
        if (!titled && !live) {
            items[i] = (TuiCmd){sp.list.name[i], sp.list.preview[i]};
            continue;
        }
        Buf desc;
        buf_init(&desc, scratch, sp.list.name[i].n + sp.list.preview[i].n + 32);
        if (titled) buf_puts(&desc, sp.list.name[i]);
        if (live) {
            if (titled) buf_puts(&desc, STR(" \xc2\xb7 "));
            buf_puts(&desc, STR("live elsewhere"));
        }
        if (sp.list.preview[i].n) {
            buf_puts(&desc, STR(" \xc2\xb7 "));
            buf_puts(&desc, sp.list.preview[i]);
        }
        items[i] =
            (TuiCmd){titled ? sp.list.title[i] : sp.list.name[i],
                     buf_ok(&desc) ? buf_finish(&desc) : sp.list.preview[i]};
    }
    sp.rows = items;
    sp.n = n;

    size_t pick = 0;
    TuiPickBinding binding = {session_delete_row, &sp, TUI_PICK_DELETE};
    TuiPickAction act = {items, n, &binding, 1,
                         STR(TUI_KEY_DELETE " deletes the selected session")};
    b8 chosen = tui_pick_action(STR("pick a session"), n, n, TUI_PICK_FIRST,
                                TUI_PICK_NONE, &act, &pick);
    if (sp.deleted && !chosen) {
        char msg[64];
        snprintf(msg, sizeof msg, "deleted %zu saved session%s", sp.deleted,
                 sp.deleted == 1 ? "" : "s");
        tui_notice(str_c(msg));
    }
    if (!chosen || pick >= sp.n) return;

    Str src = session_read(sp.list.path[pick], scratch);
    if (!src.n) {
        tui_notice(STR("could not read that session"));
        return;
    }
    conv_truncate(conv, 1);
    task_release(ag);
    cache_guard_begin(&g_cache);
    ag->pending_n = 0;
    persist->off = session_mark;
    b8 whole = session_apply(sess, src, sp.list.path[pick], sp.list.name[pick],
                             conv, persist, scratch);
    tui_batch_begin();
    tui_clear();
    render_conv(conv, ag->cfg, ag->show_instructions, scratch);
    tui_batch_end();
    b8 saved = sess->read_only || save_session(ag);
    if (!whole && saved)
        tui_notice(STR("session truncated: the conversation is full"));
    if (sess->read_only) tui_notice(READ_ONLY_NOTICE);
}

static b8 resume_latest(Session *sess, Conv *conv, Arena *persist,
                        Arena *scratch, b8 *truncated) {
    *truncated = false;
    arena_reset(scratch);
    SessionList list;
    Str src = {0};
    if (session_list(sess, scratch, &list, 1))
        src = session_read(list.path[0], scratch);
    if (!src.n) {
        arena_reset(scratch);
        return false;
    }
    *truncated = !session_apply(sess, src, list.path[0], list.name[0], conv,
                                persist, scratch);
    arena_reset(scratch);
    return true;
}


#define REWIND_PREVIEW_BYTES 72
static Str preview_line(Arena *a, Str s) {
    char tmp[REWIND_PREVIEW_BYTES];
    size_t n = 0;
    for (size_t i = 0; i < s.n && n < sizeof tmp; i++) {
        u8 c = (u8)s.p[i];
        tmp[n++] = c < 0x20 ? ' ' : (char)c;
    }
    while (n && ((u8)tmp[n - 1] & 0xc0u) == 0x80u) n--;
    Buf b;
    buf_init(&b, a, n + 8);
    buf_put(&b, tmp, n);
    if (s.n > n) buf_puts(&b, STR("..."));
    return buf_ok(&b) ? buf_finish(&b) : (Str){0};
}

static Str escape_command_prefix(Arena *a, Str s) {
    size_t at = media_tags_end(s, AGENT_MAX_MEDIA_PER_TURN);
    if (at >= s.n || (s.p[at] != '/' && s.p[at] != '!')) return s;
    Buf b;
    buf_init(&b, a, s.n + 2);
    buf_put(&b, s.p, at);
    buf_putc(&b, '\\');
    buf_puts(&b, str_drop(s, at));
    return buf_ok(&b) ? buf_finish(&b) : s;
}

static void rewind_conversation(Agent *ag) {
    Conv *conv = ag->conv;
    Session *sess = ag->sess;
    Arena *scratch = ag->scratch;
    arena_reset(scratch);
    size_t count = 0;
    for (size_t i = 0; i < conv->n; i++)
        if (conv->role[i] == M_USER && !conv_is_shell(conv, i)
            && !conv_is_note(conv, i))
            count++;
    if (!count) {
        tui_notice(STR("no message to go back to"));
        return;
    }
    size_t skip = count > AGENT_MAX_POPUP ? count - AGENT_MAX_POPUP : 0;
    size_t cap = count - skip;
    size_t *at = arena_new(scratch, size_t, cap);
    TuiCmd *items = arena_new(scratch, TuiCmd, cap);
    if (!at || !items) {
        tui_notice(STR("out of memory listing messages"));
        return;
    }
    size_t n = 0;
    for (size_t i = 0; i < conv->n; i++) {
        if (conv->role[i] != M_USER || conv_is_shell(conv, i)
            || conv_is_note(conv, i))
            continue;
        if (skip) {
            skip--;
            continue;
        }
        at[n] = i;
        items[n] = (TuiCmd){preview_line(scratch, conv->text[i]), (Str){0}};
        n++;
    }


    size_t pick = 0;
    if (!tui_pick(STR("rewind to a message"), items, n, TUI_PICK_LAST,
                  TUI_PICK_NONE, &pick))
        return;
    size_t slot = at[pick];
    size_t img_off = conv->media_off[slot], img_n = conv->media_n[slot];
    size_t mark = scratch->off;
    tui_set_input(escape_command_prefix(scratch, conv->text[slot]));
    scratch->off = mark;
    conv_truncate(conv, slot);
    task_release(ag);
    cache_guard_begin(&g_cache);
    ag->pending_n = 0;
    if (img_n && conv->media && img_n <= AGENT_MAX_MEDIA_PER_TURN) {
        conv->media->n = img_off + img_n;
        for (size_t k = 0; k < img_n; k++)
            ag->pending[ag->pending_n++] = img_off + k;
    }
    tui_batch_begin();
    tui_clear();
    render_conv(conv, ag->cfg, ag->show_instructions, scratch);
    tui_batch_end();

    char err[256] = {0};
    if (!session_rewind(sess, conv, err, sizeof err)
        && !session_fork(sess, conv, err, sizeof err)) {
        session_begin(sess);
        save_session(ag);
    }
}


static void fork_session(Agent *ag) {
    Session *sess = ag->sess;
    const Conv *conv = ag->conv;
    if (conv->n <= 1) {
        tui_notice(STR("nothing to fork yet"));
        return;
    }
    if (!sess->dir.n) {
        tui_notice(STR("sessions are not saved here: nothing to fork"));
        return;
    }
    char err[256] = {0};
    if (!session_fork(sess, conv, err, sizeof err)) {
        char msg[384];
        snprintf(msg, sizeof msg, "could not start a forked session: %s",
                 err[0] ? err : "unknown persistence failure");
        tui_notice(str_c(msg));
        return;
    }
    ag->session_save_failed = false;
    tui_notice(STR("forked: this copy continues, the original is unchanged"));
}

static void copy_last_reply(const Conv *conv) {
    for (size_t i = conv->n; i-- > 0;) {
        if (conv->role[i] != M_ASSISTANT || conv_is_call(conv, i)) continue;
        if (!conv->text[i].n) continue;
        switch (tui_copy(conv->text[i])) {
            case TUI_COPY_TOO_LARGE:
                tui_notice(STR("that response is too large to copy"));
                break;
            case TUI_COPY_DONE:
                tui_notice(STR("copied the last response"));
                break;
            case TUI_COPY_TMUX_UNCONFIRMED:
                tui_notice(AGENT_TMUX_COPY_NOTICE);
                break;
        }
        return;
    }
    tui_notice(STR("no response to copy"));
}

static void show_todo(void) {
    static struct {
        TuiCmd rows[AGENT_MAX_TODOS];
    } view;

    const TodoList *l = todo_current();
    if (!l->n) {
        tui_notice(STR("no step list yet; the model writes one for work of "
                       "several steps"));
        return;
    }
    for (size_t i = 0; i < l->n; i++) {
        view.rows[i].name = l->status[i] == TODO_DONE      ? STR("done")
                            : l->status[i] == TODO_ACTIVE  ? STR("now")
                            : l->status[i] == TODO_WAITING ? STR("wait")
                                                           : STR("next");
        view.rows[i].desc = todo_text(l, i);
    }
    tui_info(STR("step list"), view.rows, l->n);
}

static void show_mcp(Arena *scratch) {
    static struct {
        TuiCmd rows[AGENT_MAX_MCP_SERVERS];
        char desc[AGENT_MAX_MCP_SERVERS][256];
        McpInfo info[AGENT_MAX_MCP_SERVERS];
    } view;

    if (!mcp_enabled()) {
        tui_notice(STR("MCP is off; set mcp = on to use servers from "
                       "mcp.json"));
        return;
    }
    size_t n = mcp_list(view.info, AGENT_MAX_MCP_SERVERS);
    if (!n) {
        tui_notice(STR("no MCP server is configured in mcp.json"));
        return;
    }
    size_t mark = scratch->off;
    for (size_t i = 0; i < n; i++) {
        const McpInfo *s = &view.info[i];
        Str state = mcp_status_name(s->status);
        Str from =
            s->origin == MCP_FROM_PROJECT ? STR("project") : STR("config");
        Str how = s->transport == MCP_HTTP ? STR("http") : STR("stdio");
        Str argv = mcp_argv_text(s->name, scratch);
        i32 len;
        if (s->err.n)
            len = snprintf(view.desc[i], sizeof view.desc[i],
                           "%.*s: %.*s (%.*s)", (i32)state.n, state.p,
                           (i32)s->err.n, s->err.p, (i32)from.n, from.p);
        else if (s->status == MCP_UNAPPROVED)
            len = snprintf(view.desc[i], sizeof view.desc[i],
                           "%.*s, from a %.*s file: %.*s", (i32)state.n,
                           state.p, (i32)from.n, from.p, (i32)argv.n, argv.p);
        else
            len = snprintf(view.desc[i], sizeof view.desc[i],
                           "%.*s, %zu tools, %.*s%s%.*s, %.*s: %.*s",
                           (i32)state.n, state.p, s->tools, (i32)how.n, how.p,
                           s->protocol.n ? " " : "", (i32)s->protocol.n,
                           s->protocol.p, (i32)from.n, from.p,
                           (i32)s->command.n, s->command.p);
        size_t desc_n = len <= 0 ? 0 : (size_t)len;
        if (desc_n >= sizeof view.desc[i]) desc_n = sizeof view.desc[i] - 1;
        view.rows[i].name = s->name;
        view.rows[i].desc = (Str){view.desc[i], desc_n};
    }
    scratch->off = mark;
    tui_info(STR("MCP servers"), view.rows, n);
}

static void notice_fmt(const char *fmt, ...)
    __attribute__((format(printf, 1, 2)));
static void notice_fmt(const char *fmt, ...) {
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    i32 len = vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (len <= 0) return;
    size_t n = (size_t)len < sizeof msg ? (size_t)len : sizeof msg - 1;
    tui_notice((Str){msg, n});
}

/* ---- reply versions ------------------------------------------------------
 * Making or showing a version appends one line to the session file. The next
 * message rewrites the file once, so only the version on screen stays.
 */
static void rewrite_session(Agent *ag) {
    if (ag->sess->read_only) return;
    char err[256] = {0};
    if (session_rewind(ag->sess, ag->conv, err, sizeof err)
        || session_fork(ag->sess, ag->conv, err, sizeof err))
        return;
    session_begin(ag->sess);
    save_session(ag);
}

static void save_version(Agent *ag, VersionOp op, b8 saved_before) {
    char err[256] = {0};
    if (saved_before
        && session_save_version(ag->sess, ag->conv, op, err, sizeof err))
        return;
    rewrite_session(ag);
}

static void versions_settle(Agent *ag) {
    b8 kept = versions_total(ag->conv) != 0;
    versions_drop(ag->conv);
    if (!kept) return;
    rewrite_session(ag);
    if (ag->echo) tview_paint(ag, 0, false);
}

static void version_refused(VersionStatus status, const char *lead) {
    if (status == VERSION_TOO_MANY)
        notice_fmt("%sa reply keeps at most %d versions", lead,
                   AGENT_MAX_VERSIONS);
    else if (status == VERSION_TOO_BIG)
        notice_fmt("%sa reply keeps at most %u MiB of versions", lead,
                   AGENT_MAX_VERSION_BYTES >> 20);
    else if (status == VERSION_TOO_LONG)
        notice_fmt("%sa reply keeps at most %d messages across its versions",
                   lead, AGENT_MAX_VERSION_ROWS);
}

static b8 run_fits_chat(const Agent *ag, size_t at) {
    const Conv *c = ag->conv;
    for (size_t i = at; i < c->n; i++) {
        if (c->media_n[i] || conv_is_shell(c, i)) return false;
        if (!conv_is_call(c, i)) continue;
        size_t tool = tools_find(ag->tools, c->tool_name[i]);
        if (tool == TOOL_NONE || !(ag->tools->modes[tool] & TOOL_IN_CHAT))
            return false;
    }
    return true;
}

static void version_telemetry(const Conv *c, Str action) {
    TelEvent e;
    tel_open(&e, "version");
    tel_str(&e, "action", action);
    tel_int(&e, "count", (i64)versions_total(c));
    tel_send(&e);
}


static void attach_notice(const Agent *ag, size_t id) {
    char what[64];
    media_describe(what, sizeof what, &g_media, id);
    notice_fmt("attached [Image #%zu] %.*s - %s", ag->pending_n,
               (i32)g_media.label[id].n, g_media.label[id].p, what);
}

static void show_mcp_prompts(Arena *scratch) {
    static struct {
        TuiCmd rows[32];
        char text[8192];
    } view;

    size_t mark = scratch->off;
    Buf b;
    buf_init(&b, scratch, 4096);
    char err[256];
    if (!mcp_prompt_list(scratch, &b, err, sizeof err)) {
        scratch->off = mark;
        notice_fmt("%s", err);
        return;
    }
    Str all = buf_finish(&b);
    size_t used = all.n < sizeof view.text ? all.n : sizeof view.text;
    memcpy(view.text, all.p, used);
    scratch->off = mark;

    Str text = {view.text, used};
    size_t off = 0, n = 0;
    Str line;
    while (n < 32 && str_line(text, &off, &line)) {
        Str name = line, desc = {0};
        for (size_t i = 0; i + 3 <= line.n; i++)
            if (!memcmp(line.p + i, " - ", 3)) {
                name = str_take(line, i);
                desc = str_drop(line, i + 3);
                break;
            }
        view.rows[n].name = name;
        view.rows[n].desc = desc;
        n++;
    }
    tui_info(STR("MCP prompts"), view.rows, n);
}

static void mcp_starting(Str name, void *ud);

static void mcp_prompt_command(Str rest, Arena *scratch) {
    size_t cut = 0;
    while (cut < rest.n && rest.p[cut] != ' ' && rest.p[cut] != '\t') cut++;
    Str server = str_take(rest, cut);
    Str tail = str_trim(str_drop(rest, cut));
    cut = 0;
    while (cut < tail.n && tail.p[cut] != ' ' && tail.p[cut] != '\t') cut++;
    Str name = str_take(tail, cut);
    Str args = str_trim(str_drop(tail, cut));
    if (!server.n || !name.n) {
        notice_fmt("/mcp prompt takes a server, a prompt name, and any "
                   "key=value arguments");
        return;
    }

    size_t mark = scratch->off;
    Buf b;
    buf_init(&b, scratch, 4096);
    char err[256];
    if (!mcp_prompt_get(server, name, args, scratch, &b, err, sizeof err)) {
        scratch->off = mark;
        notice_fmt("%s", err);
        return;
    }
    Str prompt = buf_finish(&b);
    if (prompt.n >= AGENT_LINE_BUF) {
        scratch->off = mark;
        notice_fmt("the prompt is over %u bytes and does not fit in the "
                   "composer",
                   (unsigned)(AGENT_LINE_BUF - 1));
        return;
    }
    tui_set_input(prompt);
    scratch->off = mark;
    notice_fmt("loaded %.*s from %.*s; edit it or press enter to send",
               (i32)name.n, name.p, (i32)server.n, server.p);
}

static void mcp_command(Str args, Arena *scratch) {
    args = str_trim(args);
    if (!mcp_enabled()) {
        tui_notice(STR("MCP is off; set mcp = on to use servers from "
                       "mcp.json"));
        return;
    }
    if (!args.n) {
        show_mcp(scratch);
        return;
    }
    size_t cut = 0;
    while (cut < args.n && args.p[cut] != ' ' && args.p[cut] != '\t') cut++;
    Str verb = str_take(args, cut);
    Str name = str_trim(str_drop(args, cut));

    if (str_eq(verb, STR("prompts"))) {
        mcp_refresh(scratch, mcp_starting, NULL);
        tui_activity_end();
        arena_reset(scratch);
        show_mcp_prompts(scratch);
        return;
    }
    if (str_eq(verb, STR("prompt"))) {
        mcp_refresh(scratch, mcp_starting, NULL);
        tui_activity_end();
        arena_reset(scratch);
        mcp_prompt_command(name, scratch);
        return;
    }

    McpAction what;
    if (str_eq(verb, STR("approve")))
        what = MCP_DO_APPROVE;
    else if (str_eq(verb, STR("reject")))
        what = MCP_DO_REJECT;
    else if (str_eq(verb, STR("restart")))
        what = MCP_DO_RESTART;
    else if (str_eq(verb, STR("disable")))
        what = MCP_DO_DISABLE;
    else {
        notice_fmt("/mcp takes approve, reject, restart or disable with a "
                   "server name, prompts, or prompt with a server and a "
                   "prompt name");
        return;
    }
    if (!name.n) {
        notice_fmt("/mcp %.*s needs a server name", (i32)verb.n, verb.p);
        return;
    }

    char msg[256];
    size_t mark = scratch->off;
    b8 ok = mcp_manage(what, name, scratch, msg, sizeof msg);
    scratch->off = mark;
    if (ok && what == MCP_DO_APPROVE) {
        tui_block();
        tui_write(STR("[approval pins the command line, not the contents of "
                      "a script it runs]\n"));
    }
    notice_fmt("%s", msg);
}


static b8 draft_names_image(Str draft, size_t num) {
    char tag[24];
    i32 n = snprintf(tag, sizeof tag, "[Image #%zu]", num);
    if (n <= 0) return false;
    Str want = {tag, (size_t)n};
    for (size_t i = 0; i + want.n <= draft.n; i++)
        if (str_starts(str_drop(draft, i), want)) return true;
    return false;
}

static void pending_drop_unnamed(Agent *ag, Str carried) {
    if (!ag->pending_n || !tui_is_fullscreen()) return;
    size_t mark = ag->scratch->off;
    Str draft = tui_input();
    size_t cur = tui_input_cursor();

    b8 named[AGENT_MAX_MEDIA_PER_TURN] = {0};
    size_t live = 0;
    for (size_t i = 0; i < ag->pending_n; i++) {
        named[i] = draft_names_image(draft, i + 1)
                   || draft_names_image(carried, i + 1);
        if (named[i]) live++;
    }
    if (live == ag->pending_n) {
        ag->scratch->off = mark;
        return;
    }

    size_t renum[AGENT_MAX_MEDIA_PER_TURN] = {0};
    size_t kept[AGENT_MAX_MEDIA_PER_TURN];
    size_t n = 0;
    for (size_t i = 0; i < ag->pending_n; i++)
        if (named[i]) {
            kept[n] = ag->pending[i];
            renum[i] = ++n;
        }

    Buf b;
    buf_init(&b, ag->scratch, draft.n + 32);
    size_t moved = SIZE_MAX;
    for (size_t i = 0; i < draft.n; i++) {
        if (moved == SIZE_MAX && i >= cur) moved = b.n;
        size_t num, len;
        if (!media_tag_at(draft, i, ag->pending_n, &num, &len)) {
            buf_putc(&b, draft.p[i]);
            continue;
        }
        if (renum[num - 1]) buf_putf(&b, "[Image #%zu]", renum[num - 1]);
        i += len - 1;
    }
    Str line = buf_finish(&b);
    if (buf_ok(&b) && !str_eq(line, draft)) tui_set_input_at(line, moved);

    size_t base = ag->pending[0];
    if (n)
        media_keep(&g_media, base, kept, n);
    else if (base <= g_media.n)
        g_media.n = base;
    for (size_t i = 0; i < n; i++) ag->pending[i] = base + i;
    ag->pending_n = n;
    ag->scratch->off = mark;
}


static b8 composer_space(char c) {
    return c == ' ' || c == '\n';
}

static void composer_restore_pending(const Agent *ag) {
    if (!ag->pending_n) return;
    size_t mark = ag->scratch->off;
    Str draft = tui_input();
    size_t cur = tui_input_cursor();
    if (cur > draft.n) cur = draft.n;
    Buf b;
    buf_init(&b, ag->scratch, draft.n + 32 * ag->pending_n);
    buf_puts(&b, str_take(draft, cur));
    b8 placed = false;
    for (size_t i = 0; i < ag->pending_n; i++) {
        if (draft_names_image(draft, i + 1)) continue;
        if (b.n && !composer_space(b.p[b.n - 1])) buf_putc(&b, ' ');
        buf_putf(&b, "[Image #%zu]", i + 1);
        placed = true;
    }
    if (placed && (cur == draft.n || !composer_space(draft.p[cur])))
        buf_putc(&b, ' ');
    size_t want = b.n;
    buf_puts(&b, str_drop(draft, cur));
    Str line = buf_finish(&b);
    if (placed && buf_ok(&b)) tui_set_input_at(line, want);
    ag->scratch->off = mark;
}

static size_t attach_from_clipboard(Agent *ag, char *err, size_t err_cap) {
    Str bytes;
    if (!clipboard_image(ag->scratch, &bytes, err, err_cap)) return MEDIA_NONE;
    return media_add(&g_media, ag->persist, bytes, STR("clipboard"), err,
                     err_cap);
}

static b8 pending_fits(const Agent *ag, size_t added, char *err,
                       size_t err_cap) {
    size_t total = media_encoded_size(&g_media, added);
    for (size_t i = 0; i < ag->pending_n; i++)
        total += media_encoded_size(&g_media, ag->pending[i]);
    if (total <= ag->cfg->image_budget) return true;
    char have[32], max[32];
    spill_size_text(have, sizeof have, total);
    spill_size_text(max, sizeof max, ag->cfg->image_budget);
    snprintf(err, err_cap,
             "these images come to %s once encoded; image_budget_mb allows %s",
             have, max);
    return false;
}

static void attach_image(Agent *ag, Str path, Str carried) {
    path = str_trim(path);

    if (!ag->conv->media) {
        notice_fmt("images are off: set images = auto to attach one");
        return;
    }
    pending_drop_unnamed(ag, carried);

    TelEvent e;
    tel_open(&e, "attach");
    tel_bool(&e, "clipboard", !path.n);
    if (ag->pending_n >= AGENT_MAX_MEDIA_PER_TURN) {
        notice_fmt("a message carries at most %d images; send this one first",
                   AGENT_MAX_MEDIA_PER_TURN);
        composer_restore_pending(ag);
        tel_bool(&e, "ok", false);
        tel_send(&e);
        return;
    }
    char err[256] = {0};
    size_t mark = ag->scratch->off;
    size_t held = ag->persist->off;

    size_t id = path.n ? media_add_file(&g_media, ag->persist, ag->scratch,
                                        path, err, sizeof err)
                       : attach_from_clipboard(ag, err, sizeof err);
    if (id != MEDIA_NONE && !pending_fits(ag, id, err, sizeof err)) {
        g_media.n = id;
        ag->persist->off = held;
        id = MEDIA_NONE;
    }
    if (id == MEDIA_NONE) {
        ag->scratch->off = mark;
        notice_fmt("%s", err);
        composer_restore_pending(ag);
        tel_bool(&e, "ok", false);
        tel_send(&e);
        return;
    }
    ag->pending[ag->pending_n++] = id;
    composer_restore_pending(ag);
    attach_notice(ag, id);
    ag->scratch->off = mark;
    tel_bool(&e, "ok", true);
    tel_bucket(&e, "kb", g_media.bytes[id].n / 1024);
    tel_bucket(&e, "pixels", (u64)g_media.w[id] * g_media.h[id]);
    tel_int(&e, "pending", (i64)ag->pending_n);
    tel_send(&e);
}


static Str turn_bind_images(Agent *ag, Str text, size_t *off, size_t *count) {
    *off = *count = 0;
    if (!ag->pending_n) return str_dup(ag->persist, text);
    size_t mark = ag->scratch->off;

    b8 named[AGENT_MAX_MEDIA_PER_TURN] = {0};
    for (size_t i = 0; i < text.n; i++) {
        size_t num, len;
        if (!media_tag_at(text, i, ag->pending_n, &num, &len)) continue;
        named[num - 1] = true;
        i += len - 1;
    }

    b8 none = true;
    for (size_t i = 0; i < ag->pending_n; i++) none = none && !named[i];
    /* NOTE: without the full-screen composer no marker is ever shown, so
     * a line that names none carries them all. */
    if (none && !tui_is_fullscreen())
        for (size_t i = 0; i < ag->pending_n; i++) named[i] = true;

    size_t renum[AGENT_MAX_MEDIA_PER_TURN] = {0};
    size_t kept[AGENT_MAX_MEDIA_PER_TURN];
    size_t n = 0;
    for (size_t i = 0; i < ag->pending_n; i++)
        if (named[i]) {
            kept[n] = ag->pending[i];
            renum[i] = ++n;
        }

    Buf b;
    buf_init(&b, ag->scratch, text.n + 32);
    b8 appended[AGENT_MAX_MEDIA_PER_TURN] = {0};
    for (size_t i = 0; i < text.n; i++) {
        size_t num, len;
        if (!media_tag_at(text, i, ag->pending_n, &num, &len)) {
            buf_putc(&b, text.p[i]);
            continue;
        }
        if (renum[num - 1]) {
            buf_putf(&b, "[Image #%zu]", renum[num - 1]);
            appended[num - 1] = true;
        }
        i += len - 1;
    }
    for (size_t i = 0; i < ag->pending_n; i++) {
        if (!renum[i] || appended[i]) continue;
        if (b.n) buf_putc(&b, '\n');
        buf_putf(&b, "[Image #%zu]", renum[i]);
    }
    Str full = buf_finish(&b);

    Str stored = buf_ok(&b) ? str_dup(ag->persist, str_trim(full)) : (Str){0};
    ag->scratch->off = mark;
    if (!stored.p) return (Str){0};
    if (n) *off = media_keep(&g_media, ag->pending[0], kept, n);
    *count = n;
    return stored;
}

static void export_session(const Conv *conv, Str requested) {
    if (conv->n <= 1) {
        tui_notice(STR("nothing to export yet"));
        return;
    }
    char path[AGENT_MAX_PATH];
    char err[256];
    if (!session_export_markdown(conv, requested, path, sizeof path, err,
                                 sizeof err)) {
        notice_fmt("could not export session: %s", err);
        return;
    }
    notice_fmt("exported session to %s", path);
}

static void edit_draft(Arena *scratch) {
    if (!tui_is_fullscreen()) {
        tui_notice(STR("the editor needs the full-screen terminal UI"));
        return;
    }
    size_t mark = scratch->off;
    char err[256];
    Str saved;
    EditorResult r = editor_edit(tui_input(), tui_input_cursor(), scratch,
                                 &saved, err, sizeof err);
    if (r == EDITOR_FAILED) notice_fmt("%s; the draft is unchanged", err);
    if (r == EDITOR_TOO_BIG || (r == EDITOR_SAVED && !tui_load_input(saved))) {
        char limit[32];
        spill_size_text(limit, sizeof limit, AGENT_LINE_BUF);
        notice_fmt("the saved text does not fit the composer's %s; the draft "
                   "is unchanged",
                   limit);
    }
    scratch->off = mark;
}


static b8 name_session(Agent *ag, b8 manual, b8 *interrupted_out);


static void title_command(Agent *ag, Str arg) {
    Session *sess = ag->sess;
    arg = str_trim(arg);

    if (!sess->path.n || ag->conv->n <= 1) {
        tui_notice(STR("nothing to name yet"));
        return;
    }
    if (read_only_blocked(ag)) return;
    if (str_eq(arg, STR("auto"))) {
        name_session(ag, true, NULL);
        return;
    }
    char buf[AGENT_MAX_TITLE + 1];
    if (!arg.n) {
        snprintf(buf, sizeof buf, "%.*s", (i32)sess->title.n, sess->title.p);
        if (!tui_ask_edit(STR("session title"), true, buf, sizeof buf)) return;
        arg = str_c(buf);
    }
    if (!session_set_title(sess, arg)) {
        tui_notice(STR("could not name this session"));
        return;
    }
    if (!sess->title.n) {
        tui_notice(STR("session title cleared"));
        return;
    }
    notice_fmt("session named: %.*s", (i32)sess->title.n, sess->title.p);
}

static b8 command_offered(Str name) {
    for (size_t i = 0; i < g_commands.n; i++)
        if (str_eq(g_commands.v[i].name, name)) return true;
    return false;
}

static Str command_word(Str line) {
    for (size_t i = 0; i < line.n; i++)
        if (line.p[i] == ' ') return str_take(line, i);
    return line;
}


static void telemetry_command(Str line) {
    Str word = line;
    for (size_t i = 0; i < line.n; i++)
        if (line.p[i] == ' ') {
            word = str_take(line, i);
            break;
        }
    b8 offered = command_offered(word);
    TelEvent e;
    tel_open(&e, "command");
    tel_str(&e, "name", offered ? word : STR("(unknown)"));
    tel_send(&e);
}

/* ---- /model --------------------------------------------------------------
 * One list, every provider. A model is a (provider, model) pair, because an
 * id belongs to the endpoint that serves it: choosing a row selects the
 * connection as well as the model, and nothing else in a session selects an
 * endpoint. /provider creates connections; this is where they are used.
 */

enum { MODEL_ACTION_NONE, MODEL_ACTION_MANUAL, MODEL_ACTION_CONFIGURE };

typedef struct {
    Catalog *cat;
    Str *label;
    Str *starred;
    size_t *order;
    TuiCmd *rows;
    size_t live;
    Favorites fav;
    b8 named;
    Str provider;
    Str current;
    Str small;
    Str small_owner;
    Config *cfg;
    Arena *arena;
    u8 requested;
    size_t acted;
    char msg[192];
} ModelPick;


static void profile_text(char *out, size_t cap, Str v) {
    if (!v.n) {
        out[0] = '\0';
        return;
    }
    snprintf(out, cap, "%.*s", (i32)v.n, v.p);
}

static b8 reasoning_template_ok(Str templ, Arena *scratch) {
    size_t mark = scratch->off;
    const JVal *v = json_parse(scratch, templ);
    b8 ok = v && v->type == J_OBJ;
    scratch->off = mark;
    if (!ok) tui_notice(STR("reasoning template must be a JSON object"));
    return ok;
}

static b8 edit_model_profile(Config *cfg, Str provider, Str model,
                             Arena *scratch) {
    if (!provider.n || !model.n) {
        tui_notice(STR("model settings need a named provider"));
        return false;
    }
    b8 live = str_eq(provider, cfg->provider) && str_eq(model, cfg->model);
    ModelProfile old;
    model_profile_load(&old, provider, model, scratch, scratch);
    char window[32] = {0};
    char elide[16] = {0};
    char efforts[AGENT_MAX_REASONING_LIST + 1] = {0};
    char effort[AGENT_MAX_REASONING_LIST + 1] = {0};
    char templ[AGENT_MAX_REASONING_TEMPLATE + 1] = {0};
    if (old.context_window)
        snprintf(window, sizeof window, "%zu", old.context_window);
    if (old.elide_at) snprintf(elide, sizeof elide, "%u", old.elide_at);
    const TuiCmd modes[] = {
        {STR("Off"), STR("Send no reasoning fields, and forget the efforts")},
        {STR("Named efforts"), STR("Choose from user-defined string values")},
        {STR("Custom JSON"), STR("Add a user-defined request object")},
    };
    size_t mode = old.reasoning_template.n  ? 2
                  : old.reasoning_efforts.n ? 1
                                            : 0;
    if (!tui_ask_edit(STR("context window (tokens; empty is unknown)"), true,
                      window, sizeof window)
        || !tui_ask_edit(STR("elide old tool output at (percent of the "
                             "window; empty uses elide_at)"),
                         true, elide, sizeof elide)
        || !tui_pick(STR("reasoning control for this model"), modes, 3,
                     TUI_PICK_FIRST, mode, &mode))
        return false;
    if (mode == 1) {
        profile_text(efforts, sizeof efforts, old.reasoning_efforts);
        profile_text(effort, sizeof effort, old.reasoning_effort);
        if (!tui_ask_edit(STR("reasoning efforts (comma separated)"), false,
                          efforts, sizeof efforts)
            || !tui_ask_edit(STR("active effort (empty is Off)"), true, effort,
                             sizeof effort))
            return false;
    } else if (mode == 2) {
        profile_text(templ, sizeof templ, old.reasoning_template);
        if (!tui_ask_edit(STR("request JSON object"), false, templ,
                          sizeof templ))
            return false;
        if (!reasoning_template_ok(str_c(templ), scratch)) return false;
        profile_text(efforts, sizeof efforts, old.reasoning_efforts);
    }
    ModelProfile p = {.reasoning_efforts = str_c(efforts),
                      .reasoning_effort = str_c(effort),
                      .reasoning_template = str_c(templ),
                      .configured = true};
    if (window[0]) {
        b8 ok = false;
        i64 n = str_int(str_c(window), &ok);
        if (!ok || n <= 0 || (u64)n > (u64)AGENT_MAX_CONTEXT_WINDOW) {
            tui_notice(STR("context window must be a positive token count"));
            return false;
        }
        p.context_window = (size_t)n;
    }
    if (elide[0]) {
        b8 ok = conf_value_ok(CONF_ELIDE_AT, str_c(elide));
        p.elide_at = ok ? (u32)str_int(str_c(elide), NULL) : 0;
        if (!ok || p.elide_at >= cfg->compact_at) {
            notice_fmt("elide_at must be at least %d and below compact_at (%u)",
                       AGENT_ELIDE_AT_MIN, cfg->compact_at);
            return false;
        }
    }
    if (!model_profile_save(provider, model, &p, scratch)
        || (live && !config_set_model_profile(cfg, &p))) {
        tui_notice(STR("invalid model settings or could not write config"));
        return false;
    }
    if (live) {
        ctx_set_window(&g_ctx, cfg->context_window);
        show_reasoning(cfg);
    }
    tui_notice(STR("model settings saved"));
    return true;
}

static Str model_label(ModelPick *mp, size_t i) {
    if (!mp->label[i].p) {
        Str name = mp->cat->model[i], owner = mp->cat->provider[i];
        if (!mp->named || !owner.n) return name;
        Buf b;
        buf_init(&b, mp->arena, name.n + owner.n + 4);
        buf_puts(&b, name);
        buf_puts(&b, STR(" @ "));
        buf_puts(&b, owner);
        if (!buf_ok(&b)) return name;
        mp->label[i] = buf_finish(&b);
    }
    return mp->label[i];
}


static Str model_starred(ModelPick *mp, size_t i) {
    if (!mp->starred[i].p) {
        Str name = model_label(mp, i);
        Buf b;
        buf_init(&b, mp->arena, name.n + 3);
        buf_puts(&b, STR("* "));
        buf_puts(&b, name);
        if (!buf_ok(&b)) return name;
        mp->starred[i] = buf_finish(&b);
    }
    return mp->starred[i];
}


static b8 model_is_current(const ModelPick *mp, size_t i) {
    return str_eq(mp->cat->model[i], mp->current)
           && str_eq(mp->cat->provider[i], mp->provider);
}

static b8 model_is_small(const ModelPick *mp, size_t i) {
    if (!mp->small.n || !str_eq(mp->cat->model[i], mp->small)) return false;
    Str owner = mp->small_owner.n ? mp->small_owner : mp->provider;
    return str_eq(mp->cat->provider[i], owner);
}

static void model_row(ModelPick *mp, size_t row, size_t i, b8 fav) {
    mp->order[row] = i;
    Str name = fav ? model_starred(mp, i) : model_label(mp, i);
    b8 current = model_is_current(mp, i);
    b8 small = model_is_small(mp, i);
    Str desc = current && small ? STR("current \xc2\xb7 small")
               : current        ? STR("current")
               : small          ? STR("small")
                                : (Str){0};
    mp->rows[row] = (TuiCmd){name, desc};
}


static size_t model_entry(const ModelPick *mp, Str provider, Str model) {
    for (size_t i = 0; i < mp->cat->n; i++)
        if (mp->cat->model[i].n && str_eq(mp->cat->model[i], model)
            && str_eq(mp->cat->provider[i], provider))
            return i;
    return SIZE_MAX;
}


static size_t model_build(void *ud) {
    ModelPick *mp = ud;
    size_t row = 0;
    for (size_t f = 0; f < mp->fav.n; f++) {
        size_t i = model_entry(mp, mp->fav.provider[f], mp->fav.model[f]);
        if (i != SIZE_MAX) model_row(mp, row++, i, true);
    }
    for (size_t i = 0; i < mp->cat->n; i++)
        if (mp->cat->model[i].n
            && !favorites_has(&mp->fav, mp->cat->provider[i],
                              mp->cat->model[i]))
            model_row(mp, row++, i, false);
    return row;
}

static size_t model_favorite(void *ud, size_t row, size_t *moved) {
    ModelPick *mp = ud;
    if (row == SIZE_MAX) {
        *moved = 0;
        return model_build(mp);
    }
    size_t i = mp->order[row];
    b8 on = false;
    char err[128] = {0};

    if (!favorites_toggle(&mp->fav, mp->cat->provider[i], mp->cat->model[i],
                          mp->arena, &on, err, sizeof err))
        snprintf(mp->msg, sizeof mp->msg, "%s",
                 err[0] ? err : "could not save the favorites");

    if (!on && i >= mp->live && !model_is_current(mp, i))
        mp->cat->model[i] = (Str){0};
    size_t rows = model_build(mp);
    *moved = row < rows ? row : rows ? rows - 1 : 0;
    for (size_t r = 0; r < rows; r++)
        if (mp->order[r] == i) {
            *moved = r;
            break;
        }
    return rows;
}

static size_t model_manual_action(void *ud, size_t row, size_t *moved) {
    ModelPick *mp = ud;
    (void)row;
    *moved = 0;
    mp->requested = MODEL_ACTION_MANUAL;
    return 0;
}


static size_t model_configure_action(void *ud, size_t row, size_t *moved) {
    ModelPick *mp = ud;
    *moved = 0;
    mp->acted = row == SIZE_MAX ? SIZE_MAX : mp->order[row];
    mp->requested = MODEL_ACTION_CONFIGURE;
    return 0;
}


static size_t model_small_action(void *ud, size_t row, size_t *moved) {
    ModelPick *mp = ud;
    if (row == SIZE_MAX) {
        *moved = 0;
        return model_build(mp);
    }
    size_t i = mp->order[row];
    b8 on = model_is_small(mp, i);
    Str next = on ? (Str){0} : mp->cat->model[i];
    Str owner = on ? (Str){0} : mp->cat->provider[i];
    b8 saved = conf_remember_pair(CONF_SMALL_MODEL, next, CONF_SMALL_PROVIDER,
                                  owner, mp->arena);
    if (!config_set_small_model(mp->cfg, next, owner))
        snprintf(mp->msg, sizeof mp->msg,
                 "out of memory storing the small model");
    else if (!saved)
        snprintf(mp->msg, sizeof mp->msg, "could not save the small model");
    mp->small = mp->cfg->small_model;
    mp->small_owner = mp->cfg->small_provider;
    *moved = row;
    return model_build(mp);
}


static b8 manual_provider(const Config *cfg, const Endpoints *eps,
                          Arena *scratch, Str *out) {
    Str names[AGENT_MAX_ENDPOINTS + 1];
    size_t n = catalog_endpoints(cfg, eps, names, AGENT_MAX_ENDPOINTS + 1);
    if (!n) return false;
    if (n == 1) {
        *out = names[0];
        return true;
    }
    TuiCmd *items = arena_new(scratch, TuiCmd, n);
    if (!items) return false;
    size_t at = 0;
    for (size_t i = 0; i < n; i++) {
        items[i] = (TuiCmd){
            names[i].n ? names[i] : STR("(the configured base URL)"), (Str){0}};
        if (str_eq(names[i], cfg->provider)) at = i;
    }
    size_t pick = 0;
    if (!tui_pick(STR("which provider serves it"), items, n, TUI_PICK_FIRST, at,
                  &pick))
        return false;
    *out = names[pick];
    return true;
}

static b8 manual_model_id(Arena *scratch, const char *why, Str *model) {
    char question[256];
    if (why && *why)
        snprintf(question, sizeof question, "%s; enter a model manually", why);
    else
        snprintf(question, sizeof question, "model id (not verified)");
    char id[AGENT_MAX_MODEL_NAME + 1];
    if (!tui_ask(str_c(question), false, id, sizeof id)) return false;
    Str saved = str_dup(scratch, str_c(id));
    if (!saved.p) {
        tui_notice(STR("out of memory storing the model"));
        return false;
    }
    *model = saved;
    return true;
}


static b8 manual_model(const Config *cfg, const Endpoints *eps, Arena *scratch,
                       const char *why, Str *provider, Str *model) {
    return manual_provider(cfg, eps, scratch, provider)
           && manual_model_id(scratch, why, model);
}

static void catalog_report(const Catalog *cat, Arena *scratch) {
    if (!cat->n_failed && !cat->full) return;
    size_t mark = scratch->off;
    Buf b;
    buf_init(&b, scratch,
             AGENT_MAX_ENDPOINTS * (AGENT_MAX_ENDPOINT_NAME + 2) + 256);
    if (cat->n_failed == 1) {
        buf_puts(&b, STR("could not list "));
        if (cat->failed[0].n) {
            buf_puts(&b, cat->failed[0]);
            buf_puts(&b, STR(": "));
        } else {
            buf_puts(&b, STR("models: "));
        }
        buf_puts(&b,
                 cat->reason[0].n ? cat->reason[0] : STR("no models returned"));
    } else if (cat->n_failed) {
        char head[64];
        snprintf(head, sizeof head,
                 "could not list %zu providers: ", cat->n_failed);
        buf_puts(&b, str_c(head));
        for (size_t i = 0; i < cat->n_failed; i++) {
            if (i) buf_puts(&b, STR(", "));
            buf_puts(&b, cat->failed[i].n ? cat->failed[i]
                                          : STR("the configured base URL"));
        }
    }
    if (cat->full) {
        char cap[64];
        snprintf(cap, sizeof cap, "only the first %d models are listed",
                 AGENT_MAX_MODELS);
        if (cat->n_failed) buf_puts(&b, STR("; "));
        buf_puts(&b, str_c(cap));
    }
    if (buf_ok(&b)) tui_notice(buf_finish(&b));
    scratch->off = mark;
}

static b8 catalog_missed(const Catalog *cat, Str provider) {
    for (size_t i = 0; i < cat->n_failed; i++)
        if (str_eq(cat->failed[i], provider)) return true;
    return false;
}

static b8 pick_model(Config *cfg, const Endpoints *eps, Catalog *cat,
                     Arena *scratch, Str *provider, Str *model, b8 *verified) {
    *verified = false;
    ModelPick mp = {0};
    mp.cat = cat;
    mp.live = cat->n;
    mp.arena = scratch;
    favorites_load(&mp.fav, eps, scratch);

    for (size_t f = 0; f < mp.fav.n; f++) {
        if (model_entry(&mp, mp.fav.provider[f], mp.fav.model[f]) != SIZE_MAX)
            continue;
        if (!catalog_missed(cat, mp.fav.provider[f])) continue;
        catalog_add(cat, mp.fav.provider[f], mp.fav.model[f]);
    }
    if (!cat->n) {
        const char *why = cat->n_failed && cat->reason[0].n
                              ? cat->reason[0].p
                              : "no models returned";
        return manual_model(cfg, eps, scratch, why, provider, model);
    }

    if (cfg->model_set
        && model_entry(&mp, cfg->provider, cfg->model) == SIZE_MAX)
        catalog_add(cat, cfg->provider, cfg->model);

    for (size_t i = 1; i < cat->n && !mp.named; i++)
        mp.named = !str_eq(cat->provider[i], cat->provider[0]);
    mp.label = arena_new(scratch, Str, cat->n);
    mp.starred = arena_new(scratch, Str, cat->n);
    mp.order = arena_new(scratch, size_t, cat->n);
    mp.rows = arena_new(scratch, TuiCmd, cat->n);
    if (!mp.label || !mp.starred || !mp.order || !mp.rows) {
        tui_notice(STR("out of memory listing models"));
        return false;
    }
    memset(mp.label, 0, cat->n * sizeof *mp.label);
    memset(mp.starred, 0, cat->n * sizeof *mp.starred);
    mp.provider = cfg->provider;
    mp.current = cfg->model;
    mp.small = cfg->small_model;
    mp.small_owner = cfg->small_provider;
    mp.cfg = cfg;
    mp.acted = SIZE_MAX;

    size_t rows = model_build(&mp);
    TuiPickBinding bindings[] = {
        {model_favorite, &mp, TUI_PICK_FAVORITE},
        {model_manual_action, &mp, TUI_PICK_OTHER_VALUE},
        {model_configure_action, &mp, TUI_PICK_CONFIGURE},

        {model_small_action, &mp, TUI_PICK_SMALL},
    };

    TuiPickAction act = {mp.rows, cat->n, bindings, 4,
                         STR(TUI_KEY_FAVORITE
                             " pins \xc2\xb7 " TUI_KEY_OTHER_VALUE
                             " manual entry \xc2\xb7 " TUI_KEY_CONFIGURE
                             " configures \xc2\xb7 " TUI_KEY_SMALL
                             " small model")};
    size_t pick = 0;
    size_t start = 0;
    for (size_t r = 0; r < rows; r++)
        if (model_is_current(&mp, mp.order[r])) {
            start = r;
            break;
        }
    b8 chosen = tui_pick_action(STR("pick a model"), rows, cat->n,
                                TUI_PICK_FIRST, start, &act, &pick);
    if (mp.msg[0]) tui_notice(str_c(mp.msg));
    if (mp.requested == MODEL_ACTION_MANUAL)
        return manual_model(cfg, eps, scratch, NULL, provider, model);
    if (mp.requested == MODEL_ACTION_CONFIGURE) {
        if (mp.acted < cat->n)
            (void)edit_model_profile(cfg, cat->provider[mp.acted],
                                     cat->model[mp.acted], scratch);
        return false;
    }
    if (!chosen) return false;
    size_t i = pick < rows ? mp.order[pick] : cat->n;
    if (i >= cat->n || !cat->model[i].n) return false;
    *provider = cat->provider[i];
    *model = cat->model[i];
    *verified = true;
    return true;
}

static b8 apply_model_profile(Config *cfg, Arena *scratch) {
    ModelProfile p;
    model_profile_load(&p, cfg->provider, cfg->model, scratch, scratch);
    return config_set_model_profile(cfg, &p);
}


static b8 no_provider(const Config *cfg) {
    return !cfg->api_key.p && !cfg->base_url_set;
}


static Str setup_hint(const Config *cfg, Arena *scratch) {
    if (!no_provider(cfg)) return (Str){0};
    size_t mark = scratch->off;
    Endpoints eps;
    size_t n = endpoints_load(&eps, scratch);
    scratch->off = mark;
    return n ? NO_MODEL_HINT : NO_PROVIDER_HINT;
}


static b8 use_model(Config *cfg, const Endpoints *eps, Str provider, Str model,
                    Arena *scratch, b8 remember, b8 *saved) {
    size_t mark = scratch->off;
    if (provider.n) {
        size_t i = endpoints_find(eps, provider);
        if (i == ENDPOINT_NONE) {
            notice_fmt("provider %.*s is no longer configured", (i32)provider.n,
                       provider.p);
            return false;
        }
        char err[AGENT_MAX_PATH + 96] = {0};
        Str key = endpoints_key(eps, i, scratch, scratch, err, sizeof err);
        if (err[0]) {
            tui_notice(str_c(err));
            scratch->off = mark;
            return false;
        }
        b8 ok = config_set_endpoint(cfg, provider, eps->base_url[i], model,
                                    eps->api[i], key);
        scratch->off = mark;
        if (!ok) {
            tui_notice(STR("out of memory storing the model"));
            return false;
        }
    } else if (!config_set_model(cfg, model)) {
        tui_notice(STR("out of memory storing the model"));
        return false;
    }
    if (!apply_model_profile(cfg, scratch)) {
        tui_notice(STR("out of memory storing model settings"));
        return false;
    }

    if (!cfg->small_provider.n)
        config_set_small_model(
            cfg, endpoints_small_model(cfg->provider, scratch), (Str){0});
    tui_set_provider(cfg->provider);
    tui_set_model(cfg->model);
    ctx_model_changed(&g_ctx);
    cache_guard_begin(&g_cache);
    ctx_set_window(&g_ctx, cfg->context_window);
    show_reasoning(cfg);
    tui_set_setup_hint((Str){0});
    tui_set_setup(false);
    b8 wrote =
        !remember || config_remember_model(cfg->provider, cfg->model, scratch);
    if (saved) *saved = wrote;
    TelEvent e;
    tel_open(&e, "model");
    tel_str(&e, "name", cfg->model);
    tel_str(&e, "provider", cfg->provider);
    tel_str(&e, "api", api_name(cfg->api));
    tel_bool(&e, "has_key", cfg->api_key.p != NULL);
    tel_send(&e);
    return true;
}


static void model_chosen_notice(Str provider, Str model, b8 verified,
                                b8 saved) {
    notice_fmt("model: %.*s%s%.*s%s%s", (i32)model.n, model.p,
               provider.n ? " @ " : "", (i32)(provider.n ? provider.n : 0),
               provider.n ? provider.p : "",
               verified ? "" : " (entered manually; not verified)",
               saved ? "" : " (not remembered: could not write state)");
}

static void model_status(Str provider, void *ud) {
    (void)ud;
    char status[AGENT_MAX_ENDPOINT_NAME + 32];
    if (provider.n)
        snprintf(status, sizeof status, "listing models: %.*s", (i32)provider.n,
                 provider.p);
    else
        snprintf(status, sizeof status, "loading models");
    tui_set_status(status);
}


static void choose_model(Config *cfg, Arena *scratch) {
    arena_reset(scratch);
    Endpoints eps;
    endpoints_load(&eps, scratch);
    Str names[AGENT_MAX_ENDPOINTS + 1];

    if (!catalog_endpoints(cfg, &eps, names, AGENT_MAX_ENDPOINTS + 1)) {
        tui_notice(eps.n ? STR("every provider is disabled: type /provider "
                               "to enable one")
                         : NO_PROVIDER_HINT);
        return;
    }
    Catalog cat;
    catalog_load(&cat, cfg, &eps, AGENT_MAX_MODELS, scratch, model_status,
                 NULL);
    tui_set_status("ready");
    catalog_report(&cat, scratch);

    Str provider = {0}, model = {0};
    b8 verified = false, saved = false;
    if (!pick_model(cfg, &eps, &cat, scratch, &provider, &model, &verified))
        return;
    if (!use_model(cfg, &eps, provider, model, scratch, true, &saved)) return;
    model_chosen_notice(provider, model, verified, saved);
}

static b8 provider_listed(const Str *names, size_t n, Str provider) {
    for (size_t i = 0; i < n; i++)
        if (str_eq(names[i], provider)) return true;
    return false;
}

static void step_model(Config *cfg, Arena *scratch, i32 dir) {
    arena_reset(scratch);
    Endpoints eps;
    endpoints_load(&eps, scratch);
    Str names[AGENT_MAX_ENDPOINTS + 1];
    size_t names_n =
        catalog_endpoints(cfg, &eps, names, AGENT_MAX_ENDPOINTS + 1);
    Favorites fav;
    favorites_load(&fav, &eps, scratch);
    size_t usable[AGENT_MAX_FAVORITES];
    size_t n = 0, at = SIZE_MAX;
    for (size_t f = 0; f < fav.n; f++) {
        if (!provider_listed(names, names_n, fav.provider[f])) continue;
        if (str_eq(fav.provider[f], cfg->provider)
            && str_eq(fav.model[f], cfg->model))
            at = n;
        usable[n++] = f;
    }
    if (!n) {
        tui_notice(STR("no favorite models; pin one with " TUI_KEY_FAVORITE
                       " in /model"));
        return;
    }
    if (n == 1 && at == 0) {
        tui_notice(STR("the only favorite model is already in use"));
        return;
    }
    size_t pick = at == SIZE_MAX ? (dir > 0 ? 0 : n - 1)
                                 : (at + (dir > 0 ? 1 : n - 1)) % n;
    Str provider = fav.provider[usable[pick]];
    Str model = fav.model[usable[pick]];
    b8 saved = false;
    if (!use_model(cfg, &eps, provider, model, scratch, true, &saved)) return;
    model_chosen_notice(provider, model, true, saved);
}


static b8 pick_key_source(SecretSource *out) {
    const TuiCmd stores[] = {
        {STR("Credentials file"),
         STR("$XDG_STATE_HOME/" AGENT_NAME "/credentials.toml, mode 0600")},
        {STR("System keyring"), STR("Secret Service, through secret-tool")},
        {STR("Password store"), STR("pass, under " AGENT_NAME "/<provider>")},
    };
    size_t pick = *out == SECRET_SERVICE ? 1 : *out == SECRET_PASS ? 2 : 0;
    if (!tui_pick(STR("where should the key be kept"), stores, 3,
                  TUI_PICK_FIRST, pick, &pick))
        return false;
    *out = pick == 1 ? SECRET_SERVICE : pick == 2 ? SECRET_PASS : SECRET_STORED;
    return true;
}

static b8 pick_api(ApiKind *out) {
    const TuiCmd apis[] = {
        {STR("openai"), STR("OpenAI-compatible chat completions")},
        {STR("anthropic"), STR("Anthropic-compatible messages API")},
    };
    size_t pick = *out == API_ANTHROPIC ? 1 : 0;
    if (!tui_pick(STR("which API does it speak"), apis, 2, TUI_PICK_FIRST, pick,
                  &pick))
        return false;
    *out = pick == 1 ? API_ANTHROPIC : API_OPENAI;
    return true;
}

static size_t probe_endpoint(const Config *cfg, Str base_url, ApiKind api,
                             Str key, Arena *scratch, Str *out, size_t max,
                             char *err, size_t err_cap) {
    Config probe = *cfg;
    probe.base_url = base_url;
    probe.api = api;
    probe.api_key = key;
    probe.provider = (Str){0};
    probe.model = (Str){0};
    tui_set_status("checking the provider");
    size_t n = provider_models(&probe, scratch, out, max, err, err_cap);
    tui_set_status("ready");
    return n;
}

static b8 keep_unlisted_endpoint(Str name, const char *why, Arena *scratch) {
    const TuiCmd actions[] = {
        {STR("Cancel"), STR("Change nothing; the provider is not stored")},
        {STR("Store anyway"), STR("Keep it; /model says if it stays silent")},
    };
    Buf title;
    buf_init(&title, scratch, name.n + strlen(why) + 32);
    buf_puts(&title, name);
    buf_puts(&title, STR(" could not be listed: "));
    buf_puts(&title, str_c(why));
    size_t action = 0;
    return tui_pick(buf_ok(&title) ? buf_finish(&title)
                                   : STR("the provider could not be listed"),
                    actions, 2, TUI_PICK_FIRST, 0, &action)
           && action == 1;
}


static void notice_models(Str name, size_t n) {
    notice_fmt("provider: %.*s (%zu model%s)", (i32)name.n, name.p, n,
               n == 1 ? "" : "s");
}

static b8 add_endpoint(Config *cfg, Arena *scratch) {
    arena_reset(scratch);
    char name[AGENT_MAX_ENDPOINT_NAME + 1];
    char url[AGENT_MAX_URL + 1];
    char key[AGENT_MAX_API_KEY + 1];
    if (!tui_ask(STR("a name for this provider"), false, name, sizeof name))
        return false;
    if (!endpoint_name_ok(str_c(name))) {
        tui_notice(STR("a provider name takes letters, digits, - and _"));
        return false;
    }

    Endpoints eps;
    endpoints_load(&eps, scratch);
    if (endpoints_find(&eps, str_c(name)) != ENDPOINT_NONE) {
        notice_fmt("a provider named %s already exists", name);
        return false;
    }
    if (eps.n >= AGENT_MAX_ENDPOINTS) {
        notice_fmt("no room for another provider (%d)", AGENT_MAX_ENDPOINTS);
        return false;
    }
    ApiKind api = API_OPENAI;
    if (!pick_api(&api)) return false;
    if (!tui_ask(STR("its base URL, ending in /v1"), false, url, sizeof url))
        return false;
    if (!str_starts(str_c(url), STR("http://"))
        && !str_starts(str_c(url), STR("https://"))) {
        tui_notice(STR("a base URL starts with http:// or https://"));
        return false;
    }
    if (!tui_ask(STR("its API key (empty if it needs none)"), true, key,
                 sizeof key))
        key[0] = '\0';
    SecretSource key_source = SECRET_STORED;
    if (key[0] && !pick_key_source(&key_source)) return false;

    Str *listed = arena_new(scratch, Str, AGENT_MAX_MODELS);
    if (!listed) {
        tui_notice(STR("out of memory listing models"));
        return false;
    }
    char list_err[192] = {0};
    size_t n_listed = probe_endpoint(
        cfg, str_c(url), api, key[0] ? str_c(key) : (Str){0}, scratch, listed,
        AGENT_MAX_MODELS, list_err, sizeof list_err);
    if (!n_listed
        && !keep_unlisted_endpoint(
            str_c(name), list_err[0] ? list_err : "no models returned",
            scratch))
        return false;

    char err[AGENT_MAX_PATH + 64] = {0};
    if (!endpoints_put(&eps, str_c(name), str_c(url), api, scratch)
        || !endpoints_save_one(str_c(name), str_c(url), api, scratch)) {
        tui_notice(STR("could not write the provider store"));
        return false;
    }

    if (!endpoints_set_key(str_c(name), str_c(key), key_source, scratch, err,
                           sizeof err)) {
        tui_notice(str_c(err[0] ? err : "could not store the API key"));
        return false;
    }
    size_t at = endpoints_find(&eps, str_c(name));
    if (at == ENDPOINT_NONE) return false;
    Str stored = eps.name[at];
    if (!no_provider(cfg)) {
        notice_models(stored, n_listed);
        return true;
    }
    Str provider = stored, model = {0};
    b8 verified = false, saved = false;
    if (n_listed) {
        Catalog cat;
        if (catalog_init(&cat, n_listed, scratch)) {
            for (size_t i = 0; i < n_listed; i++)
                catalog_add(&cat, stored, listed[i]);
            if (!pick_model(cfg, &eps, &cat, scratch, &provider, &model,
                            &verified))
                model = (Str){0};
        } else {
            tui_notice(STR("out of memory listing models"));
        }
    } else if (!manual_model_id(scratch,
                                list_err[0] ? list_err : "no models returned",
                                &model)) {
        model = (Str){0};
    }

    if (!model.n
        || !use_model(cfg, &eps, provider, model, scratch, true, &saved)) {
        notice_fmt("provider: %.*s (no model chosen yet: type /model)",
                   (i32)stored.n, stored.p);
        tui_set_setup_hint(setup_hint(cfg, scratch));
        return true;
    }
    model_chosen_notice(provider, model, verified, saved);
    return true;
}


static b8 edit_endpoint(Config *cfg, Endpoints *eps, size_t i, Arena *persist,
                        Arena *scratch) {
    char url[AGENT_MAX_URL + 1];
    char key[AGENT_MAX_API_KEY + 1];
    snprintf(url, sizeof url, "%.*s", (i32)eps->base_url[i].n,
             eps->base_url[i].p);
    if (!tui_ask_edit(STR("base URL"), false, url, sizeof url)) return false;
    if (!str_starts(str_c(url), STR("http://"))
        && !str_starts(str_c(url), STR("https://"))) {
        tui_notice(STR("a base URL starts with http:// or https://"));
        return false;
    }
    ApiKind api = eps->api[i];
    if (!pick_api(&api)) return false;

    SecretSource key_source = endpoints_key_source(eps->name[i], scratch);
    Str store = secret_source_name(key_source);
    Buf keep_desc;
    buf_init(&keep_desc, scratch, store.n + 40);
    buf_puts(&keep_desc, STR("Leave it where it is, in: "));
    buf_puts(&keep_desc, store);
    const TuiCmd key_actions[] = {
        {STR("Keep current"),
         buf_ok(&keep_desc) ? buf_finish(&keep_desc)
                            : STR("Leave the stored credential unchanged")},
        {STR("Replace"), STR("Enter and store a different credential")},
        {STR("Move"), STR("Keep the same key, change which store holds it")},
        {STR("Clear"), STR("Remove the stored credential")},
    };
    enum { KEY_KEEP, KEY_REPLACE, KEY_MOVE, KEY_CLEAR };
    size_t key_action = KEY_KEEP;
    if (!tui_pick(STR("API key"), key_actions, 4, TUI_PICK_FIRST, KEY_KEEP,
                  &key_action))
        return false;
    if (key_action == KEY_REPLACE
        && (!tui_ask(STR("replacement API key"), true, key, sizeof key)
            || !pick_key_source(&key_source)))
        return false;
    if (key_action == KEY_MOVE && !pick_key_source(&key_source)) return false;
    char err[AGENT_MAX_PATH + 64] = {0};
    Str saved_key = {0};
    if (key_action == KEY_KEEP || key_action == KEY_MOVE) {
        saved_key = endpoints_key(eps, i, persist, scratch, err, sizeof err);
        if (err[0]) {
            tui_notice(str_c(err));
            return false;
        }
        if (key_action == KEY_MOVE && !saved_key.n) {
            tui_notice(STR("this provider has no stored key to move"));
            return false;
        }
    } else if (key_action == KEY_REPLACE) {
        saved_key = str_dup(persist, str_c(key));
        if (!saved_key.p) {
            tui_notice(STR("out of memory storing the provider"));
            return false;
        }
    }

    b8 changed = !str_eq(str_c(url), eps->base_url[i]) || api != eps->api[i]
                 || key_action != KEY_KEEP;
    size_t n_listed = 0;
    char list_err[192] = {0};
    if (changed) {
        Str *listed = arena_new(scratch, Str, AGENT_MAX_MODELS);
        if (!listed) {
            tui_notice(STR("out of memory listing models"));
            return false;
        }
        n_listed =
            probe_endpoint(cfg, str_c(url), api, saved_key, scratch, listed,
                           AGENT_MAX_MODELS, list_err, sizeof list_err);
        if (!n_listed
            && !keep_unlisted_endpoint(
                eps->name[i], list_err[0] ? list_err : "no models returned",
                scratch))
            return false;
    }
    if (!endpoints_put(eps, eps->name[i], str_c(url), api, scratch)
        || !endpoints_save_one(eps->name[i], str_c(url), api, scratch)) {
        tui_notice(STR("invalid provider settings"));
        return false;
    }
    if (key_action != KEY_KEEP
        && !endpoints_set_key(eps->name[i],
                              key_action == KEY_CLEAR  ? (Str){0}
                              : key_action == KEY_MOVE ? saved_key
                                                       : str_c(key),
                              key_source, scratch, err, sizeof err)) {
        tui_notice(str_c(err[0] ? err : "could not store the API key"));
        return false;
    }

    if (str_eq(eps->name[i], cfg->provider) && cfg->model.n
        && !use_model(cfg, eps, eps->name[i], cfg->model, scratch, false, NULL))
        return false;
    if (changed && n_listed)
        notice_models(eps->name[i], n_listed);
    else
        notice_fmt("provider: %.*s updated", (i32)eps->name[i].n,
                   eps->name[i].p);
    return true;
}

static b8 delete_endpoint(Config *cfg, const Endpoints *eps, size_t i,
                          Arena *scratch) {
    const TuiCmd actions[] = {
        {STR("Keep provider"), STR("Cancel without changing either store")},
        {STR("Delete provider"), STR("Remove its settings and credential")},
    };
    Buf title;
    buf_init(&title, scratch, eps->name[i].n + 20);
    buf_puts(&title, STR("delete provider "));
    buf_puts(&title, eps->name[i]);
    buf_putc(&title, '?');
    if (!buf_ok(&title)) return false;
    size_t action = 0;
    if (!tui_pick(buf_finish(&title), actions, 2, TUI_PICK_FIRST, 0, &action)
        || action == 0)
        return false;

    Str name = eps->name[i];
    b8 serving = str_eq(name, cfg->provider);
    char err[AGENT_MAX_PATH + 64] = {0};
    if (!endpoints_delete(name, scratch, err, sizeof err)) {
        tui_notice(str_c(err[0] ? err : "could not delete the provider"));
        return false;
    }

    favorites_forget(name, scratch);
    if (serving) {
        config_remember_model((Str){0}, (Str){0}, scratch);
        cfg->provider = (Str){0};
        cfg->api_key = (Str){0};
        cfg->base_url_set = false;
        cfg->model_set = false;
        cfg->reasoning_efforts = (Str){0};
        cfg->reasoning_effort = (Str){0};
        cfg->reasoning_template = (Str){0};
        show_reasoning(cfg);
        tui_set_setup(true);
        tui_set_setup_hint(setup_hint(cfg, scratch));
    }
    notice_fmt("deleted provider: %.*s", (i32)name.n, name.p);
    return true;
}

static b8 toggle_endpoint(const Config *cfg, const Endpoints *eps, size_t i,
                          Arena *scratch) {
    Str name = eps->name[i];
    b8 enable = eps->disabled[i];
    if (eps->from_project[i]) {
        notice_fmt("provider %.*s is defined in a project file: change it "
                   "there",
                   (i32)name.n, name.p);
        return false;
    }
    if (!enable && str_eq(name, cfg->provider)) {
        notice_fmt("provider %.*s serves the current model: pick another in "
                   "/model first",
                   (i32)name.n, name.p);
        return false;
    }
    if (!enable && cfg->small_model.n && str_eq(name, cfg->small_provider)) {
        notice_fmt("provider %.*s serves the small model: pick another in "
                   "/model first",
                   (i32)name.n, name.p);
        return false;
    }
    if (!endpoints_set_enabled(name, enable, scratch)) {
        tui_notice(STR("could not write the config file"));
        return false;
    }
    notice_fmt("%s provider: %.*s", enable ? "enabled" : "disabled",
               (i32)name.n, name.p);
    return true;
}

static void manage_providers(Config *cfg, Arena *persist, Arena *scratch) {
    arena_reset(scratch);
    Endpoints eps;
    size_t n = endpoints_load(&eps, scratch);
    if (!n) {
        add_endpoint(cfg, scratch);
        return;
    }
    TuiCmd *items = arena_new(scratch, TuiCmd, n + 3);
    if (!items) {
        tui_notice(STR("out of memory listing providers"));
        return;
    }
    for (size_t i = 0; i < n; i++) {
        Str desc = eps.base_url[i];

        b8 serving = str_eq(eps.name[i], cfg->provider);
        b8 anth = eps.api[i] == API_ANTHROPIC;
        b8 off = eps.disabled[i];
        if (serving || anth || off) {
            Buf b;
            buf_init(&b, scratch, desc.n + 48);
            if (serving) buf_puts(&b, STR("in use \xc2\xb7 "));
            if (off) buf_puts(&b, STR("disabled \xc2\xb7 "));
            if (anth) buf_puts(&b, STR("anthropic \xc2\xb7 "));
            buf_puts(&b, eps.base_url[i]);
            if (buf_ok(&b)) desc = buf_finish(&b);
        }
        items[i] = (TuiCmd){eps.name[i], desc};
    }
    items[n] = (TuiCmd){STR("+ add a provider"),
                        STR("An OpenAI- or Anthropic-compatible endpoint")};
    items[n + 1] = (TuiCmd){STR("+ delete a provider"),
                            STR("Remove its settings and stored credential")};
    items[n + 2] =
        (TuiCmd){STR("+ enable or disable a provider"),
                 STR("Leave it out of /model but keep its settings")};

    size_t pick = 0;
    if (!tui_pick(STR("providers"), items, n + 3, TUI_PICK_FIRST, TUI_PICK_NONE,
                  &pick))
        return;
    if (pick == n) {
        add_endpoint(cfg, scratch);
        return;
    }
    if (pick == n + 1) {
        size_t del = 0;
        if (tui_pick(STR("delete a provider"), items, n, TUI_PICK_FIRST,
                     TUI_PICK_NONE, &del))
            delete_endpoint(cfg, &eps, del, scratch);
        return;
    }
    if (pick == n + 2) {
        size_t which = 0;
        if (tui_pick(STR("enable or disable a provider"), items, n,
                     TUI_PICK_FIRST, TUI_PICK_NONE, &which))
            toggle_endpoint(cfg, &eps, which, scratch);
        return;
    }
    edit_endpoint(cfg, &eps, pick, persist, scratch);
}

/* ---- /settings -----------------------------------------------------------
 * The screen is its own answer, so nothing here writes a notice: a toggle
 * that refused to change is a box that stayed empty. Every UI-owned choice
 * is remembered in state; telemetry and reasoning keep their own paths.
 * Every row is changed where it is read,
 * which is why the tools are rows of this list rather than a screen behind
 * one, and why nothing here opens a question: a setting a reader has to walk
 * to is a setting they have to find twice. The model and the provider are
 * not settings of a session but the endpoint it talks to, and `/model` and
 * `/provider` are where they are chosen. A row with more than two answers
 * lists them all rather than describing the live one, since the reader is
 * choosing between them, not reading about one.
 */
enum {
    SET_VERBOSE,
    SET_RAW,
    SET_STREAM,
    SET_IGNORED,
    SET_TELEMETRY,
    SET_SHOW_INSTRUCTIONS,
    SET_AUTO_TITLE,
    SET_TOOL,
    SET_WRAP,
    SET_DIFF_LAYOUT,
    SET_MODE,
    SET_MAX_TOKENS,
    SET_EFFORT,
    SET_PERMISSIONS,
    SET_RESUME_LAST,
    SET_ELIDE,
    SET_COMPACT,
    SET_COMPACT_AT,
    SET_COMPACT_MODEL,
    SET_CACHE_GUARD,
    SET_SUBAGENTS,
    SET_ASK_TIMEOUT_NOTE,
    SET_ASK_TIMEOUT,
    SET_SUBAGENT_MODEL,
    SET_SUBAGENT_TASKS,
    SET_SUBAGENT_SLICE,
    SET_HEADING,
    SET_SERVER
};
#define SET_MAX_ROWS (40 + 2 * AGENT_MAX_MCP_SERVERS + AGENT_MAX_TOOLS)

static Str setting_label(Arena *a, Str label, const char *box) {
    Buf b;
    buf_init(&b, a, label.n + 8);
    buf_puts(&b, str_c(box));
    buf_puts(&b, label);
    return buf_ok(&b) ? buf_finish(&b) : label;
}
static Str setting_check(Arena *a, b8 on, Str label) {
    return setting_label(a, label, on ? "[x] " : "[ ] ");
}
static Str setting_value(Arena *a, Str label) {
    return setting_label(a, label, "    ");
}

static Str setting_options(Arena *a, const Str *opts, size_t n, size_t cur,
                           TuiMark *mark) {
    *mark = (TuiMark){0, 0};
    Buf b;
    buf_init(&b, a, 64);
    for (size_t i = 0; i < n; i++) {
        if (i) buf_puts(&b, STR("  "));
        if (i == cur) *mark = (TuiMark){b.n, opts[i].n};
        buf_puts(&b, opts[i]);
    }
    if (!buf_ok(&b)) {
        *mark = (TuiMark){0, 0};
        return (Str){0};
    }
    return buf_finish(&b);
}

static void remember_ui(Arena *scratch, ConfKey key, Str value) {
    if (!conf_remember(key, value, scratch))
        tui_notice(STR(
            "setting changed but was not remembered: could not write state"));
}

static void remember_ui_bool(Arena *scratch, ConfKey key, b8 on) {
    remember_ui(scratch, key, on ? STR("true") : STR("false"));
}

static void remember_tools(const ToolRegistry *reg, Arena *scratch) {
    Buf list;
    buf_init(&list, scratch, 128);
    for (size_t i = 0; i < reg->n; i++) {
        if (!tools_can_disable(reg, i) || !tools_disabled(reg, i)) continue;
        if (list.n) buf_putc(&list, ',');
        buf_puts(&list, reg->name[i]);
    }
    if (!buf_ok(&list)) {
        tui_notice(
            STR("setting changed but was not remembered: out of memory"));
        return;
    }
    Str value = list.n ? buf_finish(&list) : STR("none");
    remember_ui(scratch, CONF_DISABLE_TOOLS, value);
}

typedef struct {
    Arena *scratch;
    Arena rows_arena;
    TuiCmd rows[TUI_STATUS_N];
} StatusView;

static size_t statusline_build(void *ud) {
    const Str labels[TUI_STATUS_N] = {
        STR("State"),
        STR("Model"),
        STR("Reasoning effort"),
        STR("Provider"),
        STR("Working directory"),
        STR("Context tokens"),
        STR("Copy confirmation"),
        STR("Permissions"),
        STR("Step list"),
        STR("Cache window"),
    };
    const Str descriptions[TUI_STATUS_N] = {
        STR("Current ready, thinking, or error state"),
        STR("Model used for the next request"),
        STR("Active reasoning effort when configured"),
        STR("Active provider name or endpoint host"),
        STR("Current project directory"),
        STR("Context the next request carries; ~ marks an estimate"),
        STR("Brief acknowledgement after /copy"),
        STR("Ask or Free approval policy"),
        STR("Progress through the step list while one is active"),
        STR("Time left before the prompt cache expires"),
    };
    StatusView *v = ud;
    arena_reset(&v->rows_arena);
    for (size_t i = 0; i < TUI_STATUS_N; i++) {
        TuiStatusItem item = (TuiStatusItem)i;
        v->rows[i] = (TuiCmd){
            setting_check(&v->rows_arena, tui_status_visible(item), labels[i]),
            descriptions[i],
        };
    }
    return TUI_STATUS_N;
}

static void statusline_act(void *ud, size_t row, i32 delta) {
    StatusView *v = ud;
    (void)delta;
    if (row >= TUI_STATUS_N) return;
    size_t mark = v->scratch->off;
    TuiStatusItem item = (TuiStatusItem)row;
    tui_set_status_visible(item, !tui_status_visible(item));
    char value[32];
    snprintf(value, sizeof value, "%llu",
             (unsigned long long)tui_status_fields());
    remember_ui(v->scratch, CONF_STATUS_FIELDS, str_c(value));
    v->scratch->off = mark;
}

static const TuiSettings *statusline_screen(Arena *scratch) {
    static StatusView view;
    static TuiSettings set;
    view.scratch = scratch;
    arena_init(&view.rows_arena, g_screen, sizeof g_screen);
    set = (TuiSettings){
        .rows = view.rows,
        .marks = NULL,
        .max = TUI_STATUS_N,
        .build = statusline_build,
        .act = statusline_act,
        .ud = &view,
    };
    return &set;
}

static void choose_statusline(Arena *scratch) {
    tui_settings(STR("status line"), statusline_screen(scratch));
}

static void choose_theme(Arena *scratch) {
    size_t mark = scratch->off;
    Str names[AGENT_MAX_THEMES], where[AGENT_MAX_THEMES];
    TuiCmd rows[AGENT_MAX_THEMES];
    size_t n = theme_list(names, where, AGENT_MAX_THEMES, scratch);
    Str current = theme_current();
    size_t start = 0;
    for (size_t i = 0; i < n; i++) {
        rows[i] = (TuiCmd){names[i], where[i].n ? where[i] : STR("built-in")};
        if (str_eq(names[i], current)) start = i;
    }
    size_t pick = 0;
    if (tui_pick(STR("theme"), rows, n, TUI_PICK_FIRST, start, &pick)
        && pick < n) {
        if (theme_load(names[pick], scratch)) {
            remember_ui(scratch, CONF_THEME, names[pick]);
            tui_restyle();
        } else {
            notice_fmt("could not load theme %.*s", (i32)names[pick].n,
                       names[pick].p);
        }
    }
    scratch->off = mark;
}

static const i32 g_token_steps[] = {1024,  2048,  4096,   8192,  16384,
                                    32768, 65536, 131072, 262144};

static i32 max_tokens_step(i32 cur, i32 dir) {
    size_t n = sizeof g_token_steps / sizeof g_token_steps[0];
    if (dir > 0) {
        for (size_t i = 0; i < n; i++)
            if (g_token_steps[i] > cur) return g_token_steps[i];
        return g_token_steps[n - 1];
    }
    for (size_t i = n; i-- > 0;)
        if (g_token_steps[i] < cur) return g_token_steps[i];
    return g_token_steps[0];
}

#define COMPACT_AT_MIN  50u
#define COMPACT_AT_MAX  95u
#define COMPACT_AT_STEP 5u

static u32 compact_at_step(u32 cur, i32 dir) {
    if (dir > 0)
        return cur + COMPACT_AT_STEP > COMPACT_AT_MAX ? COMPACT_AT_MAX
                                                      : cur + COMPACT_AT_STEP;
    return cur < COMPACT_AT_MIN + COMPACT_AT_STEP ? COMPACT_AT_MIN
                                                  : cur - COMPACT_AT_STEP;
}

#define SLICE_STEP_MS 30000
static i32 slice_ms_step(i32 cur, i32 dir) {
    if (dir > 0) {
        i32 next = cur + SLICE_STEP_MS;
        return next > AGENT_JOB_WAIT_MAX_MS ? AGENT_JOB_WAIT_MAX_MS : next;
    }
    return cur < SLICE_STEP_MS ? 0 : cur - SLICE_STEP_MS;
}

static i32 task_limit_step(i32 cur, i32 dir) {
    i32 next = cur + (dir > 0 ? 1 : -1);
    if (next < 1) return 1;
    return next > AGENT_MAX_TASKS ? AGENT_MAX_TASKS : next;
}

static const i32 g_ask_wait_steps[] = {0,      60000,  120000,  180000, 300000,
                                       600000, 900000, 1800000, 3600000};

static i32 ask_wait_step(i32 cur, i32 dir) {
    size_t n = sizeof g_ask_wait_steps / sizeof g_ask_wait_steps[0];
    if (dir > 0) {
        for (size_t i = 0; i < n; i++)
            if (g_ask_wait_steps[i] > cur) return g_ask_wait_steps[i];
        return cur;
    }
    for (size_t i = n; i-- > 0;)
        if (g_ask_wait_steps[i] < cur) return g_ask_wait_steps[i];
    return g_ask_wait_steps[0];
}

static void ask_wait_text(i32 ms, char *out, size_t cap) {
    if (ms <= 0)
        snprintf(out, cap, "off");
    else if (ms % 60000 == 0)
        snprintf(out, cap, "%d min", ms / 60000);
    else
        snprintf(out, cap, "%ds", ms / 1000 > 0 ? ms / 1000 : 1);
}

#define SET_MAX_OPTIONS 64
static size_t list_options(Str list, Str *out, size_t max) {
    size_t n = 0, off = 0;
    out[n++] = STR("Off");
    while (off < list.n && n < max) {
        size_t end = off;
        while (end < list.n && list.p[end] != ',') end++;
        Str item = str_trim((Str){list.p + off, end - off});
        if (item.n) out[n++] = item;
        off = end + 1;
    }
    return n;
}

static size_t list_at(const Str *opts, size_t n, Str current) {
    for (size_t i = 1; i < n; i++)
        if (str_eq(opts[i], current)) return i;
    return 0;
}

static Str list_step(Str list, Str current, i32 dir) {
    Str opt[SET_MAX_OPTIONS];
    size_t n = list_options(list, opt, SET_MAX_OPTIONS);
    i32 pos = (i32)list_at(opt, n, current) + (dir > 0 ? 1 : -1);
    if (pos >= (i32)n) pos = 0;
    if (pos < 0) pos = (i32)n - 1;
    return pos ? opt[(size_t)pos] : (Str){0};
}

static b8 remember_reasoning(Config *cfg, Arena *scratch, Str effort) {
    if (!cfg->provider.n) return false;
    size_t mark = scratch->off;
    ModelProfile p;
    model_profile_load(&p, cfg->provider, cfg->model, scratch, scratch);
    if (!p.configured || !config_set_reasoning(cfg, effort)) {
        scratch->off = mark;
        return false;
    }
    show_reasoning(cfg);
    p.reasoning_effort = effort;
    b8 ok = model_profile_save(cfg->provider, cfg->model, &p, scratch);
    scratch->off = mark;
    return ok;
}

#define ELIDE_AT_STEP 5u
static u32 elide_at_step(u32 cur, i32 dir, u32 compact_at) {
    if (dir > 0 && cur + ELIDE_AT_STEP >= compact_at) return cur;
    if (dir > 0 && cur) return cur + ELIDE_AT_STEP;
    return cur < AGENT_ELIDE_AT_MIN + ELIDE_AT_STEP ? AGENT_ELIDE_AT_MIN
                                                    : cur - ELIDE_AT_STEP;
}

static b8 remember_model_elide(const Config *cfg, Arena *scratch) {
    size_t mark = scratch->off;
    ModelProfile p;
    model_profile_load(&p, cfg->provider, cfg->model, scratch, scratch);
    p.elide_at = cfg->model_elide_at;
    b8 ok = model_profile_save(cfg->provider, cfg->model, &p, scratch);
    scratch->off = mark;
    return ok;
}

static void step_elide(Agent *ag, i32 dir) {
    Config *cfg = ag->cfg;
    u32 next = elide_at_step(config_elide_at(cfg), dir, cfg->compact_at);
    if (cfg->model_elide_at) {
        cfg->model_elide_at = next;
        if (!remember_model_elide(cfg, ag->scratch))
            tui_notice(STR("setting changed but was not remembered: could not "
                           "write provider settings"));
        return;
    }
    cfg->elide_at = next;
    char value[16];
    snprintf(value, sizeof value, "%u", next);
    remember_ui(ag->scratch, CONF_ELIDE_AT, str_c(value));
}

static i32 step_direction(Str arg) {
    arg = str_trim(arg);
    if (str_eq(arg, STR("next"))) return 1;
    if (str_eq(arg, STR("prev"))) return -1;
    return 0;
}

static void step_reasoning(Agent *ag, i32 dir) {
    Config *cfg = ag->cfg;
    if (!cfg->reasoning_efforts.n) {
        tui_notice(STR(
            "this model has no reasoning levels; add them with " TUI_KEY_CONFIGURE
            " in /model"));
        return;
    }
    Str next = list_step(cfg->reasoning_efforts, cfg->reasoning_effort, dir);
    b8 remembered = remember_reasoning(cfg, ag->scratch, next);
    if (!str_eq(cfg->reasoning_effort, next)) {
        tui_notice(STR("could not change the reasoning level"));
        return;
    }
    Str shown = next.n ? next : STR("off");
    notice_fmt("reasoning effort: %.*s%s", (i32)shown.n, shown.p,
               remembered ? ""
                          : "; not remembered: could not write provider "
                            "settings");
}

typedef struct {
    Agent *ag;
    Arena rows_arena;
    TuiCmd rows[SET_MAX_ROWS];
    TuiMark marks[SET_MAX_ROWS];
    u8 kind[SET_MAX_ROWS];
    size_t tool[SET_MAX_ROWS];
    u16 server[SET_MAX_ROWS];
    size_t n;
} SettingsView;

static size_t settings_add(SettingsView *v, u8 kind, TuiCmd row) {
    if (v->n >= SET_MAX_ROWS) return SET_MAX_ROWS;
    v->kind[v->n] = kind;
    v->rows[v->n] = row;
    return v->n++;
}

static void settings_heading(SettingsView *v, Str label) {
    settings_add(v, SET_HEADING, tui_separator(label));
}

static void settings_choice(SettingsView *v, u8 kind, Str label,
                            const Str *opts, size_t n, size_t cur) {
    TuiMark mark;
    Str value = setting_options(&v->rows_arena, opts, n, cur, &mark);
    size_t at = settings_add(
        v, kind, (TuiCmd){setting_value(&v->rows_arena, label), value});
    if (at < SET_MAX_ROWS) v->marks[at] = mark;
}

static void settings_text(SettingsView *v, u8 kind, Str label,
                          const char *value) {
    settings_add(v, kind,
                 (TuiCmd){setting_value(&v->rows_arena, label),
                          str_dup(&v->rows_arena, str_c(value))});
}

static void settings_tool(SettingsView *v, size_t tool, Str name) {
    const ToolRegistry *reg = v->ag->tools;
    size_t at =
        settings_add(v, SET_TOOL,
                     (TuiCmd){setting_check(&v->rows_arena,
                                            !tools_disabled(reg, tool), name),
                              reg->brief[tool]});
    if (at < SET_MAX_ROWS) v->tool[at] = tool;
}

static b8 settings_server_tool(const ToolRegistry *reg, size_t tool,
                               u16 server) {
    return reg->source[tool] == TOOL_SRC_MCP && reg->ext[tool] == server
           && tools_can_disable(reg, tool);
}

static void settings_server(SettingsView *v, u16 server, Str name) {
    const ToolRegistry *reg = v->ag->tools;
    Arena *a = &v->rows_arena;
    size_t total = 0, on = 0;
    for (size_t i = 0; i < reg->n; i++) {
        if (!settings_server_tool(reg, i, server)) continue;
        total++;
        if (!tools_disabled(reg, i)) on++;
    }
    if (!total) return;

    Buf heading, all, count;
    buf_init(&heading, a, name.n + 8);
    buf_putf(&heading, "MCP: %.*s", (i32)name.n, name.p);
    buf_init(&all, a, name.n + 24);
    buf_puts(&all, on == total ? STR("[x] ") : on ? STR("[-] ") : STR("[ ] "));
    buf_putf(&all, "All %.*s tools", (i32)name.n, name.p);
    buf_init(&count, a, 32);
    buf_putf(&count, "%zu of %zu on", on, total);
    b8 labelled = buf_ok(&heading) && buf_ok(&all) && buf_ok(&count);
    if (labelled) {
        settings_heading(v, buf_finish(&heading));
        size_t at = settings_add(
            v, SET_SERVER, (TuiCmd){buf_finish(&all), buf_finish(&count)});
        if (at < SET_MAX_ROWS) v->server[at] = server;
    }
    for (size_t i = 0; i < reg->n; i++)
        if (settings_server_tool(reg, i, server))
            settings_tool(v, i,
                          labelled ? mcp_tool_short_name(reg->name[i], server)
                                   : reg->name[i]);
}

static void settings_tools(SettingsView *v) {
    const ToolRegistry *reg = v->ag->tools;
    settings_heading(v, STR("Built-in tools"));
    for (size_t i = 0; i < reg->n; i++)
        if (reg->source[i] == TOOL_SRC_BUILTIN && tools_can_disable(reg, i))
            settings_tool(v, i, reg->name[i]);

    McpInfo info[AGENT_MAX_MCP_SERVERS];
    size_t servers = mcp_list(info, AGENT_MAX_MCP_SERVERS);
    for (size_t s = 0; s < servers; s++)
        settings_server(v, (u16)s, info[s].name);

    b8 headed = false;
    for (size_t i = 0; i < reg->n; i++) {
        if (reg->source[i] != TOOL_SRC_MCP || reg->ext[i] < servers
            || !tools_can_disable(reg, i))
            continue;
        if (!headed) settings_heading(v, STR("MCP resources"));
        headed = true;
        settings_tool(v, i, reg->name[i]);
    }
}

static size_t settings_build(void *ud) {
    SettingsView *v = ud;
    Agent *ag = v->ag;
    Config *cfg = ag->cfg;
    Arena *a = &v->rows_arena;
    arena_reset(a);
    v->n = 0;
    memset(v->marks, 0, sizeof v->marks);

    settings_heading(v, STR("Display"));
    settings_add(
        v, SET_VERBOSE,
        (TuiCmd){setting_check(a, render_verbose(), STR("Verbose tool output")),
                 STR("Every line a tool printed, untruncated")});
    settings_add(v, SET_RAW,
                 (TuiCmd){setting_check(a, md_raw(), STR("Display raw")),
                          md_raw() ? STR("No Markdown or syntax highlighting")
                                   : STR("Markdown and syntax highlighting")});
    settings_add(
        v, SET_IGNORED,
        (TuiCmd){setting_check(a, tui_show_ignored(), STR("Ignored files")),
                 STR("Offer what .gitignore and .ignore exclude")});
    settings_add(
        v, SET_SHOW_INSTRUCTIONS,
        (TuiCmd){
            setting_check(a, ag->show_instructions, STR("Show instructions")),
            STR("Reveal the active system and project instructions in the transcript")});
    const Str wrap_opts[2] = {STR("Word"), STR("Justified")};
    settings_choice(v, SET_WRAP, STR("Text wrap"), wrap_opts, 2,
                    tui_justify() ? 1 : 0);
    const Str diff_opts[2] = {STR("Unified"), STR("Side by side")};
    settings_choice(v, SET_DIFF_LAYOUT, STR("Diff layout"), diff_opts, 2,
                    render_side_by_side() ? 1 : 0);

    settings_heading(v, STR("Conversation"));
    settings_add(
        v, SET_STREAM,
        (TuiCmd){setting_check(a, cfg->stream, STR("Stream replies")),
                 STR("Paint a reply as it arrives, not once it is whole")});
    settings_add(
        v, SET_AUTO_TITLE,
        (TuiCmd){
            setting_check(a, cfg->auto_title, STR("Name sessions")),
            STR("Name a session after its first turn, with a small model configured")});
    settings_add(
        v, SET_RESUME_LAST,
        (TuiCmd){
            setting_check(a, cfg->resume_last, STR("Resume last session")),
            STR("Start in this directory's newest session instead of the welcome screen")});
    const Str mode_opts[3] = {STR("Build"), STR("Plan"), STR("Chat")};
    settings_choice(v, SET_MODE, STR("Mode"), mode_opts, 3, (size_t)cfg->mode);
    const Str permission_opts[2] = {STR("Ask"), STR("Free")};
    settings_choice(v, SET_PERMISSIONS, STR("Permissions"), permission_opts, 2,
                    cfg->permissions == PERMISSION_FREE ? 1 : 0);
    char tokens[16];
    snprintf(tokens, sizeof tokens, "%d", cfg->max_tokens);
    settings_text(v, SET_MAX_TOKENS, STR("Max tokens"), tokens);
    if (cfg->reasoning_efforts.n) {
        Str opt[SET_MAX_OPTIONS];
        size_t opts =
            list_options(cfg->reasoning_efforts, opt, SET_MAX_OPTIONS);
        settings_choice(v, SET_EFFORT, STR("Reasoning effort"), opt, opts,
                        list_at(opt, opts, cfg->reasoning_effort));
    }

    settings_heading(v, STR("Context"));
    char elide[64];
    elide_text(cfg, elide, sizeof elide);
    settings_text(v, SET_ELIDE, STR("Elide at"), elide);
    const Str compact_opts[3] = {STR("Off"), STR("Manual"), STR("Auto")};
    settings_choice(v, SET_COMPACT, STR("Compact context"), compact_opts, 3,
                    (size_t)cfg->compact);
    char at[32];
    if (cfg->context_window)
        snprintf(at, sizeof at, "%u%%", cfg->compact_at);
    else
        snprintf(at, sizeof at, "%u%% (no window set)", cfg->compact_at);
    settings_text(v, SET_COMPACT_AT, STR("Compact at"), at);
    const Str compact_model_opts[2] = {STR("Main"), STR("Small")};
    settings_choice(v, SET_COMPACT_MODEL, STR("Compact with"),
                    compact_model_opts, 2, cfg->compact_small ? 1 : 0);
    const Str guard_opts[3] = {STR("Stop"), STR("Warn"), STR("Off")};
    settings_choice(v, SET_CACHE_GUARD, STR("Cache guard"), guard_opts, 3,
                    (size_t)cfg->cache_guard);

    settings_heading(v, STR("Questions"));
    settings_add(
        v, SET_ASK_TIMEOUT_NOTE,
        (TuiCmd){
            setting_check(a, cfg->ask_timeout_note, STR("Flag auto-answers")),
            STR("Tell the model when a timeout picked the answer")});
    char ask_wait[32];
    ask_wait_text(cfg->ask_timeout_ms, ask_wait, sizeof ask_wait);
    settings_text(v, SET_ASK_TIMEOUT, STR("Auto-answer after"), ask_wait);

    settings_heading(v, STR("Delegation"));
    settings_add(
        v, SET_SUBAGENTS,
        (TuiCmd){
            setting_check(a, cfg->subagents, STR("Subagents")),
            STR("Offer the task tool, which delegates a read-only investigation")});
    const Str subagent_model_opts[2] = {STR("Main"), STR("Small")};
    settings_choice(v, SET_SUBAGENT_MODEL, STR("Delegate with"),
                    subagent_model_opts, 2, cfg->subagent_small ? 1 : 0);
    char tasks[16];
    snprintf(tasks, sizeof tasks, "%d task%s", cfg->subagent_tasks,
             cfg->subagent_tasks == 1 ? "" : "s");
    settings_text(v, SET_SUBAGENT_TASKS, STR("Delegate limit"), tasks);
    char slice[32];
    if (cfg->subagent_slice_ms > 0)
        snprintf(slice, sizeof slice, "%ds", cfg->subagent_slice_ms / 1000);
    else
        snprintf(slice, sizeof slice, "no limit");
    settings_text(v, SET_SUBAGENT_SLICE, STR("Delegate slice"), slice);

    settings_heading(v, STR("Privacy"));
    settings_add(v, SET_TELEMETRY,
                 (TuiCmd){setting_check(a, telemetry_on(), STR("Telemetry")),
                          STR("An anonymized debug log, for a bug report")});

    settings_tools(v);
    return v->n;
}

static void rerender_or_defer(Agent *ag) {
    if (tui_busy()) {
        g_turn.rerender_pending = true;
        return;
    }
    tview_paint(ag, 0, true);
}


static void find_expand(void *ud) {
    Agent *ag = ud;
    tui_set_find_expand(NULL, NULL);
    if (render_verbose()) return;
    render_set_verbose(true);
    rerender_or_defer(ag);
}


static void reflow_transcript(void *ud) {
    rerender_or_defer(ud);
}


static b8 setting_shapes_request(u8 kind) {
    switch (kind) {
        case SET_TOOL:
        case SET_SERVER:
        case SET_MODE:
        case SET_STREAM:
        case SET_MAX_TOKENS:
        case SET_SUBAGENTS:
        case SET_SUBAGENT_TASKS:
        case SET_EFFORT: return true;
        default: return false;
    }
}

static void settings_apply(SettingsView *v, size_t row, i32 delta) {
    Agent *ag = v->ag;
    Config *cfg = ag->cfg;
    Arena *scratch = ag->scratch;
    switch (v->kind[row]) {
        case SET_TOOL: {
            size_t t = v->tool[row];
            tools_set_disabled(ag->tools, t, !tools_disabled(ag->tools, t));
            remember_tools(ag->tools, scratch);
            cache_guard_cause(&g_cache, CACHE_CAUSE_TOOLS, 0);
            break;
        }
        case SET_SERVER: {
            u16 server = v->server[row];
            b8 all_on = true;
            for (size_t i = 0; i < ag->tools->n; i++)
                if (settings_server_tool(ag->tools, i, server)
                    && tools_disabled(ag->tools, i))
                    all_on = false;
            for (size_t i = 0; i < ag->tools->n; i++)
                if (settings_server_tool(ag->tools, i, server))
                    tools_set_disabled(ag->tools, i, all_on);
            remember_tools(ag->tools, scratch);
            cache_guard_cause(&g_cache, CACHE_CAUSE_TOOLS, 0);
            break;
        }
        case SET_EFFORT: {
            Str next =
                list_step(cfg->reasoning_efforts, cfg->reasoning_effort, delta);
            if (!remember_reasoning(cfg, scratch, next))
                tui_notice(STR(
                    "setting changed but was not remembered: could not write provider settings"));
            break;
        }
        case SET_VERBOSE:
            render_set_verbose(!render_verbose());
            remember_ui_bool(scratch, CONF_VERBOSE_TOOLS, render_verbose());
            rerender_or_defer(ag);
            break;
        case SET_RAW:
            md_set_raw(!md_raw());
            remember_ui_bool(scratch, CONF_RAW_MARKDOWN, md_raw());
            rerender_or_defer(ag);
            break;
        case SET_STREAM:
            cfg->stream = !cfg->stream;
            remember_ui_bool(scratch, CONF_STREAM, cfg->stream);
            break;
        case SET_IGNORED:
            tui_set_show_ignored(!tui_show_ignored());
            remember_ui_bool(scratch, CONF_SHOW_IGNORED, tui_show_ignored());
            break;
        case SET_TELEMETRY:
            if (!telemetry_set(!telemetry_on(), scratch))
                tui_notice(STR(
                    "setting changed but was not remembered: could not write state"));
            break;
        case SET_WRAP:
            tui_set_justify(!tui_justify());
            remember_ui(scratch, CONF_WRAP,
                        tui_justify() ? STR("justified") : STR("word"));
            break;
        case SET_DIFF_LAYOUT:
            render_set_side_by_side(!render_side_by_side());
            remember_ui(scratch, CONF_DIFF_LAYOUT,
                        render_side_by_side() ? STR("side-by-side")
                                              : STR("unified"));
            rerender_or_defer(ag);
            break;
        case SET_MODE:
            agent_set_mode(ag, delta < 0 ? mode_after(mode_after(cfg->mode))
                                         : mode_after(cfg->mode));
            break;
        case SET_PERMISSIONS:
            agent_set_permissions(ag, cfg->permissions == PERMISSION_ASK
                                          ? PERMISSION_FREE
                                          : PERMISSION_ASK);
            break;
        case SET_SHOW_INSTRUCTIONS:
            ag->show_instructions = !ag->show_instructions;
            remember_ui_bool(scratch, CONF_SHOW_INSTRUCTIONS,
                             ag->show_instructions);
            rerender_or_defer(ag);
            break;
        case SET_AUTO_TITLE:
            cfg->auto_title = !cfg->auto_title;
            remember_ui_bool(scratch, CONF_AUTO_TITLE, cfg->auto_title);
            break;
        case SET_ASK_TIMEOUT_NOTE:
            cfg->ask_timeout_note = !cfg->ask_timeout_note;
            remember_ui_bool(scratch, CONF_ASK_TIMEOUT_NOTE,
                             cfg->ask_timeout_note);
            break;
        case SET_ASK_TIMEOUT: {
            cfg->ask_timeout_ms = ask_wait_step(cfg->ask_timeout_ms, delta);
            char value[16];
            snprintf(value, sizeof value, "%d", cfg->ask_timeout_ms);
            remember_ui(scratch, CONF_ASK_TIMEOUT_MS, str_c(value));
            break;
        }
        case SET_RESUME_LAST:
            cfg->resume_last = !cfg->resume_last;
            remember_ui_bool(scratch, CONF_RESUME_LAST, cfg->resume_last);
            break;
        case SET_MAX_TOKENS:
            cfg->max_tokens = max_tokens_step(cfg->max_tokens, delta);
            {
                char value[16];
                snprintf(value, sizeof value, "%d", cfg->max_tokens);
                remember_ui(scratch, CONF_MAX_TOKENS, str_c(value));
            }
            break;
        case SET_ELIDE: step_elide(ag, delta); break;
        case SET_COMPACT: {
            const Str names[3] = {STR("off"), STR("manual"), STR("auto")};
            i32 next = (i32)cfg->compact + (delta > 0 ? 1 : -1);
            if (next > 2) next = 0;
            if (next < 0) next = 2;
            cfg->compact = (CompactMode)next;
            ag->compact_seen = false;
            ag->compact_short = false;
            remember_ui(scratch, CONF_COMPACT, names[next]);
            break;
        }
        case SET_COMPACT_AT: {
            cfg->compact_at = compact_at_step(cfg->compact_at, delta);
            ag->compact_seen = false;
            ag->compact_short = false;
            char value[16];
            snprintf(value, sizeof value, "%u", cfg->compact_at);
            remember_ui(scratch, CONF_COMPACT_AT, str_c(value));
            break;
        }
        case SET_COMPACT_MODEL:
            cfg->compact_small = !cfg->compact_small;
            remember_ui(scratch, CONF_COMPACT_MODEL,
                        cfg->compact_small ? STR("small") : STR("main"));
            break;
        case SET_CACHE_GUARD: {
            const Str names[3] = {STR("stop"), STR("warn"), STR("off")};
            i32 next = (i32)cfg->cache_guard + (delta > 0 ? 1 : -1);
            if (next > 2) next = 0;
            if (next < 0) next = 2;
            cfg->cache_guard = (CacheGuardMode)next;
            remember_ui(scratch, CONF_CACHE_GUARD, names[next]);
            break;
        }
        case SET_SUBAGENTS:
            cfg->subagents = !cfg->subagents;
            tools_set_subagents(ag->tools, cfg->subagents);
            if (!cfg->subagents) task_release(ag);
            remember_ui_bool(scratch, CONF_SUBAGENTS, cfg->subagents);
            cache_guard_cause(&g_cache, CACHE_CAUSE_TOOLS, 0);
            break;
        case SET_SUBAGENT_MODEL:
            cfg->subagent_small = !cfg->subagent_small;
            remember_ui(scratch, CONF_SUBAGENT_MODEL,
                        cfg->subagent_small ? STR("small") : STR("main"));
            break;
        case SET_SUBAGENT_TASKS: {
            cfg->subagent_tasks = task_limit_step(cfg->subagent_tasks, delta);
            tools_set_task_limit(ag->tools, cfg->subagent_tasks);
            cache_guard_cause(&g_cache, CACHE_CAUSE_TOOLS, 0);
            char value[16];
            snprintf(value, sizeof value, "%d", cfg->subagent_tasks);
            remember_ui(scratch, CONF_SUBAGENT_TASKS, str_c(value));
            break;
        }
        case SET_SUBAGENT_SLICE: {
            cfg->subagent_slice_ms =
                slice_ms_step(cfg->subagent_slice_ms, delta);
            char value[16];
            snprintf(value, sizeof value, "%d", cfg->subagent_slice_ms);
            remember_ui(scratch, CONF_SUBAGENT_SLICE_MS, str_c(value));
            break;
        }
        default: break;
    }
}

static void settings_act(void *ud, size_t row, i32 delta) {
    SettingsView *v = ud;
    if (row >= v->n) return;
    if (!tui_busy()) {
        settings_apply(v, row, delta);
        return;
    }
    if (setting_shapes_request(v->kind[row])) {
        tui_notice(STR("that one shapes the request; it changes once the "
                       "turn ends"));
        return;
    }
    Arena *scratch = v->ag->scratch;
    size_t mark = scratch->off;
    settings_apply(v, row, delta);
    scratch->off = mark;
}

static const TuiSettings *settings_screen(Agent *ag) {
    static SettingsView view;
    static TuiSettings set;
    view.ag = ag;
    arena_init(&view.rows_arena, g_screen, sizeof g_screen);
    set = (TuiSettings){
        .rows = view.rows,
        .marks = view.marks,
        .max = SET_MAX_ROWS,
        .build = settings_build,
        .act = settings_act,
        .ud = &view,
    };
    return &set;
}

static void choose_settings(Agent *ag) {
    tui_settings(STR("settings"), settings_screen(ag));
}

static b8 open_block_view(Agent *ag, size_t i) {
    const Conv *c = shown_conv(ag);
    TuiViewPart parts[2] = {0};
    size_t shown[2] = {0};
    size_t part_n = 0;
    char name_buf[64];
    i32 len = 0;
    size_t scratch_mark = ag->scratch->off;
    YhlResult *syntax =
        arena_alloc(ag->scratch, sizeof *syntax, alignof(YhlResult));
    if (c->role[i] == M_USER && conv_is_shell(c, i)) {
        parts[part_n].text =
            render_shell_text(c->text[i], &shown[part_n], syntax);
        parts[part_n].syntax = syntax;
        part_n++;
        parts[part_n].text =
            render_result_text(STR("shell"), (Str){0}, c->shell_out[i], NULL,
                               &shown[part_n], NULL);
        parts[part_n].muted = true;
        part_n++;
        len = snprintf(name_buf, 32, "shell run");
    } else if (c->role[i] == M_ASSISTANT && conv_is_call(c, i)) {
        Str name = c->tool_name[i];
        size_t result = conv_result_slot(c, i);
        b8 unapplied =
            result != CONV_NONE && render_unapplied(name, c->text[result]);
        parts[part_n].text = render_call_text(
            name, c->text[i], ag->scratch, &shown[part_n], syntax, unapplied);
        parts[part_n].syntax = syntax;
        part_n++;
        len = snprintf(name_buf, sizeof name_buf, "%.*s input", (i32)name.n,
                       name.p);
    } else if (c->role[i] == M_TOOL) {
        size_t call = call_slot(c, i);
        Str name = call == CONV_NONE ? (Str){0} : c->tool_name[call];
        Str args = call == CONV_NONE ? (Str){0} : c->text[call];
        parts[part_n].text = render_result_text(
            name, args, c->text[i], ag->scratch, &shown[part_n], syntax);
        parts[part_n].syntax = syntax;
        parts[part_n].muted = !str_eq(name, STR("read"))
                              && !str_eq(name, STR("grep"))
                              && !str_eq(name, STR("batch"));
        part_n++;
        len = snprintf(name_buf, sizeof name_buf, "%.*s output", (i32)name.n,
                       name.p);
    } else {
        ag->scratch->off = scratch_mark;
        return false;
    }
    Str title = {name_buf,
                 len > 0 && (size_t)len < sizeof name_buf ? (size_t)len : 0};
    parts[0].diff = c->role[i] == M_ASSISTANT && conv_is_call(c, i)
                    && str_eq(c->tool_name[i], STR("patch"));
    size_t start = 0, lines = 0;
    for (size_t p = 0; p < part_n; p++) {
        if (!parts[p].text.n) continue;
        if (lines) lines++;
        size_t part_top = lines;
        size_t part_lines = str_lines(parts[p].text);
        lines += part_lines;
        if (part_lines > shown[p]) start = part_top + shown[p];
    }
    b8 opened = lines && tui_view_open(title, parts, part_n, start);
    ag->scratch->off = scratch_mark;
    return opened;
}

static void diff_command(Agent *ag) {
    const Conv *conv = ag->conv;
    if (!conv->touched_n) {
        tui_notice(STR("no files were written in this session"));
        return;
    }
    size_t mark = ag->scratch->off;
    Str diff;
    char err[256] = {0};
    b8 was_busy = tui_busy();
    tui_set_busy(true);
    b8 captured = diff_capture(conv, ag->scratch, &diff, err, sizeof err);
    tui_set_busy(was_busy);
    if (!captured) {
        tui_notice(str_c(err));
    } else if (!str_trim(diff).n) {
        notice_fmt("no uncommitted changes in the %zu file%s written this "
                   "session",
                   conv->touched_n, conv->touched_n == 1 ? "" : "s");
    } else {
        Buf shown;
        buf_init(&shown, ag->scratch, diff.n + 128);
        if (conv->touched_overflow)
            buf_putf(&shown,
                     "more than %u files were written; only the first %u are "
                     "shown\n\n",
                     AGENT_MAX_TOUCHED, AGENT_MAX_TOUCHED);
        buf_puts(&shown, diff);
        YhlResult *syntax =
            arena_alloc(ag->scratch, sizeof *syntax, alignof(YhlResult));
        if (buf_ok(&shown) && syntax) {
            Str text = buf_finish(&shown);
            render_diff_syntax(text, ag->scratch, syntax);
            TuiViewPart part = {text, syntax, true, false};
            if (!tui_view_open(STR("diff"), &part, 1, 0))
                tui_notice(
                    STR("the terminal is too small for the diff window"));
        } else {
            tui_notice(STR("out of memory showing the diff"));
        }
    }
    ag->scratch->off = mark;
}

static b8 on_busy_command(Str line, void *ud) {
    Agent *ag = ud;
    if (str_eq(line, STR("/attach")) || str_starts(line, STR("/attach "))) {
        attach_image(ag, str_drop(line, 7), line);
        telemetry_command(STR("/attach"));
        return true;
    }
    char cmd[64];
    if (!line.n || line.n >= sizeof cmd) return false;
    memcpy(cmd, line.p, line.n);
    cmd[line.n] = '\0';
    if (!strncmp(cmd, "/expand ", 8)) {
        unsigned long id = strtoul(cmd + 8, NULL, 10);
        if (!id || id > shown_conv(ag)->n) return false;
        if (tui_busy()) {
            if (!open_block_view(ag, id - 1))
                tui_notice(STR("could not open that block in a window"));
            return true;
        }
        expand_block(ag, id);
        return true;
    }
    Str name = {cmd, resolve_alias(cmd, line.n, sizeof cmd)};
    Str word = command_word(name);

    b8 ran;
    if (str_eq(name, STR("/settings")))
        ran = tui_settings_open(STR("settings"), settings_screen(ag));
    else if (str_eq(name, STR("/statusline")))
        ran = tui_settings_open(STR("status line"),
                                statusline_screen(ag->scratch));
    else if (str_eq(name, STR("/about")))
        ran = tui_info_open(STR("about " AGENT_NAME), k_about, ABOUT_N);
    else if (str_eq(name, STR("/keys")))
        ran = tui_info_open(STR("keyboard shortcuts"), g_keys, keys_rows());
    else if (str_eq(name, STR("/task"))) {
        task_view_toggle(ag);
        ran = true;
    } else if (str_eq(name, STR("/diff"))) {
        diff_command(ag);
        ran = true;
    } else if (str_eq(name, STR("/copy"))) {
        copy_last_reply(ag->conv);
        ran = true;
    } else if (command_offered(word)) {
        notice_fmt("%.*s waits until the turn ends; " TUI_KEY_ESC
                   " stops the turn",
                   (i32)word.n, word.p);
        return false;
    } else {
        notice_fmt("unknown command: %.*s", (i32)name.n, name.p);
        return false;
    }
    if (ran) telemetry_command(name);
    return ran;
}

static void run_shell(Agent *ag, Str cmd) {
    Conv *conv = ag->conv;
    arena_reset(ag->scratch);
    cmd = str_trim(cmd);
    if (!cmd.n) {
        tui_notice(STR("no command to run"));
        return;
    }
    if (read_only_blocked(ag)) return;
    Str stored = str_dup(ag->persist, cmd);
    versions_settle(ag);
    size_t slot = stored.p ? conv_add_shell(conv, stored, (Str){0}) : CONV_NONE;
    if (slot == CONV_NONE) {
        say_conv_full();
        return;
    }

    g_got_sigint = 0;
    say_busy("running shell");
    render_shell_call(stored, (u32)(slot + 1), false);
    f64 started = agent_now_seconds();
    Buf out;
    buf_init(&out, ag->scratch, 4096);
    char err[256] = {0};
    if (!shell_capture(cmd, &out, err, sizeof err))
        buf_error(&out, err, "shell failed");
    u32 ms = elapsed_ms(started);
    Str result = keep_result(ag->persist, buf_finish(&out));
    TelEvent e;
    tel_open(&e, "shell");
    tel_shape(&e, "command", cmd);
    tel_int(&e, "ms", (i64)ms);
    tel_shape(&e, "output", result);
    tel_send(&e);
    conv->shell_out[slot] = result;
    conv->ms[slot] = ms;
    render_tool_result(STR("shell"), (Str){0}, result, ag->scratch,
                       (u32)(slot + 1), false, ms);
    save_session(ag);

    tui_set_status("ready");
    tui_activity_end();
}


static b8 agent_turn(Agent *ag, Str text);

#define TITLE_EXCERPT_BYTES 1024


#define TITLE_MAX_TOKENS 1024

static b8 small_model_endpoint(Config *small, Str name, Str model, b8 manual,
                               Arena *scratch) {
    size_t mark = scratch->off;
    Endpoints eps;
    endpoints_load(&eps, scratch);
    size_t i = endpoints_find(&eps, name);
    char err[AGENT_MAX_PATH + 96] = {0};
    Str key = i == ENDPOINT_NONE
                  ? (Str){0}
                  : endpoints_key(&eps, i, scratch, scratch, err, sizeof err);
    b8 ok = i != ENDPOINT_NONE && !err[0]
            && config_set_endpoint(small, name, eps.base_url[i], model,
                                   eps.api[i], key);
    scratch->off = mark;
    if (!ok && manual)
        notice_fmt("the small model's provider %.*s is not usable", (i32)name.n,
                   name.p);
    return ok;
}

static b8 small_config(Config *small, const Config *cfg, Arena *scratch,
                       b8 manual) {
    if (!cfg->small_model.n) return false;
    *small = *cfg;
    if (!config_set_model(small, cfg->small_model)) {
        if (manual) tui_notice(STR("could not use the small model"));
        return false;
    }
    if (cfg->small_provider.n && !str_eq(cfg->small_provider, cfg->provider)
        && !small_model_endpoint(small, cfg->small_provider, cfg->small_model,
                                 manual, scratch))
        return false;
    small->reasoning_effort = (Str){0};
    small->reasoning_template = (Str){0};
    return true;
}

typedef enum {
    COMPACT_SUM_OK,
    COMPACT_SUM_NOMEM,
    COMPACT_SUM_INTERRUPTED,
    COMPACT_SUM_EMPTY,
    COMPACT_SUM_ERROR
} CompactOutcome;

static CompactOutcome compact_summarize(Agent *ag, size_t upto, Str *out,
                                        char *err, size_t err_cap) {
    Arena *persist = ag->persist;
    Config *cfg = ag->cfg;
    *out = (Str){0};

    size_t mark = persist->off;
    Conv tmp;
    if (!conv_clone_head(&tmp, ag->conv, upto, persist,
                         AGENT_MAX_TOOL_CALLS + 2)) {
        persist->off = mark;
        return COMPACT_SUM_NOMEM;
    }
    tmp.role[0] = M_SYSTEM;
    b8 chat = cfg->mode == MODE_CHAT;
    tmp.text[0] = chat ? prompt_compact_chat() : prompt_compact();
    tmp.anthropic_thinking[0] = (Str){0};
    if (conv_add(&tmp, M_USER,
                 chat ? prompt_compact_ask_chat() : prompt_compact_ask())
        == CONV_NONE) {
        persist->off = mark;
        return COMPACT_SUM_NOMEM;
    }

    static Config small;
    b8 use_small =
        cfg->compact_small && small_config(&small, cfg, ag->scratch, false);

    b8 was_busy = tui_busy();
    g_got_sigint = 0;
    tui_set_busy(true);
    say_busy("compacting");

    Provider p = {
        .cfg = use_small ? &small : cfg,
        .tools = use_small ? NULL : ag->tools,
        .conv = &tmp,
        .persist = persist,
        .scratch = ag->scratch,
        .on_retry = on_retry,
        .on_idle = on_idle,
        .idle_fd = tui_input_fd(),
        .interrupt_flag = &g_got_sigint,
    };
    f64 started = agent_now_seconds();
    arena_reset(ag->scratch);
    i32 rc = provider_run(&p, err, err_cap);
    tui_set_busy(was_busy);
    tui_activity_end();
    tui_set_status("ready");

    Str summary = {0};
    if (rc >= 0) {
        for (size_t i = tmp.n; i-- > upto;) {
            if (tmp.role[i] != M_ASSISTANT || conv_is_call(&tmp, i)) continue;
            if (tmp.text[i].n) {
                summary = str_trim(tmp.text[i]);
                break;
            }
        }
    }

    TelEvent ce;
    tel_open(&ce, "compact");
    tel_int(&ce, "messages", (i64)upto);
    tel_int(&ce, "kept", (i64)(ag->conv->n - upto));
    tel_bool(&ce, "small", use_small);
    tel_int(&ce, "rc", rc);
    tel_int(&ce, "ms", (i64)((agent_now_seconds() - started) * 1000.0));
    tel_shape(&ce, "summary", summary);
    tel_send(&ce);

    b8 interrupted = g_got_sigint != 0;
    if (interrupted) g_got_sigint = 0;
    CompactOutcome outcome = interrupted            ? COMPACT_SUM_INTERRUPTED
                             : rc == PROVIDER_EMPTY ? COMPACT_SUM_EMPTY
                             : rc < 0               ? COMPACT_SUM_ERROR
                             : !summary.n           ? COMPACT_SUM_EMPTY
                                                    : COMPACT_SUM_OK;

    if (outcome == COMPACT_SUM_OK) {
        const Conv *conv = ag->conv;
        Str prior = {0};
        size_t n_fresh = 0;
        Str *fresh = arena_new(ag->scratch, Str, upto);
        for (size_t i = 1; fresh && i < upto && i < conv->n; i++) {
            if (conv->role[i] != M_USER || conv_is_shell(conv, i)
                || conv_is_note(conv, i))
                continue;
            if (str_starts(conv->text[i], STR("# Context checkpoint")))
                prior = conv->text[i];
            else
                fresh[n_fresh++] = conv->text[i];
        }
        Buf b;
        const TodoList *todos = todo_current();
        buf_init(&b, ag->scratch,
                 summary.n + 1024 + AGENT_CHECKPOINT_REQUESTS_BYTES
                     + todos->n * (AGENT_MAX_TODO_TEXT + 24));
        buf_puts(&b,
                 chat ? STR("# Context checkpoint\n\nThe chat before this "
                            "point was summarized below. Continue the "
                            "chat from it.\n\n")
                      : STR("# Context checkpoint\n\nThe conversation "
                            "before this point was compacted into the "
                            "summary below. Continue the work from it.\n\n"));
        buf_puts(&b, summary);
        b8 sections =
            chat
            || (fresh
                && progress_checkpoint(&b, prior, fresh, n_fresh, ag->scratch));
        if (todos->n && !chat) {
            buf_puts(&b, STR("\n\n## Step list\n\nThe todo call that carried "
                             "this list was compacted away. Send the whole "
                             "list again with the next update.\n\n"));
            todo_write_md(&b, todos);
        }
        *out = sections && buf_ok(&b) ? buf_finish(&b) : (Str){0};
        if (!out->n) outcome = COMPACT_SUM_NOMEM;
    }
    persist->off = mark;
    return outcome;
}

static void compact_session(Agent *ag) {
    Conv *conv = ag->conv;
    Arena *persist = ag->persist;
    if (conv->n <= 1) {
        tui_notice(STR("nothing to compact yet"));
        return;
    }
    if (read_only_blocked(ag)) return;
    if (no_provider(ag->cfg)) {
        tui_notice(setup_hint(ag->cfg, ag->scratch));
        return;
    }

    size_t keep = ctx_compact_split(&g_ctx, conv);
    if (!keep) keep = conv->n;
    Str built = {0};
    char err[256] = {0};
    switch (compact_summarize(ag, keep, &built, err, sizeof err)) {
        case COMPACT_SUM_OK: break;
        case COMPACT_SUM_NOMEM:
            tui_notice(STR("out of memory compacting"));
            return;
        case COMPACT_SUM_INTERRUPTED:
            tui_notice(
                STR("compaction interrupted: this session is unchanged"));
            return;
        case COMPACT_SUM_EMPTY:
            tui_notice(
                STR("the model sent no summary: this session is unchanged"));
            return;
        case COMPACT_SUM_ERROR:
            notice_fmt("could not compact: %s; this session is unchanged", err);
            return;
    }

    char title[AGENT_MAX_TITLE + 1];
    size_t title_n = ag->sess->title.n < sizeof title ? ag->sess->title.n : 0;
    if (title_n) memcpy(title, ag->sess->title.p, title_n);

    if (keep < conv->n) {
        Str stored = str_dup(persist, built);
        if (!stored.p || !conv_compact_head(conv, keep, stored)) {
            tui_notice(STR("out of memory keeping the summary"));
            return;
        }
        progress_compacted();
        session_begin(ag->sess);
        tui_clear();
        tview_paint(ag, 0, true);
        if (!save_session(ag)) {
            ctx_sync(&g_ctx, conv);
            return;
        }
        if (title_n) session_set_title(ag->sess, (Str){title, title_n});
        ctx_sync(&g_ctx, conv);
        tui_notice(STR("compacted: a new session continues from the summary "
                       "and the newest work"));
        return;
    }

    conv_truncate(conv, 1);
    task_release(ag);
    cache_guard_cause(&g_cache, CACHE_CAUSE_COMPACT, 0);
    ag->pending_n = 0;
    persist->off = ag->mark;
    Str stored = str_dup(persist, built);
    if (!stored.p) {
        tui_notice(STR("out of memory keeping the summary"));
        return;
    }

    session_begin(ag->sess);
    tui_clear();
    if (conv_add(conv, M_USER, stored) == CONV_NONE) {
        say_conv_full();
        return;
    }
    progress_compacted();
    conv_set_checkpoint(conv, conv->n - 1);
    render_user_message(conv, conv->n - 1);
    if (!save_session(ag)) {
        ctx_sync(&g_ctx, conv);
        return;
    }
    if (title_n) session_set_title(ag->sess, (Str){title, title_n});
    ctx_sync(&g_ctx, conv);
    tui_notice(STR("compacted: a new session continues from the summary"));
}

static void say_compaction(Str text) {
    if (g_turn.one_shot)
        one_shot_diag("context", (Str){0}, text);
    else
        tui_notice(text);
}

static b8 compact_auto(Agent *ag, size_t keep, b8 *interrupted) {
    Conv *conv = ag->conv;
    *interrupted = false;
    if (no_provider(ag->cfg)) return false;
    if (keep < 2 || keep > conv->n) return false;

    Str built = {0};
    char err[256] = {0};
    CompactOutcome rc = compact_summarize(ag, keep, &built, err, sizeof err);
    if (rc == COMPACT_SUM_INTERRUPTED) {
        *interrupted = true;
        return false;
    }
    if (rc == COMPACT_SUM_ERROR) {
        notice_fmt("could not compact the context: %s", err);
        return false;
    }
    if (rc != COMPACT_SUM_OK) {
        say_compaction(STR("could not compact the context: this session "
                           "continues whole"));
        return false;
    }

    Str stored = str_dup(ag->persist, built);
    if (!stored.p || !conv_compact_head(conv, keep, stored)) {
        say_compaction(STR("could not compact the context: this session "
                           "continues whole"));
        return false;
    }
    progress_compacted();
    cache_guard_cause(&g_cache, CACHE_CAUSE_COMPACT, 0);

    char title[AGENT_MAX_TITLE + 1];
    size_t title_n = ag->sess->title.n < sizeof title ? ag->sess->title.n : 0;
    if (title_n) memcpy(title, ag->sess->title.p, title_n);
    session_begin(ag->sess);
    b8 saved = save_session(ag);
    if (saved && title_n) session_set_title(ag->sess, (Str){title, title_n});

    if (!g_turn.one_shot) tview_paint(ag, 0, true);
    say_compaction(
        saved
            ? STR("context compacted: the older work is now a summary")
            : STR("context compacted in memory but the new session was not saved"));
    ctx_sync(&g_ctx, conv);
    return true;
}

static void elide_if_needed(Agent *ag) {
    size_t gain = 0;
    if (!ctx_elide_due(&g_ctx, ag->conv, config_elide_at(ag->cfg), &gain))
        return;
    if (!conv_elide_advance(ag->conv)) return;
    cache_guard_cause(&g_cache, CACHE_CAUSE_ELIDE, gain);
    ctx_sync(&g_ctx, ag->conv);
}

static b8 compact_if_needed(Agent *ag) {
    const Config *cfg = ag->cfg;
    if (cfg->compact == COMPACT_OFF
        || !ctx_over(&g_ctx, ag->conv, cfg->compact_at)) {
        ag->compact_seen = false;
        ag->compact_short = false;
        return false;
    }
    if (ag->compact_seen) return false;
    if (cfg->compact == COMPACT_MANUAL) {
        ag->compact_seen = true;
        say_compaction(STR("the context window is nearly full: /compact to "
                           "continue from a summary"));
        return false;
    }
    size_t keep = ctx_compact_split(&g_ctx, ag->conv);
    if (!keep || !ctx_compact_worth(&g_ctx, ag->conv, keep)) {
        if (ag->compact_short) return false;
        ag->compact_short = true;
        say_compaction(STR("the context window is nearly full: nothing old "
                           "enough to compact yet"));
        return false;
    }
    ag->compact_seen = true;
    b8 interrupted = false;
    if (compact_auto(ag, keep, &interrupted)) {
        ag->compact_seen = false;
        ag->compact_short = false;
    }
    return interrupted;
}

static b8 name_session(Agent *ag, b8 manual, b8 *interrupted_out) {
    Session *sess = ag->sess;
    const Conv *conv = ag->conv;
    const Config *cfg = ag->cfg;
    Arena *persist = ag->persist;

    if (interrupted_out) *interrupted_out = false;
    Str first_user = {0}, first_reply = {0};
    for (size_t i = 0; i < conv->n && !first_reply.n; i++) {
        if (conv->role[i] == M_USER && !conv_is_shell(conv, i) && !first_user.n)
            first_user = conv->text[i];
        else if (first_user.n && conv->role[i] == M_ASSISTANT
                 && !conv_is_call(conv, i) && conv->text[i].n)
            first_reply = conv->text[i];
    }
    if (!sess->path.n || !first_user.n) {
        if (manual) tui_notice(STR("nothing to name yet"));
        return false;
    }
    if (no_provider(cfg)) {
        if (manual) tui_notice(setup_hint(cfg, ag->scratch));
        return false;
    }
    if (!cfg->small_model.n) {
        if (manual)
            tui_notice(
                STR("no small model is configured: pick one with " TUI_KEY_SMALL
                    " in /model"));
        return false;
    }
    sess->title_tried = true;

    size_t mark = persist->off;
    Conv tmp;
    Buf ask;
    buf_init(&ask, persist, TITLE_EXCERPT_BYTES * 2 + 128);
    buf_puts(&ask, prompt_title_ask());
    buf_puts(&ask, STR("\n\nUser: "));
    buf_puts(&ask, str_clip_utf8(first_user, TITLE_EXCERPT_BYTES));

    if (first_reply.n) {
        buf_puts(&ask, STR("\n\nAssistant: "));
        buf_puts(&ask, str_clip_utf8(first_reply, TITLE_EXCERPT_BYTES));
    }
    if (!conv_init(&tmp, persist, 4) || !buf_ok(&ask)
        || conv_add(&tmp, M_SYSTEM, prompt_title()) == CONV_NONE
        || conv_add(&tmp, M_USER, buf_finish(&ask)) == CONV_NONE) {
        persist->off = mark;
        if (manual) tui_notice(STR("out of memory naming this session"));
        return false;
    }

    static Config small;
    if (!small_config(&small, cfg, ag->scratch, manual)) {
        persist->off = mark;
        return false;
    }
    if (small.max_tokens > TITLE_MAX_TOKENS)
        small.max_tokens = TITLE_MAX_TOKENS;

    say_busy("naming");

    Provider p = {
        .cfg = &small,
        .tools = NULL,
        .conv = &tmp,
        .persist = persist,
        .scratch = ag->scratch,
        .on_idle = on_idle,
        .idle_fd = tui_input_fd(),
        .interrupt_flag = &g_got_sigint,
    };
    char err[256] = {0};
    f64 started = agent_now_seconds();
    arena_reset(ag->scratch);
    i32 rc = provider_run(&p, err, sizeof err);

    if (manual) {
        tui_activity_end();
        tui_set_status("ready");
    }
    b8 interrupted = g_got_sigint != 0;
    if (interrupted) g_got_sigint = 0;
    if (interrupted_out) *interrupted_out = interrupted;

    Str title = {0};
    if (rc >= 0 && !interrupted) {
        for (size_t i = tmp.n; i-- > 0;) {
            if (tmp.role[i] != M_ASSISTANT || conv_is_call(&tmp, i)) continue;
            if (tmp.text[i].n) {
                title = str_trim(tmp.text[i]);
                break;
            }
        }
    }
    b8 named = title.n && session_set_title(sess, title);

    TelEvent e;
    tel_open(&e, "title");
    tel_bool(&e, "auto", !manual);
    tel_int(&e, "rc", rc);
    tel_int(&e, "ms", (i64)((agent_now_seconds() - started) * 1000.0));
    tel_shape(&e, "title", title);
    tel_send(&e);

    persist->off = mark;
    if (named && sess->title.n) {
        notice_fmt("session named: %.*s", (i32)sess->title.n, sess->title.p);
        return true;
    }
    if (!manual) return false;
    if (interrupted)
        tui_notice(STR("naming interrupted"));
    else if (rc < 0)
        notice_fmt("could not name this session: %s", err);
    else
        tui_notice(STR("the model sent no name for this session"));
    return false;
}

static b8 agent_handoff(Agent *ag) {
    Str plan = ag->handoff;
    ag->handoff = (Str){0};
    conv_truncate(ag->conv, 1);
    task_release(ag);
    cache_guard_begin(&g_cache);
    ag->pending_n = 0;
    ag->persist->off = ag->mark;
    plan = str_dup(ag->persist, plan);
    if (!plan.p) {
        if (g_turn.one_shot)
            one_shot_diag("error", (Str){0}, STR("out of memory keeping plan"));
        else
            tui_notice(STR("out of memory keeping the approved plan"));
        return false;
    }
    agent_set_mode(ag, MODE_BUILD);

    char title[AGENT_MAX_TITLE + 1];
    size_t title_n = ag->sess->title.n < sizeof title ? ag->sess->title.n : 0;
    if (title_n) memcpy(title, ag->sess->title.p, title_n);
    session_begin(ag->sess);
    if (title_n) session_set_title(ag->sess, (Str){title, title_n});
    tui_clear();
    return agent_turn(ag, plan);
}


static Str last_reply(const Conv *conv) {
    for (size_t i = conv->n; i-- > 0;) {
        if (conv->role[i] != M_ASSISTANT || conv_is_call(conv, i)) continue;
        Str reply = conv->text[i];
        while (
            reply.n
            && (reply.p[reply.n - 1] == '\n' || reply.p[reply.n - 1] == '\r'))
            reply.n--;
        return reply;
    }
    return (Str){0};
}

static const char REPLY_NOTE[] =
    "Your last reply had no text. Write your reply now.";

static const char CUT_CALL_NOTE[] =
    "Your last reply hit the max_tokens limit and was cut off, so its last "
    "tool call arrived incomplete. Split the work into smaller tool calls.";

/* ---- messages sent mid-work ----------------------------------------------
 * A message the user sends while a turn runs is delivered after the tool
 * round in progress. Notes tell the model what that changed and what it did
 * not.
 *
 * INVARIANT: a note is built once, from the state at that moment, and stored
 * as built. One rebuilt later would change text the provider has cached.
 */

typedef struct {
    b8 active;
    b8 replied;
    b8 reminded;
    b8 continued;
} SteerTurn;

typedef struct {
    b8 cut;
    size_t stopped_n;
    const char *stopped_tail;
    SteerTurn turn;
} Steer;

static Steer g_steer;

static const char STEER_REMIND_NOTE[] =
    "The message the user sent while you were working has no reply yet. "
    "Write the reply in your next response.";

static const char STEER_STOPPED_NOTE[] =
    "The user stopped your last turn with " TUI_KEY_ESC
    " or Ctrl-C before it finished. Do not resume that work unless the "
    "user's next message asks for it.";

typedef struct {
    u32 job[AGENT_MAX_JOBS];
    u32 task[AGENT_MAX_TASKS];
    size_t jobs;
    size_t tasks;
} WorkRunning;

static b8 task_is_running(const TaskWorker *w) {
    return w->running && !w->ended;
}

static WorkRunning work_running(void) {
    WorkRunning r = {0};
    r.jobs = jobs_running(r.job, AGENT_MAX_JOBS);
    for (size_t i = 0; i < AGENT_MAX_TASKS; i++) {
        const TaskWorker *w = &g_task.w[i];
        if (task_is_running(w)) r.task[r.tasks++] = w->sub.id;
    }
    return r;
}

static void work_put_running(Buf *b, const WorkRunning *r, const char *one,
                             const char *many) {
    size_t total = r->jobs + r->tasks;
    for (size_t k = 0; k < total; k++) {
        b8 job = k < r->jobs;
        buf_puts(b, !k ? STR("") : k + 1 == total ? STR(" and ") : STR(", "));
        buf_putf(b, "%s %u", job ? "job" : "task",
                 job ? r->job[k] : r->task[k - r->jobs]);
    }
    buf_puts(b, str_c(total == 1 ? one : many));
}

static Str steer_kept(Agent *ag, Buf *b, size_t mark) {
    Str kept = buf_ok(b) ? str_dup(ag->persist, buf_finish(b)) : (Str){0};
    ag->scratch->off = mark;
    return kept;
}

static Str steer_mid_work_note(Agent *ag) {
    size_t mark = ag->scratch->off;
    Buf b;
    buf_init(&b, ag->scratch, 512);
    WorkRunning r = work_running();
    buf_puts(&b, STR("The user sent the next message while you were "
                     "working. Your task is still open and nothing that was "
                     "running was stopped"));
    if (r.jobs + r.tasks) {
        buf_puts(&b, STR(": "));
        work_put_running(&b, &r, " is still running", " are still running");
    }
    buf_puts(&b, STR(". Reply to the message in text before you go back to "
                     "the task. Change or stop the task only if the message "
                     "asks for it."));
    return steer_kept(ag, &b, mark);
}

static Str steer_open_work_note(Agent *ag) {
    size_t mark = ag->scratch->off;
    Buf b;
    buf_init(&b, ag->scratch, 512);
    size_t parts = 0;
    buf_puts(&b, STR("The user has your reply. Work from before their "
                     "message is still open: "));
    WorkRunning r = work_running();
    if (r.jobs + r.tasks) {
        work_put_running(&b, &r, " is running", " are running");
        parts++;
    }
    u32 id = 0;
    char state[32];
    while (jobs_take_ended(&id, state, sizeof state))
        buf_putf(&b, "%sjob %u ended (%s) and its output is unread",
                 parts++ ? "; " : "", id, state);
    for (size_t i = 0; i < AGENT_MAX_TASKS; i++) {
        const TaskWorker *w = &g_task.w[i];
        if (!w->sub.live || task_is_running(w)) continue;
        buf_putf(&b, "%sthe report of task %u is not collected",
                 parts++ ? "; " : "", w->sub.id);
    }
    const TodoList *todos = todo_current();
    size_t open = todos->n - todo_done(todos);
    if (open)
        buf_putf(&b, "%s%zu step%s not done", parts++ ? "; " : "", open,
                 open == 1 ? " is" : "s are");
    if (!parts) {
        ag->scratch->off = mark;
        return (Str){0};
    }
    buf_puts(&b, STR(". Continue it now. If their message asked you to stop, "
                     "or you need their answer first, say so in one line "
                     "instead."));
    return steer_kept(ag, &b, mark);
}

static b8 steer_stopped_before(const Steer *s, const Conv *conv) {
    return s->stopped_n && s->stopped_n == conv->n
           && conv->text[conv->n - 1].p == s->stopped_tail;
}

static void steer_mark_stopped(const Conv *conv) {
    if (!conv->n) return;
    g_steer.stopped_n = conv->n;
    g_steer.stopped_tail = conv->text[conv->n - 1].p;
}

static Str steer_lead_note(Agent *ag, const Steer *was) {
    if (was->cut) return steer_mid_work_note(ag);
    if (steer_stopped_before(was, ag->conv)) return STR(STEER_STOPPED_NOTE);
    return (Str){0};
}

static b8 round_asked_the_user(const Conv *c, size_t head) {
    for (size_t i = head + 1; i < c->n && conv_is_call(c, i); i++)
        if (str_eq(c->tool_name[i], STR("ask_user"))
            || str_eq(c->tool_name[i], STR("submit_plan")))
            return true;
    return false;
}

static void steer_remind(Agent *ag, size_t head) {
    SteerTurn *t = &g_steer.turn;
    Conv *conv = ag->conv;
    if (!t->active || t->replied || t->reminded) return;
    if (head < conv->n
        && (str_trim(conv->text[head]).n || round_asked_the_user(conv, head))) {
        t->replied = true;
        return;
    }
    if (conv_add_note(conv, STR(STEER_REMIND_NOTE)) == CONV_NONE) return;
    t->reminded = true;
    if (!g_turn.one_shot) render_note(conv->text[conv->n - 1]);
}

static b8 steer_continue(Agent *ag) {
    SteerTurn *t = &g_steer.turn;
    if (!t->active || t->continued) return false;
    t->replied = true;
    Str note = steer_open_work_note(ag);
    if (!note.n || conv_add_note(ag->conv, note) == CONV_NONE) return false;
    t->continued = true;
    if (!g_turn.one_shot) render_note(note);
    save_session(ag);
    return true;
}

static void announce_stop(const Config *cfg, ProviderStop stop) {
    char line[192];
    const char *why = provider_stop_text(stop);
    if (stop == PROVIDER_STOP_MAX_TOKENS)
        snprintf(line, sizeof line, "%s of %d", why, cfg->max_tokens);
    else if (stop == PROVIDER_STOP_CONTEXT)
        snprintf(line, sizeof line, "%s; /compact makes room", why);
    else
        snprintf(line, sizeof line, "%s", why);
    if (g_turn.one_shot) {
        one_shot_diag("stop", (Str){0}, str_c(line));
        return;
    }
    tui_block();
    tui_printf("[%s]\n", line);
}

static b8 reply_is_blank(const Conv *conv) {
    if (!conv->n) return false;
    size_t i = conv->n - 1;
    return conv->role[i] == M_ASSISTANT && !conv_is_call(conv, i)
           && !str_trim(conv->text[i]).n;
}


static void announce_interrupt(void) {
    if (g_turn.one_shot)
        one_shot_diag("error", (Str){0}, STR("interrupted"));
    else {
        tui_block();
        tui_write(STR("[interrupted]\n"));
    }
    tui_set_status("ready");
    g_got_sigint = 0;
}

static b8 name_session_now(Agent *ag) {
    if (g_turn.one_shot || !ag->cfg->auto_title || !ag->cfg->small_model.n
        || ag->sess->title.n || ag->sess->title_tried)
        return false;
    b8 interrupted = false;
    name_session(ag, false, &interrupted);
    return interrupted;
}

static void mcp_starting(Str name, void *ud) {
    (void)ud;
    char label[64];
    i32 n = snprintf(label, sizeof label, "starting %.*s", (i32)name.n, name.p);
    if (n > 0) tui_activity((Str){label, (size_t)n});
}

static b8 turn_rounds(Agent *ag, Str text, size_t media_n);

static void turn_begin(Agent *ag, time_t started) {
    ag->compact_seen = false;
    ag->compact_short = false;
    g_steer = (Steer){0};
    todo_turn_begin();
    progress_run_begin((i64)started);
}

static b8 agent_turn(Agent *ag, Str text) {
    Conv *conv = ag->conv;
    time_t sent_at = time(NULL);
    Steer was = g_steer;
    g_steer = (Steer){0};

    versions_settle(ag);
    size_t media_off = 0, media_n = 0;
    Str user_text = turn_bind_images(ag, text, &media_off, &media_n);
    ag->pending_n = 0;
    if (text.n && !user_text.p) {
        if (g_turn.one_shot)
            one_shot_diag("error", (Str){0}, STR("out of memory"));
        else {
            tui_block();
            tui_write(STR("[out of memory: /clear to start a new session]\n"));
        }
        return false;
    }
    Str lead = steer_lead_note(ag, &was);
    b8 noted = lead.n && conv_add_note(conv, lead) != CONV_NONE;
    if (conv_add(conv, M_USER, user_text) == CONV_NONE) {
        say_conv_full();
        return false;
    }
    if (sent_at > 0) conv->sent_at[conv->n - 1] = (i64)sent_at;
    if (media_n) conv_attach_media(conv, conv->n - 1, media_off, media_n);
    turn_begin(ag, sent_at);
    g_steer.turn.active = was.cut && noted;
    if (ag->echo) {
        tui_scroll_to_bottom();
        if (noted) render_note(lead);
        render_user_message(conv, conv->n - 1);
    }
    save_session(ag);

    if (mcp_enabled()) {
        size_t mark = ag->scratch->off;
        mcp_refresh(ag->scratch, g_turn.one_shot ? NULL : mcp_starting, NULL);
        ag->scratch->off = mark;
    }

    return turn_rounds(ag, text, media_n);
}

static b8 turn_rounds(Agent *ag, Str text, size_t media_n) {
    Conv *conv = ag->conv;
    ctx_sync(&g_ctx, conv);

    TelEvent te;
    tel_open(&te, "turn_start");
    tel_shape(&te, "prompt", text);
    tel_int(&te, "messages", (i64)conv->n);
    tel_int(&te, "images", (i64)media_n);
    tel_str(&te, "mode", mode_name(ag->cfg->mode));
    tel_send(&te);
    f64 turn_started = agent_now_seconds();
    i32 rounds = 0;

    b8 ok = false;
    b8 asked_for_reply = false;
    b8 stopped = false;
    NotifyKind ending = NOTIFY_TURN_FAILED;
    Str ending_text = {0};
    char ending_buf[256] = {0};
    g_got_sigint = 0;
    tui_set_busy(true);

    for (;;) {
        rounds++;
        if (g_got_sigint) {
            announce_interrupt();
            ending = NOTIFY_INTERRUPTED;
            stopped = true;
            break;
        }
        elide_if_needed(ag);
        if (compact_if_needed(ag)) {
            announce_interrupt();
            ending = NOTIFY_INTERRUPTED;
            stopped = true;
            break;
        }
        tui_set_status("thinking");
        tui_activity(STR("thinking"));
        g_turn.reasoning = false;
        g_turn.replying = false;
        Provider p = {
            .cfg = ag->cfg,
            .tools = ag->tools,
            .conv = conv,
            .persist = ag->persist,
            .scratch = ag->scratch,
            .on_text = on_text,
            .on_reason = on_reason,
            .on_tool_call = on_tool_call,
            .on_usage = on_usage,
            .on_retry = on_retry,
            .ud = NULL,
            .on_idle = on_idle,
            .idle_fd = tui_input_fd(),
            .interrupt_flag = &g_got_sigint,
            .cache_cold = cache_guard_cold(&g_cache),
            .chat_reply = ag->cfg->mode == MODE_CHAT,
        };
        char err[256] = {0};
        arena_reset(ag->scratch);
        size_t before = conv->n;
        g_turn.request_sent_s = agent_now_seconds();
        i32 rc = provider_run(&p, err, sizeof err);
        f64 request_sent_s = g_turn.request_sent_s;
        if (p.image_cut_moved)
            cache_guard_cause(&g_cache, CACHE_CAUSE_MEDIA, 0);

        md_end();
        md_set_muted(false);

        if (p.partial_text.n) conv_add(conv, M_ASSISTANT, p.partial_text);
        save_session(ag);
        if (g_got_sigint) {
            announce_interrupt();
            ending = NOTIFY_INTERRUPTED;
            stopped = true;
            break;
        }
        if (rc < 0) {
            TelEvent ee;
            tel_open(&ee, "error");
            tel_str(&ee, "where", STR("provider"));
            tel_str(&ee, "detail", str_c(err));
            tel_send(&ee);
            char shown[AGENT_MAX_PROVIDER_MSG + sizeof err + 4];
            if (p.status_msg[0])
                snprintf(shown, sizeof shown, "%s: %s", err, p.status_msg);
            else
                snprintf(shown, sizeof shown, "%s", err);
            if (g_turn.one_shot)
                one_shot_diag("provider error", (Str){0}, str_c(shown));
            else {
                tui_block();
                tui_printf("[provider error: %s]\n", shown);
            }
            tui_set_status("ready");
            snprintf(ending_buf, sizeof ending_buf, "%s", err);
            ending_text = str_c(ending_buf);
            break;
        }

        b8 cache_bad =
            cache_guard_observe(&g_cache, p.prompt_tokens, p.cache_read_tokens,
                                p.cache_creation_tokens, ag->cfg->cache_guard);
        cache_guard_sent(&g_cache, request_sent_s,
                         p.cache_read_tokens + p.cache_creation_tokens);
        if (name_session_now(ag)) {
            announce_interrupt();
            ending = NOTIFY_INTERRUPTED;
            stopped = true;
            break;
        }
        if (rc == 0) {
            if (p.stop != PROVIDER_STOP_END) {
                announce_stop(ag->cfg, p.stop);
                tui_set_status("ready");
                snprintf(ending_buf, sizeof ending_buf, "%s",
                         provider_stop_text(p.stop));
                ending_text = str_c(ending_buf);
                break;
            }
            if (!asked_for_reply && reply_is_blank(conv)
                && conv_add_note(conv, STR(REPLY_NOTE)) != CONV_NONE) {
                asked_for_reply = true;
                if (!g_turn.one_shot) render_note(conv->text[conv->n - 1]);
                save_session(ag);
                continue;
            }
            if (!reply_is_blank(conv) && steer_continue(ag)) continue;
            tui_set_status("ready");
            ok = true;
            ending = NOTIFY_TURN_DONE;
            break;
        }

        size_t tail = conv->n;
        RoundDeadline outer =
            shell_swap_round_deadline(round_deadline_after(request_sent_s));
        TurnAction act = run_tool_calls(ag, before, tail);
        shell_swap_round_deadline(outer);
        if (p.stop == PROVIDER_STOP_MAX_TOKENS) {
            if (conv_add_note(conv, STR(CUT_CALL_NOTE)) != CONV_NONE
                && !g_turn.one_shot)
                render_note(conv->text[conv->n - 1]);
        } else if (p.stop != PROVIDER_STOP_END) {
            announce_stop(ag->cfg, p.stop);
        }
        if (act == TURN_CONTINUE && !cache_bad && !g_got_sigint
            && !tui_queued_pending())
            steer_remind(ag, before);

        ctx_sync(&g_ctx, conv);
        todo_sync(conv, ag->scratch);
        if (act == TURN_FULL) {
            tui_set_status("ready");
            ending_text = STR("the conversation is full");
            break;
        }
        if (act == TURN_DENIED) {
            tui_set_status("ready");
            ending_text = STR("approval was required for a guarded tool call");
            break;
        }
        if (act == TURN_HANDOFF) {
            ok = true;
            ending = NOTIFY_TURN_DONE;
            break;
        }
        if (act == TURN_DONE) {
            tui_set_status("ready");
            ok = true;
            ending = NOTIFY_TURN_DONE;
            break;
        }
        if (cache_bad) {
            tui_set_status("ready");
            ending = NOTIFY_INTERRUPTED;
            ending_text = STR("an unexplained cache miss stopped the turn");
            break;
        }
        if (tui_queued_pending()) {
            g_steer.cut = true;
            tui_set_status("ready");
            ok = true;
            ending = NOTIFY_TURN_DONE;
            break;
        }
    }
    tui_set_busy(false);
    tui_activity_end();
    if (!ok && !versions_generating(conv)
        && versions_mark_cut(conv, versions_run_start(conv)))
        save_session_op(ag, VERSION_OP_CUT);
    else
        save_session(ag);
    if (stopped) steer_mark_stopped(conv);
    tel_open(&te, "turn_end");
    tel_bool(&te, "ok", ok);
    tel_int(&te, "rounds", rounds);
    tel_int(&te, "ms", (i64)((agent_now_seconds() - turn_started) * 1000.0));
    tel_int(&te, "messages", (i64)conv->n);
    tel_int(&te, "persist_used", (i64)arena_used(ag->persist));
    tel_int(&te, "scratch_used", (i64)arena_used(ag->scratch));
    todo_telemetry(&te);
    progress_telemetry(&te);
    tel_send(&te);

    if (!ag->handoff.n && !tui_queued_pending()) {
        if (ending == NOTIFY_TURN_DONE) ending_text = last_reply(conv);
        notify_event(ending, ending_text,
                     (agent_now_seconds() - turn_started) * 1000.0);
    }
    if (ag->handoff.n) return agent_handoff(ag);
    if (g_turn.rerender_pending) {
        g_turn.rerender_pending = false;
        tview_paint(ag, 0, true);
    }
    return ok;
}

static b8 turns_queued(Agent *ag, b8 ok) {
    while (tui_queued_pending()) {
        Str next = tui_queued_take();
        if (g_tview.showing != TVIEW_MAIN) tview_show(ag, TVIEW_MAIN);
        ok = agent_turn(ag, next);
    }
    g_steer.cut = false;
    if (g_tview.showing == TVIEW_TASK)
        tui_notice(STR("the reply is in the conversation; " TUI_KEY_TASK
                       " returns to it"));
    return ok;
}

static b8 agent_turn_interactive(Agent *ag, Str text) {
    if (g_tview.showing != TVIEW_MAIN) tview_show(ag, TVIEW_MAIN);
    return turns_queued(ag, agent_turn(ag, text));
}

static b8 chat_mode_only(const Agent *ag) {
    if (ag->cfg->mode == MODE_CHAT) return true;
    tui_notice(STR("versions of a reply are made in chat mode; Shift+Tab "
                   "switches to it"));
    return false;
}

static void regenerate_reply(Agent *ag) {
    Conv *conv = ag->conv;
    if (!chat_mode_only(ag) || read_only_blocked(ag)) return;
    if (no_provider(ag->cfg)) {
        tui_notice(setup_hint(ag->cfg, ag->scratch));
        return;
    }
    size_t at = versions_run_start(conv);
    if (at == CONV_NONE || !conv->versions) {
        tui_notice(STR("there is no message to answer again"));
        return;
    }
    if (!versions_kept_at(conv, at) && !run_fits_chat(ag, at)) {
        tui_notice(STR("this reply used tools that chat mode does not offer; "
                       "/rewind can redo it"));
        return;
    }
    b8 saved = ag->sess->written >= conv->n;
    VersionStatus status = versions_begin(conv, at);
    if (status != VERSION_KEPT) {
        version_refused(status, "");
        return;
    }
    version_telemetry(conv, STR("new"));
    cache_guard_cause(&g_cache, CACHE_CAUSE_VERSION, 0);
    turn_begin(ag, time(NULL));
    save_version(ag, VERSION_OP_NEW, saved);
    if (g_tview.showing != TVIEW_MAIN) tview_show(ag, TVIEW_MAIN);
    tui_scroll_to_bottom();
    tview_paint(ag, 0, false);

    b8 ok = turn_rounds(ag, (Str){0}, 0);
    saved = ag->sess->written >= conv->n;
    status = versions_end(conv, !ok);
    version_refused(status, "the other versions were dropped: ");
    if (status != VERSION_OFF) save_version(ag, VERSION_OP_END, saved);
    tview_paint(ag, 0, false);
    turns_queued(ag, ok);
}

static void show_version(Agent *ag, i32 dir) {
    Conv *conv = ag->conv;
    if (!chat_mode_only(ag)) return;
    size_t total = versions_total(conv);
    const VersionSet *set = conv->versions ? &conv->versions->set : NULL;
    if (dir > 0 && (!set || !total || set->shown + 1 >= set->n)) {
        regenerate_reply(ag);
        return;
    }
    if (dir < 0 && (!set || total < 2 || !set->shown)) {
        if (total < 2 && versions_run_start(conv) == CONV_NONE) return;
        tui_notice(total < 2
                       ? STR("this reply has no other version; " TUI_KEY_RIGHT
                             " makes one")
                       : STR("this is the first version"));
        return;
    }
    if (read_only_blocked(ag)) return;
    size_t k = dir < 0 ? set->shown - 1 : set->shown + 1;
    b8 saved = ag->sess->written >= conv->n;
    if (!versions_show(conv, k)) {
        tui_notice(STR("could not show that version"));
        return;
    }
    version_telemetry(conv, STR("show"));
    cache_guard_cause(&g_cache, CACHE_CAUSE_VERSION, 0);
    save_version(ag, VERSION_OP_SHOW, saved);
    ctx_sync(&g_ctx, conv);
    if (g_tview.showing != TVIEW_MAIN) tview_show(ag, TVIEW_MAIN);
    tui_scroll_to_bottom();
    tview_paint(ag, 0, false);
}

static size_t last_reply_slot(const Conv *c) {
    size_t at = versions_run_start(c);
    for (size_t i = c->n; at != CONV_NONE && i-- > at;)
        if (conv_is_reply(c, i)) return i;
    return CONV_NONE;
}

static void edit_reply(Agent *ag) {
    Conv *conv = ag->conv;
    if (read_only_blocked(ag)) return;
    if (!tui_is_fullscreen()) {
        tui_notice(STR("the editor needs the full-screen terminal UI"));
        return;
    }
    size_t slot = last_reply_slot(conv);
    if (slot == CONV_NONE) {
        tui_notice(STR("there is no reply to edit"));
        return;
    }
    size_t mark = ag->scratch->off;
    char err[256];
    Str saved;
    EditorResult r =
        editor_edit(conv->text[slot], 0, ag->scratch, &saved, err, sizeof err);
    if (r == EDITOR_FAILED) notice_fmt("%s; the reply is unchanged", err);
    if (r == EDITOR_TOO_BIG) {
        char limit[32];
        spill_size_text(limit, sizeof limit, AGENT_LINE_BUF);
        notice_fmt("the saved text is over %s; the reply is unchanged", limit);
    }
    if (r == EDITOR_SAVED && !str_trim(saved).n)
        tui_notice(STR("a reply cannot be empty; it is unchanged"));
    else if (r == EDITOR_SAVED) {
        Str text = str_dup(ag->persist, saved);
        if (!text.p) {
            tui_notice(STR("out of memory keeping the edited reply"));
        } else {
            conv_set_reply(conv, slot, text);
            cache_guard_cause(&g_cache, CACHE_CAUSE_EDIT, 0);
            char serr[256] = {0};
            save_session_result(
                ag, session_save_edit(ag->sess, conv, slot, serr, sizeof serr),
                serr);
            ctx_sync(&g_ctx, conv);
            if (g_tview.showing != TVIEW_MAIN) tview_show(ag, TVIEW_MAIN);
            tview_paint(ag, 0, false);
        }
    }
    ag->scratch->off = mark;
}

static void write_final_reply(const Conv *conv) {
    for (size_t i = conv->n; i-- > 0;) {
        if (conv->role[i] != M_ASSISTANT || conv_is_call(conv, i)) continue;
        Str reply = last_reply(conv);
        if (reply.n) fwrite(reply.p, 1, reply.n, stdout);
        fputc('\n', stdout);
        return;
    }
}

/* ---- worker mode ---------------------------------------------------------
 * INVARIANT: every path out writes a terminal event, because that event is
 * the only thing the parent can answer its model with.
 */
static struct {
    TaskLog log;
    Arena *scratch;
    Subagent *sub;
    i32 ctl;
} g_worker;

static volatile sig_atomic_t g_worker_stop;

static void worker_end(SubOutcome outcome, Str text) {
    const Subagent *s = g_worker.sub;
    TaskEvent e = {.kind = TASK_EV_END,
                   .outcome = str_c(task_outcome_name(outcome)),
                   .text = text};
    if (s) {
        e.rounds = s->rounds;
        e.tool_calls = s->tool_calls;
        e.prompt_tokens = s->prompt_tokens;
        e.completion_tokens = s->completion_tokens;
    }
    tasklog_write(&g_worker.log, &e, g_worker.scratch);
}

static i32 worker_fail(const char *why) {
    char z[256];
    i32 n = snprintf(z, sizeof z, "ERROR: the subagent could not run: %s", why);
    worker_end(SUB_FAILED, (Str){z, n > 0 ? (size_t)n : 0});
    return 1;
}

static void worker_idle(void *ud) {
    (void)ud;
    if (g_worker_stop) return;
    struct pollfd pfd = {g_worker.ctl, 0, 0};
    if (poll(&pfd, 1, 0) > 0 && (pfd.revents & (POLLHUP | POLLERR | POLLNVAL)))
        g_worker_stop = 1;
}

static void worker_on_round_begin(u32 round, void *ud) {
    (void)ud;
    TaskEvent e = {.kind = TASK_EV_ROUND, .n = round};
    tasklog_write(&g_worker.log, &e, g_worker.scratch);
}

static void worker_on_round_end(const Conv *c, size_t first, void *ud) {
    (void)ud;
    const Subagent *s = g_worker.sub;
    for (size_t i = first; i < c->n; i++) {
        if (c->role[i] != M_ASSISTANT || conv_is_call(c, i) || !c->text[i].n)
            continue;
        TaskEvent e = {
            .kind = TASK_EV_MSG, .assistant = true, .text = c->text[i]};
        tasklog_write(&g_worker.log, &e, g_worker.scratch);
    }
    TaskEvent u = {.kind = TASK_EV_USAGE,
                   .rounds = s->rounds,
                   .tool_calls = s->tool_calls,
                   .prompt_tokens = s->prompt_tokens,
                   .completion_tokens = s->completion_tokens};
    tasklog_write(&g_worker.log, &u, g_worker.scratch);
}

static void worker_on_step(const Conv *c, size_t slot, u32 round, void *ud) {
    (void)round;
    (void)ud;
    TaskEvent e = {.kind = TASK_EV_CALL,
                   .slot = (u32)slot,
                   .name = c->tool_name[slot],
                   .args = c->text[slot]};
    tasklog_write(&g_worker.log, &e, g_worker.scratch);
}

static void worker_on_result(const Conv *c, size_t slot, u32 ms, void *ud) {
    (void)ud;
    size_t call = call_slot(c, slot);
    if (call == CONV_NONE) return;
    TaskEvent e = {.kind = TASK_EV_RESULT,
                   .slot = (u32)call,
                   .ms = ms,
                   .text = c->text[slot]};
    tasklog_write(&g_worker.log, &e, g_worker.scratch);
}

static b8 worker_read_record(i32 fd, char *buf, size_t cap, size_t *out) {
    size_t n = 0;
    while (n < cap) {
        ssize_t got = read(fd, buf + n, cap - n); // flawfinder: ignore
        if (got < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (got == 0) return false;
        n += (size_t)got;
        const char *nl = memchr(buf, '\n', n);
        if (!nl) continue;
        *out = (size_t)(nl - buf);
        return true;
    }
    return false;
}

static i32 rec_int(const JVal *j, const char *key, i32 dflt) {
    const JVal *v = json_get(j, str_c(key));
    if (!v || v->type != J_NUM || v->u.n < (f64)INT32_MIN
        || v->u.n > (f64)INT32_MAX)
        return dflt;
    return (i32)v->u.n;
}

static i32 task_worker_main(const CliOpts *opts) {
    static char record[AGENT_TASK_LINE_MAX];
    Arena persist, scratch;
    arena_init(&persist, g_persist, sizeof g_persist);
    arena_init(&scratch, g_scratch, sizeof g_scratch);
    tasklog_init(&g_worker.log, opts->task_log_fd);
    g_worker.scratch = &scratch;
    g_worker.ctl = opts->task_ctl_fd;
    signal(SIGPIPE, SIG_IGN);
    struct pollfd lifeline = {opts->task_ctl_fd, 0, 0};
    if (poll(&lifeline, 1, 0) > 0
        && (lifeline.revents & (POLLHUP | POLLERR | POLLNVAL)))
        return worker_fail("its parent stopped before it could start");

    size_t n = 0;
    if (!worker_read_record(opts->task_ctl_fd, record, sizeof record, &n))
        return worker_fail("its parent sent no task");
    JVal *j = json_parse(&scratch, (Str){record, n});
    if (!j || j->type != J_OBJ)
        return worker_fail("its parent sent a task it cannot read");

    Str sys = str_dup(&persist, json_str(j, STR("system")));
    Str task = str_dup(&persist, json_str(j, STR("task")));
    Str label = str_dup(&persist, json_str(j, STR("label")));
    Str disable = str_dup(&persist, json_str(j, STR("disable_tools")));
    u32 id = (u32)rec_int(j, "id", 1);
    b8 small = json_bool(j, STR("small"));
    if (!sys.n || !task.n) return worker_fail("the task record is incomplete");

    static Config cfg;
    Conf conf;
    conf_resolve(&conf, &persist, &scratch);
    config_load(&cfg, &conf, &persist);
    web_search_init(&conf, &persist);

    Str model = json_str(j, STR("model"));
    if (!config_set_connection(&cfg, json_str(j, STR("provider")),
                               json_str(j, STR("base_url")),
                               (ApiKind)rec_int(j, "api", (i32)cfg.api),
                               json_str(j, STR("api_key")))
        || (model.n && !config_set_model(&cfg, model)))
        return worker_fail("its parent named an endpoint it cannot use");
    config_set_reasoning(&cfg, json_str(j, STR("effort")));
    Str templ = json_str(j, STR("template"));
    if (templ.n > AGENT_MAX_REASONING_TEMPLATE)
        return worker_fail("the task record has invalid model settings");
    memcpy(cfg.owned_reasoning_template, templ.p, templ.n);
    cfg.owned_reasoning_template[templ.n] = '\0';
    cfg.reasoning_template =
        templ.n ? (Str){cfg.owned_reasoning_template, templ.n} : (Str){0};
    cfg.max_tokens = rec_int(j, "max_tokens", cfg.max_tokens);
    cfg.retries = rec_int(j, "retries", cfg.retries);
    cfg.retry_delay_ms = rec_int(j, "retry_delay_ms", cfg.retry_delay_ms);
    cfg.stream_timeout_ms =
        rec_int(j, "stream_timeout_ms", cfg.stream_timeout_ms);
    cfg.mode = (AgentMode)rec_int(j, "mode", (i32)cfg.mode);
    cfg.stream = json_bool(j, STR("stream"));
    PermissionPolicy permissions =
        rec_int(j, "permissions", 0) == (i32)PERMISSION_FREE ? PERMISSION_FREE
                                                             : PERMISSION_ASK;
    u8 grants = (u8)rec_int(j, "grants", 0);

    ToolRegistry tools;
    tools_init(&tools, &persist, &scratch, cfg.shell_timeout_ms, false, 1);
    tools_set_interactive(false);
    char err[AGENT_TOOL_ERR] = {0};
    if (disable.n) tools_disable_list(&tools, disable, err, sizeof err);
    tools_set_mode(cfg.mode);
    arena_reset(&scratch);

    err[0] = '\0';
    Subagent *s = &g_task.w[0].sub;
    if (!subagent_begin(s, g_sub[0], sizeof g_sub[0], id, sys, task, label, err,
                        sizeof err))
        return worker_fail(err[0] ? err : "there is no room for it");
    subagent_set_model(s, cfg.model, cfg.provider, small);
    g_worker.sub = s;

    TaskEvent start = {.kind = TASK_EV_START,
                       .id = id,
                       .label = label,
                       .model = cfg.model,
                       .provider = cfg.provider,
                       .small = small,
                       .task = task};
    tasklog_write(&g_worker.log, &start, &scratch);

    shell_set_idle(worker_idle, NULL);
    shell_set_interrupt_flag(&g_worker_stop);
    web_set_idle(worker_idle, NULL, g_worker.ctl, &g_worker_stop);
    atexit(web_cache_clear);

    Buf out;
    buf_init(&out, &scratch, 8192);
    SubRun run = {
        .cfg = &cfg,
        .tools = &tools,
        .scratch = &scratch,
        .permissions = permissions,
        .permission_grants = grants,
        .interrupt_flag = &g_worker_stop,
        .idle_fd = g_worker.ctl,
        .on_idle = worker_idle,
        .on_step = worker_on_step,
        .on_result = worker_on_result,
        .on_round_begin = worker_on_round_begin,
        .on_round_end = worker_on_round_end,
    };
    err[0] = '\0';
    SubOutcome outcome = subagent_slice(s, &run, &out, err, sizeof err);
    if (outcome == SUB_FAILED)
        return worker_fail(err[0] ? err : "the provider failed");
    worker_end(outcome, buf_finish(&out));
    return 0;
}


static b8 restart_exe(char *out, size_t cap, const char *argv0) {
#ifdef __linux__
    ssize_t n = readlink("/proc/self/exe", out, cap - 1); // flawfinder: ignore
    if (n > 0 && (size_t)n < cap - 1) {
        out[(size_t)n] = '\0';
        if (access(out, X_OK) == 0) return true;
    }
#endif
    size_t len = argv0 ? strlen(argv0) : 0;
    if (!len || len >= cap || !strchr(argv0, '/')) return false;
    memcpy(out, argv0, len + 1);
    return access(out, X_OK) == 0;
}

static void restart_agent(char **argv) {
    char exe[AGENT_MAX_PATH];
    b8 have = restart_exe(exe, sizeof exe, argv[0]);
    if (!have && (!argv[0] || !*argv[0])) {
        tui_notice(STR("could not find the " AGENT_NAME " to restart"));
        return;
    }
    jobs_stop();
    task_workers_stop();
    highlight_close();
    telemetry_close();
    tui_stop();
    if (have)
        execv(exe, argv);
    else
        execvp(argv[0], argv);
    fprintf(stderr, AGENT_NAME ": could not restart: %s\n", strerror(errno));
    exit(1);
}

i32 main(i32 argc, char **argv) {
#ifdef PR_SET_THP_DISABLE
    (void)prctl(PR_SET_THP_DISABLE, 1L, 0L, 0L, 0L);
#endif
#ifdef PR_SET_DUMPABLE
    /* NOTE: not dumpable hides /proc/<pid>/environ and mem from same-user
     * children. AGENT_ENV_PREFIX "DUMPABLE=1" keeps smaps_rollup readable
     * for tests/cases/test_footprint.py and bench/. */
    const char *dumpable = getenv(AGENT_ENV_PREFIX "DUMPABLE");
    if (!dumpable || strcmp(dumpable, "1") != 0)
        (void)prctl(PR_SET_DUMPABLE, 0L, 0L, 0L, 0L);
#endif
    CliOpts opts;
    switch (cli_parse(argc, argv, &opts)) {
        case CLI_DONE: return 0;
        case CLI_ERROR: return 2;
        case CLI_RUN: break;
    }
    if (opts.have_prompt && !opts.prompt.n) {
        fprintf(stderr, AGENT_NAME ": the prompt is empty\n");
        return 2;
    }
    if (opts.task_worker) return task_worker_main(&opts);

    Arena persist, scratch;
    arena_init(&persist, g_persist, sizeof g_persist);
    arena_init(&scratch, g_scratch, sizeof g_scratch);

    Config cfg;
    Conf conf;
    conf_resolve(&conf, &persist, &scratch);
    config_load(&cfg, &conf, &persist);
    cli_apply(&opts, &cfg);
    if (cfg.provider.n && opts.model.p
        && !apply_model_profile(&cfg, &scratch)) {
        fprintf(stderr, AGENT_NAME ": cannot store model settings\n");
        return 1;
    }
    UiPrefs prefs;
    ui_prefs_load(&prefs, &conf);
    if (!theme_load(prefs.theme, &scratch))
        agent_log(AGENT_LOG_WARN, "no theme named %.*s; using dark",
                  (i32)prefs.theme.n, prefs.theme.p);
    notify_init(&conf, &persist);
    web_search_init(&conf, &persist);
    arena_reset(&scratch);

    ToolRegistry tools;
    tools_init(&tools, &persist, &scratch, cfg.shell_timeout_ms, cfg.subagents,
               cfg.subagent_tasks);
    b8 interactive =
        !opts.have_prompt && isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    tools_set_interactive(interactive);

    mcp_init(&tools, &persist, &scratch, cfg.mcp, cfg.mcp_timeout_ms,
             cfg.disable_tools);
    arena_reset(&scratch);
    b8 images = cfg.images && media_init(&g_media, &persist, AGENT_MAX_MEDIA);
    tools_set_images(&tools, images);

    char tools_err[128] = {0};
    if (cfg.disable_tools.n
        && !tools_disable_list(&tools, cfg.disable_tools, tools_err,
                               sizeof tools_err)) {
        fprintf(stderr, AGENT_NAME ": %s\n", tools_err);
        return 2;
    }
    char prompt_err[AGENT_MAX_PATH + 128] = {0};
    tools_set_permissions(cfg.permissions);
    g_build_prompts.template = cfg.system_prompt;
    cfg.system_prompt =
        prompt_build(&tools, cfg.system_prompt, &persist, &scratch,
                     &cfg.system_sources, prompt_err, sizeof prompt_err);
    if (!cfg.system_prompt.n) {
        fprintf(stderr, AGENT_NAME ": %s\n", prompt_err);
        return 2;
    }
    g_build_prompts.prompt[cfg.permissions] = cfg.system_prompt;
    g_build_prompts.sources[cfg.permissions] = cfg.system_sources;
    arena_reset(&scratch);
    cfg.plan_prompt =
        prompt_build_plan(&tools, &persist, &scratch, &cfg.plan_sources,
                          prompt_err, sizeof prompt_err);
    if (!cfg.plan_prompt.n) {
        fprintf(stderr, AGENT_NAME ": %s\n", prompt_err);
        return 2;
    }
    arena_reset(&scratch);
    cfg.chat_prompt =
        prompt_build_chat(&tools, &persist, &scratch, &cfg.chat_sources,
                          prompt_err, sizeof prompt_err);
    if (!cfg.chat_prompt.n) {
        fprintf(stderr, AGENT_NAME ": %s\n", prompt_err);
        return 2;
    }
    arena_reset(&scratch);
    tools_set_mode(cfg.mode);

    History hist = {0};
    Arena hist_arena = {0};
    void *hist_mem = arena_alloc(&persist, AGENT_HISTORY_BYTES, 64);
    if (hist_mem) {
        arena_init(&hist_arena, hist_mem, AGENT_HISTORY_BYTES);
        if (history_init(&hist, &hist_arena, AGENT_MAX_HISTORY))
            history_load(&hist, history_path(&persist, &scratch), &scratch);
    }
    arena_reset(&scratch);

    Conv conv;
    if (!conv_init(&conv, &persist, cfg.max_messages)) {
        fprintf(stderr, AGENT_NAME ": cannot reserve %zu conversation slots\n",
                cfg.max_messages);
        return 1;
    }

    if (images) {
        conv_set_media(&conv, &g_media);
        mcp_set_media(&g_media);
    }
    static ConvVersions versions;
    if (versions_init(&versions, &persist)) conv_set_versions(&conv, &versions);

    conv_add(&conv, M_SYSTEM, mode_prompt(&cfg, cfg.mode));
    size_t session_mark = persist.off;

    static Session sess;
    session_init(&sess, &scratch);
    arena_reset(&scratch);
    b8 truncated = false;
    b8 resumed = interactive && cfg.resume_last && !sess.cleared
                 && resume_latest(&sess, &conv, &persist, &scratch, &truncated);
    if (!resumed) session_begin(&sess);

    struct sigaction sa = {0};
    sa.sa_handler = on_sigint;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);

    setvbuf(stdout, NULL, _IONBF, 0);
    g_turn.one_shot = opts.have_prompt;
    ctx_init(&g_ctx);
    ctx_set_window(&g_ctx, cfg.context_window);
    ctx_set_tools(&g_ctx, &tools);
    render_set_verbose(prefs.verbose_tools);
    render_set_side_by_side(prefs.side_by_side);
    md_set_raw(prefs.raw_markdown);
    b8 setup = no_provider(&cfg);
    tui_start(cfg.model, cfg.base_url, !cfg.api_key.p, setup, tools.n,
              prefs.show_ignored, prefs.justify, prefs.status_fields, cfg.mode,
              opts.have_prompt);
    tui_set_permissions(cfg.permissions);
    if (cfg.provider.n) tui_set_provider(cfg.provider);
    show_reasoning(&cfg);
    highlight_init(argv[0]);
    if (resumed) {
        tui_batch_begin();
        render_conv(&conv, &cfg, prefs.show_instructions, &scratch);
        tui_batch_end();
        arena_reset(&scratch);
    } else if (prefs.show_instructions && !opts.have_prompt) {
        render_instructions(&cfg);
    }
    tui_set_commands(g_commands.v,
                     commands_init(cfg.images, cfg.subagents, cfg.mcp));
    tui_set_aliases(k_aliases, ALIAS_N);
    tui_set_history(&hist);
    tui_set_interrupt_flag(&g_got_sigint);

    shell_set_idle(on_idle, NULL);
    shell_set_interrupt_flag(&g_got_sigint);
    shell_set_yield(tui_queued_pending);
    shell_set_timeout(cfg.shell_timeout_ms);
    diff_set_idle(on_idle, NULL);

    mcp_set_idle(on_idle, NULL, tui_input_fd());
    mcp_set_interrupt_flag(&g_got_sigint);

    atexit(jobs_stop);
    atexit(task_workers_stop);
    atexit(mcp_shutdown);
    web_set_idle(on_idle, NULL, tui_input_fd(), &g_got_sigint);
    atexit(web_cache_clear);
    atexit(tui_stop);
    atexit(highlight_close);

    telemetry_init(&scratch, prefs.telemetry);
    static TelHead head;
    head.cfg = &cfg;
    head.tools = &tools;
    telemetry_set_header(telemetry_header, &head);
    atexit(telemetry_close);

    Agent agent = {
        .cfg = &cfg,
        .tools = &tools,
        .conv = &conv,
        .persist = &persist,
        .scratch = &scratch,
        .sess = &sess,
        .mark = session_mark,
        .echo = !opts.have_prompt,
        .show_instructions = prefs.show_instructions,
    };
    tui_set_busy_command(on_busy_command, &agent);
    tools_set_touch(touch_path, &agent);
    tui_set_reflow(reflow_transcript, &agent);
    tui_set_image_arena(&scratch);
    g_task.ag = &agent;
    g_task.focus = AGENT_MAX_TASKS;
    for (size_t i = 0; i < AGENT_MAX_TASKS; i++) task_slot_arm(&g_task.w[i]);
    if (!restart_exe(g_task.exe, sizeof g_task.exe, argv[0]))
        g_task.exe[0] = '\0';
    tui_set_tick(task_tick, NULL);
    if (!render_verbose()) tui_set_find_expand(find_expand, &agent);
    b8 resumed_saved = !resumed || sess.read_only || save_session(&agent);


    if (opts.have_prompt) {
        if (no_provider(&cfg)) {
            Str hint = setup_hint(&cfg, &scratch);
            tui_stop();
            fprintf(stderr,
                    AGENT_NAME ": nothing to talk to; run " AGENT_NAME
                               " without -p, then %.*s\n",
                    (i32)hint.n, hint.p);
            return 1;
        }
        b8 ok = agent_turn(&agent, opts.prompt);
        if (ok) write_final_reply(&conv);
        session_end(&sess);
        tui_stop();
        return ok ? 0 : 1;
    }

    if (tui_is_fullscreen()) tui_set_setup_hint(setup_hint(&cfg, &scratch));
    if (truncated && resumed_saved)
        tui_notice(STR("session truncated: the conversation is full"));
    if (sess.read_only) tui_notice(READ_ONLY_NOTICE);
    if (conf.project_provider_keyless)
        notice_fmt("project provider %.*s gets no API key; /provider trusts it",
                   (i32)cfg.provider.n, cfg.provider.p);


    static char line[AGENT_LINE_BUF];
    char shed[AGENT_MAX_MEDIA_PER_TURN * 16];
    size_t shed_n = 0;
    for (;;) {
        size_t ln = 0;
        if (shed_n) {
            pending_drop_unnamed(&agent, (Str){shed, shed_n});
            composer_restore_pending(&agent);
            shed_n = 0;
        }
        ctx_sync(&g_ctx, &conv);
        todo_sync(&conv, &scratch);
        if (!tui_readline("> ", line, sizeof line, &ln)) break;
        if (ln == 0) {
            g_got_sigint = 0;
            continue;
        }

        size_t lead = media_tags_end((Str){line, ln}, AGENT_MAX_MEDIA_PER_TURN);
        b8 escaped = lead + 2 <= ln && line[lead] == '\\'
                     && (line[lead + 1] == '/' || line[lead + 1] == '!');
        if (escaped) {
            memmove(line + lead, line + lead + 1, ln - lead);
            ln--;
            goto send_message;
        }
        size_t skip = media_tags_end((Str){line, ln}, agent.pending_n);
        if (skip && skip < ln && (line[skip] == '/' || line[skip] == '!')) {
            if (skip <= sizeof shed) {
                memcpy(shed, line, skip);
                shed_n = skip;
            }
            memmove(line, line + skip, ln - skip + 1);
            ln -= skip;
        }
        if (line[0] == '!') {
            run_shell(&agent, (Str){line + 1, ln - 1});
            continue;
        }
        if (!escaped && line[0] == '/') {
            ln = resolve_alias(line, ln, sizeof line);
            telemetry_command((Str){line, ln});
        }
        if (!strcmp(line, "/exit")) break;
        if (!strcmp(line, "/clear")) {
            conv_truncate(&conv, 1);
            task_release(&agent);
            cache_guard_begin(&g_cache);
            agent.pending_n = 0;
            persist.off = session_mark;
            arena_reset(&scratch);
            session_begin(&sess);
            session_set_cleared(&sess, true);

            tui_batch_begin();
            tui_clear();
            ctx_sync(&g_ctx, &conv);
            tui_batch_end();
            continue;
        }
        if (!strcmp(line, "/mode")) {
            agent_set_mode(&agent, mode_after(cfg.mode));
            tui_notice(
                cfg.mode == MODE_PLAN
                    ? STR("plan mode: read-only, and it ends with a plan "
                          "to approve")
                : cfg.mode == MODE_CHAT
                    ? STR("chat mode: the agent talks and searches the web; "
                          "/regen redoes the last reply")
                    : STR("build mode: the agent edits files and runs "
                          "commands"));
            continue;
        }
        if (!strcmp(line, "/reasoning") || !strncmp(line, "/reasoning ", 11)) {
            Str arg = str_trim((Str){line + 10, ln - 10});
            i32 dir = arg.n ? step_direction(arg) : 1;
            if (dir)
                step_reasoning(&agent, dir);
            else
                tui_notice(STR("usage: /reasoning [next|prev]"));
            continue;
        }
        if (!strcmp(line, "/fork")) {
            fork_session(&agent);
            continue;
        }
        if (!strcmp(line, "/compact")) {
            compact_session(&agent);
            continue;
        }
        if (!strcmp(line, "/find")) {
            tui_find_open();
            continue;
        }
        if (!strcmp(line, "/rewind")) {
            rewind_conversation(&agent);
            continue;
        }
        if (!strcmp(line, "/regen")) {
            regenerate_reply(&agent);
            continue;
        }
        if (!strcmp(line, "/version prev")) {
            show_version(&agent, -1);
            continue;
        }
        if (!strcmp(line, "/version next")) {
            show_version(&agent, 1);
            continue;
        }
        if (!strcmp(line, "/copy")) {
            copy_last_reply(&conv);
            continue;
        }
        if (!strcmp(line, "/editor")) {
            edit_draft(&scratch);
            continue;
        }
        if (!strcmp(line, "/edit")) {
            edit_reply(&agent);
            continue;
        }
        if (!strncmp(line, "/attach", 7) && (ln == 7 || line[7] == ' ')) {
            attach_image(&agent, (Str){line + 7, ln - 7}, (Str){shed, shed_n});
            continue;
        }
        if (!strcmp(line, "/export") || !strncmp(line, "/export ", 8)) {
            export_session(&conv, (Str){line + 7, ln - 7});
            continue;
        }
        if (!strcmp(line, "/title") || !strncmp(line, "/title ", 7)) {
            title_command(&agent, (Str){line + 6, ln - 6});
            continue;
        }
        if (!strcmp(line, "/settings")) {
            choose_settings(&agent);
            continue;
        }
        if (!strcmp(line, "/statusline")) {
            choose_statusline(&scratch);
            continue;
        }
        if (!strcmp(line, "/theme")) {
            choose_theme(&scratch);
            continue;
        }
        if (!strcmp(line, "/about")) {
            tui_info(STR("about " AGENT_NAME), k_about, ABOUT_N);
            continue;
        }
        if (!strcmp(line, "/keys")) {
            tui_info(STR("keyboard shortcuts"), g_keys, keys_rows());
            continue;
        }
        if (!strcmp(line, "/todo")) {
            show_todo();
            continue;
        }
        if (!strcmp(line, "/diff")) {
            diff_command(&agent);
            continue;
        }
        if (!strncmp(line, "/mcp", 4) && (ln == 4 || line[4] == ' ')) {
            mcp_command((Str){line + 4, ln - 4}, &scratch);
            continue;
        }
        if (!strcmp(line, "/help")) {
            start_help_session(&agent);
            continue;
        }
        if (!strncmp(line, "/expand ", 8)) {
            expand_block(&agent, strtoul(line + 8, NULL, 10));
            continue;
        }
        if (!strcmp(line, "/task")) {
            task_view_toggle(&agent);
            continue;
        }
        if (!strcmp(line, "/model")) {
            choose_model(&cfg, &scratch);
            continue;
        }
        if (!strncmp(line, "/model ", 7)) {
            Str arg = str_trim((Str){line + 6, ln - 6});
            i32 dir = step_direction(arg);
            if (!arg.n)
                choose_model(&cfg, &scratch);
            else if (dir)
                step_model(&cfg, &scratch, dir);
            else
                tui_notice(STR("usage: /model [next|prev]"));
            continue;
        }
        if (!strcmp(line, "/provider")) {
            manage_providers(&cfg, &persist, &scratch);
            continue;
        }
        if (!strcmp(line, "/resume")) {
            resume_session(&agent);
            continue;
        }
        if (!strcmp(line, "/restart")) {
            restart_agent(argv);
            continue;
        }
        if (!escaped && line[0] == '/') {
            notice_fmt("unknown command: %.*s; type / to see commands", (i32)ln,
                       line);
            continue;
        }
    send_message:
        if (read_only_blocked(&agent)) continue;
        if (no_provider(&cfg)) {
            tui_notice(setup_hint(&cfg, &scratch));
            continue;
        }
        agent_turn_interactive(&agent, (Str){line, ln});
    }

    session_end(&sess);
    tui_stop();
    return 0;
}
