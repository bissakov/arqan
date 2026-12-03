#include "agent.h"

#include <string.h>
#include <stdio.h>
#include <sys/stat.h>

#define ENDPOINT_SECTION STR("providers.")
#define ENDPOINT_ENABLED STR("enabled")

ApiKind api_from_str(Str s) {
    return str_eq(str_trim(s), STR("anthropic")) ? API_ANTHROPIC : API_OPENAI;
}

Str api_name(ApiKind k) {
    return k == API_ANTHROPIC ? STR("anthropic") : STR("openai");
}


b8 endpoint_name_ok(Str name) {
    if (!name.n || name.n > AGENT_MAX_ENDPOINT_NAME) return false;
    for (size_t i = 0; i < name.n; i++) {
        char c = name.p[i];
        b8 ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                || (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!ok) return false;
    }
    return true;
}

static Str endpoint_section(Str name, Arena *a) {
    Buf b;
    buf_init(&b, a, ENDPOINT_SECTION.n + name.n + 1);
    buf_puts(&b, ENDPOINT_SECTION);
    buf_puts(&b, name);
    return buf_ok(&b) ? buf_finish(&b) : (Str){0};
}

static Str endpoint_field(const Settings *s, Str section, Str key, size_t max) {
    Str v = settings_get(s, section, key);
    return v.n <= max ? v : (Str){0};
}

static void endpoint_warn_credential_keys(const Settings *s, Str section,
                                          Str name) {
    const Str keys[3] = {STR("key"), STR("key_source"), STR("key_command")};
    for (size_t i = 0; i < 3; i++) {
        if (!settings_get(s, section, keys[i]).n) continue;
        agent_log(AGENT_LOG_WARN,
                  "ignoring %.*s in the config file for provider %.*s: "
                  "it belongs in the credentials file",
                  (i32)keys[i].n, keys[i].p, (i32)name.n, name.p);
    }
}

static void endpoint_take_enabled(Endpoints *e, size_t at, const Settings *s,
                                  Str section, Str where) {
    Str v = str_trim(settings_get(s, section, ENDPOINT_ENABLED));
    if (!v.n) return;
    if (str_eq(v, STR("true")) || str_eq(v, STR("on"))) {
        e->disabled[at] = false;
    } else if (str_eq(v, STR("false")) || str_eq(v, STR("off"))) {
        e->disabled[at] = true;
    } else {
        agent_log(AGENT_LOG_WARN,
                  "ignoring enabled = %.*s for provider %.*s in %.*s: "
                  "use true or false",
                  (i32)v.n, v.p, (i32)e->name[at].n, e->name[at].p,
                  (i32)where.n, where.p);
    }
}

static void endpoints_collect(Endpoints *e, const Settings *s, Str where,
                              b8 project, Arena *a) {
    Str sections[AGENT_MAX_ENDPOINTS];
    size_t n =
        settings_sections(s, ENDPOINT_SECTION, sections, AGENT_MAX_ENDPOINTS);
    for (size_t i = 0; i < n; i++) {
        Str name = str_trim(str_drop(sections[i], ENDPOINT_SECTION.n));
        if (!endpoint_name_ok(name)) continue;
        size_t known = endpoints_find(e, name);
        if (project && known != ENDPOINT_NONE && !e->from_project[known]) {
            agent_log(AGENT_LOG_WARN,
                      "ignoring [%.*s] in %.*s: a project file may not "
                      "redefine a provider the user configured",
                      (i32)sections[i].n, sections[i].p, (i32)where.n, where.p);
            continue;
        }
        endpoint_warn_credential_keys(s, sections[i], name);
        Str url =
            endpoint_field(s, sections[i], STR("base_url"), AGENT_MAX_URL);
        if (!url.n) {
            if (known != ENDPOINT_NONE)
                endpoint_take_enabled(e, known, s, sections[i], where);
            continue;
        }
        Str model =
            endpoint_field(s, sections[i], STR("model"), AGENT_MAX_MODEL_NAME);
        Str small = endpoint_field(s, sections[i], STR("small_model"),
                                   AGENT_MAX_MODEL_NAME);
        ApiKind api = api_from_str(settings_get(s, sections[i], STR("api")));
        if (!endpoints_put(e, name, url, api, a)) continue;
        size_t at = endpoints_find(e, name);
        if (at == ENDPOINT_NONE) continue;
        e->model[at] = str_dup_opt(a, model);
        e->small_model[at] = str_dup_opt(a, small);
        e->from_project[at] = project;
        endpoint_take_enabled(e, at, s, sections[i], where);
    }
}

size_t endpoints_load(Endpoints *e, Arena *a) {
    memset(e, 0, sizeof *e);
    Str files[AGENT_MAX_CONFIG_FILES + AGENT_MAX_PROJECT_FILES];
    size_t own =
        paths_config_files(AGENT_CONFIG_NAME, a, files, AGENT_MAX_CONFIG_FILES);
    size_t n = own
               + paths_project_files(AGENT_CONFIG_NAME, a, files + own,
                                     AGENT_MAX_PROJECT_FILES);

    for (size_t i = 0; i < n; i++) {
        Settings s;
        if (settings_load(&s, files[i], a))
            endpoints_collect(e, &s, files[i], i >= own, a);
    }
    return e->n;
}

size_t endpoints_find(const Endpoints *e, Str name) {
    for (size_t i = 0; i < e->n; i++)
        if (str_eq(e->name[i], name)) return i;
    return ENDPOINT_NONE;
}

b8 endpoints_put(Endpoints *e, Str name, Str base_url, ApiKind api, Arena *a) {
    if (!endpoint_name_ok(name)) return false;
    if (!base_url.n || base_url.n > AGENT_MAX_URL) return false;
    size_t i = endpoints_find(e, name);
    if (i == ENDPOINT_NONE) {
        if (e->n >= AGENT_MAX_ENDPOINTS) return false;
        i = e->n;
        Str dup = str_dup(a, name);
        if (!dup.p) return false;
        e->name[i] = dup;
        e->model[i] = (Str){0};
        e->small_model[i] = (Str){0};
        e->disabled[i] = false;
        e->n++;
    }
    Str url = str_dup(a, base_url);
    if (!url.p) return false;
    e->base_url[i] = url;
    e->api[i] = api;
    e->from_project[i] = false;
    return true;
}

b8 endpoints_save_one(Str name, Str base_url, ApiKind api, Arena *scratch) {
    size_t mark = scratch->off;
    Str dir = paths_dir(AGENT_DIR_CONFIG, scratch);
    Str path = paths_file(AGENT_DIR_CONFIG, AGENT_CONFIG_NAME, scratch);
    Str section = endpoint_section(name, scratch);
    if (!dir.n || !path.n || !section.n || !paths_ensure_dir(dir)) {
        scratch->off = mark;
        return false;
    }
    Str keys[2] = {STR("base_url"), STR("api")};
    Str vals[2] = {base_url, api_name(api)};
    b8 ok = settings_set(path, section, keys, vals, 2, 0600, scratch);
    scratch->off = mark;
    return ok;
}

b8 endpoints_set_enabled(Str name, b8 on, Arena *scratch) {
    if (!endpoint_name_ok(name)) return false;
    size_t mark = scratch->off;
    Str dir = paths_dir(AGENT_DIR_CONFIG, scratch);
    Str path = paths_file(AGENT_DIR_CONFIG, AGENT_CONFIG_NAME, scratch);
    Str section = endpoint_section(name, scratch);
    b8 ok = dir.n && path.n && section.n && paths_ensure_dir(dir)
            && settings_set_one(path, section, ENDPOINT_ENABLED,
                                on ? (Str){0} : STR("false"), 0600, scratch);
    /* NOTE: a system config file may disable the provider too, and taking
     * the user's line out leaves that one in force. */
    if (ok && on) {
        Endpoints e;
        endpoints_load(&e, scratch);
        size_t i = endpoints_find(&e, name);
        if (i != ENDPOINT_NONE && e.disabled[i])
            ok = settings_set_one(path, section, ENDPOINT_ENABLED, STR("true"),
                                  0600, scratch);
    }
    scratch->off = mark;
    return ok;
}

Str endpoints_small_model(Str name, Arena *scratch) {
    Endpoints e;
    if (!name.n) return (Str){0};
    endpoints_load(&e, scratch);
    size_t i = endpoints_find(&e, name);
    return i == ENDPOINT_NONE ? (Str){0} : e.small_model[i];
}


static b8 creds_open(Settings *s, Arena *a, Str *path_out, char *err,
                     size_t err_cap) {
    s->n = 0;
    Str path = paths_file(AGENT_DIR_STATE, AGENT_CREDENTIALS_NAME, a);
    if (path_out) *path_out = path;
    if (!path.n) return false;
    struct stat st;
    if (stat(path.p, &st) != 0) return true;
    if (st.st_mode & (S_IRWXG | S_IRWXO)) {
        if (err)
            snprintf(err, err_cap,
                     "credentials are readable by others: "
                     "chmod 600 %.*s",
                     (i32)path.n, path.p);
        return false;
    }
    settings_load(s, path, a);
    return true;
}

static SecretSource creds_source(const Settings *s, Str section, Str name,
                                 char *err, size_t err_cap) {
    Str v = settings_get(s, section, STR("key_source"));
    b8 known = true;
    SecretSource src = secret_source_from_str(v, &known);
    if (!known) {
        if (err)
            snprintf(err, err_cap,
                     "provider %.*s names an unknown "
                     "key_source",
                     (i32)name.n, name.p);
        return SECRET_STORED;
    }
    return src;
}

SecretSource endpoints_key_source(Str name, Arena *scratch) {
    Settings s;
    size_t mark = scratch->off;
    SecretSource src = SECRET_STORED;
    Str section = endpoint_section(name, scratch);
    if (section.n && creds_open(&s, scratch, NULL, NULL, 0))
        src = creds_source(&s, section, name, NULL, 0);
    scratch->off = mark;
    return src;
}

Str endpoints_key(const Endpoints *e, size_t i, Arena *out, Arena *scratch,
                  char *err, size_t err_cap) {
    if (!e || i >= e->n || e->from_project[i]) return (Str){0};
    Str name = e->name[i];
    Settings s;
    size_t mark = scratch->off;
    Str key = {0};
    Str section = endpoint_section(name, scratch);
    if (section.n && creds_open(&s, scratch, NULL, err, err_cap)) {
        char src_err[160] = {0};
        SecretSource src =
            creds_source(&s, section, name, src_err, sizeof src_err);
        if (src_err[0]) {
            if (err) snprintf(err, err_cap, "%s", src_err);
        } else if (src == SECRET_STORED) {
            Str v = endpoint_field(&s, section, STR("key"), AGENT_MAX_API_KEY);
            if (v.n) key = str_dup(out, v);
        } else {
            Str cmd = settings_get(&s, section, STR("key_command"));
            key = secret_lookup(src, name, cmd, out, src_err, sizeof src_err);
            if (!key.n && src_err[0] && err)
                snprintf(err, err_cap, "%.*s key store: %s", (i32)name.n,
                         name.p, src_err);
        }
    }
    scratch->off = mark;
    return key;
}

b8 endpoints_set_key(Str name, Str key, SecretSource src, Arena *scratch,
                     char *err, size_t err_cap) {
    if (!name.n || key.n > AGENT_MAX_API_KEY) return false;
    if (src == SECRET_COMMAND) {
        if (err)
            snprintf(err, err_cap,
                     "a key_command provider is filled in "
                     "with its own tool");
        return false;
    }
    size_t mark = scratch->off;
    Settings s;
    Str path = {0};
    Str section = endpoint_section(name, scratch);
    Str dir = paths_dir(AGENT_DIR_STATE, scratch);
    b8 ok = section.n && creds_open(&s, scratch, &path, err, err_cap) && path.n
            && dir.n && paths_ensure_dir(dir);


    if (ok) {
        SecretSource old = creds_source(&s, section, name, NULL, 0);
        if (secret_source_external(old) && (old != src || !key.n))
            secret_erase(old, name, NULL, 0);
        if (secret_source_external(src) && key.n)
            ok = secret_store(src, name, key, err, err_cap);
    }
    Str keys[2] = {STR("key"), STR("key_source")};
    Str vals[2] = {secret_source_external(src) ? (Str){0} : key,
                   secret_source_external(src) ? secret_source_name(src)
                                               : (Str){0}};
    ok = ok && settings_set(path, section, keys, vals, 2, 0600, scratch);
    scratch->off = mark;
    return ok;
}

b8 endpoints_delete(Str name, Arena *scratch, char *err, size_t err_cap) {
    if (!endpoint_name_ok(name)) return false;
    size_t mark = scratch->off;
    Settings credentials;
    Str credential_path = {0};
    Str config_path = paths_file(AGENT_DIR_CONFIG, AGENT_CONFIG_NAME, scratch);
    Str section = endpoint_section(name, scratch);
    if (!config_path.n || !section.n
        || !creds_open(&credentials, scratch, &credential_path, err, err_cap)) {
        scratch->off = mark;
        return false;
    }

    char store_err[160] = {0};
    SecretSource src = creds_source(&credentials, section, name, NULL, 0);
    b8 erased = !secret_source_external(src)
                || secret_erase(src, name, store_err, sizeof store_err);
    b8 cleared = settings_remove_section(credential_path, section, scratch);
    b8 profiles_removed = model_profiles_delete(name, scratch);
    b8 removed = settings_remove_section(config_path, section, scratch);

    if (!erased)
        snprintf(err, err_cap, "the key is still in its store: %s", store_err);
    else if (!cleared)
        snprintf(err, err_cap, "the key could not be removed from %.*s",
                 (i32)credential_path.n, credential_path.p);
    else if (!profiles_removed || !removed)
        snprintf(err, err_cap,
                 "the key is gone, but its settings could not "
                 "be removed from %.*s",
                 (i32)config_path.n, config_path.p);
    scratch->off = mark;
    return erased && cleared && profiles_removed && removed;
}
