"""Detached commands: the deadline, the job tool and what outlives a session.

A command that outruns the shell deadline is handed to the job table instead
of holding the turn open, because an idle model costs a provider's prompt
cache. These cases pin that it is detached and not killed, that its output
continues to arrive, and that nothing it started survives the session.
"""

import json
import os
import re
import time
from pathlib import Path


# TODO: placeholder description in both helpers; write real ones per case
def bash(command: str) -> str:
    return "bash:" + json.dumps({"command": command, "description": "qzx"})


def bash_for(command: str, timeout_ms: int) -> str:
    return "bash:" + json.dumps({"command": command, "description": "qzx",
                                 "timeout_ms": timeout_ms})


def bash_bg(command: str, **extra) -> str:
    args = {"command": command, "description": "qzx", "background": True}
    args.update(extra)
    return "bash:" + json.dumps(args)


def job(**args) -> str:
    return "job:" + json.dumps(args)


def results(ctx) -> list[str]:
    return ctx.mock.tool_results()


def test_a_slow_command_is_detached_into_a_job(ctx):
    """Past the deadline, bash answers with a job id rather than waiting."""
    ctx.scenario(
        "tool=" + bash("sleep 1; echo done-late") + ",tool=" + job(id=1)
        + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="300")
    s.submit("run something slow")
    s.wait_text("followed")
    s.wait_turn_done()

    detached, followed = results(ctx)[0], results(ctx)[1]
    assert "still running as job 1" in detached, detached
    assert "[exit" not in detached, detached
    # the transcript summarises it where a finished command shows its exit
    assert "\u2514\u2500 still running as job 1" in s.text(), s.text()
    # and the follow-up call is shown by the job it acts on
    assert "\u25c6  job 1" in s.text(), s.text()
    # the header says everything the arguments do, so they are not repeated
    assert '"id"' not in s.text(), s.text()
    # the command ran on to completion; its later output reaches the follow-up
    assert "done-late" in followed, followed
    assert "[job 1 exit 0" in followed, followed


def test_a_job_age_counts_from_the_start_of_the_command(ctx):
    """A job's age counts from the start of its command, so the time bash
    waited before detaching it is included."""
    ctx.scenario(
        "tool=" + bash("sleep 1.6; echo done-late") + ",tool=" + job(id=1)
        + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="1000")
    s.submit("run something slow")
    s.wait_text("followed")
    s.wait_turn_done()

    followed = results(ctx)[1]
    age = re.search(r"\[job 1 exit 0 after (\d+)s\]", followed)
    assert age, followed
    assert int(age.group(1)) >= 1, followed


def test_a_wait_on_a_job_shows_the_age_of_that_job(ctx):
    """While a call waits on one job, the spinner names the job and counts
    from the start of its command, not from the start of the wait."""
    ctx.scenario(
        "tool=" + bash("sleep 3; echo done-late") + ",tool=" + job(id=1)
        + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="1000",
                  ARQAN_TEST_FREEZE_ACTIVITY_CLOCK="0")
    s.submit("run something slow")
    s.wait_activity("job 1")
    label, age = s.activity()
    assert age != "0s", (label, age)
    s.wait_text("followed")
    s.wait_turn_done()


def test_a_wait_for_any_job_keeps_the_plain_spinner(ctx):
    """A wait with no id is not tied to one job, so the spinner names the
    tool and counts from the start of the wait."""
    ctx.scenario(
        "tool=" + bash_bg("sleep 2") + ",tool=" + job(action="wait")
        + ",final_text=waited"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000")
    s.submit("start and wait for it")
    s.wait_activity("running job")
    s.wait_text("waited")
    s.wait_turn_done()
    assert "[job 1 exit 0 after" in results(ctx)[1], results(ctx)[1]


def test_a_detached_command_keeps_running(ctx):
    """Detaching is not killing: the work finishes after bash has answered."""
    ctx.scenario(
        "tool=" + bash("sleep 0.6; touch finished.txt") + ",tool=" + job(id=1)
        + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200")
    s.submit("run something slow")
    s.wait_text("followed")
    s.wait_turn_done()

    assert "still running as job 1" in results(ctx)[0], results(ctx)[0]
    assert (ctx.work / "finished.txt").exists(), "the detached command was killed"


def test_a_wait_answers_with_the_tail_the_command_wrote(ctx):
    """What a command writes just before exiting is still in the pipe when it
    is reaped, so a wait covers the drain too. It is not held by what the
    command left behind: a child holding the pipe open must not hold the
    answer past the command it came from."""
    ctx.scenario(
        "tool=" + bash("sleep 3 & sleep 0.4; echo tail-line")
        + ",tool=" + job(id=1) + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200")
    s.submit("run something slow")
    started = time.monotonic()
    s.wait_text("followed")
    s.wait_turn_done()
    elapsed = time.monotonic() - started

    followed = results(ctx)[1]
    assert "tail-line" in followed, followed
    assert "[job 1 exit 0" in followed, followed
    assert elapsed < 3, elapsed


def test_a_quick_command_is_unchanged(ctx):
    """Inside the deadline nothing detaches: one result, with its exit line."""
    ctx.scenario("tool=" + bash("echo quick") + ",final_text=ran")
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="5000")
    s.submit("run something quick")
    s.wait_text("ran")
    s.wait_turn_done()

    out = results(ctx)[0]
    assert out.startswith("quick\n"), out
    assert out.endswith("[exit 0]"), out
    assert "job" not in out, out


def test_a_zero_deadline_waits_for_the_command(ctx):
    """0 turns the deadline off, which is how it behaved before jobs."""
    ctx.scenario("tool=" + bash("sleep 0.4; echo waited") + ",final_text=ran")
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="0")
    s.submit("run something slow")
    s.wait_text("ran")
    s.wait_turn_done()

    out = results(ctx)[0]
    assert "waited" in out, out
    assert out.endswith("[exit 0]"), out


def test_killing_a_job_stops_its_work(ctx):
    """kill ends the whole session the command leads, not just the shell."""
    ctx.scenario(
        "tool=" + bash("sleep 5; touch never.txt") + ",tool="
        + job(id=1, action="kill") + ",final_text=stopped"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200")
    s.submit("run something slow")
    s.wait_text("stopped")
    s.wait_turn_done()

    killed = results(ctx)[1]
    assert "[job 1 killed by signal" in killed, killed
    time.sleep(0.3)
    assert not (ctx.work / "never.txt").exists(), "the killed job ran on"


def test_a_job_call_is_named_by_the_command_that_started_it(ctx):
    """The job header repeats the description of the bash call that started
    the job. It comes from the conversation, so a resumed session shows it."""
    started = "bash:" + json.dumps({"command": "sleep 0.6; echo built",
                                    "description": "build the docs"})
    ctx.scenario(
        "tool=" + started + ",tool=" + job(id=1, action="poll")
        + ",tool=" + job(id=1) + ",tool=" + job(id=7) + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200")
    s.submit("run something slow")
    s.wait_text("followed")
    s.wait_turn_done()

    named = ["\u25c6  job poll 1 \u00b7 build the docs",
             "\u25c6  job 1 \u00b7 build the docs"]
    for header in named:
        assert header in s.text(), s.text()
    assert "\u25c6  job 7" in s.text(), s.text()
    assert "job 7 \u00b7" not in s.text(), s.text()

    s.submit("/exit")
    s.wait_exit()
    resumed = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_RESUME_LAST="true")
    resumed.wait_text("followed")
    for header in named:
        assert header in resumed.text(), resumed.text()


def test_a_job_started_in_a_batch_is_named_by_its_step(ctx):
    """A bash step of a batch can detach too; its description names the job."""
    steps = [{"tool": "bash", "args": {"command": "sleep 0.6; echo built",
                                       "description": "build in a batch"}}]
    ctx.scenario(
        "tool=batch:" + json.dumps({"steps": steps}) + ",tool=" + job(id=1)
        + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200")
    s.submit("run something slow")
    s.wait_text("followed")
    s.wait_turn_done()

    assert '"job_id":1' in results(ctx)[0], results(ctx)[0]
    assert "\u25c6  job 1 \u00b7 build in a batch" in s.text(), s.text()


def test_a_job_id_from_before_a_resume_takes_no_name(ctx):
    """Job ids restart with the process, so an id this process never started
    does not take the description of an older process's job."""
    def started(description):
        return "bash:" + json.dumps({"command": "sleep 0.6",
                                     "description": description})

    ctx.scenario("tool=" + started("first build") + ",tool="
                 + started("second build") + ",final_text=started")
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200")
    s.submit("start two builds")
    s.wait_text("started")
    s.wait_turn_done()
    s.submit("/exit")
    s.wait_exit()

    ctx.scenario("tool=" + started("third build") + ",tool=" + job(id=2)
                 + ",final_text=checked")
    resumed = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200",
                        ARQAN_RESUME_LAST="true")
    resumed.wait_text("started")
    resumed.submit("check the second build")
    resumed.wait_text("checked")
    resumed.wait_turn_done()

    assert "\u25c6  job 2" in resumed.text(), resumed.text()
    assert "job 2 \u00b7" not in resumed.text(), resumed.text()


def test_listing_and_unknown_ids(ctx):
    """A session with no jobs says so; an id it never had is an error."""
    ctx.scenario("tool=" + job() + ",tool=" + job(id=9) + ",final_text=looked")
    s = ctx.spawn(TMPDIR=str(ctx.work))
    s.submit("what is running?")
    s.wait_text("looked")
    s.wait_turn_done()

    listing, missing = results(ctx)[0], results(ctx)[1]
    assert "[no jobs in this session]" in listing, listing
    assert missing.startswith("ERROR:"), missing
    assert "no job 9 in this session" in missing, missing


def test_a_full_table_waits_instead_of_orphaning(ctx):
    """With every slot taken the deadline lapses: the command is waited out,
    never detached with nowhere to record it."""
    slow = ",".join("tool=" + bash("sleep 0.4; echo run-%d" % i)
                    for i in range(9))
    ctx.scenario(slow + ",final_text=all+nine")
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="100")
    s.submit("run nine slow things")
    s.wait_text("all nine")
    s.wait_turn_done()

    out = results(ctx)
    assert len(out) == 9, out
    detached = [r for r in out if "still running as job" in r]
    assert len(detached) == 8, detached
    assert out[8].startswith("run-8\n"), out[8]
    # jobs that ended meanwhile are named after the exit line, not in place of it
    waited = out[8].split("\n\n[jobs ended: ")
    assert len(waited) <= 2, out[8]
    assert waited[0].endswith("[exit 0]"), out[8]


def test_a_background_command_is_a_job_from_the_start(ctx):
    """background hands the command over at once, however long the deadline,
    and the command runs on."""
    ctx.scenario("tool=" + bash_bg("sleep 3; touch finished.txt")
                 + ",final_text=started")
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000")
    s.submit("start it")
    s.wait_text("started")
    s.wait_turn_done()

    started = results(ctx)[0]
    assert re.search(r"\[still running as job 1 after 0s\]$", started), started
    assert not (ctx.work / "finished.txt").exists(), "bash waited for it"
    assert "\u2514\u2500 still running as job 1" in s.text(), s.text()
    assert wait_for_file(ctx.work / "finished.txt"), "the job was killed"


def test_background_commands_run_side_by_side(ctx):
    """Three starts in one response run at once, so collecting all three
    takes about as long as one of them."""
    starts = "".join("tool=" + bash_bg("sleep 1.5; echo run-%d" % i) + ","
                     for i in range(3))
    waits = "".join("tool=" + job(action="wait") + "," for _ in range(3))
    ctx.scenario(starts + waits + "final_text=collected")
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000")
    started = time.monotonic()
    s.submit("run three things")
    s.wait_text("collected")
    s.wait_turn_done()
    elapsed = time.monotonic() - started

    out = results(ctx)
    for i in range(3):
        assert "still running as job %d" % (i + 1) in out[i], out[i]
    collected = "\n".join(out[3:6])
    for i in range(3):
        assert "run-%d" % i in collected, collected
        assert "[job %d exit 0 after" % (i + 1) in collected, collected
    assert elapsed < 3.5, f"the jobs ran one after another: {elapsed:.1f}s"


def test_a_wait_without_an_id_answers_with_the_first_job_to_end(ctx):
    """wait with no id returns the job that ends first, whichever it is, so
    a failure is not hidden behind a longer job."""
    ctx.scenario(
        "tool=" + bash_bg("sleep 3; echo slow-one")
        + ",tool=" + bash_bg("sleep 0.3; echo fast-one")
        + ",tool=" + job(action="wait") + ",tool=" + job(action="wait")
        + ",final_text=collected"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000")
    s.submit("run two things")
    s.wait_text("collected")
    s.wait_turn_done()

    first, second = results(ctx)[2], results(ctx)[3]
    assert "fast-one" in first, first
    assert "[job 2 exit 0 after" in first, first
    assert "slow-one" not in first, first
    assert "slow-one" in second, second
    assert "[job 1 exit 0 after" in second, second
    assert "jobs ended" not in second, second
    assert "\u25c6  job wait" in s.text(), s.text()


def test_a_wait_without_an_id_collects_a_job_that_already_ended(ctx):
    """A job that ended before the wait, and whose output was never read,
    answers the wait at once."""
    ctx.scenario(
        "tool=" + bash_bg("sleep 0.2; echo early-one")
        + ",tool=" + bash("sleep 0.6")
        + ",tool=" + job(action="wait", timeout_ms=200000)
        + ",final_text=collected"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000")
    s.submit("run it")
    s.wait_text("collected")
    s.wait_turn_done()

    out = results(ctx)
    assert "[jobs ended: job 1 exit 0" in out[1], out[1]
    assert "early-one" in out[2], out[2]
    assert "[job 1 exit 0 after" in out[2], out[2]


def test_a_wait_without_an_id_that_runs_out_names_the_running_jobs(ctx):
    """When no job ends in time, the answer says which ones are still going."""
    ctx.scenario(
        "tool=" + bash_bg("sleep 5") + ",tool=" + bash_bg("sleep 5")
        + ",tool=" + job(action="wait", timeout_ms=300)
        + ",final_text=waited"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000")
    s.submit("start and wait briefly")
    s.wait_text("waited")
    s.wait_turn_done()

    out = results(ctx)[2]
    assert not out.startswith("ERROR:"), out
    assert "[no job ended in 0s; still running: job 1, job 2]" in out, out


def test_a_wait_without_an_id_and_nothing_to_collect_is_an_error(ctx):
    """With no job running or holding unread output, there is nothing to
    wait for."""
    ctx.scenario("tool=" + job(action="wait") + ",final_text=looked")
    s = ctx.spawn(TMPDIR=str(ctx.work))
    s.submit("wait for something")
    s.wait_text("looked")
    s.wait_turn_done()

    out = results(ctx)[0]
    assert out.startswith("ERROR:"), out
    assert "no job is running or holds unread output" in out, out


def test_a_rerun_leaves_a_running_job_its_own_log(ctx):
    """The same command started twice gets two logs, so each result names
    the file that holds that job's output."""
    ctx.write_file("marker.txt", "first-run\n")
    cmd = "cat marker.txt; sleep 1"
    ctx.scenario(
        "tool=" + bash_bg(cmd)
        + ",tool=" + bash("echo second-run > marker.txt")
        + ",tool=" + bash_bg(cmd)
        + ",tool=" + job(id=1) + ",tool=" + job(id=2)
        + ",final_text=collected"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000")
    s.submit("run it twice")
    s.wait_text("collected")
    s.wait_turn_done()

    out = results(ctx)
    named = [re.search(r"\[output continues in (\S+) \(", out[i])
             for i in (0, 2)]
    assert all(named), out
    first, second = (Path(m.group(1)) for m in named)
    assert first != second, first
    assert first.read_text() == "first-run\n", first.read_text()
    assert second.read_text() == "second-run\n", second.read_text()


def test_a_full_table_refuses_a_background_start(ctx):
    """A background start never turns into a wait: with every slot taken it
    is refused before the command runs."""
    starts = "".join("tool=" + bash_bg("sleep 5") + "," for _ in range(8))
    ctx.scenario(starts + "tool=" + bash_bg("touch ninth.txt")
                 + ",final_text=refused")
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000")
    s.submit("start nine things")
    s.wait_text("refused")
    s.wait_turn_done()

    out = results(ctx)
    assert len(out) == 9, out
    for r in out[:8]:
        assert "still running as job" in r, r
    assert out[8].startswith("ERROR:"), out[8]
    assert "all 8 job slots are taken" in out[8], out[8]
    assert not (ctx.work / "ninth.txt").exists(), "the refused command ran"


def test_background_arguments_are_checked(ctx):
    """background is a boolean, and it does not combine with timeout_ms."""
    ctx.scenario(
        "tool=bash:" + json.dumps({"command": "touch one.txt",
                                   "description": "qzx",
                                   "background": "yes"})
        + ",tool=" + bash_bg("touch two.txt", timeout_ms=500)
        + ",final_text=refused"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000")
    s.submit("start things")
    s.wait_text("refused")
    s.wait_turn_done()

    not_bool, both = results(ctx)
    assert not_bool.startswith("ERROR:"), not_bool
    assert "background must be true or false" in not_bool, not_bool
    assert both.startswith("ERROR:"), both
    assert "give background or timeout_ms, not both" in both, both
    assert not (ctx.work / "one.txt").exists()
    assert not (ctx.work / "two.txt").exists()


def test_no_deadline_refuses_a_background_start(ctx):
    """With detaching turned off there are no jobs to start."""
    ctx.scenario("tool=" + bash_bg("touch started.txt") + ",final_text=refused")
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="0")
    s.submit("start it")
    s.wait_text("refused")
    s.wait_turn_done()

    out = results(ctx)[0]
    assert out.startswith("ERROR:"), out
    assert "background is unavailable in this session: every command is " \
        "waited out" in out, out
    assert not (ctx.work / "started.txt").exists()


def test_a_job_does_not_outlive_the_session(ctx):
    """Exiting kills what was detached, so no orphan writes into the tree."""
    ctx.scenario(
        "tool=" + bash("sleep 2; touch orphan.txt") + ",final_text=detached"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200")
    s.submit("run something slow")
    s.wait_text("detached")
    s.wait_turn_done()
    assert "still running as job 1" in results(ctx)[0], results(ctx)[0]

    s.submit("/exit")
    s.wait_exit()
    time.sleep(2.2)
    assert not (ctx.work / "orphan.txt").exists(), "a job outlived the session"
    logs = list(ctx.work.glob("arqan-bash-*.log"))
    assert not logs, f"job logs left behind: {logs}"


def wait_for_file(path: Path, timeout: float = 10.0) -> bool:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if path.exists():
            return True
        time.sleep(0.05)
    return path.exists()


def test_a_queued_message_ends_a_job_wait_and_not_the_job(ctx):
    """A message the user queued is not held back by a long wait: the wait
    ends, the turn hands over to the message, and the job runs on. The
    result and the note ahead of the message both say nothing was stopped."""
    ctx.scenario(
        "tool=" + bash("sleep 3; touch finished.txt") + ",tool="
        + job(id=1, timeout_ms=60000) + ",final_text=never"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200")
    s.submit("run something slow and wait for it")
    s.wait_activity("job 1")
    ctx.scenario("text=heard+you,final_text=heard+you")
    s.submit("something else")
    s.wait_text("heard you")
    s.wait_turn_done()

    waited = results(ctx)[1]
    assert "[job 1 still running after" in waited, waited
    assert waited.endswith(
        "; the wait ended early to deliver a user message]"), waited
    assert "never" not in s.text(), s.text()
    # The answer has no tool call and the job still runs, so one more
    # request follows the one the message entered in.
    messages = ctx.mock.requests[-2]["messages"]
    assert messages[-1]["role"] == "user", messages
    assert messages[-1]["content"] == "something else", messages
    assert messages[-2]["content"] == mid_work_note("job 1 is"), messages
    assert wait_for_file(ctx.work / "finished.txt"), "the job was killed"


def test_a_queued_message_detaches_a_running_command(ctx):
    """A command inside its deadline becomes a job when the user queues a
    message, rather than holding the message until the deadline."""
    ctx.scenario(
        "tool=" + bash("sleep 3; touch finished.txt") + ",final_text=never"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000")
    s.submit("run something slow")
    s.wait_activity("running bash")
    ctx.scenario("text=heard+you,final_text=heard+you")
    s.submit("something else")
    s.wait_text("heard you")
    s.wait_turn_done()

    detached = results(ctx)[0]
    assert "still running as job 1" in detached, detached
    assert detached.endswith(
        "; moved to the background to deliver a user message]"), detached
    assert wait_for_file(ctx.work / "finished.txt"), "the command was killed"


def test_a_wait_for_any_job_that_ends_for_a_message_says_so(ctx):
    """The wait with no id words an early end the way the wait on one job
    does, so neither reads as the job being stopped."""
    ctx.scenario(
        "tool=" + bash_bg("sleep 3; touch finished.txt") + ",tool="
        + job(action="wait", timeout_ms=60000) + ",final_text=never"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work))
    s.submit("run something slow and wait for it")
    s.wait_activity("running job")
    ctx.scenario("text=heard+you,final_text=heard+you")
    s.submit("something else")
    s.wait_text("heard you")
    s.wait_turn_done()

    waited = results(ctx)[1]
    assert waited.startswith("[no job ended in"), waited
    assert waited.endswith(
        "; still running: job 1; the wait ended early to deliver a user "
        "message]"), waited
    assert wait_for_file(ctx.work / "finished.txt"), "the job was killed"


def mid_work_note(running: str) -> str:
    """The note ahead of a message sent mid-work, with jobs or tasks named."""
    return ("The user sent the next message while you were working. Your "
            "task is still open and nothing that was running was stopped: "
            f"{running} still running. Reply to the message in text before "
            "you go back to the task. Change or stop the task only if the "
            "message asks for it.")


def continue_note(open_work: str) -> str:
    """The note that keeps a turn going after a text-only answer."""
    return ("The user has your reply. Work from before their message is "
            f"still open: {open_work}. Continue it now. If their message "
            "asked you to stop, or you need their answer first, say so in "
            "one line instead.")


def queue_behind_a_background_job(ctx, command: str, reply: str, also=()):
    """A message queued while the round that starts a background job is
    held, so it is delivered right after the job starts. `also` names more
    tool calls for that round."""
    calls = [bash_bg(command), *also]
    ctx.scenario("hold," + ",".join("tool=" + c for c in calls)
                 + ",final_text=never")
    s = ctx.spawn(TMPDIR=str(ctx.work))
    s.submit("start the build")
    s.wait_for(lambda _: len(ctx.mock.requests) >= 1, "the first request")
    s.submit("something else")
    s.wait_text("message queued")
    ctx.scenario(reply)
    ctx.mock.release()
    return s


def test_a_text_only_answer_continues_the_turn_while_a_job_runs(ctx):
    """An answer with no tool call ends a turn, which would leave the job
    with nobody waiting for it. The turn goes on once instead, with the
    running job named, and the next text-only reply ends it."""
    s = queue_behind_a_background_job(
        ctx, "sleep 3; touch finished.txt",
        "text=heard+you,final_text=heard+you")
    s.wait_text("heard you")
    s.wait_turn_done()

    assert len(ctx.mock.requests) == 3, ctx.mock.requests
    answered = ctx.mock.requests[1]["messages"]
    assert answered[-2]["content"] == mid_work_note("job 1 is"), answered
    assert answered[-1]["content"] == "something else", answered
    continued = ctx.mock.requests[2]["messages"]
    assert [m["role"] for m in continued[-2:]] == [
        "assistant", "user"
    ], continued
    assert continued[-1]["content"] == continue_note(
        "job 1 is running"), continued
    assert wait_for_file(ctx.work / "finished.txt"), "the job was killed"


def test_every_running_job_is_named(ctx):
    """Two jobs are named together, ahead of the message and again when the
    answer has no tool call."""
    s = queue_behind_a_background_job(
        ctx, "sleep 3", "text=heard+you,final_text=heard+you",
        also=[bash_bg("sleep 3; touch finished.txt")])
    s.wait_text("heard you")
    s.wait_turn_done()

    assert len(ctx.mock.requests) == 3, ctx.mock.requests
    answered = ctx.mock.requests[1]["messages"]
    assert answered[-2]["content"] == mid_work_note(
        "job 1 and job 2 are"), answered
    continued = ctx.mock.requests[2]["messages"]
    assert continued[-1]["content"] == continue_note(
        "job 1 and job 2 are running"), continued
    assert wait_for_file(ctx.work / "finished.txt"), "a job was killed"


def test_a_running_job_and_an_open_step_are_named_together(ctx):
    """Each kind of open work is one part of the same sentence."""
    steps = json.dumps({"items": [
        {"text": "build it", "status": "in_progress"},
        {"text": "read it", "status": "done"},
    ]})
    s = queue_behind_a_background_job(
        ctx, "sleep 3; touch finished.txt",
        "text=heard+you,final_text=heard+you", also=["todo:" + steps])
    s.wait_text("heard you")
    s.wait_turn_done()

    assert len(ctx.mock.requests) == 3, ctx.mock.requests
    continued = ctx.mock.requests[2]["messages"]
    assert continued[-1]["content"] == continue_note(
        "job 1 is running; 1 step is not done"), continued
    assert wait_for_file(ctx.work / "finished.txt"), "the job was killed"


def process_ended(pid: int, timeout: float = 10.0) -> bool:
    """Whether the process is gone or a zombie its parent has yet to reap."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            stat = Path(f"/proc/{pid}/stat").read_text()
        except OSError:
            return True
        if stat.rsplit(")", 1)[-1].split()[0] == "Z":
            return True
        time.sleep(0.05)
    return False


def test_a_job_that_ended_unseen_continues_the_turn(ctx):
    """A job that ends while the answer is written is named in no tool
    result, because a text-only answer has none. The turn goes on so the
    model learns of it, and the next tool result does not name it again."""
    if not Path("/proc/self/stat").exists():
        return
    s = queue_behind_a_background_job(
        ctx, "echo $$ > pid.txt; sleep 1",
        "hold,text=heard+you,final_text=heard+you")
    # The gate is open for the first round. Close it again before the answer
    # is asked for, so the job ends while that request waits.
    ctx.mock.hold()
    s.wait_for(lambda _: len(ctx.mock.requests) >= 2, "the answer request")
    assert wait_for_file(ctx.work / "pid.txt"), "the job never started"
    pid = int((ctx.work / "pid.txt").read_text())
    assert process_ended(pid), "the job never ended"
    ctx.scenario("tool=" + bash("echo after") + ",final_text=heard+you")
    ctx.mock.release()
    s.wait_text("heard you")
    s.wait_turn_done()

    continued = [m["content"] for r in ctx.mock.requests
                 for m in r["messages"]
                 if m["role"] == "user"
                 and m["content"].startswith("The user has your reply.")]
    assert continued and set(continued) == {continue_note(
        "job 1 ended (exit 0) and its output is unread")}, continued
    assert "jobs ended" not in results(ctx)[-1], results(ctx)[-1]


def test_a_queued_message_leaves_a_quick_command_whole(ctx):
    """A command that finishes within a second is not turned into a job just
    because a message is waiting."""
    ctx.scenario("hold,tool=" + bash("echo quick") + ",final_text=never")
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000")
    s.submit("run something quick")
    s.wait_for(lambda _: len(ctx.mock.requests) >= 1, "the first request")
    s.submit("something else")
    s.wait_text("message queued")
    ctx.scenario("text=heard+you,final_text=heard+you")
    ctx.mock.release()
    s.wait_text("heard you")
    s.wait_turn_done()

    out = results(ctx)[0]
    assert out.startswith("quick\n"), out
    assert out.endswith("[exit 0]"), out
    assert "job" not in out, out


def test_a_job_that_ends_is_named_in_the_next_result(ctx):
    """The model learns a job ended without polling for it: the next tool
    result says so once, and the transcript does not show the note."""
    ctx.scenario(
        "tool=" + bash_for("sleep 0.3; echo one", 100)
        + ",tool=" + bash("sleep 0.8; echo two")
        + ",tool=" + bash("echo three") + ",final_text=noted"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="5000")
    s.submit("run things")
    s.wait_text("noted")
    s.wait_turn_done()

    detached, second, third = results(ctx)
    assert "still running as job 1" in detached, detached
    assert second.startswith("two\n"), second
    assert "[jobs ended: job 1 exit 0 after" in second, second
    assert "jobs ended" not in third, third
    assert "jobs ended" not in s.text(), s.text()


def test_a_job_the_job_tool_reported_is_not_named_again(ctx):
    """A job whose end the job tool already gave is not repeated as a note."""
    ctx.scenario(
        "tool=" + bash("sleep 0.4; echo late") + ",tool=" + job(id=1)
        + ",tool=" + bash("echo after") + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200")
    s.submit("run something slow")
    s.wait_text("followed")
    s.wait_turn_done()

    followed, after = results(ctx)[1], results(ctx)[2]
    assert "[job 1 exit 0" in followed, followed
    assert "jobs ended" not in followed, followed
    assert "jobs ended" not in after, after


def test_a_call_can_hand_the_turn_back_sooner(ctx):
    """A caller that knows the command is slow detaches it on its own terms,
    well inside the configured deadline."""
    ctx.scenario(
        "tool=" + bash_for("sleep 1; echo late", 200) + ",tool=" + job(id=1)
        + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000")
    s.submit("start the slow one")
    s.wait_text("followed")
    s.wait_turn_done()

    detached, followed = results(ctx)[0], results(ctx)[1]
    assert "still running as job 1" in detached, detached
    assert "late" in followed, followed
    assert "[job 1 exit 0" in followed, followed


def test_a_call_cannot_hold_the_turn_longer(ctx):
    """The deadline is a ceiling: a longer wait is granted as the ceiling.
    Refusing it would cost a round and the command runs either way."""
    ctx.scenario(
        "tool=" + bash_for("sleep 1; echo late", 60000)
        + ",tool=" + job(id=1) + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="300")
    s.submit("wait as long as you like")
    s.wait_text("followed")
    s.wait_turn_done()

    detached, followed = results(ctx)[0], results(ctx)[1]
    assert not detached.startswith("ERROR:"), detached
    assert "still running as job 1" in detached, detached
    assert "late" in followed, followed


def test_a_job_wait_past_the_maximum_is_granted_as_the_maximum(ctx):
    """The job tool clamps the same way, so a wildly long wait still answers
    the moment the job ends."""
    ctx.scenario(
        "tool=" + bash("sleep 0.5; echo late") + ",tool="
        + job(id=1, timeout_ms=999999999) + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200")
    s.submit("run something slow")
    s.wait_text("followed")
    s.wait_turn_done()

    followed = results(ctx)[1]
    assert not followed.startswith("ERROR:"), followed
    assert "[job 1 exit 0" in followed, followed


# The test build shortens the time the waits of one response share, which is
# a little under the provider's five-minute prompt cache in a real session.
ROUND_WAIT_MS = "2000"
SPENT = "this response's 2 seconds of waiting ran out"


def test_the_waits_of_one_response_share_one_time_limit(ctx):
    """Several waits in one response run one after another, and the next
    request waits for all of them. Together they stop at the round limit, so
    the request goes out while the prompt cache is still warm."""
    ctx.scenario(
        "tool=" + bash("sleep 60") + ",tool=" + job(id=1, timeout_ms=300)
        + ",tool=" + job(id=1, timeout_ms=10000) + ",tool="
        + job(id=1, timeout_ms=10000) + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200",
                  ARQAN_TEST_ROUND_WAIT_MS=ROUND_WAIT_MS)
    started = time.monotonic()
    s.submit("wait for it three times")
    s.wait_text("followed")
    took = time.monotonic() - started
    s.wait_turn_done()

    first, second, third = results(ctx)[1:4]
    assert took < 8.0, f"the waits held the next request for {took:.1f}s"
    assert "[job 1 still running after" in first, first
    assert "of waiting ran out" not in first, first
    assert re.search(r"\[job 1 still running after \d+s; " + SPENT + r"\]$",
                     second), second
    assert third.endswith("; " + SPENT + "]"), third


def test_a_command_becomes_a_job_at_the_round_limit(ctx):
    """A command that would outlast the round limit is detached at it, even
    with a longer shell deadline."""
    ctx.scenario("tool=" + bash("sleep 60") + ",final_text=followed")
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="60000",
                  ARQAN_TEST_ROUND_WAIT_MS=ROUND_WAIT_MS)
    started = time.monotonic()
    s.submit("run something slow")
    s.wait_text("followed")
    took = time.monotonic() - started
    s.wait_turn_done()

    detached = results(ctx)[0]
    assert took < 8.0, f"the command held the next request for {took:.1f}s"
    assert re.search(r"\[still running as job 1 after \d+s; " + SPENT + r"\]$",
                     detached), detached


def test_the_shared_waiting_time_is_in_the_descriptions(ctx):
    """The model reads the limit where it learns the tools, before a result
    first cuts a wait short."""
    ctx.scenario("final_text=done")
    s = ctx.spawn()
    s.submit("hello")
    s.wait_turn_done()

    tools = {t["function"]["name"]: t["function"]
             for t in ctx.mock.requests[0]["tools"]}
    shared = "The calls in one response share 280 seconds of waiting"
    assert shared in tools["bash"]["description"], tools["bash"]
    assert shared in tools["job"]["description"], tools["job"]
    assert "put one long wait in each response" in \
        tools["job"]["description"], tools["job"]


def test_background_and_waiting_for_any_job_are_in_the_descriptions(ctx):
    """The model learns it can start a job at once and collect whichever
    ends first."""
    ctx.scenario("final_text=done")
    s = ctx.spawn()
    s.submit("hello")
    s.wait_turn_done()

    tools = {t["function"]["name"]: t["function"]
             for t in ctx.mock.requests[0]["tools"]}
    props = tools["bash"]["parameters"]["properties"]
    assert props["background"]["type"] == "boolean", props
    assert "background" in tools["bash"]["description"], tools["bash"]
    assert "without an id" in tools["job"]["description"], tools["job"]


def test_a_quick_command_after_the_round_limit_still_finishes(ctx):
    """Past the limit, a command still gets a moment to finish, so a quick
    check does not turn into a job."""
    ctx.scenario(
        "tool=" + bash("sleep 60") + ",tool=" + job(id=1, timeout_ms=10000)
        + ",tool=" + bash("echo quick-check") + ",final_text=followed"
    )
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200",
                  ARQAN_TEST_ROUND_WAIT_MS=ROUND_WAIT_MS)
    s.submit("wait, then check")
    s.wait_text("followed")
    s.wait_turn_done()

    checked = results(ctx)[2]
    assert "quick-check" in checked, checked
    assert "[exit 0]" in checked, checked
    assert "still running as job" not in checked, checked


def test_no_deadline_means_no_per_call_deadline(ctx):
    """With detaching turned off, a call asking for it is told so."""
    ctx.scenario("tool=" + bash_for("echo hi", 100) + ",final_text=refused")
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="0")
    s.submit("detach this")
    s.wait_text("refused")
    s.wait_turn_done()

    out = results(ctx)[0]
    assert out.startswith("ERROR:"), out
    assert "timeout_ms is unavailable in this session: every command is " \
        "waited out" in out, out
    assert "shell_timeout_ms" not in out, out


def test_no_deadline_waits_out_a_command_past_the_round_limit(ctx):
    """Turning detaching off means every command is waited out, so the round
    limit does not detach one either."""
    ctx.scenario("tool=" + bash("sleep 2.5; echo waited-out")
                 + ",final_text=followed")
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="0",
                  ARQAN_TEST_ROUND_WAIT_MS=ROUND_WAIT_MS)
    s.submit("run it to the end")
    s.wait_text("followed")
    s.wait_turn_done()

    out = results(ctx)[0]
    assert "waited-out" in out, out
    assert "still running as job" not in out, out


def test_no_deadline_leaves_jobs_out_of_the_bash_description(ctx):
    """With nothing ever detached, bash offers no timeout_ms and no jobs."""
    ctx.scenario("final_text=done")
    s = ctx.spawn(ARQAN_SHELL_TIMEOUT_MS="0")
    s.submit("hello")
    s.wait_turn_done()

    bash = next(t["function"] for t in ctx.mock.requests[0]["tools"]
                if t["function"]["name"] == "bash")
    assert "timeout_ms" not in bash["parameters"]["properties"], bash
    assert "background" not in bash["parameters"]["properties"], bash
    assert "timeout_ms" not in bash["description"], bash["description"]
    assert " job" not in bash["description"], bash["description"]
    assert "every command is waited out" in bash["description"], \
        bash["description"]


def test_a_deadline_past_the_cache_window_is_refused(ctx):
    """The deadline exists to keep the model inside a prompt cache, so it
    cannot be set beyond one. Waiting longer than that is what 0 is for."""
    ctx.write_config("shell_timeout_ms = 900000\n")
    ctx.scenario("text=ok")
    out = ctx.run_cli("-p", "hello")
    assert "shell_timeout_ms" in out.stderr, out.stderr


def drainers_of(pid: int) -> list[int]:
    """Children of `pid` that run the same program: the forked drainers."""
    exe = os.readlink(f"/proc/{pid}/exe")
    out = []
    for entry in Path("/proc").iterdir():
        if not entry.name.isdigit():
            continue
        try:
            stat = (entry / "stat").read_text()
            ppid = int(stat.rsplit(")", 1)[1].split()[1])
            if ppid == pid and os.readlink(entry / "exe") == exe:
                out.append(int(entry.name))
        except (OSError, ValueError, IndexError):
            continue
    return out


def test_a_drainer_holds_only_its_pipe_and_log(ctx):
    """The drainer never execs, so it would otherwise keep every file the
    agent had open, the terminal and provider sockets included."""
    if not Path("/proc/self/fd").exists():
        return
    ctx.scenario("tool=" + bash("sleep 5") + ",final_text=detached")
    # The drainer is a fork, not dumpable either; the switch lets /proc show it.
    s = ctx.spawn(TMPDIR=str(ctx.work), ARQAN_SHELL_TIMEOUT_MS="200",
                  ARQAN_DUMPABLE="1")
    s.submit("run something slow")
    s.wait_text("detached")
    s.wait_turn_done()
    assert "still running as job 1" in results(ctx)[0], results(ctx)[0]

    drainers = drainers_of(s.proc.pid)
    assert len(drainers) == 1, drainers
    fd_dir = Path(f"/proc/{drainers[0]}/fd")
    targets = sorted(os.readlink(fd_dir / fd) for fd in os.listdir(fd_dir))
    assert targets.count("/dev/null") == 3, targets
    rest = [t for t in targets if t != "/dev/null"]
    assert len(rest) == 2, targets
    assert any(t.startswith("pipe:") for t in rest), targets
    assert any("arqan-bash-" in t for t in rest), targets
