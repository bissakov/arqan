#include "agent.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

/* ---- conversation SoA ---------------------------------------------------
 * The parallel arrays are allocated once at their final capacity, so a full
 * conversation is reported to the caller rather than written past.
 */
b8 conv_init(Conv *c, Arena *persist, size_t cap) {
    c->role = arena_new(persist, MRole, cap);
    c->text = arena_new(persist, Str, cap);
    c->anthropic_thinking = arena_new(persist, Str, cap);
    c->tool_name = arena_new(persist, Str, cap);
    c->tool_call_id = arena_new(persist, Str, cap);
    c->shell_out = arena_new(persist, Str, cap);
    c->has_tool_call = arena_new(persist, b8, cap);
    c->expanded = arena_new(persist, b8, cap);
    c->args_object = arena_new(persist, b8, cap);
    c->ms = arena_new(persist, u32, cap);
    c->sent_at = arena_new(persist, i64, cap);
    c->media_off = arena_new(persist, u32, cap);
    c->media_n = arena_new(persist, u16, cap);
    c->media = NULL;
    c->touched = arena_new(persist, Str, AGENT_MAX_TOUCHED);
    c->touched_n = 0;
    c->touched_cap = AGENT_MAX_TOUCHED;
    c->touched_overflow = false;
    c->elide_start = 0;
    c->elide_prev = 0;
    c->image_cut = 0;
    c->image_cut_k = 0;
    c->checkpoint = 0;
    c->versions = NULL;
    c->n = 0;
    c->cap = cap;
    if (!c->role || !c->text || !c->anthropic_thinking || !c->tool_name
        || !c->tool_call_id || !c->shell_out || !c->has_tool_call
        || !c->expanded || !c->args_object || !c->ms || !c->sent_at
        || !c->media_off || !c->media_n || !c->touched) {
        c->cap = 0;
        c->touched_cap = 0;
        return false;
    }
    return true;
}

b8 conv_touch(Conv *c, Arena *persist, Str path) {
    if (!path.n) return false;
    for (size_t i = 0; i < c->touched_n; i++)
        if (str_eq(c->touched[i], path)) return true;
    if (c->touched_n >= c->touched_cap) {
        c->touched_overflow = true;
        return false;
    }
    Str copy = str_dup(persist, path);
    if (!copy.p) return false;
    c->touched[c->touched_n++] = copy;
    return true;
}

size_t conv_room(const Conv *c) {
    return c->cap - c->n;
}

void conv_set_media(Conv *c, MediaSet *m) {
    c->media = m;
}

void conv_attach_media(Conv *c, size_t i, size_t off, size_t n) {
    if (i >= c->n || !n || off > UINT32_MAX || n > UINT16_MAX) return;
    c->media_off[i] = (u32)off;
    c->media_n[i] = (u16)n;
}

static size_t conv_media_end(const Conv *c, size_t i) {
    return (size_t)c->media_off[i] + c->media_n[i];
}


void conv_truncate(Conv *c, size_t keep) {
    if (keep > c->n) return;
    if (c->versions && keep < c->versions->set.at) versions_drop(c);
    c->n = keep;
    if (keep < 2) {
        c->elide_start = 0;
        c->elide_prev = 0;
        c->touched_n = 0;
        c->touched_overflow = false;
    } else if (c->elide_start > keep) {
        c->elide_start = keep;
    }
    if (c->elide_prev > keep) c->elide_prev = keep;
    if (c->image_cut >= keep) {
        c->image_cut = 0;
        c->image_cut_k = 0;
    }
    if (c->checkpoint >= keep) c->checkpoint = 0;
    if (!c->media) return;
    size_t live = 0;
    for (size_t i = 0; i < keep; i++)
        if (c->media_n[i] && conv_media_end(c, i) > live)
            live = conv_media_end(c, i);
    if (live < c->media->n) c->media->n = live;
}

b8 conv_clone_head(Conv *dst, const Conv *src, size_t keep, Arena *a,
                   size_t extra) {
    if (keep > src->n || extra > (size_t)-1 - keep) return false;
    if (!conv_init(dst, a, keep + extra)) return false;
    size_t n = keep;
    memcpy(dst->role, src->role, n * sizeof *dst->role);
    memcpy(dst->text, src->text, n * sizeof *dst->text);
    memcpy(dst->anthropic_thinking, src->anthropic_thinking,
           n * sizeof *dst->anthropic_thinking);
    memcpy(dst->tool_name, src->tool_name, n * sizeof *dst->tool_name);
    memcpy(dst->tool_call_id, src->tool_call_id, n * sizeof *dst->tool_call_id);
    memcpy(dst->shell_out, src->shell_out, n * sizeof *dst->shell_out);
    memcpy(dst->has_tool_call, src->has_tool_call,
           n * sizeof *dst->has_tool_call);
    memcpy(dst->expanded, src->expanded, n * sizeof *dst->expanded);
    memcpy(dst->args_object, src->args_object, n * sizeof *dst->args_object);
    memcpy(dst->ms, src->ms, n * sizeof *dst->ms);
    memcpy(dst->sent_at, src->sent_at, n * sizeof *dst->sent_at);
    memcpy(dst->media_off, src->media_off, n * sizeof *dst->media_off);
    memcpy(dst->media_n, src->media_n, n * sizeof *dst->media_n);
    dst->media = src->media;
    size_t touched =
        src->touched_n < dst->touched_cap ? src->touched_n : dst->touched_cap;
    memcpy(dst->touched, src->touched, touched * sizeof *dst->touched);
    dst->touched_n = touched;
    dst->touched_overflow = src->touched_overflow || touched < src->touched_n;
    dst->elide_start = src->elide_start > n ? n : src->elide_start;
    dst->elide_prev = src->elide_prev > n ? n : src->elide_prev;
    dst->image_cut = src->image_cut < n ? src->image_cut : 0;
    dst->image_cut_k = src->image_cut < n ? src->image_cut_k : 0;
    dst->checkpoint = src->checkpoint < n ? src->checkpoint : 0;
    dst->n = n;
    return true;
}

static size_t conv_push(Conv *c, MRole role, Str text, Str id, Str name,
                        b8 has_call) {
    if (c->n >= c->cap) return CONV_NONE;
    size_t i = c->n++;
    c->role[i] = role;
    c->text[i] = text;
    c->anthropic_thinking[i] = (Str){0};
    c->tool_call_id[i] = id;
    c->tool_name[i] = name;
    c->shell_out[i] = (Str){0};
    c->has_tool_call[i] = has_call;
    c->expanded[i] = false;
    c->args_object[i] = false;
    c->ms[i] = 0;
    c->sent_at[i] = 0;
    c->media_off[i] = 0;
    c->media_n[i] = 0;
    return i;
}

size_t conv_add(Conv *c, MRole role, Str text) {
    return conv_push(c, role, text, (Str){0}, (Str){0}, false);
}

size_t conv_add_assistant_calls(Conv *c, Str content) {
    return conv_push(c, M_ASSISTANT, content, (Str){0}, (Str){0}, true);
}

size_t conv_add_call(Conv *c, Arena *scratch, Str id, Str name, Str args) {
    size_t i = conv_push(c, M_ASSISTANT, args, id, name, true);
    if (i == CONV_NONE) return i;
    Str trimmed = str_trim(args);
    if (trimmed.n) {
        size_t mark = scratch->off;
        const JVal *v = json_parse_strict(scratch, trimmed);
        c->args_object[i] = v && v->type == J_OBJ;
        scratch->off = mark;
    }
    return i;
}
size_t conv_add_tool(Conv *c, Str tool_call_id, Str text) {
    if (tool_call_id.n)
        for (size_t i = c->n; i-- > 0;) {
            if (conv_is_call(c, i) && str_eq(c->tool_call_id[i], tool_call_id))
                break;
            if (c->role[i] == M_TOOL
                && str_eq(c->tool_call_id[i], tool_call_id)) {
                c->text[i] = text;
                c->ms[i] = 0;
                c->media_off[i] = 0;
                c->media_n[i] = 0;
                return i;
            }
        }
    return conv_push(c, M_TOOL, text, tool_call_id, (Str){0}, false);
}
size_t conv_result_slot(const Conv *c, size_t call) {
    if (!conv_is_call(c, call)) return CONV_NONE;
    Str id = c->tool_call_id[call];
    for (size_t i = call + 1; i < c->n && !conv_round_start(c, i); i++) {
        if (!str_eq(c->tool_call_id[i], id)) continue;
        if (c->role[i] == M_TOOL) return i;
        if (conv_is_call(c, i)) return CONV_NONE;
    }
    return CONV_NONE;
}
size_t conv_add_shell(Conv *c, Str cmd, Str out) {
    size_t i = conv_push(c, M_USER, cmd, (Str){0}, STR("shell"), false);
    if (i != CONV_NONE) c->shell_out[i] = out;
    return i;
}
b8 conv_is_shell(const Conv *c, size_t i) {
    return i < c->n && c->role[i] == M_USER
           && str_eq(c->tool_name[i], STR("shell"));
}
size_t conv_add_note(Conv *c, Str text) {
    return conv_push(c, M_USER, text, (Str){0}, STR("note"), false);
}
b8 conv_is_note(const Conv *c, size_t i) {
    return i < c->n && c->role[i] == M_USER
           && str_eq(c->tool_name[i], STR("note"));
}

b8 conv_is_call(const Conv *c, size_t i) {
    return i < c->n && c->role[i] == M_ASSISTANT && c->has_tool_call[i]
           && c->tool_name[i].p != NULL;
}

static b8 conv_is_turn(const Conv *c, size_t i) {
    return c->role[i] == M_USER && !conv_is_note(c, i);
}

static size_t conv_turns_back(const Conv *c, size_t turns) {
    size_t seen = 0;
    for (size_t i = c->n; i-- > 0;)
        if (conv_is_turn(c, i) && ++seen == turns) return i;
    return 0;
}

static b8 conv_round_head(const Conv *c, size_t i) {
    return c->role[i] == M_ASSISTANT && c->has_tool_call[i]
           && !conv_is_call(c, i);
}

static size_t conv_rounds_back(const Conv *c, size_t block) {
    if (!block) return 0;
    size_t total = 0;
    for (size_t i = 0; i < c->n; i++) total += conv_round_head(c, i) ? 1 : 0;
    if (total < 2 * block) return 0;
    size_t skip = (total / block - 1) * block;
    size_t seen = 0;
    for (size_t i = 0; i < c->n; i++)
        if (conv_round_head(c, i) && seen++ == skip) return i;
    return 0;
}

size_t conv_elide_start(const Conv *c) {
    return c->elide_start;
}

size_t conv_elide_next(const Conv *c) {
    size_t turns = conv_turns_back(c, AGENT_ELIDE_TURNS);
    size_t rounds = conv_rounds_back(c, AGENT_ELIDE_ROUNDS);
    size_t at = turns > rounds ? turns : rounds;
    return at > c->elide_start ? at : c->elide_start;
}

b8 conv_elide_advance(Conv *c) {
    size_t at = conv_elide_next(c);
    if (at <= c->elide_start) return false;
    c->elide_prev = c->elide_start;
    c->elide_start = at;
    return true;
}

static b8 conv_call_failed(const Conv *c, size_t call) {
    for (size_t i = call + 1; i < c->n; i++)
        if (c->role[i] == M_TOOL
            && str_eq(c->tool_call_id[i], c->tool_call_id[call]))
            return str_starts(c->text[i], STR("ERROR: "));
    return false;
}

static b8 conv_result_failed(const Conv *c, size_t result) {
    return str_starts(c->text[result], STR("ERROR: "));
}

/* NOTE: grep and find were removed in 0.10. A saved session may still hold
 * their calls, so they render and elide like read. */
static b8 tool_replayable(Str name) {
    return str_eq(name, STR("read")) || str_eq(name, STR("grep"))
           || str_eq(name, STR("find"));
}

static b8 tool_args_are_work(Str name) {
    return str_eq(name, STR("patch")) || str_eq(name, STR("write"));
}

/* INVARIANT: the answer for a slot under the boundary must never change, or
 * the provider caches everything after it again. So this looks no further
 * ahead than the rounds and turns an advance always leaves above a slot. */
static b8 conv_todo_replaced(const Conv *c, size_t i) {
    size_t turns = 0, rounds = 0;
    for (size_t j = i + 1; j < c->n; j++) {
        if (conv_is_turn(c, j) && ++turns == AGENT_ELIDE_TURNS) return false;
        if (conv_round_head(c, j) && ++rounds > AGENT_ELIDE_ROUNDS)
            return false;
        if (conv_is_call(c, j) && str_eq(c->tool_name[j], STR("todo")))
            return true;
    }
    return false;
}

static size_t conv_round_end(const Conv *c, size_t head) {
    size_t j = head + 1;
    while (j < c->n && conv_is_call(c, j)) j++;
    while (j < c->n && c->role[j] == M_TOOL) j++;
    return j;
}

static size_t conv_round_of(const Conv *c, size_t i) {
    while (i > 0 && (c->role[i] == M_TOOL || conv_is_call(c, i))) i--;
    return conv_round_head(c, i) ? i : CONV_NONE;
}

static b8 conv_call_droppable(const Conv *c, size_t i) {
    return tool_replayable(c->tool_name[i]) || conv_call_failed(c, i);
}

static b8 conv_round_passed(const Conv *c, size_t head, size_t recent) {
    return head != CONV_NONE && conv_round_end(c, head) <= recent;
}

static b8 conv_round_all_droppable(const Conv *c, size_t head) {
    size_t j = head + 1;
    if (!conv_is_call(c, j)) return false;
    for (; j < c->n && conv_is_call(c, j); j++)
        if (!conv_call_droppable(c, j)) return false;
    return true;
}

b8 conv_slot_dropped(const Conv *c, size_t i, size_t recent) {
    if (i >= recent || i >= c->n) return false;
    if (c->role[i] != M_TOOL && !c->has_tool_call[i]) return false;
    size_t head = conv_round_of(c, i);
    if (!conv_round_passed(c, head, recent)) return false;
    if (i == head) return conv_round_all_droppable(c, head);
    if (conv_is_call(c, i)) return conv_call_droppable(c, i);
    for (size_t j = head + 1; j < c->n && conv_is_call(c, j); j++)
        if (str_eq(c->tool_call_id[j], c->tool_call_id[i]))
            return conv_call_droppable(c, j);
    return false;
}

b8 conv_result_elided(const Conv *c, size_t i, size_t recent) {
    if (c->role[i] != M_TOOL || i >= recent) return false;
    if (conv_slot_dropped(c, i, recent)) return false;
    return c->text[i].n > AGENT_ELIDE_BYTES || conv_result_failed(c, i);
}

b8 conv_args_elided(const Conv *c, size_t i, size_t recent) {
    if (!conv_is_call(c, i) || i >= recent) return false;
    if (conv_slot_dropped(c, i, recent)) return false;
    if (tool_args_are_work(c->tool_name[i])) return false;
    if (conv_call_failed(c, i)) return true;
    if (c->text[i].n <= AGENT_ELIDE_BYTES) return false;
    return !str_eq(c->tool_name[i], STR("todo")) || conv_todo_replaced(c, i);
}

b8 conv_round_start(const Conv *c, size_t i) {
    return i < c->n && c->role[i] != M_TOOL && !conv_is_call(c, i);
}

b8 conv_compact_head(Conv *c, size_t keep, Str checkpoint) {
    if (keep < 2 || keep > c->n || !checkpoint.n) return false;
    if (keep < c->n && !conv_round_start(c, keep)) return false;
    size_t tail = c->n - keep;
    if (2 + tail > c->cap) return false;
    versions_drop(c);

#define CONV_SLIDE(field) \
    memmove(&c->field[2], &c->field[keep], tail * sizeof *c->field)
    CONV_SLIDE(role);
    CONV_SLIDE(text);
    CONV_SLIDE(anthropic_thinking);
    CONV_SLIDE(tool_name);
    CONV_SLIDE(tool_call_id);
    CONV_SLIDE(shell_out);
    CONV_SLIDE(has_tool_call);
    CONV_SLIDE(expanded);
    CONV_SLIDE(args_object);
    CONV_SLIDE(ms);
    CONV_SLIDE(sent_at);
    CONV_SLIDE(media_off);
    CONV_SLIDE(media_n);
#undef CONV_SLIDE

    c->role[1] = M_USER;
    c->text[1] = checkpoint;
    c->anthropic_thinking[1] = (Str){0};
    c->tool_name[1] = (Str){0};
    c->tool_call_id[1] = (Str){0};
    c->shell_out[1] = (Str){0};
    c->has_tool_call[1] = false;
    c->expanded[1] = false;
    c->args_object[1] = false;
    c->ms[1] = 0;
    c->sent_at[1] = 0;
    c->media_off[1] = 0;
    c->media_n[1] = 0;
    c->n = 2 + tail;
    c->elide_start = 0;
    c->elide_prev = 0;
    c->image_cut = 0;
    c->image_cut_k = 0;
    c->checkpoint = 1;
    return true;
}

void conv_set_checkpoint(Conv *c, size_t i) {
    if (i && i < c->n) c->checkpoint = i;
}

static Str conv_call_name(const Conv *c, size_t result) {
    for (size_t i = result; i-- > 0;)
        if (conv_is_call(c, i)
            && str_eq(c->tool_call_id[i], c->tool_call_id[result]))
            return c->tool_name[i];
    return STR("tool");
}

b8 conv_media_elided(const Conv *c, size_t i, size_t recent) {
    return c->role[i] == M_TOOL && i < recent;
}

b8 conv_image_sent(const Conv *c, size_t i, size_t k) {
    if (!media_live(c->media, (size_t)c->media_off[i] + k)) return false;
    return i > c->image_cut || (i == c->image_cut && k >= c->image_cut_k);
}

static size_t conv_media_sent(const Conv *c, size_t i) {
    size_t sent = 0;
    for (size_t k = 0; k < c->media_n[i]; k++)
        if (conv_image_sent(c, i, k)) sent++;
    return sent;
}

static size_t conv_media_withheld(const Conv *c, size_t i, size_t recent) {
    if (conv_media_elided(c, i, recent)) return 0;
    size_t withheld = 0;
    for (size_t k = 0; k < c->media_n[i]; k++)
        if (media_live(c->media, (size_t)c->media_off[i] + k)
            && !conv_image_sent(c, i, k))
            withheld++;
    return withheld;
}

static size_t conv_tool_media(const Conv *c, size_t i, size_t recent) {
    if (c->role[i] != M_TOOL || conv_media_elided(c, i, recent)) return 0;
    return conv_media_sent(c, i);
}

#define IMAGE_KEEP_SHARE_FORCED 4
#define IMAGE_KEEP_SHARE_COLD   2

typedef struct {
    size_t bytes, count;
} ImageLoad;

static b8 image_load_within(ImageLoad load, size_t bytes, size_t count) {
    return load.bytes <= bytes && load.count <= count;
}

static b8 conv_image_counted(const Conv *c, size_t i, size_t k) {
    return !conv_media_elided(c, i, c->elide_start)
           && media_live(c->media, (size_t)c->media_off[i] + k);
}

static ImageLoad conv_image_load(const Conv *c) {
    ImageLoad load = {0};
    for (size_t i = 0; i < c->n; i++)
        for (size_t k = 0; k < c->media_n[i]; k++) {
            if (conv_media_elided(c, i, c->elide_start)
                || !conv_image_sent(c, i, k))
                continue;
            load.bytes +=
                media_encoded_size(c->media, (size_t)c->media_off[i] + k);
            load.count++;
        }
    return load;
}

b8 conv_media_fit(Conv *c, size_t budget, b8 cache_cold) {
    if (!c->media) return false;
    if (!budget) budget = (size_t)AGENT_IMAGE_BUDGET_MB << 20;
    ImageLoad sent = conv_image_load(c);
    b8 over = !image_load_within(sent, budget, AGENT_MAX_REQUEST_IMAGES);
    size_t share = over ? IMAGE_KEEP_SHARE_FORCED : IMAGE_KEEP_SHARE_COLD;
    size_t keep_bytes = budget / share;
    size_t keep_count = AGENT_MAX_REQUEST_IMAGES / share;
    if (!over
        && (!cache_cold || image_load_within(sent, keep_bytes, keep_count)))
        return false;

    ImageLoad kept = {0};
    size_t newest = CONV_NONE, cut = 0, cut_k = 0;
    b8 full = false;
    for (size_t i = c->n; !full && i-- > 0;) {
        for (size_t k = c->media_n[i]; !full && k-- > 0;) {
            if (!conv_image_counted(c, i, k)) continue;
            if (newest == CONV_NONE) newest = i;
            size_t id = (size_t)c->media_off[i] + k;
            ImageLoad next = {kept.bytes + media_encoded_size(c->media, id),
                              kept.count + 1};
            b8 spared =
                i == newest
                && image_load_within(next, budget, AGENT_MAX_REQUEST_IMAGES);
            full = kept.count
                   && !image_load_within(next, keep_bytes, keep_count)
                   && !spared;
            if (full) continue;
            kept = next;
            cut = i;
            cut_k = k;
        }
    }
    if (!kept.count) return false;
    b8 later =
        cut > c->image_cut || (cut == c->image_cut && cut_k > c->image_cut_k);
    if (!later) return false;
    c->image_cut = cut;
    c->image_cut_k = (u16)cut_k;
    return true;
}


#define ARGS_STUB_NAME  48
#define ARGS_STUB_HEAD  56
#define ARGS_STUB_BYTES 256
#define ARGS_STUB_KEY   "elided"

static size_t stub_name(char *out, size_t cap, Str name) {
    size_t n = 0;
    for (size_t i = 0; i < name.n && n + 1 < cap; i++) {
        char ch = name.p[i];
        b8 bare = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
                  || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
        if (bare) out[n++] = ch;
    }
    return n;
}

static size_t stub_head(char *out, size_t cap, Str args) {
    size_t n = 0;
    b8 gap = false;
    for (size_t i = 0; i < args.n && n + 1 < cap; i++) {
        u8 ch = (u8)args.p[i];
        if (ch <= ' ' || ch == 0x7f) {
            gap = n > 0;
            continue;
        }
        if (ch == '"' || ch == '\\' || ch > 0x7f) continue;
        if (gap && n + 2 < cap) out[n++] = ' ';
        gap = false;
        out[n++] = (char)ch;
    }
    return n;
}

static Str args_stub(char *buf, size_t cap, const Conv *c, size_t i) {
    char name[ARGS_STUB_NAME];
    char head[ARGS_STUB_HEAD];
    size_t n = stub_name(name, sizeof name, c->tool_name[i]);
    size_t h = stub_head(head, sizeof head, c->text[i]);
    i32 len = snprintf(buf, cap,
                       "{\"" ARGS_STUB_KEY
                       "\":\"older %.*s arguments removed: %zu bytes; not an "
                       "input. The call began %.*s\"}",
                       (i32)n, name, c->text[i].n, (i32)h, head);
    return len > 0 && (size_t)len < cap
               ? (Str){buf, (size_t)len}
               : STR("{\"" ARGS_STUB_KEY
                     "\":\"older arguments removed; not an input\"}");
}

static b8 stub_opens(Str args) {
    size_t i = 0;
    while (i < args.n && (u8)args.p[i] <= ' ') i++;
    if (i >= args.n || args.p[i++] != '{') return false;
    while (i < args.n && (u8)args.p[i] <= ' ') i++;
    return str_starts((Str){args.p + i, args.n - i},
                      STR("\"" ARGS_STUB_KEY "\""));
}

b8 conv_args_are_stub(Str args, Arena *scratch) {
    if (!stub_opens(args)) return false;
    size_t mark = scratch->off;
    const JVal *v = json_parse(scratch, args);
    const JVal *only = v && v->type == J_OBJ ? v->u.obj.head : NULL;
    b8 stub = only && !only->next && only->type == J_STR
              && str_eq(only->key, STR(ARGS_STUB_KEY));
    scratch->off = mark;
    return stub;
}

static void write_withheld_note(Buf *b, size_t withheld) {
    buf_putf(b,
             "\\n[%zu image%s no longer sent: a request carries only the "
             "newest images, up to image_budget_mb]",
             withheld, withheld == 1 ? "" : "s");
}

static void write_slot_text(Buf *b, const Conv *c, size_t i, size_t recent) {
    size_t withheld = conv_media_withheld(c, i, recent);
    if (!withheld) {
        buf_json_str(b, c->text[i]);
        return;
    }
    buf_putc(b, '"');
    buf_json_chars(b, c->text[i]);
    write_withheld_note(b, withheld);
    buf_putc(b, '"');
}

static void write_tool_result(Buf *b, const Conv *c, size_t i, size_t recent) {
    if (conv_result_elided(c, i, recent)) {
        Str name = conv_call_name(c, i);
        buf_puts(b, STR("\"[older "));
        buf_json_chars(b, name);
        buf_putf(b,
                 " result elided: %zu bytes. "
                 "Call it again if you still need it.]\"",
                 c->text[i].n);
    } else {
        write_slot_text(b, c, i, recent);
    }
}

static void oai_write_content(Buf *b, const Conv *c, size_t i) {
    if (!conv_media_sent(c, i)) {
        write_slot_text(b, c, i, 0);
        return;
    }
    buf_putc(b, '[');
    b8 first = true;
    if (c->text[i].n || conv_media_withheld(c, i, 0)) {
        buf_puts(b, STR("{\"type\":\"text\",\"text\":"));
        write_slot_text(b, c, i, 0);
        buf_putc(b, '}');
        first = false;
    }
    for (size_t k = 0; k < c->media_n[i]; k++) {
        if (!conv_image_sent(c, i, k)) continue;
        if (!first) buf_putc(b, ',');
        first = false;
        media_write_openai(b, c->media, (size_t)c->media_off[i] + k);
    }
    buf_putc(b, ']');
}

/* NOTE: the chat completions format takes only text in a tool message, so the
 * images of a run of tool results follow it as one user message. Its first
 * text part is AGENT_TOOL_IMAGES_NOTE; tests/mockprovider keys on it. */
static void oai_write_tool_images(Buf *b, const Conv *c, size_t i,
                                  size_t recent) {
    size_t next = i + 1;
    while (next < c->n && conv_slot_dropped(c, next, recent)) next++;
    if (next < c->n && c->role[next] == M_TOOL) return;
    size_t start = i;
    while (start > 0 && c->role[start - 1] == M_TOOL) start--;
    b8 any = false;
    for (size_t j = start; j <= i && !any; j++)
        any = !conv_slot_dropped(c, j, recent)
              && conv_tool_media(c, j, recent) > 0;
    if (!any) return;
    buf_puts(b, STR(",{\"role\":\"user\",\"content\":[{\"type\":\"text\","
                    "\"text\":\"" AGENT_TOOL_IMAGES_NOTE "\"}"));
    for (size_t j = start; j <= i; j++) {
        if (conv_slot_dropped(c, j, recent) || !conv_tool_media(c, j, recent))
            continue;
        buf_puts(b, STR(",{\"type\":\"text\",\"text\":\"From call "));
        buf_json_chars(b, c->tool_call_id[j]);
        buf_puts(b, STR(" ("));
        buf_json_chars(b, conv_call_name(c, j));
        buf_puts(b, STR("):\"}"));
        for (size_t k = 0; k < c->media_n[j]; k++) {
            if (!conv_image_sent(c, j, k)) continue;
            buf_putc(b, ',');
            media_write_openai(b, c->media, (size_t)c->media_off[j] + k);
        }
    }
    buf_puts(b, STR("]}"));
}


void conv_write_json(Buf *b, const Conv *c, const ToolRegistry *reg) {
    (void)reg;
    size_t recent = conv_elide_start(c);
    buf_putc(b, '[');
    b8 first_msg = true;
    for (size_t i = 0; i < c->n; i++) {
        if (conv_slot_dropped(c, i, recent)) continue;
        if (!first_msg) buf_putc(b, ',');
        first_msg = false;
        const char *role = "user";
        switch (c->role[i]) {
            case M_SYSTEM: role = "system"; break;
            case M_USER: role = "user"; break;
            case M_ASSISTANT: role = "assistant"; break;
            case M_TOOL: role = "tool"; break;
        }
        buf_putc(b, '{');
        buf_putf(b, "\"role\":\"%s\"", role);
        if (conv_is_shell(c, i)) {
            buf_puts(b, STR(",\"content\":\"!"));
            buf_json_chars(b, c->text[i]);
            buf_json_chars(b, STR("\n"));
            buf_json_chars(b, c->shell_out[i]);
            buf_puts(b, STR("\"}"));
            continue;
        }
        if (c->role[i] == M_TOOL) {
            buf_putf(b, ",\"tool_call_id\":");
            buf_json_str(b, c->tool_call_id[i]);
            buf_putf(b, ",\"content\":");
            write_tool_result(b, c, i, recent);
            buf_putc(b, '}');
            oai_write_tool_images(b, c, i, recent);
            continue;
        }
        if (c->role[i] == M_ASSISTANT && c->has_tool_call[i]) {
            buf_putf(b, ",\"content\":");
            buf_json_str(b, c->text[i]);
            size_t j = i + 1;
            i32 first = 1;
            while (conv_is_call(c, j)) {
                if (conv_slot_dropped(c, j, recent)) {
                    j++;
                    continue;
                }
                if (first) buf_puts(b, STR(",\"tool_calls\":["));
                if (!first) buf_putc(b, ',');
                first = 0;
                buf_putc(b, '{');
                buf_putf(b, "\"id\":");
                buf_json_str(b, c->tool_call_id[j]);
                buf_putf(b, ",\"type\":\"function\",\"function\":{\"name\":");
                buf_json_str(b, c->tool_name[j]);
                buf_putf(b, ",\"arguments\":");
                if (conv_args_elided(c, j, recent)) {
                    char stub[ARGS_STUB_BYTES];
                    buf_json_str(b, args_stub(stub, sizeof stub, c, j));
                } else {
                    buf_json_str(b, c->text[j]);
                }
                buf_puts(b, STR("}}"));
                j++;
            }
            if (!first) buf_putc(b, ']');
            buf_putc(b, '}');
            i = j - 1;
            continue;
        }
        buf_putf(b, ",\"content\":");
        oai_write_content(b, c, i);
        buf_putc(b, '}');
    }
    buf_putc(b, ']');
}

/* ---- the same conversation as Anthropic messages -------------------------
 * Content blocks rather than flat text, a tool result carried by the user
 * turn that answers the call, and consecutive slots of one role merged into a
 * single message, which is the only shape that API accepts.
 */

static b8 anth_has_plain_block(const Conv *c, size_t i) {
    if (c->role[i] == M_SYSTEM) return false;
    if (conv_slot_dropped(c, i, conv_elide_start(c))) return false;
    if (c->role[i] == M_TOOL || conv_is_call(c, i) || conv_is_shell(c, i))
        return true;
    return str_trim(c->text[i]).n > 0;
}

static b8 anth_has_block(const Conv *c, size_t i) {
    if (conv_slot_dropped(c, i, conv_elide_start(c))) return false;
    return c->anthropic_thinking[i].n || anth_has_plain_block(c, i)
           || conv_media_sent(c, i) > 0;
}


static void anth_write_media(Buf *b, const Conv *c, size_t i, b8 *first) {
    if (c->role[i] == M_TOOL) return;
    for (size_t k = 0; k < c->media_n[i]; k++) {
        if (!conv_image_sent(c, i, k)) continue;
        if (!*first) buf_putc(b, ',');
        *first = false;
        media_write_anthropic(b, c->media, (size_t)c->media_off[i] + k);
    }
}


static void anth_write_thinking(Buf *b, Str raw, b8 *first) {
    if (raw.n < 2 || raw.p[0] != '[' || raw.p[raw.n - 1] != ']') return;
    Str inner = {raw.p + 1, raw.n - 2};
    if (!inner.n) return;
    if (!*first) buf_putc(b, ',');
    *first = false;
    buf_puts(b, inner);
}

static void anth_write_cache(Buf *b, b8 cache) {
    if (cache) buf_puts(b, STR(",\"cache_control\":{\"type\":\"ephemeral\"}"));
}

static void anth_write_input(Buf *b, const Conv *c, size_t i, size_t recent) {
    if (conv_args_elided(c, i, recent)) {
        char stub[ARGS_STUB_BYTES];
        Str s = args_stub(stub, sizeof stub, c, i);
        buf_put(b, s.p, s.n);
        return;
    }
    Str args = str_trim(c->text[i]);
    if (!args.n) {
        buf_puts(b, STR("{}"));
        return;
    }
    if (c->args_object[i]) {
        buf_put(b, args.p, args.n);
        return;
    }
    buf_puts(b, STR("{\"invalid_arguments\":"));
    buf_json_str(b, args);
    buf_putc(b, '}');
}

static void anth_write_block(Buf *b, const Conv *c, size_t i, size_t recent,
                             b8 cache) {
    if (conv_is_shell(c, i)) {
        buf_puts(b, STR("{\"type\":\"text\",\"text\":\"!"));
        buf_json_chars(b, c->text[i]);
        buf_json_chars(b, STR("\n"));
        buf_json_chars(b, c->shell_out[i]);
        buf_putc(b, '"');
        anth_write_cache(b, cache);
        buf_putc(b, '}');
        return;
    }
    if (c->role[i] == M_TOOL) {
        buf_puts(b, STR("{\"type\":\"tool_result\",\"tool_use_id\":"));
        buf_json_str(b, c->tool_call_id[i]);
        buf_puts(b, STR(",\"content\":"));
        if (conv_tool_media(c, i, recent)) {
            buf_puts(b, STR("[{\"type\":\"text\",\"text\":"));
            write_tool_result(b, c, i, recent);
            buf_putc(b, '}');
            for (size_t k = 0; k < c->media_n[i]; k++) {
                if (!conv_image_sent(c, i, k)) continue;
                buf_putc(b, ',');
                media_write_anthropic(b, c->media, (size_t)c->media_off[i] + k);
            }
            buf_putc(b, ']');
        } else {
            write_tool_result(b, c, i, recent);
        }
        if (conv_result_failed(c, i)) buf_puts(b, STR(",\"is_error\":true"));
        anth_write_cache(b, cache);
        buf_putc(b, '}');
        return;
    }
    if (conv_is_call(c, i)) {
        buf_puts(b, STR("{\"type\":\"tool_use\",\"id\":"));
        buf_json_str(b, c->tool_call_id[i]);
        buf_puts(b, STR(",\"name\":"));
        buf_json_str(b, c->tool_name[i]);
        buf_puts(b, STR(",\"input\":"));
        anth_write_input(b, c, i, recent);
        buf_putc(b, '}');
        return;
    }
    buf_puts(b, STR("{\"type\":\"text\",\"text\":"));
    write_slot_text(b, c, i, recent);
    anth_write_cache(b, cache);
    buf_putc(b, '}');
}

static b8 anth_cache_ok(const Conv *c, size_t i) {
    return i < c->n && !conv_is_call(c, i) && anth_has_plain_block(c, i);
}

/* Where this request breaks the prefix, past the system block build_request
 * writes: the last block under the previous elision boundary, or the
 * compaction checkpoint until there is one; the last block under the current
 * boundary; and the newest block.
 *
 * NOTE: an advance rewrites only what lies between the two boundaries. The
 * API looks for a cached prefix at most 20 blocks before a breakpoint, so
 * without one at the previous boundary it writes everything again.
 *
 * INVARIANT: these must come back in ascending slot order and must never
 * number more than three, or the request carries more than the four
 * cache_control blocks the API accepts, in an order it refuses. */
#define ANTH_CACHE_POINTS 3
static size_t anth_cache_under(const Conv *c, size_t end, size_t *out,
                               size_t n) {
    for (size_t j = end; j-- > 0;) {
        if (!anth_cache_ok(c, j)) continue;
        if (!n || out[n - 1] < j) out[n++] = j;
        break;
    }
    return n;
}

static size_t anth_cache_points(const Conv *c, size_t *out) {
    size_t n = anth_cache_under(c, c->elide_prev, out, 0);
    if (!n && c->checkpoint && anth_cache_ok(c, c->checkpoint))
        out[n++] = c->checkpoint;
    n = anth_cache_under(c, c->elide_start, out, n);
    for (size_t j = c->n; j-- > 0;) {
        if (c->role[j] != M_USER && c->role[j] != M_TOOL) continue;
        if (!anth_has_plain_block(c, j)) continue;
        if (!n || out[n - 1] < j) out[n++] = j;
        break;
    }
    return n;
}

void conv_write_json_anthropic(Buf *b, const Conv *c) {
    size_t recent = conv_elide_start(c);
    size_t cache_at[ANTH_CACHE_POINTS];
    size_t cache_n = anth_cache_points(c, cache_at);
    buf_putc(b, '[');
    b8 first_msg = true;
    size_t i = 0;
    while (i < c->n) {
        if (!anth_has_block(c, i)) {
            i++;
            continue;
        }
        b8 assistant = c->role[i] == M_ASSISTANT;
        if (!first_msg) buf_putc(b, ',');
        first_msg = false;
        buf_putf(b, "{\"role\":\"%s\",\"content\":[",
                 assistant ? "assistant" : "user");
        b8 first_block = true;
        for (; i < c->n && c->role[i] != M_SYSTEM
               && (c->role[i] == M_ASSISTANT) == assistant;
             i++) {
            if (!anth_has_block(c, i)) continue;
            anth_write_thinking(b, c->anthropic_thinking[i], &first_block);
            anth_write_media(b, c, i, &first_block);
            if (!anth_has_plain_block(c, i)) continue;
            if (!first_block) buf_putc(b, ',');
            first_block = false;
            b8 cache = false;
            for (size_t k = 0; k < cache_n && !cache; k++)
                cache = cache_at[k] == i;
            anth_write_block(b, c, i, recent, cache);
        }
        buf_puts(b, STR("]}"));
    }
    buf_putc(b, ']');
}

// ---- streaming state (in scratch arena) ---------------------------------
typedef struct {
    Arena *scratch;
    Arena ev;
    Str id[AGENT_MAX_TOOL_CALLS];
    Str name[AGENT_MAX_TOOL_CALLS];
    Buf args[AGENT_MAX_TOOL_CALLS];
    b8 used[AGENT_MAX_TOOL_CALLS];
    size_t args_bytes;
    i32 count;
    i32 dropped;
    Buf text;
    Buf anth_blocks;
    size_t anth_mark[AGENT_MAX_TOOL_CALLS];
    b8 anth_first;
    b8 anth_thinking_open;
    b8 anth_thinking_closed;
    b8 anth_signature_open;
    b8 anth_signed;
    b8 anth_first_before_thinking;
    size_t anth_thinking_start;
    b8 text_started;
    b8 reason_started;
    char reason_last;
    b8 anth_reason_new;
    b8 reason_detail_seen;
    b8 reason_detail_has_index;
    f64 reason_detail_index;
    b8 reason_detail_has_id;
    u64 reason_detail_id;

    i32 open_slot;
    i32 blocks;
    size_t events;
    size_t bad_events;
    size_t reason_bytes;
    b8 stream_error;
} StreamState;

static i32 slot(StreamState *s, i32 idx) {
    if (idx < 0 || idx >= AGENT_MAX_TOOL_CALLS) {
        s->dropped++;
        return -1;
    }
    if (!s->used[idx]) {
        s->used[idx] = true;
        buf_init(&s->args[idx], s->scratch, 256);
        if (idx >= s->count) s->count = idx + 1;
    }
    return idx;
}

static b8 usage_size(const JVal *v, size_t *out) {
    if (!v || v->type != J_NUM || !(v->u.n >= 0) || v->u.n >= (f64)SIZE_MAX)
        return false;
    *out = (size_t)v->u.n;
    return true;
}

static size_t usage_add(size_t a, size_t b) {
    return a > SIZE_MAX - b ? SIZE_MAX : a + b;
}


static void read_usage(Provider *p, const JVal *root) {
    const JVal *usage = json_get(root, STR("usage"));
    if (!usage || usage->type != J_OBJ) return;
    const JVal *prompt = json_get(usage, STR("prompt_tokens"));
    const JVal *completion = json_get(usage, STR("completion_tokens"));
    const JVal *total = json_get(usage, STR("total_tokens"));
    const JVal *details = json_get(usage, STR("prompt_tokens_details"));
    size_t n = 0;
    if (!usage_size(prompt, &p->prompt_tokens)
        || !usage_size(completion, &p->completion_tokens))
        return;
    if (usage_size(total, &n))
        p->total_tokens = n;
    else
        p->total_tokens = usage_add(p->prompt_tokens, p->completion_tokens);
    if (details && details->type == J_OBJ) {
        if (usage_size(json_get(details, STR("cached_tokens")), &n))
            p->cache_read_tokens = n;
        if (usage_size(json_get(details, STR("cache_write_tokens")), &n))
            p->cache_creation_tokens = n;
    }
    p->usage_valid = true;
    if (p->on_usage)
        p->on_usage(p->conv, p->prompt_tokens, p->completion_tokens, p->ud);
}


static Str skip_leading_breaks(Str s, b8 started) {
    size_t skip = 0;
    if (!started)
        while (skip < s.n && (s.p[skip] == '\r' || s.p[skip] == '\n')) skip++;
    return str_drop(s, skip);
}


static Str reasoning_of(const JVal *v) {
    Str r = json_str(v, STR("reasoning_content"));
    return r.n ? r : json_str(v, STR("reasoning"));
}


static void take_reason(Provider *p, StreamState *s, Str raw) {
    Str rt = skip_leading_breaks(raw, s->reason_started);
    if (!rt.n) return;
    s->reason_started = true;
    s->reason_last = rt.p[rt.n - 1];
    s->reason_bytes += rt.n;
    if (p->on_reason) p->on_reason(rt, p->ud);
}


static void take_reason_part(Provider *p, StreamState *s, Str raw,
                             b8 new_part) {
    if (!raw.n) return;
    if (new_part && s->reason_started && s->reason_last != '\n'
        && s->reason_last != '\r' && raw.p[0] != '\n' && raw.p[0] != '\r'
        && p->on_reason)
        p->on_reason(STR("\n"), p->ud);
    take_reason(p, s, raw);
}

static void take_text(Provider *p, StreamState *s, Str raw) {
    Str text = skip_leading_breaks(raw, s->text_started);
    if (!text.n) return;
    s->text_started = true;
    buf_puts(&s->text, text);
    if (p->on_text) p->on_text(text, p->ud);
}

static void take_call(Provider *p, StreamState *s, const JVal *tc, i32 idx) {
    i32 sl = slot(s, idx);
    if (sl < 0) return;
    const JVal *fn = json_get(tc, STR("function"));
    Str id = json_str(tc, STR("id"));
    Str name = json_str(fn, STR("name"));
    Str args = json_str(fn, STR("arguments"));
    if (id.n) s->id[sl] = str_dup(s->scratch, id);
    if (name.n) s->name[sl] = str_dup(s->scratch, name);
    size_t before = s->args[sl].n;
    if (args.n) buf_puts(&s->args[sl], args);
    s->args_bytes += s->args[sl].n - before;
    if (p->on_tool_call && s->name[sl].p)
        p->on_tool_call(sl, s->id[sl], s->name[sl],
                        (Str){s->args[sl].p, s->args[sl].n}, s->args_bytes,
                        p->ud);
}

static void openai_event(Provider *p, StreamState *s, const JVal *ev) {
    read_usage(p, ev);

    const JVal *choices = json_get(ev, STR("choices"));
    const JVal *ch0 = json_at(choices, 0);
    if (!ch0) return;
    const JVal *delta = json_get(ch0, STR("delta"));
    if (!delta) return;
    const JVal *details = json_get(delta, STR("reasoning_details"));
    b8 structured = false;
    if (details && details->type == J_ARR) {
        for (size_t i = 0; i < details->u.arr.n; i++) {
            const JVal *d = &details->u.arr.items[i];
            Str kind = json_str(d, STR("type"));
            Str text = str_eq(kind, STR("reasoning.summary"))
                           ? json_str(d, STR("summary"))
                       : str_eq(kind, STR("reasoning.text"))
                           ? json_str(d, STR("text"))
                           : (Str){0};
            if (!text.n) continue;

            const JVal *iv = json_get(d, STR("index"));
            b8 has_index = iv && iv->type == J_NUM && iv->u.n >= 0;
            Str id = json_str(d, STR("id"));
            u64 id_hash = str_hash64(id);
            b8 new_part = !s->reason_detail_seen;
            if (s->reason_detail_seen) {
                new_part = has_index && s->reason_detail_has_index
                           && s->reason_detail_index != iv->u.n;
                if (id.n && s->reason_detail_has_id
                    && s->reason_detail_id != id_hash)
                    new_part = true;
            }
            s->reason_detail_seen = true;
            if (has_index) {
                s->reason_detail_has_index = true;
                s->reason_detail_index = iv->u.n;
            }
            if (id.n) {
                s->reason_detail_has_id = true;
                s->reason_detail_id = id_hash;
            }
            take_reason_part(p, s, text, new_part);
            structured = true;
        }
    }

    if (!structured) take_reason(p, s, reasoning_of(delta));
    take_text(p, s, json_str(delta, STR("content")));
    const JVal *tcs = json_get(delta, STR("tool_calls"));
    if (tcs && tcs->type == J_ARR) {
        for (size_t i = 0; i < tcs->u.arr.n; i++) {
            const JVal *tc = &tcs->u.arr.items[i];
            const JVal *idxv = json_get(tc, STR("index"));

            i32 idx = idxv && idxv->type == J_NUM && idxv->u.n >= 0
                              && idxv->u.n < (f64)AGENT_MAX_TOOL_CALLS
                          ? (i32)idxv->u.n
                          : 0;
            take_call(p, s, tc, idx);
        }
    }
}

static void read_usage_anth(Provider *p, const JVal *owner) {
    const JVal *usage = json_get(owner, STR("usage"));
    if (!usage || usage->type != J_OBJ) return;
    const JVal *in = json_get(usage, STR("input_tokens"));
    const JVal *out = json_get(usage, STR("output_tokens"));
    const JVal *created = json_get(usage, STR("cache_creation_input_tokens"));
    const JVal *cached = json_get(usage, STR("cache_read_input_tokens"));
    size_t uncached = 0;
    if (usage_size(created, &uncached)) p->cache_creation_tokens = uncached;
    if (usage_size(cached, &uncached)) p->cache_read_tokens = uncached;
    if (usage_size(in, &uncached))
        p->prompt_tokens =
            usage_add(usage_add(uncached, p->cache_creation_tokens),
                      p->cache_read_tokens);
    if (usage_size(out, &uncached)) p->completion_tokens = uncached;
    if (!p->prompt_tokens && !p->completion_tokens) return;
    p->total_tokens = usage_add(p->prompt_tokens, p->completion_tokens);
    p->usage_valid = true;
    if (p->on_usage)
        p->on_usage(p->conv, p->prompt_tokens, p->completion_tokens, p->ud);
}


static void anth_block_sep(StreamState *s) {
    if (!s->anth_first) buf_putc(&s->anth_blocks, ',');
    s->anth_first = false;
}

static void anth_close_thinking(StreamState *s) {
    if (!s->anth_thinking_open) return;
    if (!s->anth_signed) {
        s->anth_blocks.n = s->anth_thinking_start;
        s->anth_first = s->anth_first_before_thinking;
    } else {
        if (!s->anth_thinking_closed) buf_putc(&s->anth_blocks, '"');
        if (s->anth_signature_open) buf_putc(&s->anth_blocks, '"');
        buf_putc(&s->anth_blocks, '}');
    }
    s->anth_thinking_open = false;
    s->anth_thinking_closed = false;
    s->anth_signature_open = false;
    s->anth_signed = false;
}

static void anth_open_tool(Provider *p, StreamState *s, const JVal *blk) {
    anth_close_thinking(s);
    i32 sl = slot(s, s->blocks++);
    s->open_slot = sl;
    if (sl < 0) return;
    s->anth_mark[sl] = s->anth_blocks.n;
    Str id = json_str(blk, STR("id"));
    Str name = json_str(blk, STR("name"));
    if (id.n) s->id[sl] = str_dup(s->scratch, id);
    if (name.n) s->name[sl] = str_dup(s->scratch, name);
    if (p->on_tool_call && s->name[sl].p)
        p->on_tool_call(sl, s->id[sl], s->name[sl],
                        (Str){s->args[sl].p, s->args[sl].n}, s->args_bytes,
                        p->ud);
}

/* NOTE: The API refuses a thinking block without a signature, and replaying
 * one fails every later request, so an unsigned block is never stored. */
static void anth_open_thinking(Provider *p, StreamState *s, const JVal *blk) {
    anth_close_thinking(s);
    s->anth_thinking_start = s->anth_blocks.n;
    s->anth_first_before_thinking = s->anth_first;
    anth_block_sep(s);
    buf_puts(&s->anth_blocks, STR("{\"type\":\"thinking\",\"thinking\":\""));
    Str thought = json_str(blk, STR("thinking"));
    buf_json_chars(&s->anth_blocks, thought);
    take_reason_part(p, s, thought, true);
    s->anth_reason_new = !thought.n;
    s->anth_thinking_open = true;

    Str signature = json_str(blk, STR("signature"));
    if (signature.n) {
        buf_puts(&s->anth_blocks, STR("\",\"signature\":\""));
        s->anth_thinking_closed = true;
        s->anth_signature_open = true;
        s->anth_signed = true;
        buf_json_chars(&s->anth_blocks, signature);
    }
}

static void anth_thinking_delta(Provider *p, StreamState *s, Str thought) {
    if (!s->anth_thinking_open || s->anth_thinking_closed) return;
    buf_json_chars(&s->anth_blocks, thought);
    take_reason_part(p, s, thought, s->anth_reason_new);
    if (thought.n) s->anth_reason_new = false;
}

static void anth_signature_delta(StreamState *s, Str signature) {
    if (!s->anth_thinking_open) return;
    if (!s->anth_thinking_closed) {
        buf_puts(&s->anth_blocks, STR("\",\"signature\":\""));
        s->anth_thinking_closed = true;
        s->anth_signature_open = true;
    }
    if (signature.n) s->anth_signed = true;
    buf_json_chars(&s->anth_blocks, signature);
}

static void anth_save_block(StreamState *s, const JVal *blk) {
    anth_close_thinking(s);
    anth_block_sep(s);
    json_write(&s->anth_blocks, blk);
}

static Str anth_thinking_piece(Arena *a, Str blocks, size_t from, size_t to,
                               b8 *ok) {
    if (from < to && blocks.p[from] == ',') from++;
    if (from >= to) return (Str){0};
    size_t n = to - from;
    char *out = arena_alloc(a, n + 2, 1);
    if (!out) {
        *ok = false;
        return (Str){0};
    }
    out[0] = '[';
    memcpy(out + 1, blocks.p + from, n);
    out[n + 1] = ']';
    return (Str){out, n + 2};
}

/* INVARIANT: the API refuses a latest assistant message whose thinking
 * blocks moved, and a reply can think between its tool calls. So the blocks
 * before the first call go on the head slot, and those between two calls on
 * the later call's slot, which conv_write_json_anthropic writes ahead of its
 * tool_use. out holds calls + 1 entries: the head, then one per call. */
static b8 anth_split_thinking(const Provider *p, const StreamState *s,
                              Str blocks, Str *out, size_t calls) {
    size_t *at = arena_new(p->scratch, size_t, calls + 2);
    if (!at) return false;
    size_t k = 0;
    at[k++] = 1;
    for (i32 i = 0; i < s->count; i++)
        if (s->used[i] && s->name[i].p) at[k++] = s->anth_mark[i];
    at[k] = blocks.n - 1;
    b8 ok = true;
    out[0] = anth_thinking_piece(p->persist, blocks, at[0], at[1], &ok);
    for (size_t j = 1; j <= calls; j++) {
        size_t from = at[j > 1 ? j - 1 : 1];
        size_t to = j < calls ? at[j] : at[calls + 1];
        out[j] = anth_thinking_piece(p->persist, blocks, from, to, &ok);
    }
    return ok;
}

static ProviderStop anth_stop_of(Str reason) {
    if (str_eq(reason, STR("max_tokens"))) return PROVIDER_STOP_MAX_TOKENS;
    if (str_eq(reason, STR("refusal"))) return PROVIDER_STOP_REFUSAL;
    if (str_eq(reason, STR("model_context_window_exceeded")))
        return PROVIDER_STOP_CONTEXT;
    return PROVIDER_STOP_END;
}

const char *provider_stop_text(ProviderStop stop) {
    switch (stop) {
        case PROVIDER_STOP_MAX_TOKENS:
            return "the reply stopped at the max_tokens limit";
        case PROVIDER_STOP_REFUSAL: return "the model refused to continue";
        case PROVIDER_STOP_CONTEXT:
            return "the conversation is larger than the model's context "
                   "window";
        case PROVIDER_STOP_END: break;
    }
    return "the reply ended";
}

static void anth_event(Provider *p, StreamState *s, const JVal *ev) {
    Str type = json_str(ev, STR("type"));
    if (str_eq(type, STR("message_start"))) {
        read_usage_anth(p, json_get(ev, STR("message")));
        return;
    }
    if (str_eq(type, STR("message_delta"))) {
        read_usage_anth(p, ev);
        Str reason = json_str(json_get(ev, STR("delta")), STR("stop_reason"));
        if (reason.n) p->stop = anth_stop_of(reason);
        return;
    }
    if (str_eq(type, STR("content_block_start"))) {
        const JVal *blk = json_get(ev, STR("content_block"));
        Str kind = json_str(blk, STR("type"));
        s->open_slot = -1;
        if (str_eq(kind, STR("tool_use")))
            anth_open_tool(p, s, blk);
        else if (str_eq(kind, STR("thinking")))
            anth_open_thinking(p, s, blk);
        else if (str_eq(kind, STR("redacted_thinking")))
            anth_save_block(s, blk);
        else
            take_text(p, s, json_str(blk, STR("text")));
        return;
    }
    if (str_eq(type, STR("content_block_delta"))) {
        const JVal *d = json_get(ev, STR("delta"));
        Str kind = json_str(d, STR("type"));
        if (str_eq(kind, STR("text_delta"))) {
            take_text(p, s, json_str(d, STR("text")));
        } else if (str_eq(kind, STR("thinking_delta"))) {
            anth_thinking_delta(p, s, json_str(d, STR("thinking")));
        } else if (str_eq(kind, STR("signature_delta"))) {
            anth_signature_delta(s, json_str(d, STR("signature")));
        } else if (str_eq(kind, STR("input_json_delta")) && s->open_slot >= 0) {
            i32 sl = s->open_slot;
            size_t before = s->args[sl].n;
            buf_puts(&s->args[sl], json_str(d, STR("partial_json")));
            s->args_bytes += s->args[sl].n - before;
            if (p->on_tool_call && s->name[sl].p)
                p->on_tool_call(sl, s->id[sl], s->name[sl],
                                (Str){s->args[sl].p, s->args[sl].n},
                                s->args_bytes, p->ud);
        }
        return;
    }
    if (str_eq(type, STR("content_block_stop"))) {
        anth_close_thinking(s);
        s->open_slot = -1;
    }
}

static b8 on_line(Str line, void *ud) {
    Provider *p = (Provider *)ud;
    StreamState *s = p->ud;
    if (line.n >= 6 && !memcmp(line.p, "data:", 5)) {
        Str payload = str_trim(str_drop(line, 5));

        if (str_eq(payload, STR("[DONE]"))) return false;
        s->events++;
        arena_reset(&s->ev);
        JVal *ev = json_parse(&s->ev, payload);
        if (!ev) ev = json_parse(s->scratch, payload);
        if (!ev) {
            s->bad_events++;
            return true;
        }
        if (json_get(ev, STR("error"))) {
            s->stream_error = true;
            return false;
        }
        if (p->cfg->api == API_ANTHROPIC)
            anth_event(p, s, ev);
        else
            openai_event(p, s, ev);
    }
    return true;
}

static b8 read_completion(Provider *p, StreamState *s, Str raw, Arena *scratch,
                          char *err, size_t err_cap) {
    JVal *doc = json_parse(scratch, raw);
    if (!doc) {
        snprintf(err, err_cap, "the reply is not JSON");
        return false;
    }
    read_usage(p, doc);
    const JVal *msg =
        json_get(json_at(json_get(doc, STR("choices")), 0), STR("message"));
    if (!msg) {
        snprintf(err, err_cap, "the reply carries no message");
        return false;
    }

    const JVal *details = json_get(msg, STR("reasoning_details"));
    b8 structured = false;
    if (details && details->type == J_ARR) {
        for (size_t i = 0; i < details->u.arr.n; i++) {
            const JVal *d = &details->u.arr.items[i];
            Str kind = json_str(d, STR("type"));
            Str text = str_eq(kind, STR("reasoning.summary"))
                           ? json_str(d, STR("summary"))
                       : str_eq(kind, STR("reasoning.text"))
                           ? json_str(d, STR("text"))
                           : (Str){0};
            if (!text.n) continue;
            take_reason_part(p, s, text, structured);
            structured = true;
        }
    }
    if (!structured) take_reason(p, s, reasoning_of(msg));
    take_text(p, s, json_str(msg, STR("content")));
    const JVal *tcs = json_get(msg, STR("tool_calls"));
    if (!tcs || tcs->type != J_ARR) return true;
    for (size_t i = 0; i < tcs->u.arr.n; i++)
        take_call(p, s, &tcs->u.arr.items[i], (i32)i);
    return true;
}


static b8 read_message_anth(Provider *p, StreamState *s, Str raw,
                            Arena *scratch, char *err, size_t err_cap) {
    JVal *doc = json_parse(scratch, raw);
    if (!doc) {
        snprintf(err, err_cap, "the reply is not JSON");
        return false;
    }
    read_usage_anth(p, doc);
    p->stop = anth_stop_of(json_str(doc, STR("stop_reason")));
    const JVal *content = json_get(doc, STR("content"));
    if (!content || content->type != J_ARR) {
        snprintf(err, err_cap, "the reply carries no content");
        return false;
    }
    for (size_t i = 0; i < content->u.arr.n; i++) {
        const JVal *blk = &content->u.arr.items[i];
        Str kind = json_str(blk, STR("type"));
        if (str_eq(kind, STR("text"))) {
            take_text(p, s, json_str(blk, STR("text")));
        } else if (str_eq(kind, STR("thinking"))) {
            take_reason_part(p, s, json_str(blk, STR("thinking")), true);
            if (json_str(blk, STR("signature")).n) anth_save_block(s, blk);
        } else if (str_eq(kind, STR("redacted_thinking"))) {
            anth_save_block(s, blk);
        } else if (str_eq(kind, STR("tool_use"))) {
            anth_open_tool(p, s, blk);
            i32 sl = s->open_slot;
            const JVal *input = json_get(blk, STR("input"));
            if (sl >= 0 && input) json_write(&s->args[sl], input);
        }
    }
    s->open_slot = -1;
    return true;
}

/* ---- error messages ------------------------------------------------------
 * A refused request answers with text worth reading, so the transcript shows
 * it instead of the bare status. The body is untrusted: bound it, flatten it
 * to one line, and drop the key if the provider echoed it back. It never
 * reaches telemetry, which keeps the status alone.
 */
static size_t redact_key(char *out, size_t n, Str key) {
    if (key.n < 8) return n;
    for (size_t i = 0; i + key.n <= n;) {
        if (memcmp(out + i, key.p, key.n) != 0) {
            i++;
            continue;
        }
        memmove(out + i + 3, out + i + key.n, n - i - key.n);
        memcpy(out + i, "***", 3);
        n -= key.n - 3;
        i += 3;
    }
    return n;
}

static Str status_body_text(Str raw, Arena *scratch) {
    const JVal *doc = json_parse(scratch, raw);
    const JVal *err = json_get(doc, STR("error"));
    if (err && err->type == J_STR) return err->u.s;
    Str msg = json_str(err, STR("message"));
    if (!msg.n) msg = json_str(doc, STR("message"));
    if (!msg.n) msg = json_str(doc, STR("detail"));
    return msg.n ? msg : raw;
}

static void status_message(Str raw, Str api_key, Arena *scratch, char *out,
                           size_t cap) {
    if (!out || cap < 8) return;
    out[0] = '\0';
    raw = str_trim(raw);
    if (!raw.n) return;
    size_t mark = scratch->off;
    Str msg = str_trim(status_body_text(raw, scratch));
    size_t n = 0;
    b8 gap = false;
    for (size_t i = 0; i < msg.n;) {
        u32 cp = 0;
        size_t len = utf8_decode(msg.p + i, msg.n - i, &cp);
        const char *src = len ? msg.p + i : "?";
        size_t take = len ? len : 1;
        i += take;
        if (len && (cp <= ' ' || cp == 0x7f)) {
            gap = n > 0;
            continue;
        }
        size_t need = take + (gap ? 1 : 0);
        if (n + need + 1 > cap) break;
        if (gap) out[n++] = ' ';
        gap = false;
        memcpy(out + n, src, take);
        n += take;
    }
    n = redact_key(out, n, api_key);
    out[n] = '\0';
    scratch->off = mark;
}

size_t provider_models(const Config *cfg, Arena *scratch, Str *out, size_t max,
                       char *err, size_t err_cap) {
    if (!out || !max) return 0;
    Buf body;
    buf_init(&body, scratch, AGENT_MAX_MODEL_BYTES);
    char why[192] = {0};
    const char *path =
        cfg->api == API_ANTHROPIC ? "/models?limit=1000" : "/models";
    i32 rc = http_get(cfg->base_url.p, path, cfg->api_key.p, cfg->api, &body,
                      why, sizeof why);
    if (rc != 0) {
        if (why[0] >= 'A' && why[0] <= 'Z') why[0] = (char)(why[0] - 'A' + 'a');
        if (rc < 0) {
            /* NOTE: the caller puts this in a one-line question, so it takes a
             * shorter cut than a transcript message. */
            char msg[121] = {0};
            if (buf_ok(&body))
                status_message(buf_finish(&body), cfg->api_key, scratch, msg,
                               sizeof msg);
            if (msg[0])
                snprintf(err, err_cap, "models: HTTP %d: %s", -rc, msg);
            else
                snprintf(err, err_cap, "models: HTTP %d", -rc);
        } else if (why[0])
            snprintf(err, err_cap, "models: %s", why);
        else
            snprintf(err, err_cap, "models: request failed (%d)", rc);
        return 0;
    }
    Str raw = buf_finish(&body);
    if (!buf_ok(&body) || raw.n > AGENT_MAX_MODEL_BYTES) {
        snprintf(err, err_cap, "models: reply too large");
        return 0;
    }
    JVal *doc = json_parse(scratch, raw);
    const JVal *data = doc ? json_get(doc, STR("data")) : NULL;
    if (!data || data->type != J_ARR) {
        snprintf(err, err_cap, "models: unexpected reply");
        return 0;
    }
    size_t n = 0;
    for (size_t i = 0; i < data->u.arr.n && n < max; i++) {
        Str id = json_str(&data->u.arr.items[i], STR("id"));
        if (!id.n) continue;
        out[n++] = id;
    }
    if (!n) snprintf(err, err_cap, "the provider listed no models");
    return n;
}

static b8 retryable(i32 rc) {
    if (rc == 2) return true;
    switch (-rc) {
        case 408:
        case 425:
        case 429:
        case 500:
        case 502:
        case 503:
        case 504:
        case 529: return true;
        default: return false;
    }
}

static b8 response_empty(const StreamState *s) {
    return s->text.n == 0 && s->reason_bytes == 0 && s->count == 0;
}

static b8 output_untouched(const StreamState *s) {
    return response_empty(s) && s->dropped == 0;
}


static i32 backoff_ms(i32 base, i32 attempt) {
    i64 ms = base;
    for (i32 i = 1; i < attempt && ms < AGENT_MAX_RETRY_DELAY_MS; i++) ms *= 2;
    return ms > AGENT_MAX_RETRY_DELAY_MS ? AGENT_MAX_RETRY_DELAY_MS : (i32)ms;
}

static b8 retry_wait(const Provider *p, i32 delay_ms) {
    enum { SLICE_MS = 25 };
    for (i32 waited = 0; waited < delay_ms; waited += SLICE_MS) {
        if (p->interrupt_flag && *p->interrupt_flag) return false;
        if (p->on_idle) p->on_idle(p->ud);
        i32 slice = delay_ms - waited < SLICE_MS ? delay_ms - waited : SLICE_MS;
        struct timespec ts = {0, (long)slice * 1000000L};
        nanosleep(&ts, NULL);
    }
    return !(p->interrupt_flag && *p->interrupt_flag);
}


/* NOTE: Anthropic rejects tool_use and tool_result blocks in a request that
 * defines no tools, so a conversation with calls keeps the field. */
static b8 conv_has_calls(const Conv *c) {
    for (size_t i = 0; i < c->n; i++)
        if (c->has_tool_call[i]) return true;
    return false;
}

static b8 sends_temperature(const Provider *p) {
    return p->chat_reply && p->cfg->temperature_centi >= 0
           && !p->cfg->reasoning_effort.n;
}

static b8 template_owned(Str key, const Provider *p) {
    if (str_eq(key, STR("model")) || str_eq(key, STR("messages"))
        || str_eq(key, STR("system")) || str_eq(key, STR("tools"))
        || str_eq(key, STR("max_tokens")) || str_eq(key, STR("stream"))
        || str_eq(key, STR("stream_options")))
        return true;
    if (str_eq(key, STR("temperature")) && sends_temperature(p)) return true;
    if (str_eq(key, STR("reasoning_effort")) && p->cfg->api == API_OPENAI
        && p->cfg->reasoning_effort.n)
        return true;
    if (str_eq(key, STR("prompt_cache_key")) && p->cfg->api == API_OPENAI)
        return true;
    if (p->cfg->api != API_ANTHROPIC) return false;
    if (str_eq(key, STR("output_config")) && p->cfg->reasoning_effort.n)
        return true;
    return str_eq(key, STR("thinking")) && p->cfg->reasoning_effort.n;
}

/* ---- prompt cache key ----------------------------------------------------
 * An OpenAI-compatible endpoint routes a request to a machine by the prompt's
 * prefix and this key, so one value per working directory keeps every turn of
 * a session, and of the next session in that directory, on the machine that
 * already holds the prefix. It is a hash: the path never leaves the process.
 */
#define CACHE_KEY_BYTES 32

static struct {
    char text[CACHE_KEY_BYTES];
    size_t n;
} g_cache_key;

static Str prompt_cache_key(void) {
    if (!g_cache_key.n) {
        char cwd[AGENT_MAX_PATH];
        Str dir = getcwd(cwd, sizeof cwd) ? str_c(cwd) : STR("");
        i32 n = snprintf(g_cache_key.text, sizeof g_cache_key.text,
                         AGENT_NAME "-%016llx",
                         (unsigned long long)str_hash64(dir));
        if (n > 0 && (size_t)n < sizeof g_cache_key.text)
            g_cache_key.n = (size_t)n;
    }
    return (Str){g_cache_key.text, g_cache_key.n};
}

static b8 write_template_value(Buf *b, const JVal *v, const Config *c,
                               char *err, size_t err_cap) {
    if (v->type == J_STR && str_eq(v->u.s, STR("$reasoning_effort"))) {
        if (!c->reasoning_effort.n) {
            snprintf(err, err_cap,
                     "reasoning template references an effort that is Off");
            return false;
        }
        buf_json_str(b, c->reasoning_effort);
        return true;
    }
    if (v->type == J_ARR) {
        buf_putc(b, '[');
        for (size_t i = 0; i < v->u.arr.n; i++) {
            if (i) buf_putc(b, ',');
            if (!write_template_value(b, &v->u.arr.items[i], c, err, err_cap))
                return false;
        }
        buf_putc(b, ']');
        return true;
    }
    if (v->type == J_OBJ) {
        buf_putc(b, '{');
        size_t n = 0;
        for (const JVal *m = v->u.obj.head; m; m = m->next) {
            if (n++) buf_putc(b, ',');
            buf_json_str(b, m->key);
            buf_putc(b, ':');
            if (!write_template_value(b, m, c, err, err_cap)) return false;
        }
        buf_putc(b, '}');
        return true;
    }
    json_write(b, v);
    return true;
}

static b8 build_request(Buf *b, const Provider *p, char *err, size_t err_cap) {
    b8 anth = p->cfg->api == API_ANTHROPIC;
    buf_puts(b, STR("{\"model\":"));
    buf_json_str(b, p->cfg->model);
    if (anth) {
        const Conv *c = p->conv;
        for (size_t i = 0; i < c->n; i++) {
            if (c->role[i] != M_SYSTEM) continue;
            if (c->text[i].n) {
                buf_puts(b, STR(",\"system\":[{\"type\":\"text\",\"text\":"));
                buf_json_str(b, c->text[i]);
                buf_puts(b,
                         STR(",\"cache_control\":{\"type\":\"ephemeral\"}}]"));
            }
            break;
        }
    }
    buf_puts(b, STR(",\"messages\":"));
    if (anth)
        conv_write_json_anthropic(b, p->conv);
    else
        conv_write_json(b, p->conv, p->tools);
    if (p->tools && p->tools->n
        && (tools_any_available(p->tools, p->audience)
            || (anth && conv_has_calls(p->conv)))) {
        buf_puts(b, STR(",\"tools\":"));
        tools_write_schemas(b, p->tools, p->cfg->api, p->audience);
    }
    buf_putf(b, ",\"max_tokens\":%d", p->cfg->max_tokens);
    if (sends_temperature(p))
        buf_putf(b, ",\"temperature\":%d.%02d", p->cfg->temperature_centi / 100,
                 p->cfg->temperature_centi % 100);
    if (!anth && p->cfg->reasoning_effort.n) {
        buf_puts(b, STR(",\"reasoning_effort\":"));
        buf_json_str(b, p->cfg->reasoning_effort);
    }
    if (!anth) {
        Str key = prompt_cache_key();
        if (key.n) {
            buf_puts(b, STR(",\"prompt_cache_key\":"));
            buf_json_str(b, key);
        }
    }
    if (anth && p->cfg->reasoning_effort.n) {
        buf_puts(b, STR(",\"thinking\":{\"type\":\"adaptive\","
                        "\"display\":\"summarized\"}"));
        buf_puts(b, STR(",\"output_config\":{\"effort\":"));
        buf_json_str(b, p->cfg->reasoning_effort);
        buf_putc(b, '}');
    }
    if (p->cfg->reasoning_template.n) {
        JVal *root = json_parse(p->scratch, p->cfg->reasoning_template);
        if (!root || root->type != J_OBJ) {
            snprintf(err, err_cap, "reasoning template must be a JSON object");
            return false;
        }
        for (const JVal *m = root->u.obj.head; m; m = m->next) {
            if (template_owned(m->key, p)) {
                snprintf(err, err_cap,
                         "reasoning template conflicts with request field %.*s",
                         (i32)m->key.n, m->key.p);
                return false;
            }
            for (const JVal *other = root->u.obj.head; other != m;
                 other = other->next)
                if (str_eq(m->key, other->key)) {
                    snprintf(err, err_cap,
                             "reasoning template has duplicate field %.*s",
                             (i32)m->key.n, m->key.p);
                    return false;
                }
            buf_putc(b, ',');
            buf_json_str(b, m->key);
            buf_putc(b, ':');
            if (!write_template_value(b, m, p->cfg, err, err_cap)) return false;
        }
    }
    if (anth)
        buf_puts(b, p->cfg->stream ? STR(",\"stream\":true}")
                                   : STR(",\"stream\":false}"));
    else
        buf_puts(
            b,
            p->cfg->stream
                ? STR(",\"stream\":true,\"stream_options\":{\"include_usage\":true}}")
                : STR(",\"stream\":false}"));
    return true;
}

i32 provider_run(Provider *p, char *err, size_t err_cap) {
    Arena *scratch = p->scratch;
    arena_reset(scratch);
    p->prompt_tokens = 0;
    p->completion_tokens = 0;
    p->cache_creation_tokens = 0;
    p->cache_read_tokens = 0;
    p->total_tokens = 0;
    p->usage_valid = false;
    p->stop = PROVIDER_STOP_END;
    p->status_msg[0] = '\0';
    p->image_cut_moved =
        conv_media_fit(p->conv, p->cfg->image_budget, p->cache_cold);

    StreamState *s = arena_new(scratch, StreamState, 1);
    if (!s) {
        snprintf(err, err_cap, "out of memory starting a turn");
        return -1;
    }
    memset(s, 0, sizeof *s);
    s->scratch = scratch;
    s->open_slot = -1;
    enum { EVENT_ARENA_BYTES = 4u << 20 };
    void *ev_mem = arena_alloc(scratch, EVENT_ARENA_BYTES, 16);
    if (!ev_mem) {
        snprintf(err, err_cap, "out of memory starting a turn");
        return -1;
    }
    arena_init(&s->ev, ev_mem, EVENT_ARENA_BYTES);
    buf_init(&s->text, scratch, 1024);
    buf_init(&s->anth_blocks, scratch, 1024);
    buf_putc(&s->anth_blocks, '[');
    s->anth_first = true;

    void *saved_ud = p->ud;
    p->ud = s;

    Buf body;
    buf_init(&body, scratch, 4096);
    if (!build_request(&body, p, err, err_cap)) {
        p->ud = saved_ud;
        return -1;
    }
    Str bstr = buf_finish(&body);
    if (!buf_ok(&body)) {
        snprintf(err, err_cap, "request too large for the scratch arena");
        p->ud = saved_ud;
        return -1;
    }

    Buf whole;
    if (!p->cfg->stream) buf_init(&whole, scratch, 1u << 16);
    HttpReq r = {
        .base_url = p->cfg->base_url.p,
        .api_key = p->cfg->api_key.p,
        .api = p->cfg->api,
        .on_line = on_line,
        .ud = p,
        .line_arena = scratch,
        .body_out = p->cfg->stream ? NULL : &whole,
        .body = bstr.p,
        .interrupt_flag = p->interrupt_flag,
        .idle_fd = p->on_idle ? p->idle_fd : -1,
        .on_idle = p->on_idle,
        .idle_ud = saved_ud,
        .stream_timeout_ms = p->cfg->stream_timeout_ms,
        .fail_out = NULL,
        .fail_cap = 0,
    };
    char fail[256] = {0};
    r.fail_out = fail;
    r.fail_cap = sizeof fail;
    char err_body[AGENT_MAX_ERROR_BODY + 1] = {0};
    r.err_body_out = err_body;
    r.err_body_cap = sizeof err_body;

    f64 started = agent_now_seconds();
    i32 attempts = p->cfg->retries > 0 ? p->cfg->retries + 1 : 1;
    i32 attempt = 1;
    i32 rc;
    char parse_err[128] = {0};
    b8 empty_reply = false;
    for (;;) {
        fail[0] = '\0';
        rc = http_post(&r);
        if (rc == 0 && !p->cfg->stream) {
            if (!buf_ok(&whole))
                snprintf(parse_err, sizeof parse_err, "the reply is too large");
            else if (p->cfg->api == API_ANTHROPIC)
                read_message_anth(p, s, buf_finish(&whole), scratch, parse_err,
                                  sizeof parse_err);
            else
                read_completion(p, s, buf_finish(&whole), scratch, parse_err,
                                sizeof parse_err);
        }
        empty_reply = rc == 0 && !parse_err[0] && !s->stream_error
                      && response_empty(s) && p->stop == PROVIDER_STOP_END;
        b8 retry_candidate = empty_reply || s->stream_error || retryable(rc);
        if ((rc == 0 && !empty_reply && !s->stream_error) || !retry_candidate
            || attempt >= attempts || !output_untouched(s))
            break;

        i32 delay = backoff_ms(p->cfg->retry_delay_ms, attempt);
        char reason[AGENT_MAX_PROVIDER_MSG + 96];
        if (s->stream_error)
            snprintf(reason, sizeof reason,
                     "the provider reported a stream error");
        else if (empty_reply)
            snprintf(reason, sizeof reason,
                     "the provider returned an empty response");
        else if (rc < 0) {
            char msg[AGENT_MAX_PROVIDER_MSG + 1] = {0};
            status_message(str_c(err_body), p->cfg->api_key, scratch, msg,
                           sizeof msg);
            if (msg[0])
                snprintf(reason, sizeof reason, "HTTP %d: %s", -rc, msg);
            else
                snprintf(reason, sizeof reason, "HTTP %d", -rc);
        } else
            snprintf(reason, sizeof reason, "%s",
                     fail[0] ? fail : "the connection failed");
        TelEvent re;
        tel_open(&re, "retry");
        tel_int(&re, "attempt", attempt);
        tel_int(&re, "attempts", attempts);
        tel_int(&re, "delay_ms", delay);
        tel_int(&re, "rc", rc);
        tel_send(&re);
        if (p->on_retry)
            p->on_retry(attempt, attempts, delay, str_c(reason), saved_ud);
        if (!retry_wait(p, delay)) {
            rc = 3;
            break;
        }


        s->events = 0;
        s->bad_events = 0;
        s->stream_error = false;
        s->text.n = 0;
        s->text.oom = false;
        s->text_started = false;
        s->reason_started = false;
        s->reason_last = '\0';
        s->reason_bytes = 0;
        s->anth_reason_new = false;
        s->reason_detail_seen = false;
        s->reason_detail_has_index = false;
        s->reason_detail_index = 0;
        s->reason_detail_has_id = false;
        s->reason_detail_id = 0;
        s->open_slot = -1;
        s->blocks = 0;
        s->anth_blocks.n = 1;
        s->anth_blocks.oom = false;
        s->anth_first = true;
        s->anth_thinking_open = false;
        s->anth_thinking_closed = false;
        s->anth_signature_open = false;
        s->anth_signed = false;
        if (!p->cfg->stream) {
            whole.n = 0;
            whole.oom = false;
        }
        parse_err[0] = '\0';
        p->prompt_tokens = 0;
        p->completion_tokens = 0;
        p->cache_creation_tokens = 0;
        p->cache_read_tokens = 0;
        p->total_tokens = 0;
        p->usage_valid = false;
        p->stop = PROVIDER_STOP_END;
        attempt++;
    }
    p->ud = saved_ud;

    TelEvent tev;
    tel_open(&tev, "request");
    tel_int(&tev, "messages", (i64)p->conv->n);
    tel_int(&tev, "body_bytes", (i64)bstr.n);
    tel_int(&tev, "tools", (i64)(p->tools ? p->tools->n : 0));
    tel_int(&tev, "ms", (i64)((agent_now_seconds() - started) * 1000.0));
    tel_int(&tev, "rc", rc);
    tel_int(&tev, "attempts", attempt);
    tel_str(&tev, "api", api_name(p->cfg->api));
    tel_bool(&tev, "stream", p->cfg->stream);
    tel_int(&tev, "sse_events", (i64)s->events);
    tel_int(&tev, "bad_events", (i64)s->bad_events);
    tel_shape(&tev, "reply", (Str){s->text.p, s->text.n});
    tel_int(&tev, "reason_bytes", (i64)s->reason_bytes);
    tel_int(&tev, "dropped_calls", s->dropped);
    tel_bool(&tev, "empty", empty_reply);
    tel_bool(&tev, "stream_error", s->stream_error);
    if (p->usage_valid) {
        tel_int(&tev, "prompt_tokens", (i64)p->prompt_tokens);
        tel_int(&tev, "completion_tokens", (i64)p->completion_tokens);
        tel_int(&tev, "cache_creation_tokens", (i64)p->cache_creation_tokens);
        tel_int(&tev, "cache_read_tokens", (i64)p->cache_read_tokens);
        tel_int(&tev, "total_tokens", (i64)p->total_tokens);
    }
    tel_send(&tev);

    if (p->chat_reply && (rc != 0 || s->stream_error) && s->text.n
        && !s->text.oom)
        p->partial_text = str_dup_opt(p->persist, (Str){s->text.p, s->text.n});
    if (parse_err[0]) {
        snprintf(err, err_cap, "%s", parse_err);
        return -1;
    }
    if (rc != 0) {
        if (rc < 0) {
            if (rc == -413)
                snprintf(err, err_cap,
                         "HTTP 413: the request is too large; lower "
                         "image_budget_mb to send fewer images");
            else
                snprintf(err, err_cap, "HTTP %d", -rc);
            status_message(str_c(err_body), p->cfg->api_key, scratch,
                           p->status_msg, sizeof p->status_msg);
        } else if (fail[0])
            snprintf(err, err_cap, "%s", fail);
        else
            snprintf(err, err_cap, "request failed (%d)", rc);
        return -1;
    }
    if (s->stream_error) {
        snprintf(err, err_cap, "the provider reported a stream error");
        return -1;
    }

    if (s->dropped)
        agent_log(AGENT_LOG_WARN,
                  "dropped %d tool call(s) past the per-turn cap of %d",
                  s->dropped, (i32)AGENT_MAX_TOOL_CALLS);
    if (s->bad_events && !s->text.n && !s->count && !s->reason_bytes) {
        snprintf(err, err_cap,
                 "the provider sent %zu event(s) arqan could not "
                 "read",
                 s->bad_events);
        return -1;
    }
    if (response_empty(s) && p->stop != PROVIDER_STOP_END) {
        snprintf(err, err_cap, "%s", provider_stop_text(p->stop));
        return -1;
    }
    if (response_empty(s)) {
        snprintf(err, err_cap, "the provider returned an empty response");
        return PROVIDER_EMPTY;
    }

    anth_close_thinking(s);
    buf_putc(&s->anth_blocks, ']');
    Str text = buf_finish(&s->text);
    Str anth_blocks = buf_finish(&s->anth_blocks);
    if (!buf_ok(&s->anth_blocks)) {
        snprintf(err, err_cap, "out of memory storing Anthropic thinking");
        return -1;
    }
    Str text_dup = str_dup(p->persist, text);
    if (text.n && !text_dup.p) {
        snprintf(err, err_cap, "out of memory storing the reply");
        return -1;
    }

    i32 calls = 0;
    for (i32 i = 0; i < s->count; i++)
        if (s->used[i] && s->name[i].p) calls++;

    Str *thinking = arena_new(scratch, Str, (size_t)calls + 1);
    if (!thinking) {
        snprintf(err, err_cap, "out of memory storing Anthropic thinking");
        return -1;
    }
    for (i32 i = 0; i <= calls; i++) thinking[i] = (Str){0};
    if (p->cfg->api == API_ANTHROPIC && anth_blocks.n > 2
        && !anth_split_thinking(p, s, anth_blocks, thinking, (size_t)calls)) {
        snprintf(err, err_cap, "out of memory storing Anthropic thinking");
        return -1;
    }

    size_t needed = calls ? (size_t)calls + 1 : 1;
    if (conv_room(p->conv) < needed) {
        snprintf(err, err_cap, "conversation is full (%zu messages)",
                 p->conv->cap);
        return -1;
    }

    if (calls == 0) {
        size_t head = conv_add(p->conv, M_ASSISTANT, text_dup);
        p->conv->anthropic_thinking[head] = thinking[0];
        return 0;
    }

    size_t head = conv_add_assistant_calls(p->conv, text_dup);
    p->conv->anthropic_thinking[head] = thinking[0];
    i32 emitted = 0;
    for (i32 i = 0; i < s->count; i++) {
        if (!s->used[i] || !s->name[i].p) continue;
        Str id = str_dup(p->persist, s->id[i]);
        Str nm = str_dup(p->persist, s->name[i]);
        Str ag = str_dup(p->persist, buf_finish(&s->args[i]));
        if (!nm.p || (s->id[i].n && !id.p) || (s->args[i].n && !ag.p)) {
            snprintf(err, err_cap, "out of memory storing a tool call");
            return -1;
        }
        emitted++;
        size_t at = conv_add_call(p->conv, p->scratch, id, nm, ag);
        if (at != CONV_NONE)
            p->conv->anthropic_thinking[at] = thinking[emitted];
    }
    return emitted;
}
