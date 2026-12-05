"""Tool calls: the agent loop, transcript rendering and the follow-up turn."""

import json
import stat

from .test_image import png


def test_read_tool_round_trip(ctx):
    """A read call runs, shows in the transcript and is fed back to the model."""
    ctx.write_file("notes.txt", "hello from disk\n")
    # usage is pinned so the golden's token counter does not move with the
    # exact byte length of the serialised conversation
    ctx.scenario(
        'tool=read:{"path":"notes.txt"},final_text=I+read+the+file.,usage=200/12'
    )
    s = ctx.spawn()
    s.submit("what is in notes.txt?")
    s.wait_text("I read the file.")
    s.wait_turn_done()

    text = s.text()
    assert "\u25c6  read notes.txt" in text, text
    assert "{" not in text, text          # no JSON arguments on screen
    assert "\u2514\u2500 1 line" in text, text
    assert "hello from disk" in text, text
    ctx.check_screen(s)

    # two provider calls: the tool request, then the follow-up with its result
    assert len(ctx.mock.requests) == 2, ctx.mock.requests
    assert ctx.mock.tool_results() == ["hello from disk\n"], ctx.mock.tool_results()


def test_tool_call_is_replayed_to_the_provider(ctx):
    """The follow-up request carries the assistant tool_call and its result."""
    ctx.write_file("a.txt", "content A")
    ctx.scenario('tool=read:{"path":"a.txt"},final_text=done')
    s = ctx.spawn()
    s.submit("read a.txt")
    s.wait_text("done")
    s.wait_turn_done()

    messages = ctx.mock.requests[-1]["messages"]
    roles = [m["role"] for m in messages]
    assert roles == ["system", "user", "assistant", "tool"], roles
    call = messages[2]["tool_calls"][0]
    assert call["type"] == "function"
    assert call["function"]["name"] == "read"
    assert json.loads(call["function"]["arguments"]) == {"path": "a.txt"}
    assert messages[3]["tool_call_id"] == call["id"]
    assert messages[3]["content"] == "content A"


def test_tool_call_without_an_id_still_runs(ctx):
    """An OpenAI-compatible server may omit the call id; the round still runs.

    An absent id reaches the conversation as an empty Str with a NULL pointer,
    which duplicating into the persistent arena used to copy from NULL.
    """
    ctx.write_file("a.txt", "content A")
    ctx.scenario('tool=read:{"path":"a.txt"},tool_ids=0,final_text=done')
    s = ctx.spawn()
    s.submit("read a.txt")
    s.wait_text("done")
    s.wait_turn_done()

    assert ctx.mock.tool_results() == ["content A"], ctx.mock.tool_results()
    messages = ctx.mock.requests[-1]["messages"]
    assert [m["role"] for m in messages] == ["system", "user", "assistant", "tool"]
    assert messages[2]["tool_calls"][0].get("id", "") == ""
    assert messages[3]["tool_call_id"] == ""


def test_write_tool_shows_the_whole_content(ctx):
    """A write shows the path and every line it writes, unclipped, not JSON."""
    wide = "w" * 230 + " end of the wide line"
    body = "".join(f"line {i}\n" for i in range(12)) + wide + "\n"
    args = json.dumps({"path": "long.txt", "content": body})
    ctx.scenario(f"tool=write:{args},final_text=written")
    s = ctx.spawn(cols=300, rows=40)
    s.submit("write a file")
    s.wait_text("written")
    s.wait_turn_done()

    text = s.text()
    rows = [row.rstrip() for row in text.splitlines()]
    assert "\u25c6  write long.txt" in text, text
    for i in range(12):
        assert any(row.endswith(f"\u2502 line {i}") for row in rows), text
    assert "\u2502 " + wide in text, text
    assert " ..." not in text, text
    assert "more lines" not in text, text
    assert "show less" not in text, text
    assert "show in full" not in text, text
    assert "\u2514\u2500 wrote" in text, text


def patch_call(diff, **kw):
    """A scenario running one patch call over `diff`."""
    args = json.dumps({"patch": diff})
    rest = ",".join(f"{k}={v}" for k, v in kw.items())
    return f"tool=patch:{args}" + (f",{rest}" if rest else "")


def test_patch_shows_the_diff_it_applies(ctx):
    """A patch call reads as its hunks, coloured by their markers."""
    ctx.write_file("diff.txt", "keep\nold one\nkeep\n")
    diff = (
        "--- a/diff.txt\n+++ b/diff.txt\n@@ -1,3 +1,3 @@\n"
        " keep\n-old one\n+new one\n keep\n"
    )
    ctx.scenario(patch_call(diff, final_text="patched"))
    s = ctx.spawn()
    s.submit("patch it")
    s.wait_text("patched")
    s.wait_turn_done()

    text = s.text()
    assert "\u25c6  patch diff.txt" in text, text
    assert "\u2502 2 -old one" in text, text
    assert "\u2502 2 +new one" in text, text
    old_row = s.screen.find_row("\u2502 2 -old one")
    old_col = s.screen.row_text(old_row).index("-old one")
    new_row = s.screen.find_row("\u2502 2 +new one")
    new_col = s.screen.row_text(new_row).index("+new one")
    assert s.screen.attr_at(old_row, old_col).fg == 203
    assert s.screen.attr_at(new_row, new_col).fg == 114
    assert s.screen.attr_at(old_row, old_col + 1).fg == 253
    assert s.screen.attr_at(new_row, new_col + 1).fg == 253
    assert s.screen.attr_at(old_row, old_col).bg == 52
    assert s.screen.attr_at(old_row, old_col + 4).bg == 52
    assert s.screen.attr_at(new_row, new_col).bg == 22
    assert s.screen.attr_at(new_row, new_col + 4).bg == 22


def test_patch_of_one_file_drops_its_file_header(ctx):
    """The call title names the file, so its ---/+++ rows are not repeated."""
    ctx.write_file("diff.txt", "keep\nold one\nkeep\n")
    diff = (
        "--- a/diff.txt\n+++ b/diff.txt\n@@ -1,3 +1,3 @@\n"
        " keep\n-old one\n+new one\n keep\n"
    )
    ctx.scenario(patch_call(diff, final_text="patched"))
    s = ctx.spawn()
    s.submit("patch it")
    s.wait_text("patched")
    s.wait_turn_done()

    text = s.text()
    assert "\u25c6  patch diff.txt" in text, text
    assert "--- a/diff.txt" not in text, text
    assert "+++ b/diff.txt" not in text, text
    head_row = s.screen.find_row("\u2502   @@ -1,3 +1,3 @@")
    assert s.screen.find_row("\u25c6  patch diff.txt") == head_row - 1


def test_patch_of_one_file_drops_git_and_envelope_headers(ctx):
    """git's preamble and the envelope's own lines fold away for one file."""
    ctx.write_file("one.txt", "keep\nold\n")
    ctx.write_file("two.txt", "keep\nold\n")
    git = (
        "diff --git a/one.txt b/one.txt\nindex 1111111..2222222 100644\n"
        "--- a/one.txt\n+++ b/one.txt\n@@ -1,2 +1,2 @@\n keep\n-old\n+new\n"
    )
    envelope = (
        "*** Begin Patch\n*** Update File: two.txt\n@@\n"
        " keep\n-old\n+new\n*** End Patch\n"
    )
    ctx.scenario(
        "tool=patch:" + json.dumps({"patch": git})
        + ",tool=patch:" + json.dumps({"patch": envelope})
        + ",final_text=patched"
    )
    s = ctx.spawn(rows=40)
    s.submit("patch them")
    s.wait_text("patched")
    s.wait_turn_done()

    text = s.text()
    assert "\u25c6  patch one.txt" in text, text
    assert "\u25c6  patch two.txt" in text, text
    for gone in ("diff --git", "index 1111111", "--- a/one.txt",
                 "+++ b/one.txt", "*** Begin Patch", "*** Update File",
                 "*** End Patch"):
        assert gone not in text, text
    assert "\u2502   @@ -1,2 +1,2 @@" in text, text
    assert "\u2502   @@" in text, text


def test_patch_of_several_files_heads_each_file_once(ctx):
    """Each file of a multi-file patch gets one row naming it."""
    ctx.write_file("one.txt", "old\n")
    ctx.write_file("two.txt", "old\n")
    diff = (
        "--- a/one.txt\n+++ b/one.txt\n@@ -1 +1 @@\n-old\n+new\n"
        "--- a/two.txt\n+++ b/two.txt\n@@ -1 +1 @@\n-old\n+new\n"
    )
    ctx.scenario(patch_call(diff, final_text="patched"))
    s = ctx.spawn(rows=40)
    s.submit("patch them")
    s.wait_text("patched")
    s.wait_turn_done()

    text = s.text()
    assert "\u25c6  patch one.txt +1 more" in text, text
    assert "--- a/" not in text, text
    assert "+++ b/" not in text, text
    for name in ("one.txt", "two.txt"):
        row = s.screen.find_row("\u2502 " + name)
        col = s.screen.row_text(row).index(name)
        assert s.screen.attr_at(row, col).fg == 81
        assert s.screen.row_text(row + 1).strip() == "\u2502   @@ -1 +1 @@"


def test_patch_context_lines_are_dimmed(ctx):
    """Unchanged lines step back so the changed ones stand out."""
    ctx.write_file("dim.txt", "keep\nold one\nkeep\n")
    diff = (
        "--- a/dim.txt\n+++ b/dim.txt\n@@ -1,3 +1,3 @@\n"
        " keep\n-old one\n+new one\n keep\n"
    )
    ctx.scenario(patch_call(diff, final_text="patched"))
    s = ctx.spawn()
    s.submit("patch it")
    s.wait_text("patched")
    s.wait_turn_done()

    row = s.screen.find_row("\u2502 1  keep")
    col = s.screen.row_text(row).index("keep")
    assert s.screen.attr_at(row, col).fg == 245
    assert s.screen.attr_at(row, col).bg is None


def test_patch_marks_the_changed_words_of_a_paired_line(ctx):
    """A removed line and the line that replaces it mark only what differs."""
    ctx.write_file("word.txt", "call(alpha, beta);\n")
    diff = (
        "--- a/word.txt\n+++ b/word.txt\n@@ -1 +1 @@\n"
        "-call(alpha, beta);\n+call(alpha, gamma);\n"
    )
    ctx.scenario(patch_call(diff, final_text="patched"))
    s = ctx.spawn(cols=44)
    s.submit("patch it")
    s.wait_text("patched")
    s.wait_turn_done()

    old_row = s.screen.find_row("\u2502 1 -call(alpha, beta);")
    old = s.screen.row_text(old_row)
    new_row = s.screen.find_row("\u2502 1 +call(alpha, gamma);")
    new = s.screen.row_text(new_row)
    for i in range(old.index("beta"), old.index("beta") + 4):
        assert s.screen.attr_at(old_row, i).bg == 88, i
    for i in range(new.index("gamma"), new.index("gamma") + 5):
        assert s.screen.attr_at(new_row, i).bg == 28, i
    assert s.screen.attr_at(old_row, old.index("alpha")).bg == 52
    assert s.screen.attr_at(old_row, old.index(");")).bg == 52
    assert s.screen.attr_at(new_row, new.index("alpha")).bg == 22
    assert s.screen.attr_at(new_row, new.index(");")).bg == 22
    assert s.screen.attr_at(new_row, len(new.rstrip()) + 2).bg == 22


def test_patch_does_not_mark_words_without_a_clear_pair(ctx):
    """A rewritten line, or blocks of unequal length, keep the plain tint."""
    ctx.write_file("pair.txt", "one two three\nkeep\nfirst\nsecond\n")
    diff = (
        "--- a/pair.txt\n+++ b/pair.txt\n@@ -1,4 +1,3 @@\n"
        "-one two three\n+four five six\n keep\n"
        "-first\n-second\n+first and second\n"
    )
    ctx.scenario(patch_call(diff, final_text="patched"))
    s = ctx.spawn()
    s.submit("patch it")
    s.wait_text("patched")
    s.wait_turn_done()

    for number, needle, bg in ((1, "-one two three", 52),
                               (1, "+four five six", 22),
                               (3, "-first", 52), (4, "-second", 52),
                               (3, "+first and second", 22)):
        row = s.screen.find_row(f"\u2502 {number} {needle}")
        start = s.screen.row_text(row).index(needle)
        for i in range(start, start + len(needle)):
            assert s.screen.attr_at(row, i).bg == bg, (needle, i)


def indent_patch(ctx, name, before, diff, cols=44, **env):
    """Run one patch over `name`, holding `before`, in a terminal `cols` wide."""
    ctx.write_file(name, before)
    ctx.scenario(patch_call(diff, final_text="patched"))
    s = ctx.spawn(cols=cols, rows=40, **env)
    s.submit("patch it")
    s.wait_text("patched")
    s.wait_turn_done()
    return s


def test_patch_drops_the_indent_its_hunk_shares(ctx):
    """A deep hunk shows from its shallowest line; its header names the cut."""
    before = '        if (ready) {\n            start("first job");\n        }\n'
    diff = (
        "--- a/deep.c\n+++ b/deep.c\n@@ -1,3 +1,5 @@\n"
        "         if (ready) {\n"
        '-            start("first job");\n'
        '+            start("second job");\n'
        "         }\n"
        "+\n"
        "+        report();\n"
    )
    s = indent_patch(ctx, "deep.c", before, diff)

    rows = [s.screen.row_text(r).strip() for r in range(s.screen.rows)]
    head = rows.index("\u2502   @@ -1,3 +1,5 @@ \u00b7 indent 8")
    assert rows[head + 1:head + 7] == [
        "\u2502 1  if (ready) {",
        '\u2502 2 -    start("first job");',
        '\u2502 2 +    start("second job");',
        "\u2502 3  }",
        "\u2502 4 +",
        "\u2502 5 +report();",
    ], s.text()

    old_row = s.screen.find_row('\u2502 2 -    start("first job");')
    old = s.screen.row_text(old_row)
    new_row = old_row + 1
    new = s.screen.row_text(new_row)
    for i in range(old.index("first"), old.index("first") + 5):
        assert s.screen.attr_at(old_row, i).bg == 88, i
    for i in range(new.index("second"), new.index("second") + 6):
        assert s.screen.attr_at(new_row, i).bg == 28, i
    assert s.screen.attr_at(old_row, old.index("start")).bg == 52
    assert s.screen.attr_at(new_row, new.index("start")).bg == 22


def test_patch_keeps_a_change_of_indent_visible(ctx):
    """Only the shared indent goes, so a re-indented line still differs."""
    diff = (
        "--- a/move.c\n+++ b/move.c\n@@ -1,2 +1,2 @@\n"
        "     keep_this_call();\n"
        "-    move_this_call();\n"
        "+        move_this_call();\n"
    )
    s = indent_patch(ctx, "move.c", "    keep_this_call();\n    move_this_call();\n",
                     diff)

    rows = [s.screen.row_text(r).strip() for r in range(s.screen.rows)]
    head = rows.index("\u2502   @@ -1,2 +1,2 @@ \u00b7 indent 4")
    assert rows[head + 1:head + 4] == [
        "\u2502 1  keep_this_call();",
        "\u2502 2 -move_this_call();",
        "\u2502 2 +    move_this_call();",
    ], s.text()


def test_patch_keeps_indent_that_mixes_tabs_and_spaces(ctx):
    """A tab and four spaces share no prefix, so nothing is dropped."""
    diff = (
        "--- a/mixed.c\n+++ b/mixed.c\n@@ -1,2 +1,2 @@\n"
        " \tkeep_this_call();\n"
        "-    old_call_name();\n"
        "+    new_call_name();\n"
    )
    s = indent_patch(ctx, "mixed.c", "\tkeep_this_call();\n    old_call_name();\n",
                     diff)

    text = s.text()
    assert "indent" not in text, text
    rows = [s.screen.row_text(r).strip() for r in range(s.screen.rows)]
    head = rows.index("\u2502   @@ -1,2 +1,2 @@")
    assert rows[head + 1:head + 4] == [
        "\u2502 1      keep_this_call();",
        "\u2502 2 -    old_call_name();",
        "\u2502 2 +    new_call_name();",
    ], s.text()


def test_patch_without_shared_indent_has_no_indent_note(ctx):
    """A hunk that starts at column zero keeps its header as written."""
    diff = (
        "--- a/flat.c\n+++ b/flat.c\n@@ -1,2 +1,2 @@\n"
        " keep_this_call();\n"
        "-    old_call_name();\n"
        "+    new_call_name();\n"
    )
    s = indent_patch(ctx, "flat.c", "keep_this_call();\n    old_call_name();\n",
                     diff)

    text = s.text()
    assert "indent" not in text, text
    assert "\u2502 2 -    old_call_name();" in text, text


def test_deep_patch_is_side_by_side_once_its_indent_is_dropped(ctx):
    """The halves are sized from the lines as shown, without their shared indent."""
    pad = " " * 24
    diff = (
        "--- a/side.txt\n+++ b/side.txt\n@@ -1 +1 @@\n"
        f"-{pad}call(alpha, beta);\n+{pad}call(alpha, gamma);\n"
    )
    s = indent_patch(ctx, "side.txt", f"{pad}call(alpha, beta);\n", diff,
                     cols=80, ARQAN_DIFF_LAYOUT="side-by-side")

    assert "\u2502   @@ -1 +1 @@ \u00b7 indent 24" in s.text(), s.text()
    row = s.screen.find_row("\u2502 1 -call(alpha, beta);")
    assert row >= 0, s.text()
    text = s.screen.row_text(row)
    assert "\u2502 1 +call(alpha, gamma);" in text, s.text()
    for i in range(text.index("gamma"), text.index("gamma") + 5):
        assert s.screen.attr_at(row, i).bg == 28, i


NUMBERED = "".join(f"row {i:02d} of the numbered file\n" for i in range(1, 11))

NUMBERED_DIFF = (
    "--- a/numbered.txt\n+++ b/numbered.txt\n"
    "@@ -7,3 +7,3 @@\n"
    " row 07 of the numbered file\n"
    "-row 08 of the numbered file\n"
    "+row eight of the numbered file\n"
    " row 09 of the numbered file\n"
    "@@ -1,3 +1,4 @@\n"
    " row 01 of the numbered file\n"
    "+row 1.5 of the numbered file\n"
    " row 02 of the numbered file\n"
    " row 03 of the numbered file\n"
)


def test_patch_result_names_the_line_each_hunk_starts_at(ctx):
    """Hunks are listed in patch order, at the lines they hold once all land."""
    s = indent_patch(ctx, "numbered.txt", NUMBERED, NUMBERED_DIFF)

    result = ctx.mock.tool_results()[-1].strip()
    assert result == "numbered.txt +2 -1 at lines 8, 1", result
    assert "\u2514\u2500 numbered.txt +2 -1 at lines 8, 1" in s.text(), s.text()


def test_applied_patch_numbers_each_line(ctx):
    """Removed lines carry their old number; kept and added lines their new one."""
    s = indent_patch(ctx, "numbered.txt", NUMBERED, NUMBERED_DIFF)

    rows = [s.screen.row_text(r).strip() for r in range(s.screen.rows)]
    first = rows.index("\u2502    @@ -7,3 +7,3 @@")
    assert rows[first:first + 10] == [
        "\u2502    @@ -7,3 +7,3 @@",
        "\u2502  8  row 07 of the numbered file",
        "\u2502  8 -row 08 of the numbered file",
        "\u2502  9 +row eight of the numbered file",
        "\u2502 10  row 09 of the numbered file",
        "\u2502    @@ -1,3 +1,4 @@",
        "\u2502  1  row 01 of the numbered file",
        "\u2502  2 +row 1.5 of the numbered file",
        "\u2502  3  row 02 of the numbered file",
        "\u2502  4  row 03 of the numbered file",
    ], s.text()
    assert rows[first + 10].startswith(
        "\u2514\u2500 numbered.txt +2 -1 at lines 8, 1"), s.text()

    row = s.screen.find_row("\u2502  8 -row 08")
    text = s.screen.row_text(row)
    number = text.index("8 -row")
    assert s.screen.attr_at(row, number).bg == 52
    assert s.screen.attr_at(row, number).fg not in (203, 253)
    assert s.screen.attr_at(row, number + 2).bg == 52
    assert s.screen.attr_at(row, number + 2).fg == 203


def test_side_by_side_patch_numbers_each_half(ctx):
    """The left half counts lines of the old file, the right half the new."""
    s = split_patch(ctx, 80)

    row = s.screen.find_row("\u2502 2 -call(alpha, beta);")
    assert row >= 0, s.text()
    assert "\u2502 2 +call(alpha, gamma);" in s.screen.row_text(row), s.text()
    keep = s.screen.row_text(row - 1)
    assert keep.count("1  keep") == 2, keep
    gone = s.screen.row_text(row + 2)
    assert "\u2502 4 -gone" in gone and "\u2502 4 +added one" in gone, s.text()
    assert "\u2502 5 +added two" in s.screen.row_text(row + 3), s.text()


def test_added_file_is_numbered_from_one(ctx):
    """An envelope that adds a file numbers its lines from the first."""
    diff = (
        "*** Begin Patch\n*** Add File: fresh.txt\n"
        "+first line of the new file\n+second line of the new file\n"
        "*** End Patch\n"
    )
    ctx.scenario(patch_call(diff, final_text="patched"))
    s = ctx.spawn(cols=44, rows=40)
    s.submit("add it")
    s.wait_text("patched")
    s.wait_turn_done()

    text = s.text()
    assert "\u2502 1 +first line of the new file" in text, text
    assert "\u2502 2 +second line of the new file" in text, text
    result = ctx.mock.tool_results()[-1].strip()
    assert result == "fresh.txt created +2 -0 at line 1", result


def test_patch_that_did_not_apply_has_no_numbers(ctx):
    """Without a place in the file, the rows keep their plain diff form."""
    ctx.write_file("numbered.txt", NUMBERED)
    diff = (
        "--- a/numbered.txt\n+++ b/numbered.txt\n@@ -1,2 +1,2 @@\n"
        " not in the file at all\n-row 01 of the numbered file\n"
        "+row one of the numbered file\n"
    )
    ctx.scenario(patch_call(diff, final_text="failed"))
    s = ctx.spawn(cols=44, rows=40)
    s.submit("patch it")
    s.wait_text("failed")
    s.wait_turn_done()

    text = s.text()
    assert "\u2502 -row 01 of the numbered file" in text, text
    assert "\u2502  not in the file at all" in text, text


def test_overlapping_hunks_drop_the_numbers(ctx):
    """A hunk that rewrites where an earlier one starts leaves no sure line."""
    diff = (
        "--- a/over.txt\n+++ b/over.txt\n"
        "@@ -1,2 +1,2 @@\n alpha line\n-beta line\n+BETA line\n"
        "@@ -1,3 +1,3 @@\n alpha line\n BETA line\n-gamma line\n+GAMMA line\n"
    )
    s = indent_patch(ctx, "over.txt", "alpha line\nbeta line\ngamma line\n",
                     diff)

    assert (ctx.work / "over.txt").read_text() == (
        "alpha line\nBETA line\nGAMMA line\n")
    result = ctx.mock.tool_results()[-1].strip()
    assert result == "over.txt +2 -2", result
    text = s.text()
    assert "\u2502 -beta line" in text, text
    assert "\u2502 +GAMMA line" in text, text


def test_removed_line_that_starts_with_two_dashes_is_numbered(ctx):
    """`--- note` inside a hunk removes `-- note`, as the patch tool reads it."""
    diff = (
        "--- a/query.sql\n+++ b/query.sql\n@@ -1,3 +1,3 @@\n"
        " select 1;\n--- old note\n+-- new note\n select 2;\n"
    )
    s = indent_patch(ctx, "query.sql", "select 1;\n-- old note\nselect 2;\n",
                     diff)

    result = ctx.mock.tool_results()[-1].strip()
    assert result == "query.sql +1 -1 at line 1", result
    text = s.text()
    assert "\u2502 2 --- old note" in text, text
    assert "\u2502 2 +-- new note" in text, text
    assert "\u2502 3  select 2;" in text, text


SPLIT_DIFF = (
    "--- a/side.txt\n+++ b/side.txt\n@@ -1,4 +1,5 @@\n"
    " keep\n-call(alpha, beta);\n+call(alpha, gamma);\n keep\n"
    "-gone\n+added one\n+added two\n"
)


WIDE_SPLIT_DIFF = (
    "--- a/side.txt\n+++ b/side.txt\n@@ -1,2 +1,2 @@\n"
    " keep\n-call(alpha, beta);\n+call(alpha, beta, " + "x" * 90 + ");\n"
)


def split_patch(ctx, cols, diff=SPLIT_DIFF, layout="side-by-side"):
    """Run one patch over side.txt in a terminal `cols` wide."""
    ctx.write_file("side.txt", "keep\ncall(alpha, beta);\nkeep\ngone\n")
    ctx.scenario(patch_call(diff, final_text="patched"))
    s = ctx.spawn(cols=cols, rows=40, ARQAN_DIFF_LAYOUT=layout)
    s.submit("patch it")
    s.wait_text("patched")
    s.wait_turn_done()
    return s


def test_patch_is_unified_by_default_however_wide(ctx):
    """With no diff_layout set, a diff that fits side by side stays unified."""
    s = split_patch(ctx, 200, layout=None)

    row = s.screen.find_row("\u2502 2 -call(alpha, beta);")
    assert row >= 0, s.text()
    assert "+call" not in s.screen.row_text(row), s.text()
    assert s.screen.row_text(row + 1).strip() == "\u2502 2 +call(alpha, gamma);"


def test_patch_layout_follows_the_settings_screen(ctx):
    """Choosing side by side redraws a diff already shown, and is remembered."""
    s = split_patch(ctx, 80, layout=None)
    old = "\u2502 2 -call(alpha, beta);"
    assert "+call" not in s.screen.row_text(s.screen.find_row(old)), s.text()

    s.open_settings().settings_select("Diff layout")
    assert s.settings_option("Diff layout") == "Unified", s.text()
    s.key("space").sync()
    s.wait_for(lambda t: s.settings_option("Diff layout") == "Side by side",
               "side by side")
    s.key("esc").sync()
    s.wait_status("ready")
    s.wait_for(lambda t: "+call" in s.screen.row_text(s.screen.find_row(old)),
               "side-by-side diff")
    assert ctx.state().get("diff_layout") == "side-by-side", ctx.state()


def test_thin_patch_is_side_by_side_at_its_own_width(ctx):
    """Halves as wide as the widest line put old beside new on 80 columns."""
    s = split_patch(ctx, 80)

    row = s.screen.find_row("\u2502 2 -call(alpha, beta);")
    text = s.screen.row_text(row)
    assert "\u2502 2 +call(alpha, gamma);" in text, s.text()
    old, new = text.index("-call"), text.index("+call")
    sep = text.index("\u2502", old)
    assert sep == old + 21, text
    assert len(text.rstrip()) == new + 20, text
    assert s.screen.attr_at(row, old).bg == 52
    assert s.screen.attr_at(row, old).fg == 203
    assert s.screen.attr_at(row, new).fg == 114
    assert s.screen.attr_at(row, sep - 2).bg == 52
    assert s.screen.attr_at(row, sep).bg is None
    assert s.screen.attr_at(row, new).bg == 22
    assert s.screen.attr_at(row, len(text.rstrip()) - 1).bg == 22
    for i in range(text.index("beta"), text.index("beta") + 4):
        assert s.screen.attr_at(row, i).bg == 88, i
    for i in range(text.index("gamma"), text.index("gamma") + 5):
        assert s.screen.attr_at(row, i).bg == 28, i

    keep = s.screen.row_text(row - 1)
    assert keep.count(" keep") == 2, s.text()
    assert keep.index(" keep", keep.index("\u2502", 4) + 1) == new, s.text()
    assert s.screen.attr_at(row - 1, keep.index("keep")).bg is None

    gone = s.screen.find_row("\u2502 4 -gone")
    assert "\u2502 4 +added one" in s.screen.row_text(gone), s.text()
    two = s.screen.row_text(gone + 1)
    assert two.index("+added two") == new, s.text()
    assert two[: two.index("\u2502", 4)].strip() == "\u2502", two
    assert s.screen.attr_at(gone + 1, old).bg is None
    assert s.screen.attr_at(gone + 1, new).bg == 22


def test_thin_patch_stays_unified_when_its_halves_do_not_fit(ctx):
    """Too narrow for two copies of the widest line, the diff keeps one column."""
    s = split_patch(ctx, 44)

    row = s.screen.find_row("\u2502 2 -call(alpha, beta);")
    assert row >= 0, s.text()
    assert "+call" not in s.screen.row_text(row), s.text()
    assert s.screen.row_text(row + 1).strip() == "\u2502 2 +call(alpha, gamma);"


def test_wide_patch_stays_unified_below_160_columns(ctx):
    """A line too wide for a half needs 160 columns before the diff splits."""
    s = split_patch(ctx, 159, WIDE_SPLIT_DIFF)

    row = s.screen.find_row("\u2502 2 -call(alpha, beta);")
    assert row >= 0, s.text()
    assert "+call" not in s.screen.row_text(row), s.text()
    assert s.screen.row_text(row + 1).startswith("  \u2502 2 +call(alpha, beta, x")


def test_patch_that_only_adds_stays_unified(ctx):
    """With nothing removed, a left half would only be blank."""
    diff = (
        "--- a/side.txt\n+++ b/side.txt\n@@ -1,1 +1,3 @@\n"
        " keep\n+added one\n+added two\n"
    )
    s = split_patch(ctx, 160, diff)

    row = s.screen.find_row("\u2502 +added one")
    assert row >= 0, s.text()
    text = s.screen.row_text(row)
    assert text.index("+added one") == 4, text
    assert "\u2502" not in text[5:], text
    assert s.screen.row_text(row - 1).count("keep") == 1, s.text()


def test_patch_layout_follows_a_resize(ctx):
    """Crossing 160 columns redraws the diff in the layout that now fits."""
    s = split_patch(ctx, 159, WIDE_SPLIT_DIFF)
    old = "\u2502 2 -call(alpha, beta);"
    assert "+call" not in s.screen.row_text(s.screen.find_row(old)), s.text()

    s.resize(160, 40)
    s.wait_for(lambda t: t.cols == 160, "resize")
    s.settle()
    assert "+call" in s.screen.row_text(s.screen.find_row(old)), s.text()

    s.resize(159, 40)
    s.wait_for(lambda t: t.cols == 159, "resize")
    s.settle()
    assert "+call" not in s.screen.row_text(s.screen.find_row(old)), s.text()


def split_column(s, first, col, stop):
    """The text a side-by-side cell at `col` wraps from row `first` on."""
    pieces = [s.screen.row_text(first)[col + 1:].rstrip()]
    row = first + 1
    while stop not in s.screen.row_text(row):
        cont = s.screen.row_text(row)
        assert cont[col] == " ", cont
        sep = cont.rindex("\u2502", 0, col)
        assert s.screen.attr_at(row, sep - 2).bg == 52
        assert s.screen.attr_at(row, col).bg == 22
        pieces.append(cont[col + 1:].rstrip())
        row += 1
    assert len(pieces) > 1, s.text()
    return "".join(pieces)


def test_side_by_side_patch_wraps_a_long_line_in_its_column(ctx):
    """A line wider than its half continues on the next rows of that half."""
    wide = "w" * 200 + " end of the wide line"
    diff = (
        "--- a/side.txt\n+++ b/side.txt\n@@ -1,4 +1,4 @@\n"
        " keep\n-call(alpha, beta);\n+" + wide + "\n keep\n"
    )
    s = split_patch(ctx, 160, diff)

    first = s.screen.find_row("\u2502 2 -call(alpha, beta);")
    new = s.screen.row_text(first).index("+w")
    assert split_column(s, first, new, "keep") == wide, s.text()
    assert " ..." not in s.text(), s.text()


def test_collapsed_side_by_side_patch_clips_a_long_line(ctx):
    """A folded call keeps each pair to one row and marks what it cut."""
    wide = "w" * 200 + " end of the wide line"
    diff = (
        "--- a/side.txt\n+++ b/side.txt\n@@ -1,2 +1,2 @@\n"
        " missing\n-" + wide + "\n+short\n"
    )
    s = split_patch(ctx, 160, diff)

    row = s.screen.find_row("\u2502 -www")
    text = s.screen.row_text(row)
    assert "\u2502 +short" in text, s.text()
    left = text[: text.index("\u2502 +short")].rstrip()
    assert left.endswith("w ..."), text
    assert "end of the wide line" not in s.text(), s.text()
    assert s.screen.row_text(row + 1).strip().startswith("\u2514\u2500"), s.text()
    assert ctx.work.joinpath("side.txt").read_text().startswith("keep\n")


def test_patch_shows_the_whole_diff(ctx):
    """A patch longer than the preview shows every line, unclipped."""
    wide = "w" * 230 + " end of the wide line"
    ctx.write_file("many.txt", "".join(f"keep {i:02d}\n" for i in range(18)))
    diff = (
        "--- a/many.txt\n+++ b/many.txt\n@@ -1,18 +1,18 @@\n"
        + "".join(f" keep {i:02d}\n" for i in range(17))
        + "-keep 17\n+" + wide + "\n"
    )
    ctx.scenario(patch_call(diff, final_text="patched"))
    s = ctx.spawn(cols=300, rows=45, ARQAN_DIFF_LAYOUT="side-by-side")
    s.submit("patch it")
    s.wait_text("patched")
    s.wait_turn_done()

    text = s.text()
    assert "\u25c6  patch many.txt" in text, text
    assert "--- a/many.txt" not in text, text
    assert "+++ b/many.txt" not in text, text
    assert "\u2502    @@ -1,18 +1,18 @@" in text, text
    for i in range(17):
        assert f"\u2502 {i + 1:2d}  keep {i:02d}" in text, text
    assert "\u2502 18 -keep 17" in text, text
    first = s.screen.find_row("\u2502 18 -keep 17")
    new = s.screen.row_text(first).index("+w")
    assert split_column(s, first, new, "\u2514\u2500") == wide, s.text()
    assert " ..." not in text, text
    assert "more lines" not in text, text
    assert "show less" not in text, text
    assert "show in full" not in text, text
    assert (ctx.work / "many.txt").read_text().endswith(wide + "\n")


def missing_context_diff(path="many.txt"):
    """A 22-line diff whose context is not in `path`, so it cannot apply."""
    return (
        f"--- a/{path}\n+++ b/{path}\n@@ -1,18 +1,18 @@\n"
        + "".join(f" miss {i:02d}\n" for i in range(17))
        + "-miss 17\n+fresh\n"
    )


def test_failed_patch_is_collapsed(ctx):
    """A patch that did not apply folds to the preview; one that did stays whole."""
    ctx.write_file("many.txt", "".join(f"keep {i:02d}\n" for i in range(18)))
    ctx.write_file("good.txt", "".join(f"good {i:02d}\n" for i in range(18)))
    good = (
        "--- a/good.txt\n+++ b/good.txt\n@@ -1,18 +1,18 @@\n"
        + "".join(f" good {i:02d}\n" for i in range(17))
        + "-good 17\n+better 17\n"
    )
    ctx.scenario(
        "tool=patch:" + json.dumps({"patch": missing_context_diff()})
        + ",tool=patch:" + json.dumps({"patch": good})
        + ",final_text=patched"
    )
    s = ctx.spawn(cols=200, rows=80)
    s.submit("patch them")
    s.wait_text("patched")
    s.wait_turn_done()

    text = s.text()
    assert "\u25c6  patch many.txt" in text, text
    assert "\u2502  miss 06" in text, text
    for i in range(7, 17):
        assert f"\u2502  miss {i:02d}" not in text, text
    assert "\u2502 +fresh" not in text, text
    assert "\u2502 \u25be 12 more lines" in text, text
    assert text.count("more lines") == 1, text
    assert "\u25c6  patch good.txt" in text, text
    for i in range(17):
        assert f"\u2502 {i + 1:2d}  good {i:02d}" in text, text
    assert "\u2502 18 +better 17" in text, text
    assert (ctx.work / "many.txt").read_text().startswith("keep 00\n")
    assert (ctx.work / "good.txt").read_text().endswith("better 17\n")


def test_failed_write_is_collapsed(ctx):
    """A write that could not be stored folds to the preview."""
    body = "".join(f"row {i:02d}\n" for i in range(12))
    args = json.dumps({"path": "rows.txt", "content": body})
    ctx.scenario(f"tool=write:{args},final_text=not+written")
    s = ctx.spawn(ARQAN_TEST_ATOMIC_FAIL="flush", rows=40)
    s.submit("write the rows")
    s.wait_text("not written")
    s.wait_turn_done()

    text = s.text()
    assert "\u25c6  write rows.txt" in text, text
    assert "\u2502 row 07" in text, text
    assert "\u2502 row 08" not in text, text
    assert "\u2502 \u25be 4 more lines" in text, text
    assert not (ctx.work / "rows.txt").exists()


def test_denied_patch_is_collapsed(ctx):
    """The prompt shows the whole diff; once refused, the call folds."""
    ctx.write_file("many.txt", "".join(f"miss {i:02d}\n" for i in range(18)))
    ctx.scenario(
        "tool=patch:" + json.dumps({"patch": missing_context_diff()})
        + ",final_text=understood"
    )
    s = ctx.spawn(ARQAN_PERMISSIONS="ask", cols=200, rows=60)
    s.submit("patch it")
    s.wait_status("allow patch?")
    text = s.text()
    assert "\u2502  miss 16" in text, text
    assert "\u2502 +fresh" in text, text
    assert "more lines" not in text, text

    s.key("down", "down").sync()
    s.key("enter")
    s.wait_text("understood")
    s.wait_turn_done()
    text = s.text()
    assert "\u2502  miss 06" in text, text
    assert "\u2502  miss 07" not in text, text
    assert "\u2502 \u25be 12 more lines" in text, text
    assert ctx.mock.tool_results()[0].startswith("DENIED: "), ctx.mock.tool_results()
    assert "fresh" not in (ctx.work / "many.txt").read_text()


def test_collapsed_failed_patch_expands(ctx):
    """The folded call opens in full on a click, like any capped block."""
    ctx.write_file("many.txt", "".join(f"keep {i:02d}\n" for i in range(18)))
    ctx.scenario(patch_call(missing_context_diff(), final_text="patched"))
    s = ctx.spawn(cols=200, rows=60)
    s.submit("patch it")
    s.wait_text("patched")
    s.wait_turn_done()
    assert "\u2502 \u25be 12 more lines" in s.text(), s.text()

    click(s, "\u2502 \u25be 12 more lines")
    s.wait_text("\u25b4 show less")
    text = s.text()
    for i in range(17):
        assert f"\u2502  miss {i:02d}" in text, text
    assert "\u2502 -miss 17" in text, text
    assert "\u2502 +fresh" in text, text
    assert "more lines" not in text, text


def test_bash_result_is_summarised_by_its_exit_status(ctx):
    """The description heads the call and its exit code heads the result."""
    # TODO: placeholder description; write a real one
    args = json.dumps({"command": "echo hi; exit 3", "description": "qzx"})
    ctx.scenario(f"tool=bash:{args},final_text=it+failed")
    s = ctx.spawn()
    s.submit("run it")
    s.wait_text("it failed")
    s.wait_turn_done()

    text = s.text()
    assert "\u25c6  bash \u00b7 qzx" in text, text
    assert "\u2502 echo hi; exit 3" in text, text
    assert "\u2514\u2500 exit 3" in text, text
    assert "   hi" in text, text


def test_write_tool_creates_a_file(ctx):
    """The write tool actually touches the filesystem."""
    args = json.dumps({"path": "created.txt", "content": "written by a tool"})
    ctx.scenario(f"tool=write:{args},final_text=file+written")
    s = ctx.spawn()
    s.submit("create a file")
    s.wait_text("file written")
    s.wait_turn_done()
    assert (ctx.work / "created.txt").read_text() == "written by a tool"


def test_write_tool_replaces_a_symlink_and_keeps_its_target(ctx):
    """Atomic replacement does not follow a destination symlink."""
    target = ctx.write_file("target.txt", "original target")
    link = ctx.work / "link.txt"
    link.symlink_to(target.name)
    args = json.dumps({"path": "link.txt", "content": "replacement"})
    ctx.scenario(f"tool=write:{args},final_text=file+written")
    s = ctx.spawn()
    s.submit("replace the link")
    s.wait_text("file written")
    s.wait_turn_done()

    assert not link.is_symlink()
    assert link.read_text() == "replacement"
    assert target.read_text() == "original target"
    assert not list(ctx.work.glob("link.txt.arqan-tmp-*"))


def test_write_tool_preserves_an_existing_files_mode(ctx):
    path = ctx.write_file("script.sh", "old\n")
    path.chmod(0o751)
    args = json.dumps({"path": "script.sh", "content": "new\n"})
    ctx.scenario(f"tool=write:{args},final_text=file+written")
    s = ctx.spawn()
    s.submit("rewrite the script")
    s.wait_text("file written")
    s.wait_turn_done()

    assert stat.S_IMODE(path.stat().st_mode) == 0o751


def test_write_creates_missing_parent_directories(ctx):
    args = json.dumps({"path": "nested/deeper/new.txt", "content": "new\n"})
    ctx.scenario(f"tool=write:{args},final_text=done")
    s = ctx.spawn()
    s.submit("write it")
    s.wait_turn_done()

    assert (ctx.work / "nested/deeper/new.txt").read_text() == "new\n"
    result = ctx.mock.tool_results()[-1]
    assert "created 2 parent directories\n" in result, result


def test_write_rejects_a_parent_that_is_a_file(ctx):
    path = ctx.write_file("parent", "keep\n")
    args = json.dumps({"path": "parent/deeper/new.txt", "content": "new\n"})
    ctx.scenario(f"tool=write:{args},final_text=done")
    s = ctx.spawn()
    s.submit("write it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert result.startswith("ERROR:"), result
    assert "Not a directory" in result, result
    assert path.read_text() == "keep\n"


def test_write_denial_does_not_create_parent_directories(ctx):
    args = json.dumps({"path": "nested/new.txt", "content": "new\n"})
    ctx.scenario(f"tool=write:{args},final_text=done")
    out = ctx.run_cli("-p", "write it", ARQAN_PERMISSIONS="ask")

    assert out.returncode == 1, out
    assert not (ctx.work / "nested").exists()


def test_write_invalid_arguments_do_not_create_parent_directories(ctx):
    ctx.scenario('tool=write:{"path":"nested/new.txt"},final_text=done')
    s = ctx.spawn()
    s.submit("write it")
    s.wait_turn_done()

    assert ctx.mock.tool_results()[-1].startswith("ERROR:"), ctx.mock.tool_results()
    assert not (ctx.work / "nested").exists()


def test_write_failure_keeps_the_original_file(ctx):
    path = ctx.write_file("important.txt", "original")
    path.chmod(0o640)
    args = json.dumps({"path": "important.txt", "content": "replacement"})
    ctx.scenario(f"tool=write:{args},final_text=not+written")
    s = ctx.spawn(ARQAN_TEST_ATOMIC_FAIL="flush")
    s.submit("replace the file")
    s.wait_text("not written")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "No space left on device" in result, result
    assert path.read_text() == "original"
    assert stat.S_IMODE(path.stat().st_mode) == 0o640
    assert not list(ctx.work.glob("important.txt.arqan-tmp-*"))


def test_patch_rewrites_a_line_in_place(ctx):
    """A hunk is located by its context and applied to the file."""
    ctx.write_file("edit.txt", "alpha\nBETA\ngamma\n")
    diff = (
        "--- a/edit.txt\n+++ b/edit.txt\n@@ -1,3 +1,3 @@\n"
        " alpha\n-BETA\n+beta\n gamma\n"
    )
    ctx.scenario(patch_call(diff, final_text="edited"))
    s = ctx.spawn()
    s.submit("fix the case")
    s.wait_text("edited")
    s.wait_turn_done()
    assert (ctx.work / "edit.txt").read_text() == "alpha\nbeta\ngamma\n"
    assert ctx.mock.tool_results()[-1].strip() == "edit.txt +1 -1 at line 1"


def test_patch_git_prefix_on_an_absolute_path_finds_the_file(ctx):
    """`a/home/u/f` is how git writes /home/u/f; it must not turn relative."""
    path = ctx.write_file("abs.txt", "alpha\nBETA\ngamma\n")
    bare = str(path.resolve()).lstrip("/")
    diff = (
        f"--- a/{bare}\n+++ b/{bare}\n@@ -1,3 +1,3 @@\n"
        " alpha\n-BETA\n+beta\n gamma\n"
    )
    ctx.scenario(patch_call(diff, final_text="edited"))
    s = ctx.spawn()
    s.submit("fix the case")
    s.wait_text("edited")
    s.wait_turn_done()
    result = ctx.mock.tool_results()[-1]
    assert not result.startswith("ERROR:"), result
    assert path.read_text() == "alpha\nbeta\ngamma\n"


def test_patch_missing_file_names_the_reason_and_directory(ctx):
    diff = "--- a/nowhere.txt\n+++ b/nowhere.txt\n@@\n-old\n+new\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()
    result = ctx.mock.tool_results()[-1]
    assert "open nowhere.txt failed: No such file or directory" in result, result
    assert f"relative to {ctx.work.resolve()}" in result, result
    assert not (ctx.work / "nowhere.txt").exists()


def test_patch_preserves_an_existing_files_mode(ctx):
    path = ctx.write_file("script.sh", "old\n")
    path.chmod(0o751)
    diff = "--- script.sh\n+++ script.sh\n@@\n-old\n+new\n"
    ctx.scenario(patch_call(diff, final_text="edited"))
    s = ctx.spawn()
    s.submit("edit the script")
    s.wait_text("edited")
    s.wait_turn_done()

    assert path.read_text() == "new\n"
    assert stat.S_IMODE(path.stat().st_mode) == 0o751


def test_patch_reports_all_bad_hunks_with_locations(ctx):
    """One failed call names every bad hunk and leaves the file untouched."""
    original = "same\nold a\nsame\nold b\nsame\n"
    ctx.write_file("edit.txt", original)
    diff = (
        "--- edit.txt\n+++ edit.txt\n"
        "@@\n same\n-old x\n+new x\n"
        "@@\n same\n-old y\n+new y\n"
    )
    ctx.scenario(patch_call(diff, final_text="not changed"))
    s = ctx.spawn()
    s.submit("apply it")
    s.wait_text("not changed")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "edit.txt hunk 1:" in result, result
    assert "edit.txt hunk 2:" in result, result
    assert "line 2 is \"old a\" where the hunk wants \"old x\"" in result, result
    assert "nothing was written" in result, result
    assert (ctx.work / "edit.txt").read_text() == original


def test_patch_ambiguous_context_names_matching_lines(ctx):
    ctx.write_file("edit.txt", "repeat\nother\nrepeat\n")
    diff = "--- edit.txt\n+++ edit.txt\n@@\n-repeat\n+changed\n"
    ctx.scenario(patch_call(diff, final_text="ambiguous"))
    s = ctx.spawn()
    s.submit("apply it")
    s.wait_text("ambiguous")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "matches 2 places (lines 1, 3)" in result, result
    assert (ctx.work / "edit.txt").read_text() == "repeat\nother\nrepeat\n"


def test_patch_ambiguous_context_shows_the_lines_around_each_match(ctx):
    original = "a1\nb1\nrepeat\nc1\nd1\nmid\na2\nb2\nrepeat\nc2\nd2\n"
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@\n-repeat\n+changed\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("apply it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "matches 2 places (lines 3, 9)" in result, result
    for line in ("1: a1", "2: b1", "3: the hunk's text", "4: c1", "5: d1",
                 "7: a2", "8: b2", "9: the hunk's text", "10: c2", "11: d2"):
        assert f"\n{line}\n" in result, (line, result)
    assert "do not retry the failed hunk unchanged" in result, result
    assert path.read_text() == original


def test_patch_later_hunk_takes_the_one_match_after_the_hunk_before_it(ctx):
    path = ctx.write_file("edit.txt", "head\nrepeat\nmid\nrepeat\ntail\n")
    diff = (
        "--- edit.txt\n+++ edit.txt\n"
        "@@\n-mid\n+MID\n"
        "@@\n-repeat\n+changed\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("apply it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert result.startswith("edit.txt +2 -2"), result
    assert path.read_text() == "head\nrepeat\nMID\nchanged\ntail\n"


def test_patch_later_hunk_skips_text_the_hunk_before_it_wrote(ctx):
    path = ctx.write_file("edit.txt", "start\nrepeat\n")
    diff = (
        "--- edit.txt\n+++ edit.txt\n"
        "@@\n-start\n+repeat\n+start\n"
        "@@\n-repeat\n+changed\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("apply it")
    s.wait_turn_done()

    assert path.read_text() == "repeat\nstart\nchanged\n"


def test_patch_later_hunk_with_two_matches_after_the_hunk_before_it_is_refused(ctx):
    original = "repeat\nmid\nrepeat\nrepeat\n"
    path = ctx.write_file("edit.txt", original)
    diff = (
        "--- edit.txt\n+++ edit.txt\n"
        "@@\n-mid\n+MID\n"
        "@@\n-repeat\n+changed\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("apply it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "hunk 2: its context matches 3 places (lines 1, 3, 4)" in result, result
    assert path.read_text() == original


def test_patch_repeated_file_header_restarts_hunk_order(ctx):
    original = "repeat\nmid\nrepeat\n"
    path = ctx.write_file("edit.txt", original)
    diff = (
        "--- edit.txt\n+++ edit.txt\n@@\n-mid\n+MID\n"
        "--- edit.txt\n+++ edit.txt\n@@\n-repeat\n+changed\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("apply it")
    s.wait_turn_done()

    assert "matches 2 places" in ctx.mock.tool_results()[-1], ctx.mock.tool_results()
    assert path.read_text() == original


def test_patch_anchor_locates_a_repeated_block(ctx):
    original = "first\nold\nlast\nsecond\nold\nlast\n"
    path = ctx.write_file("edit.txt", original)
    diff = (
        "*** Begin Patch\n*** Update File: edit.txt\n"
        "@@ second\n-old\n+new\n last\n*** End Patch"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit the second block")
    s.wait_turn_done()

    assert path.read_text() == "first\nold\nlast\nsecond\nnew\nlast\n"


def test_patch_missing_anchor_never_falls_back_to_global_context(ctx):
    path = ctx.write_file("edit.txt", "first\nold\nlast\n")
    diff = "--- edit.txt\n+++ edit.txt\n@@ missing\n-old\n+new\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "anchor" in result and "not found" in result, result
    assert path.read_text() == "first\nold\nlast\n"


def test_patch_repeated_anchor_is_refused(ctx):
    original = "anchor\nother\nanchor\nold\n"
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@ anchor\n-old\n+new\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "anchor" in result and "matches 2 places" in result, result
    assert path.read_text() == original


def test_patch_anchor_does_not_choose_between_later_matches(ctx):
    original = "anchor\nold\nother\nold\n"
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@ anchor\n-old\n+new\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert "matches 2 places" in ctx.mock.tool_results()[-1], ctx.mock.tool_results()
    assert path.read_text() == original


def test_patch_anchor_does_not_match_text_before_it(ctx):
    original = "old\nanchor\nother\n"
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@ anchor\n-old\n+new\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert ctx.mock.tool_results()[-1].startswith("ERROR:"), ctx.mock.tool_results()
    assert path.read_text() == original


def test_patch_anchor_preserves_a_tail_without_a_newline(ctx):
    path = ctx.write_file("edit.txt", "old\nanchor\nold")
    diff = "--- edit.txt\n+++ edit.txt\n@@ anchor\n-old\n+new\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert path.read_text() == "old\nanchor\nnew"


def test_patch_numeric_header_remains_a_hint_not_a_location(ctx):
    path = ctx.write_file("edit.txt", "old\n")
    diff = "--- edit.txt\n+++ edit.txt\n@@ -999 +999 @@ ignored\n-old\n+new\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert path.read_text() == "new\n"


def test_patch_mismatch_excerpt_shows_the_divergence_not_eof(ctx):
    original = "anchor\nactual\n" + "".join(f"tail {i}\n" for i in range(30))
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@\n anchor\n-expected\n+new\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert 'line 2 is "actual" where the hunk wants "expected"' in result, result
    assert "2: actual" in result, result
    assert path.read_text() == original


def test_patch_anchored_mismatch_keeps_absolute_line_numbers(ctx):
    original = "before\nanchor\nkeep\nactual\n" + "tail\n" * 30
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@ anchor\n keep\n-expected\n+new\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert 'line 4 is "actual"' in result, result
    assert "4: actual" in result, result
    assert path.read_text() == original


def test_patch_spacing_mismatch_shows_nearby_text_without_applying(ctx):
    original = "    old\n" + "".join(f"tail {i}\n" for i in range(30))
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@\n-  old\n+  new\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "only spacing differs" in result, result
    assert "1:     old" in result, result
    assert path.read_text() == original


def test_patch_spacing_inside_lines_applies_and_keeps_the_file_text(ctx):
    original = "head\nint a;    // one  \nint bb;   // two\nend\n"
    path = ctx.write_file("edit.c", original)
    diff = (
        "--- edit.c\n+++ edit.c\n@@\n"
        " int a; // one\n-int bb;  // two\n+int bb = 1; // two\n end\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert result.startswith("edit.c +1 -1 at line 2"), result
    assert path.read_text() == "head\nint a;    // one  \nint bb = 1; // two\nend\n"


def test_patch_spacing_inside_lines_needs_a_unique_match(ctx):
    original = "a  b\nc\na   b\nc\n"
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@\n-a b\n+z\n c\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "context not found" in result, result
    assert path.read_text() == original


def test_patch_spacing_inside_lines_does_not_join_words(ctx):
    original = "int x;\n"
    path = ctx.write_file("edit.c", original)
    diff = "--- edit.c\n+++ edit.c\n@@\n-intx;\n+int y;\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert "context not found" in ctx.mock.tool_results()[-1]
    assert path.read_text() == original


def test_patch_joined_hunk_matches_lines_a_formatter_wrapped(ctx):
    original = (
        "fn f() {\n    if a\n        && b\n        && c\n    {\n"
        "        go();\n    }\n}\n"
    )
    path = ctx.write_file("edit.rs", original)
    diff = (
        "--- edit.rs\n+++ edit.rs\n@@\n"
        " fn f() {\n-    if a && b && c\n+    if a && b\n     {\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert result.startswith("edit.rs +1 -1 at line 1"), result
    assert path.read_text() == (
        "fn f() {\n    if a && b\n    {\n        go();\n    }\n}\n"
    )


def test_patch_wrapped_hunk_matches_a_joined_line_and_keeps_the_file_text(ctx):
    path = ctx.write_file("edit.rs", "x = f(\n    a, b,\n)\ny = 1\n")
    diff = (
        "--- edit.rs\n+++ edit.rs\n@@\n"
        " x = f(\n     a,\n     b,\n )\n-y = 1\n+y = 2\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert path.read_text() == "x = f(\n    a, b,\n)\ny = 2\n"


def test_patch_joined_hunk_matches_a_wrapped_method_chain(ctx):
    path = ctx.write_file("edit.rs", "let v = self\n    .s\n    .m;\nrest\n")
    diff = "--- edit.rs\n+++ edit.rs\n@@\n-let v = self.s.m;\n+let v = 1;\n rest\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert path.read_text() == "let v = 1;\nrest\n"


def test_patch_wrapped_match_does_not_join_words(ctx):
    original = "int\nx;\n"
    path = ctx.write_file("edit.c", original)
    diff = "--- edit.c\n+++ edit.c\n@@\n-intx;\n+int y;\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert "context not found" in ctx.mock.tool_results()[-1]
    assert path.read_text() == original


def test_patch_wrapped_match_needs_the_same_blank_lines(ctx):
    original = "a\n\nb\n"
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@\n-a b\n+c\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert "context not found" in ctx.mock.tool_results()[-1]
    assert path.read_text() == original


def test_patch_wrapped_match_needs_the_same_indent_where_both_break(ctx):
    original = "def f():\n    return g(a,\n             b)\n"
    path = ctx.write_file("edit.py", original)
    diff = (
        "--- edit.py\n+++ edit.py\n@@\n"
        " def f():\n-  return g(a, b)\n+  return 0\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert "context not found" in ctx.mock.tool_results()[-1]
    assert path.read_text() == original


def test_patch_wrapped_match_needs_a_unique_match(ctx):
    original = "f(a,\n  b)\nmid\nf(a,\n  b)\n"
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@\n-f(a, b)\n+g()\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert ctx.mock.tool_results()[-1].startswith("ERROR:"), ctx.mock.tool_results()
    assert path.read_text() == original


def test_patch_does_not_replace_a_suffix_of_a_line(ctx):
    path = ctx.write_file("edit.txt", "prefix-old\n")
    diff = "--- edit.txt\n+++ edit.txt\n@@\n-old\n+new\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert ctx.mock.tool_results()[-1].startswith("ERROR:"), ctx.mock.tool_results()
    assert path.read_text() == "prefix-old\n"


def test_patch_line_without_a_prefix_is_refused(ctx):
    """A bare line once ended the hunk and the lines after it were dropped."""
    original = "one\ntwo\nthree\n"
    path = ctx.write_file("loop.sh", original)
    diff = (
        "--- loop.sh\n+++ loop.sh\n@@\n one\n"
        "+for x in a b; do\n+  echo $x\ndone\n+after\n-two\n three\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert result.startswith("ERROR:"), result
    assert 'loop.sh hunk 1: line "done" has no' in result, result
    assert path.read_text() == original


def test_patch_mismatch_is_found_from_any_context_line(ctx):
    """A wrong first line must not hide the lines of the hunk that match."""
    words = ["alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta",
             "theta", "iota", "kappa", "lambda", "mu"]
    original = "".join(f"{w}\n" for w in words)
    path = ctx.write_file("edit.txt", original)
    diff = (
        "--- edit.txt\n+++ edit.txt\n@@\n"
        " betta\n gamma\n-delta\n+DELTA\n epsilon\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert 'line 2 is "beta" where the hunk wants "betta"' in result, result
    assert "no line of its context" not in result, result
    assert "2: beta" in result, result
    assert path.read_text() == original


def test_patch_mismatch_survives_an_extra_line_in_the_hunk(ctx):
    """A line the file lacks shifts the rest; the error names that line."""
    words = ["alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta",
             "theta", "iota", "kappa", "lambda", "mu"]
    original = "".join(f"{w}\n" for w in words)
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@\n beta\n\n gamma\n-delta\n+DELTA\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "the hunk has an extra blank line after line 2" in result, result
    assert path.read_text() == original


def test_patch_mismatch_names_a_line_the_hunk_skipped(ctx):
    words = ["alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta",
             "theta", "iota", "kappa", "lambda", "mu"]
    original = "".join(f"{w}\n" for w in words)
    path = ctx.write_file("edit.txt", original)
    skipped_before_the_run = (
        "--- edit.txt\n+++ edit.txt\n@@\n alpha\n gamma\n-delta\n+DELTA\n"
    )
    skipped_after_the_run = (
        "--- edit.txt\n+++ edit.txt\n@@\n alpha\n-gamma\n+GAMMA\n"
    )
    extra_after_the_run = (
        "--- edit.txt\n+++ edit.txt\n@@\n alpha\n extra\n-beta\n+BETA\n"
    )
    ctx.scenario(
        patch_call(skipped_before_the_run) + ","
        + patch_call(skipped_after_the_run) + ","
        + patch_call(extra_after_the_run, final_text="done")
    )
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    before, after, extra = ctx.mock.tool_results()[-3:]
    assert 'line 2 "beta" is missing from the hunk' in before, before
    assert 'line 2 "beta" is missing from the hunk' in after, after
    assert 'the hunk has an extra line "extra" after line 1' in extra, extra
    assert path.read_text() == original


def test_patch_mismatch_before_the_first_line_of_the_file(ctx):
    path = ctx.write_file("edit.txt", "alpha\nbeta\n")
    diff = "--- edit.txt\n+++ edit.txt\n@@\n header\n alpha\n-beta\n+BETA\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert 'the hunk wants "header" before line 1' in result, result
    assert path.read_text() == "alpha\nbeta\n"


def test_patch_with_no_known_line_shows_no_excerpt(ctx):
    """Text from elsewhere in a long file would not help rebuild the hunk."""
    original = "".join(f"line {i}\n" for i in range(30))
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@\n other\n-missing\n+new\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "no line of its context is in the file" in result, result
    assert "read the file again" in result, result
    assert "current lines" not in result, result
    assert path.read_text() == original


def test_patch_excerpt_stops_at_the_end_of_the_file(ctx):
    original = "a\nb\nc\n"
    path = ctx.write_file("edit.txt", original)
    diff = "--- edit.txt\n+++ edit.txt\n@@\n b\n c\n d\n-e\n+f\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "edit.txt current lines 1-3:\n1: a\n2: b\n3: c\n" in result, result
    assert path.read_text() == original


def test_failed_patch_counts_the_hunks_that_matched(ctx):
    original = "one\ntwo\nthree\nfour\n"
    path = ctx.write_file("edit.txt", original)
    diff = (
        "--- edit.txt\n+++ edit.txt\n"
        "@@\n-one\n+ONE\n"
        "@@\n-zwei\n+TWO\n"
        "@@\n-three\n+THREE\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "edit.txt hunk 2: context not found" in result, result
    assert "the other 2 hunks matched" in result, result
    assert result.rstrip().endswith("nothing was written"), result
    assert path.read_text() == original


def test_patch_ignores_empty_lines_that_end_a_hunk(ctx):
    """An empty separator line after a hunk is not a blank line of context."""
    path = ctx.write_file("edit.txt", "one\ntwo\nthree\n")
    diff = (
        "--- edit.txt\n+++ edit.txt\n"
        "@@\n one\n-two\n+TWO\n\n"
        "@@\n-three\n+THREE\n\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert not result.startswith("ERROR:"), result
    assert path.read_text() == "one\nTWO\nTHREE\n"


def test_patch_empty_line_that_ends_a_hunk_still_matches_a_blank_line(ctx):
    path = ctx.write_file("edit.txt", "one\n\nmid\none\ntwo\n")
    diff = "--- edit.txt\n+++ edit.txt\n@@\n-one\n+ONE\n\n"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert not result.startswith("ERROR:"), result
    assert path.read_text() == "ONE\n\nmid\none\ntwo\n"


def test_patch_quoted_git_paths_find_the_file(ctx):
    """git quotes a path with special characters and escapes its bytes."""
    spaced = ctx.write_file("my file.txt", "old\n")
    accented = ctx.write_file("caf\u00e9.txt", "old\n")
    diff = (
        '--- "a/my file.txt"\n+++ "b/my file.txt"\n@@\n-old\n+new\n'
        '--- "a/caf\\303\\251.txt"\n+++ "b/caf\\303\\251.txt"\n'
        "@@\n-old\n+new\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit them")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert not result.startswith("ERROR:"), result
    assert spaced.read_text() == "new\n"
    assert accented.read_text() == "new\n"


def test_patch_accepts_apply_patch_envelope(ctx):
    ctx.write_file("edit.txt", "old\n")
    ctx.write_file("delete.txt", "gone\n")
    diff = (
        "*** Begin Patch\n*** Update File: edit.txt\n@@\n-old\n+new\n"
        "*** Add File: added.txt\n+added\n"
        "*** Delete File: delete.txt\n-gone\n"
        "*** End Patch"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("apply it")
    s.wait_text("done")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "edit.txt +1 -1" in result, result
    assert "added.txt created +1 -0" in result, result
    assert "delete.txt deleted" in result, result
    assert (ctx.work / "edit.txt").read_text() == "new\n"
    assert (ctx.work / "added.txt").read_text() == "added\n"
    assert not (ctx.work / "delete.txt").exists()


def test_patch_error_returns_utf8_current_context(ctx):
    ctx.write_file(
        "note.txt",
        "первая строка\nтекущий длинный текст для проверки\nтретья строка\n",
    )
    diff = (
        "--- note.txt\n+++ note.txt\n@@\n"
        "-старый длинный текст для проверки\n+новый текст\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("apply it")
    s.wait_text("done")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    result.encode("utf-8")
    assert "current lines" in result, result
    assert "текущий длинный текст" in result, result
    assert "do not retry the failed hunk unchanged" in result, result


def test_bash_schema_limit_matches_runtime(ctx):
    ctx.scenario("final_text=done")
    s = ctx.spawn()
    s.submit("hello")
    s.wait_turn_done()

    request = ctx.mock.requests[0]
    bash = next(tool for tool in request["tools"]
                if tool["function"]["name"] == "bash")
    limit = bash["function"]["parameters"]["properties"]["limit"]
    assert limit["maximum"] == 7680, limit


def test_bash_describes_the_directory_it_runs_in(ctx):
    """The description promises the working directory, and a run keeps it.

    Without the promise a model prefixes commands with a cd into the
    directory they already start in.
    """
    # TODO: placeholder description; write a real one
    ctx.scenario('tool=bash:{"command":"pwd","description":"qzx"},final_text=done')
    s = ctx.spawn()
    s.submit("where am i?")
    s.wait_text("done")
    s.wait_turn_done()

    bash = next(tool for tool in ctx.mock.requests[0]["tools"]
                if tool["function"]["name"] == "bash")
    desc = bash["function"]["description"]
    assert "new shell in the working directory" in desc, desc
    assert "redundant" in desc, desc

    result = ctx.mock.tool_results()[-1]
    assert result.startswith(f"{ctx.work}\n"), result


def test_bash_asks_for_a_description(ctx):
    """The schema asks for a short description of what the command does."""
    ctx.scenario("final_text=done")
    s = ctx.spawn()
    s.submit("hello")
    s.wait_turn_done()

    bash = next(tool for tool in ctx.mock.requests[0]["tools"]
                if tool["function"]["name"] == "bash")
    params = bash["function"]["parameters"]
    assert params["properties"]["description"]["type"] == "string", params
    assert params["required"] == ["command", "description"], params


def test_bash_shows_the_description_above_the_command(ctx):
    """The call header shows the description and the command sits below it."""
    ctx.write_file("notes.txt", "one\ntwo\n")
    args = json.dumps({"command": "wc -l notes.txt",
                       "description": "count the lines in notes"})
    ctx.scenario(f"tool=bash:{args},final_text=counted")
    s = ctx.spawn()
    s.submit("count them")
    s.wait_text("counted")
    s.wait_turn_done()

    rows = s.text().splitlines()
    head = [r for r in rows if "\u25c6  bash" in r]
    assert len(head) == 1, rows
    assert "count the lines in notes" in head[0], head
    assert "wc -l" not in head[0], head
    assert any("\u2502 wc -l notes.txt" in r for r in rows), rows
    assert ctx.mock.tool_results()[-1].startswith("2 notes.txt"), \
        ctx.mock.tool_results()


def test_bash_description_is_set_apart_from_the_tool_name(ctx):
    """A dim dot splits the tool name from the description in accent colour."""
    args = json.dumps({"command": "true",
                       "description": "check the exit status"})
    ctx.scenario(f"tool=bash:{args},final_text=checked")
    s = ctx.spawn()
    s.submit("check it")
    s.wait_text("checked")
    s.wait_turn_done()

    head = "\u25c6  bash \u00b7 check the exit status"
    row = s.screen.find_row(head)
    assert row >= 0, s.text()
    col = s.screen.row_text(row).index(head)

    def fg(offset):
        return s.screen.attr_at(row, col + offset).fg

    assert fg(len("\u25c6  ")) == 221                 # S_YELLOW, tool name
    assert fg(len("\u25c6  bash ")) == 245            # S_MUTED, separator
    assert fg(len("\u25c6  bash \u00b7 ")) == 81      # S_ACCENT, description
    assert fg(len(head) - 1) == 81
    assert s.screen.attr_at(row, col + len(head) - 1).bold


def test_bash_without_a_description_is_refused(ctx):
    """A call that omits the description runs nothing and says why."""
    ctx.scenario('tool=bash:{"command":"touch ran.txt"},final_text=refused')
    s = ctx.spawn()
    s.submit("run it")
    s.wait_text("refused")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert result.startswith("ERROR: missing description"), result
    assert not (ctx.work / "ran.txt").exists()


def test_bad_tool_json_reports_the_byte_and_input(ctx):
    ctx.scenario('tool=read:{"path":"a",,"limit":1},final_text=bad+json')
    s = ctx.spawn()
    s.submit("read it")
    s.wait_text("bad json")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "bad args json at byte" in result, result
    assert 'near "' in result and ",," in result, result


def test_reading_a_directory_points_to_directory_tools(ctx):
    ctx.scenario('tool=read:{"path":"."},final_text=is+a+directory')
    s = ctx.spawn()
    s.submit("read it")
    s.wait_text("is a directory")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "is a directory; use bash with ls or find" in result, result


def test_write_failure_includes_the_system_reason(ctx):
    path = ctx.write_file("missing", "keep\n")
    args = json.dumps({"path": "missing/file.txt", "content": "x"})
    ctx.scenario(f"tool=write:{args},final_text=not+written")
    s = ctx.spawn()
    s.submit("write it")
    s.wait_text("not written")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "write missing/file.txt failed:" in result, result
    assert "Not a directory" in result, result
    assert path.read_text() == "keep\n"


def test_patch_keeps_a_file_that_ends_without_a_newline(ctx):
    """A hunk ending at EOF matches a last line the file never terminated."""
    ctx.write_file("tail.txt", "one\ntwo")
    diff = (
        "--- a/tail.txt\n+++ b/tail.txt\n@@ -1,2 +1,2 @@\n"
        " one\n-two\n+three\n"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("patch the tail")
    s.wait_text("done")
    s.wait_turn_done()
    assert (ctx.work / "tail.txt").read_text() == "one\nthree"


def test_patch_creates_and_deletes_files(ctx):
    """/dev/null on either side is a file appearing or going away."""
    ctx.write_file("old.txt", "gone\n")
    diff = (
        "--- /dev/null\n+++ b/new.txt\n@@ -0,0 +1,2 @@\n+fresh\n+lines\n"
        "--- a/old.txt\n+++ /dev/null\n@@ -1 +0,0 @@\n-gone\n"
    )
    ctx.scenario(patch_call(diff, final_text="swapped"))
    s = ctx.spawn()
    s.submit("replace the file")
    s.wait_text("swapped")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "new.txt created +2 -0" in result, result
    assert "old.txt deleted" in result, result
    assert (ctx.work / "new.txt").read_text() == "fresh\nlines\n"
    assert not (ctx.work / "old.txt").exists()


def test_patch_over_several_files_is_one_call(ctx):
    """Files of one change are one call, and the header says how many."""
    ctx.write_file("a.txt", "alpha\n")
    ctx.write_file("b.txt", "beta\n")
    diff = (
        "--- a/a.txt\n+++ b/a.txt\n@@ -1 +1 @@\n-alpha\n+ALPHA\n"
        "--- a/b.txt\n+++ b/b.txt\n@@ -1 +1 @@\n-beta\n+BETA\n"
    )
    ctx.scenario(patch_call(diff, final_text="both+applied"))
    s = ctx.spawn()
    s.submit("patch both")
    s.wait_text("both applied")
    s.wait_turn_done()

    assert (ctx.work / "a.txt").read_text() == "ALPHA\n"
    assert (ctx.work / "b.txt").read_text() == "BETA\n"
    assert "\u25c6  patch a.txt +1 more" in s.text(), s.text()


def test_patch_repeated_update_headers_apply_in_order(ctx):
    path = ctx.write_file("edit.txt", "old\n")
    diff = (
        "*** Begin Patch\n*** Update File: edit.txt\n@@\n-old\n+middle\n"
        "*** Update File: edit.txt\n@@\n-middle\n+new\n*** End Patch"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert path.read_text() == "new\n"
    result = ctx.mock.tool_results()[-1]
    assert result.count("edit.txt +2 -2") == 1, result


def test_patch_conflicting_headers_leave_files_untouched(ctx):
    path = ctx.write_file("edit.txt", "old\n")
    diff = (
        "*** Begin Patch\n*** Update File: edit.txt\n@@\n-old\n+new\n"
        "*** Delete File: edit.txt\n*** End Patch"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert ctx.mock.tool_results()[-1].startswith("ERROR:"), ctx.mock.tool_results()
    assert path.read_text() == "old\n"


def test_patch_creates_missing_parent_directories(ctx):
    diff = "*** Begin Patch\n*** Add File: nested/deeper/new.txt\n+new\n*** End Patch"
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("create it")
    s.wait_turn_done()

    assert (ctx.work / "nested/deeper/new.txt").read_text() == "new\n"
    result = ctx.mock.tool_results()[-1]
    assert "created 2 parent directories\n" in result, result


def test_patch_invalid_hunk_does_not_create_parent_directories(ctx):
    path = ctx.write_file("edit.txt", "old\n")
    diff = (
        "*** Begin Patch\n*** Add File: nested/new.txt\n+new\n"
        "*** Update File: edit.txt\n@@\n-missing\n+changed\n*** End Patch"
    )
    ctx.scenario(patch_call(diff, final_text="done"))
    s = ctx.spawn()
    s.submit("edit it")
    s.wait_turn_done()

    assert ctx.mock.tool_results()[-1].startswith("ERROR:"), ctx.mock.tool_results()
    assert not (ctx.work / "nested").exists()
    assert path.read_text() == "old\n"


def test_bash_tool_runs_a_command(ctx):
    """The bash tool's stdout comes back as the tool result."""
    # TODO: placeholder description; write a real one
    args = json.dumps({"command": "echo tool-output-marker", "description": "qzx"})
    ctx.scenario(f"tool=bash:{args},final_text=ran+it")
    s = ctx.spawn()
    s.submit("run echo")
    s.wait_text("ran it")
    s.wait_turn_done()
    assert "tool-output-marker" in s.text()
    assert any("tool-output-marker" in r for r in ctx.mock.tool_results())


def test_bash_empty_output_is_not_described_as_a_bad_offset(ctx):
    # TODO: placeholder description; write a real one
    args = json.dumps({"command": ":", "description": "qzx"})
    ctx.scenario(f"tool=bash:{args},final_text=ran+it")
    s = ctx.spawn()
    s.submit("run it")
    s.wait_text("ran it")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "[command produced no output]" in result, result
    assert "offset 1 is past its end" not in result, result


def test_bash_tool_cannot_reach_the_terminal(ctx):
    """A tool command gets no controlling terminal, so /dev/tty will not open.

    Otherwise a `sudo` password prompt lands in the frame the TUI owns and
    its read races the composer for keystrokes.
    """
    # TODO: placeholder description; write a real one
    args = json.dumps(
        {"command": "echo tty-marker > /dev/tty && echo TTY-WRITABLE || echo NO-TTY",
         "description": "qzx"}
    )
    ctx.scenario(f"tool=bash:{args},final_text=no+terminal")
    s = ctx.spawn()
    s.submit("try the terminal")
    s.wait_text("no terminal")
    s.wait_turn_done()

    results = ctx.mock.tool_results()
    assert any("NO-TTY" in r for r in results), results
    assert not any("TTY-WRITABLE" in r for r in results), results


def test_failing_tool_reports_an_error(ctx):
    """A tool that fails feeds its error back instead of aborting the turn."""
    ctx.scenario('tool=read:{"path":"missing.txt"},final_text=that+file+is+gone')
    s = ctx.spawn()
    s.submit("read a missing file")
    s.wait_text("that file is gone")
    s.wait_turn_done()
    results = ctx.mock.tool_results()
    assert results and results[0].startswith("ERROR:"), results
    text = s.text()
    assert "\u2514\u2500 error: open missing.txt failed" in text, text
    row = s.screen.find_row("\u2514\u2500 error:")
    assert s.screen.attr_at(row, 2).fg == 203, text   # S_RED


def test_unknown_tool_is_reported(ctx):
    """A call to a tool that does not exist is an error, not a crash."""
    ctx.scenario("tool=nosuchtool:{},final_text=oh+well")
    s = ctx.spawn()
    s.submit("call something odd")
    s.wait_text("oh well")
    s.wait_turn_done()
    assert ctx.mock.tool_results()[0].startswith("ERROR:"), ctx.mock.tool_results()


def test_parallel_tool_calls(ctx):
    """Several tool calls in one assistant message all run, in order."""
    ctx.write_file("one.txt", "first file")
    ctx.write_file("two.txt", "second file")
    ctx.scenario(
        'tool=read:{"path":"one.txt"},tool=read:{"path":"two.txt"},'
        "tool_rounds=1,final_text=both+read"
    )
    s = ctx.spawn()
    s.submit("read both")
    s.wait_text("both read")
    s.wait_turn_done()
    text = s.text()
    assert "first file" in text and "second file" in text, text
    assert ctx.mock.tool_results() == ["first file", "second file"]


def test_status_names_the_running_tool(ctx):
    """While a tool runs the spinner row says which one, and the status line
    keeps its colour rather than repeating the word."""
    # TODO: placeholder description; write a real one
    args = json.dumps({"command": "sleep 0.6; echo slept", "description": "qzx"})
    ctx.scenario(f"tool=bash:{args},final_text=finished")
    s = ctx.spawn()
    s.submit("run something slow")
    s.wait_activity("running bash")
    assert s.status_colour() == "working", s.status_line()
    s.wait_text("finished")
    s.wait_turn_done()
    assert s.status_kind() == "ready"


def test_large_tool_output_is_truncated_in_the_transcript(ctx):
    """A big result is trimmed on screen but sent to the model in full."""
    body = "\n".join(f"line {i:04d} of output" for i in range(200))
    ctx.write_file("big.txt", body)
    ctx.scenario('tool=read:{"path":"big.txt"},final_text=that+is+a+lot')
    s = ctx.spawn()
    s.submit("read big.txt")
    s.wait_text("that is a lot")
    s.wait_turn_done()
    assert "\u25be 188 more lines" in s.text(), s.text()
    assert ctx.mock.tool_results()[0].strip().endswith("line 0199 of output")


def test_verbose_shows_every_line_of_a_result(ctx):
    """Verbose drops the transcript's caps; toggling it back restores them."""
    body = "\n".join(f"line {i:04d} of output" for i in range(40))
    ctx.write_file("big.txt", body)
    ctx.scenario('tool=read:{"path":"big.txt"},final_text=all+of+it')
    s = ctx.spawn()
    s.settings_toggle("Verbose tool output")
    s.submit("read big.txt")
    s.wait_text("all of it")
    s.wait_turn_done()

    text = s.text()
    assert "more lines" not in text, text
    assert "line 0039 of output" in text, text
    for _ in range(12):
        s.mouse("wheel-up", 5, 10).sync()
    assert "line 0000 of output" in s.text(), s.text()

    s.settings_toggle("Verbose tool output")
    # tool_rounds counts the whole conversation's tool replies, and the
    # verbose turn already left one behind
    ctx.scenario(
        'tool=read:{"path":"big.txt"},tool_rounds=2,final_text=just+the+head'
    )
    s.submit("read it again")
    s.wait_text("just the head")
    s.wait_turn_done()
    assert "\u25be 28 more lines" in s.text(), s.text()


def test_verbose_shows_a_long_command_whole(ctx):
    """A call header is clipped only while verbose is off."""
    marker = "x" * 1500
    # TODO: placeholder description; write a real one
    args = json.dumps({"command": f"echo {marker}", "description": "qzx"})
    ctx.scenario(f"tool=bash:{args},final_text=ran")
    s = ctx.spawn()
    s.submit("run it")
    s.wait_text("ran")
    s.wait_turn_done()
    assert " ..." in s.text(), s.text()

    s.settings_toggle("Verbose tool output")
    ctx.scenario(f"tool=bash:{args},tool_rounds=2,final_text=ran+again")
    s.submit("run it again")
    s.wait_text("ran again")
    s.wait_turn_done()
    assert " ..." not in s.text(), s.text()


def test_a_command_is_shown_past_one_row_of_bytes(ctx):
    """A command the header once cut at 120 bytes is now shown whole."""
    # TODO: placeholder description; write a real one
    args = json.dumps({"command": "echo hi #" + "x" * 400, "description": "qzx"})
    ctx.scenario(f"tool=bash:{args},final_text=ran")
    s = ctx.spawn()
    s.submit("run it")
    s.wait_text("ran")
    s.wait_turn_done()
    assert " ..." not in s.text(), s.text()


def row_of(s, needle):
    """1-based screen row containing `needle`."""
    r = s.screen.find_row(needle)
    assert r >= 0, f"{needle!r} not on screen\n{s.text()}"
    return r + 1


def click(s, needle, col=6):
    s.mouse("down", row_of(s, needle), col)
    s.mouse("up", row_of(s, needle), col)
    return s.sync()


def read_a_big_file(ctx, s, lines=40):
    body = "\n".join(f"line {i:04d} of output" for i in range(lines))
    ctx.write_file("big.txt", body)
    ctx.scenario('tool=read:{"path":"big.txt"},final_text=that+is+a+lot')
    s.submit("read big.txt")
    s.wait_text("that is a lot")
    s.wait_turn_done()
    return s


def test_verbose_repaints_the_blocks_already_on_screen(ctx):
    """Verbose applies to the transcript, not only to the next tool call."""
    s = ctx.spawn()
    read_a_big_file(ctx, s)
    assert "\u25be 28 more lines" in s.text(), s.text()

    s.settings_toggle("Verbose tool output")
    text = s.text()
    assert "more lines" not in text, text
    assert "line 0039 of output" in text, text

    s.settings_toggle("Verbose tool output")
    assert "\u25be 28 more lines" in s.text(), s.text()


def test_clicking_a_truncated_block_expands_and_folds_it(ctx):
    """The '... N more lines' tail is a click target for that block alone."""
    s = ctx.spawn()
    read_a_big_file(ctx, s)
    assert "\u25be 28 more lines" in s.text(), s.text()

    click(s, "\u25be 28 more lines")
    s.wait_text("\u25b4 show less")
    text = s.text()
    assert "more lines" not in text, text
    assert "line 0039 of output" in text, text

    click(s, "\u25b4 show less")
    s.wait_text("\u25be 28 more lines")
    assert "line 0039 of output" not in s.text(), s.text()


def test_a_cut_command_header_offers_the_rest_in_one_click(ctx):
    """A one-line command too long even for the command width is reachable."""
    # TODO: placeholder description; write a real one
    args = json.dumps({"command": "echo hi #" + "x" * 1500, "description": "qzx"})
    ctx.scenario(f"tool=bash:{args},final_text=ran")
    s = ctx.spawn()
    s.submit("run it")
    s.wait_text("ran")
    s.wait_turn_done()
    assert " ..." in s.text(), s.text()
    assert "\u25be show in full" in s.text(), s.text()

    click(s, "\u25be show in full")
    s.wait_text("\u25b4 show less")
    assert " ..." not in s.text(), s.text()

    click(s, "\u25b4 show less")
    s.wait_text("\u25be show in full")
    assert " ..." in s.text(), s.text()


def test_expanding_one_block_leaves_the_other_truncated(ctx):
    """Expansion is per block: the call's preview is not the result's."""
    command = "\n".join(
        f"printf 'row %02d\\n' {2 * i} {2 * i + 1}" for i in range(11)
    )
    args = json.dumps({"command": command, "description": "print the rows"})
    ctx.scenario(f"tool=bash:{args},final_text=printed")
    s = ctx.spawn(rows=40)
    s.submit("print some rows")
    s.wait_text("printed")
    s.wait_turn_done()
    assert "\u2502 \u25be 3 more lines" in s.text(), s.text()
    assert "\u25be 10 more lines" in s.text(), s.text()

    click(s, "\u2502 \u25be 3 more lines")
    s.wait_text("printf 'row %02d\\n' 20 21")
    text = s.text()
    assert "\u2502 \u25b4 show less" in text, text
    assert "\u25be 10 more lines" in text, text
    assert "row 21" not in text, text


def test_dragging_over_the_tail_selects_instead_of_expanding(ctx):
    """A drag is a copy; only a click on the same row folds a block."""
    s = ctx.spawn()
    read_a_big_file(ctx, s)
    row = row_of(s, "\u25be 28 more lines")
    s.mouse("down", row, 6)
    s.mouse("drag", row, 12)
    s.mouse("up", row, 12).sync()
    assert "\u25be 28 more lines" in s.text(), s.text()
    assert s.screen.clipboard, "the drag should have copied"


def test_expanding_from_a_scrolled_view_keeps_the_block_in_place(ctx):
    """A block unfolded above the viewport's bottom stays where it was."""
    s = ctx.spawn()
    read_a_big_file(ctx, s, lines=200)
    # a second turn leaves the tail room to stay on screen once scrolled
    ctx.scenario("final_text=and+more")
    s.submit("go on")
    s.wait_text("and more")
    s.wait_turn_done()
    # push the tail row up the screen, so the viewport is no longer pinned
    s.mouse("wheel-up", 5, 10)
    s.sync()
    before = row_of(s, "\u25be 188 more lines")

    click(s, "\u25be 188 more lines")
    s.wait_text("\u25b4 show less")
    assert row_of(s, "\u25b4 show less") == before, s.text()


def test_a_foldable_block_looks_clickable_and_answers_the_pointer(ctx):
    """The tail reads as a link and brightens while the pointer is on it."""
    s = ctx.spawn()
    read_a_big_file(ctx, s)
    row = row_of(s, "\u25be 28 more lines")
    col = s.screen.row_text(row - 1).index("\u25be")   # 0-based, the marker

    idle = s.screen.attr_at(row - 1, col)
    assert idle.underline, idle
    assert not idle.bold, idle

    s.mouse("move", row, col + 3).sync()
    hot = s.screen.attr_at(row - 1, col)
    assert hot.underline and hot.bold, hot
    assert hot.bg != idle.bg, (hot, idle)
    # the highlight hugs the label: the block's indent is not part of it
    assert s.screen.attr_at(row - 1, col - 1).bg is None, s.text()

    s.mouse("move", row_of(s, "line 0000 of output"), col).sync()
    assert s.screen.attr_at(row - 1, col) == idle, s.screen.attr_at(row - 1, col)


def blank_above(s, needle):
    """Whether the row above `needle` holds nothing but the scrollbar."""
    row = s.screen.find_row(needle)
    assert row > 0, f"{needle!r} not on screen\n{s.text()}"
    return s.screen.row_text(row - 1).strip("\u2502\u2503 ") == ""


def test_a_replayed_reply_keeps_its_air_above(ctx):
    """A tool result and the reply below it stay one blank row apart."""
    s = ctx.spawn()
    read_a_big_file(ctx, s)
    assert blank_above(s, "that is a lot"), s.text()

    click(s, "\u25be 28 more lines")
    s.wait_text("\u25b4 show less")
    assert blank_above(s, "that is a lot"), s.text()


def test_hovering_a_tail_leaves_the_scrollbar_alone(ctx):
    """The bar keeps its own cell and its own style while a row lights up."""
    s = ctx.spawn()
    read_a_big_file(ctx, s, lines=300)
    row = row_of(s, "\u25be 288 more lines")
    last = s.screen.cols - 1
    s.mouse("move", row, 8).sync()
    assert s.screen.row_text(row - 1)[last] in "\u2502\u2503", s.text()
    assert s.screen.attr_at(row - 1, last).bg is None, s.text()


def test_an_ambiguous_hunk_is_refused(ctx):
    """Context matching twice names no hunk: patching the first is a coin toss."""
    ctx.write_file("twice.txt", "same line\nkeep\nsame line\n")
    diff = "--- a/twice.txt\n+++ b/twice.txt\n@@ -1 +1 @@\n-same line\n+changed\n"
    ctx.scenario(patch_call(diff, final_text="ambiguous"))
    s = ctx.spawn()
    s.submit("patch it")
    s.wait_text("ambiguous")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert result.startswith("ERROR:"), result
    assert "matches 2 places" in result, result
    assert (ctx.work / "twice.txt").read_text() == "same line\nkeep\nsame line\n"


def test_a_failing_hunk_leaves_every_file_untouched(ctx):
    """The patch is written once at the end, so it is all or nothing."""
    ctx.write_file("a.txt", "alpha\n")
    ctx.write_file("b.txt", "beta\n")
    diff = (
        "--- a/a.txt\n+++ b/a.txt\n@@ -1 +1 @@\n-alpha\n+ALPHA\n"
        "--- a/b.txt\n+++ b/b.txt\n@@ -1 +1 @@\n-nowhere\n+x\n"
    )
    ctx.scenario(patch_call(diff, final_text="nothing+changed"))
    s = ctx.spawn()
    s.submit("patch it")
    s.wait_text("nothing changed")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert "b.txt hunk 1: context not found" in result, result
    assert (ctx.work / "a.txt").read_text() == "alpha\n"
    assert (ctx.work / "b.txt").read_text() == "beta\n"


def test_a_hunk_sees_what_the_hunk_before_it_left(ctx):
    """Hunks apply in order against the running file, not the original."""
    ctx.write_file("chain.txt", "one\ntail\n")
    diff = (
        "--- a/chain.txt\n+++ b/chain.txt\n"
        "@@ -1,2 +1,2 @@\n-one\n+two\n tail\n"
        "@@ -1,2 +1,2 @@\n-two\n+three\n tail\n"
    )
    ctx.scenario(patch_call(diff, final_text="chained"))
    s = ctx.spawn()
    s.submit("chain them")
    s.wait_text("chained")
    s.wait_turn_done()
    assert (ctx.work / "chain.txt").read_text() == "three\ntail\n"


def test_many_hunks_over_a_large_file_all_land(ctx):
    """The body is edited in place across hunks: every one must still apply.

    A hunk is located in what the hunks before it left, so an in-place edit
    has to leave the same bytes a full rebuild would. Sixty hunks spread over
    a thousand lines, each keyed by a unique line, catch an edit that wrote to
    a stale offset or lost the tail after a growth.
    """
    lines = [f"line {i:04d}" for i in range(1000)]
    ctx.write_file("wide.txt", "\n".join(lines) + "\n")
    targets = list(range(5, 1000, 17))
    hunks = "".join(
        f"@@ -{i} +{i} @@\n-line {i:04d}\n+LINE {i:04d} patched\n"
        for i in targets
    )
    diff = "--- a/wide.txt\n+++ b/wide.txt\n" + hunks
    ctx.scenario(patch_call(diff, final_text="all+applied"))
    s = ctx.spawn()
    s.submit("patch every one")
    s.wait_text("all applied")
    s.wait_turn_done()

    result = ctx.mock.tool_results()[-1]
    assert not result.startswith("ERROR:"), result
    assert f"+{len(targets)} -{len(targets)}" in result, result
    want = list(lines)
    for i in targets:
        want[i] = f"LINE {i:04d} patched"
    assert (ctx.work / "wide.txt").read_text() == "\n".join(want) + "\n"


def test_a_hunk_that_grows_the_file_keeps_the_tail(ctx):
    """Insertions past the buffer's reserve must not truncate what follows."""
    ctx.write_file("grow.txt", "head\nmiddle\ntail\n")
    added = "".join(f"+filler {i:03d}\n" for i in range(200))
    diff = (
        "--- a/grow.txt\n+++ b/grow.txt\n"
        "@@ -1,3 +1,203 @@\n head\n-middle\n" + added + " tail\n"
    )
    ctx.scenario(patch_call(diff, final_text="grown"))
    s = ctx.spawn()
    s.submit("grow it")
    s.wait_text("grown")
    s.wait_turn_done()

    body = (ctx.work / "grow.txt").read_text()
    want = "head\n" + "".join(f"filler {i:03d}\n" for i in range(200)) + "tail\n"
    assert body == want, body[:200]


def test_a_second_turn_still_gets_its_tool_call(ctx):
    """The mock's round budget is per turn, not per conversation.

    A budget spent conversation-wide made the second scenario in a session
    answer with plain text, so any case measuring or asserting a tool call
    after the first one quietly checked a turn that ran no tool at all.
    """
    ctx.write_file("one.txt", "first file\n")
    ctx.write_file("two.txt", "second file\n")
    ctx.scenario('tool=read:{"path":"one.txt"},final_text=read+one')
    s = ctx.spawn()
    s.submit("read one")
    s.wait_text("read one")
    s.wait_turn_done()

    ctx.scenario('tool=read:{"path":"two.txt"},final_text=read+two')
    s.submit("read two")
    s.wait_text("read two")
    s.wait_turn_done()

    # the second turn ran its own tool call rather than answering plain text
    tools = [m["content"] for m in ctx.mock.requests[-1]["messages"]
             if m.get("role") == "tool"]
    assert tools == ["first file\n", "second file\n"], tools


def test_a_read_header_names_the_page_it_asked_for(ctx):
    """Two reads of one file differ by their range, so the range is on screen."""
    ctx.write_file("big.txt", "\n".join(f"line {i:04d}" for i in range(400)))
    ctx.scenario(
        'tool=read:{"path":"big.txt","offset":100,"limit":3},'
        'tool=read:{"path":"big.txt","offset":398},'
        'tool_rounds=1,final_text=two+pages'
    )
    s = ctx.spawn()
    s.submit("read both pages")
    s.wait_text("two pages")
    s.wait_turn_done()

    text = s.text()
    assert "\u25c6  read big.txt lines 100-102" in text, text
    assert "\u25c6  read big.txt from line 398" in text, text


def test_a_read_of_the_whole_file_names_no_range(ctx):
    """A call that asked for no page has none to report."""
    ctx.write_file("notes.txt", "hello\n")
    ctx.scenario('tool=read:{"path":"notes.txt"},final_text=read+it')
    s = ctx.spawn()
    s.submit("read notes.txt")
    s.wait_text("read it")
    s.wait_turn_done()
    text = s.text()
    assert "\u25c6  read notes.txt" in text, text
    assert "line" not in text.split("\u25c6  read notes.txt")[1].split("\n")[0], text


def test_a_long_turn_runs_to_its_end(ctx):
    """No round cap: a turn wide enough to outrun one still reaches its reply."""
    ctx.write_file("one.txt", "first file")
    ctx.scenario(
        'tool=read:{"path":"one.txt"},tool_rounds=40,final_text=all+the+way'
    )
    s = ctx.spawn()
    s.submit("keep reading")
    s.wait_text("all the way")
    s.wait_turn_done()
    # 40 rounds of tool calls, then the round that answered
    assert len(ctx.mock.requests) == 41, len(ctx.mock.requests)
    assert s.status_kind() == "ready"
    assert "stopped" not in s.text(), s.text()


def test_binary_tool_output_is_sent_as_valid_utf8(ctx):
    """A tool that prints raw bytes must not put them on the wire verbatim.

    A JSON body is UTF-8 by definition (RFC 8259), so a provider rejects a
    request carrying the tail of /dev/urandom. What the tool answers is
    replayed, so the sanitising belongs to the serialiser, not the tool.
    """
    # TODO: placeholder description; write a real one
    args = json.dumps({"command": "head -c 4096 /dev/urandom", "description": "qzx"})
    ctx.scenario(f"tool=bash:{args},final_text=handled")
    s = ctx.spawn()
    s.submit("dump some bytes")
    s.wait_text("handled")
    s.wait_turn_done()

    assert ctx.mock.bad_utf8 == [], f"{len(ctx.mock.bad_utf8)} non-UTF-8 bodies"
    results = ctx.mock.tool_results()
    assert results, ctx.mock.requests
    results[-1].encode("utf-8")          # decoded cleanly, so it round-trips


def test_read_of_an_image_with_images_off_is_refused(ctx):
    """An image with images off returns an explanation, not binary text."""
    (ctx.work / "shot.png").write_bytes(png(1200, 800))
    ctx.scenario('tool=read:{"path":"shot.png"},final_text=that+is+a+picture')
    s = ctx.spawn(ARQAN_IMAGES="off")
    s.submit("read shot.png")
    s.wait_text("that is a picture")
    s.wait_turn_done()

    results = ctx.mock.tool_results()
    assert results and results[0].startswith("ERROR:"), results
    assert "images are not available in this session" in results[0], \
        results[0]
    assert "\ufffd" not in results[0], results[0]
    text = s.text()
    assert "images are not available in this session" in text, text


def test_read_of_a_binary_file_is_refused(ctx):
    """A file with a NUL byte in its head is binary, so read points at bash."""
    (ctx.work / "a.out").write_bytes(b"\x7fELF\x02\x01\x01" + bytes(120))
    ctx.scenario('tool=read:{"path":"a.out"},final_text=not+text')
    s = ctx.spawn()
    s.submit("read a.out")
    s.wait_text("not text")
    s.wait_turn_done()

    results = ctx.mock.tool_results()
    assert results and results[0].startswith("ERROR:"), results
    assert "a.out is a binary file" in results[0], results[0]
    assert "Use bash" in results[0], results[0]


def test_read_of_utf8_text_still_pages(ctx):
    """The binary guard tests the head for a NUL, not for plain ASCII."""
    (ctx.work / "utf8.txt").write_text("h\u00e9llo \u2014 w\u00f6rld\n",
                                       encoding="utf-8")
    ctx.scenario('tool=read:{"path":"utf8.txt"},final_text=read+it')
    s = ctx.spawn()
    s.submit("read utf8.txt")
    s.wait_text("read it")
    s.wait_turn_done()

    assert ctx.mock.tool_results() == ["h\u00e9llo \u2014 w\u00f6rld\n"], \
        ctx.mock.tool_results()
