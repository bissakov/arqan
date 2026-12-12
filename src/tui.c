#include "agent.h"

#include <dirent.h>
#include <errno.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#define TUI_TRANSCRIPT_CAP  (8u << 20)
#define TUI_MAX_ROWS        4096
#define TUI_BODY_GUTTER     2
#define TUI_MIN_COLS        40
#define TUI_MIN_ROWS        12
#define TUI_OUT_CAP         (1u << 16)
#define TUI_SEL_ROWS        512
#define TUI_SEL_ROW_BYTES   2048
#define TUI_SEL_BYTES       (1u << 16)
#define TUI_SEL_PAD         '\x1f'
#define TUI_VIEW_BYTES      AGENT_RESP_BUF
#define TUI_VIEW_RUNS       YHL_RUN_MAX
#define TUI_POPUP_ROWS      8
#define TUI_PICK_MIN_ROWS   4
#define TUI_PICK_SEARCH_MIN 10
#define TUI_QUEUED_NOTICE   "message queued; " TUI_KEY_ESC " cancels it"
#define TUI_PATH_ENTS       256
#define TUI_PATH_SLOT       512
#define TUI_PATH_DEPTH      12

_Static_assert(TUI_STATUS_N + 1 == AGENT_STATUS_FIELDS,
               "status preference mask must cover every field");

/* INVARIANT: the status_fields setting keeps TuiStatusItem i at bit
 * k_status_bit[i]. Bit 3 held the retired thinking budget field; never reuse
 * it, or saved settings show the wrong fields. */
static const u8 k_status_bit[TUI_STATUS_N] = {0, 1, 2, 4,  5, 6,
                                              7, 8, 9, 10, 11};
#define TUI_PATH_SCAN     20000
#define TUI_PICK_QUERY    64
#define TUI_FIND_QUERY    128
#define TUI_FIND_ROW_HITS 64
#define TUI_ASK_MAX       AGENT_MAX_REASONING_TEMPLATE
#define TUI_MAX_SPANS     4096
#define TUI_MAX_SYNTAX    16384
#define TUI_CKPTS         4096
#define TUI_MAX_ZONES     512
#define TUI_MAX_PINS      512
#define TUI_MAX_USERS     512
#define TUI_MAX_NESTS     512
#define TUI_NEST_CELLS    3


#define S_RESET  "\033[0m"
#define S_BOLD   "\033[1m"
#define S_NOBOLD "\033[22m"
#define S_ITALIC "\033[3m"

enum { SEL_JOIN_BREAK, SEL_JOIN_GAP, SEL_JOIN_TIGHT };

typedef struct {
    struct termios original_termios;
    struct sigaction original_winch;
    b8 raw;
    b8 tty;
    b8 fullscreen;
    b8 suspended;
    b8 editing;
    b8 busy;
    b8 input_eof;
    b8 color;
    b8 cursor_tinted;
    b8 pasting;
    b8 paste_cr;
    b8 detached;
    Str model;
    Str provider;
    Str reasoning_effort;
    b8 reasoning_levels;
    AgentMode mode;
    PermissionPolicy permissions;
    Str base_url;
    b8 ask;
    b8 ask_secret;
    char cwd_buf[4096];
    Str cwd;
    size_t context_tokens;
    b8 context_known;
    b8 context_exact;
    size_t context_window;
    size_t todo_done, todo_total;
    f64 cache_opened_s;
    i64 cache_painted_s;
    b8 status_visible[TUI_STATUS_N];
    char status[32];

    char activity[48];
    size_t activity_n;
    f64 activity_started;
    f64 activity_turn;
    size_t activity_received;
    b8 activity_receiving;
    size_t transcript_n;
    size_t pend_nl;
    size_t trail_nl;
    b8 wrote_any;
    size_t scroll_rows;
    size_t scroll_cols;

    size_t wrap_cols;
    size_t wrap_scanned;
    size_t wrap_rows;
    size_t ckpt_off[TUI_CKPTS];
    size_t ckpt_n;
    size_t ckpt_step;

    size_t span_a[TUI_MAX_SPANS];
    size_t span_b[TUI_MAX_SPANS];
    u8 span_k[TUI_MAX_SPANS];
    size_t span_head;
    size_t span_n;

    size_t syntax_a[TUI_MAX_SYNTAX];
    size_t syntax_b[TUI_MAX_SYNTAX];
    u8 syntax_k[TUI_MAX_SYNTAX];
    size_t syntax_head;
    size_t syntax_n;
    u64 transcript_epoch;

    size_t user_a[TUI_MAX_USERS];
    size_t user_b[TUI_MAX_USERS];
    size_t user_n;
    size_t user_open_a;
    b8 user_open;
    size_t nest_a[TUI_MAX_NESTS];
    size_t nest_b[TUI_MAX_NESTS];
    size_t nest_n;
    b8 nest_open;
    size_t zone_a[TUI_MAX_ZONES];
    size_t zone_b[TUI_MAX_ZONES];
    u32 zone_id[TUI_MAX_ZONES];
    size_t zone_n;
    u32 zone_open;
    size_t zone_open_a;
    u32 click_down;
    u32 click_id;
    u32 hover_id;

    size_t pin_off[TUI_MAX_PINS];
    u32 pin_id[TUI_MAX_PINS];
    size_t pin_n;

    u32 anchor_id;
    b8 anchor_is_pin;
    size_t anchor_below;
    size_t anchor_scroll;

    volatile sig_atomic_t *interrupt;
    f64 last_paint;
    size_t painted_rows;
    size_t painted_cols;
    u64 row_hash[TUI_MAX_ROWS];
    b8 frame_valid;
    b8 size_warning;
    size_t bar_first, bar_total, bar_visible;
    b8 bar_valid;
    size_t input_n;
    size_t input_cur;

    size_t queued_n;
    size_t input_top;
    size_t goal_col;
    b8 goal_col_valid;
    size_t kill_n;
    const TuiCmd *cmds;
    const TuiMark *marks;
    size_t cmd_n;
    const TuiAlias *aliases;
    size_t alias_n;
    u16 comp_idx[AGENT_MAX_POPUP];
    b8 path_mode;
    TuiCmd path_ents[TUI_PATH_ENTS];
    char path_slot[TUI_PATH_ENTS][TUI_PATH_SLOT];
    u8 path_rank[TUI_PATH_ENTS];
    u16 path_depth[TUI_PATH_ENTS];
    u16 path_ord[TUI_PATH_ENTS];
    size_t path_n;
    size_t path_at;

    size_t attach_n;

    b8 justify;
    AgentIgnore ignore;
    size_t comp_n;
    size_t comp_sel;
    b8 pick_end;
    b8 comp_dismissed;

    b8 esc_armed;

    char notice[160];
    size_t notice_n;

    b8 picking;
    size_t keep_off;
    Str setup_hint;

    History *hist;
    size_t draft_n;

    b8 hist_nav;

    u16 row_text_n[TUI_SEL_ROWS];
    u16 row_text_w[TUI_SEL_ROWS];

    size_t row_src[TUI_SEL_ROWS];
    u16 row_lead[TUI_SEL_ROWS];
    u8 row_join[TUI_SEL_ROWS];

    b8 find_open;
    b8 find_follow;
    void (*find_expand)(void *ud);
    void *find_expand_ud;
    b8 find_wrapped;
    char find_q[TUI_FIND_QUERY];
    size_t find_q_n;
    size_t find_cur;
    size_t find_count;
    size_t find_index;
    size_t find_scanned;
    u64 find_epoch;

    size_t view_first_off;
    size_t view_end_off;
    b8 sel_active;
    b8 sel_drag;
    size_t sel_ar, sel_ac;
    size_t sel_br, sel_bc;
    char sel_text[TUI_SEL_BYTES];
    f64 copy_notice;
    b8 tmux_copy_hinted;
    char out[TUI_OUT_CAP];
    size_t out_n;
} TuiState;

typedef struct {
    char transcript[TUI_TRANSCRIPT_CAP];
    char input[AGENT_LINE_BUF];
    char queued[AGENT_LINE_BUF];
    char draft[AGENT_LINE_BUF];
    char kill[AGENT_LINE_BUF];
    char attach[AGENT_MAX_PATH];
    char view[TUI_VIEW_BYTES];

    u32 view_syn_a[TUI_VIEW_RUNS];
    u32 view_syn_b[TUI_VIEW_RUNS];
    u8 view_syn_k[TUI_VIEW_RUNS];
    char row_text[TUI_SEL_ROWS][TUI_SEL_ROW_BYTES];
} TuiBulk;

typedef struct {
    b8 batch;
} TuiPaint;

static TuiPaint g_paint;

static TuiState g_tui;
static TuiBulk g_bulk;
static volatile sig_atomic_t g_winch = 0;

typedef struct {
    b8 active;
    b8 modal;
    b8 close_down;
    char title[128];
    size_t title_n;
    size_t text_n;
    size_t syn_n;
    size_t start_line;
    size_t top;
    size_t wrap_cols;
    size_t total_rows;
    size_t total_lines;
    size_t ckpt_off[TUI_CKPTS];
    size_t ckpt_line[TUI_CKPTS];
    size_t ckpt_n;
    size_t ckpt_step;
    size_t diff_a[2], diff_b[2];
    size_t diff_n;
    size_t muted_a[2], muted_b[2];
    size_t muted_n;
    size_t top_row, left_col, right_col, bottom_row;
    b8 paint;
} View;

static View g_view;
static b8 view_locks_row(size_t row) {
    return g_view.active && !g_view.paint && row >= g_view.top_row
           && row <= g_view.bottom_row;
}


static void view_unlock(void) {
    g_view.top_row = 1;
    g_view.bottom_row = 0;
}

static void on_winch(i32 sig) {
    (void)sig;
    g_winch = 1;
}


static void flush_out(void) {
    size_t off = 0;
    while (off < g_tui.out_n) {
        ssize_t w = write(STDOUT_FILENO, g_tui.out + off, g_tui.out_n - off);
        if (w > 0) {
            off += (size_t)w;
            continue;
        }
        if (w < 0 && errno == EINTR) continue;
        break;
    }
    g_tui.out_n = 0;
}

static void put_raw(const char *s, size_t n) {
    while (n) {
        size_t room = TUI_OUT_CAP - g_tui.out_n;
        if (!room) {
            flush_out();
            room = TUI_OUT_CAP;
        }
        size_t take = n < room ? n : room;
        memcpy(g_tui.out + g_tui.out_n, s, take);
        g_tui.out_n += take;
        s += take;
        n -= take;
    }
}

static void put_str(const char *s) {
    put_raw(s, strlen(s));
}
static void style(const char *s) {
    if (g_tui.color) put_str(s);
}

static void put_reset(void) {
    const char *page = g_tui.color && g_tui.fullscreen ? theme_page() : "";
    put_str(*page ? page : S_RESET);
}

static void style_reset(void) {
    if (g_tui.color) put_reset();
}

static void cursor_tint(void) {
    const char *tint = g_tui.color && g_tui.fullscreen ? theme_cursor() : "";
    if (*tint) {
        put_str(tint);
        g_tui.cursor_tinted = true;
    } else if (g_tui.cursor_tinted) {
        put_str("\033]112\a");
        g_tui.cursor_tinted = false;
    }
}


static void frame_begin(void) {
    put_str("\033[?2026h");
}

static void frame_end(void) {
    put_str("\033[?2026l");
    flush_out();
}

static void snap_seek(size_t row, size_t col);
static void put_text(const char *s, size_t n);
static void nl_commit(void);
static void transcript_put(Str s);
static void images_forget(void);
static void images_send_wanted(void);
static b8 image_terminal(void);

static Str provider_from_url(Str url) {
    size_t start = 0;
    for (size_t i = 0; i + 2 < url.n; i++) {
        if (url.p[i] == ':' && url.p[i + 1] == '/' && url.p[i + 2] == '/') {
            start = i + 3;
            break;
        }
    }
    size_t end = start;
    while (end < url.n && url.p[end] != '/' && url.p[end] != ':') end++;
    Str host = {url.p + start, end - start};
    if (str_eq(host, STR("api.openai.com"))) return STR("openai");
    if (str_eq(host, STR("openrouter.ai"))) return STR("openrouter");
    if (str_eq(host, STR("localhost")) || str_eq(host, STR("127.0.0.1")))
        return STR("local");
    return host.n ? host : STR("unknown");
}

static void capture_cwd(void) {
    char full[sizeof g_tui.cwd_buf];
    if (!getcwd(full, sizeof full)) {
        memcpy(g_tui.cwd_buf, "?", 2);
        g_tui.cwd = STR("?");
        return;
    }
    const char *home = getenv("HOME");
    size_t home_n = home ? strlen(home) : 0;
    if (home_n && !strncmp(full, home, home_n)
        && (full[home_n] == '/' || full[home_n] == '\0')) {
        i32 n =
            snprintf(g_tui.cwd_buf, sizeof g_tui.cwd_buf, "~%s", full + home_n);
        g_tui.cwd = (Str){g_tui.cwd_buf, n > 0 ? (size_t)n : 0};
    } else {
        size_t n = strlen(full);
        memcpy(g_tui.cwd_buf, full, n + 1);
        g_tui.cwd = (Str){g_tui.cwd_buf, n};
    }
}

static void terminal_size(size_t *rows, size_t *cols) {
    struct winsize ws = {0};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
        *rows = (size_t)ws.ws_row;
        *cols = (size_t)ws.ws_col;
    } else {
        *rows = 24;
        *cols = 80;
    }
}

static void screen_size(size_t *rows, size_t *cols) {
    terminal_size(rows, cols);
    if (*rows == 0) *rows = 24;
    if (*cols == 0) *cols = 80;
    if (*rows < 4) *rows = 4;
    if (*rows > TUI_MAX_ROWS) *rows = TUI_MAX_ROWS;
    if (*cols < 8) *cols = 8;
}

static void cursor_move(size_t row, size_t col) {
    char seq[48];
    i32 n = snprintf(seq, sizeof seq, "\033[%zu;%zuH", row, col);
    if (n > 0) put_raw(seq, (size_t)n);
}

static void cup(size_t row, size_t col) {
    cursor_move(row, col);
    snap_seek(row, col);
}


static size_t glyph(const char *s, size_t n, i32 *width) {
    if (n == 0) {
        *width = 0;
        return 0;
    }
    u8 c = (u8)s[0];
    if (c < 0x80) {
        *width = 1;
        return 1;
    }
    u32 cp = 0;
    size_t used = utf8_decode(s, n, &cp);
    if (used == 0) {
        *width = 1;
        return 1;
    }
    i32 w = agent_width(cp);

    if (w == 0 && cp < 0xA0) w = 1;
    *width = w;
    return used;
}

static size_t prev_glyph(const char *s, size_t at) {
    if (at == 0) return 0;
    size_t p = at - 1;
    while (p > 0 && ((u8)s[p] & 0xc0u) == 0x80u) p--;
    return p;
}

static size_t next_glyph(const char *s, size_t n, size_t at) {
    if (at >= n) return n;
    i32 width = 0;
    size_t used = glyph(s + at, n - at, &width);
    (void)width;
    return at + (used ? used : 1);
}

static struct {
    size_t row;
    size_t col;
    b8 pad;
} g_cap;

static size_t row_byte_at(size_t r, size_t cell, size_t *reached) {
    const char *p = g_bulk.row_text[r];
    size_t n = g_tui.row_text_n[r], bytes = 0, col = 0;
    while (bytes < n && col < cell) {
        i32 width = 0;
        size_t used = glyph(p + bytes, n - bytes, &width);
        col += width > 0 ? (size_t)width : 0;
        bytes += used;
    }
    *reached = col;
    return bytes;
}

static void snap_seek(size_t row, size_t col) {
    g_cap.row = row && row <= TUI_SEL_ROWS ? row : 0;
    g_cap.col = col ? col - 1 : 0;
    if (!g_cap.row) return;
    size_t r = g_cap.row - 1;
    if (g_cap.col < g_tui.row_text_w[r]) {
        size_t reached = 0;
        size_t bytes = row_byte_at(r, g_cap.col, &reached);
        g_tui.row_text_n[r] = (u16)bytes;
        g_tui.row_text_w[r] = (u16)reached;
    }
    while (g_tui.row_text_w[r] < g_cap.col
           && (size_t)g_tui.row_text_n[r] + 1 < TUI_SEL_ROW_BYTES) {
        g_bulk.row_text[r][g_tui.row_text_n[r]++] = ' ';
        g_tui.row_text_w[r]++;
    }
}

static void snap_put(const char *s, size_t used, size_t width) {
    if (g_cap.row) {
        size_t r = g_cap.row - 1;
        if ((size_t)g_tui.row_text_n[r] + used < TUI_SEL_ROW_BYTES
            && (size_t)g_tui.row_text_w[r] + width < 0xffffu) {
            memcpy(g_bulk.row_text[r] + g_tui.row_text_n[r], s, used);
            g_tui.row_text_n[r] = (u16)((size_t)g_tui.row_text_n[r] + used);
            g_tui.row_text_w[r] = (u16)((size_t)g_tui.row_text_w[r] + width);
        }
    }
    g_cap.col += width;
}


static void row_meta_reset(void) {
    memset(g_tui.row_src, 0xff, sizeof g_tui.row_src);
    memset(g_tui.row_lead, 0, sizeof g_tui.row_lead);
    memset(g_tui.row_join, SEL_JOIN_BREAK, sizeof g_tui.row_join);
}

static void sel_norm(size_t *r0, size_t *c0, size_t *r1, size_t *c1) {
    b8 forward =
        g_tui.sel_ar < g_tui.sel_br
        || (g_tui.sel_ar == g_tui.sel_br && g_tui.sel_ac <= g_tui.sel_bc);
    *r0 = forward ? g_tui.sel_ar : g_tui.sel_br;
    *c0 = forward ? g_tui.sel_ac : g_tui.sel_bc;
    *r1 = forward ? g_tui.sel_br : g_tui.sel_ar;
    *c1 = (forward ? g_tui.sel_bc : g_tui.sel_ac) + 1;
}

static void sel_row_range(size_t screen_row, size_t *c0, size_t *c1) {
    *c0 = 0;
    *c1 = 0;
    if (!g_tui.sel_active || !screen_row) return;
    size_t r0, s0, r1, s1;
    sel_norm(&r0, &s0, &r1, &s1);
    size_t r = screen_row - 1;
    if (r < r0 || r > r1) return;
    *c0 = r == r0 ? s0 : 0;
    *c1 = r == r1 ? s1 : (size_t)-1;
}

static void put_text(const char *s, size_t n) {
    size_t sel_c0 = 0, sel_c1 = 0;
    sel_row_range(g_cap.row, &sel_c0, &sel_c1);
    b8 reverse = false;
    for (size_t i = 0; i < n;) {
        i32 width = 0;
        size_t used = glyph(s + i, n - i, &width);
        b8 selected = g_cap.col >= sel_c0 && g_cap.col < sel_c1;
        if (selected != reverse) {
            put_str(selected ? "\033[7m" : "\033[27m");
            reverse = selected;
        }
        put_raw(s + i, used);
        if (g_cap.pad)
            snap_put((const char[]){TUI_SEL_PAD}, 1, 1);
        else
            snap_put(s + i, used, width > 0 ? (size_t)width : 0);
        i += used;
    }
    if (reverse) put_str("\033[27m");
}


static void paint_sel_tail(size_t screen_row, size_t screen_cols) {
    size_t c0, c1;
    sel_row_range(screen_row, &c0, &c1);
    if (c1 > screen_cols) c1 = screen_cols;
    size_t start = g_cap.col > c0 ? g_cap.col : c0;
    if (start >= c1) return;
    cup(screen_row, start + 1);
    for (size_t i = start; i < c1; i++) put_text(" ", 1);
}

static size_t sel_extract(char *out, size_t cap) {
    if (!g_tui.sel_active || cap == 0) return 0;
    size_t r0, c0, r1, c1, n = 0;
    sel_norm(&r0, &c0, &r1, &c1);
    if (r1 >= TUI_SEL_ROWS) r1 = TUI_SEL_ROWS - 1;
    for (size_t r = r0; r <= r1; r++) {
        size_t reached = 0;
        size_t from = r == r0 ? c0 : 0;
        if (from < g_tui.row_lead[r]) from = g_tui.row_lead[r];
        size_t a = row_byte_at(r, from, &reached);
        size_t b = row_byte_at(r, r == r1 ? c1 : (size_t)-1, &reached);
        while (b > a && g_bulk.row_text[r][b - 1] == ' ') b--;
        for (size_t i = a; i < b && n + 1 < cap; i++)
            if (g_bulk.row_text[r][i] != TUI_SEL_PAD)
                out[n++] = g_bulk.row_text[r][i];
        if (r == r1 || n + 1 >= cap) continue;
        if (g_tui.row_join[r] == SEL_JOIN_BREAK)
            out[n++] = '\n';
        else if (g_tui.row_join[r] == SEL_JOIN_GAP)
            out[n++] = ' ';
    }
    while (n && (out[n - 1] == '\n' || out[n - 1] == ' ')) n--;
    return n;
}

static void b64_put(const u8 *p, size_t n) {
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                            "abcdefghijklmnopqrstuvwxyz0123456789+/";
    char q[4];
    size_t i = 0;
    for (; i + 3 <= n; i += 3) {
        u32 v = (u32)p[i] << 16 | (u32)p[i + 1] << 8 | (u32)p[i + 2];
        q[0] = t[v >> 18 & 63];
        q[1] = t[v >> 12 & 63];
        q[2] = t[v >> 6 & 63];
        q[3] = t[v & 63];
        put_raw(q, 4);
    }
    if (i < n) {
        b8 two = i + 1 < n;
        u32 v = (u32)p[i] << 16 | (two ? (u32)p[i + 1] << 8 : 0u);
        q[0] = t[v >> 18 & 63];
        q[1] = t[v >> 12 & 63];
        q[2] = two ? t[v >> 6 & 63] : '=';
        q[3] = '=';
        put_raw(q, 4);
    }
}

/* NOTE: tmux 3.7c drops an OSC 52 that reaches it before it has redrawn the
 * pane after `\033[?2026l`, and every frame ends with one, so under tmux the
 * copy goes through tmux itself and OSC 52 is only the fallback. */
static TuiCopyResult copy_send(Str text) {
    b8 via_tmux = getenv("TMUX") != NULL;
    if (via_tmux && clipboard_tmux_write(text)) return TUI_COPY_DONE;
    put_str("\033]52;c;");
    b64_put((const u8 *)text.p, text.n);
    put_str("\a");
    flush_out();
    return via_tmux ? TUI_COPY_TMUX_UNCONFIRMED : TUI_COPY_DONE;
}

static void copy_acknowledge(TuiCopyResult result) {
    g_tui.copy_notice = agent_now_seconds() + 2.0;
    if (result != TUI_COPY_TMUX_UNCONFIRMED || g_tui.tmux_copy_hinted) return;
    g_tui.tmux_copy_hinted = true;
    tui_notice(AGENT_TMUX_COPY_NOTICE);
}


static void sel_copy(void) {
    size_t n = sel_extract(g_tui.sel_text, sizeof g_tui.sel_text);
    if (!n) return;
    copy_acknowledge(copy_send((Str){g_tui.sel_text, n}));
}

static void sel_clear(void) {
    if (!g_tui.sel_active && !g_tui.sel_drag) return;
    g_tui.sel_active = false;
    g_tui.sel_drag = false;
    g_tui.bar_valid = false;
}

static void sel_point(i32 mouse_row, i32 mouse_col, size_t *row, size_t *col) {
    size_t rows = g_tui.painted_rows ? g_tui.painted_rows : 1;
    size_t cols = g_tui.painted_cols ? g_tui.painted_cols : 1;
    if (rows > TUI_SEL_ROWS) rows = TUI_SEL_ROWS;
    size_t r = mouse_row > 1 ? (size_t)mouse_row - 1 : 0;
    size_t c = mouse_col > 1 ? (size_t)mouse_col - 1 : 0;
    *row = r < rows ? r : rows - 1;
    *col = c < cols ? c : cols - 1;
}

static void sel_begin(i32 mouse_row, i32 mouse_col) {
    sel_point(mouse_row, mouse_col, &g_tui.sel_ar, &g_tui.sel_ac);
    g_tui.sel_br = g_tui.sel_ar;
    g_tui.sel_bc = g_tui.sel_ac;
    g_tui.sel_active = false;
    g_tui.sel_drag = true;
    g_tui.bar_valid = false;
}

static void sel_extend(i32 mouse_row, i32 mouse_col) {
    if (!g_tui.sel_drag) return;
    sel_point(mouse_row, mouse_col, &g_tui.sel_br, &g_tui.sel_bc);
    g_tui.sel_active =
        g_tui.sel_br != g_tui.sel_ar || g_tui.sel_bc != g_tui.sel_ac;
    g_tui.bar_valid = false;
}

static void sel_finish(void) {
    if (g_tui.sel_drag && g_tui.sel_active) sel_copy();
    g_tui.sel_drag = false;
}

/* ---- line breaking -------------------------------------------------------
 * One breaker feeds the row index, the row painter and the composer's cursor
 * arithmetic, so the three can never disagree about where a row ends.
 *
 * A break happens between words: `end` is the last byte painted and `next` is
 * where the following row starts, and the spaces between them belong to
 * neither, since a row that begins on the space its predecessor broke at is
 * indented by an accident of the width. A word wider than the line still
 * breaks inside itself, since the alternative is a row that cannot be shown.
 */
typedef struct {
    size_t end;
    size_t next;
    size_t width;
    b8 hard;
} Row;

static size_t skip_spaces(Str s, size_t i) {
    while (i < s.n && s.p[i] == ' ') i++;
    return i;
}

static Row row_break(Str s, size_t from, size_t cols, size_t col0) {
    size_t col = col0;
    size_t sp = SIZE_MAX;
    size_t sp_col = 0;
    b8 word = false;
    Row brk = {0};
    b8 have_brk = false;
    for (size_t i = from; i < s.n;) {
        if (s.p[i] == '\n') return (Row){i, i + 1, col - col0, true};
        i32 gw = 0;
        size_t used = glyph(s.p + i, s.n - i, &gw);
        size_t w = gw > 0 ? (size_t)gw : 0;

        if (w && col > 0 && col + w > cols && i > from) {
            if (s.p[i] == ' ') {
                size_t at = sp == SIZE_MAX ? i : sp;
                size_t at_col = sp == SIZE_MAX ? col : sp_col;
                return (Row){at, skip_spaces(s, at), at_col - col0, false};
            }
            if (have_brk) return brk;
            return (Row){i, i, col - col0, false};
        }
        if (s.p[i] == ' ') {
            if (sp == SIZE_MAX) {
                sp = i;
                sp_col = col;
            }
        } else {
            if (sp != SIZE_MAX && word) {
                brk = (Row){sp, i, sp_col - col0, false};
                have_brk = true;
            }
            sp = SIZE_MAX;
            word = true;
        }
        i += used;
        col += w;
    }
    return (Row){s.n, s.n, col - col0, true};
}


static size_t text_rows(Str s, size_t cols, size_t prompt_cells, size_t cursor,
                        size_t *cursor_row, size_t *cursor_col) {
    size_t row = 0, col0 = prompt_cells;
    for (size_t i = 0;;) {
        Row r = row_break(s, i, cols, col0);
        if (cursor_row && cursor >= i && cursor <= r.end) {
            *cursor_row = row;
            size_t at = col0;
            for (size_t j = i; j < cursor;) {
                i32 w = 0;
                size_t used = glyph(s.p + j, s.n - j, &w);
                j += used;
                at += w > 0 ? (size_t)w : 0;
            }
            *cursor_col = at;
        } else if (cursor_row && cursor > r.end && cursor < r.next) {
            *cursor_row = row;
            *cursor_col = col0 + r.width;
        }
        if (r.hard && r.end >= s.n) break;
        i = r.next;
        row++;
    }
    return row + 1;
}


static size_t row_col_off(Str s, size_t cols, size_t prompt_cells,
                          size_t want_row, size_t want_col) {
    size_t row = 0, col0 = prompt_cells;
    for (size_t i = 0;;) {
        Row r = row_break(s, i, cols, col0);
        if (row == want_row) {
            size_t at = col0, j = i;
            while (j < r.end) {
                i32 w = 0;
                size_t used = glyph(s.p + j, s.n - j, &w);
                size_t cw = w > 0 ? (size_t)w : 0;
                if (at + cw > want_col) break;
                at += cw;
                j += used;
            }
            return j;
        }
        if (r.hard && r.end >= s.n) return s.n;
        i = r.next;
        row++;
    }
}

static size_t put_safe_clipped(Str s, size_t max_cells, size_t *used_cells) {
    size_t cells = 0;
    size_t i = 0;
    for (; i < s.n;) {
        unsigned char c = (unsigned char)s.p[i];
        if (c < 0x20 || c == 0x7f) {
            i++;
            continue;
        }
        i32 width = 0;
        size_t used = glyph(s.p + i, s.n - i, &width);
        size_t w = width > 0 ? (size_t)width : 0;
        if (cells + w > max_cells) break;
        put_text(s.p + i, used);
        cells += w;
        i += used;
    }
    if (used_cells) *used_cells += cells;
    return i;
}

static void put_status_field(Str field, const char *field_style,
                             size_t body_cols, size_t *used, b8 *have_field) {
    if (!field.n || *used >= body_cols) return;
    if (*have_field) {
        if (body_cols - *used <= 3) return;
        style(theme_sgr(THEME_MUTED));
        put_safe_clipped(STR(" · "), body_cols - *used, used);
    }
    style(field_style);
    put_safe_clipped(field, body_cols - *used, used);
    *have_field = true;
}

static size_t status_field_cells(Str field) {
    return field.n ? 3 + tui_text_cells(field) : 0;
}

static Str cwd_last_dir(Str cwd) {
    for (size_t i = cwd.n; i > 0; i--)
        if (cwd.p[i - 1] == '/' && i < cwd.n)
            return (Str){cwd.p + i, cwd.n - i};
    return cwd;
}

static Str cwd_abbreviated(Str cwd, char *buf, size_t cap) {
    if (cwd.n > cap) return cwd;
    Str last = cwd_last_dir(cwd);
    size_t parents = (size_t)(last.p - cwd.p);
    size_t n = 0;
    for (size_t i = 0; i < parents;) {
        size_t end = i;
        while (end < parents && cwd.p[end] != '/') end++;
        size_t keep = end > i && cwd.p[i] == '.' ? 1 : 0;
        if (i + keep < end) {
            i32 width = 0;
            keep += glyph(cwd.p + i + keep, end - i - keep, &width);
        }
        memcpy(buf + n, cwd.p + i, keep);
        n += keep;
        buf[n++] = '/';
        i = end + 1;
    }
    memcpy(buf + n, last.p, last.n);
    return (Str){buf, n + last.n};
}

static Str fit_status_cwd(Str cwd, size_t cells, char *buf, size_t cap) {
    if (tui_text_cells(cwd) <= cells) return cwd;
    Str abbreviated = cwd_abbreviated(cwd, buf, cap);
    if (tui_text_cells(abbreviated) <= cells) return abbreviated;
    return cwd_last_dir(cwd);
}

static void pad_row(size_t used, size_t cols) {
    while (used++ < cols) put_raw(" ", 1);
}

enum {
    ROW_PLAIN = 1,
    ROW_COMPOSER,
    ROW_STATUS,
    ROW_USER,
    ROW_REASON,
    ROW_DIM,
    ROW_MUTED,
    ROW_TOOL,
    ROW_RESULT,
    ROW_ERROR,
    ROW_NOTICE,
    ROW_POPUP,
    ROW_WELCOME_ART,
    ROW_WELCOME_TEXT,
    ROW_HEADING,
    ROW_CODE,
    ROW_QUOTE,
    ROW_ZONE,
    ROW_ZONE_HOVER,
    ROW_SOURCE,
    ROW_DIFF_ADD,
    ROW_DIFF_DEL,
    ROW_DIFF_ADD_CHANGED,
    ROW_DIFF_DEL_CHANGED,
    ROW_BOLD,
    ROW_EMPH,
    ROW_MONO,
    ROW_MARKER,
    ROW_STRIKE,
    ROW_IMAGE,
    ROW_DIFF_ADD_SIGN,
    ROW_DIFF_DEL_SIGN
};

static b8 kind_is_block(u8 kind) {
    return kind && kind < ROW_BOLD;
}

static b8 kind_is_diff(u8 kind) {
    return kind >= ROW_DIFF_ADD && kind <= ROW_DIFF_DEL_CHANGED;
}

static u8 diff_line_kind(u8 kind) {
    return kind == ROW_DIFF_ADD_CHANGED   ? ROW_DIFF_ADD
           : kind == ROW_DIFF_DEL_CHANGED ? ROW_DIFF_DEL
                                          : kind;
}

static ThemeSlot diff_bg(u8 kind) {
    switch (kind) {
        case ROW_DIFF_ADD: return THEME_DIFF_ADD_BG;
        case ROW_DIFF_ADD_CHANGED: return THEME_DIFF_ADD_CHANGED_BG;
        case ROW_DIFF_DEL_CHANGED: return THEME_DIFF_DEL_CHANGED_BG;
        default: return THEME_DIFF_DEL_BG;
    }
}

static void put_kind_style(u8 kind) {
    ThemeSlot bg = THEME_SLOT_N, fg;
    const char *attr = NULL;
    switch (kind) {
        case ROW_USER:
            bg = THEME_USER_BG;
            fg = THEME_TEXT;
            break;
        case ROW_REASON: fg = THEME_MUTED; break;
        case ROW_MUTED: fg = THEME_SUBTLE; break;
        case ROW_TOOL: fg = THEME_WARNING; break;
        case ROW_RESULT: fg = THEME_SUCCESS; break;
        case ROW_ERROR: fg = THEME_ERROR; break;
        case ROW_NOTICE: fg = THEME_WARNING; break;
        case ROW_WELCOME_ART: fg = THEME_ACCENT; break;
        case ROW_WELCOME_TEXT: fg = THEME_MUTED; break;
        case ROW_HEADING: fg = THEME_ACCENT; break;
        case ROW_CODE:
            bg = THEME_CODE_BG;
            fg = THEME_TEXT;
            break;
        case ROW_COMPOSER:
            bg = THEME_PANEL_BG;
            fg = THEME_TEXT;
            break;
        case ROW_ZONE: fg = THEME_LINK; break;
        case ROW_ZONE_HOVER:
            bg = THEME_POPUP_BG;
            fg = THEME_LINK_HOVER;
            break;
        case ROW_QUOTE: fg = THEME_SUBTLE; break;
        case ROW_SOURCE: fg = THEME_TEXT; break;
        case ROW_DIFF_ADD:
        case ROW_DIFF_DEL:
        case ROW_DIFF_ADD_CHANGED:
        case ROW_DIFF_DEL_CHANGED:
            bg = diff_bg(kind);
            fg = THEME_TEXT;
            break;
        case ROW_DIFF_ADD_SIGN:
            bg = THEME_DIFF_ADD_BG;
            fg = THEME_SUCCESS;
            break;
        case ROW_DIFF_DEL_SIGN:
            bg = THEME_DIFF_DEL_BG;
            fg = THEME_ERROR;
            break;
        case ROW_BOLD:
            attr = S_BOLD;
            fg = THEME_TEXT;
            break;
        case ROW_EMPH:
            attr = S_ITALIC;
            fg = THEME_TEXT;
            break;
        case ROW_MONO: fg = THEME_MONO; break;
        case ROW_MARKER: fg = THEME_MARKER; break;
        case ROW_STRIKE: fg = THEME_STRIKE; break;
        case ROW_DIM: fg = THEME_MUTED; break;
        case ROW_PLAIN: fg = THEME_TEXT; break;
        default: return;
    }
    if (bg != THEME_SLOT_N) style(theme_sgr(bg));
    if (attr) style(attr);
    style(theme_sgr(fg));
}

static u64 hash_add(u64 h, const void *data, size_t n) {
    const u8 *p = (const u8 *)data;
    for (size_t i = 0; i < n; i++) {
        // cppcheck-suppress objectIndex
        h ^= p[i];
        h *= UINT64_C(1099511628211);
    }
    return h;
}

static u64 row_hash(Str prefix, Str text, u8 kind) {
    u64 h = UINT64_C(1469598103934665603);
    h = hash_add(h, &kind, sizeof kind);

    if (kind == ROW_COMPOSER) {
        h = hash_add(h, &g_tui.busy, sizeof g_tui.busy);
        h = hash_add(h, &g_tui.ask, sizeof g_tui.ask);
    }
    h = hash_add(h, prefix.p, prefix.n);
    return hash_add(h, text.p, text.n);
}

static b8 row_changed(size_t row, u64 hash, b8 force) {
    if (view_locks_row(row)) return false;
    size_t index = row - 1;
    if (!force && g_tui.row_hash[index] == hash) return false;
    g_tui.row_hash[index] = hash;
    return true;
}

static char lower_ascii(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static b8 str_starts_ci(Str s, Str prefix) {
    if (s.n < prefix.n) return false;
    for (size_t i = 0; i < prefix.n; i++)
        if (lower_ascii(s.p[i]) != lower_ascii(prefix.p[i])) return false;
    return true;
}

static b8 str_contains_ci(Str s, Str needle) {
    if (needle.n > s.n) return false;
    for (size_t i = 0; i + needle.n <= s.n; i++)
        if (str_starts_ci(str_drop(s, i), needle)) return true;
    return false;
}

static b8 str_fuzzy_ci(Str s, Str needle) {
    size_t at = 0;
    for (size_t i = 0; i < s.n && at < needle.n; i++)
        if (lower_ascii(s.p[i]) == lower_ascii(needle.p[at])) at++;
    return at == needle.n;
}


static size_t span_slot(size_t i) {
    return (g_tui.span_head + i) % TUI_MAX_SPANS;
}

static size_t syntax_slot(size_t i) {
    return (g_tui.syntax_head + i) % TUI_MAX_SYNTAX;
}

static void span_add(size_t a, size_t b, u8 kind) {
    size_t last = g_tui.span_n ? span_slot(g_tui.span_n - 1) : 0;
    if (g_tui.span_n && g_tui.span_k[last] == kind && g_tui.span_b[last] == a) {
        g_tui.span_b[last] = b;
        return;
    }
    if (g_tui.span_n == TUI_MAX_SPANS) {
        g_tui.span_head = (g_tui.span_head + 1) % TUI_MAX_SPANS;
        g_tui.span_n--;
    }
    size_t slot = span_slot(g_tui.span_n);
    g_tui.span_a[slot] = a;
    g_tui.span_b[slot] = b;
    g_tui.span_k[slot] = kind;
    g_tui.span_n++;
}

static void spans_shift(size_t delta) {
    size_t drop = 0;
    while (drop < g_tui.span_n && g_tui.span_b[span_slot(drop)] <= delta)
        drop++;
    g_tui.span_head = span_slot(drop);
    g_tui.span_n -= drop;
    for (size_t i = 0; i < g_tui.span_n; i++) {
        size_t slot = span_slot(i);
        g_tui.span_a[slot] =
            g_tui.span_a[slot] > delta ? g_tui.span_a[slot] - delta : 0;
        g_tui.span_b[slot] -= delta;
    }
}

static void syntax_shift(size_t delta) {
    size_t drop = 0;
    while (drop < g_tui.syntax_n && g_tui.syntax_b[syntax_slot(drop)] <= delta)
        drop++;
    g_tui.syntax_head = syntax_slot(drop);
    g_tui.syntax_n -= drop;
    for (size_t i = 0; i < g_tui.syntax_n; i++) {
        size_t slot = syntax_slot(i);
        g_tui.syntax_a[slot] =
            g_tui.syntax_a[slot] > delta ? g_tui.syntax_a[slot] - delta : 0;
        g_tui.syntax_b[slot] -= delta;
    }
}

static void user_add(size_t a, size_t b) {
    if (a >= b) return;
    if (g_tui.user_n == TUI_MAX_USERS) {
        memmove(g_tui.user_a, g_tui.user_a + 1,
                sizeof g_tui.user_a - sizeof g_tui.user_a[0]);
        memmove(g_tui.user_b, g_tui.user_b + 1,
                sizeof g_tui.user_b - sizeof g_tui.user_b[0]);
        g_tui.user_n--;
    }
    g_tui.user_a[g_tui.user_n] = a;
    g_tui.user_b[g_tui.user_n] = b;
    g_tui.user_n++;
}

static void users_shift(size_t delta) {
    size_t w = 0;
    for (size_t i = 0; i < g_tui.user_n; i++) {
        if (g_tui.user_b[i] <= delta) continue;
        g_tui.user_a[w] = g_tui.user_a[i] > delta ? g_tui.user_a[i] - delta : 0;
        g_tui.user_b[w] = g_tui.user_b[i] - delta;
        w++;
    }
    g_tui.user_n = w;
}

static b8 user_at_off(size_t off) {
    size_t lo = 0, hi = g_tui.user_n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (g_tui.user_b[mid] <= off)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < g_tui.user_n && off >= g_tui.user_a[lo];
}

static void nests_shift(size_t delta) {
    size_t w = 0;
    for (size_t i = 0; i < g_tui.nest_n; i++) {
        if (g_tui.nest_b[i] <= delta) continue;
        g_tui.nest_a[w] = g_tui.nest_a[i] > delta ? g_tui.nest_a[i] - delta : 0;
        g_tui.nest_b[w] =
            g_tui.nest_b[i] == SIZE_MAX ? SIZE_MAX : g_tui.nest_b[i] - delta;
        w++;
    }
    g_tui.nest_n = w;
}

static b8 nest_at_off(size_t off) {
    size_t lo = 0, hi = g_tui.nest_n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (g_tui.nest_b[mid] <= off)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < g_tui.nest_n && off >= g_tui.nest_a[lo];
}


static void zone_add(size_t a, size_t b, u32 id) {
    if (a >= b) return;
    if (g_tui.zone_n == TUI_MAX_ZONES) {
        memmove(g_tui.zone_a, g_tui.zone_a + 1,
                sizeof g_tui.zone_a - sizeof g_tui.zone_a[0]);
        memmove(g_tui.zone_b, g_tui.zone_b + 1,
                sizeof g_tui.zone_b - sizeof g_tui.zone_b[0]);
        memmove(g_tui.zone_id, g_tui.zone_id + 1,
                sizeof g_tui.zone_id - sizeof g_tui.zone_id[0]);
        g_tui.zone_n--;
    }
    g_tui.zone_a[g_tui.zone_n] = a;
    g_tui.zone_b[g_tui.zone_n] = b;
    g_tui.zone_id[g_tui.zone_n] = id;
    g_tui.zone_n++;
}


static void pin_add(size_t off, u32 id) {
    if (g_tui.pin_n == TUI_MAX_PINS) {
        memmove(g_tui.pin_off, g_tui.pin_off + 1,
                sizeof g_tui.pin_off - sizeof g_tui.pin_off[0]);
        memmove(g_tui.pin_id, g_tui.pin_id + 1,
                sizeof g_tui.pin_id - sizeof g_tui.pin_id[0]);
        g_tui.pin_n--;
    }
    g_tui.pin_off[g_tui.pin_n] = off;
    g_tui.pin_id[g_tui.pin_n] = id;
    g_tui.pin_n++;
}

static void pins_shift(size_t delta) {
    size_t w = 0;
    for (size_t i = 0; i < g_tui.pin_n; i++) {
        if (g_tui.pin_off[i] < delta) continue;
        g_tui.pin_off[w] = g_tui.pin_off[i] - delta;
        g_tui.pin_id[w] = g_tui.pin_id[i];
        w++;
    }
    g_tui.pin_n = w;
}

static void zones_shift(size_t delta) {
    size_t w = 0;
    for (size_t i = 0; i < g_tui.zone_n; i++) {
        if (g_tui.zone_b[i] <= delta) continue;
        g_tui.zone_a[w] = g_tui.zone_a[i] > delta ? g_tui.zone_a[i] - delta : 0;
        g_tui.zone_b[w] = g_tui.zone_b[i] - delta;
        g_tui.zone_id[w] = g_tui.zone_id[i];
        w++;
    }
    g_tui.zone_n = w;
}


static u32 zone_at_off(size_t off) {
    if (off == SIZE_MAX) return 0;
    size_t lo = 0, hi = g_tui.zone_n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (g_tui.zone_b[mid] <= off)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < g_tui.zone_n && off >= g_tui.zone_a[lo] ? g_tui.zone_id[lo] : 0;
}

/* ---- inline images -------------------------------------------------------
 * PNG images drawn with the kitty graphics protocol through Unicode
 * placeholders. An image is sent to the terminal once, with a virtual
 * placement of `cols` by `rows` cells, and is then drawn by rows of U+10EEEE
 * whose foreground color carries its id. The transcript holds those rows as
 * ordinary text, so an image scrolls and clips like the rows around it; only
 * the painter adds the color and the row marks. The terminal decodes the
 * PNG.
 *
 * A PNG larger than the pixels it is drawn on is sent scaled down to them
 * through thumb_png, and sent again if a wider transcript later draws it at
 * more than 1.5 times what was sent. When the terminal reports no pixel size
 * the box is taken at twice the assumed cell, since a sharp image beats a
 * blurred one. A PNG that cannot be scaled goes out as it is.
 *
 * An image is sent the first time a frame paints one of its rows, right
 * after that frame, so a resumed session sends only what is on screen. Until
 * then its slot is pending and holds the caller's bytes, which stay valid
 * until the transcript is reset.
 *
 * Inside tmux every command goes out through tmux passthrough, and only once
 * tmux has said it can carry them.
 */
#define TUI_IMAGE_RANGES        (AGENT_MAX_MEDIA * 2)
#define TUI_IMAGE_SLOTS         (AGENT_MAX_MEDIA * 2)
#define TUI_IMAGE_CHUNK         3072u
#define TUI_IMAGE_CELL_W        10u
#define TUI_IMAGE_CELL_H        20u
#define TUI_IMAGE_MIN_ROWS      4u
#define TUI_IMAGE_MAX_COLS      256u
#define TUI_IMAGE_UNKNOWN_SCALE 2u
#define TUI_IMAGE_CELL          "\xf4\x8e\xbb\xae"

static const u16 k_image_marks[] = {
    0x0305, 0x030D, 0x030E, 0x0310, 0x0312, 0x033D, 0x033E, 0x033F,
    0x0346, 0x034A, 0x034B, 0x034C, 0x0350, 0x0351, 0x0352, 0x0357,
    0x035B, 0x0363, 0x0364, 0x0365, 0x0366, 0x0367, 0x0368, 0x0369,
    0x036A, 0x036B, 0x036C, 0x036D, 0x036E, 0x036F, 0x0483, 0x0484,
    0x0485, 0x0486, 0x0487, 0x0592, 0x0593, 0x0594, 0x0595, 0x0597,
    0x0598, 0x0599, 0x059C, 0x059D, 0x059E, 0x059F, 0x05A0, 0x05A1,
    0x05A8, 0x05A9, 0x05AB, 0x05AC, 0x05AF, 0x05C4, 0x0610, 0x0611,
    0x0612, 0x0613, 0x0614, 0x0615, 0x0616, 0x0617, 0x0657, 0x0658,
};

#define TUI_IMAGE_MAX_ROWS (sizeof k_image_marks / sizeof k_image_marks[0])

_Static_assert(TUI_IMAGE_SLOTS < 256, "a slot fits the low byte of an id");

typedef struct {
    b8 enabled;
    b8 lost;
    b8 tmux;
    b8 tmux_asked;
    u32 id_base;
    u64 build;

    size_t at_a[TUI_IMAGE_RANGES];
    size_t at_b[TUI_IMAGE_RANGES];
    u16 at_cols[TUI_IMAGE_RANGES];
    u8 at_slot[TUI_IMAGE_RANGES];
    size_t at_n;

    u64 key[TUI_IMAGE_SLOTS];
    u64 used[TUI_IMAGE_SLOTS];
    u16 cols[TUI_IMAGE_SLOTS];
    u16 rows[TUI_IMAGE_SLOTS];
    b8 live[TUI_IMAGE_SLOTS];
    b8 pending[TUI_IMAGE_SLOTS];
    b8 wanted[TUI_IMAGE_SLOTS];
    Str png[TUI_IMAGE_SLOTS];
    u32 src_w[TUI_IMAGE_SLOTS];
    u32 src_h[TUI_IMAGE_SLOTS];
    u32 sent_w[TUI_IMAGE_SLOTS];
    u32 sent_h[TUI_IMAGE_SLOTS];
    b8 any_wanted;
    Arena *work;
    size_t next;
} TuiImages;

static TuiImages g_img;

static u32 image_id(size_t slot) {
    return g_img.id_base | (u32)(slot + 1);
}

static void image_range_add(size_t a, size_t b, size_t slot, size_t cols) {
    if (a >= b) return;
    if (g_img.at_n == TUI_IMAGE_RANGES) {
        memmove(g_img.at_a, g_img.at_a + 1,
                sizeof g_img.at_a - sizeof g_img.at_a[0]);
        memmove(g_img.at_b, g_img.at_b + 1,
                sizeof g_img.at_b - sizeof g_img.at_b[0]);
        memmove(g_img.at_cols, g_img.at_cols + 1,
                sizeof g_img.at_cols - sizeof g_img.at_cols[0]);
        memmove(g_img.at_slot, g_img.at_slot + 1,
                sizeof g_img.at_slot - sizeof g_img.at_slot[0]);
        g_img.at_n--;
    }
    size_t n = g_img.at_n++;
    g_img.at_a[n] = a;
    g_img.at_b[n] = b;
    g_img.at_cols[n] = (u16)cols;
    g_img.at_slot[n] = (u8)slot;
}

static void images_shift(size_t delta) {
    size_t w = 0;
    for (size_t i = 0; i < g_img.at_n; i++) {
        if (g_img.at_a[i] < delta) continue;
        g_img.at_a[w] = g_img.at_a[i] - delta;
        g_img.at_b[w] = g_img.at_b[i] - delta;
        g_img.at_cols[w] = g_img.at_cols[i];
        g_img.at_slot[w] = g_img.at_slot[i];
        w++;
    }
    g_img.at_n = w;
}

static size_t image_at_off(size_t off) {
    if (!g_img.at_n || off == SIZE_MAX) return SIZE_MAX;
    size_t lo = 0, hi = g_img.at_n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (g_img.at_b[mid] <= off)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < g_img.at_n && off >= g_img.at_a[lo] ? lo : SIZE_MAX;
}

static void put_image_mark(size_t n) {
    u32 cp = k_image_marks[n];
    char utf8[2] = {(char)(0xc0u | cp >> 6), (char)(0x80u | (cp & 0x3fu))};
    put_raw(utf8, sizeof utf8);
}

static void paint_image_row(Str text, size_t text_off, size_t image) {
    size_t line = (size_t)g_img.at_cols[image] * 4 + 1;
    size_t rel = text_off - g_img.at_a[image];
    size_t row = rel / line, col = rel % line / 4;
    u32 id = image_id(g_img.at_slot[image]);
    char sgr[32];
    i32 n = snprintf(sgr, sizeof sgr, "\033[38;2;%u;%u;%um", id >> 16 & 255u,
                     id >> 8 & 255u, id & 255u);
    if (n > 0) put_raw(sgr, (size_t)n);
    size_t cells = text.n / 4;
    for (size_t i = 0; i < cells; i++) {
        put_raw(TUI_IMAGE_CELL, 4);
        if (i || row >= TUI_IMAGE_MAX_ROWS) continue;
        put_image_mark(row);
        if (col < TUI_IMAGE_MAX_ROWS) put_image_mark(col);
    }
    put_str("\033[39m");
    g_cap.col += cells;
}

static size_t span_first(size_t off) {
    size_t lo = 0, hi = g_tui.span_n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (g_tui.span_b[span_slot(mid)] <= off)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static u8 span_kind(size_t off) {
    size_t i = span_first(off);
    if (i == g_tui.span_n) return 0;
    size_t slot = span_slot(i);
    return off >= g_tui.span_a[slot] ? g_tui.span_k[slot] : 0;
}

static u8 span_run(size_t off, size_t limit, size_t *end) {
    size_t i = span_first(off);
    u8 kind = 0;
    size_t stop = limit;
    if (i < g_tui.span_n) {
        size_t slot = span_slot(i);
        if (off >= g_tui.span_a[slot]) {
            kind = g_tui.span_k[slot];
            if (g_tui.span_b[slot] < stop) stop = g_tui.span_b[slot];
        } else if (g_tui.span_a[slot] < stop) {
            stop = g_tui.span_a[slot];
        }
    }
    *end = stop;
    return kind;
}


static u64 hash_spans(u64 h, size_t off, size_t n) {
    for (size_t i = span_first(off); i < g_tui.span_n; i++) {
        size_t slot = span_slot(i);
        if (g_tui.span_a[slot] >= off + n) break;
        h = hash_add(h, &g_tui.span_a[slot], sizeof g_tui.span_a[slot]);
        h = hash_add(h, &g_tui.span_b[slot], sizeof g_tui.span_b[slot]);
        h = hash_add(h, &g_tui.span_k[slot], sizeof g_tui.span_k[slot]);
    }
    return h;
}

static size_t syntax_first(size_t off) {
    size_t lo = 0, hi = g_tui.syntax_n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (g_tui.syntax_b[syntax_slot(mid)] <= off)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static u8 syntax_run(size_t off, size_t limit, size_t *end) {
    size_t i = syntax_first(off);
    u8 kind = 0;
    size_t stop = limit;
    if (i < g_tui.syntax_n) {
        size_t slot = syntax_slot(i);
        if (off >= g_tui.syntax_a[slot]) {
            kind = g_tui.syntax_k[slot];
            if (g_tui.syntax_b[slot] < stop) stop = g_tui.syntax_b[slot];
        } else if (g_tui.syntax_a[slot] < stop) {
            stop = g_tui.syntax_a[slot];
        }
    }
    *end = stop;
    return kind;
}

static u64 hash_syntax(u64 h, size_t off, size_t n) {
    for (size_t i = syntax_first(off); i < g_tui.syntax_n; i++) {
        size_t slot = syntax_slot(i);
        if (g_tui.syntax_a[slot] >= off + n) break;
        h = hash_add(h, &g_tui.syntax_a[slot], sizeof g_tui.syntax_a[slot]);
        h = hash_add(h, &g_tui.syntax_b[slot], sizeof g_tui.syntax_b[slot]);
        h = hash_add(h, &g_tui.syntax_k[slot], sizeof g_tui.syntax_k[slot]);
    }
    return h;
}


typedef struct {
    size_t gaps;
    size_t extra;
    size_t seen;
    b8 word;
    b8 pending;
} Just;

static size_t row_gaps(Str text) {
    size_t gaps = 0;
    b8 word = false, in_sp = false;
    for (size_t i = 0; i < text.n; i++) {
        if (text.p[i] == ' ') {
            if (word) in_sp = true;
        } else {
            if (in_sp) gaps++;
            in_sp = false;
            word = true;
        }
    }
    return gaps;
}

static void just_gap(Just *j) {
    size_t take =
        (j->seen + 1) * j->extra / j->gaps - j->seen * j->extra / j->gaps;
    j->seen++;
    g_cap.pad = true;
    while (take--) put_text(" ", 1);
    g_cap.pad = false;
}

static void put_just(const char *p, size_t n, Just *j) {
    if (!j || !j->gaps) {
        put_text(p, n);
        return;
    }
    for (size_t i = 0; i < n;) {
        size_t k = i;
        if (p[i] == ' ') {
            while (k < n && p[k] == ' ') k++;
            put_text(p + i, k - i);
            j->pending = j->word;
        } else {
            while (k < n && p[k] != ' ') k++;
            if (j->pending && j->seen < j->gaps) just_gap(j);
            j->pending = false;
            put_text(p + i, k - i);
            j->word = true;
        }
        i = k;
    }
}

static const char *syntax_style(u8 kind) {
    switch (kind) {
        case YHL_SEM_COMMENT: return theme_sgr(THEME_SYNTAX_COMMENT);
        case YHL_SEM_STRING: return theme_sgr(THEME_SYNTAX_STRING);
        case YHL_SEM_NUMBER: return theme_sgr(THEME_SYNTAX_NUMBER);
        case YHL_SEM_KEYWORD: return theme_sgr(THEME_SYNTAX_KEYWORD);
        case YHL_SEM_TYPE: return theme_sgr(THEME_SYNTAX_TYPE);
        case YHL_SEM_FUNCTION: return theme_sgr(THEME_SYNTAX_FUNCTION);
        case YHL_SEM_BUILTIN: return theme_sgr(THEME_SYNTAX_BUILTIN);
        default: return NULL;
    }
}

/* ---- transcript search ---------------------------------------------------
 * Matching is ASCII case-insensitive: bytes above 0x7f compare exactly, so a
 * UTF-8 query is matched literally rather than half-folded. The query is held
 * as it was typed, since the box shows it back.
 */
static u8 fold(u8 c) {
    return c >= 'A' && c <= 'Z' ? (u8)(c + 32) : c;
}

static b8 find_match_at(size_t off) {
    size_t n = g_tui.find_q_n;
    if (!n || g_tui.transcript_n < n || off > g_tui.transcript_n - n)
        return false;
    for (size_t i = 0; i < n; i++)
        if (fold((u8)g_bulk.transcript[off + i]) != fold((u8)g_tui.find_q[i]))
            return false;
    return true;
}

static size_t find_next_in(size_t from, size_t until) {
    size_t n = g_tui.find_q_n;
    if (!n || g_tui.transcript_n < n) return SIZE_MAX;
    size_t last = g_tui.transcript_n - n;
    if (until && until - 1 < last) last = until - 1;
    u8 lo = fold((u8)g_tui.find_q[0]);
    u8 up = lo >= 'a' && lo <= 'z' ? (u8)(lo - 32) : lo;
    for (size_t i = from; i <= last;) {
        size_t span = last - i + 1;
        const char *base = g_bulk.transcript + i;
        const char *a = memchr(base, lo, span);
        size_t before = a ? (size_t)(a - base) : span;
        const char *b = up != lo ? memchr(base, up, before) : NULL;
        const char *hit = b ? b : a;
        if (!hit) return SIZE_MAX;
        i = (size_t)(hit - g_bulk.transcript);
        if (find_match_at(i)) return i;
        i++;
    }
    return SIZE_MAX;
}

static size_t find_next_at(size_t from) {
    return find_next_in(from, g_tui.transcript_n);
}


#define FIND_BACK_WINDOW (64u << 10)

static size_t find_prev_before(size_t limit) {
    size_t q = g_tui.find_q_n;
    if (!q || !limit) return SIZE_MAX;
    for (size_t hi = limit;;) {
        size_t lo = hi > FIND_BACK_WINDOW ? hi - FIND_BACK_WINDOW : 0;
        size_t from = lo > q - 1 ? lo - (q - 1) : 0;
        size_t best = SIZE_MAX;
        for (size_t i = find_next_in(from, hi); i != SIZE_MAX;
             i = find_next_in(i + 1, hi))
            best = i;
        if (best != SIZE_MAX) return best;
        if (!lo) return SIZE_MAX;
        hi = lo;
    }
}

static size_t find_count_from(size_t from) {
    size_t n = 0;
    for (size_t i = find_next_at(from); i != SIZE_MAX; i = find_next_at(i + 1))
        n++;
    return n;
}


static void find_shift(size_t delta) {
    if (g_tui.find_cur != SIZE_MAX)
        g_tui.find_cur =
            g_tui.find_cur >= delta ? g_tui.find_cur - delta : SIZE_MAX;
    g_tui.find_scanned = SIZE_MAX;
}

static void find_invalidate(void) {
    g_tui.find_cur = SIZE_MAX;
    g_tui.find_index = 0;
    g_tui.find_count = 0;
    g_tui.find_scanned = SIZE_MAX;
}


static struct {
    size_t a[TUI_FIND_ROW_HITS];
    size_t b[TUI_FIND_ROW_HITS];
    b8 cur[TUI_FIND_ROW_HITS];
    size_t n;
    b8 moving;
} g_find;

static void find_row_build(size_t off, size_t len) {
    g_find.n = 0;
    size_t q = g_tui.find_q_n;
    if (!q || off == SIZE_MAX || !g_tui.find_open) return;

    size_t from = off > q - 1 ? off - (q - 1) : 0;
    size_t stop = off + len;
    for (size_t i = find_next_in(from, stop);
         i != SIZE_MAX && g_find.n < TUI_FIND_ROW_HITS;
         i = find_next_in(i + 1, stop)) {
        if (i + q <= off) continue;
        size_t a = i > off ? i - off : 0;
        size_t b = i + q < stop ? i + q - off : len;
        size_t k = g_find.n;

        if (k && g_find.b[k - 1] >= a) {
            if (b > g_find.b[k - 1]) g_find.b[k - 1] = b;
            if (i == g_tui.find_cur) g_find.cur[k - 1] = true;
            continue;
        }
        g_find.a[k] = a;
        g_find.b[k] = b;
        g_find.cur[k] = i == g_tui.find_cur;
        g_find.n = k + 1;
    }
}


static b8 find_row_run(size_t i, size_t max, size_t *len, b8 *current) {
    *len = max;
    *current = false;
    for (size_t k = 0; k < g_find.n; k++) {
        if (i < g_find.a[k]) {
            if (g_find.a[k] - i < *len) *len = g_find.a[k] - i;
            return false;
        }
        if (i < g_find.b[k]) {
            if (g_find.b[k] - i < *len) *len = g_find.b[k] - i;
            *current = g_find.cur[k];
            return true;
        }
    }
    return false;
}

static u64 hash_find_row(u64 h) {
    h = hash_add(h, &g_find.n, sizeof g_find.n);
    for (size_t i = 0; i < g_find.n; i++) {
        h = hash_add(h, &g_find.a[i], sizeof g_find.a[i]);
        h = hash_add(h, &g_find.b[i], sizeof g_find.b[i]);
        h = hash_add(h, &g_find.cur[i], sizeof g_find.cur[i]);
    }
    return h;
}

static void put_hits(const char *p, size_t rel, size_t n, Just *j,
                     void (*restore)(void *ud), void *ud) {
    for (size_t k = 0; k < n;) {
        size_t seg = 0;
        b8 cur = false;
        b8 hit = find_row_run(rel + k, n - k, &seg, &cur);
        if (restore) restore(ud);
        if (hit && cur) {
            style(theme_sgr(THEME_FIND_CURRENT_BG));
            style(theme_sgr(THEME_FIND_CURRENT_FG));
        } else if (hit) {
            style(theme_sgr(THEME_FIND_BG));
        }
        put_just(p + k, seg, j);
        k += seg;
    }
}

typedef struct {
    u8 kind, base, syntax;
    b8 user;
} RunStyle;


static const char *user_bg(u8 kind) {
    return theme_sgr(kind == ROW_CODE ? THEME_USER_CODE_BG : THEME_USER_BG);
}


static void paint_user_rule(size_t screen_row, size_t screen_col) {
    if (screen_col < 2) return;
    cup(screen_row, screen_col > 2 ? screen_col - 2 : 1);
    style(theme_sgr(THEME_USER_RULE));
    put_str("▌");
}

static void run_style(void *ud) {
    const RunStyle *r = ud;
    style_reset();
    put_kind_style(r->kind ? r->kind : r->base);

    if (r->user) style(user_bg(r->base));
    if (kind_is_diff(r->base) && !kind_is_diff(r->kind))
        style(theme_sgr(diff_bg(r->base)));
    if (r->syntax) style(syntax_style(r->syntax));
}

static void paint_runs(Str text, size_t off, Just *j, u8 base, b8 user) {
    for (size_t i = 0; i < text.n;) {
        size_t end = 0, syntax_end = 0;
        u8 kind = span_run(off + i, off + text.n, &end);
        u8 syntax = syntax_run(off + i, off + text.n, &syntax_end);
        if (syntax_end < end) end = syntax_end;
        size_t take = end - (off + i);
        RunStyle rs = {kind, base, syntax, user};
        run_style(&rs);
        if (!g_find.n)
            put_just(text.p + i, take, j);
        else
            put_hits(text.p + i, i, take, j, run_style, &rs);
        i += take;
    }
}

static u8 display_kind(u8 kind, Str text) {
    if (kind != ROW_PLAIN) return kind;
    if (text.n >= 2 && text.p[0] == '[' && text.p[text.n - 1] == ']')
        return ROW_NOTICE;
    return kind;
}


static Str prompt_indent(size_t cells) {
    static const char blanks[] = "        ";
    if (cells > sizeof blanks - 1) cells = sizeof blanks - 1;
    return (Str){blanks, cells};
}

static b8 is_marker(Str prefix) {
    return prefix.n != 0 && prefix.p[0] != ' ';
}


static void update_text_row(size_t screen_row, Str prefix, Str text,
                            size_t screen_col, size_t screen_cols, u8 kind,
                            size_t text_off, size_t pad, b8 force) {
    kind = display_kind(kind, text);
    b8 user = text_off != SIZE_MAX && user_at_off(text_off);
    Just just = {pad ? row_gaps(text) : 0, pad, 0, false, false};
    size_t image = kind == ROW_IMAGE ? image_at_off(text_off) : SIZE_MAX;

    find_row_build(text_off, text.n);
    u64 hash = row_hash(prefix, text, kind);
    hash = hash_find_row(hash);
    hash = hash_add(hash, &user, sizeof user);
    hash = hash_add(hash, &just.gaps, sizeof just.gaps);
    hash = hash_add(hash, &just.extra, sizeof just.extra);
    if (image != SIZE_MAX) {
        u32 id = image_id(g_img.at_slot[image]);
        size_t rel = text_off - g_img.at_a[image];
        g_img.wanted[g_img.at_slot[image]] = true;
        g_img.any_wanted = true;
        hash = hash_add(hash, &id, sizeof id);
        hash = hash_add(hash, &rel, sizeof rel);
    }
    if (text_off != SIZE_MAX) {
        hash = hash_spans(hash, text_off, text.n);
        hash = hash_syntax(hash, text_off, text.n);
    }
    size_t sel_c0, sel_c1;
    sel_row_range(screen_row, &sel_c0, &sel_c1);
    hash = hash_add(hash, &sel_c0, sizeof sel_c0);
    hash = hash_add(hash, &sel_c1, sizeof sel_c1);
    if (!row_changed(screen_row, hash, force)) return;
    g_tui.bar_valid = false;
    cup(screen_row, 1);
    put_reset();
    put_str("\033[2K");

    if (kind == ROW_COMPOSER || user || kind == ROW_CODE
        || kind_is_diff(kind)) {
        style(
            user ? user_bg(kind)
            : kind_is_diff(kind)
                ? theme_sgr(diff_bg(kind))
                : theme_sgr(kind == ROW_CODE ? THEME_CODE_BG : THEME_PANEL_BG));
        pad_row(0, screen_cols);
        if (user) paint_user_rule(screen_row, screen_col);
        cup(screen_row, screen_col);
    } else {
        cup(screen_row, screen_col);
    }

    if (kind == ROW_COMPOSER && is_marker(prefix)) {
        ThemeSlot mark = prefix.p[0] == '!' ? THEME_ERROR : THEME_ACCENT;
        style(theme_sgr(THEME_PANEL_BG));
        style(theme_sgr(g_tui.busy ? THEME_MUTED : mark));
        put_text(prefix.p, prefix.n);

        style(theme_sgr(THEME_PANEL_BG));
        style(S_NOBOLD);
        style(theme_sgr(THEME_TEXT));
    } else if (prefix.n) {
        if (kind == ROW_WELCOME_ART)
            style(theme_sgr(THEME_ACCENT));
        else if (kind == ROW_WELCOME_TEXT)
            style(theme_sgr(THEME_MUTED));
        else if (kind == ROW_COMPOSER)
            style(theme_sgr(THEME_PANEL_BG));
        else if (str_eq(prefix, STR("\u2502  ")))
            style(theme_sgr(THEME_MUTED));
        put_text(prefix.p, prefix.n);
    }


    if (kind == ROW_COMPOSER && is_marker(prefix) && text.n == 0
        && !g_tui.ask) {
        size_t gutter = screen_col - 1;
        size_t body = screen_cols > gutter * 2 ? screen_cols - gutter * 2 : 0;
        size_t room = body > 2 ? body - 2 : 0;
        style(theme_sgr(THEME_PANEL_BG));
        style(theme_sgr(THEME_MUTED));
        put_safe_clipped(prefix.p[0] == '!' ? STR("Run a shell command...")
                                            : STR("Message " AGENT_NAME "..."),
                         room, NULL);
    } else if (kind == ROW_ZONE || kind == ROW_ZONE_HOVER) {
        size_t lead = 0;
        while (lead < text.n && text.p[lead] == ' ') lead++;
        put_text(text.p, lead);
        RunStyle rs = {kind, kind, 0, false};
        run_style(&rs);
        if (!g_find.n)
            put_text(text.p + lead, text.n - lead);
        else
            put_hits(text.p + lead, lead, text.n - lead, NULL, run_style, &rs);
        style_reset();
    } else if (image != SIZE_MAX) {
        paint_image_row(text, text_off, image);
    } else if (text_off != SIZE_MAX) {
        paint_runs(text, text_off, &just, kind, user);
    } else {
        put_kind_style(kind);
        put_just(text.p, text.n, &just);
    }
    paint_sel_tail(screen_row, screen_cols);
    style_reset();
}


static void wrap_invalidate(void) {
    g_tui.wrap_cols = 0;
    g_tui.wrap_scanned = 0;
    g_tui.wrap_rows = 0;
    g_tui.ckpt_n = 0;
    g_tui.ckpt_step = 64;
}

static void ckpt_record(size_t row, size_t off) {
    if (!g_tui.ckpt_step) g_tui.ckpt_step = 64;
    if (row % g_tui.ckpt_step || row / g_tui.ckpt_step != g_tui.ckpt_n) return;
    if (g_tui.ckpt_n == TUI_CKPTS) {
        for (size_t i = 0; i * 2 < g_tui.ckpt_n; i++)
            g_tui.ckpt_off[i] = g_tui.ckpt_off[i * 2];
        g_tui.ckpt_n = (g_tui.ckpt_n + 1) / 2;
        g_tui.ckpt_step *= 2;
        if (row % g_tui.ckpt_step || row / g_tui.ckpt_step != g_tui.ckpt_n)
            return;
    }
    g_tui.ckpt_off[g_tui.ckpt_n++] = off;
}


static size_t wrap_scan(size_t cols) {
    if (cols != g_tui.wrap_cols || g_tui.wrap_scanned > g_tui.transcript_n)
        wrap_invalidate();
    if (!g_tui.wrap_cols) {
        g_tui.wrap_cols = cols;
        ckpt_record(0, 0);
    }
    Str s = {g_bulk.transcript, g_tui.transcript_n};
    size_t i = g_tui.wrap_scanned, row = g_tui.wrap_rows;
    for (;;) {
        Row r = row_break(s, i, cols, nest_at_off(i) ? TUI_NEST_CELLS : 0);
        if (r.hard && r.end >= s.n) break;
        i = r.next;
        row++;
        ckpt_record(row, i);
    }
    g_tui.wrap_scanned = i;
    g_tui.wrap_rows = row;
    return row + 1;
}

static size_t wrap_seek(size_t row, size_t *at_row) {
    size_t k = g_tui.ckpt_step ? row / g_tui.ckpt_step : 0;
    if (g_tui.ckpt_n == 0) {
        *at_row = 0;
        return 0;
    }
    if (k >= g_tui.ckpt_n) k = g_tui.ckpt_n - 1;
    *at_row = k * g_tui.ckpt_step;
    return g_tui.ckpt_off[k];
}

static size_t justify_pad(Str text, u8 kind, Row r, size_t cols, size_t col0) {
    if (!g_tui.justify || r.hard) return 0;
    if (kind != ROW_PLAIN && kind != ROW_USER && kind != ROW_QUOTE
        && kind != ROW_REASON)
        return 0;
    size_t used = col0 + r.width;
    if (used >= cols) return 0;
    size_t pad = cols - used;
    if (pad * 4 > cols) return 0;
    return row_gaps(text) ? pad : 0;
}

static size_t composer_marker(const char *buf, size_t n) {
    return !g_tui.ask && n > 0 && buf[0] == '!' ? 1 : 0;
}

static b8 composer_shell(void) {
    return composer_marker(g_bulk.input, g_tui.input_n) != 0;
}


static void update_text_rows(Str s, size_t base_off, size_t cols,
                             size_t prompt_cells, size_t first_row,
                             size_t visible_rows, size_t screen_row,
                             size_t screen_col, size_t screen_cols, u8 kind,
                             b8 force) {
    size_t row = 0, col0 = prompt_cells, painted = 0;
    for (size_t start = 0;;) {
        b8 nested = kind == ROW_PLAIN && nest_at_off(base_off + start);
        col0 = nested ? TUI_NEST_CELLS : prompt_cells;
        Row r = row_break(s, start, cols, col0);
        if (row >= first_row && row < first_row + visible_rows) {
            Str prefix = (Str){0};
            if (row == 0 && prompt_cells)
                prefix = composer_shell() ? STR("! ") : STR("› ");
            else if (prompt_cells)
                prefix = prompt_indent(prompt_cells);
            else if (nested)
                prefix = STR("\u2502  ");
            u8 row_kind = kind;
            size_t text_off = SIZE_MAX;
            size_t sr = screen_row + row - first_row - 1;
            if (sr < TUI_SEL_ROWS) {
                g_tui.row_lead[sr] = (u16)(screen_col - 1 + col0);
                g_tui.row_join[sr] = r.hard           ? SEL_JOIN_BREAK
                                     : r.next > r.end ? SEL_JOIN_GAP
                                                      : SEL_JOIN_TIGHT;
            }
            if (kind == ROW_PLAIN) {
                u8 sk = span_kind(base_off + start);
                if (kind_is_block(sk))
                    row_kind = diff_line_kind(sk);
                else if (user_at_off(base_off + start))
                    row_kind = ROW_USER;
                text_off = base_off + start;
                if (sr < TUI_SEL_ROWS) g_tui.row_src[sr] = base_off + start;

                u32 zone = zone_at_off(base_off + start);
                if (zone)
                    row_kind =
                        zone == g_tui.hover_id ? ROW_ZONE_HOVER : ROW_ZONE;
                if (image_at_off(base_off + start) != SIZE_MAX)
                    row_kind = ROW_IMAGE;
            }

            if (kind == ROW_PLAIN) {
                if (painted == 0) g_tui.view_first_off = base_off + start;
                g_tui.view_end_off = base_off + r.next;
            }
            Str text = {s.p + start, r.end - start};
            size_t pad = justify_pad(text, row_kind, r, cols, col0);
            update_text_row(screen_row + row - first_row, prefix, text,
                            screen_col, screen_cols, row_kind, text_off, pad,
                            force);
            painted++;

            if (painted == visible_rows) break;
        }
        if (r.hard && r.end >= s.n) break;
        start = r.next;
        row++;
    }

    while (painted < visible_rows) {
        update_text_row(screen_row + painted, (Str){0}, (Str){0}, screen_col,
                        screen_cols, kind, SIZE_MAX, 0, force);
        painted++;
    }
}


static const TuiCmd *popup_items(void) {
    return g_tui.path_mode ? g_tui.path_ents : g_tui.cmds;
}

static b8 popup_separator(const TuiCmd *cmd) {
    return cmd && cmd->desc.p == NULL && cmd->desc.n == SIZE_MAX;
}

TuiCmd tui_separator(Str label) {
    return (TuiCmd){label, {NULL, SIZE_MAX}};
}

static void update_popup_row(size_t screen_row, Str name, Str desc,
                             TuiMark mark, b8 selected, b8 first_line,
                             b8 separator, size_t name_cells, size_t screen_col,
                             size_t screen_cols, size_t body_cols, b8 force) {
    u64 hash = row_hash(name, desc, ROW_POPUP);
    hash = hash_add(hash, &mark, sizeof mark);
    hash = hash_add(hash, &selected, sizeof selected);
    hash = hash_add(hash, &first_line, sizeof first_line);
    hash = hash_add(hash, &separator, sizeof separator);
    hash = hash_add(hash, &name_cells, sizeof name_cells);
    size_t sel_c0, sel_c1;
    sel_row_range(screen_row, &sel_c0, &sel_c1);
    hash = hash_add(hash, &sel_c0, sizeof sel_c0);
    hash = hash_add(hash, &sel_c1, sizeof sel_c1);
    if (!row_changed(screen_row, hash, force)) return;

    g_tui.bar_valid = false;

    const char *bg =
        theme_sgr(selected ? THEME_POPUP_SELECTED_BG : THEME_POPUP_BG);
    cup(screen_row, 1);
    put_reset();
    put_str("\033[2K");
    style(bg);
    pad_row(0, screen_cols);
    cup(screen_row, screen_col);

    size_t used = 0;
    style(bg);
    if (separator) {
        style(theme_sgr(THEME_ACCENT));
        put_safe_clipped(STR("  "), body_cols, &used);
        if (used < body_cols) put_safe_clipped(name, body_cols - used, &used);
        paint_sel_tail(screen_row, screen_cols);
        style_reset();
        return;
    }
    style(theme_sgr(selected ? THEME_ACCENT : THEME_TEXT));
    put_safe_clipped(selected && first_line ? STR("\u203a ") : STR("  "),
                     body_cols, &used);

    size_t name_room = name_cells > used + 2 ? name_cells - used - 2 : 0;
    put_safe_clipped(name, name_room, &used);
    while (used < name_cells && used < body_cols) {
        put_text(" ", 1);
        used++;
    }
    style(bg);
    style(theme_sgr(THEME_MUTED));

    size_t m0 = mark.n && mark.off < desc.n ? mark.off : desc.n;
    size_t m1 = m0 + mark.n <= desc.n ? m0 + mark.n : desc.n;
    if (used < body_cols)
        put_safe_clipped((Str){desc.p, m0}, body_cols - used, &used);
    if (m1 > m0) {
        style(bg);
        style(theme_sgr(THEME_SUCCESS));
        if (used < body_cols)
            put_safe_clipped((Str){desc.p + m0, m1 - m0}, body_cols - used,
                             &used);
        style(bg);
        style(theme_sgr(THEME_MUTED));
    }
    if (m1 < desc.n && used < body_cols)
        put_safe_clipped((Str){desc.p + m1, desc.n - m1}, body_cols - used,
                         &used);
    paint_sel_tail(screen_row, screen_cols);
    style_reset();
}

size_t tui_text_cells(Str s) {
    size_t cells = 0;
    for (size_t b = 0; b < s.n;) {
        i32 width = 0;
        b += glyph(s.p + b, s.n - b, &width);
        cells += width > 0 ? (size_t)width : 0;
    }
    return cells;
}


size_t tui_text_fit(Str s, size_t cells, size_t *used) {
    size_t b = 0, w = 0;
    while (b < s.n) {
        i32 width = 0;
        size_t step = glyph(s.p + b, s.n - b, &width);
        size_t add = width > 0 ? (size_t)width : 0;
        if (w + add > cells) break;
        b += step ? step : 1;
        w += add;
    }
    if (used) *used = w;
    return b;
}

typedef struct {
    size_t lo, hi, cells;
} PopupSection;

static b8 popup_row_is_separator(size_t i) {
    return popup_separator(&popup_items()[g_tui.comp_idx[i]]);
}

static size_t popup_name_cells(PopupSection *sec, size_t i, size_t body_cols) {
    if (i >= sec->lo && i < sec->hi) return sec->cells;
    if (i >= g_tui.comp_n || popup_row_is_separator(i)) return sec->cells;
    size_t lo = i, hi = i;
    while (lo && !popup_row_is_separator(lo - 1)) lo--;
    while (hi < g_tui.comp_n && !popup_row_is_separator(hi)) hi++;
    size_t widest = 0;
    for (size_t r = lo; r < hi; r++) {
        size_t cells = tui_text_cells(popup_items()[g_tui.comp_idx[r]].name);
        if (cells > widest) widest = cells;
    }
    widest += 4;
    size_t cap = body_cols / 2;
    *sec = (PopupSection){lo, hi, widest < cap ? widest : cap};
    return sec->cells;
}

static size_t popup_entry_rows(const TuiCmd *cmd, size_t body_cols,
                               size_t name_cells, size_t cap) {
    if (popup_separator(cmd)) return cap ? 1 : 0;
    size_t name_rows = 0, desc_rows = 0;
    size_t name_cols = name_cells > 2 ? name_cells - 2 : name_cells;
    for (size_t start = 0; name_rows < cap;) {
        Row r = row_break(cmd->name, start, name_cols, 2);
        name_rows++;
        if (r.hard && r.end >= cmd->name.n) break;
        start = r.next;
    }
    for (size_t start = 0; desc_rows < cap;) {
        Row r = row_break(cmd->desc, start, body_cols, name_cells);
        desc_rows++;
        if (r.hard && r.end >= cmd->desc.n) break;
        start = r.next;
    }
    return name_rows > desc_rows ? name_rows : desc_rows;
}


static size_t popup_visual_rows(size_t body_cols, size_t cap) {
    PopupSection sec = {0};
    size_t rows = 0;
    for (size_t i = 0; i < g_tui.comp_n && rows < cap; i++) {
        const TuiCmd *cmd = &popup_items()[g_tui.comp_idx[i]];
        rows += popup_entry_rows(
            cmd, body_cols, popup_name_cells(&sec, i, body_cols), cap - rows);
    }
    return rows;
}

static Str notice_shown(void) {
    if (g_tui.notice_n) return (Str){g_tui.notice, g_tui.notice_n};
    if (g_tui.busy && g_tui.queued_n) return STR(TUI_QUEUED_NOTICE);
    return (Str){0};
}

static void update_notice_row(size_t screen_row, Str text, size_t screen_col,
                              size_t screen_cols, size_t body_cols, b8 force) {
    u64 hash = row_hash(STR("notice"), text, ROW_POPUP);
    size_t sel_c0, sel_c1;
    sel_row_range(screen_row, &sel_c0, &sel_c1);
    hash = hash_add(hash, &sel_c0, sizeof sel_c0);
    hash = hash_add(hash, &sel_c1, sizeof sel_c1);
    if (!row_changed(screen_row, hash, force)) return;

    g_tui.bar_valid = false;

    cup(screen_row, 1);
    put_reset();
    put_str("\033[2K");
    style(theme_sgr(THEME_POPUP_BG));
    pad_row(0, screen_cols);
    cup(screen_row, screen_col);
    style(theme_sgr(THEME_POPUP_BG));
    style(theme_sgr(THEME_WARNING));
    size_t used = 0;
    put_safe_clipped(STR("  "), body_cols, &used);
    if (used < body_cols) put_safe_clipped(text, body_cols - used, &used);
    paint_sel_tail(screen_row, screen_cols);
    style_reset();
}

static void view_ckpt_record(size_t row, size_t off, size_t line) {
    if (row % g_view.ckpt_step || row / g_view.ckpt_step != g_view.ckpt_n)
        return;
    if (g_view.ckpt_n == TUI_CKPTS) {
        for (size_t i = 0; i * 2 < g_view.ckpt_n; i++) {
            g_view.ckpt_off[i] = g_view.ckpt_off[i * 2];
            g_view.ckpt_line[i] = g_view.ckpt_line[i * 2];
        }
        g_view.ckpt_n = (g_view.ckpt_n + 1) / 2;
        g_view.ckpt_step *= 2;
        if (row % g_view.ckpt_step || row / g_view.ckpt_step != g_view.ckpt_n)
            return;
    }
    g_view.ckpt_off[g_view.ckpt_n] = off;
    g_view.ckpt_line[g_view.ckpt_n++] = line;
}


static void view_reindex(size_t cols) {
    Str text = {g_bulk.view, g_view.text_n};
    g_view.wrap_cols = cols;
    g_view.ckpt_n = 0;
    g_view.ckpt_step = 64;
    size_t row = 0, off = 0, line = 0;
    view_ckpt_record(row, off, line);
    for (;;) {
        Row r = row_break(text, off, cols, 0);
        if (r.hard && r.end >= text.n) break;
        off = r.next;
        row++;
        if (r.hard) line++;
        view_ckpt_record(row, off, line);
    }
    g_view.total_rows = row + 1;
    g_view.total_lines = line + 1;
}

static size_t view_line_row(size_t line, size_t cols) {
    Str text = {g_bulk.view, g_view.text_n};
    size_t row = 0, logical = 0;
    for (size_t off = 0;;) {
        if (logical >= line) return row;
        Row r = row_break(text, off, cols, 0);
        if (r.hard) logical++;
        if (r.hard && r.end >= text.n) return row;
        off = r.next;
        row++;
    }
}

static size_t view_seek_row(size_t want, size_t cols, size_t *line) {
    Str text = {g_bulk.view, g_view.text_n};
    size_t slot = want / g_view.ckpt_step;
    if (slot >= g_view.ckpt_n) slot = g_view.ckpt_n - 1;
    size_t row = slot * g_view.ckpt_step;
    size_t off = g_view.ckpt_off[slot];
    size_t at_line = g_view.ckpt_line[slot];
    while (row < want) {
        Row r = row_break(text, off, cols, 0);
        if (r.hard && r.end >= text.n) break;
        off = r.next;
        row++;
        if (r.hard) at_line++;
    }
    *line = at_line;
    return off;
}

typedef struct {
    Str text;
    ThemeSlot fg;
    b8 bold;
} ViewSeg;

static size_t view_segs_cells(const ViewSeg *segs, size_t n) {
    size_t cells = 0;
    for (size_t i = 0; i < n; i++) cells += tui_text_cells(segs[i].text);
    return cells;
}

static u64 view_segs_hash(u64 hash, const ViewSeg *segs, size_t n) {
    for (size_t i = 0; i < n; i++) {
        hash = hash_add(hash, segs[i].text.p, segs[i].text.n);
        hash = hash_add(hash, &segs[i].fg, sizeof segs[i].fg);
    }
    return hash;
}

static void put_view_segs(const ViewSeg *segs, size_t n, size_t room,
                          size_t *used) {
    for (size_t i = 0; i < n && *used < room; i++) {
        style_reset();
        if (segs[i].bold) style(S_BOLD);
        style(theme_sgr(segs[i].fg));
        put_safe_clipped(segs[i].text, room - *used, used);
    }
}

static void paint_view_rule(size_t row, size_t col, size_t width,
                            size_t screen_cols, const ViewSeg *left,
                            size_t left_n, const ViewSeg *right, size_t right_n,
                            b8 force) {
    u64 hash = row_hash(STR("view rule"), (Str){0}, ROW_POPUP);
    hash = view_segs_hash(hash, left, left_n);
    hash = hash_add(hash, "|", 1);
    hash = view_segs_hash(hash, right, right_n);
    hash = hash_add(hash, &width, sizeof width);
    size_t c0, c1;
    sel_row_range(row, &c0, &c1);
    hash = hash_add(hash, &c0, sizeof c0);
    hash = hash_add(hash, &c1, sizeof c1);
    if (!row_changed(row, hash, force)) return;

    g_tui.bar_valid = false;
    cup(row, 1);
    put_reset();
    put_str("\033[2K");
    cup(row, col);
    size_t right_cells = view_segs_cells(right, right_n);
    size_t left_room = width > right_cells ? width - right_cells : 0;
    size_t used = 0;
    put_view_segs(left, left_n, left_room, &used);
    style_reset();
    style(theme_sgr(THEME_SUBTLE));
    while (used < left_room) {
        put_text("─", sizeof "─" - 1);
        used++;
    }
    put_view_segs(right, right_n, width, &used);
    style_reset();
    paint_sel_tail(row, screen_cols);
    style_reset();
}


static size_t view_syn_first(size_t off) {
    size_t lo = 0, hi = g_view.syn_n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (g_bulk.view_syn_b[mid] <= off)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static u8 view_syn_run(size_t off, size_t limit, size_t *end) {
    size_t i = view_syn_first(off);
    u8 kind = 0;
    size_t stop = limit;
    if (i < g_view.syn_n) {
        if (off >= g_bulk.view_syn_a[i]) {
            kind = g_bulk.view_syn_k[i];
            if (g_bulk.view_syn_b[i] < stop) stop = g_bulk.view_syn_b[i];
        } else if (g_bulk.view_syn_a[i] < stop) {
            stop = g_bulk.view_syn_a[i];
        }
    }
    *end = stop;
    return kind;
}

static u64 hash_view_syn(u64 h, size_t off, size_t n) {
    for (size_t i = view_syn_first(off); i < g_view.syn_n; i++) {
        if (g_bulk.view_syn_a[i] >= off + n) break;
        h = hash_add(h, &g_bulk.view_syn_a[i], sizeof g_bulk.view_syn_a[i]);
        h = hash_add(h, &g_bulk.view_syn_b[i], sizeof g_bulk.view_syn_b[i]);
        h = hash_add(h, &g_bulk.view_syn_k[i], sizeof g_bulk.view_syn_k[i]);
    }
    return h;
}


enum {
    VIEW_LINE_PLAIN = 0,
    VIEW_LINE_MUTED,
    VIEW_LINE_ADD,
    VIEW_LINE_DEL,
    VIEW_LINE_META,
    VIEW_LINE_FILE
};

enum { VIEW_BAR_NONE = 0, VIEW_BAR_TRACK, VIEW_BAR_THUMB };

static b8 view_in_ranges(size_t off, const size_t *a, const size_t *b,
                         size_t n) {
    for (size_t i = 0; i < n; i++)
        if (off >= a[i] && off < b[i]) return true;
    return false;
}

static size_t view_line_start(Str all, size_t off) {
    while (off > 0 && all.p[off - 1] != '\n') off--;
    return off;
}

static u8 view_line_kind(Str all, size_t line_off, size_t *head) {
    *head = 0;
    u8 plain =
        view_in_ranges(line_off, g_view.muted_a, g_view.muted_b, g_view.muted_n)
            ? VIEW_LINE_MUTED
            : VIEW_LINE_PLAIN;
    if (!view_in_ranges(line_off, g_view.diff_a, g_view.diff_b, g_view.diff_n))
        return plain;
    Str line = str_drop(all, line_off);
    const char *nl = memchr(line.p, '\n', line.n);
    if (nl) line.n = (size_t)(nl - line.p);
    static const Str file_heads[] = {{"+++ ", 4}, {"diff --git ", 11}};
    for (size_t i = 0; i < sizeof file_heads / sizeof *file_heads; i++) {
        if (str_starts(line, file_heads[i])) {
            *head = file_heads[i].n;
            return VIEW_LINE_FILE;
        }
    }
    static const Str meta_heads[] = {{"--- ", 4},
                                     {"@@", 2},
                                     {"index ", 6},
                                     {"new file mode", 13},
                                     {"deleted file mode", 17},
                                     {"similarity ", 11},
                                     {"rename ", 7},
                                     {"old mode", 8},
                                     {"new mode", 8},
                                     {"Binary files", 12}};
    for (size_t i = 0; i < sizeof meta_heads / sizeof *meta_heads; i++)
        if (str_starts(line, meta_heads[i])) return VIEW_LINE_META;
    if (line.n && line.p[0] == '+') return VIEW_LINE_ADD;
    if (line.n && line.p[0] == '-') return VIEW_LINE_DEL;
    return plain;
}

static ThemeSlot view_line_bg(u8 line) {
    return line == VIEW_LINE_ADD   ? THEME_DIFF_ADD_BG
           : line == VIEW_LINE_DEL ? THEME_DIFF_DEL_BG
                                   : THEME_PAGE_BG;
}

static ThemeSlot view_line_fg(u8 line) {
    return line == VIEW_LINE_META || line == VIEW_LINE_MUTED ? THEME_MUTED
           : line == VIEW_LINE_FILE                          ? THEME_ACCENT
                                                             : THEME_TEXT;
}

static b8 scroll_thumb(size_t first, size_t total, size_t visible,
                       size_t *thumb_top, size_t *thumb_rows) {
    *thumb_top = 0;
    *thumb_rows = visible;
    if (total <= visible) return false;
    size_t rows = visible * visible / total;
    if (rows < 1) rows = 1;
    size_t travel = visible - rows;
    size_t range = total - visible;
    *thumb_top = range ? first * travel / range : 0;
    *thumb_rows = rows;
    return true;
}

static void paint_bar_cell(size_t row, size_t col, u8 bar) {
    if (bar == VIEW_BAR_NONE) return;
    cup(row, col);
    style_reset();
    if (bar == VIEW_BAR_THUMB) {
        style(theme_sgr(THEME_ACCENT));
        put_str("┃");
    } else {
        style(theme_sgr(THEME_MUTED));
        put_str("│");
    }
    style_reset();
}

static void paint_view_body_row(size_t screen_row, size_t col, size_t width,
                                size_t screen_cols, Str text, size_t off,
                                u8 line, size_t head, u8 bar, b8 force) {
    u64 hash = row_hash(text, STR("view"), ROW_POPUP);
    hash = hash_add(hash, &g_view.top, sizeof g_view.top);
    hash = hash_add(hash, &line, sizeof line);
    hash = hash_add(hash, &bar, sizeof bar);
    hash = hash_add(hash, &head, sizeof head);
    if (text.n) hash = hash_view_syn(hash, off, text.n);
    size_t c0, c1;
    sel_row_range(screen_row, &c0, &c1);
    hash = hash_add(hash, &c0, sizeof c0);
    hash = hash_add(hash, &c1, sizeof c1);
    if (!row_changed(screen_row, hash, force)) return;
    g_tui.bar_valid = false;
    cup(screen_row, 1);
    put_reset();
    put_str("\033[2K");
    cup(screen_row, col);
    const char *bg = theme_sgr(view_line_bg(line));
    const char *fg = theme_sgr(view_line_fg(line));
    style(bg);
    style(fg);
    size_t inner = width;
    size_t used = 0;
    if (head > text.n) head = text.n;
    if (inner && head) {
        style(theme_sgr(THEME_MUTED));
        put_safe_clipped((Str){text.p, head}, inner, &used);
        style(bg);
        style(fg);
    }
    b8 runs = g_view.syn_n && line != VIEW_LINE_META && line != VIEW_LINE_FILE;
    if (inner && !runs)
        put_safe_clipped(str_drop(text, head), inner - used, &used);
    for (size_t i = head; inner && runs && i < text.n && used < inner;) {
        size_t end = 0;
        u8 kind = view_syn_run(off + i, off + text.n, &end);
        size_t take = end - (off + i);
        style(bg);
        style(kind ? syntax_style(kind) : fg);
        if (put_safe_clipped((Str){text.p + i, take}, inner - used, &used)
            < take)
            break;
        i += take;
    }
    if (line == VIEW_LINE_ADD || line == VIEW_LINE_DEL) {
        style(bg);
        while (used < inner) {
            put_text(" ", 1);
            used++;
        }
    }
    style_reset();
    paint_sel_tail(screen_row, screen_cols);
    style_reset();
    paint_bar_cell(screen_row, screen_cols, bar);
}

static void view_layout(size_t rows, size_t body_col, size_t body_cols) {
    if (!g_view.active || rows < 3 || body_cols < 10) {
        view_unlock();
        return;
    }
    if (g_view.wrap_cols != body_cols) {
        view_reindex(body_cols);
        g_view.top = view_line_row(g_view.start_line, body_cols);
    }
    size_t total = g_view.total_rows;
    size_t height = total + 2 < rows ? total + 2 : rows;
    size_t body_rows = height - 2;
    size_t max_top = total > body_rows ? total - body_rows : 0;
    if (g_view.top > max_top) g_view.top = max_top;
    g_view.top_row = rows - height + 1;
    g_view.left_col = body_col;
    g_view.right_col = body_col + body_cols - 1;
    g_view.bottom_row = rows;
}

static void paint_view_header(size_t first_line, size_t last_line, size_t cols,
                              b8 force) {
    char where[96];
    i32 n =
        first_line == 0 && last_line + 1 >= g_view.total_lines
            ? snprintf(where, sizeof where, " %zu line%s ", g_view.total_lines,
                       g_view.total_lines == 1 ? "" : "s")
            : snprintf(where, sizeof where, " lines %zu-%zu of %zu ",
                       first_line + 1, last_line + 1, g_view.total_lines);
    size_t where_n = n > 0 && (size_t)n < sizeof where ? (size_t)n : 0;
    const ViewSeg left[] = {
        {STR("── "), THEME_SUBTLE, false},
        {{g_view.title, g_view.title_n}, THEME_TEXT, true},
        {STR(" "), THEME_TEXT, false},
    };
    const ViewSeg right[] = {
        {{where, where_n}, THEME_MUTED, false},
        {STR("─ "), THEME_SUBTLE, false},
        {STR("✕"), THEME_TEXT, false},
    };
    paint_view_rule(g_view.top_row, g_view.left_col,
                    g_view.right_col - g_view.left_col + 1, cols, left,
                    sizeof left / sizeof *left, right,
                    sizeof right / sizeof *right, force);
}

static void paint_view_footer(size_t cols, b8 force) {
    static const ViewSeg hints[] = {
        {{"── ", sizeof "── " - 1}, THEME_SUBTLE, false},
        {{"esc", 3}, THEME_TEXT, false},
        {{" close  ", 8}, THEME_MUTED, false},
        {{"↑↓ j k", sizeof "↑↓ j k" - 1}, THEME_TEXT, false},
        {{" scroll  ", 9}, THEME_MUTED, false},
        {{"space b", 7}, THEME_TEXT, false},
        {{" page  ", 7}, THEME_MUTED, false},
        {{"g G", 3}, THEME_TEXT, false},
        {{" top, end ", 10}, THEME_MUTED, false},
    };
    paint_view_rule(g_view.bottom_row, g_view.left_col,
                    g_view.right_col - g_view.left_col + 1, cols, hints,
                    sizeof hints / sizeof *hints, NULL, 0, force);
}

static void paint_view(size_t cols, b8 force) {
    if (!g_view.active || g_view.bottom_row < g_view.top_row) return;
    size_t top = g_view.top_row;
    size_t left = g_view.left_col;
    size_t width = g_view.right_col - g_view.left_col + 1;
    size_t body_rows = g_view.bottom_row - g_view.top_row - 1;
    size_t total = g_view.total_rows;
    g_view.paint = true;
    Str all = {g_bulk.view, g_view.text_n};
    size_t first_line = 0;
    size_t off = view_seek_row(g_view.top, width, &first_line);
    size_t line_no = first_line, last_line = first_line;
    size_t head = 0;
    b8 kinds = g_view.diff_n || g_view.muted_n;
    u8 line_kind = kinds ? view_line_kind(all, view_line_start(all, off), &head)
                         : VIEW_LINE_PLAIN;
    b8 at_line_start = off == 0 || all.p[off - 1] == '\n';
    size_t thumb_top, thumb_rows;
    b8 scrollable =
        scroll_thumb(g_view.top, total, body_rows, &thumb_top, &thumb_rows);
    for (size_t r = 0; r < body_rows; r++) {
        Str line = {0};
        size_t line_off = off;
        size_t row_head = 0;
        if (g_view.top + r < total) {
            if (kinds && at_line_start)
                line_kind = view_line_kind(all, off, &head);
            row_head = at_line_start ? head : 0;
            Row br = row_break(all, off, width, 0);
            line = (Str){all.p + off, br.end - off};
            off = br.next;
            at_line_start = br.hard;
            last_line = line_no;
            if (br.hard) line_no++;
        }
        u8 bar = !scrollable ? VIEW_BAR_NONE
                 : r >= thumb_top && r < thumb_top + thumb_rows
                     ? VIEW_BAR_THUMB
                     : VIEW_BAR_TRACK;
        paint_view_body_row(top + 1 + r, left, width, cols, line, line_off,
                            g_view.top + r < total ? line_kind
                                                   : VIEW_LINE_PLAIN,
                            row_head, bar, force);
    }
    paint_view_header(first_line, last_line, cols, force);
    paint_view_footer(cols, force);
    g_view.paint = false;
}

static size_t find_row_caret(size_t body_cols) {
    size_t caret = 2 + tui_text_cells(STR("find: "))
                   + tui_text_cells((Str){g_tui.find_q, g_tui.find_q_n});
    return caret < body_cols ? caret : body_cols;
}

static void update_find_row(size_t screen_row, size_t screen_col,
                            size_t screen_cols, size_t body_cols, b8 force) {
    Str query = {g_tui.find_q, g_tui.find_q_n};
    char tail[64];
    i32 written;
    if (!g_tui.find_q_n)
        written = snprintf(tail, sizeof tail, "type to search the transcript");
    else if (!g_tui.find_count)
        written = snprintf(tail, sizeof tail, "no match");
    else
        written =
            snprintf(tail, sizeof tail, "%zu of %zu%s", g_tui.find_index,
                     g_tui.find_count, g_tui.find_wrapped ? " (wrapped)" : "");
    size_t tail_n =
        written > 0 && (size_t)written < sizeof tail ? (size_t)written : 0;
    Str status = {tail, tail_n};
    Str hint = g_tui.find_expand
                   ? STR("\u2191 older \u00b7 \u2193 newer \u00b7 "
                         "^E all output \u00b7 " TUI_KEY_ESC)
                   : STR(TUI_KEY_ENTER
                         "/\u2191 older \u00b7 \u2193 newer \u00b7 " TUI_KEY_ESC
                         " close");

    u64 hash = row_hash(query, status, ROW_POPUP);
    size_t sel_c0, sel_c1;
    sel_row_range(screen_row, &sel_c0, &sel_c1);
    hash = hash_add(hash, &sel_c0, sizeof sel_c0);
    hash = hash_add(hash, &sel_c1, sizeof sel_c1);
    hash = hash_add(hash, &body_cols, sizeof body_cols);
    if (!row_changed(screen_row, hash, force)) return;
    g_tui.bar_valid = false;

    cup(screen_row, 1);
    put_reset();
    put_str("\033[2K");
    style(theme_sgr(THEME_POPUP_BG));
    pad_row(0, screen_cols);
    cup(screen_row, screen_col);
    size_t used = 0;
    style(theme_sgr(THEME_POPUP_BG));
    style(theme_sgr(THEME_ACCENT));
    put_safe_clipped(STR("  find: "), body_cols, &used);
    style(theme_sgr(THEME_POPUP_BG));
    style(theme_sgr(THEME_TEXT));
    if (used < body_cols) put_safe_clipped(query, body_cols - used, &used);
    style(theme_sgr(THEME_POPUP_BG));
    style(theme_sgr(THEME_MUTED));
    if (used + 3 < body_cols) {
        put_safe_clipped(STR("  \u00b7  "), body_cols - used, &used);
        put_safe_clipped(status, body_cols - used, &used);
    }
    size_t hint_cells = tui_text_cells(hint);
    if (used + hint_cells < body_cols) {
        size_t pad = body_cols - used - hint_cells;
        while (pad--) {
            put_text(" ", 1);
            used++;
        }
        put_safe_clipped(hint, body_cols - used, &used);
    }
    paint_sel_tail(screen_row, screen_cols);
    style_reset();
}


static const char *const k_spinner[] = {"\u280b", "\u2819", "\u2839", "\u2838",
                                        "\u283c", "\u2834", "\u2826", "\u2827",
                                        "\u2807", "\u280f"};

static Str format_elapsed(char *buf, size_t cap, f64 secs) {
    u32 whole = secs > 0 ? (u32)secs : 0;
    i32 written =
        whole < 60 ? snprintf(buf, cap, "%us", whole)
                   : snprintf(buf, cap, "%um%02us", whole / 60u, whole % 60u);
    size_t len = written > 0 ? (size_t)written : 0;
    if (len >= cap) len = cap ? cap - 1 : 0;
    return (Str){buf, len};
}

static Str format_received(char *buf, size_t cap, size_t bytes) {
    static const char *const units[] = {"KiB", "MiB", "GiB"};
    i32 written;
    if (bytes < 1024) {
        written = snprintf(buf, cap, "%zu B received", bytes);
    } else {
        f64 value = (f64)bytes / 1024.0;
        size_t unit = 0;
        while (value >= 1024.0 && unit + 1 < sizeof units / sizeof units[0]) {
            value /= 1024.0;
            unit++;
        }
        written = snprintf(buf, cap, "%.1f %s received", value, units[unit]);
    }
    size_t len = written > 0 ? (size_t)written : 0;
    if (len >= cap) len = cap ? cap - 1 : 0;
    return (Str){buf, len};
}


#ifdef AGENT_TESTING
static b8 activity_clock_frozen(void) {
    static i32 frozen = -1;
    if (frozen < 0) {
        const char *value =
            getenv(AGENT_ENV_PREFIX "TEST_FREEZE_ACTIVITY_CLOCK");
        frozen = value && *value && strcmp(value, "0") != 0;
    }
    return frozen > 0;
}
#else
#define activity_clock_frozen() false
#endif


static void update_activity_row(size_t screen_row, size_t screen_col,
                                size_t screen_cols, size_t body_cols,
                                b8 force) {
    f64 now = agent_now_seconds();
    f64 elapsed = now - g_tui.activity_started;
    f64 total_elapsed = now - g_tui.activity_turn;
    if (activity_clock_frozen()) {
        elapsed = 0.0;
        total_elapsed = 0.0;
    }
    char secs_buf[24];
    Str secs = format_elapsed(secs_buf, sizeof secs_buf, elapsed);

    char received_buf[48];
    Str received = g_tui.activity_receiving
                       ? format_received(received_buf, sizeof received_buf,
                                         g_tui.activity_received)
                       : (Str){0};
    char total_buf[24];
    Str total = {0};
    if (g_tui.activity_started - g_tui.activity_turn >= 1.0)
        total = format_elapsed(total_buf, sizeof total_buf, total_elapsed);
    size_t frames = sizeof k_spinner / sizeof k_spinner[0];
    size_t frame = (size_t)(elapsed * 10.0) % frames;
    Str label = {g_tui.activity, g_tui.activity_n};
    b8 queued = g_tui.queued_n != 0;
    b8 stoppable = g_tui.busy && g_tui.interrupt != NULL;
    b8 viewing = g_view.active;

    u64 hash = row_hash(secs, label, ROW_TOOL);
    hash = hash_add(hash, received.p, received.n);
    hash = hash_add(hash, total.p, total.n);
    hash = hash_add(hash, &frame, sizeof frame);
    hash = hash_add(hash, &queued, sizeof queued);
    hash = hash_add(hash, &stoppable, sizeof stoppable);
    hash = hash_add(hash, &viewing, sizeof viewing);
    size_t sel_c0, sel_c1;
    sel_row_range(screen_row, &sel_c0, &sel_c1);
    hash = hash_add(hash, &sel_c0, sizeof sel_c0);
    hash = hash_add(hash, &sel_c1, sizeof sel_c1);
    if (!row_changed(screen_row, hash, force)) return;
    g_tui.bar_valid = false;

    cup(screen_row, 1);
    put_reset();
    put_str("\033[2K");
    cup(screen_row, screen_col);
    size_t used = 0;
    style(theme_sgr(THEME_ACCENT));
    put_safe_clipped(str_c(k_spinner[frame]), body_cols, &used);
    if (used < body_cols) put_safe_clipped(STR(" "), body_cols - used, &used);
    style(theme_sgr(THEME_TEXT));
    if (used < body_cols) put_safe_clipped(label, body_cols - used, &used);
    style(theme_sgr(THEME_MUTED));
    if (received.n && used + 3 <= body_cols) {
        put_safe_clipped(STR(" \u00b7 "), body_cols - used, &used);
        if (used < body_cols)
            put_safe_clipped(received, body_cols - used, &used);
    }
    if (used + 3 <= body_cols)
        put_safe_clipped(STR(" \u00b7 "), body_cols - used, &used);
    if (used < body_cols) put_safe_clipped(secs, body_cols - used, &used);
    if (total.n && used + 3 <= body_cols) {
        put_safe_clipped(STR(" \u00b7 "), body_cols - used, &used);
        if (used < body_cols) put_safe_clipped(total, body_cols - used, &used);
        if (used < body_cols)
            put_safe_clipped(STR(" total"), body_cols - used, &used);
    }
    if (queued && used + 3 <= body_cols) {
        put_safe_clipped(STR(" \u00b7 "), body_cols - used, &used);
        if (used < body_cols)
            put_safe_clipped(STR("message queued"), body_cols - used, &used);
    }
    if (stoppable && used + 3 <= body_cols) {
        put_safe_clipped(STR(" \u00b7 "), body_cols - used, &used);
        if (used < body_cols)
            put_safe_clipped(viewing ? STR("esc to close · ctrl-c to interrupt")
                             : queued ? STR("esc to cancel message")
                                      : STR("esc or ctrl-c to interrupt"),
                             body_cols - used, &used);
    }
    paint_sel_tail(screen_row, screen_cols);
    style_reset();
}

static void paint_completions(size_t top_row, size_t rows, size_t screen_col,
                              size_t screen_cols, size_t body_cols, b8 force) {
    if (!rows) return;
    PopupSection sec = {0};

    size_t first = g_tui.comp_sel;
    size_t need =
        popup_entry_rows(&popup_items()[g_tui.comp_idx[first]], body_cols,
                         popup_name_cells(&sec, first, body_cols), rows);
    while (first) {
        const TuiCmd *prev = &popup_items()[g_tui.comp_idx[first - 1]];
        size_t room = rows - need;
        size_t prev_rows = popup_entry_rows(
            prev, body_cols, popup_name_cells(&sec, first - 1, body_cols),
            room + 1);
        if (prev_rows > room) break;
        need += prev_rows;
        first--;
    }

    size_t painted = 0;
    for (size_t i = first; i < g_tui.comp_n && painted < rows; i++) {
        size_t at = g_tui.comp_idx[i];
        const TuiCmd *cmd = &popup_items()[at];
        size_t name_cells = popup_name_cells(&sec, i, body_cols);
        if (popup_separator(cmd)) {
            update_popup_row(top_row + painted, cmd->name, (Str){0},
                             (TuiMark){0}, false, true, true, name_cells,
                             screen_col, screen_cols, body_cols, force);
            painted++;
            continue;
        }
        TuiMark whole =
            g_tui.marks && !g_tui.path_mode ? g_tui.marks[at] : (TuiMark){0};
        size_t name_start = 0, desc_start = 0;
        size_t name_cols = name_cells > 2 ? name_cells - 2 : name_cells;
        for (b8 first_line = true; painted < rows; first_line = false) {
            Row nr = row_break(cmd->name, name_start, name_cols, 2);
            Row dr = row_break(cmd->desc, desc_start, body_cols, name_cells);
            TuiMark mark = {0};
            size_t m0 = whole.off > desc_start ? whole.off : desc_start;
            size_t mend =
                whole.off <= cmd->desc.n && whole.n <= cmd->desc.n - whole.off
                    ? whole.off + whole.n
                    : cmd->desc.n;
            size_t m1 = mend < dr.end ? mend : dr.end;
            if (whole.n && m1 > m0) mark = (TuiMark){m0 - desc_start, m1 - m0};
            const char *name = cmd->name.p ? cmd->name.p + name_start : NULL;
            const char *desc = cmd->desc.p ? cmd->desc.p + desc_start : NULL;
            update_popup_row(top_row + painted,
                             (Str){name, nr.end - name_start},
                             (Str){desc, dr.end - desc_start}, mark,
                             i == g_tui.comp_sel, first_line, false, name_cells,
                             screen_col, screen_cols, body_cols, force);
            painted++;
            b8 name_done = nr.hard && nr.end >= cmd->name.n;
            b8 desc_done = dr.hard && dr.end >= cmd->desc.n;
            if (name_done && desc_done) break;
            name_start = name_done ? cmd->name.n : nr.next;
            desc_start = desc_done ? cmd->desc.n : dr.next;
        }
    }

    while (painted < rows) {
        update_popup_row(top_row + painted, (Str){0}, (Str){0}, (TuiMark){0},
                         false, false, false, sec.cells, screen_col,
                         screen_cols, body_cols, force);
        painted++;
    }
}


typedef struct {
    Str text;
    b8 art;
} WelcomeLine;


#define WLINE(lit, is_art) {{(lit), sizeof(lit) - 1}, (is_art)}
static const WelcomeLine k_welcome[] = {
    WLINE("  __ _ _ __ __ _  __ _ _ __", true),
    WLINE(" / _` | '__/ _` |/ _` | '_ \\", true),
    WLINE("| (_| | | | (_| | (_| | | | |", true),
    WLINE(" \\__,_|_|  \\__, |\\__,_|_| |_|", true),
    WLINE("              |_|", true),
    WLINE("", false),
    WLINE(AGENT_NAME " " AGENT_BUILD_VERSION " · a tiny terminal coding agent",
          false),
    WLINE("", false),
    WLINE("type a message and press " TUI_KEY_ENTER " to begin", false),
};

#define WELCOME_LINES (sizeof k_welcome / sizeof k_welcome[0])

static Str welcome_text(size_t i) {
    if (g_tui.setup_hint.n && i + 1 == WELCOME_LINES) return g_tui.setup_hint;
    return k_welcome[i].text;
}

static size_t welcome_widest(b8 art_only) {
    size_t widest = 0;
    for (size_t i = 0; i < WELCOME_LINES; i++) {
        if (art_only && !k_welcome[i].art) continue;
        size_t cells = tui_text_cells(welcome_text(i));
        if (cells > widest) widest = cells;
    }
    return widest;
}


static b8 welcome_fits(size_t body_cols, size_t transcript_rows) {
    return welcome_widest(false) <= body_cols
           && WELCOME_LINES + 2 <= transcript_rows;
}

static void paint_welcome(size_t body_rows, size_t transcript_rows,
                          size_t body_col, size_t body_cols, size_t screen_cols,
                          b8 force) {
    static char blanks[256];
    if (blanks[0] != ' ') memset(blanks, ' ', sizeof blanks);
    size_t top = (body_rows - WELCOME_LINES) / 2;
    size_t max_top = transcript_rows - WELCOME_LINES - 1;
    if (top > max_top) top = max_top;
    size_t art_pad = (body_cols - welcome_widest(true)) / 2;
    for (size_t row = 1; row <= transcript_rows; row++) {
        if (row <= top || row > top + WELCOME_LINES) {
            update_text_row(row, (Str){0}, (Str){0}, body_col, screen_cols,
                            ROW_PLAIN, SIZE_MAX, 0, force);
            continue;
        }
        const WelcomeLine *line = &k_welcome[row - top - 1];
        Str text = welcome_text(row - top - 1);
        size_t pad =
            line->art ? art_pad : (body_cols - tui_text_cells(text)) / 2;
        if (pad > sizeof blanks) pad = sizeof blanks;
        update_text_row(
            row, (Str){blanks, text.n ? pad : 0}, text, body_col, screen_cols,
            line->art ? ROW_WELCOME_ART : ROW_WELCOME_TEXT, SIZE_MAX, 0, force);
    }
}

static void paint_size_warning(size_t rows, size_t cols, size_t reported_rows,
                               size_t reported_cols, b8 force) {
    char current[96], needed[96], compact[96];
    i32 current_n =
        snprintf(current, sizeof current, "Width = %zu Height = %zu",
                 reported_cols, reported_rows);
    i32 needed_n = snprintf(needed, sizeof needed, "Width = %d Height = %d",
                            TUI_MIN_COLS, TUI_MIN_ROWS);
    i32 compact_n =
        snprintf(compact, sizeof compact, "%zux%zu; need %dx%d", reported_cols,
                 reported_rows, TUI_MIN_COLS, TUI_MIN_ROWS);
    Str full[] = {
        STR("Terminal size too small:"),
        {current, current_n > 0 ? (size_t)current_n : 0},
        STR("Needed for current config:"),
        {needed, needed_n > 0 ? (size_t)needed_n : 0},
    };
    Str compact_lines[] = {
        STR("Terminal too small"),
        {compact, compact_n > 0 ? (size_t)compact_n : 0},
    };
    Str *lines =
        cols >= sizeof "Needed for current config:" - 1 ? full : compact_lines;
    size_t line_n = lines == full
                        ? sizeof full / sizeof full[0]
                        : sizeof compact_lines / sizeof compact_lines[0];
    size_t shown = rows < line_n ? rows : line_n;
    size_t top = (rows - shown) / 2;
    for (size_t i = 0; i < shown && cols; i++) {
        Str line = lines[i];
        if (line.n > cols) line.n = cols;
        size_t col = (cols - line.n) / 2 + 1;
        update_text_row(top + i + 1, (Str){0}, line, col, cols,
                        i == 0 ? ROW_ERROR : ROW_PLAIN, SIZE_MAX, 0, force);
    }
}

static b8 terminal_too_small(void) {
    size_t rows, cols;
    terminal_size(&rows, &cols);
    return rows < TUI_MIN_ROWS || cols < TUI_MIN_COLS;
}

static void paint_scrollbar(size_t first_row, size_t total_rows,
                            size_t visible_rows, size_t screen_col, b8 force) {
    if (!force && g_tui.bar_valid && g_tui.bar_first == first_row
        && g_tui.bar_total == total_rows && g_tui.bar_visible == visible_rows)
        return;
    g_tui.bar_first = first_row;
    g_tui.bar_total = total_rows;
    g_tui.bar_visible = visible_rows;
    g_tui.bar_valid = true;

    size_t thumb_top, thumb_rows;
    b8 scrollable = scroll_thumb(first_row, total_rows, visible_rows,
                                 &thumb_top, &thumb_rows);
    for (size_t i = 0; i < visible_rows; i++) {
        if (view_locks_row(i + 1)) continue;
        cup(i + 1, screen_col);
        style_reset();
        if (!scrollable) {
            put_str(" ");
        } else if (i >= thumb_top && i < thumb_top + thumb_rows) {
            style(theme_sgr(THEME_ACCENT));
            put_str("┃");
        } else {
            style(theme_sgr(THEME_MUTED));
            put_str("│");
        }
    }
    style_reset();
}


static void format_context_count(char *buf, size_t cap, size_t n) {
    if (n >= 1000000)
        snprintf(buf, cap, "%zuM", (n + 500000) / 1000000);
    else if (n >= 1000)
        snprintf(buf, cap, "%zuk", (n + 500) / 1000);
    else
        snprintf(buf, cap, "%zu", n);
}

static Str format_context_size(char *buf, size_t cap) {
    size_t n = g_tui.context_tokens;
    const char *mark = g_tui.context_exact ? "" : "~";
    i32 written;
    if (!g_tui.context_known) {
        written = snprintf(buf, cap, "-");
    } else if (g_tui.context_window) {
        char count[16];
        char window[16];
        format_context_count(count, sizeof count, n);
        format_context_count(window, sizeof window, g_tui.context_window);
        written = snprintf(buf, cap, "%s%s/%s", mark, count, window);
    } else {
        char count[16];
        format_context_count(count, sizeof count, n);
        written = snprintf(buf, cap, "%s%s", mark, count);
    }
    size_t len = written > 0 ? (size_t)written : 0;
    if (len >= cap) len = cap ? cap - 1 : 0;
    return (Str){buf, len};
}

#ifdef AGENT_TESTING
static f64 cache_window_ttl_s(void) {
    static f64 ttl_s = -1.0;
    if (ttl_s < 0.0) {
        ttl_s = AGENT_CACHE_TTL_S;
        const char *value = getenv(AGENT_ENV_PREFIX "TEST_CACHE_TTL_MS");
        b8 ok = false;
        i64 ms = value && *value ? str_int(str_c(value), &ok) : 0;
        if (ok && ms > 0 && ms <= (i64)(AGENT_CACHE_TTL_S * 1000.0))
            ttl_s = (f64)ms / 1000.0;
    }
    return ttl_s;
}
#else
#define cache_window_ttl_s() AGENT_CACHE_TTL_S
#endif

static b8 cache_window_open(void) {
    return g_tui.status_visible[TUI_STATUS_CACHE] && g_tui.cache_opened_s > 0.0;
}

static f64 cache_window_left(void) {
    return g_tui.cache_opened_s + cache_window_ttl_s() - agent_now_seconds();
}

/* INVARIANT: -1 hides the field and 0 means expired. Seconds round up, so 0
 * shows only once the window has closed. */
static i64 cache_window_shown_s(void) {
    if (!cache_window_open()) return -1;
    f64 left = cache_window_left();
    if (left <= 0.0) return 0;
    i64 whole = (i64)left;
    return (f64)whole < left ? whole + 1 : whole;
}

static i32 cache_window_tick_ms(void) {
    if (!cache_window_open()) return -1;
    f64 left = cache_window_left();
    if (left <= 0.0) return -1;
    return (i32)((left - (f64)(i64)left) * 1000.0) + 1;
}

static Str format_cache_window(char *buf, size_t cap, i64 shown_s) {
    i32 written = shown_s > 0 ? snprintf(buf, cap, "cache %lld:%02lld",
                                         (long long)(shown_s / 60),
                                         (long long)(shown_s % 60))
                              : snprintf(buf, cap, "cache expired");
    size_t len = written > 0 ? (size_t)written : 0;
    if (len >= cap) len = cap ? cap - 1 : 0;
    return (Str){buf, len};
}

static ThemeSlot cache_window_slot(i64 shown_s) {
    if (shown_s == 0) return THEME_MUTED;
    return shown_s <= 60 ? THEME_WARNING : THEME_TEXT;
}

void tui_batch_begin(void) {
    g_paint.batch = true;
}

static void repaint(void);

void tui_batch_end(void) {
    if (!g_paint.batch) return;
    g_paint.batch = false;
    repaint();
}

/* INVARIANT: `cols` moves only when the callback runs, so a frame that holds
 * the redraw back leaves it to the next one. */
static struct {
    void (*fn)(void *ud);
    void *ud;
    size_t cols;
    b8 fitted;
    b8 running;
} g_reflow;

void tui_set_reflow(void (*fn)(void *ud), void *ud) {
    g_reflow.fn = fn;
    g_reflow.ud = ud;
    g_reflow.cols = tui_body_cols();
}

void tui_set_image_arena(Arena *work) {
    g_img.work = work;
}

void tui_width_fitted(void) {
    g_reflow.fitted = true;
}

static void reflow_check(void) {
    if (!g_reflow.fn || !g_reflow.fitted || g_reflow.running) return;
    if (g_tui.busy || g_tui.picking || g_tui.find_open || g_view.active) return;
    size_t cols = tui_body_cols();
    if (!cols || cols == g_reflow.cols) return;
    g_reflow.cols = cols;
    g_reflow.running = true;
    g_reflow.fn(g_reflow.ud);
    g_reflow.running = false;
}

static void find_refresh(void);
static void find_goto(size_t off);
static void find_close(void);
static size_t rows_below(size_t off);

static size_t popup_rows_beside(size_t popup_rows, size_t room,
                                size_t body_cols) {
    size_t floor =
        popup_rows < TUI_PICK_MIN_ROWS ? popup_rows : TUI_PICK_MIN_ROWS;
    (void)wrap_scan(body_cols);
    size_t need = rows_below(g_tui.keep_off);
    size_t free = room > popup_rows ? room - popup_rows : 0;
    if (need <= free) return popup_rows;
    size_t give = need - free;
    size_t spare = popup_rows - floor;
    return popup_rows - (give < spare ? give : spare);
}

static void scroll_rewrap(void) {
    size_t cols = tui_body_cols();
    if (!cols || cols == g_tui.scroll_cols) return;
    g_tui.scroll_cols = cols;
    if (!g_tui.scroll_rows) return;
    size_t below = rows_below(g_tui.view_first_off);
    if (!below) return;
    size_t view = g_tui.bar_visible ? g_tui.bar_visible : 1;
    g_tui.scroll_rows = below > view ? below - view : 0;
}

static void repaint(void) {
    if (!g_tui.fullscreen || g_tui.suspended || g_paint.batch) return;
    scroll_rewrap();
    reflow_check();
    g_tui.last_paint = agent_now_seconds();

    size_t physical_rows, physical_cols;
    terminal_size(&physical_rows, &physical_cols);
    if (physical_rows < TUI_MIN_ROWS || physical_cols < TUI_MIN_COLS) {
        view_unlock();
        size_t paint_rows = physical_rows ? physical_rows : 24;
        size_t paint_cols = physical_cols ? physical_cols : 80;
        if (paint_rows > TUI_MAX_ROWS) paint_rows = TUI_MAX_ROWS;
        b8 force = !g_tui.frame_valid || !g_tui.size_warning || g_winch
                   || paint_rows != g_tui.painted_rows
                   || paint_cols != g_tui.painted_cols;
        row_meta_reset();
        g_winch = 0;
        frame_begin();
        if (force) {
            sel_clear();
            put_str("\033[?25l\033[H");
            if (g_tui.color) put_str(theme_page());
            put_str("\033[2J");
            memset(g_tui.row_hash, 0, sizeof g_tui.row_hash);
            memset(g_tui.row_text_n, 0, sizeof g_tui.row_text_n);
            memset(g_tui.row_text_w, 0, sizeof g_tui.row_text_w);
        } else {
            put_str("\033[?25l");
        }
        paint_size_warning(paint_rows, paint_cols, physical_rows, physical_cols,
                           force);
        g_tui.painted_rows = paint_rows;
        g_tui.painted_cols = paint_cols;
        g_tui.frame_valid = true;
        g_tui.size_warning = true;
        frame_end();
        return;
    }
    if (g_tui.find_open) find_refresh();

    size_t rows, cols;
    screen_size(&rows, &cols);
    b8 force = !g_tui.frame_valid || g_tui.size_warning || g_winch
               || rows != g_tui.painted_rows || cols != g_tui.painted_cols;
    row_meta_reset();
    g_winch = 0;
    frame_begin();
    if (force) {
        sel_clear();
        put_str("\033[?25l\033[H");
        if (g_tui.color) put_str(theme_page());
        put_str("\033[2J");
        memset(g_tui.row_hash, 0, sizeof g_tui.row_hash);
        memset(g_tui.row_text_n, 0, sizeof g_tui.row_text_n);
        memset(g_tui.row_text_w, 0, sizeof g_tui.row_text_w);
    } else {
        put_str("\033[?25l");
    }
    size_t gutter = cols >= 24 ? TUI_BODY_GUTTER : 1;
    size_t body_cols = cols - gutter * 2;
    size_t body_col = gutter + 1;
    size_t cursor_row = 0, cursor_col = 2;
    Str input = {g_bulk.input, g_tui.input_n};
    size_t input_cur = g_tui.input_cur;
    char mask[TUI_ASK_MAX];
    if (g_tui.ask_secret) {
        size_t n = input.n < sizeof mask ? input.n : sizeof mask;
        memset(mask, '*', n);
        input = (Str){mask, n};
        if (input_cur > n) input_cur = n;
    }
    if (composer_shell()) {
        input = str_drop(input, 1);
        if (input_cur) input_cur--;
    }
    size_t input_rows =
        text_rows(input, body_cols, 2, input_cur, &cursor_row, &cursor_col);
    size_t composer_padding = rows >= 6 ? 1 : 0;
    size_t status_gap = composer_padding;

    size_t body_gap = composer_padding;
    size_t composer_cap = rows / 3;
    if (composer_cap < 1) composer_cap = 1;
    if (composer_cap > 8) composer_cap = 8;
    size_t composer_rows =
        input_rows < composer_cap ? input_rows : composer_cap;
    size_t chrome_rows = 1 + composer_padding * 2 + status_gap + body_gap;
    size_t max_composer = rows > chrome_rows ? rows - chrome_rows : 1;
    if (max_composer > 1) max_composer--;
    if (composer_rows > max_composer) composer_rows = max_composer;
    size_t body_rows = rows > composer_rows + chrome_rows
                           ? rows - composer_rows - chrome_rows
                           : 1;
    size_t overlay_cap = body_rows > 1 ? body_rows - 1 : 0;
    size_t popup_cap = TUI_POPUP_ROWS;
    if (g_tui.picking && overlay_cap * 2 / 3 > popup_cap)
        popup_cap = overlay_cap * 2 / 3;
    size_t popup_rows = popup_visual_rows(body_cols, popup_cap);
    Str notice = notice_shown();
    size_t notice_rows = notice.n ? 1 : 0;
    size_t find_rows = g_tui.find_open ? 1 : 0;
    size_t activity_rows = g_tui.activity_n ? 2 : 0;

    if (popup_rows > overlay_cap) popup_rows = overlay_cap;
    if (notice_rows + popup_rows > overlay_cap)
        notice_rows = overlay_cap - popup_rows;
    if (find_rows + notice_rows + popup_rows > overlay_cap)
        find_rows = overlay_cap - notice_rows - popup_rows;
    if (activity_rows + find_rows + notice_rows + popup_rows > overlay_cap)
        activity_rows = overlay_cap - find_rows - notice_rows - popup_rows;
    if (g_tui.picking && g_tui.keep_off != SIZE_MAX)
        popup_rows = popup_rows_beside(
            popup_rows, body_rows - activity_rows - find_rows - notice_rows,
            body_cols);

    size_t overlay_rows = find_rows + notice_rows + popup_rows;
    size_t transcript_rows = body_rows - overlay_rows - activity_rows;
    view_layout(transcript_rows, body_col, body_cols);

    size_t all_rows = wrap_scan(body_cols);
    size_t notice_lift = g_tui.picking || g_view.active ? 0 : notice_rows;
    size_t view_rows = body_rows - activity_rows - notice_lift;
    if (g_tui.find_open)
        view_rows = transcript_rows;
    else if (g_tui.keep_off != SIZE_MAX) {
        size_t need = rows_below(g_tui.keep_off);
        if (need < transcript_rows) need = transcript_rows;
        if (need < view_rows) view_rows = need;
    }
    size_t max_scroll = all_rows > view_rows ? all_rows - view_rows : 0;
    if (g_tui.scroll_rows > max_scroll) g_tui.scroll_rows = max_scroll;
    size_t first = all_rows > view_rows + g_tui.scroll_rows
                       ? all_rows - view_rows - g_tui.scroll_rows
                       : 0;
    if (g_tui.transcript_n == 0 && welcome_fits(body_cols, transcript_rows))
        paint_welcome(body_rows, transcript_rows, body_col, body_cols, cols,
                      force);
    else {
        size_t at_row = 0;
        size_t off = wrap_seek(first, &at_row);
        Str slice = {g_bulk.transcript + off, g_tui.transcript_n - off};
        update_text_rows(slice, off, body_cols, 0, first - at_row,
                         transcript_rows, 1, body_col, cols, ROW_PLAIN, force);
    }

    if (g_tui.find_open && g_tui.find_follow && g_tui.find_cur != SIZE_MAX
        && !g_find.moving) {
        if (g_tui.find_cur < g_tui.view_first_off
            || g_tui.find_cur >= g_tui.view_end_off) {
            g_find.moving = true;
            find_goto(g_tui.find_cur);
            repaint();
            g_find.moving = false;
            return;
        }
        g_tui.find_follow = false;
    }
    paint_scrollbar(first, all_rows, transcript_rows, cols, force);
    if (activity_rows > 1)
        update_text_row(transcript_rows + 1, (Str){0}, (Str){0}, body_col, cols,
                        ROW_PLAIN, SIZE_MAX, 0, force);
    if (activity_rows)
        update_activity_row(transcript_rows + activity_rows, body_col, cols,
                            body_cols, force);
    if (body_gap)
        update_text_row(transcript_rows + activity_rows + 1, (Str){0}, (Str){0},
                        body_col, cols, ROW_PLAIN, SIZE_MAX, 0, force);


    size_t overlay_top = transcript_rows + activity_rows + body_gap + 1;
    if (find_rows)
        update_find_row(overlay_top, body_col, cols, body_cols, force);
    if (notice_rows)
        update_notice_row(overlay_top + find_rows, notice, body_col, cols,
                          body_cols, force);
    paint_completions(overlay_top + find_rows + notice_rows, popup_rows,
                      body_col, cols, body_cols, force);

    size_t input_first = g_tui.input_top;
    size_t input_max_top =
        input_rows > composer_rows ? input_rows - composer_rows : 0;
    if (input_first > input_max_top) input_first = input_max_top;
    if (cursor_row < input_first)
        input_first = cursor_row;
    else if (cursor_row >= input_first + composer_rows)
        input_first = cursor_row - composer_rows + 1;
    g_tui.input_top = input_first;
    size_t composer_top_row = overlay_top + overlay_rows;
    size_t composer_screen_row = composer_top_row + composer_padding;
    if (composer_padding)
        update_text_row(composer_top_row, (Str){0}, (Str){0}, body_col, cols,
                        ROW_COMPOSER, SIZE_MAX, 0, force);
    update_text_rows(input, 0, body_cols, 2, input_first, composer_rows,
                     composer_screen_row, body_col, cols, ROW_COMPOSER, force);
    if (composer_padding)
        update_text_row(composer_screen_row + composer_rows, (Str){0}, (Str){0},
                        body_col, cols, ROW_COMPOSER, SIZE_MAX, 0, force);


    size_t status_row =
        composer_screen_row + composer_rows + composer_padding + status_gap;
    if (status_gap)
        update_text_row(status_row - status_gap, (Str){0}, (Str){0}, body_col,
                        cols, ROW_PLAIN, SIZE_MAX, 0, force);
    const char *status = g_tui.status[0] ? g_tui.status : "ready";
    b8 copied = g_tui.copy_notice > g_tui.last_paint;
    size_t status_sel_c0, status_sel_c1;
    sel_row_range(status_row, &status_sel_c0, &status_sel_c1);
    u64 status_hash = row_hash(g_tui.model, g_tui.provider, ROW_STATUS);
    status_hash = hash_add(status_hash, g_tui.reasoning_effort.p,
                           g_tui.reasoning_effort.n);
    status_hash = hash_add(status_hash, &copied, sizeof copied);
    status_hash = hash_add(status_hash, &g_tui.mode, sizeof g_tui.mode);
    status_hash =
        hash_add(status_hash, &g_tui.permissions, sizeof g_tui.permissions);
    status_hash = hash_add(status_hash, &status_sel_c0, sizeof status_sel_c0);
    status_hash = hash_add(status_hash, &status_sel_c1, sizeof status_sel_c1);
    status_hash = hash_add(status_hash, g_tui.cwd.p, g_tui.cwd.n);
    status_hash = hash_add(status_hash, status, strlen(status));
    status_hash =
        hash_add(status_hash, &g_tui.activity_n, sizeof g_tui.activity_n);
    status_hash = hash_add(status_hash, &g_tui.context_tokens,
                           sizeof g_tui.context_tokens);
    status_hash =
        hash_add(status_hash, &g_tui.context_known, sizeof g_tui.context_known);
    status_hash =
        hash_add(status_hash, &g_tui.context_exact, sizeof g_tui.context_exact);
    status_hash = hash_add(status_hash, &g_tui.context_window,
                           sizeof g_tui.context_window);
    status_hash =
        hash_add(status_hash, &g_tui.todo_done, sizeof g_tui.todo_done);
    status_hash =
        hash_add(status_hash, &g_tui.todo_total, sizeof g_tui.todo_total);
    i64 cache_shown_s = cache_window_shown_s();
    g_tui.cache_painted_s = cache_shown_s;
    status_hash = hash_add(status_hash, &cache_shown_s, sizeof cache_shown_s);
    status_hash = hash_add(status_hash, g_tui.status_visible,
                           sizeof g_tui.status_visible);
    status_hash = hash_add(status_hash, &cols, sizeof cols);
    if (row_changed(status_row, status_hash, force)) {
        cup(status_row, 1);
        put_reset();
        put_str("\033[2K");
        cup(status_row, body_col);
        char context_buf[48];
        Str context = format_context_size(context_buf, sizeof context_buf);
        char cache_buf[32];
        Str cache = cache_shown_s >= 0
                        ? format_cache_window(cache_buf, sizeof cache_buf,
                                              cache_shown_s)
                        : (Str){0};
        Str permissions =
            g_tui.permissions == PERMISSION_FREE ? STR("free") : STR("ask");
        size_t used = 0;
        ThemeSlot status_style = THEME_MARKER;
        if (!strcmp(status, "ready"))
            status_style = THEME_SUCCESS;
        else if (strstr(status, "error"))
            status_style = THEME_ERROR;
        else if (!strcmp(status, "thinking"))
            status_style = THEME_THINKING;
        b8 have_field = false;
        if (g_tui.status_visible[TUI_STATUS_STATE]) {
            style(theme_sgr(status_style));
            put_safe_clipped(STR("● "), body_cols, &used);
            if (!g_tui.activity_n && used < body_cols) {
                put_safe_clipped(str_c(status), body_cols - used, &used);
                have_field = true;
            }
        }
        if (g_tui.status_visible[TUI_STATUS_MODEL])
            put_status_field(g_tui.model, theme_sgr(THEME_TEXT), body_cols,
                             &used, &have_field);
        Str effort = g_tui.reasoning_effort;
        if (g_tui.status_visible[TUI_STATUS_REASONING]) {
            if (effort.n && !str_eq_ci(effort, STR("off")))
                put_status_field(effort, theme_sgr(THEME_TEXT), body_cols,
                                 &used, &have_field);
            else if (g_tui.reasoning_levels)
                put_status_field(STR("off"), theme_sgr(THEME_TEXT), body_cols,
                                 &used, &have_field);
        }
        if (g_tui.status_visible[TUI_STATUS_MODE])
            put_status_field(
                g_tui.mode == MODE_PLAN   ? STR("plan")
                : g_tui.mode == MODE_CHAT ? STR("chat")
                                          : STR("build"),
                theme_sgr(g_tui.mode == MODE_PLAN ? THEME_WARNING : THEME_TEXT),
                body_cols, &used, &have_field);
        if (g_tui.status_visible[TUI_STATUS_PROVIDER])
            put_status_field(g_tui.provider, theme_sgr(THEME_TEXT), body_cols,
                             &used, &have_field);
        /* INVARIANT: paint order is priority; k_status_bit, not paint order,
         * fixes the status_fields bits. */
        if (g_tui.todo_total && g_tui.status_visible[TUI_STATUS_TODO]) {
            char todo[24];
            i32 n = snprintf(todo, sizeof todo, "todo %zu/%zu", g_tui.todo_done,
                             g_tui.todo_total);
            if (n > 0)
                put_status_field((Str){todo, (size_t)n},
                                 theme_sgr(g_tui.todo_done == g_tui.todo_total
                                               ? THEME_SUCCESS
                                               : THEME_TEXT),
                                 body_cols, &used, &have_field);
        }
        if (g_tui.status_visible[TUI_STATUS_CWD]) {
            size_t after = status_field_cells(cache);
            if (g_tui.status_visible[TUI_STATUS_CONTEXT])
                after += status_field_cells(context);
            if (g_tui.status_visible[TUI_STATUS_PERMISSIONS])
                after += status_field_cells(permissions);
            size_t taken = used + (have_field ? 3 : 0) + after;
            char cwd_buf[sizeof g_tui.cwd_buf];
            Str cwd = fit_status_cwd(g_tui.cwd,
                                     body_cols > taken ? body_cols - taken : 0,
                                     cwd_buf, sizeof cwd_buf);
            put_status_field(cwd, theme_sgr(THEME_TEXT), body_cols, &used,
                             &have_field);
        }
        if (g_tui.status_visible[TUI_STATUS_CONTEXT])
            put_status_field(context, theme_sgr(THEME_TEXT), body_cols, &used,
                             &have_field);
        if (cache.n)
            put_status_field(cache, theme_sgr(cache_window_slot(cache_shown_s)),
                             body_cols, &used, &have_field);
        if (copied && g_tui.status_visible[TUI_STATUS_COPY])
            put_status_field(STR("copied"), theme_sgr(THEME_SUCCESS), body_cols,
                             &used, &have_field);
        if (g_tui.status_visible[TUI_STATUS_PERMISSIONS])
            put_status_field(permissions,
                             theme_sgr(g_tui.permissions == PERMISSION_ASK
                                           ? THEME_WARNING
                                           : THEME_TEXT),
                             body_cols, &used, &have_field);
        paint_sel_tail(status_row, cols);
        style_reset();
    }

    paint_view(cols, force);

    if (g_tui.editing && !g_view.active) {
        size_t screen_cursor_row =
            find_rows ? overlay_top
                      : composer_screen_row + cursor_row - input_first;
        size_t screen_cursor_col = find_rows
                                       ? gutter + find_row_caret(body_cols) + 1
                                       : gutter + cursor_col + 1;
        if (screen_cursor_col > cols) screen_cursor_col = cols;
        cursor_move(screen_cursor_row, screen_cursor_col);
        put_str("\033[?25h");
    }
    g_tui.painted_rows = rows;
    g_tui.painted_cols = cols;
    g_tui.frame_valid = true;
    g_tui.size_warning = false;
    frame_end();
    images_send_wanted();
}

static void tui_log_sink(i32 level, Str msg, void *ud) {
    (void)ud;
    static const char *tags[] = {"debug", "info", "warn", "error"};
    tui_printf("\n[%s: %.*s]\n", tags[level], (i32)msg.n, msg.p);
}


#ifdef AGENT_TESTING
static void keys_selfcheck(void);
#else
#define keys_selfcheck() ((void)0)
#endif

static b8 term_raw(void) {
    struct termios raw = g_tui.original_termios;
    raw.c_lflag &= (tcflag_t) ~(tcflag_t)(ECHO | ICANON | IEXTEN);
    raw.c_iflag &=
        (tcflag_t) ~(tcflag_t)(IXON | IXOFF | ICRNL | INLCR | ISTRIP);
    raw.c_oflag |= (OPOST | ONLCR);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    return tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == 0;
}

static void term_enter(void) {
    struct sigaction sa = {0};
    sa.sa_handler = on_winch;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    (void)sigaction(SIGWINCH, &sa, &g_tui.original_winch);
    put_str("\033[?1049h\033[?7l\033[?25l\033[?1003h\033[?1006h\033[?2004h");
    cursor_tint();
}

static void term_leave(void) {
    images_forget();
    if (g_tui.color && *theme_page()) put_str(S_RESET);
    if (g_tui.cursor_tinted) put_str("\033]112\a");
    g_tui.cursor_tinted = false;
    put_str("\033[?2004l\033[?1006l\033[?1003l\033[?25h\033[?7h\033[?1049l");
    flush_out();
    (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &g_tui.original_termios);
    (void)sigaction(SIGWINCH, &g_tui.original_winch, NULL);
}

void tui_start(Str model, Str base_url, b8 missing_key, b8 setup,
               size_t tool_count, b8 show_ignored, b8 justify,
               u64 status_fields, AgentMode mode, b8 plain) {
    if (g_tui.raw) return;

    memset(&g_tui, 0, sizeof g_tui);
    memset(&g_view, 0, sizeof g_view);
    keys_selfcheck();
    for (size_t i = 0; i < TUI_STATUS_N; i++)
        g_tui.status_visible[i] =
            (status_fields & ((u64)1 << k_status_bit[i])) != 0;
    g_tui.find_cur = SIZE_MAX;
    g_tui.keep_off = SIZE_MAX;
    g_tui.tty = !plain && isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    g_tui.model = setup ? (Str){0} : model;
    g_tui.base_url = base_url;
    g_tui.provider = setup ? (Str){0} : provider_from_url(base_url);
    agent_ignore_set_show(show_ignored);
    g_tui.justify = justify;
    g_tui.mode = mode;
    tui_set_status(setup ? "setup" : "ready");
    capture_cwd();
    const char *term = getenv("TERM");
    g_tui.color = getenv("NO_COLOR") == NULL && (!term || strcmp(term, "dumb"));


    if (!g_tui.tty) {
        g_tui.raw = true;
        if (plain) return;
        char banner[512];
        i32 n = setup ? snprintf(banner, sizeof banner,
                                 AGENT_NAME " %s · setup tools=%zu\n",
                                 AGENT_BUILD_VERSION, tool_count)
                      : snprintf(banner, sizeof banner,
                                 AGENT_NAME
                                 " %s · model=%.*s base=%.*s tools=%zu\n",
                                 AGENT_BUILD_VERSION, (i32)model.n, model.p,
                                 (i32)base_url.n, base_url.p, tool_count);
        if (n > 0)
            put_raw(banner,
                    (size_t)n < sizeof banner ? (size_t)n : sizeof banner - 1);
        if (missing_key && !setup) put_str("warn: no API key set\n");
        flush_out();
        return;
    }

    if (tcgetattr(STDIN_FILENO, &g_tui.original_termios) != 0) {
        g_tui.tty = false;
        g_tui.raw = true;
        return;
    }
    if (!term_raw()) {
        g_tui.tty = false;
        g_tui.raw = true;
        return;
    }

    g_tui.raw = true;
    g_tui.fullscreen = true;
    g_img = (TuiImages){0};
    g_img.tmux = getenv("TMUX") && !getenv("ZELLIJ") && !getenv("STY");
    g_img.enabled = image_terminal();
    g_img.id_base = ((u32)getpid() & 0xffffu) << 8;
    agent_log_set_sink(tui_log_sink, NULL);
    g_tui.editing = true;

    term_enter();
    repaint();
}

void tui_suspend(void) {
    if (!g_tui.fullscreen || g_tui.suspended) return;
    term_leave();
    g_tui.suspended = true;
}

void tui_resume(void) {
    if (!g_tui.suspended) return;
    g_tui.suspended = false;
    (void)term_raw();
    term_enter();
    g_tui.frame_valid = false;
    repaint();
    b8 lost = g_img.lost;
    g_img.lost = false;
    if (lost && g_img.at_n && g_reflow.fn && !g_reflow.running) {
        g_reflow.running = true;
        g_reflow.fn(g_reflow.ud);
        g_reflow.running = false;
    }
}

void tui_stop(void) {
    if (!g_tui.fullscreen && g_tui.wrote_any && !g_tui.trail_nl) {
        put_raw("\n", 1);
        g_tui.trail_nl = 1;
        flush_out();
    }
    if (!g_tui.raw) return;
    g_view.active = false;
    agent_log_set_sink(NULL, NULL);
    if (g_tui.fullscreen && !g_tui.suspended) term_leave();
    g_tui.fullscreen = false;
    g_tui.suspended = false;
    g_tui.editing = false;
    g_tui.raw = false;
}

b8 tui_busy(void) {
    return g_tui.busy;
}

b8 tui_queued_pending(void) {
    return g_tui.queued_n != 0;
}

Str tui_queued_take(void) {
    Str out = {g_bulk.queued, g_tui.queued_n};
    if (!out.n) return out;
    g_tui.queued_n = 0;
    g_tui.notice_n = 0;
    repaint();
    return out;
}

void tui_set_busy(b8 busy) {
    if (g_tui.busy == busy) return;
    g_tui.busy = busy;
    repaint();
}

void tui_activity_end(void) {
    if (!g_tui.activity_n) return;
    g_tui.activity_n = 0;
    g_tui.activity_started = 0;
    g_tui.activity_turn = 0;
    g_tui.activity_received = 0;
    g_tui.activity_receiving = false;
    repaint();
}

static void activity_start(Str label, f64 since) {
    if (!g_tui.fullscreen) return;
    if (!label.n) {
        tui_activity_end();
        return;
    }
    size_t n =
        label.n < sizeof g_tui.activity ? label.n : sizeof g_tui.activity;
    if (g_tui.activity_n == n && !memcmp(g_tui.activity, label.p, n)) return;

    f64 now = agent_now_seconds();
    if (!g_tui.activity_n) g_tui.activity_turn = now;
    g_tui.activity_started = since > 0.0 ? since : now;
    g_tui.activity_received = 0;
    g_tui.activity_receiving = false;
    memcpy(g_tui.activity, label.p, n);
    g_tui.activity_n = n;
    repaint();
}

void tui_activity(Str label) {
    activity_start(label, 0.0);
}

void tui_activity_since(Str label, f64 since) {
    activity_start(label, since);
}

void tui_tool_call_progress(size_t received) {
    if (!g_tui.fullscreen) return;
    if (!g_tui.activity_receiving) {
        tui_set_status("preparing tool call");
        tui_activity(STR("preparing tool call"));
    }
    g_tui.activity_received = received;
    g_tui.activity_receiving = true;
}

b8 tui_is_fullscreen(void) {
    return g_tui.fullscreen;
}

size_t tui_body_cols(void) {
    if (!g_tui.fullscreen) return 0;
    size_t rows, cols;
    screen_size(&rows, &cols);
    size_t gutter = cols >= 24 ? TUI_BODY_GUTTER : 1;
    return cols - gutter * 2;
}

size_t tui_row_cols(void) {
    size_t cols = tui_body_cols();
    size_t nest = g_tui.nest_open ? TUI_NEST_CELLS : 0;
    return cols > nest ? cols - nest : 0;
}

i32 tui_input_fd(void) {
    return g_tui.fullscreen && !g_tui.input_eof ? STDIN_FILENO : -1;
}


void tui_set_status(const char *status) {
    size_t n = 0;
    while (status[n] && n + 1 < sizeof g_tui.status) n++;
    memcpy(g_tui.status, status, n);
    g_tui.status[n] = '\0';
    repaint();
}

void tui_set_model(Str model) {
    g_tui.model = model;
    repaint();
}

void tui_set_provider(Str name) {
    g_tui.provider = name.n ? name : provider_from_url(g_tui.base_url);
    repaint();
}

void tui_set_reasoning(Str effort, b8 has_levels) {
    g_tui.reasoning_effort = effort;
    g_tui.reasoning_levels = has_levels;
    repaint();
}

void tui_set_setup(b8 on) {
    if (on) {
        g_tui.model = (Str){0};
        g_tui.provider = (Str){0};
        tui_set_status("setup");
        return;
    }
    tui_set_status("ready");
}

b8 tui_status_visible(TuiStatusItem item) {
    return (size_t)item < TUI_STATUS_N && g_tui.status_visible[item];
}

void tui_set_status_visible(TuiStatusItem item, b8 visible) {
    if ((size_t)item >= TUI_STATUS_N) return;
    g_tui.status_visible[item] = visible;
    repaint();
}

u64 tui_status_fields(void) {
    u64 mask = 0;
    for (size_t i = 0; i < TUI_STATUS_N; i++)
        if (g_tui.status_visible[i]) mask |= (u64)1 << k_status_bit[i];
    return mask;
}

void tui_set_mode(AgentMode mode) {
    g_tui.mode = mode;
    repaint();
}

void tui_set_permissions(PermissionPolicy policy) {
    g_tui.permissions = policy;
    repaint();
}

void tui_set_setup_hint(Str hint) {
    g_tui.setup_hint = hint;
    repaint();
}

TuiCopyResult tui_copy(Str text) {
    if (!text.n || text.n > TUI_SEL_BYTES) return TUI_COPY_TOO_LARGE;
    TuiCopyResult result = copy_send(text);
    g_tui.copy_notice = agent_now_seconds() + 2.0;
    repaint();
    return result;
}

void tui_set_context(size_t tokens, b8 known, b8 exact, size_t window) {
    if (g_tui.context_tokens == tokens && g_tui.context_known == known
        && g_tui.context_exact == exact && g_tui.context_window == window)
        return;
    g_tui.context_tokens = known ? tokens : 0;
    g_tui.context_known = known;
    g_tui.context_exact = known && exact;
    g_tui.context_window = window;
    repaint();
}

void tui_set_todo(size_t done, size_t total) {
    if (g_tui.todo_done == done && g_tui.todo_total == total) return;
    g_tui.todo_done = done;
    g_tui.todo_total = total;
    repaint();
}

void tui_set_cache_window(f64 opened_s) {
    if (g_tui.cache_opened_s == opened_s) return;
    g_tui.cache_opened_s = opened_s;
    repaint();
}


static void put_passthrough(Str seq) {
    put_str("\033Ptmux;");
    for (size_t i = 0; i < seq.n; i++) {
        if (seq.p[i] == '\033') put_raw("\033", 1);
        put_raw(seq.p + i, 1);
    }
    put_str("\033\\");
}


void tui_desktop_notify(Str text) {
    if (!g_tui.tty || !text.n || text.n > AGENT_MAX_NOTIFY_TEXT) return;
    char seq[AGENT_MAX_NOTIFY_TEXT + 8];
    if (text.p[0] >= '0' && text.p[0] <= '9') return;
    size_t n = 0;
    memcpy(seq + n, "\033]9;", 4);
    n += 4;
    memcpy(seq + n, text.p, text.n);
    n += text.n;
    seq[n++] = '\a';
    Str s = {seq, n};
    /* NOTE: TERM covers ssh from inside tmux, which drops $TMUX. screen* is
     * left out: GNU screen sets it too and would print the wrapper. */
    const char *term = getenv("TERM");
    if (getenv("TMUX") || (term && !strncmp(term, "tmux", 4)))
        put_passthrough(s);
    else
        put_raw(s.p, s.n);
    flush_out();
}

void tui_bell(void) {
    if (!g_tui.tty) return;
    put_raw("\a", 1);
    flush_out();
}

void tui_notice(Str msg) {
    if (!g_tui.fullscreen) {
        if (msg.n) {
            tui_block();
            tui_write(msg);
            tui_write(STR("\n"));
        }
        return;
    }
    size_t n = msg.n < sizeof g_tui.notice ? msg.n : sizeof g_tui.notice;
    if (n) memcpy(g_tui.notice, msg.p, n);
    g_tui.notice_n = n;
    repaint();
}

/* INVARIANT: not guarded by `detached`, unlike every other entry point that
 * touches transcript bytes. Coming back from a detached view attaches first
 * and then clears and rebuilds, and a re-render of whichever conversation is
 * showing has to be able to clear it. */
void tui_clear_transcript(void) {
    g_tui.notice_n = 0;
    g_tui.transcript_n = 0;
    g_reflow.fitted = false;
    g_reflow.cols = tui_body_cols();
    g_tui.keep_off = SIZE_MAX;
    g_tui.pend_nl = 0;
    g_tui.trail_nl = 0;
    g_tui.span_n = 0;
    g_tui.span_head = 0;
    g_tui.syntax_n = 0;
    g_tui.syntax_head = 0;
    g_tui.transcript_epoch++;
    g_tui.user_n = 0;
    g_tui.user_open = false;
    g_tui.nest_n = 0;
    g_tui.nest_open = false;
    g_tui.zone_n = 0;
    g_tui.zone_open = 0;
    g_tui.pin_n = 0;
    g_img.at_n = 0;
    g_img.build++;
    g_tui.hover_id = 0;
    find_invalidate();
    wrap_invalidate();
    g_tui.scroll_rows = 0;
    g_tui.frame_valid = false;
    repaint();
}

void tui_transcript_detach(void) {
    g_tui.detached = true;
}

void tui_restyle(void) {
    cursor_tint();
    g_tui.frame_valid = false;
    repaint();
}

void tui_transcript_attach(void) {
    g_tui.detached = false;
}

b8 tui_transcript_detached(void) {
    return g_tui.detached;
}

void tui_zone_begin(u32 id) {
    if (!g_tui.fullscreen || g_tui.detached || !id) return;
    nl_commit();
    g_tui.zone_open = id;
    g_tui.zone_open_a = g_tui.transcript_n;
}

void tui_zone_end(void) {
    if (g_tui.detached || !g_tui.zone_open) return;
    zone_add(g_tui.zone_open_a, g_tui.transcript_n, g_tui.zone_open);
    g_tui.zone_open = 0;
}

static b8 image_terminal(void) {
    if (getenv("TMUX") || getenv("ZELLIJ") || getenv("STY")) return false;
    const char *term = getenv("TERM");
    const char *program = getenv("TERM_PROGRAM");
    if (term
        && (!strcmp(term, "xterm-kitty") || !strcmp(term, "xterm-ghostty")))
        return true;
    if (program && !strcmp(program, "ghostty")) return true;
    return getenv("KITTY_WINDOW_ID") != NULL;
}

static b8 tmux_has_feature(Str features, Str want) {
    for (size_t at = 0; at <= features.n;) {
        size_t end = at;
        while (end < features.n && features.p[end] != ',') end++;
        if (str_eq((Str){features.p + at, end - at}, want)) return true;
        at = end + 1;
    }
    return false;
}

/* NOTE: tmux drops kitty graphics commands unless they come wrapped in its
 * passthrough and `allow-passthrough` is on. Without the RGB feature it also
 * maps a 24-bit color to the palette, which loses the image id that the
 * placeholder color carries. */
static b8 image_tmux_passes(void) {
    char out[1024];
    size_t n = 0;
    if (!clipboard_tmux_query("#{client_termname}\n#{client_termtype}\n"
                              "#{allow-passthrough}\n#{client_termfeatures}",
                              out, sizeof out, &n))
        return false;
    Str reply = {out, n}, name, type, passthrough, features;
    size_t off = 0;
    if (!str_line(reply, &off, &name) || !str_line(reply, &off, &type)
        || !str_line(reply, &off, &passthrough)
        || !str_line(reply, &off, &features))
        return false;
    b8 passes =
        str_eq(passthrough, STR("on")) || str_eq(passthrough, STR("all"));
    b8 draws =
        str_eq(name, STR("xterm-kitty")) || str_eq(name, STR("xterm-ghostty"))
        || str_starts(type, STR("kitty")) || str_starts(type, STR("ghostty"));
    return passes && draws && tmux_has_feature(features, STR("RGB"));
}

static b8 image_cell_pixels(size_t *w, size_t *h) {
    *w = TUI_IMAGE_CELL_W;
    *h = TUI_IMAGE_CELL_H;
    struct winsize ws = {0};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != 0 || !ws.ws_col || !ws.ws_row)
        return false;
    size_t cw = (size_t)ws.ws_xpixel / ws.ws_col;
    size_t ch = (size_t)ws.ws_ypixel / ws.ws_row;
    if (!cw || !ch) return false;
    *w = cw;
    *h = ch;
    return true;
}

static void image_box(size_t cols, size_t rows, u32 *w, u32 *h) {
    size_t cell_w, cell_h;
    u64 scale =
        image_cell_pixels(&cell_w, &cell_h) ? 1 : TUI_IMAGE_UNKNOWN_SCALE;
    u64 bw = (u64)cols * cell_w * scale, bh = (u64)rows * cell_h * scale;
    *w = bw > UINT32_MAX ? UINT32_MAX : (u32)bw;
    *h = bh > UINT32_MAX ? UINT32_MAX : (u32)bh;
}

static void image_fit(u32 w, u32 h, size_t max_cols, size_t max_rows,
                      size_t *cols, size_t *rows) {
    size_t cell_w, cell_h;
    image_cell_pixels(&cell_w, &cell_h);
    u64 c = ((u64)w + cell_w - 1) / cell_w;
    u64 r = ((u64)h + cell_h - 1) / cell_h;
    if (c > max_cols) {
        c = max_cols;
        u64 den = (u64)w * cell_h;
        r = ((u64)h * c * cell_w + den - 1) / den;
    }
    if (r > max_rows) {
        r = max_rows;
        u64 den = (u64)h * cell_w;
        c = ((u64)w * r * cell_h + den - 1) / den;
        if (c > max_cols) c = max_cols;
    }
    *cols = c ? (size_t)c : 1;
    *rows = r ? (size_t)r : 1;
}

static u64 image_key(Str png) {
    enum { WINDOW = 64, SAMPLES = 64 };
    u64 h = hash_add(1469598103934665603ull, &png.n, sizeof png.n);
    if (png.n <= (size_t)WINDOW * SAMPLES) return hash_add(h, png.p, png.n);
    size_t step = (png.n - WINDOW) / (SAMPLES - 1);
    for (size_t i = 0; i < SAMPLES; i++)
        h = hash_add(h, png.p + i * step, WINDOW);
    return hash_add(h, png.p + png.n - WINDOW, WINDOW);
}

static void image_command(const char *keys, i32 n, size_t cap, const u8 *data,
                          size_t data_n) {
    if (n <= 0 || (size_t)n >= cap) return;
    put_str(g_img.tmux ? "\033Ptmux;\033\033_G" : "\033_G");
    put_raw(keys, (size_t)n);
    if (data) {
        put_raw(";", 1);
        b64_put(data, data_n);
    }
    put_str(g_img.tmux ? "\033\033\\\033\\" : "\033\\");
}

static void image_unsend(size_t slot) {
    if (!g_img.live[slot]) return;
    char keys[48];
    i32 n = snprintf(keys, sizeof keys, "a=d,d=I,i=%u,q=2", image_id(slot));
    image_command(keys, n, sizeof keys, NULL, 0);
    g_img.live[slot] = false;
}

static void image_delete(size_t slot) {
    g_img.pending[slot] = false;
    g_img.png[slot] = (Str){0};
    image_unsend(slot);
}

static size_t image_claim(u64 key) {
    size_t slot = g_img.next;
    g_img.next = (slot + 1) % TUI_IMAGE_SLOTS;
    image_delete(slot);
    g_img.pending[slot] = true;
    g_img.key[slot] = key;
    return slot;
}

static void image_send(size_t slot) {
    Str png = g_img.png[slot];
    size_t cols = g_img.cols[slot], rows = g_img.rows[slot];
    u32 sent_w = g_img.src_w[slot], sent_h = g_img.src_h[slot];
    u32 box_w, box_h;
    image_box(cols, rows, &box_w, &box_h);
    Arena *work = g_img.work;
    size_t mark = work ? work->off : 0;
    if (work && (sent_w > box_w || sent_h > box_h)) {
        Str small;
        u32 small_w, small_h;
        if (thumb_png(work, png, box_w, box_h, &small, &small_w, &small_h)
            == THUMB_SCALED) {
            png = small;
            sent_w = small_w;
            sent_h = small_h;
        }
    }
    image_unsend(slot);
    for (size_t at = 0; at < png.n; at += TUI_IMAGE_CHUNK) {
        size_t take =
            png.n - at < TUI_IMAGE_CHUNK ? png.n - at : TUI_IMAGE_CHUNK;
        b8 more = at + take < png.n;
        char keys[96];
        i32 n = at ? snprintf(keys, sizeof keys, "m=%d", more ? 1 : 0)
                   : snprintf(keys, sizeof keys,
                              "a=T,U=1,f=100,i=%u,p=1,c=%zu,r=%zu,q=2,m=%d",
                              image_id(slot), cols, rows, more ? 1 : 0);
        image_command(keys, n, sizeof keys, (const u8 *)png.p + at, take);
    }
    flush_out();
    if (work) work->off = mark;
    g_img.pending[slot] = false;
    g_img.png[slot] = (Str){0};
    g_img.sent_w[slot] = sent_w;
    g_img.sent_h[slot] = sent_h;
    g_img.live[slot] = true;
}

static b8 image_outgrown(size_t slot, size_t cols, size_t rows) {
    u32 sent_w = g_img.sent_w[slot], sent_h = g_img.sent_h[slot];
    if (sent_w >= g_img.src_w[slot] && sent_h >= g_img.src_h[slot])
        return false;
    u32 box_w, box_h, drawn_w, drawn_h;
    image_box(cols, rows, &box_w, &box_h);
    thumb_size(g_img.src_w[slot], g_img.src_h[slot], box_w, box_h, &drawn_w,
               &drawn_h);
    return (u64)drawn_w * 2 > (u64)sent_w * 3
           || (u64)drawn_h * 2 > (u64)sent_h * 3;
}

static void images_send_wanted(void) {
    if (!g_img.any_wanted) return;
    g_img.any_wanted = false;
    for (size_t i = 0; i < TUI_IMAGE_SLOTS; i++) {
        if (!g_img.wanted[i]) continue;
        g_img.wanted[i] = false;
        if (g_img.pending[i]) image_send(i);
    }
}

static void image_place(size_t slot, size_t cols, size_t rows) {
    char keys[80];
    i32 n = snprintf(keys, sizeof keys, "a=p,U=1,i=%u,p=1,c=%zu,r=%zu,q=2",
                     image_id(slot), cols, rows);
    image_command(keys, n, sizeof keys, NULL, 0);
    flush_out();
    g_img.cols[slot] = (u16)cols;
    g_img.rows[slot] = (u16)rows;
}

static size_t image_find(u64 key) {
    for (size_t i = 0; i < TUI_IMAGE_SLOTS; i++)
        if ((g_img.live[i] || g_img.pending[i]) && g_img.key[i] == key)
            return i;
    return SIZE_MAX;
}

static void images_forget(void) {
    for (size_t i = 0; i < TUI_IMAGE_SLOTS; i++) {
        if (!g_img.live[i]) continue;
        image_delete(i);
        g_img.lost = true;
    }
}

static void image_rows_put(size_t slot, size_t cols, size_t rows) {
    char row[TUI_IMAGE_MAX_COLS * 4];
    for (size_t i = 0; i < cols; i++) memcpy(row + i * 4, TUI_IMAGE_CELL, 4);
    if (g_tui.transcript_n && !g_tui.trail_nl && !g_tui.pend_nl)
        g_tui.pend_nl = 1;
    nl_commit();
    size_t total = rows * (cols * 4 + 1) - 1;
    for (size_t r = 0; r < rows; r++) {
        if (r) transcript_put(STR("\n"));
        transcript_put((Str){row, cols * 4});
    }
    if (total > g_tui.transcript_n) return;
    image_range_add(g_tui.transcript_n - total, g_tui.transcript_n, slot, cols);
}

b8 tui_images_shown(void) {
    if (!g_tui.fullscreen || g_tui.detached) return false;
    if (g_img.tmux && !g_img.tmux_asked) {
        g_img.tmux_asked = true;
        g_img.enabled = image_tmux_passes();
    }
    return g_img.enabled;
}

b8 tui_image(Str png, u32 w, u32 h) {
    if (!tui_images_shown() || !w || !h || png.n < 8
        || memcmp(png.p, "\x89PNG\r\n\x1a\n", 8))
        return false;
    size_t nest = g_tui.nest_open ? TUI_NEST_CELLS : 0;
    size_t room = tui_body_cols();
    if (room <= nest) return false;
    room -= nest;
    if (room > TUI_IMAGE_MAX_COLS) room = TUI_IMAGE_MAX_COLS;
    size_t screen_rows, screen_cols;
    screen_size(&screen_rows, &screen_cols);
    size_t max_rows = screen_rows / 2;
    if (max_rows < TUI_IMAGE_MIN_ROWS) max_rows = TUI_IMAGE_MIN_ROWS;
    if (max_rows > TUI_IMAGE_MAX_ROWS) max_rows = TUI_IMAGE_MAX_ROWS;
    size_t cols, rows;
    image_fit(w, h, room, max_rows, &cols, &rows);

    u64 key = image_key(png);
    size_t slot = image_find(key);
    if (slot != SIZE_MAX && g_img.used[slot] == g_img.build
        && g_img.cols[slot] <= room) {
        cols = g_img.cols[slot];
        rows = g_img.rows[slot];
    }
    if (slot == SIZE_MAX) slot = image_claim(key);
    if (!g_img.pending[slot] && image_outgrown(slot, cols, rows))
        g_img.pending[slot] = true;
    if (g_img.pending[slot]) {
        g_img.png[slot] = png;
        g_img.src_w[slot] = w;
        g_img.src_h[slot] = h;
        g_img.cols[slot] = (u16)cols;
        g_img.rows[slot] = (u16)rows;
    } else if (cols != g_img.cols[slot] || rows != g_img.rows[slot]) {
        image_place(slot, cols, rows);
    }
    g_img.used[slot] = g_img.build;
    image_rows_put(slot, cols, rows);
    tui_width_fitted();
    f64 now = agent_now_seconds();
    if (g_winch || now - g_tui.last_paint >= 1.0 / 15.0) repaint();
    return true;
}


void tui_scroll_to_bottom(void) {
    if (!g_tui.scroll_rows) return;
    g_tui.scroll_rows = 0;
    repaint();
}

static size_t rows_below(size_t off) {
    size_t cols = tui_body_cols();
    if (!cols || off >= g_tui.transcript_n) return 0;
    if (g_tui.wrap_cols == cols && g_tui.ckpt_n
        && g_tui.wrap_scanned <= g_tui.transcript_n) {
        size_t lo = 0, hi = g_tui.ckpt_n;
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            if (g_tui.ckpt_off[mid] <= off)
                lo = mid + 1;
            else
                hi = mid;
        }
        size_t k = lo ? lo - 1 : 0;
        Str s = {g_bulk.transcript, g_tui.transcript_n};
        size_t row = k * g_tui.ckpt_step, i = g_tui.ckpt_off[k];
        while (i < off) {
            Row r = row_break(s, i, cols, nest_at_off(i) ? TUI_NEST_CELLS : 0);
            if (r.next <= i || r.next > off) break;
            i = r.next;
            row++;
        }
        size_t all = g_tui.wrap_rows + 1;
        return all > row ? all - row : 1;
    }
    Str tail = {g_bulk.transcript + off, g_tui.transcript_n - off};
    size_t rows = 1;
    for (size_t i = 0;;) {
        Row r =
            row_break(tail, i, cols, nest_at_off(off + i) ? TUI_NEST_CELLS : 0);
        if (r.hard && r.end >= tail.n) break;
        i = r.next;
        rows++;
    }
    return rows;
}


static void find_survey(size_t limit, size_t *count, size_t *last,
                        size_t *rank) {
    size_t n = 0, best = SIZE_MAX, best_rank = 0;
    for (size_t i = find_next_at(0); i != SIZE_MAX; i = find_next_at(i + 1)) {
        if (i < limit) {
            best = i;
            best_rank = n;
        }
        n++;
    }
    *count = n;
    *last = best;
    *rank = best_rank;
}

static void find_goto(size_t off) {
    if (off == SIZE_MAX) return;
    g_tui.find_follow = true;
    if (off >= g_tui.view_first_off && off < g_tui.view_end_off) return;
    size_t view = g_tui.bar_visible ? g_tui.bar_visible : 1;
    size_t keep = view - view / 3;
    if (keep) keep--;
    size_t below = rows_below(off);
    g_tui.scroll_rows = below > keep ? below - keep : 0;
}

static void find_seek(void) {
    g_tui.find_wrapped = false;
    g_tui.find_epoch = g_tui.transcript_epoch;
    g_tui.find_scanned = g_tui.transcript_n;
    if (!g_tui.find_q_n) {
        g_tui.find_count = 0;
        g_tui.find_index = 0;
        g_tui.find_cur = SIZE_MAX;
        g_tui.find_follow = false;
        return;
    }
    size_t limit = g_tui.scroll_rows ? g_tui.view_end_off : g_tui.transcript_n;
    size_t off = SIZE_MAX, rank = 0;
    find_survey(limit, &g_tui.find_count, &off, &rank);
    if (off == SIZE_MAX) {
        off = find_next_at(0);
        rank = 0;
    }
    g_tui.find_cur = off;
    g_tui.find_index = off == SIZE_MAX ? 0 : rank + 1;
    find_goto(off);
}

static void find_refresh(void) {
    if (!g_tui.find_q_n) {
        g_tui.find_count = 0;
        g_tui.find_index = 0;
        g_tui.find_cur = SIZE_MAX;
        g_tui.find_scanned = g_tui.transcript_n;
        g_tui.find_epoch = g_tui.transcript_epoch;
        return;
    }
    if (g_tui.find_epoch == g_tui.transcript_epoch
        && g_tui.find_scanned == g_tui.transcript_n)
        return;
    if (g_tui.find_epoch != g_tui.transcript_epoch
        || g_tui.find_scanned == SIZE_MAX
        || g_tui.find_scanned > g_tui.transcript_n) {
        if (g_tui.find_cur != SIZE_MAX && find_match_at(g_tui.find_cur)) {
            size_t last = SIZE_MAX, rank = 0;
            find_survey(g_tui.find_cur, &g_tui.find_count, &last, &rank);

            g_tui.find_index = last == SIZE_MAX ? 1 : rank + 2;
            g_tui.find_epoch = g_tui.transcript_epoch;
            g_tui.find_scanned = g_tui.transcript_n;
        } else {
            find_seek();
        }
        return;
    }

    size_t q = g_tui.find_q_n;
    size_t from = g_tui.find_scanned > q - 1 ? g_tui.find_scanned - (q - 1) : 0;
    g_tui.find_count += find_count_from(from);
    g_tui.find_scanned = g_tui.transcript_n;
}


static void find_step(i32 dir) {
    find_refresh();
    if (!g_tui.find_count) return;
    if (g_tui.find_cur == SIZE_MAX) {
        find_seek();
        return;
    }
    size_t off = dir < 0 ? find_prev_before(g_tui.find_cur)
                         : find_next_at(g_tui.find_cur + 1);
    g_tui.find_wrapped = off == SIZE_MAX;
    if (g_tui.find_wrapped) {
        off = dir < 0 ? find_prev_before(g_tui.transcript_n) : find_next_at(0);
        g_tui.find_index = dir < 0 ? g_tui.find_count : 1;
    } else {
        g_tui.find_index =
            dir < 0 ? g_tui.find_index - 1 : g_tui.find_index + 1;
    }
    if (off == SIZE_MAX) return;
    g_tui.find_cur = off;
    find_goto(off);
}

static size_t zone_start(u32 id) {
    for (size_t i = g_tui.zone_n; i-- > 0;)
        if (g_tui.zone_id[i] == id) return g_tui.zone_a[i];
    return SIZE_MAX;
}

static size_t pin_start(u32 id) {
    for (size_t i = g_tui.pin_n; i-- > 0;)
        if (g_tui.pin_id[i] == id) return g_tui.pin_off[i];
    return SIZE_MAX;
}

static size_t anchor_start(u32 id) {
    return g_tui.anchor_is_pin ? pin_start(id) : zone_start(id);
}

void tui_pin(u32 id) {
    if (!g_tui.fullscreen || g_tui.detached || !id) return;
    pin_add(g_tui.transcript_n, id);
}

void tui_anchor_zone(u32 id) {
    g_tui.anchor_is_pin = false;
    size_t off = zone_start(id);
    g_tui.anchor_id = off == SIZE_MAX ? 0 : id;
    g_tui.anchor_below = g_tui.anchor_id ? rows_below(off) : 0;
    g_tui.anchor_scroll = g_tui.scroll_rows;
}

void tui_anchor_view(void) {
    g_tui.anchor_id = 0;
    g_tui.anchor_is_pin = true;
    g_tui.anchor_scroll = g_tui.scroll_rows;
    g_tui.anchor_below = 0;

    if (!g_tui.scroll_rows || !g_tui.pin_n) return;

    size_t need = g_tui.scroll_rows + g_tui.bar_visible;

    size_t lo = 0, hi = g_tui.pin_n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (rows_below(g_tui.pin_off[mid]) >= need)
            lo = mid + 1;
        else
            hi = mid;
    }
    size_t i = lo ? lo - 1 : 0;
    g_tui.anchor_id = g_tui.pin_id[i];
    g_tui.anchor_below = rows_below(g_tui.pin_off[i]);
}

void tui_restore_anchor(void) {
    u32 id = g_tui.anchor_id;
    g_tui.anchor_id = 0;

    if (!g_tui.anchor_scroll) return;
    size_t off = id ? anchor_start(id) : SIZE_MAX;
    if (off == SIZE_MAX) {
        if (g_tui.anchor_is_pin) {
            g_tui.scroll_rows = g_tui.anchor_scroll;
            repaint();
        }
        return;
    }
    size_t below = rows_below(off);
    g_tui.scroll_rows =
        below > g_tui.anchor_below
            ? g_tui.anchor_scroll + (below - g_tui.anchor_below)
            : g_tui.anchor_scroll
                  - (g_tui.anchor_below - below < g_tui.anchor_scroll
                         ? g_tui.anchor_below - below
                         : g_tui.anchor_scroll);
    repaint();
}

void tui_clear(void) {
    g_tui.context_tokens = 0;
    g_tui.context_known = false;
    tui_clear_transcript();
}

static void transcript_put(Str s) {
    g_tui.notice_n = 0;

    if (!g_tui.sel_drag && !g_view.active) sel_clear();

    if (s.n >= TUI_TRANSCRIPT_CAP) {
        s.p += s.n - (TUI_TRANSCRIPT_CAP - 1);
        s.n = TUI_TRANSCRIPT_CAP - 1;
        g_tui.transcript_n = 0;
        g_tui.span_n = 0;
        g_tui.span_head = 0;
        g_tui.syntax_n = 0;
        g_tui.syntax_head = 0;
        g_tui.transcript_epoch++;
        g_tui.user_n = 0;
        g_tui.nest_n = g_tui.nest_open ? 1 : 0;
        g_tui.nest_a[0] = 0;
        g_tui.nest_b[0] = SIZE_MAX;
        g_tui.zone_n = 0;
        g_tui.pin_n = 0;
        g_img.at_n = 0;
        g_tui.keep_off = SIZE_MAX;
        find_invalidate();
        wrap_invalidate();
    } else if (g_tui.transcript_n + s.n >= TUI_TRANSCRIPT_CAP) {
        size_t room_for_old = TUI_TRANSCRIPT_CAP - 1 - s.n;
        size_t keep = g_tui.transcript_n;
        if (keep > TUI_TRANSCRIPT_CAP / 2) keep = TUI_TRANSCRIPT_CAP / 2;
        if (keep > room_for_old) keep = room_for_old;
        memmove(g_bulk.transcript,
                g_bulk.transcript + g_tui.transcript_n - keep, keep);
        spans_shift(g_tui.transcript_n - keep);
        syntax_shift(g_tui.transcript_n - keep);
        g_tui.transcript_epoch++;
        users_shift(g_tui.transcript_n - keep);
        nests_shift(g_tui.transcript_n - keep);
        zones_shift(g_tui.transcript_n - keep);
        pins_shift(g_tui.transcript_n - keep);
        images_shift(g_tui.transcript_n - keep);
        find_shift(g_tui.transcript_n - keep);
        if (g_tui.keep_off != SIZE_MAX) {
            size_t delta = g_tui.transcript_n - keep;
            g_tui.keep_off =
                g_tui.keep_off > delta ? g_tui.keep_off - delta : 0;
        }
        g_tui.transcript_n = keep;
        wrap_invalidate();
    }


    size_t cols = g_tui.scroll_rows ? tui_body_cols() : 0;
    size_t rows_before = cols ? wrap_scan(cols) : 0;

    for (size_t i = 0; i < s.n && g_tui.transcript_n + 4 < TUI_TRANSCRIPT_CAP;
         i++) {
        unsigned char c = (unsigned char)s.p[i];
        if (c == '\r') continue;
        if (c == '\t') {
            memcpy(g_bulk.transcript + g_tui.transcript_n, "    ", 4);
            g_tui.transcript_n += 4;
        } else if (c == '\n' || c >= 0x20) {
            g_bulk.transcript[g_tui.transcript_n++] = (char)c;
        } else {
            continue;
        }
        g_tui.trail_nl = c == '\n' ? g_tui.trail_nl + 1 : 0;
    }
    if (cols) {
        size_t rows_after = wrap_scan(cols);
        if (rows_after > rows_before)
            g_tui.scroll_rows += rows_after - rows_before;
    }
}

static void content_put(Str s) {
    if (g_tui.fullscreen) {
        transcript_put(s);
        return;
    }
    if (g_tui.nest_open && (g_tui.trail_nl || !g_tui.wrote_any))
        put_str("\u2502  ");
    put_raw(s.p, s.n);
    g_tui.trail_nl = 0;
    g_tui.wrote_any = true;
}

static void nl_commit(void) {
    size_t n = g_tui.pend_nl;
    if (!n) return;
    g_tui.pend_nl = 0;
    if (n > 2) n = 2;
    if (g_tui.fullscreen) {
        transcript_put((Str){"\n\n", n});
    } else {
        for (size_t i = 0; i < n; i++) {
            if (g_tui.nest_open && (g_tui.trail_nl || i)) put_str("\u2502");
            put_raw("\n", 1);
        }
        g_tui.trail_nl += n;
    }
}

void tui_tool_nest_begin(void) {
    if (g_tui.detached) return;
    g_tui.nest_open = true;
    if (!g_tui.fullscreen) return;
    size_t n = g_tui.nest_n;
    if (n && g_tui.nest_b[n - 1] == g_tui.transcript_n) {
        g_tui.nest_b[n - 1] = SIZE_MAX;
        return;
    }
    if (n == TUI_MAX_NESTS) {
        memmove(g_tui.nest_a, g_tui.nest_a + 1,
                sizeof g_tui.nest_a - sizeof g_tui.nest_a[0]);
        memmove(g_tui.nest_b, g_tui.nest_b + 1,
                sizeof g_tui.nest_b - sizeof g_tui.nest_b[0]);
        n--;
        wrap_invalidate();
    }
    g_tui.nest_a[n] = g_tui.transcript_n;
    g_tui.nest_b[n] = SIZE_MAX;
    g_tui.nest_n = n + 1;
}

void tui_tool_nest_end(void) {
    if (!g_tui.nest_open) return;
    if (!g_tui.detached) nl_commit();
    if (g_tui.fullscreen && g_tui.nest_n)
        g_tui.nest_b[g_tui.nest_n - 1] = g_tui.transcript_n;
    g_tui.nest_open = false;
}

void tui_block(void) {
    if (g_tui.detached) return;
    b8 empty = g_tui.fullscreen ? g_tui.transcript_n == 0 : !g_tui.wrote_any;

    size_t need = empty                ? (g_tui.fullscreen ? 1 : 0)
                  : g_tui.trail_nl < 2 ? 2 - g_tui.trail_nl
                                       : 0;
    if (g_tui.pend_nl < need) g_tui.pend_nl = need;
}

void tui_write(Str s) {
    static u8 poll_skip;
    if (g_tui.fullscreen && (g_winch || poll_skip == 0)) {
        tui_poll_input();
        poll_skip = 63;
    } else if (g_tui.fullscreen) {
        poll_skip--;
    }
    /* INVARIANT: after the pump above, never before it. A detached stream is
     * still a stream: dropping its bytes must not stop the composer and a
     * pending resize from being serviced while it runs. */
    if (g_tui.detached) return;
    if (!s.p || s.n == 0) return;
    for (size_t i = 0; i < s.n;) {
        if (s.p[i] == '\n') {
            g_tui.pend_nl++;
            i++;
            continue;
        }
        size_t k = i;
        while (k < s.n && s.p[k] != '\n') k++;
        nl_commit();
        content_put((Str){s.p + i, k - i});
        i = k;
    }
    if (!g_tui.fullscreen) {
        flush_out();
        return;
    }

    f64 now = agent_now_seconds();
    if (g_winch || now - g_tui.last_paint >= 1.0 / 15.0) repaint();
}

void tui_printf(const char *fmt, ...) {
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    i32 n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    size_t len = (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1;
    tui_write((Str){buf, len});
}


static void write_span(Str s, u8 kind) {
    if (!g_tui.fullscreen) {
        tui_write(s);
        return;
    }
    nl_commit();
    size_t a = g_tui.transcript_n;
    tui_write(s);
    size_t b = g_tui.transcript_n;
    if (b > a) span_add(a, b, kind);
}

void tui_write_styled(Str s, TuiStyle st) {
    static const u8 kinds[] = {
        [TUI_PLAIN] = ROW_PLAIN,   [TUI_HEADING] = ROW_HEADING,
        [TUI_CODE] = ROW_CODE,     [TUI_QUOTE] = ROW_QUOTE,
        [TUI_BOLD] = ROW_BOLD,     [TUI_EMPH] = ROW_EMPH,
        [TUI_MONO] = ROW_MONO,     [TUI_MARKER] = ROW_MARKER,
        [TUI_STRIKE] = ROW_STRIKE, [TUI_REASON] = ROW_REASON,
    };
    if (st == TUI_PLAIN || (size_t)st >= sizeof kinds)
        tui_write(s);
    else
        write_span(s, kinds[st]);
}

void tui_write_muted(Str s) {
    write_span(s, ROW_MUTED);
}
void tui_write_reason(Str s) {
    write_span(s, ROW_REASON);
}
void tui_write_dim(Str s) {
    write_span(s, ROW_DIM);
}
void tui_write_text(Str s) {
    write_span(s, ROW_PLAIN);
}
void tui_write_source(Str s) {
    write_span(s, ROW_SOURCE);
}
void tui_write_tool(Str s) {
    write_span(s, ROW_TOOL);
}
void tui_write_result(Str s) {
    write_span(s, ROW_RESULT);
}
void tui_write_error(Str s) {
    write_span(s, ROW_ERROR);
}
void tui_write_diff_add(Str s) {
    write_span(s, ROW_DIFF_ADD);
}
void tui_write_diff_del(Str s) {
    write_span(s, ROW_DIFF_DEL);
}
void tui_write_diff_add_changed(Str s) {
    write_span(s, ROW_DIFF_ADD_CHANGED);
}
void tui_write_diff_del_changed(Str s) {
    write_span(s, ROW_DIFF_DEL_CHANGED);
}
void tui_write_diff_add_sign(Str s) {
    write_span(s, ROW_DIFF_ADD_SIGN);
}
void tui_write_diff_del_sign(Str s) {
    write_span(s, ROW_DIFF_DEL_SIGN);
}

b8 tui_highlight_enabled(void) {
    return g_tui.fullscreen && g_tui.color;
}

size_t tui_transcript_pos(void) {
    return g_tui.transcript_n;
}
u64 tui_transcript_epoch(void) {
    return g_tui.transcript_epoch;
}

void tui_keep_visible(size_t off) {
    if (!g_tui.detached && off <= g_tui.transcript_n) g_tui.keep_off = off;
}

void tui_syntax_add(size_t a, size_t b, u8 kind) {
    if (g_tui.detached || !tui_highlight_enabled() || a >= b
        || b > g_tui.transcript_n || kind < YHL_SEM_COMMENT
        || kind > YHL_SEM_BUILTIN)
        return;
    size_t last = g_tui.syntax_n ? syntax_slot(g_tui.syntax_n - 1) : 0;
    if (g_tui.syntax_n && g_tui.syntax_k[last] == kind
        && g_tui.syntax_b[last] == a) {
        g_tui.syntax_b[last] = b;
        return;
    }
    if (g_tui.syntax_n == TUI_MAX_SYNTAX) {
        g_tui.syntax_head = (g_tui.syntax_head + 1) % TUI_MAX_SYNTAX;
        g_tui.syntax_n--;
    }
    size_t slot = syntax_slot(g_tui.syntax_n);
    g_tui.syntax_a[slot] = a;
    g_tui.syntax_b[slot] = b;
    g_tui.syntax_k[slot] = kind;
    g_tui.syntax_n++;
}

void tui_syntax_commit(void) {
    repaint();
}

void tui_user_begin(Str timestamp) {
    if (g_tui.detached) return;
    tui_block();
    if (timestamp.n) {
        tui_write_dim(timestamp);
        tui_write(STR("\n"));
    }
    if (!g_tui.fullscreen) {
        tui_write(STR("> "));
        return;
    }
    nl_commit();
    g_tui.user_open_a = g_tui.transcript_n;
    g_tui.user_open = true;
    tui_write(STR("\n"));
}

void tui_user_end(void) {
    if (g_tui.detached || !g_tui.fullscreen || !g_tui.user_open) return;
    tui_write(STR("\n\n"));
    nl_commit();
    size_t b = g_tui.transcript_n;
    user_add(g_tui.user_open_a, b);
    g_tui.user_open = false;
    g_tui.pend_nl = 1;
}

void tui_set_interrupt_flag(volatile sig_atomic_t *flag) {
    g_tui.interrupt = flag;
}

/* NOTE: `pushed` rather than a -1 sentinel on `pushback`, so the whole struct
 * zero-initializes and its 8KB buffer stays in .bss. */
static struct {
    unsigned char b[8192];
    size_t n, at;
    i32 pushback;
    b8 pushed;
} g_input;

static b8 input_buffered(void) {
    return g_input.at < g_input.n;
}

#ifdef AGENT_TESTING
static unsigned long g_idle_seq;
static unsigned long g_input_bytes;

static void idle_beacon(void) {
    if (!g_tui.fullscreen || !g_tui.frame_valid) return;
    char b[96];
    i32 n = snprintf(b, sizeof b, "\033_agent;idle;%lu;%lu;%zux%zu\033\\",
                     ++g_idle_seq, g_input_bytes, g_tui.painted_cols,
                     g_tui.painted_rows);
    if (n > 0 && (size_t)n < sizeof b) {
        put_raw(b, (size_t)n);
        flush_out();
    }
}

static void input_notice(void) {
    static unsigned long last = ~0UL;
    if (!g_tui.fullscreen) return;
    if (g_input_bytes == last) return;
    last = g_input_bytes;
    char b[64];
    int n = snprintf(b, sizeof b, "\033_agent;input;%lu\033\\", g_input_bytes);
    if (n > 0 && (size_t)n < sizeof b) {
        put_raw(b, (size_t)n);
        flush_out();
    }
}
#else
#define idle_beacon()  ((void)0)
#define input_notice() ((void)0)
#endif

static b8 input_ready(i32 timeout_ms) {
    if (g_input.pushed || input_buffered()) return true;
    struct pollfd pfd = {STDIN_FILENO, POLLIN, 0};
    i32 rc = poll(&pfd, 1, timeout_ms);
    return rc > 0 && (pfd.revents & (POLLIN | POLLHUP)) != 0;
}

/* INVARIANT: above every byte, so no byte row can match it and no key can
 * type it. The terminal sends Ctrl-C as SIGINT, and rbyte reports the
 * interrupted read as this key. */
enum { KEY_INTERRUPT = 0x100 };

static b8 key_is_text(i32 c) {
    return (c >= 0x20 && c < 0x7f) || (c >= 0x80 && c < KEY_INTERRUPT);
}

static b8 key_pasted(i32 c) {
    return g_tui.pasting && c != 0x1b && c < KEY_INTERRUPT;
}

static i32 rbyte(void) {
    if (g_input.pushed) {
        g_input.pushed = false;
        return g_input.pushback;
    }
    if (!input_buffered()) {
        idle_beacon();

        ssize_t n = read(STDIN_FILENO, g_input.b, sizeof g_input.b);
        if (n < 0 && errno == EINTR) return g_winch ? -3 : KEY_INTERRUPT;
        if (n <= 0) return -1;
#ifdef AGENT_TESTING
        g_input_bytes += (unsigned long)n;
#endif
        g_input.n = (size_t)n;
        g_input.at = 0;
    }
    return (i32)g_input.b[g_input.at++];
}

static i32 rbyte_soon(void) {
    return input_ready(50) ? rbyte() : -1;
}

enum { PASTE_GRACE_MS = 20 };

static void paste_retire_if_drained(void) {
    if (!g_tui.pasting || input_ready(PASTE_GRACE_MS)) return;
    g_tui.pasting = false;
    g_tui.paste_cr = false;
}

typedef struct {
    i32 final;
    i32 nparams;
    i32 p[4];
    b8 mouse;
} Csi;

static i32 read_csi(Csi *out) {
    memset(out, 0, sizeof *out);
    i32 cur = 0;
    b8 got = false;
    for (;;) {
        i32 c = rbyte_soon();
        if (c < 0) return -1;
        if (c == '<' && out->nparams == 0 && !got) {
            out->mouse = true;
            continue;
        }
        if (c >= '0' && c <= '9') {
            cur = cur * 10 + c - '0';
            got = true;
            continue;
        }
        if (c == ';') {
            if (out->nparams < 4) out->p[out->nparams] = cur;
            out->nparams++;
            cur = 0;
            got = false;
            continue;
        }
        if (c >= 0x20 && c <= 0x2f) continue;
        if (got) {
            if (out->nparams < 4) out->p[out->nparams] = cur;
            out->nparams++;
        }
        out->final = c;
        return c;
    }
}

enum {
    KEY_NONE = 0,
    KEY_IGNORE,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_UP,
    KEY_DOWN,
    KEY_HOME,
    KEY_END,
    KEY_PREV_WORD,
    KEY_NEXT_WORD,
    KEY_NEWLINE,
    KEY_PAGE_UP,
    KEY_PAGE_DOWN,
    KEY_WHEEL_UP,
    KEY_WHEEL_DOWN,
    KEY_MOUSE_DOWN,
    KEY_MOUSE_DRAG,
    KEY_MOUSE_UP,
    KEY_MOUSE_MOVE,
    KEY_SHIFT_TAB,
    KEY_PASTE,
    KEY_DELETE,
    KEY_TOP,
    KEY_BOTTOM,

    KEY_KILL_WORD,
    KEY_KILL_PREV_WORD,
    KEY_REASONING_NEXT,
    KEY_REASONING_PREV,
    KEY_MODEL_NEXT,
    KEY_MODEL_PREV
};

static struct {
    i32 row, col;
} g_mouse;

/* ---- keybindings ---------------------------------------------------------
 * Every key the UI answers is a row of one context's table. A context is one
 * layer of the input chain: the search box, an open screen, the composer, and
 * the line editor the composer and a question share.
 *
 * A key is bound at most once per context, and the compiler enforces it: the
 * tables expand into a `switch`, so a second row for the same key in one
 * table is a duplicate case value and the build fails naming both sites.
 * Where one key means two things, the choice is a branch inside its single
 * row and turns on state; it is never a second binding placed earlier in a
 * chain, which is what used to make the loser silent dead code.
 *
 * Contexts are layered, and the outer one is tried first: the composer and
 * the question each sit over the shared line editor, and their tables run
 * before its own, so a key in both is an override and not a duplicate. Only
 * one context owns the keyboard at a time, so the same byte meaning different
 * things in two of them is intended, and the page `/keys` renders it under
 * both.
 *
 * A row is `X(key, label, help, body)`. `key` is a byte or a KEY_ code,
 * `body` the statements that run, and `label` names the key on the page; an
 * empty label hides the row, which is how an alias nobody types (Ctrl-J for
 * Enter, Ctrl-H for Backspace) stays bound without a line of its own.
 *
 * Ctrl-C reaches a byte table as KEY_INTERRUPT, since the terminal sends it
 * as SIGINT and the interrupt must work while the loop is blocked elsewhere.
 * A 0x03 row beside it is a hidden alias for a terminal whose interrupt key
 * was remapped.
 *
 * KEY_PASTE is deliberately unbound. read_escape consumes the bracketed
 * paste markers and sets `g_tui.pasting` as it goes, so every context reads
 * the same paste state without binding the key itself.
 */

#define KEY_CASE(key, label, help, ...) \
    case key: {                         \
        __VA_ARGS__                     \
    } break;
#define KEY_DOC(key, label, help, ...) {label, help, key},

typedef struct {
    const char *key;
    const char *help;
    i32 code;
} KeyRow;
typedef struct {
    const char *name;
    const KeyRow *rows;
    size_t n;
} KeyContext;

static i32 read_escape(void) {
    i32 first = rbyte_soon();
    if (first < 0) return KEY_NONE;
    if (first == 0x1b) {
        g_input.pushback = 0x1b;
        g_input.pushed = true;
        return KEY_NONE;
    }
    if (first == '\r' || first == '\n') return KEY_NEWLINE;
    if (first == '[') {
        Csi csi;
        i32 final = read_csi(&csi);
        if (csi.mouse && (final == 'M' || final == 'm') && csi.nparams >= 1) {
            i32 button = csi.p[0];
            if (button & 64) return button & 1 ? KEY_WHEEL_DOWN : KEY_WHEEL_UP;
            if (csi.nparams < 3) return KEY_IGNORE;
            g_mouse.col = csi.p[1];
            g_mouse.row = csi.p[2];
            if (final == 'm') return KEY_MOUSE_UP;
            if (button & 32)
                return (button & 3) == 3 ? KEY_MOUSE_MOVE : KEY_MOUSE_DRAG;
            if ((button & 3) == 0) return KEY_MOUSE_DOWN;
            return KEY_IGNORE;
        }
        i32 modifier = csi.nparams >= 2 ? csi.p[1] : 0;
        b8 ctrl = modifier == 5;
        switch (final) {
            case 'D': return ctrl ? KEY_PREV_WORD : KEY_LEFT;
            case 'C': return ctrl ? KEY_NEXT_WORD : KEY_RIGHT;
            case 'A': return KEY_UP;
            case 'B': return KEY_DOWN;
            case 'H': return ctrl ? KEY_TOP : KEY_HOME;
            case 'F': return ctrl ? KEY_BOTTOM : KEY_END;
            case 'Z': return KEY_SHIFT_TAB;
            case '~':
                if (csi.nparams < 1) return KEY_IGNORE;
                if (csi.nparams >= 3 && csi.p[0] == 27 && csi.p[1] == 2
                    && (csi.p[2] == '\r' || csi.p[2] == '\n'))
                    return KEY_NEWLINE;
                if (csi.p[0] == 1 || csi.p[0] == 7)
                    return ctrl ? KEY_TOP : KEY_HOME;
                if (csi.p[0] == 3) return KEY_DELETE;
                if (csi.p[0] == 4 || csi.p[0] == 8)
                    return ctrl ? KEY_BOTTOM : KEY_END;
                if (csi.p[0] == 5) return KEY_PAGE_UP;
                if (csi.p[0] == 6) return KEY_PAGE_DOWN;

                if (csi.p[0] == 200 || csi.p[0] == 201) {
                    g_tui.pasting = csi.p[0] == 200;
                    g_tui.paste_cr = false;
                    return KEY_PASTE;
                }
                return KEY_IGNORE;
            case 'u':
                if (csi.nparams >= 2 && csi.p[1] == 2
                    && (csi.p[0] == '\r' || csi.p[0] == '\n'))
                    return KEY_NEWLINE;
                return KEY_IGNORE;
            default: return KEY_IGNORE;
        }
    }

    if (first == 'O') {
        switch (rbyte_soon()) {
            case 'A': return KEY_UP;
            case 'B': return KEY_DOWN;
            case 'C': return KEY_RIGHT;
            case 'D': return KEY_LEFT;
            case 'H': return KEY_HOME;
            case 'F': return KEY_END;
            default: return KEY_IGNORE;
        }
    }

    switch (first) {
        case 'b':
        case 'B': return KEY_PREV_WORD;
        case 'f':
        case 'F': return KEY_NEXT_WORD;
        case 'd':
        case 'D': return KEY_KILL_WORD;
        case 't': return KEY_REASONING_NEXT;
        case 'T': return KEY_REASONING_PREV;
        case 'm': return KEY_MODEL_NEXT;
        case 'M': return KEY_MODEL_PREV;
        case 0x7f:
        case 0x08: return KEY_KILL_PREV_WORD;
        default: break;
    }
    return KEY_IGNORE;
}

static size_t prev_word(const char *buf, size_t cur) {
    while (cur > 0 && (buf[cur - 1] == ' ' || buf[cur - 1] == '\t')) cur--;
    while (cur > 0 && buf[cur - 1] != ' ' && buf[cur - 1] != '\t') cur--;
    return cur;
}

static size_t line_start(const char *buf, size_t cur) {
    while (cur > 0 && buf[cur - 1] != '\n') cur--;
    return cur;
}

static size_t ctrl_a_start(const char *buf, size_t cur) {
    size_t start = line_start(buf, cur);
    if (cur != start || start == 0) return start;
    return line_start(buf, start - 1);
}

static size_t line_end(const char *buf, size_t n, size_t cur) {
    while (cur < n && buf[cur] != '\n') cur++;
    return cur;
}

static size_t next_word(const char *buf, size_t n, size_t cur) {
    while (cur < n && (buf[cur] == ' ' || buf[cur] == '\t')) cur++;
    while (cur < n && buf[cur] != ' ' && buf[cur] != '\t') cur++;
    return cur;
}


static b8 entry_before(u8 rank_a, u16 depth_a, const char *name_a, u8 rank_b,
                       u16 depth_b, const char *name_b) {
    if (rank_a != rank_b) return rank_a < rank_b;
    if (depth_a != depth_b) return depth_a < depth_b;
    for (size_t i = 0;; i++) {
        char ca = lower_ascii(name_a[i]), cb = lower_ascii(name_b[i]);
        if (ca != cb) return ca < cb;
        if (!ca) return false;
    }
}

static void path_insert(const char *rel, size_t rel_n, u8 rank, u16 depth) {
    if (rel_n + 1 > TUI_PATH_SLOT) return;
    size_t pos = 0;
    while (pos < g_tui.path_n) {
        u16 s = g_tui.path_ord[pos];
        if (entry_before(rank, depth, rel, g_tui.path_rank[s],
                         g_tui.path_depth[s], g_tui.path_slot[s]))
            break;
        pos++;
    }
    u16 slot;
    size_t shift;
    if (g_tui.path_n < TUI_PATH_ENTS) {
        slot = (u16)g_tui.path_n;
        shift = g_tui.path_n - pos;
        g_tui.path_n++;
    } else {
        if (pos + 1 >= TUI_PATH_ENTS) return;
        slot = g_tui.path_ord[TUI_PATH_ENTS - 1];
        shift = TUI_PATH_ENTS - 1 - pos;
    }
    memmove(&g_tui.path_ord[pos + 1], &g_tui.path_ord[pos],
            shift * sizeof g_tui.path_ord[0]);
    g_tui.path_ord[pos] = slot;
    memcpy(g_tui.path_slot[slot], rel, rel_n);
    g_tui.path_slot[slot][rel_n] = '\0';
    g_tui.path_rank[slot] = rank;
    g_tui.path_depth[slot] = depth;
    g_tui.path_ents[slot].name = (Str){g_tui.path_slot[slot], rel_n};
    g_tui.path_ents[slot].desc = (Str){0};
}


static b8 path_rank_of(Str rel, Str name, Str q, u8 *out) {
    if (str_starts_ci(name, q)) {
        *out = 0;
        return true;
    }
    if (str_contains_ci(name, q)) {
        *out = 1;
        return true;
    }
    if (str_contains_ci(rel, q)) {
        *out = 2;
        return true;
    }
    size_t k = 0;
    for (size_t i = 0; i < rel.n && k < q.n; i++)
        if (lower_ascii(rel.p[i]) == lower_ascii(q.p[k])) k++;
    if (k < q.n) return false;
    *out = 3;
    return true;
}

static b8 path_is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static void path_walk(char *path, size_t n, size_t root_n, Str q, u16 depth,
                      u16 max_depth, size_t *budget) {
    DIR *d = opendir(n ? path : ".");
    if (!d) return;
    for (struct dirent *e; *budget && (e = readdir(d)) != NULL;) {
        (*budget)--;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        Str name = str_c(e->d_name);
        if (n + name.n + 2 >= AGENT_MAX_PATH) continue;
        memcpy(path + n, name.p, name.n);
        size_t end = n + name.n;
        path[end] = '\0';
        b8 is_dir;

        if (e->d_type == DT_DIR)
            is_dir = true;
        else if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK)
            is_dir = path_is_dir(path);
        else
            is_dir = false;

        if (is_dir && str_eq(name, STR(".git"))) continue;
        if (!agent_ignore_show()
            && agent_ignore_match(&g_tui.ignore, path, end, is_dir))
            continue;

        u8 rank = is_dir ? 0 : 1;
        Str rel = {path + root_n, end - root_n};
        b8 hit = !q.n || path_rank_of(rel, name, q, &rank);
        if (is_dir) {
            path[end] = '/';
            path[end + 1] = '\0';
            if (hit) path_insert(path, end + 1, rank, depth);
            if (depth < max_depth && *budget) {
                AgentIgnoreMark mark = agent_ignore_mark(&g_tui.ignore);
                agent_ignore_push(&g_tui.ignore, path, end + 1, end + 1);
                path_walk(path, end + 1, root_n, q, (u16)(depth + 1), max_depth,
                          budget);
                agent_ignore_restore(&g_tui.ignore, mark);
            }
        } else if (hit) {
            path_insert(path, end, rank, depth);
        }
    }
    (void)closedir(d);
}


static void path_refresh(Str prefix, Str keep) {
    size_t cut = 0;
    for (size_t i = prefix.n; i-- > 0;)
        if (prefix.p[i] == '/') {
            cut = i + 1;
            break;
        }
    Str dir = {prefix.p, cut};
    Str base = {prefix.p + cut, prefix.n - cut};
    char path[AGENT_MAX_PATH];
    if (dir.n + 1 >= sizeof path) return;
    memcpy(path, dir.p, dir.n);
    path[dir.n] = '\0';

    g_tui.path_n = 0;
    agent_ignore_build(&g_tui.ignore, dir);
    size_t budget = TUI_PATH_SCAN;
    path_walk(path, dir.n, dir.n, base, 0, base.n ? TUI_PATH_DEPTH : 0,
              &budget);

    size_t n = g_tui.path_n;
    for (size_t i = 0; i < n; i++) g_tui.comp_idx[i] = g_tui.path_ord[i];
    g_tui.comp_n = n;
    g_tui.comp_sel = 0;

    for (size_t i = 0; keep.n && i < n; i++)
        if (str_eq(g_tui.path_ents[g_tui.comp_idx[i]].name, keep)) {
            g_tui.comp_sel = i;
            break;
        }
    g_tui.path_mode = n > 0;
}

static b8 path_prefix(Str *out) {
    size_t cur = g_tui.input_cur;
    size_t start = cur;
    while (start > 0) {
        char c = g_bulk.input[start - 1];
        if (c == ' ' || c == '\t' || c == '\n') break;
        start--;
    }
    if (start >= cur || g_bulk.input[start] != '@') return false;
    g_tui.path_at = start;
    *out = (Str){g_bulk.input + start + 1, cur - start - 1};
    return true;
}


static void completion_refresh(void) {
    char keep[AGENT_MAX_PATH];
    size_t keep_n = 0;
    size_t previous = SIZE_MAX;
    if (g_tui.comp_n) {
        Str sel = popup_items()[g_tui.comp_idx[g_tui.comp_sel]].name;
        if (!g_tui.path_mode)
            previous = g_tui.comp_idx[g_tui.comp_sel];
        else if (sel.n <= sizeof keep) {
            memcpy(keep, sel.p, sel.n);
            keep_n = sel.n;
        }
    }
    g_tui.comp_n = 0;
    g_tui.comp_sel = 0;
    g_tui.path_mode = false;
    if (g_tui.comp_dismissed) return;
    Str prefix;
    if (path_prefix(&prefix)) {
        path_refresh(prefix, (Str){keep, keep_n});
        return;
    }
    if (!g_tui.cmds || !g_tui.cmd_n) return;
    Str in = {g_bulk.input, g_tui.input_n};
    if (in.n == 0 || in.p[0] != '/') return;
    for (size_t i = 0; i < in.n; i++)
        if (in.p[i] == ' ' || in.p[i] == '\t' || in.p[i] == '\n') return;
    size_t exact = SIZE_MAX;
    for (size_t i = 0; i < g_tui.cmd_n && g_tui.comp_n < AGENT_MAX_COMMANDS;
         i++) {
        if (!str_starts_ci(g_tui.cmds[i].name, in)) continue;
        if (i == previous) g_tui.comp_sel = g_tui.comp_n;
        if (g_tui.cmds[i].name.n == in.n) exact = g_tui.comp_n;
        g_tui.comp_idx[g_tui.comp_n++] = (u16)i;
    }

    for (size_t a = 0; a < g_tui.alias_n && g_tui.comp_n < AGENT_MAX_COMMANDS;
         a++) {
        if (!str_starts_ci(g_tui.aliases[a].alias, in)) continue;
        size_t cmd = SIZE_MAX;
        for (size_t i = 0; i < g_tui.cmd_n; i++)
            if (str_eq(g_tui.cmds[i].name, g_tui.aliases[a].name)) {
                cmd = i;
                break;
            }
        if (cmd == SIZE_MAX) continue;
        b8 listed = false;
        for (size_t i = 0; i < g_tui.comp_n; i++)
            if (g_tui.comp_idx[i] == cmd) {
                listed = true;
                break;
            }
        if (listed) continue;
        if (cmd == previous) g_tui.comp_sel = g_tui.comp_n;
        if (g_tui.aliases[a].alias.n == in.n) exact = g_tui.comp_n;
        g_tui.comp_idx[g_tui.comp_n++] = (u16)cmd;
    }
    if (exact != SIZE_MAX) g_tui.comp_sel = exact;
}

static void completion_move(i32 delta) {
    if (!g_tui.comp_n) return;
    size_t n = g_tui.comp_n;
    size_t next = g_tui.comp_sel;
    for (size_t tried = 0; tried < n; tried++) {
        next = (next + (delta > 0 ? 1 : n - 1)) % n;
        if (!popup_separator(&popup_items()[g_tui.comp_idx[next]])) {
            g_tui.comp_sel = next;
            return;
        }
    }
}

static b8 completion_would_change(void) {
    if (!g_tui.comp_n) return false;
    if (g_tui.path_mode) return true;
    Str name = g_tui.cmds[g_tui.comp_idx[g_tui.comp_sel]].name;
    return name.n != g_tui.input_n || memcmp(name.p, g_bulk.input, name.n) != 0;
}

static b8 path_is_image(Str name) {
    static const char *const k_ext[] = {".png", ".jpg", ".jpeg", ".gif",
                                        ".webp"};
    for (size_t i = 0; i < sizeof k_ext / sizeof k_ext[0]; i++) {
        size_t n = strlen(k_ext[i]);
        if (name.n <= n) continue;
        size_t at = name.n - n, k = 0;
        while (k < n && lower_ascii(name.p[at + k]) == k_ext[i][k]) k++;
        if (k == n) return true;
    }
    return false;
}


static b8 attach_offered(void) {
    for (size_t i = 0; i < g_tui.cmd_n; i++)
        if (str_eq(g_tui.cmds[i].name, STR("/attach"))) return true;
    return false;
}


static void path_accept(Str name) {
    size_t start = g_tui.path_at + 1;
    size_t cur = g_tui.input_cur;
    size_t tail = g_tui.input_n - cur;
    if (name.n && name.p[name.n - 1] != '/' && name.n <= sizeof g_bulk.attach
        && path_is_image(name) && attach_offered()) {
        memcpy(g_bulk.attach, name.p, name.n);
        g_tui.attach_n = name.n;
        memmove(g_bulk.input + g_tui.path_at, g_bulk.input + cur, tail);
        g_tui.input_n = g_tui.path_at + tail;
        g_tui.input_cur = g_tui.path_at;
        g_bulk.input[g_tui.input_n] = '\0';
        g_tui.comp_n = 0;
        g_tui.comp_sel = 0;
        g_tui.path_mode = false;
        g_tui.comp_dismissed = true;
        return;
    }
    if (start + name.n + tail + 1 > sizeof g_bulk.input) return;
    memmove(g_bulk.input + start + name.n, g_bulk.input + cur, tail);
    memcpy(g_bulk.input + start, name.p, name.n);
    g_tui.input_n = start + name.n + tail;
    g_tui.input_cur = start + name.n;
    g_bulk.input[g_tui.input_n] = '\0';
    if (name.n && name.p[name.n - 1] == '/') {
        g_tui.comp_dismissed = false;
        completion_refresh();
        return;
    }
    g_tui.comp_n = 0;
    g_tui.comp_sel = 0;
    g_tui.path_mode = false;
    g_tui.comp_dismissed = true;
}

static void completion_accept(void) {
    if (!g_tui.comp_n) return;
    if (g_tui.path_mode) {
        path_accept(g_tui.path_ents[g_tui.comp_idx[g_tui.comp_sel]].name);
        return;
    }
    Str name = g_tui.cmds[g_tui.comp_idx[g_tui.comp_sel]].name;
    size_t n =
        name.n < sizeof g_bulk.input - 1 ? name.n : sizeof g_bulk.input - 1;
    memcpy(g_bulk.input, name.p, n);
    g_bulk.input[n] = '\0';
    g_tui.input_n = n;
    g_tui.input_cur = n;
    g_tui.comp_n = 0;
    g_tui.comp_sel = 0;
    g_tui.comp_dismissed = true;
}

b8 tui_show_ignored(void) {
    return agent_ignore_show();
}

void tui_set_show_ignored(b8 on) {
    agent_ignore_set_show(on);
}

b8 tui_justify(void) {
    return g_tui.justify;
}


void tui_set_justify(b8 on) {
    if (g_tui.justify == on) return;
    g_tui.justify = on;
    g_tui.frame_valid = false;
}

void tui_set_history(History *h) {
    g_tui.hist = h;
    g_tui.draft_n = 0;
    g_tui.hist_nav = false;
    if (h) history_reset_cursor(h);
}

static void composer_load(char *buf, size_t *n, size_t *cur, Str s) {
    size_t take = s.n < AGENT_LINE_BUF - 1 ? s.n : AGENT_LINE_BUF - 1;
    if (take) memmove(buf, s.p, take);
    buf[take] = '\0';
    *n = take;
    *cur = take;

    g_tui.input_top = 0;
    g_tui.goal_col_valid = false;
}

static b8 composer_move_row(i32 dir, const char *buf, size_t n, size_t *cur) {
    size_t mark = composer_marker(buf, n);
    Str s = {(char *)buf + mark, n - mark};
    size_t view_cur = *cur > mark ? *cur - mark : 0;
    size_t cols = tui_body_cols();
    if (!cols) return false;
    size_t row = 0, col = 0;
    size_t total = text_rows(s, cols, 2, view_cur, &row, &col);
    if (dir < 0 ? row == 0 : row + 1 >= total) return false;
    if (!g_tui.goal_col_valid) {
        g_tui.goal_col = col;
        g_tui.goal_col_valid = true;
    }
    size_t want = dir < 0 ? row - 1 : row + 1;
    *cur = mark + row_col_off(s, cols, 2, want, g_tui.goal_col);
    return true;
}


static b8 history_recall(i32 dir, char *buf, size_t *n, size_t *cur) {
    History *h = g_tui.hist;
    if (!h || !h->n) return false;
    Str entry;
    if (dir < 0) {
        if (!history_browsing(h)) {
            memcpy(g_bulk.draft, buf, *n);
            g_tui.draft_n = *n;
        }
        if (!history_prev(h, &entry)) return false;
        composer_load(buf, n, cur, entry);
        return true;
    }
    if (!history_browsing(h)) return false;
    if (history_next(h, &entry)) {
        composer_load(buf, n, cur, entry);
        return true;
    }
    composer_load(buf, n, cur, (Str){g_bulk.draft, g_tui.draft_n});
    return true;
}

void tui_set_input_at(Str s, size_t cur) {
    if (!g_tui.fullscreen) return;
    composer_load(g_bulk.input, &g_tui.input_n, &g_tui.input_cur, s);
    if (cur < g_tui.input_n) g_tui.input_cur = cur;
    g_tui.comp_dismissed = false;
    g_tui.hist_nav = false;
    completion_refresh();
    repaint();
}

void tui_set_input(Str s) {
    tui_set_input_at(s, s.n);
}

Str tui_input(void) {
    if (!g_tui.fullscreen) return (Str){0};
    return (Str){g_bulk.input, g_tui.input_n};
}

void tui_set_commands(const TuiCmd *cmds, size_t n) {
    g_tui.cmds = cmds;
    g_tui.cmd_n = n < AGENT_MAX_COMMANDS ? n : AGENT_MAX_COMMANDS;
}

void tui_set_aliases(const TuiAlias *aliases, size_t n) {
    g_tui.aliases = aliases;
    g_tui.alias_n = n;
}

static void pick_filter(Str query, b8 fuzzy) {
    g_tui.comp_n = 0;
    Str heading = {0};
    for (size_t i = 0; i < g_tui.cmd_n && g_tui.comp_n < AGENT_MAX_POPUP; i++) {
        const TuiCmd *cmd = &g_tui.cmds[i];
        if (popup_separator(cmd)) {
            heading = cmd->name;
            if (query.n) continue;
        }
        b8 hit = fuzzy ? str_fuzzy_ci(cmd->name, query)
                             || (query.n && str_contains_ci(heading, query))
                       : str_contains_ci(cmd->name, query);
        if (hit) g_tui.comp_idx[g_tui.comp_n++] = (u16)i;
    }

    g_tui.comp_sel = g_tui.pick_end && g_tui.comp_n ? g_tui.comp_n - 1 : 0;
    if (g_tui.comp_n
        && popup_separator(&g_tui.cmds[g_tui.comp_idx[g_tui.comp_sel]]))
        completion_move(g_tui.pick_end ? -1 : 1);
}


static void scroll_to_top(void) {
    g_tui.scroll_rows = SIZE_MAX;
    repaint();
}


#define SCROLL_KEYS(X)                                                        \
    X(KEY_PAGE_UP, "PgUp", "Scrolls the transcript up a page",                \
      g_tui.scroll_rows += page;)                                             \
    X(KEY_PAGE_DOWN, "PgDn", "Scrolls the transcript down a page",            \
      g_tui.scroll_rows =                                                     \
          g_tui.scroll_rows > page ? g_tui.scroll_rows - page : 0;)           \
    X(KEY_WHEEL_UP, "", "", g_tui.scroll_rows += 3;)                          \
    X(KEY_WHEEL_DOWN, "", "",                                                 \
      g_tui.scroll_rows = g_tui.scroll_rows > 3 ? g_tui.scroll_rows - 3 : 0;) \
    X(KEY_HOME, "Home",                                                       \
      "Scrolls to the top of the transcript, where the context above does "   \
      "not take the key",                                                     \
      scroll_to_top();)                                                       \
    X(KEY_END, "End",                                                         \
      "Scrolls to the bottom of the transcript, where the context above "     \
      "does not take the key",                                                \
      tui_scroll_to_bottom();)                                                \
    X(KEY_TOP, "Ctrl-Home", "Scrolls to the top of the transcript",           \
      scroll_to_top();)                                                       \
    X(KEY_BOTTOM, "Ctrl-End", "Scrolls to the bottom of the transcript",      \
      tui_scroll_to_bottom();)

static const KeyRow k_scroll_rows[] = {SCROLL_KEYS(KEY_DOC)};

static b8 scroll_key(i32 key) {
    size_t rows, cols;
    screen_size(&rows, &cols);
    (void)cols;
    size_t page = rows > 4 ? rows - 4 : 1;
    switch (key) {
        SCROLL_KEYS(KEY_CASE)
        default: return false;
    }
    g_tui.find_follow = false;
    return true;
}

static void view_close(void) {
    if (!g_view.active) return;
    g_view.active = false;
    g_view.modal = false;
    g_view.close_down = false;
    g_tui.frame_valid = false;
    sel_clear();
    repaint();
}

static size_t view_visible_rows(void) {
    return g_view.bottom_row > g_view.top_row + 1
               ? g_view.bottom_row - g_view.top_row - 1
               : 1;
}

static void view_move(i32 delta) {
    size_t visible = view_visible_rows();
    size_t max_top =
        g_view.total_rows > visible ? g_view.total_rows - visible : 0;
    if (delta < 0) {
        size_t step = (size_t)(-delta);
        g_view.top = g_view.top > step ? g_view.top - step : 0;
    } else {
        size_t step = (size_t)delta;
        g_view.top =
            step > max_top - (g_view.top < max_top ? g_view.top : max_top)
                ? max_top
                : g_view.top + step;
    }
}

static b8 view_close_cell(i32 row, i32 col) {
    if (row < 1 || col < 1) return false;
    size_t r = (size_t)row, c = (size_t)col;
    return r == g_view.top_row && c + 2 >= g_view.right_col
           && c <= g_view.right_col + 1;
}

static void view_end(void) {
    size_t visible = view_visible_rows();
    g_view.top = g_view.total_rows > visible ? g_view.total_rows - visible : 0;
}

static b8 view_hand_to_composer(i32 c) {
    g_input.pushback = c;
    g_input.pushed = true;
    return false;
}

#define VIEW_KEYS(X)                                                      \
    X('q', "q", "Closes the view", return false;)                         \
    X(0x0d, TUI_KEY_ENTER, "Closes the view", return false;)              \
    X(0x0a, "", "", return false;)                                        \
    X(KEY_INTERRUPT, "Ctrl-C", "Closes the view, or interrupts the turn", \
      if (g_view.modal) return false;)                                    \
    X(0x03, "", "", if (g_view.modal) return false;)                      \
    X('j', "j", "Moves down one row", view_move(1);)                      \
    X('k', "k", "Moves up one row", view_move(-1);)                       \
    X(' ', TUI_KEY_SPACE, "Moves down a page", view_move((i32)page);)     \
    X('b', "b", "Moves up a page", view_move(-(i32)page);)                \
    X(0x04, "Ctrl-D", "Moves down half a page", view_move((i32)half);)    \
    X(0x15, "Ctrl-U", "Moves up half a page", view_move(-(i32)half);)     \
    X('g', "g", "Goes to the first row", g_view.top = 0;)                 \
    X('G', "G", "Goes to the last row", view_end();)                      \
    X(0x0c, "Ctrl-L", "Redraws the screen", g_tui.frame_valid = false;)

#define VIEW_ESCAPE_KEYS(X)                                               \
    X(KEY_NONE, TUI_KEY_ESC, "Closes the view", return false;)            \
    X(KEY_UP, TUI_KEY_UP, "Moves up one row", view_move(-1);)             \
    X(KEY_DOWN, TUI_KEY_DOWN, "Moves down one row", view_move(1);)        \
    X(KEY_PAGE_UP, "PgUp", "Moves up a page", view_move(-(i32)page);)     \
    X(KEY_PAGE_DOWN, "PgDn", "Moves down a page", view_move((i32)page);)  \
    X(KEY_WHEEL_UP, "", "", view_move(-3);)                               \
    X(KEY_WHEEL_DOWN, "", "", view_move(3);)                              \
    X(KEY_HOME, "Home", "Goes to the first row", g_view.top = 0;)         \
    X(KEY_TOP, "", "", g_view.top = 0;)                                   \
    X(KEY_END, "End", "Goes to the last row", view_end();)                \
    X(KEY_BOTTOM, "", "", view_end();)                                    \
    X(KEY_MOUSE_DOWN, "Click", "Starts a selection, or closes on the X",  \
      g_view.close_down = view_close_cell(g_mouse.row, g_mouse.col);      \
      if (!g_view.close_down) sel_begin(g_mouse.row, g_mouse.col);)       \
    X(KEY_MOUSE_DRAG, "Drag", "Extends the selection",                    \
      g_view.close_down = false;                                          \
      sel_extend(g_mouse.row, g_mouse.col);)                              \
    X(KEY_MOUSE_UP, "", "",                                               \
      b8 close =                                                          \
          g_view.close_down && view_close_cell(g_mouse.row, g_mouse.col); \
      g_view.close_down = false; sel_finish(); if (close) return false;)

static const KeyRow k_view_rows[] = {VIEW_KEYS(KEY_DOC)};
static const KeyRow k_view_escape_rows[] = {VIEW_ESCAPE_KEYS(KEY_DOC)};


static b8 view_feed(i32 c) {
    if (!g_view.active) return false;
    if (c == -3) {
        repaint();
        return true;
    }
    if (c < 0) return false;
    size_t page = view_visible_rows();
    size_t half = page / 2 ? page / 2 : 1;
    if (page > 1) page--;
    if (c == 0x1b) {
        switch (read_escape()) {
            VIEW_ESCAPE_KEYS(KEY_CASE)
            default: break;
        }
    } else {
        switch (c) {
            VIEW_KEYS(KEY_CASE)
            default:
                if (key_is_text(c)) return view_hand_to_composer(c);
                break;
        }
    }
    repaint();
    return true;
}

static void view_run(void) {
    g_view.modal = true;
    while (g_view.active && view_feed(rbyte())) {}
    view_close();
}

static void pick_search_row(Str query, b8 settings) {
    char row[sizeof g_tui.notice];
    i32 n =
        snprintf(row, sizeof row, "search: %.*s%s%s", (i32)query.n, query.p,
                 g_tui.comp_n ? "" : "  (no match)",
                 settings && !query.n
                     ? " · " TUI_KEY_SPACE " or " TUI_KEY_LEFT "/" TUI_KEY_RIGHT
                       " changes the selected row · " TUI_KEY_ESC " closes"
                     : "");
    if (n < 0) return;
    size_t len = (size_t)n < sizeof row ? (size_t)n : sizeof row - 1;
    tui_notice((Str){row, len});
}


typedef enum { PICK_CHOOSE, PICK_SETTINGS, PICK_INFO } PickKind;


static void pick_reselect(Str query, b8 fuzzy, size_t keep) {
    pick_filter(query, fuzzy);
    for (size_t i = 0; i < g_tui.comp_n; i++)
        if (g_tui.comp_idx[i] == keep && !popup_separator(&g_tui.cmds[keep])) {
            g_tui.comp_sel = i;
            return;
        }
}


static void pick_settings_act(const TuiSettings *set, Str query, i32 delta) {
    if (!set || !g_tui.comp_n) return;
    size_t row = g_tui.comp_idx[g_tui.comp_sel];
    if (popup_separator(&g_tui.cmds[row])) return;
    set->act(set->ud, row, delta);
    size_t n = set->build(set->ud);
    if (n > set->max) n = set->max;
    if (n > AGENT_MAX_POPUP) n = AGENT_MAX_POPUP;
    if (!n) return;
    g_tui.cmd_n = n;
    pick_reselect(query, true, row < n ? row : n - 1);
}

typedef struct {
    b8 active;
    b8 modal;
    b8 search;
    b8 has_set;
    b8 chosen;
    b8 has_action;
    b8 expired;
    b8 amendable;
    b8 amended;
    PickKind kind;
    TuiSettings set;
    TuiPickAction action;
    size_t out;

    i32 timeout_ms;
    size_t fallback;
    f64 deadline;
    char query[TUI_PICK_QUERY];
    size_t query_n;
    const TuiCmd *saved_cmds;
    const TuiMark *saved_marks;
    size_t saved_cmd_n;
    b8 saved_dismissed;
    char saved_status[sizeof g_tui.status];
    char saved_notice[sizeof g_tui.notice];
    size_t saved_notice_n;
} Pick;

static Pick g_pick;

static void pick_close(void);

static b8 pick_open(Str title, const TuiCmd *items, const TuiMark *marks,
                    size_t n, size_t search_n, TuiPickAnchor anchor,
                    size_t start, PickKind kind, const TuiSettings *set,
                    const TuiPickAction *act, b8 modal) {
    size_t keep_off = g_tui.keep_off;
    g_tui.keep_off = SIZE_MAX;
    if (!g_tui.fullscreen || !items || !n) return false;
    if (terminal_too_small()) {
        repaint();
        return false;
    }

    if (g_tui.find_open) find_close();
    if (g_view.active && modal && !g_view.modal) view_close();
    if (g_view.active) return false;
    if (g_pick.active && modal && !g_pick.modal) pick_close();
    if (g_pick.active) return false;
    if (n > AGENT_MAX_POPUP) n = AGENT_MAX_POPUP;

    memset(&g_pick, 0, sizeof g_pick);
    g_pick.active = true;
    g_pick.modal = modal;
    g_pick.kind = kind;
    if (set) {
        g_pick.set = *set;
        g_pick.has_set = true;
    }
    g_pick.saved_cmds = g_tui.cmds;
    g_pick.saved_marks = g_tui.marks;
    g_pick.saved_cmd_n = g_tui.cmd_n;
    g_pick.saved_dismissed = g_tui.comp_dismissed;
    g_pick.saved_notice_n = g_tui.notice_n;
    memcpy(g_pick.saved_status, g_tui.status, sizeof g_pick.saved_status);
    memcpy(g_pick.saved_notice, g_tui.notice, sizeof g_pick.saved_notice);
    g_tui.keep_off = keep_off;

    b8 settings = kind == PICK_SETTINGS;

    g_pick.search =
        settings || (kind == PICK_CHOOSE && search_n > TUI_PICK_SEARCH_MIN);

    g_tui.cmds = items;
    g_tui.marks = marks;
    g_tui.cmd_n = n;
    g_tui.path_mode = false;
    g_tui.picking = true;
    g_tui.comp_n = n;
    g_tui.pick_end = anchor == TUI_PICK_LAST;
    g_tui.comp_sel = start < n ? start : (g_tui.pick_end ? n - 1 : 0);
    for (size_t i = 0; i < n; i++) g_tui.comp_idx[i] = (u16)i;
    if (popup_separator(&items[g_tui.comp_idx[g_tui.comp_sel]]))
        completion_move(g_tui.pick_end ? -1 : 1);

    if (g_pick.search)
        pick_search_row((Str){g_pick.query, g_pick.query_n}, settings);
    if (kind == PICK_INFO && !g_tui.notice_n)
        tui_notice(STR(TUI_KEY_UP "/" TUI_KEY_DOWN
                                  " reads the page - " TUI_KEY_ENTER
                                  " or " TUI_KEY_ESC " closes"));
    if (act) {
        g_pick.action = *act;
        g_pick.has_action = true;

        if (act->hint.n && !g_tui.notice_n) tui_notice(act->hint);
    }
    char status[sizeof g_tui.status];
    snprintf(status, sizeof status, "%.*s", (i32)title.n, title.p);
    tui_set_status(status);
    return true;
}

static b8 pick_requery(void) {
    b8 settings = g_pick.kind == PICK_SETTINGS;
    Str query = {g_pick.query, g_pick.query_n};
    pick_filter(query, settings);
    pick_search_row(query, settings);
    return true;
}


static b8 pick_typed(i32 c) {
    if (!g_pick.search) {
        repaint();
        return true;
    }
    if (!key_is_text(c) || g_pick.query_n + 1 >= sizeof g_pick.query)
        return true;
    g_pick.query[g_pick.query_n++] = (char)c;
    return pick_requery();
}

static b8 pick_erase(void) {
    if (!g_pick.search) {
        repaint();
        return true;
    }
    if (g_pick.query_n)
        g_pick.query_n = prev_glyph(g_pick.query, g_pick.query_n);
    return pick_requery();
}

static b8 pick_clear(void) {
    if (!g_pick.search) {
        repaint();
        return true;
    }
    g_pick.query_n = 0;
    return pick_requery();
}

static b8 pick_act(const TuiSettings *set, i32 delta) {
    if (!g_tui.comp_n) return true;
    pick_settings_act(set, (Str){g_pick.query, g_pick.query_n}, delta);
    repaint();
    return true;
}

static b8 pick_row_action(TuiPickKey key) {
    const TuiPickAction *a = &g_pick.action;
    if (!g_pick.has_action) return true;
    const TuiPickBinding *binding = NULL;
    for (size_t i = 0; i < a->n_bindings; i++)
        if (a->bindings[i].key == key) {
            binding = &a->bindings[i];
            break;
        }
    if (!binding) return true;
    size_t row = g_tui.comp_n ? g_tui.comp_idx[g_tui.comp_sel] : SIZE_MAX;
    size_t moved = row;
    size_t n = binding->act(binding->ud, row, &moved);
    if (n > a->max) n = a->max;
    if (n > AGENT_MAX_POPUP) n = AGENT_MAX_POPUP;
    if (!n) return false;
    g_tui.cmd_n = n;
    pick_reselect((Str){g_pick.query, g_pick.query_n}, false,
                  moved < n ? moved : n - 1);
    repaint();
    return true;
}

static b8 pick_enter(const TuiSettings *set) {
    if (g_pick.kind == PICK_INFO) return false;
    if (!g_tui.comp_n) return true;
    if (popup_separator(&g_tui.cmds[g_tui.comp_idx[g_tui.comp_sel]]))
        return true;
    if (g_pick.kind == PICK_SETTINGS) return pick_act(set, 1);
    g_pick.out = g_tui.comp_idx[g_tui.comp_sel];
    g_pick.chosen = true;
    return false;
}

static b8 pick_amend(const TuiSettings *set) {
    if (!g_pick.amendable) {
        repaint();
        return true;
    }
    b8 open = pick_enter(set);
    g_pick.amended = g_pick.chosen;
    return open;
}

#define PICK_KEYS(X)                                                           \
    X(0x0d, TUI_KEY_ENTER, "Chooses the row, or acts on it",                   \
      return pick_enter(set);)                                                 \
    X(0x0a, "", "", return pick_enter(set);)                                   \
    X(0x09, TUI_KEY_TAB,                                                       \
      "Chooses the row and adds free text to it, where offered",               \
      return pick_amend(set);)                                                 \
    X(KEY_INTERRUPT, "Ctrl-C",                                                 \
      "Closes without choosing, or interrupts the turn",                       \
      if (g_pick.modal) return false;)                                         \
    X(0x03, "", "", if (g_pick.modal) return false;)                           \
    X(0x04, "", "", return false;)                                             \
    X(' ', TUI_KEY_SPACE, "Acts on the settings row",                          \
      if (!settings) return pick_typed(c);                                     \
      return pick_act(set, 1);)                                                \
    X(0x0e, "Ctrl-N", "Moves to the next row", completion_move(1);)            \
    X(0x10, "Ctrl-P", "Moves to the previous row", completion_move(-1);)       \
    X(0x06, TUI_KEY_FAVORITE, "Favorites the row, on a list that offers it",   \
      return pick_row_action(TUI_PICK_FAVORITE);)                              \
    X(0x05, TUI_KEY_CONFIGURE, "Configures the row, on a list that offers it", \
      return pick_row_action(TUI_PICK_CONFIGURE);)                             \
    X(0x0f, TUI_KEY_OTHER_VALUE,                                               \
      "Asks for another value, on a list that offers it",                      \
      return pick_row_action(TUI_PICK_OTHER_VALUE);)                           \
    X(0x18, TUI_KEY_DELETE, "Deletes the row, on a list that offers it",       \
      return pick_row_action(TUI_PICK_DELETE);)                                \
    X(0x13, TUI_KEY_SMALL, "Sets the small model, on a list that offers it",   \
      return pick_row_action(TUI_PICK_SMALL);)                                 \
    X(0x7f, "Backspace", "Deletes the last glyph of the query",                \
      return pick_erase();)                                                    \
    X(0x08, "", "", return pick_erase();)                                      \
    X(0x15, "Ctrl-U", "Clears the query", return pick_clear();)                \
    X(0x0c, "Ctrl-L", "Redraws the screen", g_tui.frame_valid = false;)

#define PICK_ESCAPE_KEYS(X)                                                  \
    X(KEY_NONE, TUI_KEY_ESC, "Closes without choosing", return false;)       \
    X(KEY_DOWN, TUI_KEY_DOWN, "Moves to the next row", completion_move(1);)  \
    X(KEY_UP, TUI_KEY_UP, "Moves to the previous row", completion_move(-1);) \
    X(KEY_RIGHT, TUI_KEY_RIGHT, "Acts on the settings row forwards",         \
      if (settings) return pick_act(set, 1);)                                \
    X(KEY_LEFT, TUI_KEY_LEFT, "Acts on the settings row backwards",          \
      if (settings) return pick_act(set, -1);)                               \
    X(KEY_MOUSE_DOWN, "Click", "Starts a selection",                         \
      sel_begin(g_mouse.row, g_mouse.col);                                   \
      keep_sel = true;)                                                      \
    X(KEY_MOUSE_DRAG, "Drag", "Extends the selection",                       \
      sel_extend(g_mouse.row, g_mouse.col);                                  \
      keep_sel = true;)                                                      \
    X(KEY_MOUSE_UP, "", "", sel_finish(); keep_sel = true;)                  \
    X(KEY_MOUSE_MOVE, "", "", keep_sel = true;)

static const KeyRow k_pick_rows[] = {PICK_KEYS(KEY_DOC)};
static const KeyRow k_pick_escape_rows[] = {PICK_ESCAPE_KEYS(KEY_DOC)};

static b8 pick_feed(i32 c) {
    if (!g_pick.active) return false;
    b8 settings = g_pick.kind == PICK_SETTINGS;
    const TuiSettings *set = g_pick.has_set ? &g_pick.set : NULL;

    if (c == -3) {
        repaint();
        return true;
    }

    if (c < 0) return false;
    if (key_pasted(c)) {
        if (c == '\r' || c == '\n') return true;
        return pick_typed(c);
    }
    if (c == 0x1b) {
        i32 key = read_escape();
        b8 keep_sel = false;
        switch (key) {
            PICK_ESCAPE_KEYS(KEY_CASE)
            default: scroll_key(key); break;
        }
        if (!keep_sel) sel_clear();
        repaint();
        return true;
    }
    sel_clear();
    switch (c) {
        PICK_KEYS(KEY_CASE)
        default: return pick_typed(c);
    }
    repaint();
    return true;
}

static void pick_close(void) {
    if (!g_pick.active) return;
    g_tui.cmds = g_pick.saved_cmds;
    g_tui.marks = g_pick.saved_marks;
    g_tui.cmd_n = g_pick.saved_cmd_n;

    g_tui.comp_n = 0;
    g_tui.comp_sel = 0;
    g_tui.pick_end = false;
    g_tui.picking = false;
    g_tui.comp_dismissed = g_pick.saved_dismissed;
    memcpy(g_tui.notice, g_pick.saved_notice, sizeof g_tui.notice);
    g_tui.notice_n = g_pick.saved_notice_n;
    g_tui.keep_off = SIZE_MAX;
    g_pick.active = false;
    g_pick.modal = false;
    completion_refresh();
    memcpy(g_tui.status, g_pick.saved_status, sizeof g_tui.status);
    repaint();
}

static void pick_run(void) {
    g_pick.modal = true;
    while (g_pick.active) {
        if (g_pick.timeout_ms > 0) {
            f64 left = g_pick.deadline - agent_now_seconds();
            if (left <= 0.0) {
                g_pick.out = g_pick.fallback;
                g_pick.chosen = true;
                g_pick.expired = true;
                break;
            }

            i32 ms = left > 3600.0 ? 3600 * 1000 : (i32)(left * 1000.0) + 1;
            idle_beacon();
            if (!input_ready(ms)) {
                if (g_winch) repaint();
                continue;
            }
            g_pick.deadline =
                agent_now_seconds() + (f64)g_pick.timeout_ms / 1000.0;
        }
        if (!pick_feed(rbyte())) break;
    }
    pick_close();
}

static b8 pick_impl(Str title, const TuiCmd *items, const TuiMark *marks,
                    size_t n, size_t search_n, TuiPickAnchor anchor,
                    size_t start, PickKind kind, size_t *out,
                    const TuiSettings *set, const TuiPickAction *act,
                    i32 timeout_ms, b8 amendable) {
    if (!out) return false;
    if (!pick_open(title, items, marks, n, search_n, anchor, start, kind, set,
                   act, true))
        return false;

    g_pick.amendable = amendable;
    if (timeout_ms > 0 && start < g_tui.cmd_n) {
        g_pick.timeout_ms = timeout_ms;
        g_pick.fallback = start;
        g_pick.deadline = agent_now_seconds() + (f64)timeout_ms / 1000.0;
    }
    pick_run();
    if (g_pick.chosen) *out = g_pick.out;
    return g_pick.chosen;
}

b8 tui_pick(Str title, const TuiCmd *items, size_t n, TuiPickAnchor anchor,
            size_t start, size_t *out) {
    return pick_impl(title, items, NULL, n, n, anchor, start, PICK_CHOOSE, out,
                     NULL, NULL, 0, false);
}

b8 tui_pick_timed(Str title, const TuiCmd *items, size_t n,
                  TuiPickAnchor anchor, size_t start, i32 timeout_ms,
                  size_t *out, b8 *expired, b8 *amended) {
    if (expired) *expired = false;
    if (amended) *amended = false;
    b8 ok = pick_impl(title, items, NULL, n, n, anchor, start, PICK_CHOOSE, out,
                      NULL, NULL, timeout_ms, amended != NULL);
    if (ok && expired) *expired = g_pick.expired;
    if (ok && amended) *amended = g_pick.amended;
    return ok;
}

b8 tui_pick_action(Str title, size_t n, size_t search_n, TuiPickAnchor anchor,
                   size_t start, const TuiPickAction *act, size_t *out) {
    if (!act || !act->rows || !act->bindings || !act->n_bindings) return false;
    for (size_t i = 0; i < act->n_bindings; i++)
        if ((u32)act->bindings[i].key >= (u32)TUI_PICK_KEY_N) return false;
    return pick_impl(title, act->rows, NULL, n, search_n, anchor, start,
                     PICK_CHOOSE, out, NULL, act, 0, false);
}

void tui_settings(Str title, const TuiSettings *set) {
    if (!set || !set->rows || !set->build || !set->act) return;
    size_t n = set->build(set->ud);
    if (!n) return;
    size_t out = 0;
    (void)pick_impl(title, set->rows, set->marks, n, n, TUI_PICK_FIRST, 0,
                    PICK_SETTINGS, &out, set, NULL, 0, false);
}

b8 tui_settings_open(Str title, const TuiSettings *set) {
    if (!set || !set->rows || !set->build || !set->act) return false;
    size_t n = set->build(set->ud);
    if (!n) return false;
    return pick_open(title, set->rows, set->marks, n, n, TUI_PICK_FIRST, 0,
                     PICK_SETTINGS, set, NULL, false);
}

void tui_info(Str title, const TuiCmd *rows, size_t n) {
    if (!rows || !n) return;
    if (!g_tui.fullscreen) {
        tui_printf("%.*s\n", (i32)title.n, title.p);
        for (size_t i = 0; i < n; i++) {
            if (popup_separator(&rows[i]))
                tui_printf("%.*s\n", (i32)rows[i].name.n, rows[i].name.p);
            else
                tui_printf("%.*s  %.*s\n", (i32)rows[i].name.n, rows[i].name.p,
                           (i32)rows[i].desc.n, rows[i].desc.p);
        }
        return;
    }
    size_t row = 0;
    (void)pick_impl(title, rows, NULL, n, n, TUI_PICK_FIRST, 0, PICK_INFO, &row,
                    NULL, NULL, 0, false);
}

b8 tui_info_open(Str title, const TuiCmd *rows, size_t n) {
    if (!rows || !n) return false;
    return pick_open(title, rows, NULL, n, n, TUI_PICK_FIRST, 0, PICK_INFO,
                     NULL, NULL, false);
}

typedef struct {
    const YhlRun *run;
    size_t n;
    size_t k;
    size_t at;
    b8 open;
} ViewRuns;

static void view_syn_add(size_t a, size_t b, u8 kind) {
    if (a >= b || g_view.syn_n >= TUI_VIEW_RUNS) return;
    g_bulk.view_syn_a[g_view.syn_n] = (u32)a;
    g_bulk.view_syn_b[g_view.syn_n] = (u32)b;
    g_bulk.view_syn_k[g_view.syn_n++] = kind;
}


static void view_syn_step(ViewRuns *v, size_t i, size_t out, b8 last) {
    if (!v->run) return;
    if (v->open && (last || i == v->run[v->k].end)) {
        view_syn_add(v->at, out, v->run[v->k].semantic);
        v->open = false;
        v->k++;
    }
    if (last) return;
    while (!v->open && v->k < v->n && v->run[v->k].start <= i) {
        if (v->run[v->k].end <= i) {
            v->k++;
            continue;
        }
        v->at = out;
        v->open = true;
    }
}

b8 tui_view_open(Str title, const TuiViewPart *parts, size_t n, size_t start) {
    if (!g_tui.fullscreen || !parts || !n || g_pick.active || g_view.active
        || terminal_too_small())
        return false;
    size_t need = 0, nonempty = 0;
    for (size_t p = 0; p < n; p++) {
        if (!parts[p].text.n) continue;
        if (nonempty && need == TUI_VIEW_BYTES) return false;
        if (nonempty) need++;
        for (size_t i = 0; i < parts[p].text.n; i++) {
            u8 c = (u8)parts[p].text.p[i];
            size_t add = c == '\t' ? 4
                         : c == '\r' || (c < 0x20 && c != '\n') || c == 0x7f
                             ? 0
                             : 1;
            if (add > TUI_VIEW_BYTES - need) return false;
            need += add;
        }
        nonempty++;
    }
    if (!need || !nonempty) return false;


    memset(&g_view, 0, sizeof g_view);
    size_t out = 0;
    nonempty = 0;
    for (size_t p = 0; p < n; p++) {
        Str text = parts[p].text;
        if (!text.n) continue;
        if (nonempty) g_bulk.view[out++] = '\n';
        size_t part_start = out;
        ViewRuns runs = {0};
        if (parts[p].syntax) {
            runs.run = parts[p].syntax->run;
            runs.n = parts[p].syntax->n;
        }
        for (size_t i = 0; i < text.n; i++) {
            view_syn_step(&runs, i, out, false);
            u8 c = (u8)text.p[i];
            if (c == '\t') {
                memcpy(g_bulk.view + out, "    ", 4);
                out += 4;
            } else if (c == '\n' || c >= 0x20) {
                if (c != 0x7f) g_bulk.view[out++] = (char)c;
            }
        }
        view_syn_step(&runs, text.n, out, true);
        if (parts[p].diff && g_view.diff_n < 2) {
            g_view.diff_a[g_view.diff_n] = part_start;
            g_view.diff_b[g_view.diff_n] = out;
            g_view.diff_n++;
        }
        if (parts[p].muted && g_view.muted_n < 2) {
            g_view.muted_a[g_view.muted_n] = part_start;
            g_view.muted_b[g_view.muted_n] = out;
            g_view.muted_n++;
        }
        nonempty++;
    }
    while (out && g_bulk.view[out - 1] == '\n') out--;
    g_view.active = true;
    g_view.start_line = start;
    g_view.text_n = out;
    g_view.title_n =
        title.n < sizeof g_view.title ? title.n : sizeof g_view.title - 1;
    if (g_view.title_n) memcpy(g_view.title, title.p, g_view.title_n);
    sel_clear();
    repaint();
    return true;
}

static void kill_store(const char *s, size_t n) {
    if (!n || n > sizeof g_bulk.kill) return;
    memcpy(g_bulk.kill, s, n);
    g_tui.kill_n = n;
}


static void kill_range(char *buf, size_t *n, size_t *cur, size_t a, size_t b) {
    if (a >= b) return;
    kill_store(buf + a, b - a);
    memmove(buf + a, buf + b, *n - b);
    *n -= b - a;
    *cur = a;
    buf[*n] = '\0';
}

static void edit_delete(char *buf, size_t *n, size_t *cur) {
    if (*cur >= *n) return;
    size_t next = next_glyph(buf, *n, *cur);
    memmove(buf + *cur, buf + next, *n - next);
    *n -= next - *cur;
    buf[*n] = '\0';
}

static void edit_backspace(char *buf, size_t *n, size_t *cur) {
    if (*cur == 0) return;
    size_t prev = prev_glyph(buf, *cur);
    memmove(buf + prev, buf + *cur, *n - *cur);
    *n -= *cur - prev;
    *cur = prev;
    buf[*n] = '\0';
}

static void edit_insert(char c, char *buf, size_t *n, size_t *cur, size_t cap) {
    if (*n + 1 >= cap) return;
    memmove(buf + *cur + 1, buf + *cur, *n - *cur);
    buf[(*cur)++] = c;
    (*n)++;
    buf[*n] = '\0';
}


static void edit_kill_line(char *buf, size_t *n, size_t *cur) {
    size_t end = line_end(buf, *n, *cur);
    if (end == *cur && end < *n) end++;
    kill_range(buf, n, cur, *cur, end);
}


static void edit_yank(char *buf, size_t *n, size_t *cur, size_t cap) {
    size_t k = g_tui.kill_n;
    if (!k || *n + k >= cap) return;
    memmove(buf + *cur + k, buf + *cur, *n - *cur);
    memcpy(buf + *cur, g_bulk.kill, k);
    *cur += k;
    *n += k;
    buf[*n] = '\0';
}


#define EDIT_KEYS(X)                                                         \
    X(0x01, "Ctrl-A",                                                        \
      "Moves to the start of the line, then to the previous line",           \
      *cur = ctrl_a_start(buf, *cur);)                                       \
    X(0x02, "Ctrl-B", "Moves back one glyph", *cur = prev_glyph(buf, *cur);) \
    X(0x04, "Ctrl-D", "Deletes forward", edit_delete(buf, n, cur);)          \
    X(0x05, "Ctrl-E", "Moves to the end of the line",                        \
      *cur = line_end(buf, *n, *cur);)                                       \
    X(0x06, "Ctrl-F", "Moves forward one glyph",                             \
      *cur = next_glyph(buf, *n, *cur);)                                     \
    X(0x7f, "Backspace", "Deletes backward", edit_backspace(buf, n, cur);)   \
    X(0x08, "", "", edit_backspace(buf, n, cur);)                            \
    X(0x0b, "Ctrl-K", "Kills to the end of the line",                        \
      edit_kill_line(buf, n, cur);)                                          \
    X(0x15, "Ctrl-U", "Kills to the start of the line",                      \
      kill_range(buf, n, cur, line_start(buf, *cur), *cur);)                 \
    X(0x17, "Ctrl-W", "Kills the word before",                               \
      kill_range(buf, n, cur, prev_word(buf, *cur), *cur);)                  \
    X(0x19, "Ctrl-Y", "Puts back the last kill", edit_yank(buf, n, cur, cap);)

#define EDIT_ESCAPE_KEYS(X)                                               \
    X(KEY_LEFT, TUI_KEY_LEFT, "Moves back one glyph",                     \
      *cur = prev_glyph(buf, *cur);)                                      \
    X(KEY_RIGHT, TUI_KEY_RIGHT, "Moves forward one glyph",                \
      *cur = next_glyph(buf, *n, *cur);)                                  \
    X(KEY_HOME, "Home", "Moves to the start of the line",                 \
      *cur = line_start(buf, *cur);)                                      \
    X(KEY_END, "End", "Moves to the end of the line",                     \
      *cur = line_end(buf, *n, *cur);)                                    \
    X(KEY_PREV_WORD, "Ctrl-Left", "Moves back one word",                  \
      *cur = prev_word(buf, *cur);)                                       \
    X(KEY_NEXT_WORD, "Ctrl-Right", "Moves forward one word",              \
      *cur = next_word(buf, *n, *cur);)                                   \
    X(KEY_DELETE, "Delete", "Deletes forward", edit_delete(buf, n, cur);) \
    X(KEY_KILL_WORD, "Alt-D", "Kills the word after",                     \
      kill_range(buf, n, cur, *cur, next_word(buf, *n, *cur));)           \
    X(KEY_KILL_PREV_WORD, "Alt-Backspace", "Kills the word before",       \
      kill_range(buf, n, cur, prev_word(buf, *cur), *cur);)

static const KeyRow k_edit_rows[] = {EDIT_KEYS(KEY_DOC)};
static const KeyRow k_edit_escape_rows[] = {EDIT_ESCAPE_KEYS(KEY_DOC)};

static b8 edit_byte(i32 c, char *buf, size_t *n, size_t *cur, size_t cap) {
    switch (c) {
        EDIT_KEYS(KEY_CASE)
        default:
            if (key_is_text(c)) {
                edit_insert((char)c, buf, n, cur, cap);
                return true;
            }
            return false;
    }
    return true;
}

static b8 edit_escape(i32 key, char *buf, size_t *n, size_t *cur) {
    switch (key) {
        EDIT_ESCAPE_KEYS(KEY_CASE)
        default: return false;
    }
    return true;
}

typedef struct {
    b8 done;
    b8 answered;
} Asked;

static void ask_end(Asked *a, b8 answered) {
    a->answered = answered;
    a->done = true;
}

#define ASK_KEYS(X)                                                        \
    X(0x0d, TUI_KEY_ENTER, "Answers the question",                         \
      ask_end(a, allow_empty || n > 0);)                                   \
    X(0x0a, "", "", ask_end(a, allow_empty || n > 0);)                     \
    X(KEY_INTERRUPT, "Ctrl-C", "Cancels the question", ask_end(a, false);) \
    X(0x03, "", "", ask_end(a, false);)                                    \
    X(0x04, "Ctrl-D", "Deletes forward, or cancels on an empty field",     \
      if (n) edit_delete(g_bulk.input, &n, &cur);                          \
      else ask_end(a, false);)                                             \
    X(0x0c, "Ctrl-L", "Redraws the screen", g_tui.frame_valid = false;)

#define ASK_ESCAPE_KEYS(X) \
    X(KEY_NONE, TUI_KEY_ESC, "Cancels the question", ask_end(a, false);)

static const KeyRow k_ask_rows[] = {ASK_KEYS(KEY_DOC)};
static const KeyRow k_ask_escape_rows[] = {ASK_ESCAPE_KEYS(KEY_DOC)};

static b8 ask_impl(Str question, b8 secret, char *out, size_t cap, b8 edit,
                   b8 allow_empty) {
    if (!g_tui.fullscreen || !out || cap < 2) return false;
    if (g_tui.find_open) find_close();
    if (g_view.active && !g_view.modal) view_close();
    if (g_pick.active && !g_pick.modal) pick_close();
    size_t limit = cap - 1 < TUI_ASK_MAX ? cap - 1 : TUI_ASK_MAX;
    size_t initial_n = 0;
    if (edit) {
        while (initial_n < cap && out[initial_n]) initial_n++;
        if (initial_n == cap || initial_n > limit) return false;
    }

    char saved_input[AGENT_LINE_BUF];
    size_t saved_n = g_tui.input_n, saved_cur = g_tui.input_cur;
    char saved_notice[sizeof g_tui.notice];
    size_t saved_notice_n = g_tui.notice_n;
    size_t saved_comp_n = g_tui.comp_n;
    b8 saved_editing = g_tui.editing;
    char saved_status[sizeof g_tui.status];
    memcpy(saved_input, g_bulk.input, saved_n);
    memcpy(saved_notice, g_tui.notice, sizeof saved_notice);
    memcpy(saved_status, g_tui.status, sizeof saved_status);

    g_tui.ask = true;
    g_tui.ask_secret = secret;
    g_tui.editing = true;
    memcpy(g_tui.status, "ready", sizeof "ready");
    if (initial_n) memcpy(g_bulk.input, out, initial_n);
    g_tui.input_n = initial_n;
    g_tui.input_cur = initial_n;
    g_tui.comp_n = 0;
    char row[sizeof g_tui.notice];
    i32 rn = snprintf(row, sizeof row, "%.*s  (" TUI_KEY_ESC " cancels)",
                      (i32)question.n, question.p);
    tui_notice(rn > 0 ? (Str){row, (size_t)rn < sizeof row ? (size_t)rn
                                                           : sizeof row - 1}
                      : question);

    Asked asked = {0};
    Asked *a = &asked;
    for (;;) {
        paste_retire_if_drained();
        i32 c = rbyte();
        if (c == -3) {
            repaint();
            continue;
        }
        if (c < 0) break;
        size_t n = g_tui.input_n, cur = g_tui.input_cur;
        if (key_pasted(c)) {
            if (!key_is_text(c)) continue;
            edit_insert((char)c, g_bulk.input, &n, &cur, limit + 1);
        } else if (c == 0x1b) {
            i32 key = read_escape();
            switch (key) {
                ASK_ESCAPE_KEYS(KEY_CASE)
                default:
                    if (!edit_escape(key, g_bulk.input, &n, &cur))
                        scroll_key(key);
                    break;
            }
        } else {
            switch (c) {
                ASK_KEYS(KEY_CASE)
                default: edit_byte(c, g_bulk.input, &n, &cur, limit + 1); break;
            }
        }
        if (a->done) break;
        g_tui.input_n = n;
        g_tui.input_cur = cur;
        repaint();
    }

    b8 answered = asked.answered;
    size_t n = answered ? g_tui.input_n : 0;
    memcpy(out, g_bulk.input, n);
    out[n] = '\0';


    memset(g_bulk.input, 0, g_tui.input_n);
    g_tui.ask = false;
    g_tui.ask_secret = false;
    g_tui.editing = saved_editing;
    memcpy(g_tui.status, saved_status, sizeof g_tui.status);
    memcpy(g_bulk.input, saved_input, saved_n);
    g_tui.input_n = saved_n;
    g_tui.input_cur = saved_cur;
    g_tui.comp_n = saved_comp_n;
    memcpy(g_tui.notice, saved_notice, sizeof saved_notice);
    g_tui.notice_n = saved_notice_n;
    repaint();
    return answered;
}

b8 tui_ask(Str question, b8 secret, char *out, size_t cap) {
    return ask_impl(question, secret, out, cap, false, false);
}

b8 tui_ask_edit(Str question, b8 allow_empty, char *inout, size_t cap) {
    return ask_impl(question, false, inout, cap, true, allow_empty);
}

typedef enum {
    ED_EDIT = 0,
    ED_SUBMIT,
    ED_EOF,
    ED_REWIND,
    ED_EXPAND,
    ED_MODE,
    ED_ATTACH,
    ED_TASK,
    ED_EDITOR,
    ED_REASONING_NEXT,
    ED_REASONING_PREV,
    ED_MODEL_NEXT,
    ED_MODEL_PREV,
    ED_VERSION_PREV,
    ED_VERSION_NEXT
} EdAction;

static const char *step_command(EdAction action) {
    switch (action) {
        case ED_REASONING_NEXT: return "/reasoning next";
        case ED_REASONING_PREV: return "/reasoning prev";
        case ED_MODEL_NEXT: return "/model next";
        case ED_MODEL_PREV: return "/model prev";
        case ED_VERSION_PREV: return "/version prev";
        case ED_VERSION_NEXT: return "/version next";
        default: return NULL;
    }
}


static b8 composer_vertical(i32 dir, char *buf, size_t *n, size_t *cur) {
    if (!g_tui.hist_nav && composer_move_row(dir, buf, *n, cur)) return false;
    b8 recalled = history_recall(dir, buf, n, cur);

    g_tui.hist_nav = recalled && g_tui.hist && history_browsing(g_tui.hist);
    return recalled;
}

static u32 zone_at_cell(i32 mouse_row, i32 mouse_col) {
    size_t row, col;
    sel_point(mouse_row, mouse_col, &row, &col);
    return zone_at_off(row < TUI_SEL_ROWS ? g_tui.row_src[row] : SIZE_MAX);
}

#define PASTE_RUN_MAX 4

static size_t paste_run(i32 c, b8 *after_cr, char run[PASTE_RUN_MAX]) {
    b8 was_cr = *after_cr;
    *after_cr = c == '\r';
    if (c == '\n' && was_cr) return 0;

    size_t run_n = 0;
    if (c == '\r' || c == '\n')
        run[run_n++] = '\n';
    else if (c == '\t')
        while (run_n < PASTE_RUN_MAX) run[run_n++] = ' ';
    else if (key_is_text(c))
        run[run_n++] = (char)c;
    return run_n;
}

static void paste_byte(i32 c) {
    char run[PASTE_RUN_MAX];
    size_t run_n = paste_run(c, &g_tui.paste_cr, run);
    if (!run_n) return;
    if (run_n == 1 && (run[0] == '/' || run[0] == '!')
        && media_tags_end((Str){g_bulk.input, g_tui.input_cur},
                          AGENT_MAX_MEDIA_PER_TURN)
               == g_tui.input_cur) {
        run[1] = run[0];
        run[0] = '\\';
        run_n = 2;
    }

    char *buf = g_bulk.input;
    size_t n = g_tui.input_n, cur = g_tui.input_cur;
    if (n + run_n >= sizeof g_bulk.input) return;
    memmove(buf + cur + run_n, buf + cur, n - cur);
    memcpy(buf + cur, run, run_n);
    cur += run_n;
    n += run_n;
    buf[n] = '\0';
    g_tui.input_n = n;
    g_tui.input_cur = cur;
}

b8 tui_load_input(Str s) {
    if (!g_tui.fullscreen) return false;
    char run[PASTE_RUN_MAX];
    b8 after_cr = false;
    size_t need = 0;
    for (size_t i = 0; i < s.n; i++)
        need += paste_run((u8)s.p[i], &after_cr, run);
    if (need >= sizeof g_bulk.input) return false;

    size_t n = 0;
    after_cr = false;
    for (size_t i = 0; i < s.n; i++) {
        size_t run_n = paste_run((u8)s.p[i], &after_cr, run);
        memcpy(g_bulk.input + n, run, run_n);
        n += run_n;
    }
    tui_set_input((Str){g_bulk.input, n});
    return true;
}

size_t tui_input_cursor(void) {
    return g_tui.fullscreen ? g_tui.input_cur : 0;
}

/* ---- the search box ------------------------------------------------------
 * A mode of the composer rather than a screen of its own: it is driven from
 * the same byte-at-a-time editor, so it works at the prompt and while a turn
 * streams, and the draft it covers is never touched.
 */
static void find_requery(void) {
    find_seek();
}

void tui_set_find_expand(void (*fn)(void *ud), void *ud) {
    g_tui.find_expand = fn;
    g_tui.find_expand_ud = ud;
}

void tui_find_open(void) {
    if (!g_tui.fullscreen) return;
    g_tui.find_open = true;
    g_tui.find_wrapped = false;

    g_tui.comp_n = 0;
    g_tui.comp_sel = 0;
    g_tui.comp_dismissed = true;
    g_tui.esc_armed = false;
    find_requery();
    repaint();
}


static void find_close(void) {
    g_tui.find_open = false;
    g_tui.find_cur = SIZE_MAX;
    g_tui.find_wrapped = false;
    g_tui.find_follow = false;
    repaint();
}

static void find_type(i32 c) {
    if (g_tui.find_q_n + 1 > sizeof g_tui.find_q) return;
    g_tui.find_q[g_tui.find_q_n++] = (char)c;
    find_requery();
}

static void find_erase(void) {
    if (!g_tui.find_q_n) return;
    g_tui.find_q_n = prev_glyph(g_tui.find_q, g_tui.find_q_n);
    find_requery();
}

static void find_clear(void) {
    g_tui.find_q_n = 0;
    find_requery();
}

static void find_kill_word(void) {
    g_tui.find_q_n = prev_word(g_tui.find_q, g_tui.find_q_n);
    find_requery();
}

static void find_expand_now(void) {
    if (g_tui.find_expand) g_tui.find_expand(g_tui.find_expand_ud);
}

static void composer_clear(void);

static void composer_interrupt(void) {
    if (!g_tui.busy) composer_clear();
}

#define FIND_KEYS(X)                                                           \
    X(0x0d, TUI_KEY_ENTER, "Goes to the previous match", find_step(-1);)       \
    X(0x0a, "", "", find_step(-1);)                                            \
    X(0x10, "Ctrl-P", "Goes to the previous match", find_step(-1);)            \
    X(0x0e, "Ctrl-N", "Goes to the next match", find_step(1);)                 \
    X(0x07, "Ctrl-G", "Closes the search box", find_close();)                  \
    X(0x05, "Ctrl-E", "Shows a capped tool output in full",                    \
      find_expand_now();)                                                      \
    X(0x0c, "Ctrl-L", "Redraws the screen", g_tui.frame_valid = false;)        \
    X(0x7f, "Backspace", "Deletes the last glyph of the query", find_erase();) \
    X(0x08, "", "", find_erase();)                                             \
    X(0x15, "Ctrl-U", "Clears the query", find_clear();)                       \
    X(0x17, "Ctrl-W", "Deletes the last word of the query", find_kill_word();) \
    X(KEY_INTERRUPT, "Ctrl-C", "Clears the composer, or interrupts the turn",  \
      composer_interrupt();)                                                   \
    X(0x03, "", "", composer_interrupt();)

#define FIND_ESCAPE_KEYS(X)                                             \
    X(KEY_UP, TUI_KEY_UP, "Goes to the previous match", find_step(-1);) \
    X(KEY_DOWN, TUI_KEY_DOWN, "Goes to the next match", find_step(1);)  \
    X(KEY_NONE, TUI_KEY_ESC, "Closes the search box", find_close();)    \
    X(KEY_MOUSE_DOWN, "Click", "Starts a selection",                    \
      sel_begin(g_mouse.row, g_mouse.col);                              \
      keep_sel = true;)                                                 \
    X(KEY_MOUSE_DRAG, "Drag", "Extends the selection",                  \
      sel_extend(g_mouse.row, g_mouse.col);                             \
      keep_sel = true;)                                                 \
    X(KEY_MOUSE_UP, "", "", sel_finish(); keep_sel = true;)             \
    X(KEY_MOUSE_MOVE, "", "", keep_sel = true;)

static const KeyRow k_find_rows[] = {FIND_KEYS(KEY_DOC)};
static const KeyRow k_find_escape_rows[] = {FIND_ESCAPE_KEYS(KEY_DOC)};


static void find_key(i32 c) {
    if (key_pasted(c)) {
        if (key_is_text(c)) find_type(c);
        sel_clear();
        repaint();
        return;
    }
    if (c == 0x1b) {
        i32 key = read_escape();
        b8 keep_sel = false;
        switch (key) {
            FIND_ESCAPE_KEYS(KEY_CASE)

            default: scroll_key(key); break;
        }
        if (!keep_sel) sel_clear();
        repaint();
        return;
    }
    switch (c) {
        FIND_KEYS(KEY_CASE)
        default:
            if (key_is_text(c)) find_type(c);
            break;
    }
    sel_clear();
    repaint();
}

typedef struct {
    char *buf;
    size_t n, cur, cap;
    EdAction action;
    b8 done;

    b8 keep_sel;
    b8 recalled;

    b8 vertical, keep_nav;
    b8 was_armed;
} Ed;

#define ED_RETURN(e, a)    \
    do {                   \
        (e)->action = (a); \
        (e)->done = true;  \
    } while (0)

static b8 completion_take(void) {
    b8 path = g_tui.path_mode;
    if (completion_would_change()) completion_accept();
    if (path) return false;
    g_tui.comp_n = 0;
    g_tui.comp_sel = 0;
    g_tui.comp_dismissed = true;
    return true;
}


static void ed_enter(Ed *e) {
    sel_clear();
    if (!g_tui.comp_n) {
        ED_RETURN(e, ED_SUBMIT);
        return;
    }
    b8 ran = completion_take();
    if (g_tui.attach_n) {
        ED_RETURN(e, ED_ATTACH);
        return;
    }
    ED_RETURN(e, ran ? ED_SUBMIT : ED_EDIT);
}


static void ed_tab(Ed *e) {
    if (!g_tui.comp_n) return;
    sel_clear();
    (void)completion_take();
    ED_RETURN(e, g_tui.attach_n ? ED_ATTACH : ED_EDIT);
}


static void ed_vertical(Ed *e, i32 dir) {
    if (g_tui.comp_n) {
        sel_clear();
        completion_move(dir);
        ED_RETURN(e, ED_EDIT);
        return;
    }
    e->vertical = true;
    e->keep_nav = true;
    e->recalled = composer_vertical(dir, e->buf, &e->n, &e->cur);
}


static void ed_delete_or_eof(Ed *e) {
    if (e->n) {
        edit_delete(e->buf, &e->n, &e->cur);
        return;
    }
    if (!g_tui.busy) ED_RETURN(e, ED_EOF);
}

static void ed_interrupt(Ed *e) {
    composer_interrupt();
    ED_RETURN(e, ED_EDIT);
}

static void ed_mouse_up(Ed *e) {
    b8 hit = !g_tui.sel_active && g_tui.click_down
             && g_tui.click_down == zone_at_cell(g_mouse.row, g_mouse.col);
    if (hit) {
        g_tui.click_id = g_tui.click_down;
        e->action = ED_EXPAND;
    }
    g_tui.click_down = 0;
    sel_finish();
    e->keep_sel = true;
}


static void ed_escape(Ed *e) {
    if (g_tui.comp_n) {
        g_tui.comp_dismissed = true;
        return;
    }
    if (e->was_armed) {
        e->action = ED_REWIND;
        return;
    }

    if (g_tui.busy && g_tui.queued_n) {
        g_tui.queued_n = 0;
        tui_notice(STR("queued message cancelled"));
        return;
    }
    if (g_tui.notice_n) {
        g_tui.notice_n = 0;
        return;
    }

    if (g_tui.busy && g_tui.interrupt) {
        *g_tui.interrupt = 1;
        return;
    }
    g_tui.esc_armed = true;
    tui_notice(STR("Press Escape again to edit previous message"));
}

static void ed_newline(Ed *e) {
    if (e->n + 1 >= e->cap) return;
    memmove(e->buf + e->cur + 1, e->buf + e->cur, e->n - e->cur);
    e->buf[e->cur++] = '\n';
    e->n++;
    e->buf[e->n] = '\0';
}


static void ed_viewport(Ed *e) {
    e->vertical = true;
    e->keep_nav = true;
}


static void ed_version(Ed *e, i32 key, EdAction action) {
    if (!e->n && g_tui.mode == MODE_CHAT && !g_tui.busy) {
        e->action = action;
        return;
    }
    edit_escape(key, e->buf, &e->n, &e->cur);
}

static void ed_home(Ed *e) {
    if (!e->n) {
        scroll_to_top();
        ed_viewport(e);
        return;
    }
    e->cur = line_start(e->buf, e->cur);
}

static void ed_end(Ed *e) {
    if (!e->n) {
        tui_scroll_to_bottom();
        ed_viewport(e);
        return;
    }
    e->cur = line_end(e->buf, e->n, e->cur);
}


#define COMPOSER_KEYS(X)                                                       \
    X(0x0d, TUI_KEY_ENTER, "Sends the message, or takes the popup entry",      \
      ed_enter(e);)                                                            \
    X(0x0a, "", "", ed_enter(e);)                                              \
    X('\t', TUI_KEY_TAB, "Completes the popup entry", ed_tab(e);)              \
    X(0x0e, "Ctrl-N", "Moves to the next entry, or the next draft",            \
      ed_vertical(e, 1);)                                                      \
    X(0x10, "Ctrl-P", "Moves to the previous entry, or the previous draft",    \
      ed_vertical(e, -1);)                                                     \
    X(0x04, "Ctrl-D",                                                          \
      "Deletes forward, or exits on an empty composer between turns",          \
      ed_delete_or_eof(e);)                                                    \
    X(KEY_INTERRUPT, "Ctrl-C", "Clears the line, or interrupts the turn",      \
      ed_interrupt(e);)                                                        \
    X(0x03, "", "", ed_interrupt(e);)                                          \
    X(0x12, TUI_KEY_FIND, "Searches the transcript", tui_find_open();          \
      ED_RETURN(e, ED_EDIT);)                                                  \
    X(0x16, TUI_KEY_ATTACH, "Attaches the clipboard's image to the message",   \
      g_tui.attach_n = 0;                                                      \
      e->action = ED_ATTACH;)                                                  \
    X(0x0f, TUI_KEY_TASK, "Switches between this conversation and the task's", \
      e->action = ED_TASK;)                                                    \
    X(0x07, TUI_KEY_EDITOR, "Opens the message in an external editor",         \
      e->action = ED_EDITOR;)                                                  \
    X(0x0c, "Ctrl-L", "Redraws the screen", g_tui.frame_valid = false;)

#define COMPOSER_ESCAPE_KEYS(X)                                                \
    X(KEY_NONE, TUI_KEY_ESC, "Dismisses, or goes back a message",              \
      ed_escape(e);)                                                           \
    X(KEY_UP, TUI_KEY_UP,                                                      \
      "Moves to the previous entry, or the previous draft",                    \
      ed_vertical(e, -1);)                                                     \
    X(KEY_DOWN, TUI_KEY_DOWN, "Moves to the next entry, or the next draft",    \
      ed_vertical(e, 1);)                                                      \
    X(KEY_LEFT, TUI_KEY_LEFT,                                                  \
      "Moves back one glyph; in Chat mode on an empty composer, shows the "    \
      "previous version of the reply",                                         \
      ed_version(e, KEY_LEFT, ED_VERSION_PREV);)                               \
    X(KEY_RIGHT, TUI_KEY_RIGHT,                                                \
      "Moves forward one glyph; in Chat mode on an empty composer, shows the " \
      "next version of the reply, or makes one after the newest",              \
      ed_version(e, KEY_RIGHT, ED_VERSION_NEXT);)                              \
    X(KEY_HOME, "Home",                                                        \
      "Moves to the start of the line, or to the top of the transcript on "    \
      "an empty composer",                                                     \
      ed_home(e);)                                                             \
    X(KEY_END, "End",                                                          \
      "Moves to the end of the line, or to the bottom of the transcript on "   \
      "an empty composer",                                                     \
      ed_end(e);)                                                              \
    X(KEY_TOP, "Ctrl-Home", "Scrolls to the top of the transcript",            \
      scroll_to_top();                                                         \
      ed_viewport(e);)                                                         \
    X(KEY_BOTTOM, "Ctrl-End", "Scrolls to the bottom of the transcript",       \
      tui_scroll_to_bottom();                                                  \
      ed_viewport(e);)                                                         \
    X(KEY_NEWLINE, "Alt/Shift-Enter", "Inserts a line break", ed_newline(e);)  \
    X(KEY_SHIFT_TAB, "Shift-Tab",                                              \
      "Switches between Build, Plan and Chat mode", e->action = ED_MODE;)      \
    X(KEY_REASONING_NEXT, TUI_KEY_REASONING_NEXT,                              \
      "Steps to the model's next reasoning level",                             \
      e->action = ED_REASONING_NEXT;)                                          \
    X(KEY_REASONING_PREV, TUI_KEY_REASONING_PREV,                              \
      "Steps to the model's previous reasoning level",                         \
      e->action = ED_REASONING_PREV;)                                          \
    X(KEY_MODEL_NEXT, TUI_KEY_MODEL_NEXT,                                      \
      "Switches to the next favorite model", e->action = ED_MODEL_NEXT;)       \
    X(KEY_MODEL_PREV, TUI_KEY_MODEL_PREV,                                      \
      "Switches to the previous favorite model", e->action = ED_MODEL_PREV;)   \
    X(KEY_MOUSE_DOWN, "Click", "Starts a selection",                           \
      sel_begin(g_mouse.row, g_mouse.col);                                     \
      e->keep_sel = true;                                                      \
      g_tui.click_down = zone_at_cell(g_mouse.row, g_mouse.col);)              \
    X(KEY_MOUSE_DRAG, "Drag", "Extends the selection",                         \
      sel_extend(g_mouse.row, g_mouse.col);                                    \
      e->keep_sel = true;)                                                     \
    X(KEY_MOUSE_MOVE, "", "",                                                  \
      g_tui.hover_id = zone_at_cell(g_mouse.row, g_mouse.col);                 \
      e->keep_sel = true; e->vertical = true; e->keep_nav = true;)             \
    X(KEY_MOUSE_UP, "", "", ed_mouse_up(e);)

static const KeyRow k_composer_rows[] = {COMPOSER_KEYS(KEY_DOC)};
static const KeyRow k_composer_escape_rows[] = {COMPOSER_ESCAPE_KEYS(KEY_DOC)};

static void composer_escape(Ed *e) {
    i32 key = read_escape();
    switch (key) {
        COMPOSER_ESCAPE_KEYS(KEY_CASE)
        default:
            if (edit_escape(key, e->buf, &e->n, &e->cur)) break;

            if (scroll_key(key)) {
                e->vertical = true;
                e->keep_nav = true;
            }
            break;
    }
}

static EdAction editor_key(i32 c) {
    if (g_tui.find_open) {
        find_key(c);
        return ED_EDIT;
    }
    if (key_pasted(c)) {
        paste_byte(c);
        return ED_EDIT;
    }

    Ed ed = {
        .buf = g_bulk.input,
        .n = g_tui.input_n,
        .cur = g_tui.input_cur,
        .cap = sizeof g_bulk.input,
        .action = ED_EDIT,
        .was_armed = g_tui.esc_armed,
    };
    Ed *e = &ed;
    g_tui.esc_armed = false;
    if (e->was_armed) g_tui.notice_n = 0;

    size_t before_n = e->n;

    if (c == 0x1b)
        composer_escape(e);
    else
        switch (c) {
            COMPOSER_KEYS(KEY_CASE)
            default: edit_byte(c, e->buf, &e->n, &e->cur, e->cap); break;
        }
    if (e->done) return e->action;

    if (!e->keep_sel) sel_clear();

    if (!e->keep_nav) g_tui.hist_nav = false;
    if (!e->vertical) g_tui.goal_col_valid = false;
    g_tui.input_n = e->n;
    g_tui.input_cur = e->cur;
    if (e->recalled)
        g_tui.comp_dismissed = true;
    else if (e->n != before_n)
        g_tui.comp_dismissed = false;
    completion_refresh();
    return e->action;
}


#define KEY_CONTEXTS(X)                          \
    X("[composer]", k_composer_rows)             \
    X("[composer]", k_composer_escape_rows)      \
    X("[question]", k_ask_rows)                  \
    X("[question]", k_ask_escape_rows)           \
    X("[line editing]", k_edit_rows)             \
    X("[line editing]", k_edit_escape_rows)      \
    X("[transcript search]", k_find_rows)        \
    X("[transcript search]", k_find_escape_rows) \
    X("[lists and screens]", k_pick_rows)        \
    X("[lists and screens]", k_pick_escape_rows) \
    X("[text view]", k_view_rows)                \
    X("[text view]", k_view_escape_rows)         \
    X("[transcript scrolling]", k_scroll_rows)

static const KeyContext k_key_contexts[] = {
#define X(name, rows) {name, rows, sizeof rows / sizeof rows[0]},
    KEY_CONTEXTS(X)
#undef X
};
#define KEY_CONTEXT_N (sizeof k_key_contexts / sizeof k_key_contexts[0])

#define X(name, rows) +(sizeof rows / sizeof rows[0]) + 1
enum { KEY_ROW_MAX = 0 KEY_CONTEXTS(X) };
#undef X
_Static_assert(KEY_ROW_MAX <= AGENT_MAX_KEY_ROWS,
               "the keys page outgrew AGENT_MAX_KEY_ROWS");

#ifdef AGENT_TESTING
static b8 key_label_matches_code(const KeyRow *row) {
    const char *label = row->key;
    if (strncmp(label, "Ctrl-", 5) != 0 || !label[5] || label[6]) return true;
    char letter = label[5];
    if (letter < 'A' || letter > 'Z') return true;
    if (letter == 'C' && row->code == KEY_INTERRUPT) return true;
    return row->code == (letter & 0x1f);
}

static void keys_selfcheck(void) {
    b8 failed = false;
    for (size_t a = 0; a < KEY_CONTEXT_N; a++) {
        const KeyContext *ka = &k_key_contexts[a];
        for (size_t i = 0; i < ka->n; i++) {
            const char *key = ka->rows[i].key;
            if (!key || !key[0]) continue;
            if (!key_label_matches_code(&ka->rows[i])) {
                fprintf(stderr, "keys: %s labels code 0x%x as %s\n", ka->name,
                        (unsigned)ka->rows[i].code, key);
                failed = true;
            }
            for (size_t b = 0; b <= a; b++) {
                const KeyContext *kb = &k_key_contexts[b];
                if (strcmp(kb->name, ka->name) != 0) continue;
                size_t upto = b == a ? i : kb->n;
                for (size_t j = 0; j < upto; j++)
                    if (kb->rows[j].key && !strcmp(kb->rows[j].key, key)) {
                        fprintf(stderr, "keys: %s lists %s twice\n", ka->name,
                                key);
                        failed = true;
                    }
            }
        }
    }
    if (failed) exit(2);
}
#endif

size_t tui_key_rows(TuiCmd *rows, size_t max) {
    if (!rows) return 0;
    size_t n = 0;
    const char *heading = NULL;
    for (size_t ctx = 0; ctx < KEY_CONTEXT_N; ctx++) {
        const KeyContext *k = &k_key_contexts[ctx];

        if (!heading || strcmp(heading, k->name) != 0) {
            if (n == max) return n;
            heading = k->name;
            rows[n++] = tui_separator(str_c(heading));
        }
        for (size_t i = 0; i < k->n; i++) {
            if (!k->rows[i].key || !k->rows[i].key[0]) continue;
            if (n == max) return n;
            rows[n++] = (TuiCmd){str_c(k->rows[i].key), str_c(k->rows[i].help)};
        }
    }
    return n;
}


static void composer_clear(void) {
    g_tui.notice_n = 0;
    g_tui.esc_armed = false;
    g_bulk.input[0] = '\0';
    g_tui.input_n = 0;
    g_tui.input_cur = 0;
    g_tui.comp_n = 0;
    g_tui.comp_sel = 0;
    g_tui.comp_dismissed = false;
    g_tui.draft_n = 0;
    g_tui.hist_nav = false;
    g_tui.input_top = 0;
    g_tui.goal_col_valid = false;
    if (g_tui.hist) history_reset_cursor(g_tui.hist);
}

static struct {
    b8 (*fn)(Str line, void *ud);
    void *ud;
} g_busy;

void tui_set_busy_command(b8 (*fn)(Str line, void *ud), void *ud) {
    g_busy.fn = fn;
    g_busy.ud = ud;
}

static struct {
    b8 (*fn)(void *ud);
    void *ud;
} g_tick;

void tui_set_tick(b8 (*fn)(void *ud), void *ud) {
    g_tick.fn = fn;
    g_tick.ud = ud;
}

#define TUI_TICK_MS 100

static void tick_until_input(void) {
    for (;;) {
        if (g_input.pushed || input_buffered()) return;
        b8 tasks = g_tick.fn && g_tick.fn(g_tick.ud);
        i32 wait_ms = cache_window_tick_ms();
        if (tasks && (wait_ms < 0 || wait_ms > TUI_TICK_MS))
            wait_ms = TUI_TICK_MS;
        if (wait_ms < 0) return;
        if (!tasks) idle_beacon();
        struct pollfd pfd = {STDIN_FILENO, POLLIN, 0};
        i32 rc = poll(&pfd, 1, wait_ms);
        if (rc > 0) return;
        if (rc < 0 && !g_winch) {
            if (errno == EINTR) {
                g_input.pushback = KEY_INTERRUPT;
                g_input.pushed = true;
            }
            return;
        }
        if (g_winch || cache_window_shown_s() != g_tui.cache_painted_s)
            repaint();
    }
}

static void busy_submit(void) {
    if (!g_tui.input_n) return;
    if (g_bulk.input[0] != '/') {
        if (g_tui.queued_n) {
            tui_notice(
                STR("a message is already queued; " TUI_KEY_ESC " cancels it"));
            return;
        }
        size_t lead = media_tags_end((Str){g_bulk.input, g_tui.input_n},
                                     AGENT_MAX_MEDIA_PER_TURN);
        b8 escaped =
            lead + 2 <= g_tui.input_n && g_bulk.input[lead] == '\\'
            && (g_bulk.input[lead + 1] == '/' || g_bulk.input[lead + 1] == '!');
        size_t skip = escaped ? 1 : 0;
        memcpy(g_bulk.queued, g_bulk.input, lead);
        memcpy(g_bulk.queued + lead, g_bulk.input + lead + skip,
               g_tui.input_n - lead - skip);
        g_tui.queued_n = g_tui.input_n - skip;
        if (g_tui.hist)
            history_add(g_tui.hist, (Str){g_bulk.input, g_tui.input_n});
        composer_clear();
        tui_notice(STR(TUI_QUEUED_NOTICE));
        return;
    }
    if (!g_busy.fn) return;
    char cmd[256];
    size_t n = g_tui.input_n;
    if (n >= sizeof cmd) return;
    memcpy(cmd, g_bulk.input, n);
    cmd[n] = '\0';
    composer_clear();
    if (g_busy.fn((Str){cmd, n}, g_busy.ud)) {
        if (g_tui.hist) history_add(g_tui.hist, (Str){cmd, n});
        return;
    }
    tui_set_input((Str){cmd, n});
}

static void busy_expand(void) {
    if (!g_busy.fn) return;
    char cmd[32];
    i32 len = snprintf(cmd, sizeof cmd, "/expand %u", g_tui.click_id);
    if (len > 0) g_busy.fn((Str){cmd, (size_t)len}, g_busy.ud);
}


static size_t attach_command(char *out, size_t cap) {
    i32 len = g_tui.attach_n ? snprintf(out, cap, "/attach %.*s",
                                        (i32)g_tui.attach_n, g_bulk.attach)
                             : snprintf(out, cap, "/attach");
    g_tui.attach_n = 0;
    if (len <= 0) return 0;
    return (size_t)len < cap ? (size_t)len : cap - 1;
}

static void busy_attach(void) {
    char cmd[AGENT_MAX_PATH + 16];
    size_t n = attach_command(cmd, sizeof cmd);
    if (g_busy.fn && n) g_busy.fn((Str){cmd, n}, g_busy.ud);
}

static void busy_task(void) {
    if (g_busy.fn) g_busy.fn(STR("/task"), g_busy.ud);
}


static void poll_input(void);

void tui_poll_input(void) {
    poll_input();
    input_notice();
}

static void poll_input(void) {
    if (!g_tui.fullscreen) return;
    if (g_view.active && !g_view.modal) {
        while (g_view.active && !g_tui.input_eof && input_ready(0)) {
            i32 c = rbyte();
            if (c < 0 && c != -3) {
                g_tui.input_eof = true;
                view_close();
                return;
            }
            if (!view_feed(c)) view_close();
        }
        if (g_view.active || !(g_input.pushed || input_buffered())) {
            if (g_winch != 0) repaint();
            return;
        }
    }
    if (g_pick.active && !g_pick.modal) {
        while (g_pick.active && !g_tui.input_eof && input_ready(0)) {
            i32 c = rbyte();
            if (c < 0 && c != -3) {
                g_tui.input_eof = true;
                pick_close();
                return;
            }
            if (!pick_feed(c)) pick_close();
        }

        if (g_pick.active || !input_buffered()) {
            if (g_winch != 0) repaint();
            return;
        }
    }
    b8 dirty = g_winch != 0;

    if (g_tui.activity_n
        && agent_now_seconds() - g_tui.last_paint >= 1.0 / 10.0)
        dirty = true;
    while (!g_tui.input_eof && input_ready(0)) {
        i32 c = rbyte();
        if (c == -3) {
            dirty = true;
            continue;
        }
        if (c < 0) {
            g_tui.input_eof = true;
            break;
        }
        EdAction action = editor_key(c);
        if (action == ED_SUBMIT) {
            busy_submit();
            if (g_pick.active && !g_pick.modal) {
                repaint();
                return;
            }
        } else if (action == ED_EXPAND)
            busy_expand();
        else if (action == ED_ATTACH)
            busy_attach();
        else if (action == ED_TASK)
            busy_task();
        else if (action == ED_EDITOR)
            tui_notice(STR("the editor opens between turns; " TUI_KEY_ESC
                           " interrupts this one"));
        else if (action == ED_REASONING_NEXT || action == ED_REASONING_PREV)
            tui_notice(STR("reasoning changes between turns; " TUI_KEY_ESC
                           " interrupts this one"));
        else if (action == ED_MODEL_NEXT || action == ED_MODEL_PREV)
            tui_notice(STR("the model changes between turns; " TUI_KEY_ESC
                           " interrupts this one"));
        dirty = true;
    }
    if (dirty) repaint();
}

b8 tui_readline(const char *prompt, char *buf, size_t cap, size_t *out_n) {
    if (!buf || cap == 0) {
        if (out_n) *out_n = 0;
        return false;
    }
    if (!g_tui.tty) {
        if (prompt) {
            put_str(prompt);
            flush_out();
        }
        if (!fgets(buf, (i32)cap, stdin)) {
            *out_n = 0;
            return false;
        }
        size_t n = strlen(buf);
        while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) n--;
        buf[n] = '\0';
        *out_n = n;
        return true;
    }

    if (g_view.active && !g_view.modal) view_run();
    if (g_pick.active && !g_pick.modal) pick_run();

    g_tui.editing = true;
    tui_set_status(g_tui.setup_hint.n ? "setup" : "ready");

    for (;;) {
        paste_retire_if_drained();
        tick_until_input();
        i32 c = rbyte();
        if (c == -3) {
            repaint();
            continue;
        }
        if (c < 0) {
            *out_n = 0;
            return false;
        }

        EdAction action = editor_key(c);
        if (action == ED_EOF) {
            *out_n = 0;
            return false;
        }
        if (action == ED_REWIND || action == ED_EXPAND || action == ED_MODE
            || action == ED_ATTACH || action == ED_TASK || action == ED_EDITOR
            || step_command(action)) {
            char cmd[AGENT_MAX_PATH + 16];
            size_t n;
            if (action == ED_ATTACH)
                n = attach_command(cmd, sizeof cmd);
            else {
                i32 len;
                if (action == ED_REWIND)
                    len = snprintf(cmd, sizeof cmd, "/rewind");
                else if (action == ED_MODE)
                    len = snprintf(cmd, sizeof cmd, "/mode");
                else if (action == ED_TASK)
                    len = snprintf(cmd, sizeof cmd, "/task");
                else if (action == ED_EDITOR)
                    len = snprintf(cmd, sizeof cmd, "/editor");
                else if (step_command(action))
                    len = snprintf(cmd, sizeof cmd, "%s", step_command(action));
                else
                    len =
                        snprintf(cmd, sizeof cmd, "/expand %u", g_tui.click_id);
                n = len > 0 ? (size_t)len : 0;
            }
            if (n >= cap) n = cap - 1;
            memcpy(buf, cmd, n);
            buf[n] = '\0';
            *out_n = n;
            repaint();
            return true;
        }
        if (action == ED_SUBMIT) {
            size_t n = g_tui.input_n < cap ? g_tui.input_n : cap - 1;
            memcpy(buf, g_bulk.input, n);
            buf[n] = '\0';
            if (g_tui.hist) history_add(g_tui.hist, (Str){buf, n});
            composer_clear();
            *out_n = n;
            if (n && buf[0] != '/')
                tui_set_status("working");
            else
                repaint();
            return true;
        }

        if (!input_ready(0)) repaint();
    }
}
