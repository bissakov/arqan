"""Commands submitted while the assistant is working.

A turn holds the composer but not the session: the commands that touch
neither the conversation nor the request in flight run where they stand, and
the ones that would change what the agent is doing wait for the prompt.
"""

import json
import re
import time

PLAN = "## Steps\n\n1. Read the file\n2. Change the line"

MID_WORK_NOTE = (
    "The user sent the next message while you were working. Your task is "
    "still open and nothing that was running was stopped. Reply to the "
    "message in text before you go back to the task. Change or stop the "
    "task only if the message asks for it.")

REMINDER_NOTE = (
    "The message the user sent while you were working has no reply yet. "
    "Write the reply in your next response.")

ECHO_AGAIN = "bash:" + json.dumps({"command": "echo again",
                                   "description": "print a line"})


def running_turn(ctx, spec="hold,text=done"):
    """A session with a turn held open to type a command into.

    The turn stays running until `ctx.mock.release()`, so a case takes as
    long as it needs rather than racing a wall-clock delay.
    """
    ctx.scenario(spec)
    s = ctx.spawn()
    s.submit("go on")
    s.wait_activity("thinking")
    return s


def steered_after_a_tool(ctx, reply, first=None, **env):
    """A message queued while the first round is held, so it is delivered
    after that round's tool result. `reply` is the scenario that answers
    it and `first` the tool call of the held round.

    The message is waiting before the tool call arrives, so nothing here
    races the tool: a quick command ends whole and the turn is cut after it.
    """
    first = first or "bash:" + json.dumps({"command": "echo finished",
                                           "description": "print a line"})
    ctx.scenario("hold,tool=" + first + ",final_text=never")
    s = ctx.spawn(**env)
    s.submit("start the work")
    s.wait_for(lambda _: len(ctx.mock.requests) >= 1, "the first request")
    s.submit("take a different direction")
    s.wait_text("message queued")
    ctx.scenario(reply)
    ctx.mock.release()
    return s


def test_an_accepted_message_never_reads_ready(ctx):
    """Enter empties the composer and the same frame stops saying ready.

    Anything else puts a frame on screen showing an accepted message under an
    idle status, which reads as a message that went nowhere. It is also the
    only moment at which the turn is indistinguishable from a finished one,
    so a loaded machine that looks here sees a turn that never ran.
    """
    ctx.scenario("hold,text=done")
    s = ctx.spawn()
    s.submit("go on")
    assert s.status_kind() != "ready", s.snapshot("accepted")
    s.wait_activity("thinking")
    ctx.mock.release()


def test_a_command_is_not_work(ctx):
    """A command is answered where it stands, so it never claims to be busy.

    The frame that takes a message says so because a turn follows it. Nothing
    follows a command, and a status left saying otherwise is one the next
    trip through the prompt has to take back.
    """
    ctx.scenario("text=ok")
    s = ctx.spawn()
    s.submit("/title")
    assert s.status_kind() == "ready", s.status_line()


def test_settings_opens_while_a_turn_streams(ctx):
    """The screen comes up mid-turn and the reply arrives behind it."""
    s = running_turn(ctx)
    s.submit("/settings")
    s.wait_text("Verbose tool output")
    assert "Stream replies" in s.text(), s.text()
    ctx.mock.release()
    s.wait_text("done")                 # the turn ran on under the screen
    s.key("esc").sync()
    s.wait_gone("Verbose tool output")
    s.wait_turn_done()
    assert len(ctx.mock.requests) == 1, "the turn was not restarted"


def test_a_look_setting_applies_without_disturbing_the_reply(ctx):
    """Verbose tool output is a way of reading the transcript, not a request
    setting, so it changes mid-turn and the streamed reply survives it."""
    # TODO: placeholder description; write a real one
    ctx.scenario('tool=bash:{"command":"echo hi","description":"qzx"},hold_final,'
                 'final_text=finished')
    s = ctx.spawn()
    s.submit("run it")
    s.wait_text("echo hi")
    s.submit("/settings")
    s.wait_text("Verbose tool output")
    s.settings_select("Verbose tool output").key("enter").sync()
    s.wait_text("[x] Verbose tool output")
    s.key("esc").sync()
    ctx.mock.release()
    s.wait_turn_done()
    assert "finished" in s.text(), s.text()
    assert "echo hi" in s.text(), "the tool call outlived the re-render"


def test_a_request_setting_is_refused_until_the_turn_ends(ctx):
    """Tools, mode, streaming and the token limits are what the running turn
    reads, so the screen says no rather than moving the agent's ground."""
    s = running_turn(ctx)
    s.submit("/settings")
    s.wait_text("Stream replies")
    s.settings_select("Stream replies").key("enter").sync()
    s.wait_text("shapes the request")
    assert "[x] Stream replies" in s.text(), "the setting changed anyway"
    s.key("esc").sync()
    ctx.mock.release()
    s.wait_turn_done()
    # At the prompt the same row answers.
    s.open_settings()
    s.settings_select("Stream replies").key("enter").sync()
    s.wait_text("[ ] Stream replies")


def test_copy_takes_the_reply_the_last_turn_left(ctx):
    """Reading the conversation is not writing to it, so /copy answers while
    the next turn is still running."""
    ctx.scenario("text=first+answer")
    s = ctx.spawn()
    s.submit("say something")
    s.wait_text("first answer")
    s.wait_turn_done()
    ctx.scenario("hold,text=second")
    s.submit("say more")
    s.wait_activity("thinking")
    s.submit("/copy")
    s.wait_text("copied the last response")
    assert s.screen.clipboard == "first answer", repr(s.screen.clipboard)
    ctx.mock.release()
    s.wait_turn_done()


def test_a_command_that_changes_the_turn_waits_for_the_prompt(ctx):
    """/clear would drop the conversation the turn is still writing to, so it
    is refused and handed back to the composer, ready for the next Enter."""
    s = running_turn(ctx)
    s.type("/clear")
    s.key("enter")
    s.wait_text("waits until the turn ends")
    s.wait_for(lambda t: s.composer_text() == "/clear", "the command to stay")
    ctx.mock.release()
    s.wait_turn_done()
    s.key("enter")
    s.wait_gone("go on")


def test_an_unknown_command_says_so_mid_turn(ctx):
    """A line the agent never offers is answered the way the prompt answers
    it, rather than sitting there as if it had run."""
    s = running_turn(ctx)
    s.type("/nope")
    s.key("enter")
    s.wait_text("unknown command: /nope")
    ctx.mock.release()
    s.wait_turn_done()


def test_a_message_submitted_mid_turn_runs_after_the_reply(ctx):
    """A follow-up is queued without interrupting the response in flight."""
    s = running_turn(ctx)
    s.type("and then this")
    s.key("enter")
    s.wait_text("message queued")
    assert s.composer_text() == "", s.composer_lines()
    ctx.mock.release()
    s.wait_turn_done()
    assert len(ctx.mock.requests) == 2, ctx.mock.requests
    messages = ctx.mock.requests[-1]["messages"]
    assert [m["role"] for m in messages] == [
        "system", "user", "assistant", "user"
    ]
    assert messages[-1]["content"] == "and then this"


def test_an_escaped_message_queued_mid_turn_loses_its_escape(ctx):
    """The escape means the same mid-turn as at the prompt: the model gets
    the text after it, not the backslash."""
    s = running_turn(ctx)
    s.paste("/usr/bin/ld: cannot find -lfoo")
    s.sync()
    s.key("enter")
    s.wait_text("message queued")
    ctx.mock.release()
    s.wait_turn_done()
    assert len(ctx.mock.requests) == 2, ctx.mock.requests
    body = ctx.mock.requests[-1]["messages"][-1]["content"]
    assert body == "/usr/bin/ld: cannot find -lfoo", body


def test_a_queued_message_joins_the_turn_after_its_tool(ctx):
    """Tool calls receive their results before queued steering reaches the
    provider, preserving the tool-call sequence on the wire. A note ahead of
    the message says it did not stop the work."""
    s = steered_after_a_tool(ctx, "final_text=steered")
    s.wait_text("steered")
    s.wait_turn_done()

    assert len(ctx.mock.requests) == 2, ctx.mock.requests
    messages = ctx.mock.requests[-1]["messages"]
    roles = [m["role"] for m in messages]
    assert roles == [
        "system", "user", "assistant", "tool", "user", "user"
    ], roles
    assert messages[-2]["content"] == MID_WORK_NOTE, messages[-2]
    assert messages[-1]["content"] == "take a different direction"
    assert "[note to the model: The user sent the next message" in s.text()


def test_a_reply_with_no_text_is_reminded_of_the_message_once(ctx):
    """A reply to a message sent mid-work that only calls tools leaves the
    user unanswered, so the next request says so. It says so once, however
    many rounds stay silent after it."""
    s = steered_after_a_tool(
        ctx, "tool=" + ECHO_AGAIN + ",final_text=answered")
    s.wait_text("answered")
    s.wait_turn_done()

    messages = ctx.mock.requests[-1]["messages"]
    at = [i for i, m in enumerate(messages)
          if m["role"] == "user" and m["content"] == REMINDER_NOTE]
    assert len(at) == 1, messages
    assert messages[at[0] - 1]["role"] == "tool", messages
    # The mock starts its rounds over at each user-role message, so the
    # reminder was followed by one more silent round and no second reminder.
    assert [m["role"] for m in messages[at[0] + 1:]] == [
        "assistant", "tool"
    ], messages


def test_a_reply_with_text_and_a_tool_call_needs_no_reminder(ctx):
    """Text ahead of the tool calls is the reply, so nothing is added."""
    s = steered_after_a_tool(
        ctx, "call_text=on+it,tool=" + ECHO_AGAIN + ",final_text=answered")
    s.wait_text("answered")
    s.wait_turn_done()

    assert len(ctx.mock.requests) == 3, ctx.mock.requests
    said = [m["content"] for m in ctx.mock.requests[-1]["messages"]
            if m["role"] == "user"]
    assert said == [
        "start the work", MID_WORK_NOTE, "take a different direction"
    ], said


def test_a_text_only_answer_continues_while_steps_are_open(ctx):
    """An answer with no tool call would end the turn and strand the work
    the message arrived in the middle of. With steps still open the turn
    goes on once, and a second text-only reply ends it."""
    steps = json.dumps({"items": [
        {"text": "build it", "status": "in_progress"},
        {"text": "test it", "status": "pending"},
        {"text": "read it", "status": "done"},
    ]})
    s = steered_after_a_tool(ctx, "final_text=heard+you",
                             first="todo:" + steps)
    s.wait_text("heard you")
    s.wait_turn_done()

    assert len(ctx.mock.requests) == 3, ctx.mock.requests
    messages = ctx.mock.requests[-1]["messages"]
    assert [m["role"] for m in messages[-3:]] == [
        "user", "assistant", "user"
    ], messages
    assert messages[-1]["content"] == (
        "The user has your reply. Work from before their message is still "
        "open: 2 steps are not done. Continue it now. If their message asked "
        "you to stop, or you need their answer first, say so in one line "
        "instead."), messages[-1]


def test_a_message_after_the_turn_ended_gets_no_note(ctx):
    """The note is for a message that arrived mid-work. One sent at the
    prompt after a mid-work message was answered is an ordinary message."""
    s = steered_after_a_tool(ctx, "final_text=steered")
    s.wait_text("steered")
    s.wait_turn_done()
    ctx.scenario("final_text=third+answer")
    s.submit("and one more thing")
    s.wait_text("third answer")
    s.wait_turn_done()

    said = [m["content"] for m in ctx.mock.requests[-1]["messages"]
            if m["role"] == "user"]
    assert said == [
        "start the work", MID_WORK_NOTE, "take a different direction",
        "and one more thing",
    ], said


def test_a_question_to_the_user_counts_as_the_reply(ctx):
    """A reply that asks through ask_user has no text of its own, but the
    user was answered, so no reminder follows the answer they pick."""
    question = json.dumps({
        "question": "Which direction should the agent take?",
        "options": [{"label": "the first"}, {"label": "the second"}],
    })
    s = steered_after_a_tool(
        ctx, "tool=ask_user:" + question + ",final_text=answered")
    s.wait_status("pick an answer")
    s.key("enter")
    s.wait_text("answered")
    s.wait_turn_done()

    assert len(ctx.mock.requests) == 3, ctx.mock.requests
    said = [m["content"] for m in ctx.mock.requests[-1]["messages"]
            if m["role"] == "user"]
    assert REMINDER_NOTE not in said, said


def test_the_note_ahead_of_a_message_survives_a_session_resume(ctx):
    """A resumed session shows the note where it was and sends it again."""
    first = steered_after_a_tool(ctx, "final_text=steered")
    first.wait_text("steered")
    first.wait_turn_done()
    first.submit("/exit")
    first.wait_exit()

    again = ctx.spawn()
    again.submit("/resume")
    again.wait_status("pick a session")
    again.key("enter")
    again.wait_text("steered")
    assert ("[note to the model: The user sent the next message"
            in again.text()), again.text()

    ctx.scenario("final_text=second+answer")
    again.submit("and now?")
    again.wait_text("second answer")
    again.wait_turn_done()
    said = [m["content"] for m in ctx.mock.requests[-1]["messages"]
            if m["role"] == "user"]
    assert said == [
        "start the work", MID_WORK_NOTE, "take a different direction",
        "and now?",
    ], said


def test_the_note_and_the_message_follow_the_result_to_anthropic(ctx):
    """The messages API takes one user turn after the tool call: the result,
    then the note, then the message."""
    s = steered_after_a_tool(ctx, "final_text=steered", ARQAN_API="anthropic")
    s.wait_text("steered")
    s.wait_turn_done()

    messages = ctx.mock.requests[-1]["messages"]
    assert [m["role"] for m in messages] == [
        "user", "assistant", "user"
    ], messages
    blocks = messages[-1]["content"]
    assert [b["type"] for b in blocks] == [
        "tool_result", "text", "text"
    ], blocks
    assert blocks[1]["text"] == MID_WORK_NOTE, blocks[1]
    assert blocks[2]["text"] == "take a different direction", blocks[2]


def test_escape_cancels_a_queued_message_without_interrupting(ctx):
    """The queued follow-up is independently cancellable while the original
    response keeps streaming."""
    s = running_turn(ctx)
    s.submit("do not send this")
    s.wait_text("message queued")
    s.key("esc")
    s.wait_text("queued message cancelled")
    ctx.mock.release()
    s.wait_turn_done()

    assert len(ctx.mock.requests) == 1, ctx.mock.requests
    assert "[interrupted]" not in s.text(), s.text()


QUEUED_NOTICE = "message queued; Esc cancels it"


def queue_in_held_turn(ctx, spec):
    """A session whose first round is held with a follow-up queued, the
    notice on screen, and the round then let go."""
    ctx.scenario(spec)
    s = ctx.spawn(TMPDIR=str(ctx.work))
    s.submit("go on")
    s.wait_activity("thinking")
    s.submit("and then this")
    s.wait_text(QUEUED_NOTICE)
    ctx.mock.release()
    return s


def test_the_queued_notice_outlasts_a_streamed_reply(ctx):
    """The reply streaming on does not take the notice away: the message is
    still waiting and Esc still cancels it."""
    s = queue_in_held_turn(ctx, "hold,text=" + "+".join(["streamed"] * 60)
                           + ",chunk=4,delay=0.05")
    s.wait_text("streamed")
    assert s.activity_label() == "responding", s.snapshot("streaming")
    assert len(ctx.mock.requests) == 1, ctx.mock.requests
    assert QUEUED_NOTICE in s.text(), s.snapshot("streaming")
    s.wait_turn_done()


def test_the_queued_notice_outlasts_reasoning(ctx):
    """A reasoning trace streaming on does not take the notice away."""
    s = queue_in_held_turn(
        ctx, "hold,reasoning=" + "+".join(["weighing"] * 60)
        + ",chunk=4,delay=0.05,text=done")
    s.wait_activity("reasoning")
    s.wait_text("weighing")
    assert len(ctx.mock.requests) == 1, ctx.mock.requests
    assert QUEUED_NOTICE in s.text(), s.snapshot("reasoning")
    s.wait_turn_done()


def test_the_queued_notice_outlasts_a_tool_result(ctx):
    """A tool result reaching the transcript does not take the notice away
    while the next tool of the round still runs."""
    s = queue_in_held_turn(
        ctx, "hold,tool=bash:" + json.dumps(
            {"command": "echo first-out", "description": "qzx"})
        + ",tool=bash:" + json.dumps(
            {"command": "sleep 3; echo second-out", "description": "qzx"})
        + ",final_text=done")
    s.wait_for(lambda t: t.contains("sleep 3; echo second-out")
               and s.activity_label() == "running bash",
               "the second command running under the first result")
    assert s.screen.find_row("first-out") < s.screen.find_row("sleep 3")
    assert len(ctx.mock.requests) == 1, ctx.mock.requests
    assert QUEUED_NOTICE in s.text(), s.snapshot("second command")
    s.wait_turn_done()


def test_ctrl_c_stops_the_turn_and_keeps_the_typed_text(ctx):
    """A running turn outranks the composer.

    Idle, Ctrl-C clears the line. While the agent works, the same key stops
    the agent and leaves the draft where it was: the interrupt answers the
    louder thing, and clearing the line cannot be undone.
    """
    s = running_turn(ctx)
    s.type("half typed").sync()
    s.key("ctrl-c")
    s.wait_text("[interrupted]")
    s.wait_turn_done()

    assert s.composer_text() == "half typed", s.composer_text()
    assert "done" not in s.text(), s.text()


def test_shift_enter_does_not_interrupt_a_running_turn(ctx):
    """Shift-Enter edits the follow-up draft while the response continues."""
    s = running_turn(ctx)
    s.type("first line").sync()
    s.key("shift-enter").sync()
    s.type("second line").sync()
    ctx.mock.release()
    s.wait_turn_done()

    assert s.composer_body(2) == ["first line", "second line"], \
        s.composer_lines(2)
    assert "[interrupted]" not in s.text(), s.text()
    assert len(ctx.mock.requests) == 1, ctx.mock.requests


def test_a_question_from_the_turn_takes_the_screen_back(ctx):
    """The agent loop is waiting on the answer, so a plan handover closes the
    screen the user left open rather than being refused by it."""
    ctx.scenario("hold,tool=submit_plan:"
                 + json.dumps({"plan": PLAN}))
    s = ctx.spawn()
    s.key("shift-tab")
    s.wait_for(lambda t: s.mode() == "plan", "plan mode")
    s.submit("plan the change")
    s.wait_activity("thinking")
    s.submit("/settings")
    s.wait_text("Verbose tool output")
    ctx.mock.release()
    s.wait_status("continue?")
    assert "Verbose tool output" not in s.text(), s.text()
    assert "Yes, but from a new session" in s.text(), s.text()


def test_a_screen_left_open_survives_the_end_of_the_turn(ctx):
    """The prompt waits behind it rather than reading the keys meant for it,
    so the row under the cursor is still the row being acted on."""
    s = running_turn(ctx)
    s.submit("/settings")
    s.wait_text("Verbose tool output")
    ctx.mock.release()
    s.wait_text("done")                 # the turn ended under the screen
    s.settings_select("Display raw").key("enter").sync()
    s.wait_text("[x] Display raw")
    s.key("esc").sync()
    s.wait_gone("Verbose tool output")
    s.wait_turn_done()
    s.open_settings()
    assert "[x] Display raw" in s.text(), s.text()


def folded_read(ctx):
    """A turn still running, with one folded block already on screen.

    The tool round streams, so the block reaches the screen; the round that
    would end the turn is held until the case releases it.
    """
    body = "\n".join(f"line {i:04d} of output" for i in range(40))
    ctx.write_file("big.txt", body)
    ctx.scenario('tool=read:{"path":"big.txt"},'
                 'hold_final,final_text=done')
    s = ctx.spawn()
    s.submit("read big.txt")
    s.wait_text("\u25be 28 more lines")
    return s


def click_tail(s, needle="\u25be 28 more lines"):
    row = s.screen.find_row(needle) + 1
    s.mouse("down", row, 6)
    return s.mouse("up", row, 6).sync()


def view_rows(s):
    """Rows between the view's title rule and its key hint rule."""
    lines = s.screen.lines()
    top = next(i for i, line in enumerate(lines)
               if line.lstrip().startswith("── ") and "✕" in line)
    bottom = next(i for i, line in enumerate(lines[top + 1:], top + 1)
                  if "esc close" in line)
    return range(top + 1, bottom)


def test_clicking_a_block_tail_mid_turn_opens_a_view_over_it(ctx):
    """The transcript belongs to the turn while it streams, so the block's
    own lines are shown in a view over it rather than folded into it."""
    s = folded_read(ctx)
    click_tail(s)
    # The window opens on the first line the block itself did not show.
    s.wait_text("line 0012 of output")
    rows = view_rows(s)
    assert "line 0012 of output" in s.screen.row_text(rows.start), s.text()
    title = s.screen.row_text(rows.start - 1)
    assert "read output" in title, title
    assert re.search(r"lines 13-\d+ of 40", title), title


def test_the_view_leaves_the_spinner_and_composer_in_place(ctx):
    """The view takes the transcript's rows only. The spinner row under it
    says what Esc does now, and the composer stays where it was."""
    s = folded_read(ctx)
    click_tail(s)
    s.wait_text("line 0012 of output")
    rows = view_rows(s)
    hint = s.screen.find_row("esc to close · ctrl-c to interrupt")
    composer = s.screen.find_row("\u203a ")
    assert rows.stop < hint < composer, s.text()
    s.key("esc").sync()
    s.wait_gone("esc to close")
    assert "esc or ctrl-c to interrupt" in s.text(), s.text()


def test_window_text_is_selectable_and_copyable(ctx):
    """Window body rows use the ordinary screen capture, selection and OSC
    52 clipboard path."""
    s = folded_read(ctx)
    click_tail(s)
    s.wait_text("line 0012 of output")
    row = s.screen.find_row("line 0012 of output") + 1
    col = s.screen.row_text(row - 1).index("line 0012 of output") + 1
    s.mouse("down", row, col)
    s.mouse("drag", row, col + len("line 0012 of output") - 1)
    s.mouse("up", row, col + len("line 0012 of output") - 1).sync()
    assert s.screen.clipboard == "line 0012 of output", repr(s.screen.clipboard)


def test_streaming_does_not_drop_a_window_selection(ctx):
    """Transcript bytes arriving behind the independent window do not move
    or clear a selection in its body."""
    s = folded_read(ctx)
    click_tail(s)
    s.wait_text("line 0012 of output")
    row = s.screen.find_row("line 0012 of output") + 1
    col = s.screen.row_text(row - 1).index("line 0012 of output") + 1
    s.mouse("down", row, col)
    s.mouse("drag", row, col + len("line 0012 of output") - 1).sync()
    assert all(s.screen.attr_at(row - 1, c).reverse
               for c in range(col - 1,
                              col - 1 + len("line 0012 of output")))
    ctx.mock.release()
    s.wait_turn_done()
    assert all(s.screen.attr_at(row - 1, c).reverse
               for c in range(col - 1,
                              col - 1 + len("line 0012 of output")))
    s.mouse("up", row, col + len("line 0012 of output") - 1).sync()
    assert s.screen.clipboard == "line 0012 of output", repr(s.screen.clipboard)


def test_the_window_closes_and_leaves_the_block_folded(ctx):
    """The window is a way of reading the block, not a change to it: the
    turn ends with the transcript exactly as the click found it."""
    s = folded_read(ctx)
    click_tail(s)
    s.wait_text("line 0012 of output")
    s.key("esc").sync()
    s.wait_gone("line 0012 of output")

    ctx.mock.release()
    s.wait_turn_done()
    text = s.text()
    assert "\u25be 28 more lines" in text, text
    assert "\u25b4 show less" not in text, text


def test_the_visible_close_control_closes_the_window(ctx):
    """The title rule has a clickable close control in addition to Esc."""
    s = folded_read(ctx)
    click_tail(s)
    s.wait_text("line 0012 of output")
    row = s.screen.find_row("✕") + 1
    col = s.screen.row_text(row - 1).index("✕") + 1
    s.mouse("down", row, col)
    s.mouse("up", row, col).sync()
    s.wait_gone("line 0012 of output")


def test_pager_keys_move_through_the_view(ctx):
    """j and k move a row, g and G go to the ends, Space and b move a page,
    Ctrl-D moves half a page."""
    s = folded_read(ctx)
    click_tail(s)
    s.wait_text("line 0012 of output")

    def first_row():
        return s.screen.row_text(view_rows(s).start)

    s.key("g").sync()
    assert "line 0000 of output" in first_row(), s.text()
    s.key("j").sync()
    assert "line 0001 of output" in first_row(), s.text()
    s.key("k").sync()
    assert "line 0000 of output" in first_row(), s.text()
    page = len(view_rows(s))
    s.key("space").sync()
    assert f"line {page - 1:04d} of output" in first_row(), s.text()
    s.key("b").sync()
    assert "line 0000 of output" in first_row(), s.text()
    s.key("ctrl-d").sync()
    assert f"line {page // 2:04d} of output" in first_row(), s.text()
    s.key("G").sync()
    assert "line 0039 of output" in s.screen.row_text(view_rows(s)[-1])


def test_typing_closes_the_view_and_reaches_the_composer(ctx):
    """A key the view does not use closes it and is typed into the
    composer, so no keystroke is lost."""
    s = folded_read(ctx)
    click_tail(s)
    s.wait_text("line 0012 of output")
    s.type("hello").sync()
    s.wait_gone("line 0012 of output")
    assert s.composer_text() == "hello", s.text()


def test_the_window_scrolls_through_the_whole_block(ctx):
    """Every folded line is reachable, not just the ones the first page of
    the window happened to hold."""
    s = folded_read(ctx)
    click_tail(s)
    s.wait_text("line 0012 of output")
    for _ in range(28):
        s.key("down")
    s.sync()
    assert "line 0039 of output" in s.text(), s.text()
    # A page stops at its ends rather than wrapping back to the first line.
    s.key("down", "down").sync()
    assert "line 0039 of output" in s.text(), s.text()


def test_the_window_keeps_the_full_tool_result(ctx):
    """A long block still exposes its final output; only the centered
    viewport is clipped, not the text it scrolls over."""
    body = "\n".join(["x"] * 1499 + ["LAST LINE"])
    ctx.write_file("long.txt", body)
    ctx.scenario('tool=read:{"path":"long.txt","limit":2000},'
                 'hold_final,final_text=done')
    s = ctx.spawn()
    s.submit("read long.txt")
    s.wait_text("\u25be 1488 more lines")
    click_tail(s, "\u25be 1488 more lines")
    s.key("end").sync()
    assert "LAST LINE" in s.text(), s.text()


def test_the_window_keeps_the_tool_input_header_line(ctx):
    """A long tool input opens as the complete input, including the first
    command line."""
    command = "printf first\\n\n" + "\n".join(
        f"# input {i:02d}" for i in range(20))
    # TODO: placeholder description; write a real one
    ctx.scenario("tool=bash:" + json.dumps({"command": command, "description": "qzx"})
                 + ",hold_final,final_text=done")
    s = ctx.spawn()
    s.submit("run a long command")
    s.wait_text("\u25be 13 more lines")
    click_tail(s, "\u25be 13 more lines")
    s.key("home").sync()
    assert "printf first" in s.text(), s.text()


def test_the_window_contains_a_shell_command_and_all_its_output(ctx):
    """A direct shell block is one window: its command is at the top and the
    last output line remains reachable at the bottom."""
    ctx.scenario("hold,text=done")
    s = ctx.spawn()
    command = "for i in $(seq 0 39); do printf 'shell %04d\\n' \"$i\"; done"
    s.submit("!" + command)
    s.wait_text("\u25be 28 more lines")
    click_tail(s)
    s.key("home").sync()
    assert command in s.text(), s.text()
    s.key("end").sync()
    assert "shell 0039" in s.text(), s.text()


def test_the_window_reflows_on_a_narrow_terminal(ctx):
    """The view wraps its text to the new width, keeps its title rule and
    close control, and preserves its scroll range after a resize."""
    s = folded_read(ctx)
    click_tail(s)
    s.wait_text("line 0012 of output")
    s.resize(42, 16).sync()
    rows = view_rows(s)
    title = s.screen.row_text(rows.start - 1)
    assert "read output" in title and title.rstrip().endswith("✕"), s.text()
    s.key("end").sync()
    assert "line 0039 of output" in s.text(), s.text()


def test_the_turn_streams_on_under_the_window(ctx):
    """A screen opened mid-turn is driven by the poll that keeps the turn
    alive, so the reply lands behind it."""
    s = folded_read(ctx)
    click_tail(s)
    s.wait_text("line 0012 of output")
    ctx.mock.release()
    s.wait_turn_done()
    s.key("esc").sync()
    assert "done" in s.text(), s.text()


def test_the_window_does_not_flicker_behind_a_streaming_turn(ctx):
    """The window owns the rows it covers. A reply landing behind it neither
    erases nor repaints them, so the two never trade the same cells frame
    after frame."""
    body = "\n".join(f"line {i:04d} of output" for i in range(40))
    ctx.write_file("big.txt", body)
    reply = " ".join(f"w{i:03d}" for i in range(60))
    ctx.scenario('tool=read:{"path":"big.txt"},'
                 f'chunk=1,delay=0.03,final_text={reply}')
    s = ctx.spawn()
    s.submit("read big.txt")
    s.wait_text("\u25be 28 more lines")
    click_tail(s)
    s.wait_text("line 0012 of output")
    # The reply lands in the transcript rows the window covers, so the sample
    # holds the frames the turn kept painting while it was open.
    mark = len(s.raw)
    deadline = time.monotonic() + 2.0
    while time.monotonic() < deadline:
        s.pump(0.05)
    written = s.raw[mark:]
    assert b"\x1b[" in written, "the turn painted no frame at all"
    repaints = written.count(b"line 0012 of output")
    assert repaints == 0, f"the window repainted {repaints} times"

    s.wait_turn_done()
    s.key("esc").sync()
    assert "w059" in s.text(), "the turn was not streaming behind the window"


def test_the_window_outlives_a_turn_that_fails(ctx):
    """A stream that dies behind the window neither disturbs it nor loses
    what it reported: closing shows the error over the block, still folded."""
    body = "\n".join(f"line {i:04d} of output" for i in range(40))
    ctx.write_file("big.txt", body)
    ctx.scenario('tool=read:{"path":"big.txt"},chunk=1,delay=0.05,'
                 'abort_after=2,final_text=one two three four five')
    s = ctx.spawn()
    s.submit("read big.txt")
    s.wait_text("\u25be 28 more lines")
    click_tail(s)
    s.wait_text("line 0012 of output")
    s.wait_turn_done()
    assert "line 0024 of output" in s.text(), s.text()

    s.key("esc").sync()
    text = s.text()
    assert "[provider error:" in text, text
    assert "\u25be 28 more lines" in text, text
    s.type("still alive").sync()
    assert s.composer_text() == "still alive", s.composer_lines()


def test_a_question_the_turn_asks_takes_the_window(ctx):
    """The window is a way of reading, not a keyboard the agent can be stuck
    behind: an approval the next round needs closes it and is asked at once."""
    command = "for i in $(seq 0 39); do printf 'shell %04d\\n' \"$i\"; done"
    # TODO: placeholder description; write a real one
    ctx.scenario("tool=bash:" + json.dumps({"command": command, "description": "qzx"})
                 + ",tool_rounds=2,hold_round=2,final_text=done")
    s = ctx.spawn(ARQAN_PERMISSIONS="ask")
    s.submit("run it")
    s.wait_status("allow bash?")
    s.key("enter")
    s.wait_text("\u25be 28 more lines")
    click_tail(s)
    s.wait_text("shell 0012")

    ctx.mock.release()
    s.wait_status("allow bash?")
    text = s.text()
    assert "Yes and remember" in text, text
    assert "shell 0012" not in text, "the window kept the question's keyboard"
    s.key("enter")
    s.wait_turn_done()
    assert "done" in s.text(), s.text()
