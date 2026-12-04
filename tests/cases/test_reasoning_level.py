"""Alt-T and Alt-Shift-T, and /reasoning: the current model's reasoning
level, stepped forward and back from the composer without opening
/settings."""

from .test_provider import select_provider, write_provider


def model_with(ctx, profile: str):
    """A session on a stored provider whose model has `profile` set."""
    write_provider(ctx, "work", ctx.mock.base_url, key="sk", api="openai")
    with ctx.config_file().open("a") as f:
        f.write('[providers.work.models."mock-model"]\n' + profile)
    select_provider(ctx, "work")
    return ctx.spawn(ARQAN_BASE_URL=None, ARQAN_API_KEY=None, ARQAN_MODEL=None)


EFFORTS = "reasoning_efforts = low,high\nreasoning_effort = high\n"


def test_alt_t_steps_through_the_efforts_and_off(ctx):
    """The last effort wraps to Off, and Off to the first effort."""
    s = model_with(ctx, EFFORTS)
    s.key("alt-t")
    s.wait_text("reasoning effort: off")
    s.key("alt-t")
    s.wait_text("reasoning effort: low")
    ctx.scenario("text=ok")
    s.submit("hello")
    s.wait_turn_done()
    assert ctx.mock.requests[-1]["reasoning_effort"] == "low"


def test_alt_shift_t_steps_back(ctx):
    """Shift reverses: from the last effort back to the one before it, and
    from the first back through Off to the last."""
    s = model_with(ctx, EFFORTS)
    s.key("alt-T")
    s.wait_text("reasoning effort: low")
    s.key("alt-T")
    s.wait_text("reasoning effort: off")
    s.key("alt-T")
    s.wait_text("reasoning effort: high")


def test_the_command_steps_the_same_way(ctx):
    """Bare /reasoning steps forward, like Alt-T."""
    s = model_with(ctx, EFFORTS)
    s.submit("/reasoning")
    s.wait_text("reasoning effort: off")
    ctx.scenario("text=ok")
    s.submit("hello")
    s.wait_turn_done()
    assert "reasoning_effort" not in ctx.mock.requests[-1]


def test_the_command_takes_a_direction(ctx):
    """`/reasoning next` and `/reasoning prev` are the two keys spelled out."""
    s = model_with(ctx, EFFORTS)
    s.submit("/reasoning prev")
    s.wait_text("reasoning effort: low")
    s.submit("/reasoning next")
    s.wait_text("reasoning effort: high")
    s.submit("/reasoning sideways")
    s.wait_text("usage: /reasoning [next|prev]")


def test_the_stepped_level_survives_a_restart(ctx):
    """The level is written to the model's settings, as /settings does."""
    s = model_with(ctx, EFFORTS)
    s.key("alt-t")
    s.wait_text("reasoning effort: off")
    s.key("alt-t")
    s.wait_text("reasoning effort: low")
    s.submit("/exit")
    s.wait_exit()

    ctx.scenario("text=ok")
    again = ctx.spawn(ARQAN_BASE_URL=None, ARQAN_API_KEY=None,
                      ARQAN_MODEL=None)
    again.submit("hello")
    again.wait_turn_done()
    assert ctx.mock.requests[-1]["reasoning_effort"] == "low"


def test_a_model_with_only_budgets_steps_the_budget(ctx):
    """With no effort list, the key steps the thinking budgets instead."""
    s = model_with(ctx,
                   "thinking_budgets = 1024,4096\nthinking_budget = 1024\n")
    s.key("alt-t")
    s.wait_text("thinking budget: 4096")


def test_an_active_budget_is_stepped_over_a_kept_effort_list(ctx):
    """Choosing budgets in /model keeps the old effort list; the key steps
    the budgets the model uses."""
    s = model_with(ctx, "reasoning_efforts = low,high\n"
                        "thinking_budgets = 1024,4096\nthinking_budget = 1024\n")
    s.key("alt-t")
    s.wait_text("thinking budget: 4096")


def test_a_custom_template_is_not_reported_as_off(ctx):
    """With a request template, an empty level is not a reasoning state."""
    s = model_with(ctx, "reasoning_efforts = low,high\n"
                        "reasoning_template = {\"temperature\":1}\n")
    s.wait_for(lambda t: "mock-model \u00b7 build" in s.status_line(),
               "the status line without off")


def test_the_status_line_says_off_rather_than_dropping_the_field(ctx):
    """With the level off, the mode must not slide into the reasoning slot
    and read as one more level."""
    s = model_with(ctx, EFFORTS)
    s.wait_for(lambda t: "mock-model \u00b7 high \u00b7 build" in s.status_line(),
               "the high effort on the status line")
    s.key("alt-t")
    s.wait_for(lambda t: "mock-model \u00b7 off \u00b7 build" in s.status_line(),
               "off on the status line")


def test_an_active_budget_takes_the_place_of_off(ctx):
    """Off is shown only when no reasoning control is active at all."""
    s = model_with(ctx, "reasoning_efforts = low\nthinking_budgets = 1024\n"
                        "thinking_budget = 1024\n")
    s.wait_for(lambda t: "thinking 1024" in s.status_line(),
               "the budget on the status line")
    assert "\u00b7 off \u00b7" not in s.status_line(), s.status_line()


def test_a_model_without_levels_shows_no_reasoning_field(ctx):
    """No levels to step: the status line is as it was, with no off."""
    s = ctx.spawn()
    s.wait_for(lambda t: "mock-model \u00b7 build" in s.status_line(),
               "the plain status line")


def test_a_model_without_levels_says_how_to_add_them(ctx):
    """Nothing to step: the notice names the place to set them, and the draft
    is left alone."""
    s = ctx.spawn()
    s.type("half a thought").sync()
    s.key("alt-t")
    s.wait_text("no reasoning levels")
    assert s.composer_text() == "half a thought", s.composer_lines()


def test_the_level_holds_while_a_turn_runs(ctx):
    """The running turn reads the level, so the key waits for the prompt."""
    ctx.scenario("hold,text=done")
    s = model_with(ctx, EFFORTS)
    s.submit("go on")
    s.wait_activity("thinking")
    s.key("alt-t")
    s.wait_text("reasoning changes between turns")
    s.type("/reasoning prev").sync()
    s.key("enter")
    s.wait_text("/reasoning waits until the turn ends")
    s.wait_for(lambda t: s.composer_text() == "/reasoning prev",
               "the command to stay")
    s.key("ctrl-u").sync()
    ctx.mock.release()
    s.wait_turn_done()
    assert ctx.mock.requests[-1]["reasoning_effort"] == "high"
    ctx.scenario("text=ok")
    s.submit("again")
    s.wait_turn_done()
    assert ctx.mock.requests[-1]["reasoning_effort"] == "high"
