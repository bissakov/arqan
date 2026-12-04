"""/settings: the toggles and values of a session, in one screen."""

import re

from .test_mcp import write_mcp
from .test_provider import select_provider, write_provider

HEADINGS = ("Display", "Conversation", "Context", "Questions", "Delegation",
            "Privacy", "Built-in tools", "MCP resources")


def is_heading(line):
    text = line.strip()
    return text in HEADINGS or text.startswith("MCP: ")


def section_of(s, label):
    """The heading above the screen line that holds `label`."""
    lines = s.term.lines()
    at = next((i for i, l in enumerate(lines) if label in l), -1)
    assert at >= 0, f"no line holding {label!r}\n{s.text()}"
    for line in reversed(lines[:at]):
        if is_heading(line):
            return line.strip()
    raise AssertionError(f"no heading above {label!r}\n{s.text()}")


def column(s, needle):
    for line in s.term.lines():
        if needle in line:
            return line.index(needle)
    raise AssertionError(f"no line holding {needle!r}\n{s.text()}")


def mcp_session(ctx, mode="ok"):
    """A session whose first turn has started the fake demo server."""
    write_mcp(ctx, mode=mode)
    ctx.scenario("text=zebra")
    s = ctx.spawn(ARQAN_MCP="on")
    s.submit("hello")
    s.wait_text("zebra")
    s.wait_turn_done()
    return s


def test_settings_lists_the_toggles_and_the_values(ctx):
    """Every row says what it is and what it currently says."""
    s = ctx.spawn()
    s.open_settings()
    text = s.text()
    lines = [l.strip() for l in text.splitlines() if l.strip()]
    search = next(i for i, l in enumerate(lines) if l.startswith("search:"))
    assert lines[search + 1] == "Display", text
    for row in ("[ ] Verbose tool output", "[ ] Display raw",
                "[x] Stream replies", "[ ] Ignored files"):
        assert row in text, text
    assert "Markdown and syntax highlighting" in text, text
    assert "Space or Left/Right changes the selected row" in text, text
    ctx.check_screen(s)
    # More rows than the popup holds: the last is reached by moving down.
    s.settings_select("write")
    text = s.text()
    assert "[x] write" in text and "Built-in tools" in text, text
    assert "Verbose tool output" not in text, text
    assert "[ ] Telemetry" in text, text


def test_the_rows_are_grouped_under_headings(ctx):
    """Related rows sit together, and the tools come after the settings."""
    s = ctx.spawn()
    s.open_settings()
    for label, heading in (
        ("Verbose tool output", "Display"),
        ("Text wrap", "Display"),
        ("Stream replies", "Conversation"),
        ("Max tokens", "Conversation"),
        ("Compact at", "Context"),
        ("Auto-answer after", "Questions"),
        ("Subagents", "Delegation"),
        ("Delegate limit", "Delegation"),
        ("Telemetry", "Privacy"),
        ("bash", "Built-in tools"),
    ):
        s.settings_select(label)
        assert section_of(s, label) == heading, (label, s.text())


def test_the_checkboxes_come_before_the_option_rows(ctx):
    """In each section, one kind of answer at a time: boxes, then options."""
    s = ctx.spawn()
    s.open_settings()
    order = []
    for _ in range(64):
        row = s.popup_selected()
        if order and row == order[0][1]:
            break            # the selection wrapped: the list is one pass
        if row and (not order or row != order[-1][1]):
            label = re.split(r"\s{2,}", row.removeprefix("\u203a ").strip())[0]
            order.append((section_of(s, label), row))
        s.key("down").sync()
    sections = {heading for heading, _ in order}
    assert {"Display", "Conversation", "Built-in tools"} <= sections, order
    for heading in sections:
        rows = [row for h, row in order if h == heading]
        boxes = [i for i, row in enumerate(rows) if "[" in row]
        values = [i for i, row in enumerate(rows) if "[" not in row]
        if boxes and values:
            assert max(boxes) < min(values), (heading, rows)


def test_a_search_matches_a_heading(ctx):
    """Typing a section's name lists the rows under it."""
    s = ctx.spawn()
    s.open_settings()
    s.type("delegation").sync()
    s.wait_text("search: delegation")
    text = s.text()
    assert "[x] Subagents" in text and "Delegate limit" in text, text
    assert "Verbose tool output" not in text, text


def test_mcp_tools_sit_under_their_server_by_short_name(ctx):
    """The heading names the server, so a row names only the tool."""
    s = mcp_session(ctx)
    s.open_settings().settings_select("echo")
    row = s.popup_selected()
    assert "[x] echo" in row and "Echo the text back." in row, row
    assert section_of(s, "[x] echo") == "MCP: demo", s.text()
    assert "mcp__demo__" not in s.text(), s.text()
    assert "From the demo MCP server" not in s.text(), s.text()


def test_a_search_for_a_server_lists_its_tools(ctx):
    s = mcp_session(ctx)
    s.open_settings()
    s.type("demo").sync()
    s.wait_text("search: demo")
    text = s.text()
    assert "[x] echo" in text and "[x] boom" in text, text
    assert "Verbose tool output" not in text, text


def test_the_server_row_switches_every_tool_of_it(ctx):
    """One row turns a whole server off, and shows when only some are on."""
    s = mcp_session(ctx)
    s.open_settings().settings_select("All demo tools")
    row = s.popup_selected()
    assert "[x] All demo tools" in row and "5 of 5 on" in row, row
    s.key("space").sync()
    s.wait_text("[ ] All demo tools")
    assert "0 of 5 on" in s.text(), s.text()
    s.settings_select("slow")
    assert "[ ] echo" in s.text() and "[ ] slow" in s.text(), s.text()
    s.key("esc").sync()
    s.wait_status("ready")

    ctx.scenario("text=fine")
    s.submit("again")
    s.wait_text("fine")
    s.wait_turn_done()
    names = [t["function"]["name"] for t in ctx.mock.requests[-1]["tools"]]
    assert not [n for n in names if n.startswith("mcp__demo__")], names
    state = ctx.state_file().read_text()
    assert "mcp__demo__echo" in state and "mcp__demo__slow" in state, state

    s.open_settings().settings_select("echo")
    s.key("space").sync()
    s.wait_text("[x] echo")
    text = s.text()
    assert "[-] All demo tools" in text and "1 of 5 on" in text, text
    s.settings_select("All demo tools")
    s.key("space").sync()
    s.wait_text("[x] All demo tools")
    s.settings_select("slow")
    assert "[x] echo" in s.text() and "[x] slow" in s.text(), s.text()


def test_a_long_tool_name_widens_only_its_own_section(ctx):
    """The name column is as wide as the widest name under its heading."""
    s = mcp_session(ctx, mode="long-name")
    s.open_settings()
    left = column(s, "[ ] Verbose tool output")
    desc = column(s, "Every line a tool printed")
    assert desc - left < len("[x] list_pull_request_comments"), s.text()
    s.settings_select("list_pull_request_comments")
    row = s.popup_selected()
    assert "[x] list_pull_request_comments" in row, s.text()
    assert "List the comments on a pull request." in s.text(), s.text()
    assert "Each comment" not in s.text(), s.text()


def test_an_option_row_lists_its_options_and_marks_the_live_one(ctx):
    """No description to read: the row is the choice it offers."""
    s = ctx.spawn()
    s.open_settings().settings_select("Text wrap")
    row = s.popup_selected()
    assert "Word" in row and "Justified" in row, row
    assert "lines end where a word does" not in row, row
    assert s.settings_option("Text wrap") == "Word", s.text()


def test_the_arrows_cycle_an_option_row(ctx):
    """Right steps forward, left steps back, and both wrap."""
    s = ctx.spawn()
    s.open_settings().settings_select("Text wrap")
    s.key("right").sync()
    s.wait_for(lambda t: s.settings_option("Text wrap") == "Justified",
               "justified wrapping")
    s.key("left").sync()
    s.wait_for(lambda t: s.settings_option("Text wrap") == "Word",
               "word wrapping")


def test_enter_acts_on_the_selected_row(ctx):
    """The key a reader reaches for does what Space does."""
    s = ctx.spawn()
    s.open_settings().settings_select("Display raw")
    s.key("enter").sync()
    s.wait_text("[x] Display raw")
    assert "Verbose tool output" in s.text(), "the screen stays open"
    s.settings_select("Text wrap").key("enter").sync()
    s.wait_for(lambda t: s.settings_option("Text wrap") == "Justified",
               "justified wrapping")


def test_typing_narrows_the_rows(ctx):
    """A setting is recalled loosely, so the search matches loosely."""
    s = ctx.spawn()
    s.open_settings()
    s.type("shins").sync()
    s.wait_text("search: shins")
    text = s.text()
    assert "Show instructions" in text, text
    assert "Verbose tool output" not in text, text
    # The query survives acting on what it found, so the row stays reachable.
    s.key("space").sync()
    s.wait_text("[x] Show instructions")
    assert "Verbose tool output" not in s.text(), s.text()
    s.key("esc")
    s.wait_gone("Show instructions")
    # A closed screen is a search that is over.
    s.open_settings()
    assert "Verbose tool output" in s.text(), s.text()


def test_a_search_with_no_match_says_so(ctx):
    s = ctx.spawn()
    s.open_settings()
    s.type("zzz").sync()
    s.wait_text("(no match)")
    s.key("space")
    s.settle()
    assert "(no match)" in s.text(), "nothing to act on, and nothing acted on"


def test_the_description_column_holds_while_scrolling(ctx):
    """Moving one row down moves the selection and nothing else."""
    s = ctx.spawn()
    s.open_settings()

    def column(label):
        for line in s.term.lines():
            if label in line:
                return line.index(label)
        raise AssertionError(f"no row holding {label!r}\n{s.text()}")

    top = column("Every line a tool printed")
    s.settings_select("Text wrap")
    assert column("Word") == top, s.text()


def test_a_tool_row_says_what_the_tool_is_in_one_line(ctx):
    """The model's description is written for a model; a row is not."""
    s = ctx.spawn()
    s.open_settings().settings_select("patch")
    text = s.text()
    assert "Change files with a diff" in text, text
    assert "@@ numbers" not in text, text


def test_the_endpoint_is_not_a_setting(ctx):
    """The model and the provider are chosen by their own commands."""
    s = ctx.spawn()
    s.open_settings()
    s.key(*(["down"] * 20)).sync()
    text = s.text()
    assert "Model" not in text and "Provider" not in text, text


def test_space_toggles_the_selected_row_only(ctx):
    """The checkbox is the answer: it flips, and its neighbours do not."""
    s = ctx.spawn()
    s.open_settings().settings_select("Display raw")
    s.key("space").sync()
    text = s.text()
    assert "[x] Display raw" in text, text
    assert "No Markdown or syntax highlighting" in text, text
    assert "[ ] Verbose tool output" in text, text


def test_reasoning_rows_do_not_shift_tool_toggle_ids(ctx):
    """A tool row still changes that tool when model controls precede it."""
    write_provider(ctx, "work", ctx.mock.base_url, key="sk", api="openai")
    with ctx.config_file().open("a") as f:
        f.write('[providers.work.models."mock-model"]\n'
                "reasoning_efforts = low,high\nreasoning_effort = high\n")
    select_provider(ctx, "work")
    s = ctx.spawn(ARQAN_BASE_URL=None, ARQAN_API_KEY=None, ARQAN_MODEL=None)
    s.open_settings().settings_select("bash")
    s.key("space").sync()
    assert "[ ] bash" in s.text(), s.text()
    assert "[x] read" in s.text(), s.text()


def test_a_reasoning_row_lists_off_and_every_configured_effort(ctx):
    """The exact model's list is the row's options, Off among them."""
    write_provider(ctx, "work", ctx.mock.base_url, key="sk", api="openai")
    with ctx.config_file().open("a") as f:
        f.write('[providers.work.models."mock-model"]\n'
                "reasoning_efforts = low,high\nreasoning_effort = high\n")
    select_provider(ctx, "work")
    s = ctx.spawn(ARQAN_BASE_URL=None, ARQAN_API_KEY=None, ARQAN_MODEL=None)
    s.open_settings().settings_select("Reasoning effort")
    row = s.popup_selected()
    assert "Off" in row and "low" in row and "high" in row, row
    assert s.settings_option("Reasoning effort") == "high", s.text()
    s.key("left").sync()
    s.wait_for(lambda t: s.settings_option("Reasoning effort") == "low",
               "the low effort")


def test_the_screen_stays_open_across_a_toggle(ctx):
    """Changing one setting is not a reason to ask for the screen again."""
    s = ctx.spawn()
    s.open_settings().settings_select("Verbose tool output")
    s.key("space").sync()
    s.key("space").sync()
    assert "[ ] Verbose tool output" in s.text(), s.text()


def test_escape_closes_it(ctx):
    """It closes, it does not submit the composed line, and it stays alive."""
    s = ctx.spawn()
    s.open_settings()
    s.key("esc")
    s.wait_gone("Verbose tool output")
    assert s.composer_text() == "", s.composer_lines()
    assert s.proc.poll() is None, "esc must not end the session"


def test_the_toggles_are_not_commands_of_their_own(ctx):
    """They live here now, so the composer offers no '/raw' to type."""
    s = ctx.spawn()
    s.type("/").sync()
    assert "/settings" not in s.text(), "it is below the eight visible rows"
    s.type("r").sync()
    text = s.text()
    assert "/raw" not in text and "/verbose" not in text, text
    assert "/rewind" in text, text


def test_the_mode_row_switches_mode(ctx):
    """The same switch Shift+Tab makes, named on the status line."""
    s = ctx.spawn()
    assert s.status_field(2) == "build", s.status_line()
    s.settings_act("Mode")
    s.wait_for(lambda t: s.status_field(2) == "plan", "plan mode")
    assert s.settings_option("Mode") == "Plan", s.text()


def test_show_instructions_replays_sources_without_changing_the_request(ctx):
    """Instruction blocks are presentation-only copies of each source."""
    ctx.write_file(".arqan/SYSTEM.md", "BUILD {cwd}\n{tools}")
    ctx.write_file(".arqan/PLAN.md", "PLAN {cwd}\n{tools}")
    ctx.write_file("AGENTS.md", "ROOT AGENT\n")
    ctx.write_file("src/AGENTS.md", "SRC AGENT\n")
    s = ctx.spawn(cwd=str(ctx.work / "src"), ARQAN_SYSTEM_PROMPT=None)

    s.open_settings().settings_select("Show instructions")
    assert "[ ] Show instructions" in s.popup_selected(), s.text()
    s.key("space").sync()
    s.wait_text("[x] Show instructions")
    s.key("esc")
    s.wait_gone("Verbose tool output")
    bottom = s.text()
    assert "ROOT AGENT" in bottom and "SRC AGENT" in bottom, bottom
    assert "AGENTS.md" in bottom, bottom
    s.key(*(["pageup"] * 10)).sync()
    text = s.text()
    assert "Instructions · Build" in text, text
    assert "Project prompt" in text and ".arqan/SYSTEM.md" in text, text
    assert "BUILD " in text, text

    s.settings_act("Mode").key("esc")
    s.key(*(["pageup"] * 10)).sync()
    s.wait_for(lambda t: t.contains("Instructions · Plan"), "plan instructions")
    text = s.text()
    assert "PLAN " in text, text
    assert "BUILD " not in text, text

    ctx.scenario("text=done")
    s.submit("continue")
    s.wait_turn_done()
    req = ctx.mock.requests[-1]
    assert [m["role"] for m in req["messages"]] == ["system", "user"], req
    system = req["messages"][0]["content"]
    assert system.startswith("PLAN "), system
    assert "Instructions ·" not in system, system

    s.settings_toggle("Show instructions")
    assert "Instructions · Plan" not in s.text(), s.text()


def test_max_tokens_steps_in_place_and_is_sent(ctx):
    """The arrows walk the value where it is read, and a turn carries it."""
    ctx.scenario("text=short+answer")
    s = ctx.spawn()
    s.open_settings().settings_select("Max tokens")
    s.key("left").sync()
    # The row and its value, so a frame caught mid-repaint is not an answer.
    s.wait_for(lambda t: re.search(r"Max tokens\s+16384", t.text()),
               "the max tokens row reading 16384")
    s.key("right").key("right").sync()
    s.wait_for(lambda t: re.search(r"Max tokens\s+65536", t.text()),
               "the max tokens row reading 65536")
    s.key("esc")
    s.wait_gone("Max tokens")

    s.submit("say something")
    s.wait_turn_done()
    assert ctx.mock.requests[-1]["max_tokens"] == 65536, ctx.mock.requests[-1]


def test_max_tokens_holds_at_the_ends(ctx):
    """A step past the last rung is not a wrap to the other end."""
    s = ctx.spawn()
    s.open_settings().settings_select("Max tokens")
    s.key(*(["left"] * 8)).sync()
    s.wait_for(lambda t: re.search(r"Max tokens\s+1024", t.text()),
               "the max tokens row at its floor")
    s.key("left").sync()
    assert re.search(r"Max tokens\s+1024", s.text()), s.text()


def test_streaming_off_sends_one_document(ctx):
    """The reply arrives whole, and the request says it asked for that."""
    ctx.scenario("text=all+at+once,usage=200/12")
    s = ctx.spawn()
    s.settings_toggle("Stream replies")
    s.submit("say it")
    s.wait_text("all at once")
    s.wait_turn_done()

    assert ctx.mock.requests[-1]["stream"] is False, ctx.mock.requests[-1]


def test_streaming_off_still_runs_tool_calls(ctx):
    """A tool call is a message field rather than a delta; the loop is one."""
    ctx.write_file("notes.txt", "written down\n")
    ctx.scenario('tool=read:{"path":"notes.txt"},final_text=I+read+it')
    s = ctx.spawn()
    s.settings_toggle("Stream replies")
    s.submit("read the notes")
    s.wait_text("I read it")
    s.wait_turn_done()

    text = s.text()
    assert "written down" in text, text
    assert ctx.mock.tool_results()[0].strip() == "written down", (
        ctx.mock.tool_results()
    )


def test_streaming_back_on_keeps_working(ctx):
    """The toggle is per turn, not per session: both paths stay live."""
    ctx.scenario("text=first+one")
    s = ctx.spawn()
    s.settings_toggle("Stream replies")
    s.submit("one")
    s.wait_text("first one")
    s.wait_turn_done()

    ctx.scenario("text=second+one")
    s.settings_toggle("Stream replies")
    s.submit("two")
    s.wait_text("second one")
    s.wait_turn_done()
    assert ctx.mock.requests[-1]["stream"] is True, ctx.mock.requests[-1]


def test_settings_choices_survive_a_restart(ctx):
    """Presentation, request, mode, token, and tool choices share UI state."""
    s = ctx.spawn()
    for label in (
        "Verbose tool output", "Display raw", "Stream replies",
        "Ignored files", "Text wrap", "Mode", "Show instructions",
        "Max tokens", "bash",
    ):
        s.open_settings().settings_select(label)
        s.key("space").sync()
        s.wait_status("settings")
        s.key("esc").sync()
        s.wait_status("ready")
    s.submit("/exit")
    s.wait_exit()

    again = ctx.spawn()
    again.open_settings()
    text = again.text()
    for label in ("Verbose tool output", "Display raw", "Ignored files",
                  "Show instructions"):
        assert f"[x] {label}" in text, text
    assert "[ ] Stream replies" in text, text
    again.settings_select("Text wrap")
    assert again.settings_option("Text wrap") == "Justified", again.text()
    again.settings_select("Mode")
    assert again.settings_option("Mode") == "Plan", again.text()
    again.settings_select("Max tokens")
    assert "65536" in again.popup_selected(), again.text()
    again.settings_select("bash")
    assert "[ ] bash" in again.popup_selected(), again.text()
    again.key("esc").sync()
    again.wait_status("ready")

    ctx.scenario("text=restored")
    again.submit("verify")
    again.wait_turn_done()
    req = ctx.mock.requests[-1]
    assert req["stream"] is False, req
    assert req["max_tokens"] == 65536, req
    names = [t["function"]["name"] for t in req["tools"]]
    assert "bash" not in names, names


def test_state_precedence_is_below_environment_and_cli(ctx):
    state = ctx.state_file()
    state.parent.mkdir(parents=True, exist_ok=True)
    state.write_text(
        "stream = false\nmode = plan\nmax_tokens = 2048\n"
        "disable_tools = read\n"
    )
    ctx.write_config(
        "stream = false\nmode = plan\nmax_tokens = 1024\n"
        "disable_tools = write\n"
    )
    ctx.scenario("text=precedence")
    s = ctx.spawn(
        args=["--max-tokens", "8192", "--disable-tools", "bash"],
        ARQAN_STREAM="true", ARQAN_MODE="build", ARQAN_MAX_TOKENS="4096",
    )
    s.submit("verify")
    s.wait_turn_done()
    req = ctx.mock.requests[-1]
    assert req["stream"] is True, req
    assert req["max_tokens"] == 8192, req
    names = [t["function"]["name"] for t in req["tools"]]
    assert "bash" not in names and "read" in names and "write" in names, names
    assert s.status_field(2) == "build", s.status_line()


def test_persistence_failure_is_reported_but_the_change_applies(ctx):
    s = ctx.spawn(HOME="/proc/arqan-unwritable", XDG_STATE_HOME=None)
    s.open_settings().settings_select("Stream replies")
    s.key("space").sync()
    s.wait_text("setting changed but was not remembered")
    assert "[ ] Stream replies" in s.text(), s.text()


def test_a_change_repaints_the_row_and_not_the_screen(ctx):
    """The screen stays open across a change, so nothing around it moves.

    A screen that closed and reopened for every toggle relaid the frame out
    twice, which is a whole-terminal blink between two frames.
    """
    ctx.scenario("text=wombat+reply")
    s = ctx.spawn()
    s.submit("say it")
    s.wait_text("wombat reply")
    s.wait_turn_done()
    s.open_settings().settings_select("Stream replies")

    s.raw.clear()
    s.key("space").sync()
    s.wait_text("[ ] Stream replies")
    painted = bytes(s.raw)
    assert b"\x1b[2J" not in painted, "no full clear for one toggle"
    assert b"wombat" not in painted, "the transcript was repainted"
    assert b"Verbose tool output" not in painted, "the popup was repainted"


def test_a_change_that_rerenders_the_transcript_keeps_the_rows_readable(ctx):
    """Display raw redraws the transcript under an open screen.

    The rows are built in their own arena for exactly this: the redraw resets
    the scratch arena, and rows built there would be read back as rubble.
    """
    ctx.scenario("text=**bold**+reply")
    s = ctx.spawn()
    s.submit("say it")
    s.wait_text("bold reply")
    s.wait_turn_done()
    s.open_settings().settings_select("Display raw")
    s.key("space").sync()
    s.wait_text("[x] Display raw")
    text = s.text()
    for row in ("[ ] Verbose tool output", "[x] Stream replies",
                "No Markdown or syntax highlighting"):
        assert row in text, text
    assert "**bold** reply" in text, text
    s.settings_select("Text wrap")
    assert s.settings_option("Text wrap") == "Word", s.text()
