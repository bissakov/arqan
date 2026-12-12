/* Versions of the last reply, kept in Chat mode: the rows of each one stored
 * back to back, and the one shown copied into the live conversation. The
 * reply versions section of agent.h describes the model.
 */
#include "agent.h"

#include <string.h>

b8 versions_init(ConvVersions *v, Arena *persist) {
    v->set = (VersionSet){0};
    return conv_init(&v->rows, persist, AGENT_MAX_VERSION_ROWS);
}

void conv_set_versions(Conv *c, ConvVersions *v) {
    c->versions = v;
}

size_t versions_total(const Conv *c) {
    if (!c->versions) return 0;
    const VersionSet *s = &c->versions->set;
    return s->n + (s->generating ? 1u : 0u);
}

b8 versions_generating(const Conv *c) {
    return c->versions && c->versions->set.generating;
}

b8 versions_kept_at(const Conv *c, size_t at) {
    return versions_total(c) && c->versions->set.at == at;
}

void versions_drop(Conv *c) {
    if (!c->versions) return;
    c->versions->set = (VersionSet){0};
    c->versions->rows.n = 0;
}

size_t versions_run_start(const Conv *c) {
    for (size_t i = c->n; i-- > 0;)
        if (c->role[i] == M_USER && !conv_is_shell(c, i) && !conv_is_note(c, i))
            return i + 1;
    return CONV_NONE;
}

b8 versions_mark_cut(Conv *c, size_t at) {
    if (!c->versions || at == CONV_NONE || at > c->n) return false;
    versions_drop(c);
    c->versions->set.at = at;
    c->versions->set.cut = true;
    return true;
}

static b8 rows_copy(Conv *dst, const Conv *src, size_t from, size_t count) {
    if (from > src->n || count > src->n - from || dst->n > dst->cap
        || count > dst->cap - dst->n)
        return false;
    size_t at = dst->n;
#define ROWS_COPY(field) \
    memcpy(&dst->field[at], &src->field[from], count * sizeof *dst->field)
    ROWS_COPY(role);
    ROWS_COPY(text);
    ROWS_COPY(anthropic_thinking);
    ROWS_COPY(tool_name);
    ROWS_COPY(tool_call_id);
    ROWS_COPY(shell_out);
    ROWS_COPY(has_tool_call);
    ROWS_COPY(args_object);
    ROWS_COPY(ms);
    ROWS_COPY(sent_at);
#undef ROWS_COPY
    memset(&dst->expanded[at], 0, count * sizeof *dst->expanded);
    memset(&dst->media_off[at], 0, count * sizeof *dst->media_off);
    memset(&dst->media_n[at], 0, count * sizeof *dst->media_n);
    dst->n += count;
    return true;
}

static size_t row_bytes(const Conv *c, size_t i) {
    return c->text[i].n + c->anthropic_thinking[i].n + c->tool_name[i].n
           + c->tool_call_id[i].n + c->shell_out[i].n;
}

static VersionStatus versions_store(Conv *c, size_t k, b8 interrupted) {
    ConvVersions *v = c->versions;
    VersionSet *s = &v->set;
    if (k >= AGENT_MAX_VERSIONS) return VERSION_TOO_MANY;
    if (s->at > c->n) return VERSION_OFF;
    size_t count = c->n - s->at, bytes = 0;
    for (size_t i = s->at; i < c->n; i++) bytes += row_bytes(c, i);
    if (s->bytes > AGENT_MAX_VERSION_BYTES
        || bytes > AGENT_MAX_VERSION_BYTES - s->bytes)
        return VERSION_TOO_BIG;
    size_t first = v->rows.n;
    if (!rows_copy(&v->rows, c, s->at, count)) return VERSION_TOO_LONG;
    s->first[k] = first;
    s->count[k] = count;
    s->interrupted[k] = interrupted;
    s->bytes += bytes;
    return VERSION_KEPT;
}

static VersionStatus versions_capture(Conv *c, size_t at, b8 interrupted) {
    versions_drop(c);
    VersionSet *s = &c->versions->set;
    s->at = at;
    if (at == c->n) return VERSION_KEPT;
    VersionStatus status = versions_store(c, 0, interrupted);
    if (status != VERSION_KEPT) {
        versions_drop(c);
        return status;
    }
    s->n = 1;
    s->shown = 0;
    return VERSION_KEPT;
}

VersionStatus versions_begin(Conv *c, size_t at) {
    ConvVersions *v = c->versions;
    if (!v || v->set.generating || at > c->n) return VERSION_OFF;
    VersionSet *s = &v->set;
    if (!versions_kept_at(c, at)) {
        VersionStatus status = versions_capture(c, at, s->cut && s->at == at);
        if (status != VERSION_KEPT) return status;
    }
    if (s->n >= AGENT_MAX_VERSIONS) return VERSION_TOO_MANY;
    if (s->bytes >= AGENT_MAX_VERSION_BYTES) return VERSION_TOO_BIG;
    if (v->rows.n >= v->rows.cap) return VERSION_TOO_LONG;
    conv_truncate(c, at);
    s->shown = s->n;
    s->generating = true;
    return VERSION_KEPT;
}

VersionStatus versions_end(Conv *c, b8 interrupted) {
    ConvVersions *v = c->versions;
    if (!v || !v->set.generating) return VERSION_OFF;
    VersionSet *s = &v->set;
    s->generating = false;
    VersionStatus status = versions_store(c, s->n, interrupted);
    if (status == VERSION_KEPT) {
        s->shown = s->n;
        s->n++;
        return VERSION_KEPT;
    }
    versions_capture(c, s->at, interrupted);
    return status;
}

b8 versions_show(Conv *c, size_t k) {
    ConvVersions *v = c->versions;
    if (!v || v->set.generating || k >= v->set.n) return false;
    VersionSet *s = &v->set;
    if (s->at > c->n || s->count[k] > c->cap - s->at) return false;
    conv_truncate(c, s->at);
    if (!rows_copy(c, &v->rows, s->first[k], s->count[k])) return false;
    s->shown = k;
    return true;
}

b8 conv_is_reply(const Conv *c, size_t i) {
    return i < c->n && c->role[i] == M_ASSISTANT && !c->has_tool_call[i];
}

void conv_set_reply(Conv *c, size_t i, Str text) {
    if (!conv_is_reply(c, i)) return;
    Str old = c->text[i];
    c->text[i] = text;
    if (!versions_total(c) || versions_generating(c)) return;
    ConvVersions *v = c->versions;
    VersionSet *s = &v->set;
    if (i < s->at || i - s->at >= s->count[s->shown]) return;
    v->rows.text[s->first[s->shown] + (i - s->at)] = text;
    s->bytes = s->bytes - (old.n < s->bytes ? old.n : s->bytes) + text.n;
}
