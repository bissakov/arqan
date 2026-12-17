"""Drive `arqan` inside a pseudo-terminal and observe the rendered screen.

The pty gives the binary a real tty (so it takes the fullscreen path and
enables raw mode), and every byte it writes is replayed into the emulator in
`vt.py`. Tests therefore assert against what a user would see rather than
against escape sequences.

Reproducibility comes from waiting on states, never on wall-clock sleeps:
`wait_for` polls the emulated screen until a predicate holds, and `wait_idle`
returns once the process has stopped emitting for a quiet period.
"""

from __future__ import annotations

import errno
import fcntl
import os
import re
import pty
import select
import shutil
import signal
import struct
import subprocess
import termios
import time

from . import keys as K
from .vt import CONT, Terminal

# A quiet window has to outlast the largest gap the frames it waits on can
# have; below that floor we are only bridging one repaint, which `arqan` emits as
# a single write. Scenarios that pace their deltas widen it (see `Ctx.quiet`),
# and ARQAN_TEST_QUIET raises the floor for machines too slow for the default.
QUIET = max(0.06, float(os.environ.get("ARQAN_TEST_QUIET") or 0))

# INTR, QUIT and SUSP under the ISIG the child leaves on: the line discipline
# raises a signal and drops the byte, so no read can ever report it.
SIGNAL_BYTES = frozenset(b"\x03\x1c\x1a")

# `arqan` keeps ISIG on, so Ctrl-C is a signal from the line discipline, not a
# byte, which only happens if the child owns the pty as its controlling
# terminal. setsid(1) does the setsid + TIOCSCTTY dance before exec with no
# Python in between, which matters because cases run in parallel threads and
# a preexec_fn runs the interpreter in a forked, threaded child.
SETSID = shutil.which("setsid")

# Synchronized output, which `arqan` wraps every frame in. A pty read lands
# wherever the child happened to be writing, so the bytes of an unfinished
# frame are held back and the emulator only ever holds a painted screen: an
# assertion taken straight after a wait sees the frame before or the frame
# after, never a row half repainted.
BSU = b"\033[?2026h"
ESU = b"\033[?2026l"


def _split_marker(buf: bytes) -> int:
    """Length of the trailing marker prefix a read stopped in the middle of."""
    for k in range(min(len(buf), len(BSU) - 1), 0, -1):
        if bytes(buf[-k:]) == BSU[:k]:
            return k
    return 0


class TimeoutError_(AssertionError):
    """Raised as an assertion so the runner reports it as a test failure."""


class Session:
    def __init__(
        self,
        argv,
        env=None,
        cwd=None,
        cols=80,
        rows=24,
        name="arqan",
        quiet=QUIET,
        cell_px=None,
    ):
        self.argv = list(argv)
        self.env = dict(env or {})
        self.cwd = cwd
        self.cols = cols
        self.rows = rows
        self.cell_px = cell_px
        self.name = name
        self.quiet = max(quiet, QUIET)
        self.term = Terminal(cols, rows)
        self.raw = bytearray()
        self._held = bytearray()
        self.proc: subprocess.Popen | None = None
        self.master = -1
        self._eof = False
        self._exit_status: int | None = None
        # Bytes written to the child. A wait is over once it parks having
        # consumed all of them; see `wait_idle`.
        self._sent = 0
        # Restarts observed in the child's own count of them.
        self._restarts = 0

    # ---- lifecycle --------------------------------------------------------
    def start(self) -> "Session":
        master, slave = pty.openpty()
        _set_winsize(master, self.cols, self.rows, self.cell_px)
        _set_winsize(slave, self.cols, self.rows, self.cell_px)

        argv = [SETSID, "--ctty", *self.argv] if SETSID else list(self.argv)
        self.proc = subprocess.Popen(
            argv,
            stdin=slave,
            stdout=slave,
            stderr=slave,
            cwd=self.cwd,
            env=self.env,
            preexec_fn=None if SETSID else _child_setup,
            close_fds=True,
        )
        os.close(slave)
        self.master = master
        flags = fcntl.fcntl(master, fcntl.F_GETFL)
        fcntl.fcntl(master, fcntl.F_SETFL, flags | os.O_NONBLOCK)
        return self

    def __enter__(self):
        return self.start()

    def __exit__(self, *exc):
        self.close()

    # ---- output -----------------------------------------------------------
    def feed(self, data: bytes, flush: bool = False):
        """Give the emulator whole frames, keeping an unfinished tail back.

        With `flush` the held bytes go through as they are, which is what the
        end of the process and a failure dump need: nothing more is coming to
        close the frame.
        """
        self._held += data
        cut = len(self._held)
        if not flush:
            opened = self._held.rfind(BSU)
            if opened > self._held.rfind(ESU):
                cut = opened
            else:
                cut -= _split_marker(self._held)
        if cut <= 0:
            return
        chunk = bytes(self._held[:cut])
        del self._held[:cut]
        self.term.feed(chunk)
        # `/restart` execs a new image, which counts its input from zero. The
        # debt is the new process's to answer, so it is rebased onto what that
        # process says it has read: bytes written to the one it replaced can
        # never be reported again, and a wait for them would never end.
        if self.term.restarts != self._restarts:
            self._restarts = self.term.restarts
            self._sent = self.term.idle_consumed

    def _read_once(self, timeout: float) -> bytes:
        if self.master < 0 or self._eof:
            return b""
        try:
            r, _, _ = select.select([self.master], [], [], timeout)
        except (OSError, ValueError):
            self._eof = True
            self.feed(b"", flush=True)
            return b""
        if not r:
            return b""
        try:
            data = os.read(self.master, 65536)
        except OSError as e:
            # Linux reports the child's exit on a pty master as EIO.
            if e.errno in (errno.EIO, errno.EBADF):
                self._eof = True
                self.feed(b"", flush=True)
                return b""
            raise
        if not data:
            self._eof = True
            self.feed(b"", flush=True)
            return b""
        self.raw += data
        self.feed(data)
        return data

    def pump(self, timeout: float = 0.02) -> bytes:
        return self._read_once(timeout)

    def _accounts(self) -> bool:
        """Whether the child reports what it has read.

        Only a build with the test hooks does. A release build, which the
        benchmarks measure, offers nothing but its screens.
        """
        return bool(self.term.idle_seq or self.term.input_consumed)

    def wait_idle(
        self,
        quiet: float | None = None,
        timeout: float = 10.0,
        require_output: bool = False,
    ) -> "Session":
        """Read until the child has settled.

        The test build says so itself: it writes an idle beacon every time it
        blocks for input with a painted frame behind it, so a beacon newer
        than the last thing sent is a finished repaint, observed rather than
        guessed. Anything with no beacon to offer - a build without the
        hooks, or a turn that is streaming and so never parks - falls back to
        waiting out a `quiet` second silence.

        With `require_output`, at least one byte must arrive first, which is
        what makes "send a key, then assert" safe: the screen we inspect is
        never the one from before the key. Output already in flight when the
        key went out is such a screen, so that wait also holds until the
        child accounts for the bytes themselves.

        A resize sends the child a signal rather than bytes, so no count
        moves and the park it was already sitting in would pass for the
        answer to it. The beacon names the size its frame was painted for,
        so a wait after a resize is only over once that size is the one
        asked for.
        """
        quiet = self.quiet if quiet is None else quiet
        deadline = time.monotonic() + timeout
        last = time.monotonic()
        seen = not require_output
        painted = self.term.screen_seq
        visible = self.term.visible_seq
        beacon = self.term.idle_seq
        # A child that has not accounted for the bytes just sent owes a
        # repaint. Only a wait for one starts in that debt: the frames a
        # busy child was already writing satisfy `seen` on their own, and a
        # starved child then has a whole quiet window in which to hand back
        # the screen from before the key. A build with no counts to give is
        # never in debt, since a key whose frame moves no cell would leave it
        # owing an account that is never coming.
        owed = (require_output and self._accounts()
                and self.term.input_consumed < self._sent)
        while time.monotonic() < deadline:
            got = self._read_once(min(0.02, quiet / 3))
            now = time.monotonic()
            # Parked, having read everything sent: the frame on screen is the
            # one those bytes asked for, and nothing more is coming.
            if (self.term.idle_seq
                    and self.term.idle_consumed >= self._sent
                    and self.term.idle_size in (None, (self.cols, self.rows))
                    and not self._held):
                return self
            # The child writes a beacon on its way into the read that takes
            # what was just sent, so a beacon behind that count is the gap
            # before the repaint, not the repaint. It moves no cell, so the
            # silence after it would otherwise pass for a settled screen and
            # hand back the frame that answers the previous keystroke.
            if self.term.idle_seq != beacon:
                beacon = self.term.idle_seq
                owed = self.term.idle_consumed < self._sent
            # Painting clears the debt only for a child with nothing better
            # to offer: a build without the hooks reports no count at all, so
            # silence after a frame is all it has. One that beacons is taken
            # at its word instead, since the frame it is painting now may
            # still be the answer to the key before this one.
            if self.term.screen_seq != painted:
                painted = self.term.screen_seq
                if not self._accounts():
                    owed = False
            # So does word that the bytes have been taken: a turn holding the
            # loop reads through the poll path, which parks in no read and so
            # never beacons a frame at all.
            if self.term.input_consumed >= self._sent:
                owed = False
            if got:
                seen = True
            if self.term.visible_seq != visible:
                visible = self.term.visible_seq
                last = now
                continue
            # A frame still being written is not a quiet screen, however long
            # the child pauses in the middle of it.
            if seen and not self._held and not owed and now - last >= quiet:
                return self
            if self._eof:
                return self
        raise TimeoutError_(
            f"{self.name}: no quiet {quiet}s window within {timeout}s\n"
            f"sent {self._sent}, taken {self.term.input_consumed}, "
            f"park {self.term.idle_seq} at {self.term.idle_consumed} "
            f"for {self.term.idle_size}, held {len(self._held)}B, "
            f"owed {owed}, seen {seen}\n"
            + self.debug_dump()
        )

    def wait_for(self, pred, what: str = "condition", timeout: float = 10.0):
        """Poll the emulated screen until `pred(term)` is true."""
        deadline = time.monotonic() + timeout
        while True:
            if pred(self.term):
                return self
            if time.monotonic() >= deadline:
                raise TimeoutError_(
                    f"{self.name}: timed out waiting for {what}\n"
                    + self.debug_dump()
                )
            if self._eof and not self._read_once(0.01):
                # process is gone; give the predicate one last look
                if pred(self.term):
                    return self
                raise TimeoutError_(
                    f"{self.name}: process exited while waiting for {what}\n"
                    + self.debug_dump()
                )
            self._read_once(0.02)

    def wait_text(self, needle: str, timeout: float = 10.0):
        return self.wait_for(
            lambda t: t.contains(needle), f"text {needle!r}", timeout
        )

    def wait_gone(self, needle: str, timeout: float = 10.0):
        return self.wait_for(
            lambda t: not t.contains(needle), f"{needle!r} to disappear", timeout
        )

    # The spinner row under the transcript: "<frame> <label> · <elapsed>".
    ACTIVITY_ROW = re.compile(
        "[\u280b\u2819\u2839\u2838\u283c\u2834\u2826\u2827\u2807\u280f]"
        " (.+?) \u00b7 "
        "(?:\\d+(?:\\.\\d+)? (?:B|KiB|MiB|GiB) received \u00b7 )?"
        "(\\d+m\\d\\ds|\\d+s)"
    )

    def activity(self) -> tuple[str, str] | None:
        """The spinner row's label and elapsed time, None when nothing runs."""
        for i in range(self.term.rows):
            m = self.ACTIVITY_ROW.search(self.row(i))
            if m:
                return m.group(1), m.group(2)
        return None

    def activity_label(self) -> str:
        found = self.activity()
        return found[0] if found else ""

    def wait_activity(self, label: str, timeout: float = 10.0):
        return self.wait_for(
            lambda t: self.activity_label() == label,
            f"spinner {label!r} (now {self.activity_label()!r})",
            timeout,
        )

    def wait_turn_underway(self, timeout: float = 10.0):
        """Wait for a turn to be running, in whichever phase it has reached.

        'thinking' is only the phase before the first delta, so a provider
        that answers at once is through it before anyone looks; waiting for
        it by name is a race that a loaded machine loses. A caller that wants
        a turn in flight wants either phase.
        """
        return self.wait_for(
            lambda t: self.activity_label() in ("thinking", "responding"),
            f"a running turn (now {self.activity_label()!r})",
            timeout,
        )

    def wait_status(self, status: str, timeout: float = 10.0):
        return self.wait_for(
            lambda t: self.status_kind() == status,
            f"status {status!r} (now {self.status_kind()!r})",
            timeout,
        )

    def settle(self, quiet: float | None = None, timeout: float = 10.0):
        """Idle wait used right before taking a golden snapshot."""
        return self.wait_idle(quiet, timeout)

    def sync(self, quiet: float | None = None, timeout: float = 10.0):
        """Wait for the repaint caused by the input just sent, then settle."""
        return self.wait_idle(quiet, timeout, require_output=True)

    # ---- input ------------------------------------------------------------
    def send(self, data) -> "Session":
        if isinstance(data, str):
            data = data.encode("utf-8")
        if self.master < 0:
            raise AssertionError("session not started")
        # The wait after this write is for the frame these bytes cause, and
        # the beacon that answers it is the one reporting them consumed.
        # ISIG is left on, so the line discipline turns these into a signal
        # and discards them: no read ever reports them, and counting them
        # would owe a repaint that can never be answered.
        self._sent += sum(1 for b in data if b not in SIGNAL_BYTES)
        off = 0
        while off < len(data):
            try:
                off += os.write(self.master, data[off:])
            except BlockingIOError:
                select.select([], [self.master], [], 0.1)
            except OSError as e:
                if e.errno == errno.EIO:
                    break
                raise
        return self

    def key(self, *names: str) -> "Session":
        return self.send(K.encode_all(*names))

    def type(self, text: str, per_key_settle: bool = False) -> "Session":
        """Type literal text. Bytes go out one at a time, like a real user."""
        for ch in text:
            self.send(ch)
            if per_key_settle:
                self.pump(0.01)
        return self

    def paste(self, text: str) -> "Session":
        """Bracketed paste, delivered in one write the way a terminal sends it."""
        return self.send(K.encode("paste-start") + text + K.encode("paste-end"))

    def mouse(self, event: str, row: int, col: int, button: int = 0):
        return self.send(K.mouse(event, row, col, button))

    def submit(self, text: str | None = None, timeout: float = 10.0) -> "Session":
        """Type a message and press Enter, returning once it was accepted.

        Submitting is what empties the composer, so that is the signal a turn
        actually started; waiting on the status would race the repaint that
        follows it.
        """
        if text is not None:
            self.type(text).sync()
        self.key("enter")
        return self.wait_for(
            lambda t: self.composer_text() == "", "the composer to clear", timeout
        )

    # ---- the settings screen ---------------------------------------------
    def popup_selected(self) -> str:
        """The highlighted row of an open popup, picker or settings screen.

        In Build mode the composer carries the same marker, so this is the
        first such row: every overlay is painted above it.
        """
        marker = "\u203a "
        rows = [l.strip() for l in self.term.lines() if l.lstrip().startswith(marker)]
        return rows[0] if rows else ""

    def open_settings(self, timeout: float = 10.0) -> "Session":
        self.submit("/settings")
        return self.wait_text("Verbose tool output", timeout)

    def settings_select(self, label: str) -> "Session":
        """Move the selection onto the row holding `label`."""
        for _ in range(96):
            if label in self.popup_selected():
                return self
            self.key("down").sync()
        raise AssertionError(f"no settings row for {label!r}\n{self.text()}")

    # The colour a settings row paints its chosen option in; the options
    # beside it stay muted, so this is what says which one is live.
    OPTION_FG = 114

    def settings_option(self, label: str) -> str:
        """The chosen option of the settings row holding `label`.

        Empty while no such row is on screen, so it is safe to poll through a
        repaint that has not painted the row yet.
        """
        row = self.term.find_row(label)
        if row < 0:
            return ""
        picked = [
            self.term.buf.chars[row][c]
            for c in range(self.term.cols)
            if self.term.attr_at(row, c).fg == self.OPTION_FG
        ]
        return "".join(c for c in picked if c != CONT).strip()

    def settings_act(self, label: str) -> "Session":
        """Open the settings, act on `label` with Space, and leave it open."""
        return self.open_settings().settings_select(label).key("space").sync()

    def settings_toggle(self, label: str) -> "Session":
        """Open, flip the checkbox on `label`, wait for it, close with Escape.

        The box is the screen's own answer, so it is also what says the toggle
        landed; nothing here waits on a message.
        """
        self.open_settings().settings_select(label)
        want = "[ ] " if "[x] " in self.popup_selected() else "[x] "
        self.key("space").sync()
        self.wait_for(
            lambda t: t.contains(want + label), f"{label} to read {want!r}"
        )
        self.key("esc")
        return self.wait_for(
            lambda t: self.status_kind() != "settings", "the settings to close"
        )

    def wait_turn_done(self, timeout: float = 30.0) -> "Session":
        """Wait for the agent loop to go back to idle.

        The leading settle lets the busy/thinking repaints that immediately
        follow a submit land, so 'ready' cannot be observed from before the
        turn began. A running turn animates the spinner, so there is no quiet
        screen until it ends: that settle is the wait for the turn itself and
        takes the caller's budget rather than a shorter one of its own.
        """
        self.settle(timeout=timeout)
        self.wait_for(lambda t: self.status_kind() == "ready", "turn to finish", timeout)
        return self.settle()

    def resize(self, cols: int, rows: int) -> "Session":
        self.cols, self.rows = cols, rows
        _set_winsize(self.master, cols, rows, self.cell_px)
        self.term.resize(cols, rows)
        if self.proc and self.proc.poll() is None:
            os.killpg(os.getpgid(self.proc.pid), signal.SIGWINCH)
        return self

    def signal(self, sig: int) -> "Session":
        if self.proc and self.proc.poll() is None:
            os.killpg(os.getpgid(self.proc.pid), sig)
        return self

    # ---- inspection -------------------------------------------------------
    @property
    def screen(self) -> Terminal:
        return self.term

    def text(self) -> str:
        return self.term.text()

    def row(self, i: int) -> str:
        return self.term.row_text(i if i >= 0 else self.term.rows + i)

    def status_line(self) -> str:
        return self.row(-1).strip()

    # The status line reads "●  <state>  ·  <model>  ·  <provider>  · ...".
    def status_field(self, index: int = 0) -> str:
        parts = [p.strip() for p in self.status_line().split("\u00b7")]
        if not parts:
            return ""
        parts[0] = parts[0].lstrip("\u25cf ").strip()
        return parts[index] if index < len(parts) else ""

    def status_kind(self) -> str:
        return self.status_field(0)

    # The bullet repeats the state as a colour, which is what a glance at the
    # screen actually picks up.
    STATUS_COLOURS = {
        114: "ready",      # S_GREEN
        177: "thinking",   # S_PURPLE
        203: "error",      # S_RED
        75: "working",     # S_BLUE, any other status string
    }

    def status_colour(self) -> str | None:
        fg = self.term.attr_at(self.term.rows - 1, self.gutter()).fg
        return self.STATUS_COLOURS.get(fg)

    # The frame's geometry is fixed relative to the bottom: status line, a
    # blank separator, the composer's lower padding row, then the composer
    # itself. That makes the composer addressable without guessing at colours,
    # which NO_COLOR strips from golden runs anyway.
    def gutter(self) -> int:
        return 2 if self.term.cols >= 24 else 1

    def composer_lines(self, count: int = 1) -> list[str]:
        last = self.term.rows - 4
        return [
            self.term.row_text(last - count + 1 + i).rstrip() for i in range(count)
        ]

    PLACEHOLDER = "Message arqan..."

    def transcript_height(self, composer_rows: int = 1, popup_rows: int = 0) -> int:
        """Rows the transcript occupies, from the fixed bottom chrome.

        Chrome is the status line, the blank row above it, the composer's two
        padding rows and the blank row that keeps the transcript off them, all
        of which collapse on a very short screen.
        """
        padding = 1 if self.term.rows >= 6 else 0
        chrome = 1 + padding * 4
        return max(1, self.term.rows - composer_rows - chrome - popup_rows)

    def scrollbar(self, composer_rows: int = 1, popup_rows: int = 0) -> list[str]:
        """The scrollbar column drawn beside the transcript."""
        col = self.term.cols - 1
        rows = self.transcript_height(composer_rows, popup_rows)
        return [self.term.buf.chars[r][col] for r in range(rows)]

    def composer_body(self, count: int = 1) -> list[str]:
        """Composer rows with the gutter and the prompt column removed.

        The composer panel pads every row to the full width, so trailing
        spaces in the typed text are not recoverable from the screen; rows
        come back right-stripped. The empty-composer placeholder is chrome and
        reads back as an empty row. The prompt is a hanging indent: the marker
        holds those cells on the first row and blanks hold them below it, so
        every row gives up the same two columns.
        """
        g = self.gutter()
        out = []
        for i, line in enumerate(self.composer_lines(count)):
            skip = g + 2
            body = line[skip:] if len(line) > skip else ""
            if i == 0 and body == self.PLACEHOLDER:
                body = ""
            out.append(body)
        return out

    def composer_text(self, count: int = 1) -> str:
        """Composer content, wrapped rows joined back into one string."""
        return "".join(self.composer_body(count))

    @property
    def cursor(self) -> tuple[int, int]:
        """Cursor as 1-based (row, col), matching the CUP the UI emits."""
        return (self.term.row + 1, self.term.col + 1)

    def composer_rows(self) -> list[str]:
        return [line for line in self.term.lines() if line.lstrip().startswith("\u203a ")]

    MODE_MARKERS = {"\u203a": "build", "\u25c7": "plan", "\u25cb": "chat"}

    def composer_marker(self) -> tuple[str, int | None]:
        """The composer's marker and its colour, as painted.

        Overlays are painted above the composer, so the lowest row that
        starts with a marker is the composer's first row.
        """
        g = self.gutter()
        for r in range(self.term.rows - 2, -1, -1):
            text = self.term.row_text(r)
            if len(text) < g + 2 or text[g + 1] != " ":
                continue
            if text[g] == "!" or text[g] in self.MODE_MARKERS:
                return text[g], self.term.attr_at(r, g).fg
        return "", None

    def mode(self) -> str:
        """The mode the composer marker shows; "" while a '!' draft hides it."""
        return self.MODE_MARKERS.get(self.composer_marker()[0], "")

    def snapshot(self, label: str = "") -> str:
        return self.term.snapshot(label)

    def debug_dump(self) -> str:
        # A failure is the one place a half-painted frame is worth seeing.
        self.feed(b"", flush=True)
        return (
            "----- screen -----\n"
            + self.term.snapshot()
            + "----- last raw bytes -----\n"
            + repr(bytes(self.raw[-1500:]))
            + "\n"
        )

    # ---- shutdown ---------------------------------------------------------
    def wait_exit(self, timeout: float = 5.0) -> int:
        if not self.proc:
            return -1
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            self._read_once(0.02)
            rc = self.proc.poll()
            if rc is not None:
                self._exit_status = rc
                return rc
        raise TimeoutError_(
            f"{self.name}: did not exit within {timeout}s\n" + self.debug_dump()
        )

    def close(self):
        if self.proc and self.proc.poll() is None:
            try:
                self.proc.terminate()
                self.proc.wait(timeout=2)
            except Exception:
                try:
                    self.proc.kill()
                    self.proc.wait(timeout=2)
                except Exception:
                    pass
        if self.master >= 0:
            try:
                os.close(self.master)
            except OSError:
                pass
            self.master = -1


def _child_setup():  # only without setsid(1); see SETSID above
    os.setsid()
    try:
        fcntl.ioctl(0, termios.TIOCSCTTY, 0)
    except OSError:
        pass


def _set_winsize(fd: int, cols: int, rows: int, cell_px=None):
    """`cell_px`, a (width, height) in pixels, sets the pixel size a terminal
    reports; without it the pty reports none, as most do not."""
    xpixel, ypixel = (cols * cell_px[0], rows * cell_px[1]) if cell_px else (0, 0)
    fcntl.ioctl(fd, termios.TIOCSWINSZ,
                struct.pack("HHHH", rows, cols, xpixel, ypixel))
