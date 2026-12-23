"""Where old tool output starts going out as notes.

`elide_at` is a percent of the context window. A large window wants a lower
one than a small window, so a model may set its own. These cases pin which of
the two is used, and that a long job in a large window holds at the point
instead of growing until it compacts.
"""

import hashlib
import json

LARGE = 100000
EARLY = 20
POINT = LARGE * EARLY // 100
NOTE = "older bash result elided"
# One round of the tool below, on the wire at four bytes a token.
ROUND = 2000
# How many positions the Anthropic API checks at and before a breakpoint.
LOOKBACK = 20


def configure(ctx, window=None, model_elide=None, **keys):
    lines = [f"{key} = {value}" for key, value in keys.items()]
    lines += [
        "[providers.work]",
        f"base_url = {ctx.mock.base_url}",
        "model = alpha",
        '[providers.work.models."alpha"]',
    ]
    if window is not None:
        lines.append(f"context_window = {window}")
    if model_elide is not None:
        lines.append(f"elide_at = {model_elide}")
    ctx.write_config("\n".join(lines) + "\n")
    state = ctx.state_file()
    state.parent.mkdir(parents=True, exist_ok=True)
    state.write_text("provider = work\n")


def spawn(ctx, **env):
    return ctx.spawn(ARQAN_MODEL="alpha", ARQAN_BASE_URL=None,
                     ARQAN_API_KEY=None, **env)


def work(ctx, s, rounds):
    """One turn of `rounds` calls that each print about 7 KB."""
    ctx.write_file("big.txt", "".join(f"line {i:04d}\n" for i in range(700)))
    args = json.dumps({"command": "cat big.txt", "description": "print the file"})
    ctx.scenario(f"tool=bash:{args},tool_rounds={rounds},text=ok,"
                 "final_text=finished")
    s.submit("go")
    s.wait_for(lambda _: len(ctx.mock.requests) > rounds, "every round",
               timeout=60)
    s.wait_turn_done()


def tokens(request):
    return len(json.dumps(request["messages"])) // 4


def elided(ctx):
    """The requests that carried a note, by their place in the session."""
    return [i for i, r in enumerate(ctx.mock.requests)
            if NOTE in json.dumps(r["messages"])]


def compacted(ctx):
    return any("context checkpoint" in str(r["messages"][0]["content"])
               for r in ctx.mock.requests)


def test_a_long_job_in_a_large_window_holds_at_the_point(ctx):
    """Sixty rounds print more than the window holds. No request passes the
    point by more than the round that crossed it, and nothing compacts."""
    configure(ctx, window=LARGE, elide_at=EARLY)
    s = spawn(ctx)
    work(ctx, s, 60)
    assert 60 * ROUND > LARGE, "the job fits in the window"

    sizes = [tokens(r) for r in ctx.mock.requests]
    first = elided(ctx)[0]
    assert max(sizes[:first]) < POINT + ROUND, sizes
    assert sizes[first - 1] > POINT - 2 * ROUND, sizes
    assert max(sizes) < POINT + 2 * ROUND, sizes
    assert not compacted(ctx), sizes


def test_a_long_job_with_many_calls_a_round_is_not_cut_short(ctx):
    """A job held at its point goes on for as long as the window lasts, so the
    message limit must not end it first."""
    configure(ctx, window=1000000, elide_at=EARLY)
    s = spawn(ctx)
    calls = ",".join(['tool=bash:{"command":"true","description":"check"}'] * 16)
    ctx.scenario(f"{calls},tool_rounds=150,text=ok,final_text=finished")
    s.submit("go")
    s.wait_turn_done(timeout=60)
    assert "conversation is full" not in s.text(), s.text()
    assert "finished" in s.text(), s.text()


def test_the_point_holds_between_advances(ctx):
    """Only an advance rewrites what was sent, and a point under pressure
    still waits until there is enough to free."""
    configure(ctx, window=LARGE, elide_at=EARLY)
    s = spawn(ctx)
    work(ctx, s, 40)

    sent = [r["messages"] for r in ctx.mock.requests]
    rewrites = sum(1 for older, newer in zip(sent, sent[1:])
                   if newer[:len(older)] != older)
    assert 1 <= rewrites <= 8, rewrites


def test_the_default_does_not_elide_that_early(ctx):
    """The default is still three quarters of the window."""
    configure(ctx, window=LARGE)
    s = spawn(ctx)
    work(ctx, s, 16)
    assert tokens(ctx.mock.requests[-1]) > POINT + ROUND, "too little was sent"
    assert not elided(ctx), elided(ctx)


def positions(body):
    """The prefix of a request at each place a cache entry may sit: its text,
    its size in tokens and whether a breakpoint is there. A run of calls, or
    of results, is one place."""
    blocks = [("system", b) for b in body.get("system") or []]
    for m in body["messages"]:
        content = m["content"]
        if isinstance(content, str):
            content = [{"type": "text", "text": content}]
        blocks += [(m["role"], b) for b in content]
    digest, size, out, last = hashlib.sha1(), 0, [], None
    for role, block in blocks:
        text = role + json.dumps(
            {k: v for k, v in block.items() if k != "cache_control"})
        digest.update(text.encode())
        size += len(text) // 4
        row = [digest.hexdigest(), size, "cache_control" in block]
        if block["type"] == last and last in ("tool_use", "tool_result"):
            row[2] = row[2] or out[-1][2]
            out[-1] = row
        else:
            out.append(row)
        last = block["type"]
    return out


def cache_writes(requests):
    """The tokens each request adds to the cache. A breakpoint reads back the
    newest entry an earlier request left within its lookback."""
    entries, writes = set(), []
    for body in requests:
        rows = positions(body)
        marks = [i for i, row in enumerate(rows) if row[2]]
        read = 0
        for mark in marks:
            for i in range(mark, max(-1, mark - LOOKBACK), -1):
                if rows[i][0] in entries:
                    read = max(read, rows[i][1])
                    break
        entries.update(rows[i][0] for i in marks)
        writes.append(rows[marks[-1]][1] - read)
    return writes


def advances(requests):
    """The requests that carry more notes than the one before them."""
    notes = [json.dumps(r["messages"]).count(NOTE) for r in requests]
    return [i for i in range(1, len(notes)) if notes[i] > notes[i - 1]]


def past_the_point(ctx, tools, rounds):
    """A job whose prose alone is past the point, so every advance has only
    new tool output to free."""
    configure(ctx, window=LARGE, elide_at=EARLY)
    s = spawn(ctx, ARQAN_API="anthropic")
    ctx.scenario("words=20000")
    s.submit("write at length")
    s.wait_turn_done()
    ctx.scenario(f"{tools},tool_rounds={rounds},text=ok,final_text=finished")
    s.submit("go")
    s.wait_turn_done(timeout=60)
    return ctx.mock.requests


def small_output(ctx):
    ctx.write_file("small.txt", "".join(f"line {i:04d}\n" for i in range(80)))
    return json.dumps({"command": "cat small.txt", "description": "print it"})


def test_an_advance_past_the_point_is_rare_and_rewrites_only_the_tail(ctx):
    """Prose is never elided, so a job can sit past its point for good. It
    advances once enough new output is stale, not on every call, and reads
    back everything under the boundary it leaves.

    The new boundary is further from the old one than the API looks back, so
    the old one needs a breakpoint of its own on that request."""
    sent = past_the_point(ctx, f"tool=bash:{small_output(ctx)}", 80)
    moved = advances(sent)
    writes = cache_writes(sent)
    assert 3 <= len(moved) <= 6, moved
    assert min(positions(sent[i])[-1][1] for i in moved) > 25000, "no prose"
    assert max(writes[i] for i in moved[1:]) < 8000, (moved, writes)
    still = [w for i, w in enumerate(writes) if i > 2 and i not in moved]
    assert max(still) < 1000, writes


def step_list():
    items = [{"text": f"step number {i:02d} of the long piece of work",
              "status": "in_progress" if i == 0 else "pending"}
             for i in range(8)]
    plan = json.dumps({"items": items})
    assert len(plan) > 512, "the case needs a list long enough to cut"
    return plan


def test_a_later_step_list_does_not_rewrite_an_older_one(ctx):
    """A list that went out whole under the boundary stays whole when a much
    later one passes it too: cutting it then rewrites the prefix the advance
    reads back."""
    configure(ctx, window=LARGE, elide_at=EARLY)
    s = spawn(ctx, ARQAN_API="anthropic")
    ctx.scenario("words=20000")
    s.submit("write at length")
    s.wait_turn_done()
    output, plan = small_output(ctx), step_list()
    for _ in range(4):
        ctx.scenario(f"tool=todo:{plan},tool=bash:{output},final_text=planned")
        s.submit("plan")
        s.wait_turn_done()
        ctx.scenario(f"tool=bash:{output},tool_rounds=20,text=ok,"
                     "final_text=finished")
        s.submit("go")
        s.wait_turn_done(timeout=60)
    sent = ctx.mock.requests
    moved = advances(sent)
    writes = cache_writes(sent)
    assert len(moved) >= 3, moved
    assert max(writes[i] for i in moved[1:]) < 8000, (moved, writes)


def test_step_lists_replaced_within_a_few_rounds_are_cut(ctx):
    """Only the newest list is a plan. A job that updates it every round would
    otherwise carry one copy a round for good."""
    sent = past_the_point(
        ctx, f"tool=bash:{small_output(ctx)},tool=todo:{step_list()}", 40)
    moved = advances(sent)
    writes = cache_writes(sent)
    whole = json.dumps(sent[-1]["messages"]).count("step number 07")
    assert 1 <= whole <= 20, whole
    assert max(writes[i] for i in moved[1:]) < 15000, (moved, writes)


def test_an_early_share_of_a_large_window_is_not_held_back(ctx):
    """The least an advance frees is a share of the point. As a share of the
    window it kept `elide_at = 20` waiting until half of it was old output,
    which a long prompt pushes well past the point."""
    configure(ctx, window=LARGE, elide_at=EARLY)
    s = spawn(ctx, ARQAN_SYSTEM_PROMPT="x" * 40000)
    work(ctx, s, 16)
    sizes = [tokens(r) for r in ctx.mock.requests]
    assert elided(ctx), sizes
    assert sizes[elided(ctx)[0] - 1] < POINT + 2 * ROUND, sizes


def test_a_model_elides_earlier_than_the_rest(ctx):
    """The model's section replaces the shared percent for that model."""
    configure(ctx, window=LARGE, model_elide=EARLY)
    s = spawn(ctx)
    work(ctx, s, 16)
    assert elided(ctx), [tokens(r) for r in ctx.mock.requests]


def test_a_model_elides_later_than_the_rest(ctx):
    configure(ctx, window=LARGE, elide_at=EARLY, model_elide=75)
    s = spawn(ctx)
    work(ctx, s, 16)
    assert not elided(ctx), elided(ctx)


def test_the_environment_beats_the_model(ctx):
    """The model's section is part of its provider's, which the environment
    overrides for every other setting."""
    configure(ctx, window=LARGE, model_elide=EARLY)
    s = spawn(ctx, ARQAN_ELIDE_AT="75")
    s.open_settings().settings_select("Elide at")
    assert "75%" in s.popup_selected(), s.popup_selected()
    assert "for this model" not in s.popup_selected(), s.popup_selected()
    s.key("esc").sync()
    work(ctx, s, 16)
    assert not elided(ctx), elided(ctx)


def test_a_switch_of_model_switches_the_percent(ctx):
    configure(ctx, window=LARGE, model_elide=EARLY)
    s = spawn(ctx)
    ctx.scenario("models=alpha|beta,text=ok")
    s.submit("/model")
    s.wait_text("beta")
    s.key("down").sync()
    s.key("enter")
    s.wait_text("model: beta")
    s.open_settings().settings_select("Elide at")
    assert "75%" in s.popup_selected(), s.popup_selected()
    assert "for this model" not in s.popup_selected(), s.popup_selected()


def test_a_percent_that_cannot_work_is_reported_and_dropped(ctx):
    """The model's own is checked as the shared one is, and each is reported
    once."""
    ctx.scenario("text=ok")
    for value, said in (
        ("19", "is not a value it takes"),
        ("200000", "is not a value it takes"),
        ('"20%"', "is not a value it takes"),
        ("85", "it must be below compact_at 85"),
    ):
        for keys in ({"elide_at": value}, {"model_elide": value}):
            configure(ctx, window=LARGE, **keys)
            out = ctx.run_cli("-p", "hi", ARQAN_MODEL="alpha",
                              ARQAN_BASE_URL=None, ARQAN_API_KEY=None)
            assert out.returncode == 0, out
            assert out.stderr.count("ignoring elide_at") == 1, (keys, out.stderr)
            assert said in out.stderr, (keys, out.stderr)


def test_a_dropped_model_percent_falls_back_to_the_shared_one(ctx):
    for value in (5, 90):
        configure(ctx, window=LARGE, elide_at=40, model_elide=value)
        s = spawn(ctx)
        s.open_settings().settings_select("Elide at")
        assert "40%" in s.popup_selected(), s.popup_selected()
        assert "for this model" not in s.popup_selected(), s.popup_selected()


def test_the_settings_row_steps_the_shared_percent(ctx):
    """It stays below the percent that compacts."""
    configure(ctx, window=LARGE)
    s = spawn(ctx)
    s.open_settings().settings_select("Elide at")
    assert "75%" in s.popup_selected(), s.popup_selected()
    s.key("left").sync()
    s.wait_for(lambda t: "70%" in s.popup_selected(), "one step down")
    assert ctx.state()["elide_at"] == "70", ctx.state()
    s.key("right", "right", "right", "right").sync()
    s.wait_for(lambda t: "80%" in s.popup_selected(), "the highest step")
    assert ctx.state()["elide_at"] == "80", ctx.state()


def test_stepping_up_never_lowers_the_percent(ctx):
    configure(ctx, window=LARGE, elide_at=83)
    s = spawn(ctx)
    s.open_settings().settings_select("Elide at")
    s.key("right").sync()
    assert "83%" in s.popup_selected(), s.popup_selected()


def test_the_settings_row_says_when_compaction_comes_first(ctx):
    configure(ctx, window=LARGE)
    s = spawn(ctx)
    s.open_settings().settings_select("Compact at")
    s.key("left", "left").sync()
    s.wait_for(lambda t: "75%" in s.popup_selected(), "two steps down")
    s.settings_select("Elide at")
    assert "75% (compacts first)" in s.popup_selected(), s.popup_selected()


def test_the_settings_row_changes_the_percent_in_force(ctx):
    """A model with its own percent is stepped there: changing a shared one
    the model ignores would look like a dead key."""
    configure(ctx, window=LARGE, elide_at=60, model_elide=EARLY)
    s = spawn(ctx)
    s.open_settings().settings_select("Elide at")
    assert "20% for this model" in s.popup_selected(), s.popup_selected()
    s.key("right").sync()
    s.wait_for(lambda t: "25%" in s.popup_selected(), "one step up")
    config = ctx.settings(ctx.config_file())
    assert config['providers.work.models."alpha"'] == {
        "context_window": str(LARGE), "elide_at": "25"}, config
    assert config[""]["elide_at"] == "60", config
    assert "elide_at" not in ctx.state(), ctx.state()


def open_model_settings(ctx, s):
    ctx.scenario("models=alpha,text=ok")
    s.submit("/model")
    s.wait_text("alpha")
    s.wait_for(lambda t: "alpha" in s.popup_selected(), "the model list")
    s.key("ctrl-e")
    s.wait_text("context window")


def answer_model_settings(s, elide):
    s.key("enter")
    s.wait_text("elide old tool output at")
    s.type(elide).key("enter")
    s.wait_text("Named efforts")
    s.key("enter")


def test_the_model_settings_ask_for_the_percent(ctx):
    """It is asked beside the window it is a share of, and applies at once."""
    configure(ctx, window=LARGE)
    s = spawn(ctx)
    open_model_settings(ctx, s)
    answer_model_settings(s, str(EARLY))
    s.wait_text("model settings saved")
    config = ctx.settings(ctx.config_file())
    assert config['providers.work.models."alpha"'] == {
        "context_window": str(LARGE), "elide_at": str(EARLY)}, config

    work(ctx, s, 16)
    assert elided(ctx), [tokens(r) for r in ctx.mock.requests]


def test_the_model_settings_refuse_a_percent_that_cannot_work(ctx):
    for value in ("5", "90"):
        configure(ctx, window=LARGE)
        s = spawn(ctx)
        open_model_settings(ctx, s)
        answer_model_settings(s, value)
        s.wait_text("elide_at must be at least 20 and below compact_at (85)")
        config = ctx.settings(ctx.config_file())
        assert config['providers.work.models."alpha"'] == {
            "context_window": str(LARGE)}, config


