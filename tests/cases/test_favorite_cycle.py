"""Alt-M and Alt-Shift-M, and `/model next|prev`: the favorite models from
/model, stepped forward and back from the composer without opening the
picker or listing any provider."""

from tests.cases.test_model import two_providers


def pinned(ctx, mock="", spare="", disabled=()):
    """`mock` serving alpha, with favorites pinned under each provider."""
    two_providers(ctx, pins=spare, disabled=disabled)
    if mock:
        with ctx.state_file().open("a") as f:
            f.write(f"\n[favorites.mock]\nmodels = {mock}\n")
    return ctx.spawn(ARQAN_MODEL=None, ARQAN_BASE_URL=None, ARQAN_API_KEY=None)


def test_alt_m_steps_through_the_favorites_and_wraps(ctx):
    """In pin order, provider by provider, and back to the first."""
    s = pinned(ctx, mock="alpha,beta", spare="gamma")
    s.key("alt-m")
    s.wait_text("model: beta @ mock")
    s.key("alt-m")
    s.wait_text("model: gamma @ spare")
    s.key("alt-m")
    s.wait_text("model: alpha @ mock")
    ctx.scenario("text=ok")
    s.submit("hello")
    s.wait_turn_done()
    assert ctx.mock.requests[-1]["model"] == "alpha"


def test_alt_shift_m_steps_back(ctx):
    """Shift reverses, and wraps from the first favorite to the last."""
    s = pinned(ctx, mock="alpha,beta", spare="gamma")
    s.key("alt-M")
    s.wait_text("model: gamma @ spare")
    s.key("alt-M")
    s.wait_text("model: beta @ mock")
    assert s.status_field(1) == "beta", s.status_line()


def test_a_model_that_is_not_a_favorite_starts_at_either_end(ctx):
    """Forward goes to the first favorite, back to the last."""
    s = pinned(ctx, mock="beta,gamma")
    s.key("alt-m")
    s.wait_text("model: beta @ mock")
    s.submit("/exit")
    s.wait_exit()
    again = pinned(ctx, mock="beta,gamma")
    again.key("alt-M")
    again.wait_text("model: gamma @ mock")


def test_the_command_takes_a_direction(ctx):
    """`/model next` and `/model prev` are the two keys spelled out."""
    s = pinned(ctx, mock="alpha,beta,gamma")
    s.submit("/model prev")
    s.wait_text("model: gamma @ mock")
    s.submit("/model next")
    s.wait_text("model: alpha @ mock")
    s.submit("/model sideways")
    s.wait_text("usage: /model [next|prev]")


def test_the_chosen_favorite_survives_a_restart(ctx):
    """The new model is saved, as a pick in /model is."""
    s = pinned(ctx, mock="alpha,beta")
    s.key("alt-m")
    s.wait_text("model: beta @ mock")
    s.submit("/exit")
    s.wait_exit()
    state = ctx.settings(ctx.state_file())
    assert state[""].get("model") == "beta", state


def test_a_disabled_provider_is_skipped(ctx):
    """A favorite whose provider is off is not stepped onto."""
    s = pinned(ctx, mock="alpha,beta", spare="gamma", disabled=("spare",))
    s.key("alt-m")
    s.wait_text("model: beta @ mock")
    s.key("alt-m")
    s.wait_text("model: alpha @ mock")


def test_no_favorites_says_how_to_pin_one(ctx):
    """Nothing to step: the notice names the picker key, and the draft is
    left alone."""
    s = pinned(ctx)
    s.type("half a thought").sync()
    s.key("alt-m")
    s.wait_text("no favorite models")
    assert s.composer_text() == "half a thought", s.composer_lines()
    assert s.status_field(1) == "alpha", s.status_line()


def test_the_only_favorite_in_use_says_so(ctx):
    """One favorite, already chosen: nothing to step to."""
    s = pinned(ctx, mock="alpha")
    s.key("alt-m")
    s.wait_text("the only favorite model")


def test_the_model_holds_while_a_turn_runs(ctx):
    """The running turn reads the model, so the key waits for the prompt."""
    ctx.scenario("hold,text=done")
    s = pinned(ctx, mock="alpha,beta")
    s.submit("go on")
    s.wait_activity("thinking")
    s.key("alt-m")
    s.wait_text("the model changes between turns")
    s.type("/model next").sync()
    s.key("enter")
    s.wait_text("/model waits until the turn ends")
    s.wait_for(lambda t: s.composer_text() == "/model next",
               "the command to stay")
    s.key("ctrl-u").sync()
    ctx.mock.release()
    s.wait_turn_done()
    assert s.status_field(1) == "alpha", s.status_line()
