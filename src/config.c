#include "agent.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef enum { CV_STR, CV_NUM, CV_BOOL, CV_ENUM, CV_CENTI } ConfType;

typedef struct {
    const char *name;
    const char *dflt;
    const char *options;
    ConfType type;
    i64 lo, hi;
    size_t max_len;
    b8 project;
} ConfSpec;

#define CONF_TEXT2(x) #x
#define CONF_TEXT(x)  CONF_TEXT2(x)
_Static_assert(AGENT_STATUS_FIELDS == 12, "the status_fields default is 4095");

static const ConfSpec k_conf[CONF_N] = {

    [CONF_PROVIDER] = {"provider", "", NULL, CV_STR, 0, 0,
                       AGENT_MAX_ENDPOINT_NAME, true},
    [CONF_BASE_URL] = {"base_url", "", NULL, CV_STR, 0, 0, AGENT_MAX_URL,
                       false},
    [CONF_MODEL] = {"model", "", NULL, CV_STR, 0, 0, AGENT_MAX_MODEL_NAME,
                    true},
    [CONF_API] = {"api", "openai", "openai,anthropic", CV_ENUM, 0, 0, 0, false},
    [CONF_API_KEY] = {"api_key", "", NULL, CV_STR, 0, 0, AGENT_MAX_API_KEY,
                      false},
    [CONF_MAX_TOKENS] = {"max_tokens", CONF_TEXT(AGENT_MAX_TOKENS), NULL,
                         CV_NUM, 1, 1 << 20, 0, true},
    [CONF_MAX_MESSAGES] = {"max_messages", CONF_TEXT(AGENT_MAX_MESSAGES), NULL,
                           CV_NUM, 8, 1 << 20, 0, true},
    [CONF_TEMPERATURE] = {"temperature", "", NULL, CV_CENTI, 0, 200, 0, true},
    [CONF_STREAM] = {"stream", "true", NULL, CV_BOOL, 0, 0, 0, true},
    [CONF_MODE] = {"mode", "build", "build,plan,chat", CV_ENUM, 0, 0, 0, true},
    [CONF_PERMISSIONS] = {"permissions", "ask", "ask,free", CV_ENUM, 0, 0, 0,
                          false},
    [CONF_RETRIES] = {"retries", CONF_TEXT(AGENT_RETRIES), NULL, CV_NUM, 0, 16,
                      0, true},
    [CONF_RETRY_DELAY_MS] = {"retry_delay_ms", CONF_TEXT(AGENT_RETRY_DELAY_MS),
                             NULL, CV_NUM, 0, AGENT_MAX_RETRY_DELAY_MS, 0,
                             true},
    [CONF_STREAM_TIMEOUT_MS] = {"stream_timeout_ms",
                                CONF_TEXT(AGENT_STREAM_TIMEOUT_MS), NULL,
                                CV_NUM, 0, AGENT_MAX_STREAM_TIMEOUT_MS, 0,
                                false},
    [CONF_DISABLE_TOOLS] = {"disable_tools", "", NULL, CV_STR, 0, 0,
                            AGENT_MAX_TOOL_LIST, true},
    [CONF_VERBOSE_TOOLS] = {"verbose_tools", "false", NULL, CV_BOOL, 0, 0, 0,
                            true},
    [CONF_RAW_MARKDOWN] = {"raw_markdown", "false", NULL, CV_BOOL, 0, 0, 0,
                           true},
    [CONF_SHOW_IGNORED] = {"show_ignored", "false", NULL, CV_BOOL, 0, 0, 0,
                           true},
    [CONF_SHOW_INSTRUCTIONS] = {"show_instructions", "false", NULL, CV_BOOL, 0,
                                0, 0, true},
    [CONF_WRAP] = {"wrap", "word", "word,justified", CV_ENUM, 0, 0, 0, true},
    [CONF_DIFF_LAYOUT] = {"diff_layout", "unified", "unified,side-by-side",
                          CV_ENUM, 0, 0, 0, true},
    [CONF_STATUS_FIELDS] = {"status_fields", "4095", NULL, CV_NUM, 0, 4095, 0,
                            true},
    [CONF_THEME] = {"theme", "dark", NULL, CV_STR, 0, 0, AGENT_MAX_THEME_NAME,
                    true},

    [CONF_TELEMETRY] = {"telemetry", "false", NULL, CV_BOOL, 0, 0, 0, false},
    [CONF_NOTIFY] = {"notify", "osc9", "off,bel,osc9,both", CV_ENUM, 0, 0, 0,
                     true},
    [CONF_NOTIFY_COMMAND] = {"notify_command", "", NULL, CV_STR, 0, 0,
                             AGENT_MAX_NOTIFY_CMD, false},

    [CONF_NOTIFY_MIN_MS] = {"notify_min_ms", "10000", NULL, CV_NUM, 0,
                            24 * 60 * 60 * 1000, 0, true},

    [CONF_SEARCH_BACKEND] = {"search_backend", "auto",
                             "auto,ddg,brave,bing,brave_api,google,searxng",
                             CV_ENUM, 0, 0, 0, true},
    [CONF_SEARCH_ENDPOINT] = {"search_endpoint", "", NULL, CV_STR, 0, 0,
                              AGENT_MAX_URL, false},
    [CONF_SEARCH_API_KEY] = {"search_api_key", "", NULL, CV_STR, 0, 0,
                             AGENT_MAX_API_KEY, false},
    [CONF_SEARCH_ENGINE_ID] = {"search_engine_id", "", NULL, CV_STR, 0, 0,
                               AGENT_MAX_ENDPOINT_NAME, false},

    [CONF_SMALL_MODEL] = {"small_model", "", NULL, CV_STR, 0, 0,
                          AGENT_MAX_MODEL_NAME, true},

    [CONF_SMALL_PROVIDER] = {"small_provider", "", NULL, CV_STR, 0, 0,
                             AGENT_MAX_ENDPOINT_NAME, false},

    [CONF_AUTO_TITLE] = {"auto_title", "true", NULL, CV_BOOL, 0, 0, 0, true},
    [CONF_ASK_TIMEOUT_MS] = {"ask_timeout_ms", CONF_TEXT(AGENT_ASK_TIMEOUT_MS),
                             NULL, CV_NUM, 0, 24 * 60 * 60 * 1000, 0, false},
    [CONF_ASK_TIMEOUT_NOTE] = {"ask_timeout_note", "true", NULL, CV_BOOL, 0, 0,
                               0, false},
    [CONF_SHELL_TIMEOUT_MS] = {"shell_timeout_ms",
                               CONF_TEXT(AGENT_SHELL_TIMEOUT_MS), NULL, CV_NUM,
                               0, AGENT_JOB_WAIT_MAX_MS, 0, false},
    [CONF_IMAGES] = {"images", "auto", "auto,off", CV_ENUM, 0, 0, 0, false},
    [CONF_IMAGE_BUDGET_MB] = {"image_budget_mb",
                              CONF_TEXT(AGENT_IMAGE_BUDGET_MB), NULL, CV_NUM,
                              AGENT_MIN_IMAGE_BUDGET_MB,
                              AGENT_MAX_IMAGE_BUDGET_MB, 0, true},
    [CONF_RESUME_LAST] = {"resume_last", "false", NULL, CV_BOOL, 0, 0, 0, true},
    [CONF_COMPACT] = {"compact", "auto", "off,manual,auto", CV_ENUM, 0, 0, 0,
                      true},
    [CONF_COMPACT_AT] = {"compact_at", CONF_TEXT(AGENT_COMPACT_AT), NULL,
                         CV_NUM, 50, 95, 0, true},
    [CONF_ELIDE_AT] = {"elide_at", CONF_TEXT(AGENT_ELIDE_AT), NULL, CV_NUM,
                       AGENT_ELIDE_AT_MIN, AGENT_ELIDE_AT_MAX, 0, true},
    [CONF_COMPACT_MODEL] = {"compact_model", "main", "main,small", CV_ENUM, 0,
                            0, 0, true},
    [CONF_CACHE_GUARD] = {"cache_guard", "stop", "stop,warn,off", CV_ENUM, 0, 0,
                          0, false},
    [CONF_SUBAGENTS] = {"subagents", "true", NULL, CV_BOOL, 0, 0, 0, true},
    [CONF_SUBAGENT_MODEL] = {"subagent_model", "main", "main,small", CV_ENUM, 0,
                             0, 0, true},
    [CONF_SUBAGENT_TASKS] = {"subagent_tasks", CONF_TEXT(AGENT_TASK_LIMIT),
                             NULL, CV_NUM, 1, AGENT_MAX_TASKS, 0, false},
    [CONF_SUBAGENT_SLICE_MS] = {"subagent_slice_ms",
                                CONF_TEXT(AGENT_TASK_SLICE_MS), NULL, CV_NUM, 0,
                                AGENT_JOB_WAIT_MAX_MS, 0, false},
    [CONF_MCP] = {"mcp", "false", NULL, CV_BOOL, 0, 0, 0, false},
    [CONF_MCP_TIMEOUT_MS] = {"mcp_timeout_ms", CONF_TEXT(AGENT_MCP_TIMEOUT_MS),
                             NULL, CV_NUM, 0, AGENT_JOB_WAIT_MAX_MS, 0, false},
};

Str conf_key_name(ConfKey k) {
    return k < CONF_N ? str_c(k_conf[k].name) : (Str){0};
}


static b8 conf_bool_value(Str v, b8 *out) {
    if (str_eq(v, STR("true")) || str_eq(v, STR("on"))) {
        *out = true;
        return true;
    }
    if (str_eq(v, STR("false")) || str_eq(v, STR("off"))) {
        *out = false;
        return true;
    }
    return false;
}

static b8 conf_option_has(const char *options, Str v) {
    Str all = str_c(options);
    size_t start = 0;
    for (size_t i = 0; i <= all.n; i++) {
        if (i != all.n && all.p[i] != ',') continue;
        if (str_eq(str_trim((Str){all.p + start, i - start}), v)) return true;
        start = i + 1;
    }
    return false;
}

static b8 conf_centi_value(Str v, i64 *out) {
    size_t i = 0;
    i64 whole = 0;
    while (i < v.n && v.p[i] >= '0' && v.p[i] <= '9' && i < 4)
        whole = whole * 10 + (v.p[i++] - '0');
    if (!i) return false;
    i64 frac = 0;
    if (i < v.n && v.p[i] == '.') {
        size_t digits = 0;
        for (i++; i < v.n && v.p[i] >= '0' && v.p[i] <= '9'; i++) {
            if (++digits > 2) return false;
            frac += (v.p[i] - '0') * (digits == 1 ? 10 : 1);
        }
        if (!digits) return false;
    }
    if (i != v.n) return false;
    *out = whole * 100 + frac;
    return true;
}

b8 conf_value_ok(ConfKey k, Str val) {
    if (k >= CONF_N) return false;
    const ConfSpec *sp = &k_conf[k];
    switch (sp->type) {
        case CV_STR: return val.n <= sp->max_len;
        case CV_ENUM: return conf_option_has(sp->options, val);
        case CV_BOOL: {
            b8 b;
            return conf_bool_value(val, &b);
        }
        case CV_NUM: {
            b8 ok = false;
            i64 n = str_int(val, &ok);
            return ok && n >= sp->lo && n <= sp->hi;
        }
        case CV_CENTI: {
            i64 n = 0;
            return !val.n
                   || (conf_centi_value(val, &n) && n >= sp->lo && n <= sp->hi);
        }
    }
    return false;
}

Str conf_str(const Conf *c, ConfKey k) {
    return k < CONF_N ? c->val[k] : (Str){0};
}

i64 conf_num(const Conf *c, ConfKey k) {
    b8 ok = false;
    i64 n = str_int(conf_str(c, k), &ok);
    return ok ? n : 0;
}

b8 conf_bool(const Conf *c, ConfKey k) {
    b8 out = false;
    conf_bool_value(conf_str(c, k), &out);
    return out;
}

static i64 conf_centi(const Conf *c, ConfKey k) {
    i64 n = 0;
    return conf_centi_value(conf_str(c, k), &n) ? n : -1;
}


static void conf_take(Conf *c, ConfKey k, Str v, ConfOrigin o, Str where,
                      Arena *persist) {
    const ConfSpec *sp = &k_conf[k];
    if (o == CONF_FROM_PROJECT && !sp->project) {
        agent_log(AGENT_LOG_WARN,
                  "ignoring %s in %.*s: a project file may not "
                  "set it",
                  sp->name, (i32)where.n, where.p);
        return;
    }
    if (!conf_value_ok(k, v)) {
        agent_log(AGENT_LOG_WARN,
                  "ignoring %s in %.*s: %.*s is not a value it "
                  "takes",
                  sp->name, (i32)where.n, where.p, (i32)v.n, v.p);
        return;
    }
    if (c->origin[k] > o) return;
    /* NOTE: a project that sets its mode keeps it; the mode remembered from
     * another directory does not apply there. */
    if (k == CONF_MODE && o == CONF_FROM_STATE
        && c->origin[k] == CONF_FROM_PROJECT)
        return;
    Str dup = str_dup_opt(persist, v);
    if (v.n && !dup.p) return;
    c->val[k] = dup;
    c->origin[k] = (u8)o;
}


static void conf_apply_settings(Conf *c, const Settings *s, ConfOrigin o,
                                Str where, Arena *persist) {
    for (size_t i = 0; i < s->n; i++) {
        if (s->section[i].n) continue;
        ConfKey k = CONF_N;
        for (ConfKey j = 0; j < CONF_N; j++)
            if (str_eq(s->key[i], str_c(k_conf[j].name))) {
                k = j;
                break;
            }
        if (k == CONF_N) {
            if (o != CONF_FROM_STATE)
                agent_log(AGENT_LOG_WARN, "unknown setting %.*s in %.*s",
                          (i32)s->key[i].n, s->key[i].p, (i32)where.n, where.p);
            continue;
        }
        conf_take(c, k, s->val[i], o, where, persist);
    }
}

static void conf_apply_file(Conf *c, Str path, ConfOrigin o, Arena *persist,
                            Arena *scratch) {
    size_t mark = scratch->off;
    Settings s;
    if (settings_load(&s, path, scratch))
        conf_apply_settings(c, &s, o, path, persist);
    scratch->off = mark;
}


static void conf_apply_env(Conf *c, Arena *persist) {
    for (ConfKey k = 0; k < CONF_N; k++) {
        char name[64] = AGENT_ENV_PREFIX;
        size_t n = sizeof(AGENT_ENV_PREFIX) - 1, len = strlen(k_conf[k].name);
        if (len + n >= sizeof name) continue;
        for (size_t i = 0; i < len; i++) {
            char ch = k_conf[k].name[i];
            name[n++] = ch >= 'a' && ch <= 'z' ? (char)(ch - 'a' + 'A') : ch;
        }
        name[n] = '\0';
        const char *v = getenv(name);
        if (!v || !*v) continue;
        conf_take(c, k, str_c(v), CONF_FROM_ENV, STR("the environment"),
                  persist);
    }
}

static void conf_apply_endpoint(Conf *c, Arena *persist, Arena *scratch) {
    Str name = conf_str(c, CONF_PROVIDER);
    if (!name.n) return;
    size_t mark = scratch->off;
    Endpoints e;
    endpoints_load(&e, scratch);
    size_t i = endpoints_find(&e, name);
    if (i == ENDPOINT_NONE) {
        agent_log(AGENT_LOG_WARN, "no provider named %.*s is configured",
                  (i32)name.n, name.p);
        c->val[CONF_PROVIDER] = (Str){0};
        scratch->off = mark;
        return;
    }
    Str where = STR("the provider's settings");
    conf_take(c, CONF_BASE_URL, e.base_url[i], CONF_FROM_ENDPOINT, where,
              persist);
    conf_take(c, CONF_API, api_name(e.api[i]), CONF_FROM_ENDPOINT, where,
              persist);

    if (e.model[i].n && c->origin[CONF_MODEL] == CONF_FROM_DEFAULT)
        conf_take(c, CONF_MODEL, e.model[i], CONF_FROM_ENDPOINT, where,
                  persist);

    if (e.small_model[i].n && c->origin[CONF_SMALL_MODEL] < CONF_FROM_STATE)
        conf_take(c, CONF_SMALL_MODEL, e.small_model[i], CONF_FROM_ENDPOINT,
                  where, persist);

    model_profile_load(&c->model_profile, name, conf_str(c, CONF_MODEL),
                       persist, scratch);

    if (e.from_project[i]) {
        c->val[CONF_API_KEY] = (Str){0};
        c->project_provider_keyless = true;
        agent_log(AGENT_LOG_WARN,
                  "provider %.*s comes from a project file, so it gets no API "
                  "key; add it with /provider to trust it",
                  (i32)name.n, name.p);
        scratch->off = mark;
        return;
    }
    char err[AGENT_MAX_PATH + 96] = {0};
    Str key = endpoints_key(&e, i, persist, scratch, err, sizeof err);
    scratch->off = mark;
    if (err[0]) agent_log(AGENT_LOG_WARN, "%s", err);
    if (key.n)
        conf_take(c, CONF_API_KEY, key, CONF_FROM_ENDPOINT, where, persist);
}

void conf_resolve(Conf *c, Arena *persist, Arena *scratch) {
    memset(c, 0, sizeof *c);
    for (ConfKey k = 0; k < CONF_N; k++)
        conf_take(c, k, str_c(k_conf[k].dflt), CONF_FROM_DEFAULT,
                  STR("the defaults"), persist);

    size_t mark = scratch->off;
    Str user = paths_file(AGENT_DIR_CONFIG, AGENT_CONFIG_NAME, scratch);
    Str files[AGENT_MAX_CONFIG_FILES];
    size_t n = paths_config_files(AGENT_CONFIG_NAME, scratch, files,
                                  AGENT_MAX_CONFIG_FILES);
    for (size_t i = 0; i < n; i++)
        conf_apply_file(c, files[i],
                        str_eq(files[i], user) ? CONF_FROM_USER
                                               : CONF_FROM_SYSTEM,
                        persist, scratch);

    Str project[AGENT_MAX_PROJECT_FILES];
    n = paths_project_files(AGENT_CONFIG_NAME, scratch, project,
                            AGENT_MAX_PROJECT_FILES);
    for (size_t i = 0; i < n; i++)
        conf_apply_file(c, project[i], CONF_FROM_PROJECT, persist, scratch);

    Str state = paths_file(AGENT_DIR_STATE, AGENT_STATE_NAME, scratch);
    if (state.n) conf_apply_file(c, state, CONF_FROM_STATE, persist, scratch);
    scratch->off = mark;

    conf_apply_env(c, persist);
    conf_apply_endpoint(c, persist, scratch);
}

b8 conf_remember(ConfKey k, Str val, Arena *scratch) {
    if (k >= CONF_N || !conf_value_ok(k, val)) return false;
    return state_set(conf_key_name(k), val, scratch);
}

b8 conf_remember_pair(ConfKey a, Str va, ConfKey b, Str vb, Arena *scratch) {
    if (a >= CONF_N || b >= CONF_N) return false;
    if (!conf_value_ok(a, va) || !conf_value_ok(b, vb)) return false;
    Str keys[2] = {conf_key_name(a), conf_key_name(b)};
    Str vals[2] = {va, vb};
    return state_set_many(keys, vals, 2, scratch);
}

b8 conf_remember_bool(ConfKey k, b8 on, Arena *scratch) {
    return conf_remember(k, on ? STR("true") : STR("false"), scratch);
}

void ui_prefs_load(UiPrefs *p, const Conf *conf) {
    memset(p, 0, sizeof *p);
    p->verbose_tools = conf_bool(conf, CONF_VERBOSE_TOOLS);
    p->raw_markdown = conf_bool(conf, CONF_RAW_MARKDOWN);
    p->show_ignored = conf_bool(conf, CONF_SHOW_IGNORED);
    p->show_instructions = conf_bool(conf, CONF_SHOW_INSTRUCTIONS);
    p->telemetry = conf_bool(conf, CONF_TELEMETRY);
    p->justify = str_eq(conf_str(conf, CONF_WRAP), STR("justified"));
    p->side_by_side =
        str_eq(conf_str(conf, CONF_DIFF_LAYOUT), STR("side-by-side"));
    p->status_fields = (u64)conf_num(conf, CONF_STATUS_FIELDS);
    p->theme = conf_str(conf, CONF_THEME);
}


b8 config_remember_model(Str provider, Str model, Arena *scratch) {
    return conf_remember_pair(CONF_PROVIDER, provider, CONF_MODEL, model,
                              scratch);
}

static Str config_owned(char *dst, size_t cap, Str src) {
    if (src.n >= cap) return (Str){0};
    if (src.n) memmove(dst, src.p, src.n);
    dst[src.n] = '\0';
    return (Str){dst, src.n};
}

b8 config_set_model(Config *c, Str model) {
    if (!model.n || model.n > AGENT_MAX_MODEL_NAME) return false;
    Str saved = config_owned(c->owned_model, sizeof c->owned_model, model);
    if (!saved.p) return false;
    c->model = saved;
    c->model_set = true;
    return true;
}

b8 config_set_small_model(Config *c, Str model, Str provider) {
    if (model.n > AGENT_MAX_MODEL_NAME || provider.n > AGENT_MAX_ENDPOINT_NAME)
        return false;
    Str saved =
        config_owned(c->owned_small_model, sizeof c->owned_small_model, model);
    Str owner = config_owned(c->owned_small_provider,
                             sizeof c->owned_small_provider, provider);
    if (!saved.p || !owner.p) return false;
    c->small_model = model.n ? saved : (Str){0};
    c->small_provider = model.n && provider.n ? owner : (Str){0};
    return true;
}

b8 config_set_connection(Config *c, Str name, Str base_url, ApiKind api,
                         Str key) {
    if (name.n > AGENT_MAX_ENDPOINT_NAME || !base_url.n
        || base_url.n > AGENT_MAX_URL || key.n > AGENT_MAX_API_KEY)
        return false;
    Str saved_name =
        config_owned(c->owned_provider, sizeof c->owned_provider, name);
    Str saved_url =
        config_owned(c->owned_base_url, sizeof c->owned_base_url, base_url);
    Str saved_key =
        config_owned(c->owned_api_key, sizeof c->owned_api_key, key);
    if (!saved_name.p || !saved_url.p || !saved_key.p) return false;

    c->provider = name.n ? saved_name : (Str){0};
    c->base_url = saved_url;
    c->base_url_set = true;
    c->api = api;
    c->api_key = key.n ? saved_key : (Str){0};
    return true;
}

b8 config_set_endpoint(Config *c, Str name, Str base_url, Str model,
                       ApiKind api, Str key) {
    if (!name.n || model.n > AGENT_MAX_MODEL_NAME) return false;
    if (!config_set_connection(c, name, base_url, api, key)) return false;
    return !model.n || config_set_model(c, model);
}

static u32 elide_below_compact(u32 elide_at, u32 compact_at) {
    if (elide_at < compact_at) return elide_at;
    agent_log(AGENT_LOG_WARN,
              "ignoring elide_at %u: it must be below compact_at %u", elide_at,
              compact_at);
    return 0;
}

static void config_take_model_elide(Config *c, u32 elide_at) {
    c->model_elide_at =
        c->elide_from_env ? 0 : elide_below_compact(elide_at, c->compact_at);
}

b8 config_set_model_profile(Config *c, const ModelProfile *p) {
    if (!c || !p || p->reasoning_efforts.n > AGENT_MAX_REASONING_LIST
        || p->reasoning_effort.n > AGENT_MAX_REASONING_LIST
        || p->reasoning_template.n > AGENT_MAX_REASONING_TEMPLATE
        || p->context_window > AGENT_MAX_CONTEXT_WINDOW)
        return false;
    Str efforts =
        config_owned(c->owned_reasoning_efforts,
                     sizeof c->owned_reasoning_efforts, p->reasoning_efforts);
    Str effort =
        config_owned(c->owned_reasoning_effort,
                     sizeof c->owned_reasoning_effort, p->reasoning_effort);
    Str templ =
        config_owned(c->owned_reasoning_template,
                     sizeof c->owned_reasoning_template, p->reasoning_template);
    if (!efforts.p || !effort.p || !templ.p) return false;
    c->reasoning_efforts = p->reasoning_efforts.n ? efforts : (Str){0};
    c->reasoning_effort = p->reasoning_effort.n ? effort : (Str){0};
    c->reasoning_template = p->reasoning_template.n ? templ : (Str){0};
    c->context_window = p->context_window;
    config_take_model_elide(c, p->elide_at);
    return true;
}

u32 config_elide_at(const Config *c) {
    return c->model_elide_at ? c->model_elide_at : c->elide_at;
}

b8 config_set_reasoning(Config *c, Str effort) {
    Str saved = config_owned(c->owned_reasoning_effort,
                             sizeof c->owned_reasoning_effort, effort);
    if (!saved.p) return false;
    c->reasoning_effort = effort.n ? saved : (Str){0};
    return true;
}

b8 config_load(Config *c, const Conf *conf, Arena *persist) {
    memset(c, 0, sizeof *c);

    c->provider = conf_str(conf, CONF_PROVIDER);
    c->base_url = conf_str(conf, CONF_BASE_URL);
    c->base_url_set = c->base_url.n != 0;
    c->model = conf_str(conf, CONF_MODEL);
    c->model_set = c->model.n != 0;
    c->small_model = conf_str(conf, CONF_SMALL_MODEL);

    c->small_provider =
        c->small_model.n ? conf_str(conf, CONF_SMALL_PROVIDER) : (Str){0};
    c->api_key = conf_str(conf, CONF_API_KEY);
    c->api = str_eq(conf_str(conf, CONF_API), STR("anthropic")) ? API_ANTHROPIC
                                                                : API_OPENAI;
    Str mode = conf_str(conf, CONF_MODE);
    c->mode = str_eq(mode, STR("plan"))   ? MODE_PLAN
              : str_eq(mode, STR("chat")) ? MODE_CHAT
                                          : MODE_BUILD;
    c->mode_from_project = conf->origin[CONF_MODE] == CONF_FROM_PROJECT;
    c->permissions = str_eq(conf_str(conf, CONF_PERMISSIONS), STR("free"))
                         ? PERMISSION_FREE
                         : PERMISSION_ASK;
    c->stream = conf_bool(conf, CONF_STREAM);
    c->max_tokens = (i32)conf_num(conf, CONF_MAX_TOKENS);
    c->temperature_centi = (i32)conf_centi(conf, CONF_TEMPERATURE);
    c->max_messages = (size_t)conf_num(conf, CONF_MAX_MESSAGES);
    c->retries = (i32)conf_num(conf, CONF_RETRIES);
    c->retry_delay_ms = (i32)conf_num(conf, CONF_RETRY_DELAY_MS);
    c->stream_timeout_ms = (i32)conf_num(conf, CONF_STREAM_TIMEOUT_MS);
    c->auto_title = conf_bool(conf, CONF_AUTO_TITLE);
    c->ask_timeout_ms = (i32)conf_num(conf, CONF_ASK_TIMEOUT_MS);
    c->ask_timeout_note = conf_bool(conf, CONF_ASK_TIMEOUT_NOTE);
    c->shell_timeout_ms = (i32)conf_num(conf, CONF_SHELL_TIMEOUT_MS);
    c->images = !str_eq(conf_str(conf, CONF_IMAGES), STR("off"));
    c->image_budget = (size_t)conf_num(conf, CONF_IMAGE_BUDGET_MB) << 20;
    c->resume_last = conf_bool(conf, CONF_RESUME_LAST);
    Str compact = conf_str(conf, CONF_COMPACT);
    c->compact = str_eq(compact, STR("off"))      ? COMPACT_OFF
                 : str_eq(compact, STR("manual")) ? COMPACT_MANUAL
                                                  : COMPACT_AUTO;
    c->compact_at = (u32)conf_num(conf, CONF_COMPACT_AT);
    c->elide_at =
        elide_below_compact((u32)conf_num(conf, CONF_ELIDE_AT), c->compact_at);
    c->elide_from_env =
        c->elide_at && conf->origin[CONF_ELIDE_AT] == CONF_FROM_ENV;
    c->compact_small = str_eq(conf_str(conf, CONF_COMPACT_MODEL), STR("small"));
    c->subagents = conf_bool(conf, CONF_SUBAGENTS);
    c->subagent_small =
        str_eq(conf_str(conf, CONF_SUBAGENT_MODEL), STR("small"));
    c->subagent_tasks = (i32)conf_num(conf, CONF_SUBAGENT_TASKS);
    c->subagent_slice_ms = (i32)conf_num(conf, CONF_SUBAGENT_SLICE_MS);
    c->mcp = conf_bool(conf, CONF_MCP);
    c->mcp_timeout_ms = (i32)conf_num(conf, CONF_MCP_TIMEOUT_MS);
    Str guard = conf_str(conf, CONF_CACHE_GUARD);
    c->cache_guard = str_eq(guard, STR("off"))    ? CACHE_GUARD_OFF
                     : str_eq(guard, STR("warn")) ? CACHE_GUARD_WARN
                                                  : CACHE_GUARD_STOP;


    Str tools = conf_str(conf, CONF_DISABLE_TOOLS);
    c->disable_tools = str_eq(tools, STR("none")) ? (Str){0} : tools;

    c->reasoning_efforts = conf->model_profile.reasoning_efforts;
    c->reasoning_effort = conf->model_profile.reasoning_effort;
    c->reasoning_template = conf->model_profile.reasoning_template;
    c->context_window = conf->model_profile.context_window;
    config_take_model_elide(c, conf->model_profile.elide_at);

    const char *sys = getenv(AGENT_ENV_PREFIX "SYSTEM_PROMPT");
    if (sys && *sys) c->system_prompt = str_dup(persist, str_c(sys));

    if (!c->base_url.n)
        c->base_url = c->api == API_ANTHROPIC
                          ? str_c("https://api.anthropic.com/v1")
                          : str_c("https://api.openai.com/v1");
    if (!c->model.n)
        c->model = c->api == API_ANTHROPIC ? str_c("claude-opus-5")
                                           : str_c("gpt-5.6-sol");
    return true;
}
