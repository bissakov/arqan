"""The task tool: a read-only subagent that runs in a worker process.

A task call starts a nested agent with its own conversation in a child
process and answers at once with an id. The delegate only reads, searches
and fetches, and the parent goes on working while it runs; a later
task(id=N) collects the written report.

The parent turn and the subagent are told apart by the model each request
names: `subagent_model = small` with a `small_model` of `mock:<scenario>`
gives the delegate a scenario of its own, so one case drives both sides.
"""

import json
import re
import signal
import time
from pathlib import Path

READ_ONLY = ["bash", "internet_search", "page_fetch", "read"]

# Long enough that a loaded machine still finishes the delegate's rounds,
# short enough that a case which never finishes fails rather than hangs.
WAIT = 30000


def a_small_tree(ctx):
    ctx.write_file("src/one.c", "int alpha(void);\n")
    ctx.write_file("notes.txt", "alpha is a letter\n")


def spawn(ctx, sub="text=the+cat+is+in+src/one.c", tasks=None, **env):
    """A session whose small model is the subagent, on its own scenario.

    `tasks` is how many run at once; the default of the setting is one, so a
    case that wants two in flight has to say so.
    """
    env.setdefault("ARQAN_SUBAGENT_MODEL", "small")
    env.setdefault("ARQAN_SMALL_MODEL", f"mock:{sub}")
    # Naming the session would go to the small model too, and its request is
    # not the one under test.
    env.setdefault("ARQAN_AUTO_TITLE", "false")
    if tasks is not None:
        env.setdefault("ARQAN_SUBAGENT_TASKS", str(tasks))
    return ctx.spawn(**env)


def delegate(ctx, prompt="find the cat", label="cats", **args):
    """The parent turn: one task call, then a final answer."""
    call = dict(args)
    if prompt is not None:
        call["prompt"] = prompt
    if label is not None:
        call["label"] = label
    return f"tool=task:{json.dumps(call)},final_text=done"


def collect(ctx, prompt="find the cat", label="cats", wait_ms=WAIT):
    """Start a task and collect it in the same turn, which is what a caller
    with nothing else to do would write."""
    start = {"prompt": prompt, "label": label}
    poll = {"id": 1, "wait_ms": wait_ms}
    return (f"tool=task:{json.dumps(start)}"
            f",tool=task:{json.dumps(poll)},final_text=done")


def sub_requests(ctx):
    """Requests the subagent made, which are the ones on the small model."""
    return [r for r in ctx.mock.requests
            if str(r.get("model", "")).startswith("mock:")]


def parent_requests(ctx):
    return [r for r in ctx.mock.requests
            if not str(r.get("model", "")).startswith("mock:")]


def tool_names(request):
    tools = request.get("tools") or []
    names = [t.get("function", {}).get("name") or t.get("name") for t in tools]
    return sorted(n for n in names if n)


def task_description(request):
    for t in request.get("tools") or []:
        fn = t.get("function", t)
        if fn.get("name") == "task":
            return fn.get("description", "")
    return ""


def parent_results(ctx):
    """Tool results the parent read, which excludes the delegate's own."""
    out = []
    for req in parent_requests(ctx):
        for m in req.get("messages", []):
            if m.get("role") == "tool":
                out.append(m.get("content", ""))
                continue
            content = m.get("content")
            if not isinstance(content, list):
                continue
            for block in content:
                if block.get("type") == "tool_result":
                    out.append(block.get("content", ""))
    return out


def last_result(ctx):
    return parent_results(ctx)[-1]


# ---- the delegation itself ------------------------------------------------


def test_a_task_call_reports_back_as_the_tool_result(ctx):
    """The subagent answers, and its answer is what the parent reads."""
    a_small_tree(ctx)
    ctx.scenario(collect(ctx))
    s = spawn(ctx)
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    assert sub_requests(ctx), [r.get("model") for r in ctx.mock.requests]
    assert "the cat is in src/one.c" in last_result(ctx), last_result(ctx)


def test_the_task_becomes_the_subagents_first_user_message(ctx):
    """The delegate is seeded with its own prompt and the task, and nothing
    of the parent's conversation."""
    ctx.scenario(delegate(ctx, prompt="count the vowels"))
    s = spawn(ctx)
    s.submit("delegate it")
    s.wait_turn_done()

    first = sub_requests(ctx)[0]["messages"]
    assert [m["role"] for m in first] == ["system", "user"], first
    assert first[1]["content"] == "count the vowels", first
    assert "delegate it" not in json.dumps(first), first


def test_the_transcript_keeps_one_call_and_one_result(ctx):
    """Nothing of the nested loop reaches the screen: the sub rounds are not
    a transcript, they are one tool call that took a while."""
    a_small_tree(ctx)
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub='tool=read:{"path":"notes.txt"},final_text=one+hit')
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()
    ctx.check_screen(s)


# ---- the audience ---------------------------------------------------------


def test_the_subagent_is_offered_the_read_only_tools_only(ctx):
    """No bash, no patch, no write, and no task: a delegate cannot change
    the repository, and cannot delegate again."""
    ctx.scenario(delegate(ctx))
    s = spawn(ctx)
    s.submit("delegate it")
    s.wait_turn_done()

    names = tool_names(sub_requests(ctx)[0])
    assert names == READ_ONLY, names


def test_the_task_and_read_descriptions_match_what_the_delegate_can_do(ctx):
    """The delegate runs read-only commands and gets no images, and both
    the parent's task description and the delegate's read say so."""
    ctx.scenario(delegate(ctx))
    s = spawn(ctx)
    s.submit("delegate it")
    s.wait_turn_done()

    task = task_description(parent_requests(ctx)[0])
    assert "can run only read-only commands" in task, task
    assert "cannot run commands" not in task, task

    sub = sub_requests(ctx)[0]
    reads = [t.get("function", t) for t in sub["tools"]
             if t.get("function", t).get("name") == "read"]
    assert len(reads) == 1, sub["tools"]
    assert "image" not in reads[0]["description"].lower(), reads[0]
    system = sub["messages"][0]["content"]
    listed = next(line for line in system.splitlines()
                  if line.startswith("- read: "))
    assert "image" not in listed.lower(), listed


def test_the_delegate_gets_web_guidance_but_no_task_line(ctx):
    """The delegate cannot delegate, so only the parent hears about task."""
    ctx.scenario(delegate(ctx))
    s = spawn(ctx)
    s.submit("delegate it")
    s.wait_turn_done()

    system = sub_requests(ctx)[0]["messages"][0]["content"]
    assert "- Before searching the web, look on disk: " in system, system
    assert "- To read the top results of a search, set read on" in system, system
    assert "- To answer a question from a page, give page_fetch" in system, system
    assert "pages to task\n" not in system, system
    assert system.index("Guidelines:\n") < system.index("- Before searching"), system


def test_the_parent_still_carries_its_own_tools(ctx):
    """The audience narrows the sub request, not the one that made it."""
    ctx.scenario(delegate(ctx))
    s = spawn(ctx)
    s.submit("delegate it")
    s.wait_turn_done()

    names = tool_names(parent_requests(ctx)[0])
    assert "task" in names, names
    assert "bash" in names and "write" in names, names


def test_a_disabled_tool_is_gone_from_the_subagent_too(ctx):
    """One registry: what /tools and disable_tools turn off is off for the
    delegate as well, not merely hidden from the parent."""
    ctx.scenario(delegate(ctx))
    s = spawn(ctx, args=["--disable-tools", "page_fetch"])
    s.submit("delegate it")
    s.wait_turn_done()

    names = tool_names(sub_requests(ctx)[0])
    assert "page_fetch" not in names, names
    assert "read" in names, names


def test_the_subagent_runs_read_only_shell_commands_only(ctx):
    """A pipeline of reading programs runs in the worker; anything that could
    write is refused there, without a question the delegate cannot ask.
    NOTE: the scenario is the model name, which is capped at 128 bytes."""
    a_small_tree(ctx)
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub='tool=bash:{"command":"grep -c alpha notes.txt","description":"x"},'
                       'tool=bash:{"command":"touch s","description":"x"}',
              ARQAN_PERMISSIONS="ask")
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    results = [m["content"] for r in sub_requests(ctx)
               for m in r.get("messages", []) if m.get("role") == "tool"]
    assert any(r.startswith("1\n") for r in results), results
    assert any("bash for a subagent runs read-only commands only" in r
               for r in results), results
    assert not (ctx.work / "s").exists()


def test_the_subagent_cannot_start_a_background_job(ctx):
    """A subagent has no job tool, so a job it started could not be followed."""
    a_small_tree(ctx)
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub='tool=bash:{"command":"ls","description":"x",'
                       '"background":true}')
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    results = [m["content"] for r in sub_requests(ctx)
               for m in r.get("messages", []) if m.get("role") == "tool"]
    assert any("background is unavailable to a subagent" in r
               for r in results), results


def test_the_subagent_keeps_the_sandbox_in_free_mode(ctx):
    """Free drops the sandbox for the parent only: the delegate is read-only
    by contract, and the sandbox is what holds it to that."""
    lsm = Path("/sys/kernel/security/lsm")
    if not (lsm.exists() and "landlock" in lsm.read_text()):
        return
    ctx.write_file("big.txt", "".join(f"line {i:08d} {'x' * 40}\n"
                                      for i in range(4000)))
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub='tool=bash:{"command":"sort -S 1K -T . big.txt",'
                       '"description":"x"}',
              ARQAN_PERMISSIONS="free")
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    results = [m["content"] for r in sub_requests(ctx)
               for m in r.get("messages", []) if m.get("role") == "tool"]
    assert any("Permission denied" in r for r in results), results


def test_plan_mode_keeps_the_task_tool_and_the_same_audience(ctx):
    """Plan mode reads the repository, so delegating a read is still allowed
    and the delegate's own tools do not change."""
    ctx.scenario(delegate(ctx))
    s = spawn(ctx, ARQAN_MODE="plan")
    s.submit("delegate it")
    s.wait_turn_done()

    assert "task" in tool_names(parent_requests(ctx)[0]), \
        tool_names(parent_requests(ctx)[0])
    assert tool_names(sub_requests(ctx)[0]) == READ_ONLY, \
        tool_names(sub_requests(ctx)[0])


def test_the_setting_off_puts_no_task_in_the_schemas(ctx):
    """A session that disabled subagents pays none of the schema bytes."""
    ctx.scenario("text=fine")
    s = ctx.spawn(ARQAN_SUBAGENTS="false")
    s.submit("say something")
    s.wait_turn_done()

    assert "task" not in tool_names(ctx.mock.requests[-1]), \
        tool_names(ctx.mock.requests[-1])


# ---- running in the background --------------------------------------------


def test_a_start_answers_before_the_delegate_has_finished(ctx):
    """The reason this design exists: the call comes back with an id while
    the delegate is still on its first round, so the parent turn is free."""
    a_small_tree(ctx)
    ctx.scenario(delegate(ctx))
    s = spawn(ctx, sub="hold=1,text=too+slow")
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    started = parent_results(ctx)[0]
    assert "Task 1" in started, started
    assert "background" in started, started
    assert "task(id=1)" in started, started
    assert "too slow" not in started, started
    ctx.mock.release()


def test_the_parent_runs_another_tool_while_the_delegate_works(ctx):
    """Delegating no longer blocks the turn: the parent's own tool result
    lands while the delegate's round is still held open."""
    a_small_tree(ctx)
    ctx.scenario(
        'tool=task:{"prompt":"find the cat","label":"cats"}'
        ',tool=read:{"path":"notes.txt"},final_text=done'
    )
    s = spawn(ctx, sub="hold=1,text=too+slow")
    s.submit("delegate it")
    s.wait_for(lambda _: len(parent_results(ctx)) >= 2,
               "the parent's own tool result")

    assert "alpha is a letter" in parent_results(ctx)[1], parent_results(ctx)
    ctx.mock.release()
    s.wait_turn_done()


def test_a_poll_before_it_finishes_answers_with_progress(ctx):
    """Progress, not a report: what it has run so far and how to collect."""
    a_small_tree(ctx)
    ctx.scenario(
        'tool=task:{"prompt":"find the cat","label":"cats"}'
        ',tool=task:{"id":1},final_text=done'
    )
    s = spawn(ctx, sub="hold=1,text=the+cat+is+in+src/one.c")
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    progress = parent_results(ctx)[1]
    assert "running" in progress, progress
    assert "task(id=1)" in progress, progress
    assert "the cat is in src/one.c" not in progress, progress
    ctx.mock.release()


def test_a_task_wait_stops_at_the_round_limit(ctx):
    """A wait for the report shares the round limit with every other wait in
    the response, so the next request goes out while the prompt cache is
    still warm."""
    a_small_tree(ctx)
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub="hold=1,text=the+cat+is+in+src/one.c",
              ARQAN_TEST_ROUND_WAIT_MS="2000")
    started = time.monotonic()
    s.submit("delegate it")
    s.wait_text("done")
    took = time.monotonic() - started
    s.wait_turn_done()

    progress = parent_results(ctx)[1]
    assert took < 10.0, f"the wait held the next request for {took:.1f}s"
    assert "running" in progress, progress
    assert "the cat is in src/one.c" not in progress, progress
    assert "\n\nThis response's 2 seconds of waiting ran out. Call task(id=1) " \
        "again for the report." in progress, progress
    ctx.mock.release()


def test_a_poll_after_it_finishes_carries_the_report_and_the_cost(ctx):
    """The report is the tool result, with one line naming what it cost."""
    a_small_tree(ctx)
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub='tool=read:{"path":"notes.txt"},tool_rounds=1,'
                       'final_text=found+it')
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    report = last_result(ctx)
    assert "found it" in report, report
    assert "[task 1" in report, report
    assert "tool call" in report, report


def test_the_delegate_keeps_one_conversation_across_polls(ctx):
    """The worker runs the rounds itself, so nothing is ever re-run: the
    delegate's later requests carry the rounds already behind them."""
    a_small_tree(ctx)
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub='tool=read:{"path":"notes.txt"},tool_rounds=2,'
                       'final_text=found+it')
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    subs = sub_requests(ctx)
    assert len(subs) >= 2, [len(r["messages"]) for r in subs]
    first, second = subs[0]["messages"], subs[1]["messages"]
    assert len(first) == 2, first
    assert len(second) > len(first), (len(first), len(second))
    assert second[1]["content"] == first[1]["content"], (first, second)
    assert any(m.get("role") == "tool" for m in second), second


def test_two_tasks_run_at_the_same_time(ctx):
    a_small_tree(ctx)
    ctx.scenario(
        'tool=task:{"prompt":"one","label":"a"}'
        ',tool=task:{"prompt":"two","label":"b"},final_text=done'
    )
    s = spawn(ctx, sub="hold=1,text=too+slow", tasks=2)
    s.submit("delegate it")
    s.wait_turn_done()

    first, second = parent_results(ctx)[:2]
    assert "Task 1" in first, first
    assert "Task 2" in second, second
    assert "background" in first and "background" in second, (first, second)
    s.wait_for(lambda _: len(sub_requests(ctx)) >= 2, "both delegates")
    ctx.mock.release()


def test_each_concurrent_task_can_be_collected_by_its_id(ctx):
    a_small_tree(ctx)
    ctx.scenario(
        'tool=task:{"prompt":"one","label":"a"}'
        ',tool=task:{"prompt":"two","label":"b"}'
        ',tool=task:{"id":1,"wait_ms":30000}'
        ',tool=task:{"id":2,"wait_ms":30000},final_text=done'
    )
    s = spawn(ctx, sub="text=reported+work", tasks=2)
    s.submit("delegate both")
    s.wait_text("done")
    s.wait_turn_done()

    first, second = parent_results(ctx)[2:4]
    assert "[task 1" in first, first
    assert "[task 2" in second, second
    assert "reported work" in first and "reported work" in second, \
        (first, second)


def test_dropping_one_task_does_not_stop_another(ctx):
    a_small_tree(ctx)
    ctx.scenario(
        'tool=task:{"prompt":"one","label":"a"}'
        ',tool=task:{"prompt":"two","label":"b"}'
        ',tool=task:{"id":1,"action":"drop"}'
        ',tool=task:{"id":2},final_text=done'
    )
    s = spawn(ctx, sub="hold=1,text=reported+work", tasks=2)
    s.submit("delegate both")
    s.wait_text("done")
    s.wait_turn_done()

    dropped, running = parent_results(ctx)[2:4]
    assert "Task 1 was dropped" in dropped, dropped
    assert "Task 2" in running and "running" in running, running
    ctx.mock.release()


def test_one_task_at_a_time_is_the_default(ctx):
    """A parent that fires a second start is refused, so a turn cannot bill
    for a row of delegates the user never asked for."""
    a_small_tree(ctx)
    ctx.scenario(
        'tool=task:{"prompt":"one","label":"a"}'
        ',tool=task:{"prompt":"two","label":"b"},final_text=done'
    )
    s = spawn(ctx, sub="hold=1,text=too+slow")
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    started, refused = parent_results(ctx)[:2]
    assert "Task 1" in started, started
    assert "ERROR" in refused, refused
    assert "1 task is already active" in refused, refused
    assert len(sub_requests(ctx)) <= 1, [r.get("model")
                                         for r in sub_requests(ctx)]
    ctx.mock.release()


def test_the_setting_allows_as_many_tasks_as_it_names(ctx):
    """Two run together when the setting says two, and the third waits."""
    a_small_tree(ctx)
    ctx.scenario(
        'tool=task:{"prompt":"one","label":"a"}'
        ',tool=task:{"prompt":"two","label":"b"}'
        ',tool=task:{"prompt":"three","label":"c"},final_text=done'
    )
    s = spawn(ctx, sub="hold=1,text=too+slow", tasks=2)
    s.submit("delegate them")
    s.wait_text("done")
    s.wait_turn_done()

    first, second, refused = parent_results(ctx)[:3]
    assert "Task 1" in first, first
    assert "Task 2" in second, second
    assert "ERROR" in refused, refused
    assert "2 tasks are already active" in refused, refused
    ctx.mock.release()


def test_a_task_can_start_once_the_one_before_it_is_collected(ctx):
    """The limit counts what is running, not what a conversation started."""
    a_small_tree(ctx)
    ctx.scenario(
        'tool=task:{"prompt":"one","label":"a"}'
        ',tool=task:{"id":1,"wait_ms":30000}'
        ',tool=task:{"prompt":"two","label":"b"},final_text=done'
    )
    s = spawn(ctx, sub="text=reported+work")
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    collected, started = parent_results(ctx)[1:3]
    assert "[task 1" in collected, collected
    assert "Task 2" in started, started
    assert "ERROR" not in started, started


def test_the_task_tool_says_how_many_run_at_once(ctx):
    """The description the model reads names the live limit, so it plans
    around the number this session allows."""
    ctx.scenario("final_text=hi")
    s = spawn(ctx)
    s.submit("hello")
    s.wait_turn_done()

    desc = task_description(parent_requests(ctx)[0])
    assert "One task runs at a time" in desc, desc


def test_a_raised_limit_reaches_the_tool_description(ctx):
    ctx.scenario("final_text=hi")
    s = spawn(ctx, tasks=3)
    s.submit("hello")
    s.wait_turn_done()

    desc = task_description(parent_requests(ctx)[0])
    assert "Up to 3 tasks run together" in desc, desc


def test_the_settings_row_moves_the_limit(ctx):
    """The row steps the number, and the next request carries it."""
    ctx.scenario("final_text=hi")
    s = spawn(ctx)
    s.open_settings().settings_select("Delegate limit")
    assert re.search(r"Delegate limit\s+1 task", s.text()), s.text()
    s.key("left").sync()
    assert re.search(r"Delegate limit\s+1 task", s.text()), \
        "the floor holds rather than wrapping to eight"
    s.key("right").sync()
    s.wait_for(lambda t: re.search(r"Delegate limit\s+2 tasks", t.text()),
               "the delegate limit row reading two")
    s.key("esc")
    s.wait_gone("Delegate limit")

    s.submit("hello")
    s.wait_turn_done()
    desc = task_description(parent_requests(ctx)[0])
    assert "Up to 2 tasks run together" in desc, desc


def test_the_ninth_active_task_is_refused(ctx):
    starts = [
        f'tool=task:{{"prompt":"task {i}","label":"t{i}"}}'
        for i in range(1, 10)
    ]
    ctx.scenario(",".join(starts) + ",final_text=done")
    s = spawn(ctx, sub="hold=1,text=too+slow", tasks=8)
    s.submit("delegate all")
    s.wait_text("done")
    s.wait_turn_done()

    results = parent_results(ctx)
    for i, started in enumerate(results[:8], 1):
        assert f"Task {i}" in started, started
    assert "ERROR" in results[8], results[8]
    assert "8 tasks" in results[8], results[8]
    ctx.mock.release()


def test_a_slot_can_be_reused_after_its_task_is_collected(ctx):
    starts = [
        f'tool=task:{{"prompt":"task {i}","label":"t{i}"}}'
        for i in range(1, 9)
    ]
    calls = starts + [
        'tool=task:{"id":1,"wait_ms":30000}',
        'tool=task:{"prompt":"task 9","label":"t9"}',
        "final_text=done",
    ]
    ctx.scenario(",".join(calls))
    s = spawn(ctx, sub="text=reported+work", tasks=8)
    s.submit("delegate all")
    s.wait_text("done")
    s.wait_turn_done()

    assert "[task 1" in parent_results(ctx)[8], parent_results(ctx)[8]
    assert "Task 9" in parent_results(ctx)[9], parent_results(ctx)[9]


def test_drop_stops_the_worker(ctx):
    """A dropped task makes no further provider request: the child is
    signalled and reaped, not left running against the endpoint."""
    a_small_tree(ctx)
    ctx.scenario(
        'tool=task:{"prompt":"find the cat","label":"cats"}'
        ',tool=task:{"id":1,"action":"drop"},final_text=done'
    )
    s = spawn(ctx, sub='tool=read:{"path":"notes.txt"},tool_rounds=8,'
                       'final_text=found+it')
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    dropped = parent_results(ctx)[1]
    assert "dropped" in dropped, dropped
    before = len(sub_requests(ctx))
    s.settle()
    assert len(sub_requests(ctx)) == before, sub_requests(ctx)


def test_a_dropped_task_cannot_be_polled_again(ctx):
    a_small_tree(ctx)
    ctx.scenario(
        'tool=task:{"prompt":"find the cat","label":"cats"}'
        ',tool=task:{"id":1,"action":"drop"}'
        ',tool=task:{"id":1},final_text=done'
    )
    s = spawn(ctx, sub='tool=read:{"path":"notes.txt"},tool_rounds=8,'
                       'final_text=found+it')
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    assert "ERROR" in parent_results(ctx)[2], parent_results(ctx)[2]


def test_killing_the_parent_stops_the_worker(ctx):
    """The worker holds the read end of a pipe its parent keeps open, so a
    parent that dies with no chance to clean up still takes the delegate
    with it rather than leaving it running against the endpoint."""
    a_small_tree(ctx)
    ctx.scenario(delegate(ctx))
    s = spawn(ctx, sub='tool=read:{"path":"notes.txt"},tool_rounds=40,'
                       'first_delay=0.2,final_text=found+it')
    s.submit("delegate it")
    s.wait_for(lambda _: len(sub_requests(ctx)) >= 2, "the delegate at work")
    s.signal(signal.SIGKILL)
    s.wait_exit()

    settled = len(sub_requests(ctx))
    time.sleep(1.5)
    assert len(sub_requests(ctx)) <= settled + 1, sub_requests(ctx)


def test_without_a_worker_the_delegate_runs_in_the_parent(ctx):
    """fork or exec failing is not an error the model should see: the task
    runs in slices inside the turn instead, and still reports."""
    a_small_tree(ctx)
    ctx.scenario(delegate(ctx))
    s = spawn(ctx, ARQAN_TEST_NO_TASK_WORKER="1")
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    assert "the cat is in src/one.c" in last_result(ctx), last_result(ctx)


def test_without_a_worker_a_long_task_still_parks_and_continues(ctx):
    """The fallback keeps the slice contract subagent_slice_ms is for."""
    a_small_tree(ctx)
    ctx.scenario(
        'tool=task:{"prompt":"find the cat","label":"cats"}'
        ',tool=task:{"id":1},final_text=done'
    )
    s = spawn(ctx, sub='tool=read:{"path":"notes.txt"},tool_rounds=3,'
                       'final_text=found+it',
              ARQAN_TEST_NO_TASK_WORKER="1",
              ARQAN_SUBAGENT_SLICE_MS="1")
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()

    parked = parent_results(ctx)[0]
    assert "task 1" in parked.lower(), parked
    assert "task(id=1)" in parked, parked
    subs = sub_requests(ctx)
    assert len(subs) >= 2, [len(r["messages"]) for r in subs]


def test_a_poll_for_a_task_that_is_gone_says_so(ctx):
    """A stale id answers the way a stale job id does, rather than starting
    something the model did not ask for."""
    ctx.scenario('tool=task:{"id":7},final_text=done')
    s = spawn(ctx)
    s.submit("poll it")
    s.wait_turn_done()

    result = last_result(ctx)
    assert "ERROR" in result and "7" in result, result
    assert not sub_requests(ctx), [r.get("model") for r in ctx.mock.requests]


def test_clear_drops_a_running_task(ctx):
    """A task belongs to the conversation that started it, so clearing that
    conversation stops the worker and forgets the id."""
    a_small_tree(ctx)
    ctx.scenario(
        'tool=task:{"prompt":"find the cat","label":"cats"},final_text=done'
    )
    s = spawn(ctx, sub='tool=read:{"path":"notes.txt"},tool_rounds=3,'
                       'final_text=found+it')
    s.submit("delegate it")
    s.wait_text("done")
    s.wait_turn_done()
    assert "task(id=1)" in parent_results(ctx)[0], parent_results(ctx)

    s.submit("/clear")
    s.settle()

    ctx.mock.reset()
    ctx.scenario('tool=task:{"id":1},final_text=done')
    s.submit("poll it")
    s.wait_turn_done()

    result = last_result(ctx)
    assert "ERROR" in result, result
    assert not sub_requests(ctx), [r.get("model") for r in ctx.mock.requests]


# ---- refusals and interrupts ----------------------------------------------


def test_an_oversized_prompt_is_refused_rather_than_truncated(ctx):
    """A refused argument is reported, never silently clipped."""
    ctx.scenario(
        'tool=task:{"prompt":"' + "x" * 9000 + '","label":"big"},'
        'final_text=done'
    )
    s = spawn(ctx)
    s.submit("delegate it")
    s.wait_turn_done()

    result = last_result(ctx)
    assert "ERROR" in result and "8192" in result, result[:200]
    assert not sub_requests(ctx), [r.get("model") for r in ctx.mock.requests]


def test_a_task_without_a_prompt_is_refused(ctx):
    ctx.scenario('tool=task:{"label":"nothing"},final_text=done')
    s = spawn(ctx)
    s.submit("delegate it")
    s.wait_turn_done()

    assert "ERROR" in last_result(ctx), last_result(ctx)


def test_an_interrupt_answers_the_call_and_ends_the_turn(ctx):
    """Ctrl-C during a wait never leaves an unanswered tool call behind:
    the next request would be refused by the provider."""
    a_small_tree(ctx)
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub="hold=1,text=too+late")
    s.submit("delegate it")
    s.wait_for(lambda _: bool(sub_requests(ctx)), "the subagent's request")
    s.signal(signal.SIGINT)
    ctx.mock.release()
    s.wait_turn_done()

    s.submit("/clear")
    s.settle()
    ctx.mock.reset()
    ctx.scenario("text=after")
    s.submit("again")
    s.wait_text("after")
    s.wait_turn_done()


def test_an_interrupt_leaves_the_worker_running(ctx):
    """Ctrl-C ends the wait, not the work: the task is still there to
    collect on the next turn."""
    a_small_tree(ctx)
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub="hold=1,text=the+cat+is+in+src/one.c")
    s.submit("delegate it")
    s.wait_for(lambda _: bool(sub_requests(ctx)), "the subagent's request")
    s.signal(signal.SIGINT)
    s.wait_turn_done()
    ctx.mock.release()

    ctx.scenario('tool=task:{"id":1,"wait_ms":%d},final_text=done' % WAIT)
    s.submit("poll it")
    s.wait_text("done")
    s.wait_turn_done()

    assert "the cat is in src/one.c" in last_result(ctx), last_result(ctx)


def test_a_queued_message_ends_the_wait_not_the_task(ctx):
    """A message the user queues ends a long wait on a task the way Ctrl-C
    does: the turn hands over and the task is still there to collect."""
    a_small_tree(ctx)
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub="hold=1,text=the+cat+is+in+src/one.c")
    s.submit("delegate it")
    s.wait_for(lambda t: bool(sub_requests(ctx))
               and t.contains("task continue 1"), "the task wait")
    ctx.scenario("text=heard+you,final_text=heard+you")
    s.submit("something else")
    s.wait_text("heard you")
    s.wait_turn_done()
    assert "is still running" in parent_results(ctx)[-1], parent_results(ctx)
    said = [m["content"] for m in parent_requests(ctx)[-1]["messages"]
            if m["role"] == "user"]
    assert said[-3].startswith(
        "The user sent the next message while you were working. Your task "
        "is still open and nothing that was running was stopped: task 1 is "
        "still running. "
    ), said
    assert said[-2] == "something else", said
    assert said[-1].startswith(
        "The user has your reply. Work from before their message is still "
        "open: task 1 is running. Continue it now."), said
    ctx.mock.release()

    ctx.scenario('tool=task:{"id":1,"wait_ms":%d},final_text=done' % WAIT)
    s.submit("poll it")
    s.wait_text("done")
    s.wait_turn_done()

    assert "the cat is in src/one.c" in last_result(ctx), last_result(ctx)


def test_a_task_left_uncollected_continues_a_text_only_answer(ctx):
    """A task that is not running still holds a report nobody read. An
    answer with no tool call would leave it there, so the turn goes on once
    and names it. Without a worker the task parks, which is such a task."""
    a_small_tree(ctx)
    ctx.scenario('hold,tool=task:{"prompt":"find the cat","label":"cats"}'
                 ',final_text=never')
    s = spawn(ctx, sub='tool=read:{"path":"notes.txt"},tool_rounds=3,'
                       'final_text=found+it',
              ARQAN_TEST_NO_TASK_WORKER="1",
              ARQAN_SUBAGENT_SLICE_MS="1")
    s.submit("delegate it")
    s.wait_for(lambda _: bool(parent_requests(ctx)), "the first request")
    s.submit("something else")
    s.wait_text("message queued")
    ctx.scenario("text=heard+you,final_text=heard+you")
    ctx.mock.release()
    s.wait_text("heard you")
    s.wait_turn_done()

    said = [m["content"] for m in parent_requests(ctx)[-1]["messages"]
            if m["role"] == "user"]
    assert "still running" not in said[-3], said
    assert said[-2] == "something else", said
    assert said[-1] == (
        "The user has your reply. Work from before their message is still "
        "open: the report of task 1 is not collected. Continue it now. If "
        "their message asked you to stop, or you need their answer first, "
        "say so in one line instead."), said


# ---- reads outside the project --------------------------------------------


def sub_tool_results(ctx):
    out = []
    for r in sub_requests(ctx):
        for m in r.get("messages", []):
            if m.get("role") == "tool":
                out.append(m.get("content", ""))
    return out


def outside_read(ctx):
    p = ctx.tmp / "elsewhere" / "secret.txt"
    p.parent.mkdir(exist_ok=True)
    p.write_text("outside body\n")
    return "tool=read:" + json.dumps({"path": str(p)}) + ",final_text=read+it"


def test_a_subagent_may_not_read_outside_the_project_unasked(ctx):
    """Nobody is there to ask, so the read is refused and the delegate is
    told why."""
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub=outside_read(ctx), ARQAN_PERMISSIONS="ask")
    s.submit("delegate it")
    s.wait_text("done", timeout=WAIT / 1000)
    s.wait_turn_done()
    results = sub_tool_results(ctx)
    assert results, sub_requests(ctx)
    assert "outside the project" in results[0], results
    assert "outside body" not in results[0], results


def test_a_subagent_shell_command_on_an_outside_path_is_refused(ctx):
    """A read-only command that names a path outside the project asks like
    `read` does, and the delegate has nobody to ask."""
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub='tool=bash:{"command":"cat /etc/hostname","description":"x"},'
                       'final_text=read+it',
              ARQAN_PERMISSIONS="ask")
    s.submit("delegate it")
    s.wait_text("done", timeout=WAIT / 1000)
    s.wait_turn_done()
    results = sub_tool_results(ctx)
    assert results, sub_requests(ctx)
    assert "outside the project, and a subagent cannot ask" in results[0], results


def test_a_subagent_reads_outside_the_project_under_free(ctx):
    ctx.scenario(collect(ctx))
    s = spawn(ctx, sub=outside_read(ctx), ARQAN_PERMISSIONS="free")
    s.submit("delegate it")
    s.wait_text("done", timeout=WAIT / 1000)
    s.wait_turn_done()
    results = sub_tool_results(ctx)
    assert results and "outside body" in results[0], results


def test_a_subagent_reads_outside_the_project_after_a_remembered_grant(ctx):
    p = ctx.tmp / "elsewhere" / "first.txt"
    p.parent.mkdir(exist_ok=True)
    p.write_text("first body\n")
    ctx.scenario("tool=read:" + json.dumps({"path": str(p)})
                 + ",final_text=granted")
    s = spawn(ctx, sub=outside_read(ctx), ARQAN_PERMISSIONS="ask")
    s.submit("read it yourself")
    s.wait_status("allow read outside the project?")
    s.key("down").sync()
    s.key("enter")
    s.wait_text("granted")
    s.wait_turn_done()

    ctx.scenario(collect(ctx))
    s.submit("delegate it")
    s.wait_text("done", timeout=WAIT / 1000)
    s.wait_turn_done()
    results = sub_tool_results(ctx)
    assert results and "outside body" in results[0], results
