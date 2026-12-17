"""Plan mode: a read-only agent that ends on a plan the user approves."""

import json
import re
import time

from tests.context import wait_until

PLAN = "## Steps\n\n1. Read the file\n2. Change the line"


def tool_names(request) -> list[str]:
    return [t["function"]["name"] for t in request.get("tools", [])]


def wait_mode(s, mode: str):
    """The composer marker shows the mode."""
    return s.wait_for(lambda t: s.mode() == mode, f"{mode} mode")


def to_plan(s):
    """Switch the composer into Plan mode and wait for its marker."""
    s.key("shift-tab")
    wait_mode(s, "plan")
    return s


def submit_plan(ctx, plan: str = PLAN) -> str:
    return f"tool=submit_plan:{json.dumps({'plan': plan})}"


def test_shift_tab_switches_mode(ctx):
    """Shift+Tab steps Build, Plan, Chat and names each in the notice."""
    s = ctx.spawn()
    assert s.mode() == "build", s.text()
    to_plan(s)
    s.wait_text("plan mode: read-only")
    s.key("shift-tab")
    wait_mode(s, "chat")
    s.wait_text("chat mode: the agent talks")
    s.key("shift-tab")
    wait_mode(s, "build")
    s.wait_text("build mode: the agent edits")


def test_the_composer_marker_shows_the_mode(ctx):
    """Each mode has its own marker and colour, and the status line does not
    say the mode a second time."""
    s = ctx.spawn()
    assert s.composer_marker() == ("\u203a", 81), s.text()    # accent
    assert "build" not in s.status_line(), s.status_line()
    s.key("shift-tab")
    s.wait_for(lambda t: s.composer_marker() == ("\u25c7", 221),
               "the plan marker in the warning colour")
    assert "plan" not in s.status_line(), s.status_line()
    s.key("shift-tab")
    s.wait_for(lambda t: s.composer_marker() == ("\u25cb", 177),
               "the chat marker in the thinking colour")
    assert "chat" not in s.status_line(), s.status_line()
    s.key("shift-tab")
    s.wait_for(lambda t: s.composer_marker() == ("\u203a", 81),
               "the build marker")


def test_the_mode_marker_is_readable_without_colour(ctx):
    """NO_COLOR leaves the symbol, so the mode is still on the screen."""
    s = ctx.spawn(NO_COLOR="1")
    assert s.composer_marker() == ("\u203a", None), s.text()
    s.key("shift-tab")
    s.wait_for(lambda t: s.composer_marker() == ("\u25c7", None),
               "the plan marker")
    s.key("shift-tab")
    s.wait_for(lambda t: s.composer_marker() == ("\u25cb", None),
               "the chat marker")


def test_the_mode_marker_keeps_its_symbol_while_a_turn_runs(ctx):
    """A running turn mutes the marker's colour, not its shape."""
    ctx.scenario("words=30,chunk=1,delay=0.05,first_delay=0.15")
    s = ctx.spawn()
    to_plan(s)
    s.submit("think about it")
    s.wait_activity("thinking")
    s.wait_for(lambda t: s.composer_marker() == ("\u25c7", 245),
               "the plan marker in the muted colour")
    s.wait_turn_done()
    s.wait_for(lambda t: s.composer_marker() == ("\u25c7", 221),
               "the plan marker in its colour again")


def test_a_shell_draft_replaces_the_mode_marker(ctx):
    """'!' takes the marker in any mode and gives it back."""
    s = ctx.spawn()
    to_plan(s)
    s.type("!").sync()
    assert s.composer_marker() == ("!", 203), s.text()
    s.key("backspace").sync()
    assert s.composer_marker() == ("\u25c7", 221), s.text()


def test_shift_tab_keeps_the_draft(ctx):
    """The mode is not text: the composed line survives the switch."""
    s = ctx.spawn()
    s.type("half a thought").sync()
    to_plan(s)
    assert s.composer_text() == "half a thought", s.composer_lines()


def test_plan_mode_withholds_the_writing_tools(ctx):
    """The provider is offered reads and the shell, never write or patch."""
    ctx.scenario("text=here+is+what+I+see")
    s = ctx.spawn()
    to_plan(s)
    s.submit("how does this work?")
    s.wait_turn_done()

    names = tool_names(ctx.mock.requests[-1])
    assert "read" in names and "bash" in names and "job" in names, names
    assert "write" not in names and "patch" not in names, names
    assert "submit_plan" in names and "ask_user" in names, names


ASK_BEFORE_PLAN = 'with the options "No, the agent writes the plan"'


def test_plan_prompt_asks_for_additions_before_the_plan(ctx):
    """One last question catches an addition before the plan is written."""
    ctx.scenario("text=ok")
    s = ctx.spawn(ARQAN_SYSTEM_PROMPT=None)
    to_plan(s)
    s.submit("plan it")
    s.wait_turn_done()

    system = ctx.mock.requests[-1]["messages"][0]["content"]
    assert ASK_BEFORE_PLAN in system, system
    assert "Yes, the user will add it in their next message" in system, system
    assert "I'll" not in system, system
    assert "- Write findings, drafts and answers in a reply\n" in system, \
        system
    assert "reasoning" not in system, system


def test_ask_user_asks_for_the_third_person(ctx):
    """The user picks the options, so "I" and "you" in them are ambiguous."""
    ctx.scenario("text=ok")
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan it")
    s.wait_turn_done()

    tools = ctx.mock.requests[-1]["tools"]
    desc = next(t["function"]["description"] for t in tools if t["function"]["name"] == "ask_user")
    assert "third person" in desc, desc


def test_ask_user_asks_for_a_self_contained_question(ctx):
    """A question that leans on an earlier reply reaches the user with no
    context, so the tool and the prompt ask for all of it in the question
    itself, as plain instructions."""
    ctx.scenario("text=ok")
    s = ctx.spawn(ARQAN_SYSTEM_PROMPT=None)
    s.submit("hello")
    s.wait_turn_done()

    request = ctx.mock.requests[-1]
    tool = next(t["function"] for t in request["tools"]
                if t["function"]["name"] == "ask_user")
    desc = tool["description"]
    assert "self-contained" in desc, desc
    assert "Repeat what an earlier reply said" in desc, desc
    assert "reply before the call" not in desc, desc
    assert "reasoning" not in desc, desc
    question = tool["parameters"]["properties"]["question"]
    assert "self-contained" in question.get("description", ""), question

    system = request["messages"][0]["content"]
    line = next(l for l in system.splitlines()
                if "Make every ask_user question self-contained" in l)
    assert "reasoning" not in line, line
    assert "in a reply or in the question itself" not in system, system


def test_ask_user_asks_for_paragraphs_and_lists(ctx):
    """One long paragraph is hard to read, so the tool asks for short
    paragraphs and lists, with the question last."""
    ctx.scenario("text=ok")
    s = ctx.spawn()
    s.submit("hello")
    s.wait_turn_done()

    tool = next(t["function"] for t in ctx.mock.requests[-1]["tools"]
                if t["function"]["name"] == "ask_user")
    for text in (tool["description"],
                 tool["parameters"]["properties"]["question"]["description"]):
        assert "short paragraphs" in text, text
        assert "question last" in text, text
    assert "a list for findings" in tool["description"], tool["description"]
    assert "lists" in tool["parameters"]["properties"]["question"][
        "description"], tool


def test_one_shot_plan_prompt_does_not_ask(ctx):
    """ask_user is not offered without a terminal, so nothing tells the
    model to call it."""
    ctx.scenario("text=ok")
    out = ctx.run_cli("-p", "plan it", ARQAN_MODE="plan", ARQAN_SYSTEM_PROMPT=None)
    assert out.returncode == 0, out

    request = ctx.mock.requests[-1]
    assert "ask_user" not in tool_names(request), tool_names(request)
    system = request["messages"][0]["content"]
    assert "submit_plan" in system, system
    assert ASK_BEFORE_PLAN not in system, system


def test_build_mode_offers_questions_but_withholds_plan_submission(ctx):
    """Build can ask for a decision but cannot submit a plan for approval."""
    ctx.scenario("text=on+it")
    s = ctx.spawn()
    s.submit("do the work")
    s.wait_turn_done()

    names = tool_names(ctx.mock.requests[-1])
    assert "write" in names and "patch" in names, names
    assert "ask_user" in names and "submit_plan" not in names, names


def test_build_mode_asks_and_continues_the_same_turn(ctx):
    """A build agent receives the decision as a tool result and carries on."""
    args = json.dumps({
        "question": "Which database should I configure?",
        "options": [
            {"label": "sqlite", "recommended": True},
            {"label": "postgres"},
        ],
    })
    ctx.scenario(f"tool=ask_user:{args},final_text=configuring+it+now")
    s = ctx.spawn()
    s.submit("set up the application")
    s.wait_status("pick an answer")
    s.key("enter")
    s.wait_text("configuring it now")
    s.wait_turn_done()

    assert ctx.mock.tool_results() == ["sqlite"], ctx.mock.tool_results()
    assert len(ctx.mock.requests) == 2, ctx.mock.requests


def test_build_mode_refuses_an_unavailable_plan_submission(ctx):
    """Special UI tools still obey the registry mode when called unasked."""
    ctx.scenario(submit_plan(ctx) + ",final_text=understood")
    s = ctx.spawn()
    s.submit("do the work")
    s.wait_text("understood")
    s.wait_turn_done()

    assert "continue?" not in s.text(), s.text()
    assert ctx.mock.tool_results() == [
        "ERROR: submit_plan is not available outside plan mode"
    ], ctx.mock.tool_results()


def test_a_write_in_plan_mode_is_refused(ctx):
    """A tool withheld from the mode is refused even when it is called."""
    args = json.dumps({"path": "out.txt", "content": "nope"})
    ctx.scenario(f"tool=write:{args},final_text=understood")
    s = ctx.spawn()
    to_plan(s)
    s.submit("write a file")
    s.wait_text("understood")
    s.wait_turn_done()

    assert "write is not available in plan mode" in s.text(), s.text()
    assert not (ctx.work / "out.txt").exists(), "plan mode wrote a file"


def test_a_read_only_shell_command_runs_in_plan_mode_without_asking(ctx):
    """Plan mode reads the repository, and the shell is how it searches."""
    ctx.write_file("notes.txt", "alpha is a letter\n")
    ctx.scenario('tool=bash:{"command":"grep -rn alpha . | sort",'
                 '"description":"find alpha"},final_text=understood')
    s = ctx.spawn(ARQAN_PERMISSIONS="ask")
    to_plan(s)
    s.submit("search")
    s.wait_text("understood")
    s.wait_turn_done()

    assert "allow bash?" not in s.text(), s.text()
    assert "notes.txt:1:alpha is a letter" in ctx.mock.tool_results()[-1], \
        ctx.mock.tool_results()


def test_a_writing_shell_command_in_plan_mode_is_refused_without_asking(ctx):
    """A command that could change something is an error for the model, not
    a question for the user: plan mode never asks for a write."""
    ctx.scenario('tool=bash:{"command":"echo nope > out.txt",'
                 '"description":"write a file"},final_text=understood')
    s = ctx.spawn(ARQAN_PERMISSIONS="ask")
    to_plan(s)
    s.submit("write a file")
    s.wait_text("understood")
    s.wait_turn_done()

    assert "allow bash?" not in s.text(), s.text()
    result = ctx.mock.tool_results()[-1]
    assert result.startswith("ERROR: bash in plan mode runs read-only commands only"), result
    assert not (ctx.work / "out.txt").exists(), "plan mode wrote a file"


def test_a_read_only_command_on_an_outside_path_asks_in_plan_mode(ctx):
    """Reading outside the project is the user's call, in plan mode as in
    build mode: the command is neither run unasked nor refused."""
    ctx.scenario('tool=bash:{"command":"cat /etc/hostname",'
                 '"description":"read the host name"},final_text=understood')
    s = ctx.spawn(ARQAN_PERMISSIONS="ask")
    to_plan(s)
    s.submit("read it")
    s.wait_status("allow read outside the project?")
    s.key("esc")
    s.wait_text("understood")
    s.wait_turn_done()

    assert "allow bash?" not in s.text(), s.text()
    result = ctx.mock.tool_results()[-1]
    assert result.startswith("DENIED:"), result
    assert "read-only commands only" not in result, result


def test_the_plan_is_rendered_with_its_options(ctx):
    """submit_plan shows the plan as Markdown and asks how to continue."""
    ctx.scenario(submit_plan(ctx))
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the change")
    s.wait_status("continue?")

    text = s.text()
    assert "Steps" in text and "Read the file" in text, text
    assert "{" not in text, text
    assert "Yes, but from a new session" in text, text
    assert "No" in text, text
    ctx.check_screen(s)


def test_an_incomplete_plan_call_is_rejected_before_review(ctx):
    """Malformed plan arguments cannot be approved as an empty handoff."""
    ctx.scenario('tool=submit_plan:{"plan":"unfinished')
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the change")
    s.wait_turn_done()

    assert "continue?" not in s.text(), s.text()
    assert ctx.mock.tool_results() == [
        "ERROR: submit_plan requires a non-empty string plan in complete valid JSON. "
        "Call submit_plan again with the complete plan."
    ], ctx.mock.tool_results()


def test_a_long_markdown_plan_survives_a_new_session_handoff(ctx):
    """The reviewed Markdown is the complete first prompt of the new session."""
    plan = "# Permission model\n\n" + "\n".join(
        f"{i}. Change component {i} without a shortcut" for i in range(1, 301)
    )
    assert len(plan) > 10_000
    ctx.scenario(submit_plan(ctx, plan))
    s = ctx.spawn(rows=40)
    to_plan(s)
    s.submit("plan the change")
    s.wait_status("continue?")
    ctx.scenario("text=started+the+complete+plan")
    s.key("down").sync()
    s.key("enter")
    s.wait_text("started the complete plan")
    s.wait_turn_done()

    messages = ctx.mock.requests[-1]["messages"]
    assert [m["role"] for m in messages] == ["system", "user"], messages
    assert messages[1]["content"] == plan, (
        len(messages[1]["content"]),
        len(plan),
        messages[1]["content"][-100:],
    )


def test_yes_switches_to_build_and_continues(ctx):
    """Approving the plan flips the mode and carries the same turn on."""
    ctx.scenario(submit_plan(ctx) + ",final_text=starting+now")
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the change")
    s.wait_status("continue?")
    s.key("enter")
    s.wait_text("starting now")
    s.wait_turn_done()

    assert s.mode() == "build", s.text()
    messages = ctx.mock.requests[-1]["messages"]
    assert messages[-1]["role"] == "tool", messages
    assert "approved the plan" in messages[-1]["content"], messages[-1]
    assert "You can now edit files and run commands" \
        in messages[-1]["content"], messages[-1]
    assert "Build mode" not in messages[-1]["content"], messages[-1]
    assert "write" in tool_names(ctx.mock.requests[-1]), "build tools are back"


def test_no_ends_the_turn_and_stays_in_plan_mode(ctx):
    """Rejecting the plan hands the composer back with the mode unchanged."""
    ctx.scenario(submit_plan(ctx))
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the change")
    s.wait_status("continue?")
    s.key("down", "down").sync()
    s.key("enter")
    s.wait_turn_done()

    assert s.mode() == "plan", s.text()
    assert "rejected the plan" in s.text(), s.text()
    # the rejection reached the model and nothing else was asked of it
    assert len(ctx.mock.requests) == 1, ctx.mock.requests
    s.submit("/mode")  # the composer is live again
    wait_mode(s, "chat")


def test_escape_out_of_the_question_is_a_no(ctx):
    """A dismissed handover is not an approval."""
    ctx.scenario(submit_plan(ctx))
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the change")
    s.wait_status("continue?")
    s.key("esc")
    s.wait_turn_done()

    assert s.mode() == "plan", s.text()
    assert "rejected the plan" in s.text(), s.text()


def test_a_new_session_starts_from_the_plan_alone(ctx):
    """The second Yes drops the conversation and keeps the plan."""
    ctx.scenario(submit_plan(ctx))
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the change")
    s.wait_status("continue?")
    ctx.scenario("text=working+from+the+plan")
    s.key("down").sync()
    s.key("enter")
    s.wait_text("working from the plan")
    s.wait_turn_done()

    assert s.mode() == "build", s.text()
    text = s.text()
    assert "plan the change" not in text, "the old conversation is gone"
    assert "Read the file" in text, text

    messages = ctx.mock.requests[-1]["messages"]
    roles = [m["role"] for m in messages]
    assert roles == ["system", "user"], roles
    assert "Read the file" in messages[1]["content"], messages[1]
    assert "You are a test fixture." in messages[0]["content"], messages[0]


def test_the_new_session_is_a_file_of_its_own(ctx):
    """/resume still finds the planning session the handover left behind."""
    ctx.scenario(submit_plan(ctx))
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the change")
    s.wait_status("continue?")
    ctx.scenario("text=working+from+the+plan")
    s.key("down").sync()
    s.key("enter")
    s.wait_turn_done()

    s.submit("/resume")
    s.wait_status("pick a session")
    assert "plan the change" in s.text(), s.text()


def ask(question: str, options: list[dict]) -> str:
    args = json.dumps({"question": question, "options": options})
    return f"tool=ask_user:{args}"


def test_ask_user_offers_the_options_and_feeds_back_the_choice(ctx):
    """The picker opens on the recommended option and answers the model."""
    ctx.scenario(
        ask(
            "Which storage?",
            [
                {"label": "sqlite", "detail": "one file"},
                {"label": "postgres", "detail": "a server", "recommended": True},
            ],
        )
        + ",final_text=noted"
    )
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")

    text = s.text()
    assert "Which storage?" in text, text
    assert "recommended" in text, text
    assert "+ something else" in text, text
    ctx.check_screen(s)

    s.key("enter")
    s.wait_text("noted")
    s.wait_turn_done()
    assert ctx.mock.tool_results() == ["postgres"], ctx.mock.tool_results()


def answer_rows(s, answer):
    """The result row holding `answer` and the rows under it."""
    rows = s.screen.lines()
    for i, row in enumerate(rows):
        if row.lstrip().startswith("\u2514\u2500") and answer in row:
            return [r.strip() for r in rows[i:]]
    raise AssertionError(f"no result row holding {answer!r}\n{s.text()}")


def test_ask_user_keeps_the_detail_of_the_answer(ctx):
    """The answer alone is a label, so the transcript keeps what it meant."""
    ctx.scenario(
        ask(
            "Which storage?",
            [
                {"label": "sqlite", "detail": "one file"},
                {"label": "postgres", "detail": "a server", "recommended": True},
            ],
        )
        + ",final_text=noted"
    )
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")
    s.key("up").sync()
    s.key("enter")
    s.wait_text("noted")
    s.wait_turn_done()

    rows = answer_rows(s, "sqlite")
    assert rows[1] == "one file", rows[:3]
    assert ctx.mock.tool_results() == ["sqlite"], ctx.mock.tool_results()
    s.submit("/exit")
    s.wait_exit()

    again = ctx.spawn()
    again.submit("/resume")
    again.wait_text("plan the storage")
    again.key("enter")
    again.wait_text("noted")
    assert answer_rows(again, "sqlite")[1] == "one file", again.text()
    # a replayed call shows the question as it did live, not its arguments
    assert "\u25c6  ask\n" in again.text(), again.text()
    assert "\u2502  Which storage?" in again.text(), again.text()
    assert '"question"' not in again.text(), again.text()


def test_ask_user_wraps_option_details_to_the_picker_width(ctx):
    """A picker keeps a description visible and reflows it after a resize."""
    detail = (
        "keeps local state beside the project and supports simple portable backups"
    )
    ctx.scenario(ask("Which storage?", [{"label": "sqlite", "detail": detail}]))
    s = ctx.spawn(cols=48, rows=20)
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")

    lines = s.screen.lines()
    assert any("keeps local state" in line for line in lines), s.text()
    assert any("portable backups" in line for line in lines), s.text()
    assert not any(detail in line for line in lines), "the narrow row should wrap"
    ctx.check_screen(s)

    s.resize(cols=100, rows=20).sync()
    assert any(detail in line for line in s.screen.lines()), s.text()
    assert all(len(line) <= 100 for line in s.screen.lines()), s.text()


def test_ask_user_wraps_option_values_to_the_picker_width(ctx):
    """A value too wide for its column continues instead of clipping."""
    label = "use the local embedded database with project scoped storage"
    ctx.scenario(ask("Which storage?", [{"label": label, "detail": "one file"}]))
    s = ctx.spawn(cols=48, rows=20)
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")

    lines = s.screen.lines()
    assert any("use the local" in line for line in lines), s.text()
    assert any("project scoped" in line for line in lines), s.text()
    assert any("storage" in line for line in lines), s.text()
    assert not any(label in line for line in lines), "the narrow value should wrap"


def test_ask_user_keeps_the_question_above_a_tall_picker(ctx):
    """The options make room for the question block instead of covering it."""
    question = "Which deployment target should this plan use?"
    options = [
        {"label": f"target-{i}", "detail": f"deployment option {i}"}
        for i in range(12)
    ]
    ctx.scenario(ask(question, options))
    s = ctx.spawn(cols=80, rows=16)
    to_plan(s)
    s.submit("plan the deployment")
    s.wait_status("pick an answer")

    rows = s.screen.lines()
    question_rows = [i for i, row in enumerate(rows) if question in row]
    assert len(question_rows) == 1, "\n".join(rows)
    row = question_rows[0]
    assert "\u2502" in rows[row], "the question is the transcript block"
    assert row < next(i for i, text in enumerate(rows) if "target-" in text), rows


def test_ask_user_grows_the_picker_on_a_tall_terminal(ctx):
    """A screen with room shows the options at once instead of scrolling."""
    options = [
        {"label": f"target-{i:02d}", "detail": f"deployment option {i}"}
        for i in range(12)
    ]
    ctx.scenario(ask("Which deployment target?", options))
    s = ctx.spawn(cols=80, rows=40)
    to_plan(s)
    s.submit("plan the deployment")
    s.wait_status("pick an answer")

    rows = s.screen.lines()
    shown = [i for i in range(12) if any(f"target-{i:02d}" in r for r in rows)]
    assert len(shown) == 12, "\n".join(rows)
    assert any("+ something else" in r for r in rows), "\n".join(rows)


def test_ask_user_wraps_a_long_question_over_several_rows(ctx):
    """A question too wide for one row keeps its tail instead of losing it."""
    question = (
        "Should the migration keep the existing table names, "
        "or rename every one of them to the new scheme "
        "before the first deployment runs?"
    )
    options = [
        {"label": f"target-{i}", "detail": f"deployment option {i}"}
        for i in range(12)
    ]
    ctx.scenario(ask(question, options))
    s = ctx.spawn(cols=80, rows=16)
    to_plan(s)
    s.submit("plan the migration")
    s.wait_status("pick an answer")

    rows = s.screen.lines()
    head = next(i for i, row in enumerate(rows) if "Should the migration" in row)
    tail = next(i for i, row in enumerate(rows) if "first deployment runs?" in row)
    assert tail > head, "\n".join(rows)
    assert "\u2502" in rows[head], "the question is the transcript block"
    assert sum("Should the migration" in row for row in rows) == 1, rows
    assert head < next(i for i, r in enumerate(rows) if "target-" in r), rows


def test_ask_user_shows_a_multi_line_question_once_and_whole(ctx):
    """A question with a list keeps its lines in the transcript, not in the
    picker, where they would be joined and cut."""
    question = ("The agent found these problems:\n1. leftover test output\n"
                "2. loose config files\n3. mixed tool folders\n"
                "Which should the agent fix?")
    ctx.scenario(ask(question, [{"label": "all"}, {"label": "1 only"}]))
    s = ctx.spawn(cols=80, rows=24)
    to_plan(s)
    s.submit("plan the cleanup")
    s.wait_status("pick an answer")

    rows = s.screen.lines()
    options = next(i for i, row in enumerate(rows) if "1 only" in row)
    for line in question.split("\n"):
        found = [i for i, row in enumerate(rows) if line in row]
        assert len(found) == 1, (line, "\n".join(rows))
        assert "\u2502" in rows[found[0]], (line, rows[found[0]])
        assert found[0] < options, "\n".join(rows)


def test_ask_user_renders_the_question_as_markdown(ctx):
    """A question formatted as Markdown shows its styles, not its markers,
    and keeps the block gutter on every row, live and after a resume."""
    question = ("The agent found **two problems**:\n\n"
                "- `config.toml` is loose\n- the cache is stale\n\n"
                "Which should the agent fix?")
    ctx.scenario(ask(question, [{"label": "all"}]) + ",final_text=noted")
    s = ctx.spawn(cols=80, rows=24)
    to_plan(s)
    s.submit("plan the cleanup")
    s.wait_status("pick an answer")

    def check(s):
        text = s.text()
        assert "**" not in text and "`" not in text, text
        for needle in ("two problems", "config.toml is loose",
                       "the cache is stale", "Which should the agent fix?"):
            row = s.screen.find_row(needle)
            assert row >= 0, (needle, text)
            assert s.screen.row_text(row).lstrip().startswith("\u2502"), \
                (needle, s.screen.row_text(row))
        row = s.screen.find_row("two problems")
        col = s.screen.row_text(row).index("two problems")
        assert s.screen.attr_at(row, col).bold, s.screen.row_text(row)

    check(s)
    s.key("enter")
    s.wait_text("noted")
    s.wait_turn_done()
    s.submit("/exit")
    s.wait_exit()

    again = ctx.spawn(cols=80, rows=24)
    again.submit("/resume")
    again.wait_text("plan the cleanup")
    again.key("enter")
    again.wait_text("noted")
    check(again)


def test_ask_user_fits_a_markdown_table_inside_the_gutter(ctx):
    """A table in a question is sized to the room beside the gutter, so no
    row wraps."""
    question = ("| option | effect |\n| --- | --- |\n"
                "| sqlite | keeps local state beside the project and supports"
                " simple portable backups for every user |")
    ctx.scenario(ask(question, [{"label": "sqlite"}]))
    s = ctx.spawn(cols=60, rows=40)
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")

    rows = [r.strip() for r in s.screen.lines()]
    top = next((i for i, r in enumerate(rows) if "\u250c" in r), -1)
    end = next((i for i, r in enumerate(rows) if "\u2514" in r), -1)
    assert 0 <= top < end, "\n".join(rows)
    for r in rows[top:end + 1]:
        assert r[:3] == "\u2502  ", "\n".join(rows)
        assert r[3] in "\u250c\u251c\u2502\u2514", "\n".join(rows)
        assert r[-1] in "\u2510\u2524\u2502\u2518", "\n".join(rows)
    head = next(i for i, r in enumerate(rows) if "keeps local state" in r)
    tail = next(i for i, r in enumerate(rows) if "every user" in r)
    assert head < tail, "the narrow table should wrap its cell"


def test_ask_user_question_is_selectable(ctx):
    """A drag over the question copies it while the picker waits."""
    ctx.scenario(ask("Which storage?", [{"label": "sqlite"}]))
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")

    row = s.screen.find_row("\u2502  Which storage?")
    assert row >= 0, s.text()
    col = s.screen.row_text(row).index("Which") + 1
    s.mouse("down", row + 1, col)
    s.mouse("drag", row + 1, col + len("Which") - 1)
    s.mouse("up", row + 1, col + len("Which") - 1).sync()
    assert s.screen.clipboard == "Which", repr(s.screen.clipboard)
    assert s.status_kind() == "pick an answer", s.status_line()


def test_ask_user_takes_an_answer_of_its_own(ctx):
    """The last row hands the composer over for something not on the list."""
    ctx.scenario(
        ask("Which storage?", [{"label": "sqlite"}]) + ",final_text=noted"
    )
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")
    s.key("down").sync()
    s.key("enter")
    s.wait_text("your answer")
    s.type("neither, use files")
    s.key("enter")
    s.wait_text("noted")
    s.wait_turn_done()

    assert ctx.mock.tool_results() == ["neither, use files"], ctx.mock.tool_results()
    assert "neither, use files" in s.text(), s.text()


def test_ask_user_keeps_a_long_question_and_answer_whole(ctx):
    """The transcript keeps the whole question and answer, live and resumed:
    they are what the user decided, so a clipped tail loses the decision."""
    question = " ".join(f"question-word-{i:02d}" for i in range(20)) + " Q-END?"
    label = " ".join(f"answer-word-{i:02d}" for i in range(16)) + " A-END"
    detail = " ".join(f"detail-word-{i:02d}" for i in range(16)) + " D-END"
    assert len(question) > 300 and len(label) > 200 and len(detail) > 200
    ctx.scenario(
        ask(question, [{"label": label, "detail": detail, "recommended": True}])
        + ",final_text=noted"
    )
    s = ctx.spawn(cols=120, rows=30)
    to_plan(s)
    s.submit("plan it")
    s.wait_status("pick an answer")
    s.key("enter")
    s.wait_text("noted")
    s.wait_turn_done()

    assert ctx.mock.tool_results() == [label], ctx.mock.tool_results()
    assert "Q-END?" in s.text(), s.text()
    assert "A-END" in s.text(), s.text()
    assert "D-END" in s.text(), s.text()
    s.submit("/exit")
    s.wait_exit()

    again = ctx.spawn(cols=120, rows=30)
    again.submit("/resume")
    again.wait_text("plan it")
    again.key("enter")
    again.wait_text("noted")
    assert "Q-END?" in again.text(), again.text()
    assert "A-END" in again.text(), again.text()
    assert "D-END" in again.text(), again.text()


def test_ask_user_adds_own_words_to_an_answer(ctx):
    """Tab keeps the chosen option and adds what the user types under it."""
    ctx.scenario(
        ask(
            "Which storage?",
            [
                {"label": "sqlite", "detail": "one file"},
                {"label": "postgres", "detail": "a server", "recommended": True},
            ],
        )
        + ",final_text=noted"
    )
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")
    assert "Tab adds to an answer" in s.text(), s.text()
    s.key("up").sync()
    s.key("tab")
    s.wait_text('add to "sqlite"')
    s.type("but keep it in memory for tests")
    s.key("enter")
    s.wait_text("noted")
    s.wait_turn_done()

    assert ctx.mock.tool_results() == [
        "sqlite\nNote from the user: but keep it in memory for tests"
    ], ctx.mock.tool_results()
    rows = answer_rows(s, "sqlite")
    assert rows[1] == "one file", rows[:4]
    assert rows[2] == "Note from the user: but keep it in memory for tests", rows[:4]


def test_ask_user_returns_to_the_options_when_the_addition_is_cancelled(ctx):
    """Esc while adding words goes back to the list instead of dismissing."""
    ctx.scenario(
        ask("Which storage?", [{"label": "sqlite"}, {"label": "postgres"}])
        + ",final_text=noted"
    )
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")
    assert "Tab adds your own words to an answer" in s.text(), s.text()
    s.key("down").sync()
    s.key("tab")
    s.wait_text('add to "postgres"')
    s.key("esc")
    s.wait_status("pick an answer")
    s.key("enter")
    s.wait_text("noted")
    s.wait_turn_done()

    assert ctx.mock.tool_results() == ["postgres"], ctx.mock.tool_results()


def test_ask_user_answers_itself_when_nobody_answers(ctx):
    """An unattended question takes the recommendation instead of waiting."""
    ctx.scenario(
        ask(
            "Which storage?",
            [
                {"label": "sqlite", "detail": "one file"},
                {"label": "postgres", "detail": "a server", "recommended": True},
            ],
        )
        + ",final_text=noted"
    )
    s = ctx.spawn(ARQAN_ASK_TIMEOUT_MS=1000)
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")
    assert "no answer in 1s picks the recommended option" in s.text(), s.text()

    s.wait_text("noted")
    s.wait_turn_done()
    results = ctx.mock.tool_results()
    assert len(results) == 1, results
    assert results[0].startswith("postgres"), results[0]
    assert "recommended option was taken automatically" in results[0], results[0]


def test_ask_user_timeout_note_can_be_turned_off(ctx):
    """With the note off, a timed-out answer reads like any other."""
    ctx.scenario(
        ask(
            "Which storage?",
            [
                {"label": "sqlite", "detail": "one file"},
                {"label": "postgres", "detail": "a server", "recommended": True},
            ],
        )
        + ",final_text=noted"
    )
    s = ctx.spawn(ARQAN_ASK_TIMEOUT_MS=1000, ARQAN_ASK_TIMEOUT_NOTE="false")
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")
    assert "no answer in 1s picks the recommended option" in s.text(), s.text()

    s.wait_text("noted")
    s.wait_turn_done()
    assert ctx.mock.tool_results() == ["postgres"], ctx.mock.tool_results()


def test_ask_user_timeout_note_is_a_row_of_the_settings_screen(ctx):
    """The box is on by default and the choice is remembered."""
    s = ctx.spawn()
    s.open_settings().settings_select("Flag auto-answers")
    assert "[x] Flag auto-answers" in s.popup_selected(), s.text()

    s.key("space").sync()
    s.wait_text("[ ] Flag auto-answers")
    wait_until(lambda: ctx.state().get("ask_timeout_note") == "false",
               "ask_timeout_note in the state file")


def test_ask_user_wait_is_a_row_of_the_settings_screen(ctx):
    """The row steps the wait, remembers it, and the next question uses it."""
    ctx.scenario(
        ask(
            "Which storage?",
            [
                {"label": "sqlite", "detail": "one file"},
                {"label": "postgres", "detail": "a server", "recommended": True},
            ],
        )
        + ",final_text=noted"
    )
    s = ctx.spawn()
    s.open_settings().settings_select("Auto-answer after")
    assert re.search(r"Auto-answer after\s+3 min", s.text()), s.text()

    s.key("right").sync()
    s.wait_for(lambda t: re.search(r"Auto-answer after\s+5 min", t.text()),
               "the auto-answer row reading five minutes")
    wait_until(lambda: ctx.state().get("ask_timeout_ms") == "300000",
               "ask_timeout_ms in the state file")

    for _ in range(4):
        s.key("left").sync()
    s.wait_for(lambda t: re.search(r"Auto-answer after\s+off", t.text()),
               "the auto-answer row reading off")
    s.key("left").sync()
    assert re.search(r"Auto-answer after\s+off", s.text()), \
        "the floor holds rather than wrapping"
    wait_until(lambda: ctx.state().get("ask_timeout_ms") == "0",
               "ask_timeout_ms of zero in the state file")

    s.key("right").sync()
    s.wait_for(lambda t: re.search(r"Auto-answer after\s+1 min", t.text()),
               "the auto-answer row reading one minute")
    s.key("esc")
    s.wait_gone("Auto-answer after")

    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")
    assert "no answer in 60s picks the recommended option" in s.text(), \
        s.text()
    s.key("enter")
    s.wait_text("noted")
    s.wait_turn_done()


def test_ask_user_without_a_recommendation_waits(ctx):
    """With nothing to fall back on the question keeps the keyboard."""
    ctx.scenario(
        ask("Which storage?", [{"label": "sqlite"}]) + ",final_text=noted"
    )
    s = ctx.spawn(ARQAN_ASK_TIMEOUT_MS=500)
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")
    assert "no answer in" not in s.text(), s.text()

    time.sleep(1.5)
    s.settle()
    assert s.status_kind() == "pick an answer", s.status_line()

    s.key("enter")
    s.wait_text("noted")
    s.wait_turn_done()
    assert ctx.mock.tool_results() == ["sqlite"], ctx.mock.tool_results()


def test_a_key_restarts_the_ask_user_wait(ctx):
    """A reader who is there is not hurried: browsing resets the deadline."""
    ctx.scenario(
        ask(
            "Which storage?",
            [
                {"label": "sqlite", "detail": "one file"},
                {"label": "postgres", "detail": "a server", "recommended": True},
            ],
        )
        + ",final_text=noted"
    )
    s = ctx.spawn(ARQAN_ASK_TIMEOUT_MS=1500)
    to_plan(s)
    s.submit("plan the storage")
    s.wait_status("pick an answer")

    for _ in range(3):
        time.sleep(0.5)
        s.key("up").sync()
        s.key("down").sync()
    assert s.status_kind() == "pick an answer", s.status_line()

    s.key("enter")
    s.wait_text("noted")
    s.wait_turn_done()
    assert ctx.mock.tool_results() == ["postgres"], ctx.mock.tool_results()


def test_a_call_beside_the_plan_is_still_answered(ctx):
    """A parallel call gets its result even when the plan ends the turn."""
    ctx.write_file("notes.txt", "on disk\n")
    ctx.scenario(submit_plan(ctx) + ',tool=read:{"path":"notes.txt"}')
    s = ctx.spawn()
    to_plan(s)
    s.submit("plan the change")
    s.wait_status("continue?")
    s.key("down", "down").sync()   # No
    s.key("enter")
    s.wait_turn_done()

    assert ctx.mock.tool_results() == [], "the rejected turn sent nothing"
    ctx.scenario("text=carrying+on")
    s.submit("go on then")
    s.wait_turn_done()
    messages = ctx.mock.requests[-1]["messages"]
    calls = [m for m in messages if m.get("tool_calls")]
    answered = {m["tool_call_id"] for m in messages if m["role"] == "tool"}
    ids = {c["id"] for m in calls for c in m["tool_calls"]}
    assert ids and ids == answered, (ids, answered)


def report_turn(ctx, s, lines: int = 20):
    """A first turn whose prose fills the screen, so its tail can be covered."""
    ctx.scenario("text=" + "\\n".join(f"report line {i}" for i in range(lines)))
    s.submit("look around")
    s.wait_turn_done()


def test_ask_user_lifts_the_transcript_out_from_under_the_picker(ctx):
    """The question block stays readable: a picker may not cover its subject."""
    s = ctx.spawn(cols=80, rows=24)
    to_plan(s)
    report_turn(ctx, s)
    ctx.scenario(
        ask(
            "Which storage?",
            [
                {"label": "sqlite", "detail": "one file"},
                {"label": "postgres", "detail": "a server"},
            ],
        )
        + ",final_text=noted"
    )
    s.submit("plan the storage")
    s.wait_status("pick an answer")

    rows = s.screen.lines()
    asked = [i for i, row in enumerate(rows) if "Which storage?" in row]
    assert len(asked) == 1, "\n".join(rows)
    block = asked[0]
    assert "\u2502" in rows[block], rows[block]
    assert "ask" in rows[block - 1], rows[block - 1]
    assert block < next(i for i, row in enumerate(rows) if "sqlite" in row)
    assert any("report line 19" in row for row in rows[:block]), "\n".join(rows)

    s.key("enter")
    s.wait_text("noted")
    s.wait_turn_done()
    text = s.text()
    assert "report line 19" in text and "sqlite" in text, text


def test_a_command_picker_leaves_the_transcript_where_it_was(ctx):
    """Only a screen asking about a block lifts it: /model covers as before."""
    # The live model is the one the listing names, so the picker is the one
    # row it has always been.
    s = ctx.spawn(cols=80, rows=24, ARQAN_MODEL="mock")
    to_plan(s)
    report_turn(ctx, s)
    assert any("report line 19" in row for row in s.screen.lines())

    s.submit("/model")
    s.wait_status("pick a model")
    rows = s.screen.lines()
    assert not any("report line 19" in row for row in rows), "\n".join(rows)
    assert any("report line 17" in row for row in rows), "\n".join(rows)

    s.key("esc")
    s.wait_status("ready")
    assert any("report line 19" in row for row in s.screen.lines())


def test_ask_user_transcript_scrolls_while_the_picker_waits(ctx):
    """The wheel and Page Up reach earlier output without closing the
    question."""
    s = ctx.spawn(cols=80, rows=24)
    to_plan(s)
    report_turn(ctx, s, lines=60)
    ctx.scenario(ask("Which storage?", [{"label": "sqlite"}]) + ",final_text=noted")
    s.submit("plan the storage")
    s.wait_status("pick an answer")
    def report_lines():
        return [int(m.group(1)) for row in s.screen.lines()
                for m in [re.search(r"report line (\d+)\b", row)] if m]

    assert 0 not in report_lines(), s.text()

    for _ in range(30):
        s.mouse("wheel-up", 5, 5)
    s.sync()
    assert 0 in report_lines(), s.text()
    assert s.status_kind() == "pick an answer", s.status_line()

    def first_report_line():
        shown = report_lines()
        return min(shown) if shown else 60

    s.key("end").sync()
    bottom = first_report_line()
    assert bottom > 0, s.text()
    s.key("pageup").sync()
    assert first_report_line() < bottom, s.text()

    s.key("enter")
    s.wait_turn_done()
    assert ctx.mock.tool_results() == ["sqlite"], ctx.mock.tool_results()


def test_ask_user_question_keeps_one_colour_when_it_wraps(ctx):
    """A wrapped question reads in the text colour on every row, and every
    row keeps the block gutter."""
    words = " ".join(f"word{i}" for i in range(40))
    ctx.scenario(
        ask(words, [{"label": "yes"}, {"label": "no"}]) + ",final_text=noted"
    )
    s = ctx.spawn()
    s.submit("ask me")
    s.wait_status("pick an answer")
    s.key("enter")
    s.wait_text("noted")
    s.wait_turn_done()

    first = s.screen.find_row("\u2502  word0 ")
    assert first >= 0, s.text()
    row = s.screen.row_text(first)
    assert s.screen.attr_at(first, row.index("\u2502")).fg == 245  # S_MUTED
    assert s.screen.attr_at(first, row.index("word0")).fg == 253  # S_TEXT
    tail = s.screen.row_text(first + 1)
    assert "word" in tail and tail.lstrip().startswith("\u2502"), s.text()
    assert s.screen.attr_at(first + 1, tail.index("\u2502")).fg == 245
    assert s.screen.attr_at(first + 1, tail.index("word")).fg == 253
