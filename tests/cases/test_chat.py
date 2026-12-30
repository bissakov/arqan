"""Chat mode: talk with the web tools only, and keep versions of the last reply."""

import json

from tests.context import wait_until


def tool_names(request) -> list[str]:
    return [t["function"]["name"] for t in request.get("tools", [])]


def to_chat(s):
    """Shift+Tab steps Build, Plan, then Chat."""
    s.key("shift-tab")
    s.wait_for(lambda t: s.mode() == "plan", "plan mode")
    s.key("shift-tab")
    s.wait_for(lambda t: s.mode() == "chat", "chat mode")
    return s


def turn(ctx, s, prompt, reply):
    ctx.scenario("text=" + reply.replace(" ", "+"))
    s.submit(prompt)
    s.wait_text(reply)
    s.wait_turn_done()


def new_version(ctx, s, reply, shown):
    """Right on the newest version asks for another one."""
    ctx.scenario("text=" + reply.replace(" ", "+"))
    s.key("right")
    s.wait_text(shown)
    s.wait_turn_done()


def session_files(ctx):
    """Session files, oldest first."""
    root = ctx.home / ".local" / "share" / "arqan" / "sessions"
    dirs = [p for p in root.iterdir() if p.is_dir()]
    assert len(dirs) == 1, dirs
    files = [p for p in dirs[0].iterdir() if p.is_file()]
    return sorted(files, key=lambda p: p.stat().st_mtime_ns)


def session_path(ctx):
    files = session_files(ctx)
    assert len(files) == 1, files
    return files[0]


def session_lines(ctx):
    text = session_path(ctx).read_text()
    return [json.loads(line) for line in text.splitlines()]


def web_env(ctx):
    return {
        "ARQAN_TEST_WEB_ALLOW_PRIVATE": "1",
        "ARQAN_TEST_WEB_SEARCH_URL": f"{ctx.mock.origin}/web/search?q=",
        "ARQAN_TEST_WEB_SEARCH_INTERVAL_MS": "0",
    }


# ---- the mode ---------------------------------------------------------------

def test_shift_tab_reaches_chat_and_wraps_to_build(ctx):
    """Chat comes after Plan, and the next Shift+Tab returns to Build."""
    s = ctx.spawn()
    to_chat(s)
    s.wait_text("chat mode: the agent talks and searches the web")
    s.key("shift-tab")
    s.wait_for(lambda t: s.mode() == "build", "build mode")


def test_chat_offers_only_the_web_tools(ctx):
    """The request carries the chat prompt and the two web tools, nothing else."""
    ctx.scenario("text=hello")
    s = ctx.spawn(ARQAN_SYSTEM_PROMPT=None)
    to_chat(s)
    s.submit("hi")
    s.wait_turn_done()
    request = ctx.mock.requests[-1]
    assert sorted(tool_names(request)) == ["internet_search", "page_fetch"], \
        tool_names(request)
    system = request["messages"][0]["content"]
    assert "in a chat with the user" in system, system
    assert "- internet_search:" in system, system
    assert "- Search the web when" in system, system


def test_chat_with_both_web_tools_off_sends_no_tools(ctx):
    """An empty tool list is left out of the request, not sent as []."""
    ctx.scenario("text=hello")
    s = ctx.spawn(ARQAN_SYSTEM_PROMPT=None,
                  ARQAN_DISABLE_TOOLS="internet_search,page_fetch")
    to_chat(s)
    s.submit("hi")
    s.wait_turn_done()
    request = ctx.mock.requests[-1]
    assert "tools" not in request, request.get("tools")
    assert "Available tools" not in request["messages"][0]["content"]


def test_chat_mode_is_remembered(ctx):
    """The mode is a remembered setting, so the next start is in Chat."""
    s = ctx.spawn()
    to_chat(s)
    s.submit("/exit")
    s.wait_exit()
    s = ctx.spawn()
    assert s.mode() == "chat", s.text()


# ---- temperature ------------------------------------------------------------

def test_temperature_is_sent_in_chat_mode_only(ctx):
    """Build mode keeps the provider's default; Chat sends the setting."""
    ctx.scenario("text=ok")
    s = ctx.spawn(ARQAN_TEMPERATURE="0.7")
    s.submit("build question")
    s.wait_turn_done()
    assert "temperature" not in ctx.mock.requests[-1]
    to_chat(s)
    s.submit("chat question")
    s.wait_turn_done()
    assert ctx.mock.requests[-1]["temperature"] == 0.7, ctx.mock.requests[-1]


def test_temperature_unset_is_not_sent(ctx):
    """With no setting, Chat mode sends no temperature either."""
    ctx.scenario("text=ok")
    s = ctx.spawn()
    to_chat(s)
    s.submit("chat question")
    s.wait_turn_done()
    assert "temperature" not in ctx.mock.requests[-1]


def test_temperature_out_of_range_is_dropped(ctx):
    """A value over 2 is reported and dropped, never clamped."""
    ctx.write_project_config("temperature = 2.5\n")
    ctx.scenario("text=ok")
    s = ctx.spawn()
    to_chat(s)
    s.submit("chat question")
    s.wait_turn_done()
    assert "temperature" not in ctx.mock.requests[-1]


def test_project_temperature_is_taken(ctx):
    """A project file may set the temperature: it sends nothing anywhere."""
    ctx.write_project_config("temperature = 1.25\n")
    ctx.scenario("text=ok")
    s = ctx.spawn()
    to_chat(s)
    s.submit("chat question")
    s.wait_turn_done()
    assert ctx.mock.requests[-1]["temperature"] == 1.25, ctx.mock.requests[-1]


# ---- versions ---------------------------------------------------------------

def test_right_makes_another_version(ctx):
    """The new version replaces the old one on screen and in the request."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    new_version(ctx, s, "second story", "< 2/2 >")
    assert "first story" not in s.text(), s.text()
    messages = ctx.mock.requests[-1]["messages"]
    assert messages[-1] == {"role": "user", "content": "tell me a story"}, \
        messages


def test_left_and_right_move_between_versions(ctx):
    """Moving between versions sends nothing to the provider."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    new_version(ctx, s, "second story", "< 2/2 >")
    sent = len(ctx.mock.requests)
    s.key("left")
    s.wait_text("< 1/2 >")
    s.wait_text("first story")
    assert "second story" not in s.text(), s.text()
    s.key("right")
    s.wait_text("< 2/2 >")
    s.wait_text("second story")
    assert len(ctx.mock.requests) == sent, ctx.mock.requests


def test_regen_makes_another_version(ctx):
    """/regen does what Right on the newest version does."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    ctx.scenario("text=second+story")
    s.submit("/regen")
    s.wait_text("< 2/2 >")
    s.wait_turn_done()
    s.wait_text("second story")


def test_the_next_message_sees_the_shown_version(ctx):
    """Only the version on screen goes to the model, and the others drop."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    new_version(ctx, s, "second story", "< 2/2 >")
    s.key("left")
    s.wait_text("< 1/2 >")
    turn(ctx, s, "another", "the end")
    s.wait_gone("< 1/2 >")
    messages = ctx.mock.requests[-1]["messages"]
    assert [m["content"] for m in messages[1:]] == [
        "tell me a story", "first story", "another"
    ], messages
    lines = session_lines(ctx)
    assert not [l for l in lines if str(l.get("type", "")).startswith("version")], \
        lines


def test_arrows_still_move_the_cursor_in_a_draft(ctx):
    """Once the composer holds text, Left and Right edit it."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    sent = len(ctx.mock.requests)
    s.type("ab").sync()
    s.key("left").sync()
    s.type("X").sync()
    s.key("right").sync()
    assert s.composer_text() == "aXb", s.composer_lines()
    assert len(ctx.mock.requests) == sent


def test_left_with_one_version_says_so(ctx):
    """There is nothing before the only version."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    s.key("left")
    s.wait_text("this reply has no other version")


def test_regen_outside_chat_mode_refuses(ctx):
    """Build mode keeps its replies as they are."""
    s = ctx.spawn()
    turn(ctx, s, "tell me a story", "first story")
    sent = len(ctx.mock.requests)
    s.submit("/regen")
    s.wait_text("versions of a reply are made in chat mode")
    assert len(ctx.mock.requests) == sent


def test_build_mode_arrows_do_not_regenerate(ctx):
    """Left and Right on an empty composer do nothing outside Chat mode."""
    s = ctx.spawn()
    turn(ctx, s, "tell me a story", "first story")
    sent = len(ctx.mock.requests)
    s.key("right").sync()
    assert len(ctx.mock.requests) == sent
    assert "< 2/2 >" not in s.text()


def test_regen_refuses_a_reply_that_used_build_tools(ctx):
    """A reply that wrote or ran something cannot be redone in Chat mode."""
    ctx.scenario('tool=read:{"path":"x.txt"},final_text=read+it')
    (ctx.work / "x.txt").write_text("hello\n")
    s = ctx.spawn()
    s.submit("read x.txt")
    s.wait_text("read it")
    s.wait_turn_done()
    to_chat(s)
    sent = len(ctx.mock.requests)
    s.key("right")
    s.wait_text("this reply used tools that chat mode does not offer")
    assert len(ctx.mock.requests) == sent


def test_a_new_version_runs_the_tools_again(ctx):
    """The whole turn is redone, searches included."""
    args = json.dumps({"query": "weather"})
    ctx.scenario(f"tool=internet_search:{args},final_text=sunny")
    s = ctx.spawn(rows=40, **web_env(ctx))
    to_chat(s)
    s.submit("weather?")
    s.wait_text("sunny")
    s.wait_turn_done()
    searches = len(ctx.mock.web_calls)
    assert searches == 1, ctx.mock.web_calls
    ctx.scenario(f"tool=internet_search:{args},final_text=rainy")
    s.key("right")
    s.wait_text("< 2/2 >")
    s.wait_turn_done()
    s.wait_text("rainy")
    assert len(ctx.mock.web_calls) == 2, ctx.mock.web_calls
    s.key("left")
    s.wait_text("< 1/2 >")
    s.wait_text("sunny")


def test_an_interrupted_version_is_kept_and_marked(ctx):
    """Esc keeps what arrived, marked, and Left still reaches the full one."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    ctx.scenario("text=partial+answer\\n\\nmore+words,chunk=3,hold_after=1")
    s.key("right")
    s.wait_text("partial answer")
    s.key("esc")
    s.wait_text("< 2/2 interrupted >")
    s.wait_turn_done()
    ctx.mock.release()
    assert "partial answer" in s.text(), s.text()
    s.key("left")
    s.wait_text("< 1/2 >")
    s.wait_text("first story")


def test_versions_survive_a_resume(ctx):
    """Replaying the file rebuilds every version and the one on screen."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    new_version(ctx, s, "second story", "< 2/2 >")
    s.key("left")
    s.wait_text("< 1/2 >")
    wait_until(lambda: session_lines(ctx)[-1].get("type") == "version_show",
               "the switch to be saved")
    s.submit("/exit")
    s.wait_exit()

    s = ctx.spawn()
    s.submit("/resume")
    s.wait_status("pick a session")
    s.key("enter")
    s.wait_text("< 1/2 >")
    s.wait_text("first story")
    assert "second story" not in s.text(), s.text()
    s.key("right")
    s.wait_text("< 2/2 >")
    s.wait_text("second story")
    ctx.scenario("text=the+end")
    s.submit("another")
    s.wait_turn_done()
    messages = ctx.mock.requests[-1]["messages"]
    assert [m["content"] for m in messages[1:]] == [
        "tell me a story", "second story", "another"
    ], messages


def test_a_switch_appends_one_line(ctx):
    """Showing another version adds a line; the file is not rewritten."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    new_version(ctx, s, "second story", "< 2/2 >")
    path = session_path(ctx)
    before = path.read_text()
    inode = path.stat().st_ino
    assert json.loads(before.splitlines()[-1]) == {"type": "version_end"}, before
    s.key("left")
    s.wait_text("< 1/2 >")
    wait_until(lambda: len(path.read_text()) > len(before), "the switch line")
    after = path.read_text()
    assert after.startswith(before), after
    assert after[len(before):] == '{"type":"version_show","index":0}\n', after
    assert path.stat().st_ino == inode


def test_a_regen_cut_off_by_a_crash_resumes_interrupted(ctx):
    """A version whose end never reached the file comes back marked."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    s.submit("/exit")
    s.wait_exit()
    with session_path(ctx).open("a") as f:
        f.write('{"type":"version_new","at":2}\n')
        f.write('{"role":"assistant","content":"half a sto"}\n')

    s = ctx.spawn()
    s.submit("/resume")
    s.wait_status("pick a session")
    s.key("enter")
    s.wait_text("< 2/2 interrupted >")
    s.wait_text("half a sto")
    assert s.mode() == "chat", s.text()
    s.key("left")
    s.wait_text("< 1/2 >")
    s.wait_text("first story")


def test_a_broken_version_line_keeps_the_conversation(ctx):
    """A version line that does not fit is skipped, not fatal."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    s.submit("/exit")
    s.wait_exit()
    with session_path(ctx).open("a") as f:
        f.write('{"type":"version_new","at":99}\n')
        f.write('{"type":"version_show","index":7}\n')
        f.write('{"type":"version_end"}\n')
        f.write('{"type":"version_cut","at":"x"}\n')

    s = ctx.spawn()
    s.submit("/resume")
    s.wait_status("pick a session")
    s.key("enter")
    s.wait_text("first story")
    assert "< 1/" not in s.text(), s.text()


def test_an_interrupted_first_reply_keeps_its_text(ctx):
    """In Chat mode, Esc keeps what arrived, and it becomes version 1."""
    s = ctx.spawn()
    to_chat(s)
    ctx.scenario("text=partial+answer\\n\\nmore+words,chunk=3,hold_after=1")
    s.submit("tell me a story")
    s.wait_text("partial answer")
    s.key("esc")
    s.wait_turn_done()
    ctx.mock.release()
    new_version(ctx, s, "whole story", "< 2/2 >")
    messages = ctx.mock.requests[-1]["messages"]
    assert messages[-1] == {"role": "user", "content": "tell me a story"}, \
        messages
    s.key("left")
    s.wait_text("< 1/2 interrupted >")
    s.wait_text("partial answer")


def cut_first_reply(ctx, s):
    ctx.scenario("text=partial+answer\\n\\nmore+words,chunk=3,hold_after=1")
    s.submit("tell me a story")
    s.wait_text("partial answer")
    s.key("esc")
    s.wait_turn_done()
    ctx.mock.release()


def resume_newest(ctx):
    s = ctx.spawn()
    s.submit("/resume")
    s.wait_status("pick a session")
    s.key("enter")
    return s


def test_a_cut_reply_stays_marked_after_resume(ctx):
    """The mark is saved with the reply, not only kept in memory."""
    s = ctx.spawn()
    to_chat(s)
    cut_first_reply(ctx, s)
    s.submit("/exit")
    s.wait_exit()
    assert session_lines(ctx)[-1] == {"type": "version_cut", "at": 2}

    s = resume_newest(ctx)
    s.wait_text("partial answer")
    new_version(ctx, s, "whole story", "< 2/2 >")
    s.key("left")
    s.wait_text("< 1/2 interrupted >")


def test_fork_keeps_the_cut_mark(ctx):
    """A rewritten file carries the mark of a reply with no other version."""
    s = ctx.spawn()
    to_chat(s)
    cut_first_reply(ctx, s)
    s.submit("/fork")
    s.wait_text("forked:")
    s.submit("/exit")
    s.wait_exit()
    copy = session_files(ctx)[-1].read_text()
    assert '{"type":"version_cut","at":2}' in copy, copy

    s = resume_newest(ctx)
    s.wait_text("partial answer")
    new_version(ctx, s, "whole story", "< 2/2 >")
    s.key("left")
    s.wait_text("< 1/2 interrupted >")


def test_the_cut_mark_belongs_to_its_reply(ctx):
    """After a cut reply, the next whole reply is not marked."""
    s = ctx.spawn()
    to_chat(s)
    cut_first_reply(ctx, s)
    turn(ctx, s, "try again", "whole story")
    new_version(ctx, s, "another story", "< 2/2 >")
    s.key("left")
    s.wait_text("< 1/2 >")
    assert "interrupted >" not in s.text(), s.text()


def test_the_message_after_a_cut_reply_says_the_turn_was_stopped(ctx):
    """Chat mode keeps the part of a reply that arrived. The note comes
    after that part and ahead of the next message."""
    s = ctx.spawn()
    to_chat(s)
    cut_first_reply(ctx, s)
    turn(ctx, s, "try again", "whole story")
    messages = ctx.mock.requests[-1]["messages"]
    assert [m["role"] for m in messages] == [
        "system", "user", "assistant", "user", "user"
    ], messages
    assert messages[2]["content"].startswith("partial answer"), messages[2]
    assert messages[3]["content"] == (
        "The user stopped your last turn with Esc or Ctrl-C before it "
        "finished. Do not resume that work unless the user's next message "
        "asks for it."), messages[3]
    assert messages[4]["content"] == "try again", messages[4]


def test_a_message_queued_during_a_new_version_follows_it(ctx):
    """The queued message waits for the version, then drops the others."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    ctx.scenario("hold,text=second+story")
    s.key("right")
    s.wait_activity("thinking")
    s.submit("and then this")
    s.wait_text("message queued")
    ctx.mock.release()
    s.wait_for(lambda t: len(ctx.mock.requests) == 3, "the queued turn")
    s.wait_turn_done()
    messages = ctx.mock.requests[-1]["messages"]
    assert [m["content"] for m in messages[1:]] == [
        "tell me a story", "second story", "and then this"
    ], messages
    assert "< 2/2 >" not in s.text(), s.text()


def test_left_before_any_reply_says_nothing(ctx):
    """With no reply yet, Left on an empty composer does nothing."""
    s = ctx.spawn()
    to_chat(s)
    s.key("left").sync()
    assert "no other version" not in s.text(), s.text()
    assert not ctx.mock.requests


def test_anthropic_keeps_tools_for_a_history_with_calls(ctx):
    """Anthropic rejects tool blocks in a request that defines no tools."""
    ctx.scenario('tool=read:{"path":"x.txt"},final_text=read+it')
    (ctx.work / "x.txt").write_text("hello\n")
    s = ctx.spawn(ARQAN_API="anthropic",
                  ARQAN_DISABLE_TOOLS="internet_search,page_fetch")
    s.submit("read x.txt")
    s.wait_text("read it")
    s.wait_turn_done()
    to_chat(s)
    ctx.scenario("text=ok")
    s.submit("thanks")
    s.wait_turn_done()
    assert ctx.mock.requests[-1].get("tools") == [], ctx.mock.requests[-1]


def test_a_shell_command_keeps_only_the_shown_version(ctx):
    """A ! command is a new message: the other versions are dropped."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    new_version(ctx, s, "second story", "< 2/2 >")
    s.submit("!echo hi")
    s.wait_gone("< 2/2 >")
    lines = session_lines(ctx)
    assert not [l for l in lines
                if str(l.get("type", "")).startswith("version")], lines
    assert "first story" not in session_path(ctx).read_text()


def test_fork_keeps_the_versions(ctx):
    """The copy holds every version and which one is shown."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    new_version(ctx, s, "second story", "< 2/2 >")
    s.key("left")
    s.wait_text("< 1/2 >")
    s.submit("/fork")
    s.wait_text("forked:")
    s.submit("/exit")
    s.wait_exit()
    copy = [json.loads(l) for l in session_files(ctx)[-1].read_text().splitlines()]
    assert copy[-1] == {"type": "version_show", "index": 0}, copy

    s = resume_newest(ctx)
    s.wait_text("< 1/2 >")
    s.wait_text("first story")
    s.key("right")
    s.wait_text("< 2/2 >")
    s.wait_text("second story")


def test_a_tool_chat_mode_lacks_is_refused(ctx):
    """A call to a tool outside Chat mode gets an error result."""
    ctx.scenario('tool=read:{"path":"x.txt"},final_text=ok')
    s = ctx.spawn()
    to_chat(s)
    s.submit("read x.txt")
    s.wait_turn_done()
    tools = [m for m in ctx.mock.requests[-1]["messages"]
             if m["role"] == "tool"]
    assert tools and "read is not available in chat mode" in \
        tools[0]["content"], tools


def test_project_chat_prompt_is_used(ctx):
    """.arqan/CHAT.md replaces the built-in chat prompt."""
    ctx.write_file(".arqan/CHAT.md", "CHAT PROMPT {tools}")
    ctx.scenario("text=ok")
    s = ctx.spawn(ARQAN_SYSTEM_PROMPT=None)
    to_chat(s)
    s.submit("hi")
    s.wait_turn_done()
    system = ctx.mock.requests[-1]["messages"][0]["content"]
    assert system.startswith("CHAT PROMPT"), system
    assert "- page_fetch:" in system, system


def test_settings_mode_row_steps_both_ways(ctx):
    """Space steps forward and Left steps back through the three modes."""
    s = ctx.spawn()
    s.settings_act("Mode")
    s.wait_for(lambda t: s.mode() == "plan", "plan mode")
    s.key("space").sync()
    s.wait_for(lambda t: s.mode() == "chat", "chat mode")
    assert s.settings_option("Mode") == "Chat", s.text()
    s.key("right").sync()
    s.wait_for(lambda t: s.mode() == "build", "build mode")
    s.key("left").sync()
    s.wait_for(lambda t: s.mode() == "chat", "chat mode again")


def test_temperature_is_not_sent_with_reasoning_on(ctx):
    """Reasoning models reject a temperature, so a level turns it off."""
    from .test_reasoning_level import EFFORTS, model_with

    ctx.config_file().parent.mkdir(parents=True, exist_ok=True)
    with ctx.config_file().open("a") as f:
        f.write("temperature = 0.7\n")
    s = model_with(ctx, EFFORTS)
    s.submit("/mode")
    s.wait_text("plan mode: read-only")
    s.submit("/mode")
    s.wait_text("chat mode: the agent talks")
    ctx.scenario("text=ok")
    s.submit("with reasoning")
    s.wait_turn_done()
    assert "temperature" not in ctx.mock.requests[-1]
    assert ctx.mock.requests[-1]["reasoning_effort"] == "high"
    s.key("alt-t")
    s.wait_text("reasoning effort: off")
    s.submit("without reasoning")
    s.wait_turn_done()
    assert ctx.mock.requests[-1]["temperature"] == 0.7, ctx.mock.requests[-1]


def test_anthropic_gets_the_temperature(ctx):
    """The Anthropic request carries the same field."""
    ctx.scenario("text=ok")
    s = ctx.spawn(ARQAN_API="anthropic", ARQAN_TEMPERATURE="1.5")
    to_chat(s)
    s.submit("hi")
    s.wait_turn_done()
    request = ctx.mock.requests[-1]
    assert request["temperature"] == 1.5, request
    assert sorted(t["name"] for t in request["tools"]) == [
        "internet_search", "page_fetch"
    ], request["tools"]


# ---- the prompt and compaction ----------------------------------------------

def test_chat_leaves_out_agents_md(ctx):
    """Project rules apply to the work in Build mode, not to a chat."""
    ctx.write_file("AGENTS.md", "RUN THE TESTS\n")
    ctx.scenario("text=ok")
    s = ctx.spawn(ARQAN_SYSTEM_PROMPT=None)
    s.submit("build question")
    s.wait_turn_done()
    assert "RUN THE TESTS" in ctx.mock.requests[-1]["messages"][0]["content"]
    to_chat(s)
    s.submit("chat question")
    s.wait_turn_done()
    system = ctx.mock.requests[-1]["messages"][0]["content"]
    assert "RUN THE TESTS" not in system, system
    assert "project_instructions" not in system, system


def test_chat_compaction_summarizes_the_story(ctx):
    """Chat mode asks for a story summary and continues the chat from it."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "the knight enters the cave", "a dragon wakes")
    ctx.scenario("text=The+knight+faces+a+dragon.")
    s.submit("/compact")
    s.wait_text("compacted: a new session continues")

    messages = ctx.mock.requests[-1]["messages"]
    system = messages[0]["content"]
    assert "You summarize a chat" in system, system
    assert "## Goal" not in system, system
    assert messages[-1] == {"role": "user",
                            "content": "Summarize the chat above."}, messages

    ctx.scenario("text=it+roars")
    s.submit("I draw my sword")
    s.wait_turn_done()
    checkpoint = ctx.mock.requests[-1]["messages"][1]["content"]
    assert checkpoint.startswith("# Context checkpoint"), checkpoint
    assert "Continue the chat from it." in checkpoint, checkpoint
    assert "The knight faces a dragon." in checkpoint, checkpoint
    assert "User requests" not in checkpoint, checkpoint
    assert "Continue the work" not in checkpoint, checkpoint


# ---- /edit ------------------------------------------------------------------

def edit_session(ctx, action):
    from .test_editor import editors, log_path

    bin_dir = editors(ctx, "vim")
    path = f"{bin_dir}:/usr/bin:/bin"
    s = ctx.spawn(PATH=path, EDITOR=str(bin_dir / "vim"),
                  FAKE_EDITOR_LOG=str(log_path(ctx)),
                  FAKE_EDITOR_ACTION=action)
    to_chat(s)
    return s


def editor_runs(ctx):
    from .test_editor import runs

    return runs(ctx)


def test_edit_replaces_the_last_reply(ctx):
    """The editor gets the reply; the saved text is shown, sent and kept."""
    s = edit_session(ctx, "write:a better story")
    turn(ctx, s, "tell me a story", "first story")
    s.submit("/edit")
    s.wait_text("a better story")
    assert "first story" not in s.text(), s.text()
    assert editor_runs(ctx)[-1]["before"] == "first story", editor_runs(ctx)
    assert session_lines(ctx)[-1] == {
        "type": "reply_edit", "index": 2, "content": "a better story"
    }

    turn(ctx, s, "go on", "the end")
    messages = ctx.mock.requests[-1]["messages"]
    assert [m["content"] for m in messages[1:]] == [
        "tell me a story", "a better story", "go on"
    ], messages


def test_an_edit_survives_a_resume(ctx):
    """Replaying the file applies the edit."""
    s = edit_session(ctx, "write:a better story")
    turn(ctx, s, "tell me a story", "first story")
    s.submit("/edit")
    s.wait_text("a better story")
    s.submit("/exit")
    s.wait_exit()

    s = ctx.spawn()
    s.submit("/resume")
    s.wait_status("pick a session")
    s.key("enter")
    s.wait_text("a better story")
    assert "first story" not in s.text(), s.text()


def test_an_edit_stays_with_its_version(ctx):
    """Switching away and back keeps the edited text, also after a resume."""
    s = edit_session(ctx, "write:a better second")
    turn(ctx, s, "tell me a story", "first story")
    new_version(ctx, s, "second story", "< 2/2 >")
    s.submit("/edit")
    s.wait_text("a better second")
    s.key("left")
    s.wait_text("first story")
    s.key("right")
    s.wait_text("a better second")
    assert "second story" not in s.text(), s.text()
    s.submit("/exit")
    s.wait_exit()

    s = ctx.spawn()
    s.submit("/resume")
    s.wait_status("pick a session")
    s.key("enter")
    s.wait_text("a better second")
    s.key("left")
    s.wait_text("first story")
    s.key("right")
    s.wait_text("a better second")


def test_an_empty_edit_keeps_the_reply(ctx):
    """Saving an empty file changes nothing."""
    s = edit_session(ctx, "write:")
    turn(ctx, s, "tell me a story", "first story")
    s.submit("/edit")
    s.wait_text("a reply cannot be empty")
    assert "first story" in s.text(), s.text()
    assert session_lines(ctx)[-1].get("type") != "reply_edit"


def test_edit_with_no_reply_says_so(ctx):
    """Nothing opens before the model has answered."""
    s = edit_session(ctx, "write:x")
    s.submit("/edit")
    s.wait_text("there is no reply to edit")
    assert not editor_runs(ctx)


def test_edit_in_build_mode_leaves_the_tool_calls(ctx):
    """Only the final text changes; the call and its result stay."""
    from .test_editor import editors, log_path

    bin_dir = editors(ctx, "vim")
    (ctx.work / "x.txt").write_text("hello\n")
    ctx.scenario('tool=read:{"path":"x.txt"},final_text=read+it')
    s = ctx.spawn(PATH=f"{bin_dir}:/usr/bin:/bin", EDITOR=str(bin_dir / "vim"),
                  FAKE_EDITOR_LOG=str(log_path(ctx)),
                  FAKE_EDITOR_ACTION="write:read it, edited")
    s.submit("read x.txt")
    s.wait_text("read it")
    s.wait_turn_done()
    s.submit("/edit")
    s.wait_text("read it, edited")
    assert "hello" in s.text(), s.text()
    lines = session_lines(ctx)
    assert lines[-1] == {
        "type": "reply_edit", "index": 5, "content": "read it, edited"
    }, lines
    assert lines[3]["name"] == "read" and lines[4]["content"] == "hello\n", \
        lines
    assert lines[5]["content"] == "read it", lines


def test_a_bad_reply_edit_line_is_skipped(ctx):
    """An edit that names no reply, or an empty one, does not apply."""
    s = ctx.spawn()
    to_chat(s)
    turn(ctx, s, "tell me a story", "first story")
    s.submit("/exit")
    s.wait_exit()
    with session_path(ctx).open("a") as f:
        f.write('{"type":"reply_edit","index":1,"content":"not a reply"}\n')
        f.write('{"type":"reply_edit","index":2,"content":"  "}\n')
        f.write('{"type":"reply_edit","index":9,"content":"gone"}\n')

    s = ctx.spawn()
    s.submit("/resume")
    s.wait_status("pick a session")
    s.key("enter")
    s.wait_text("first story")
    assert "not a reply" not in s.text(), s.text()
    assert "tell me a story" in s.text(), s.text()


def test_a_project_starts_in_its_mode(ctx):
    """A directory set to Chat mode starts in it after Build was used elsewhere."""
    ctx.write_file(".arqan/config.toml", 'mode = "chat"\n')
    state = ctx.home / ".local" / "state" / "arqan" / "state.toml"
    state.parent.mkdir(parents=True, exist_ok=True)
    state.write_text('mode = "build"\n')
    s = ctx.spawn()
    assert s.mode() == "chat", s.text()


def test_switching_in_a_project_with_a_mode_is_not_remembered(ctx):
    """Shift+Tab in a character directory leaves other directories alone."""
    ctx.write_file(".arqan/config.toml", 'mode = "chat"\n')
    state = ctx.home / ".local" / "state" / "arqan" / "state.toml"
    s = ctx.spawn()
    assert s.mode() == "chat", s.text()
    s.key("shift-tab")
    s.wait_for(lambda t: s.mode() == "build", "build mode")
    s.submit("/exit")
    s.wait_exit()
    assert not state.exists() or "mode" not in state.read_text(), \
        state.read_text()


def test_a_failed_edit_keeps_the_reply(ctx):
    """An editor that exits non-zero leaves the reply as it was."""
    s = edit_session(ctx, "fail")
    turn(ctx, s, "tell me a story", "first story")
    s.submit("/edit")
    s.wait_text("the reply is unchanged")
    assert "status 1" in s.text(), s.text()
    assert "thrown away" not in s.text(), s.text()
    assert session_lines(ctx)[-1].get("type") != "reply_edit"
