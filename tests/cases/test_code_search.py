"""code_search: structural search through ast-grep, offered only when it is
installed. The cases that run the real program return early without it."""

import json
import os
import shutil
import stat

ON = {"ARQAN_TEST_CODE_SEARCH": "1"}

C_SOURCE = """\
#include <stdio.h>
#define MAX 4
#define TWICE(x) helper(x) + helper(x)

typedef struct Pair { int a, b; } Pair;
struct Node { int v; };
enum Color { RED, BLUE };
static int counter = 0;
int helper(int x);

static int square(int x) {
    return x * x;
}

int helper(int x) {
    /* helper is cited in a comment */
    printf("helper\\n");
    if (x <= 0) return 0;
    return square(x) + helper(x - 1);
}

int main(void) {
    int (*fp)(int) = helper;
    return helper(MAX) + fp(1) + TWICE(2);
}
"""


def have_ast_grep() -> bool:
    return shutil.which("ast-grep") is not None


def run(ctx, args: dict, **env) -> str:
    """One code_search call, and what the model got back for it."""
    ctx.scenario("tool=code_search:" + json.dumps(args, separators=(",", ":"))
                 + ",final_text=searched")
    s = ctx.spawn(**{**ON, **env})
    s.submit("search")
    s.wait_text("searched")
    s.wait_turn_done()
    s.close()
    return ctx.mock.tool_results()[-1]


def tools_offered(ctx, **env) -> set:
    ctx.scenario("final_text=done")
    s = ctx.spawn(**env)
    s.submit("hello")
    s.wait_turn_done()
    s.close()
    return {t["function"]["name"] for t in ctx.mock.requests[-1]["tools"]}


def test_the_tool_is_offered_only_with_ast_grep_on_path(ctx):
    """A tool the model cannot run is not offered at all."""
    empty = ctx.tmp / "empty-bin"
    empty.mkdir()
    assert "code_search" not in tools_offered(ctx, **ON, PATH=str(empty))
    if not have_ast_grep():
        return
    assert "code_search" in tools_offered(ctx, **ON)


def test_a_program_named_ast_grep_that_is_not_executable_is_skipped(ctx):
    bin_dir = ctx.tmp / "bin"
    bin_dir.mkdir()
    (bin_dir / "ast-grep").write_text("#!/bin/sh\n")
    assert "code_search" not in tools_offered(ctx, **ON, PATH=str(bin_dir))


def fake_ast_grep(ctx, script: str) -> str:
    """A stand-in ast-grep that prints what the script says; returns PATH."""
    bin_dir = ctx.tmp / "fake-bin"
    bin_dir.mkdir(exist_ok=True)
    exe = bin_dir / "ast-grep"
    exe.write_text("#!/bin/sh\n" + script)
    exe.chmod(exe.stat().st_mode | stat.S_IXUSR)
    return f"{bin_dir}:{os.environ.get('PATH', '/usr/bin:/bin')}"


def test_ast_grep_runs_with_no_shell_and_with_project_config_ignored(ctx):
    """The query reaches ast-grep as one argument, never through a shell,
    and the flags that keep a project's sgconfig.yml and native grammars
    out are always there. Landlock is off so the stand-in can log."""
    log = ctx.tmp / "argv.txt"
    path = fake_ast_grep(ctx, f'for a in "$@"; do printf "%s\\0" "$a"; done '
                              f'>> {log}; printf "\\0" >> {log}\n')
    ctx.write_file("a.c", "int x;\n")
    run(ctx, {"mode": "pattern", "lang": "c", "pattern": "f($A); $(touch pwned)",
              "path": "a.c"}, PATH=path, ARQAN_TEST_NO_LANDLOCK="1")
    scan, debug, _ = log.read_text().split("\0\0")
    argv = scan.split("\0")
    assert not (ctx.work / "pwned").exists()
    assert argv[:2] == ["scan", "-c"], argv
    assert argv[2] == "/dev/null", argv
    assert "--custom-languages" in argv and "ignore" in argv, argv
    assert argv[-2:] == ["--", "a.c"], argv
    rules = argv[argv.index("--inline-rules") + 1]
    assert "f($A); $(touch pwned)" in rules, rules
    assert debug.split("\0")[:5] == ["run", "-c", "/dev/null",
                                     "--custom-languages", "ignore"], debug


def test_a_failure_of_ast_grep_is_reported_with_its_message(ctx):
    path = fake_ast_grep(ctx, 'echo "Error: Cannot parse rule" >&2; exit 2\n')
    ctx.write_file("a.c", "int x;\n")
    out = run(ctx, {"mode": "outline", "path": "a.c"}, PATH=path)
    assert "exit code 2" in out, out
    assert "Cannot parse rule" in out, out


def test_ast_grep_help_and_decoration_are_left_out_of_an_error(ctx):
    """Only the lines that say what is wrong reach the model."""
    msg = ("Error: Cannot parse rule INLINE_RULES\n"
           "Help: The file is not a valid ast-grep rule. Please refer to doc.\n"
           "See also: https://ast-grep.github.io/guide/rule-config.html\n"
           "\n"
           "\u2716 Caused by\n"
           "\u2570\u25bb Rule contains invalid kind matcher.\n"
           "\u2570\u25bb Kind `nope` is invalid.\n")
    script = ctx.tmp / "msg.txt"
    script.write_text(msg)
    path = fake_ast_grep(ctx, f"cat {script} >&2; exit 8\n")
    ctx.write_file("a.c", "int x;\n")
    out = run(ctx, {"mode": "rule", "lang": "c", "rule": {"kind": "nope"}},
              PATH=path, ARQAN_TEST_NO_LANDLOCK="1")
    assert out == ("ERROR: ast-grep failed with exit code 8:\n"
                   "Rule contains invalid kind matcher.\n"
                   "Kind `nope` is invalid."), out


def test_a_search_finishes_while_a_user_message_waits(ctx):
    """A search cannot become a job, so a message the user queues waits for
    it instead of killing it. Landlock is off so the stand-in can leave its
    mark."""
    mark = ctx.tmp / "searched.txt"
    path = fake_ast_grep(ctx, f"sleep 2; touch {mark}\n")
    ctx.write_file("a.c", "int x;\n")
    ctx.scenario('tool=code_search:{"mode":"outline","path":"a.c"},'
                 'final_text=never')
    s = ctx.spawn(**ON, PATH=path, ARQAN_TEST_NO_LANDLOCK="1")
    s.submit("search")
    s.wait_activity("running code_search")
    ctx.scenario("text=heard+you,final_text=heard+you")
    s.submit("something else")
    s.wait_text("heard you")
    s.wait_turn_done()
    out = ctx.mock.tool_results()[0]
    assert mark.exists(), out
    assert "user message" not in out, out
    assert "interrupted" not in out, out


def test_a_json_line_too_long_to_hold_is_counted_not_parsed(ctx):
    """A match bigger than the line buffer is dropped and named, and the
    matches after it still count."""
    good = json.dumps({"file": "a.c", "ruleId": "match", "text": "x",
                       "lines": "int x;",
                       "range": {"byteOffset": {"start": 0, "end": 1},
                                 "start": {"line": 0, "column": 0},
                                 "end": {"line": 0, "column": 1}}})
    path = fake_ast_grep(
        ctx, "head -c 5000000 /dev/zero | tr '\\0' a; echo\n"
             f"printf '%s\\n' '{good}'\n")
    ctx.write_file("a.c", "int x;\n")
    out = run(ctx, {"mode": "pattern", "lang": "c", "pattern": "x",
                    "path": "a.c"}, PATH=path)
    assert out.startswith("1 match in 1 file\n"), out
    assert ("[1 match not listed: its code is too large; search with a "
            "narrower pattern]") in out, out


def test_bad_arguments_are_refused_before_ast_grep_runs(ctx):
    log = ctx.tmp / "ran"
    path = fake_ast_grep(ctx, f"touch {log}\n")
    ctx.write_file("a.c", "int x;\n")
    cases = [
        ({"mode": "grep"}, "mode must be"),
        ({"mode": "callers"}, "needs name"),
        ({"mode": "definition", "name": "a.b"}, "needs name"),
        ({"mode": "definition", "name": "a b-c"}, "needs name"),
        ({"mode": "callers", "name": " , "}, "needs name"),
        ({"mode": "definition", "name": " ".join(f"n{i}" for i in range(9))},
         "up to 8 of them"),
        ({"mode": "pattern", "pattern": "x"}, "needs lang"),
        ({"mode": "pattern", "lang": "c c", "pattern": "x"}, "lang must be"),
        ({"mode": "outline", "lang": "java"},
         "outline, definition and callers know"),
        ({"mode": "rule", "lang": "c", "rule": "kind: x"}, "rule object"),
        ({"mode": "outline", "path": "missing.c"}, "does not exist"),
        ({"mode": "outline", "path": "a\u0000.c"}, "path holds a NUL byte"),
        ({"mode": "outline", "limit": 0}, "limit must be"),
    ]
    for args, want in cases:
        out = run(ctx, args, PATH=path)
        assert want in out, (args, out)
    assert not log.exists()


# ---- with the real ast-grep ----------------------------------------------


def test_outline_lists_definitions_with_line_ranges(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("src/a.c", C_SOURCE)
    out = run(ctx, {"mode": "outline", "path": "src"})
    assert out.startswith("11 definitions in 1 file\n"), out
    for line in ("  2 macro MAX", "  3 macro TWICE", "  5 typedef Pair",
                 "  5 struct Pair", "  6 struct Node", "  7 enum Color",
                 "  8 var counter", "  9 proto helper", "  11-13 fn square",
                 "  15-20 fn helper", "  22-25 fn main"):
        assert line + "\n" in out, (line, out)


def test_definition_returns_the_source_of_each_definition(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = run(ctx, {"mode": "definition", "name": "helper"})
    assert out.startswith("2 definitions of helper\n"), out
    assert "a.c:9 proto helper\nint helper(int x);\n" in out, out
    assert "a.c:15-20 fn helper\nint helper(int x) {\n" in out, out
    assert "return square(x) + helper(x - 1);\n}" in out, out


def test_callers_name_the_function_and_list_every_other_mention(ctx):
    """A call in a macro body and a use as a value are not calls to
    tree-sitter, so they show as other mentions instead of vanishing."""
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = run(ctx, {"mode": "callers", "name": "helper", "lang": "c"})
    assert out.startswith("2 calls to helper and 6 other mentions in 1 file\n"
                          "a.c\n"), out
    body = out.split("\n", 1)[1]
    assert body == (
        "a.c\n"
        "  3 other: #define TWICE(x) helper(x) + helper(x)\n"
        "  9 other: int helper(int x);\n"
        "  15 other: int helper(int x) {\n"
        "  16 other: /* helper is cited in a comment */\n"
        "  17 other: printf(\"helper\\n\");\n"
        "  19 call in helper: return square(x) + helper(x - 1);\n"
        "  23 other: int (*fp)(int) = helper;\n"
        "  24 call in main: return helper(MAX) + fp(1) + TWICE(2);\n"), body


def test_definition_takes_several_names_in_one_search(ctx):
    """Separated by spaces or commas; a repeat counts once, and a name with
    no definition is named."""
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = run(ctx, {"mode": "definition",
                    "name": "square, MAX absent square"})
    assert out == ("2 definitions of square, MAX, absent\n"
                   "[no definition of absent]\n"
                   "a.c:2 macro MAX\n"
                   "#define MAX 4\n"
                   "\n"
                   "a.c:11-13 fn square\n"
                   "static int square(int x) {\n"
                   "    return x * x;\n"
                   "}\n"), out


def test_callers_of_several_names_say_which_name_each_row_is_for(ctx):
    """Two calls on one line to different names stay two rows, and a mention
    on a line with a call to another name is still listed."""
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = run(ctx, {"mode": "callers", "name": "helper square absent"})
    assert out == (
        "3 calls to helper, square, absent and 7 other mentions in 1 file\n"
        "[no call or other mention of absent]\n"
        "a.c\n"
        "  3 other mention of helper: #define TWICE(x) helper(x) + helper(x)\n"
        "  9 other mention of helper: int helper(int x);\n"
        "  11 other mention of square: static int square(int x) {\n"
        "  15 other mention of helper: int helper(int x) {\n"
        "  16 other mention of helper: /* helper is cited in a comment */\n"
        "  17 other mention of helper: printf(\"helper\\n\");\n"
        "  19 call to square in helper: return square(x) + helper(x - 1);\n"
        "  19 call to helper in helper: return square(x) + helper(x - 1);\n"
        "  23 other mention of helper: int (*fp)(int) = helper;\n"
        "  24 call to helper in main: return helper(MAX) + fp(1) + TWICE(2);"
        "\n"), out


def test_a_mention_on_a_line_with_a_call_to_another_name_is_kept(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.c", "int f(int);\nint g;\n"
                          "int h(void) { return f(g); }\n")
    out = run(ctx, {"mode": "callers", "name": "f g"})
    assert out == ("1 call to f, g and 3 other mentions in 1 file\n"
                   "a.c\n"
                   "  1 other mention of f: int f(int);\n"
                   "  2 other mention of g: int g;\n"
                   "  3 call to f in h: int h(void) { return f(g); }\n"
                   "  3 other mention of g: int h(void) { return f(g); }\n"), out


def test_a_c_call_pattern_with_one_argument_still_matches(ctx):
    """On its own `square($A)` parses as a macro type and matches nothing;
    the tool parses it as a call."""
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = run(ctx, {"mode": "pattern", "lang": "c", "pattern": "square($A)"})
    assert out.startswith("1 match in 1 file\n"), out
    assert "  19: return square(x) + helper(x - 1);" in out, out


def test_a_pattern_that_does_not_parse_shows_how_it_parsed(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = run(ctx, {"mode": "pattern", "lang": "c", "pattern": "x +* y"})
    assert out.startswith("0 matches\n"
                          "The pattern does not parse cleanly as c:\n"
                          "translation_unit"), out
    assert "ERROR" in out, out
    assert "Debug AST" not in out, out


def test_a_pattern_ast_grep_refuses_shows_how_it_parsed(ctx):
    """ast-grep answers `foo(` with an error about rules needing a kind;
    the parse tree says what is wrong with the pattern."""
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = run(ctx, {"mode": "pattern", "lang": "c", "pattern": "foo("})
    assert out.startswith("ERROR: The pattern does not parse cleanly as c:\n"
                          "translation_unit"), out
    assert "ERROR (" in out, out
    assert "kind" not in out, out


def test_a_pattern_that_parses_but_matches_nothing_shows_no_tree(ctx):
    """The tool searches a one-argument C call as a call, so the tree of
    the bare pattern, a macro type, would mislead."""
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = run(ctx, {"mode": "pattern", "lang": "c",
                    "pattern": "nonexistent_fn($A)"})
    assert out == "0 matches\n", out


def test_a_rule_object_passes_through(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = run(ctx, {"mode": "rule", "lang": "c", "rule": {
        "kind": "return_statement",
        "has": {"stopBy": "end", "kind": "call_expression",
                "has": {"field": "function", "regex": "^square$"}}}})
    assert out.startswith("1 match in 1 file\n"), out
    assert "  19: return square(x)" in out, out


def test_a_project_sgconfig_does_not_change_what_is_parsed(ctx):
    """An sgconfig.yml in the project could map other files to a language
    or load grammars; the tool reads none of it."""
    if not have_ast_grep():
        return
    ctx.write_file("sgconfig.yml", 'ruleDirs: []\nlanguageGlobs:\n  c: ["*.txt"]\n')
    ctx.write_file("notes.txt", "int f(void) { return square(1); }\n")
    out = run(ctx, {"mode": "pattern", "lang": "c", "pattern": "square($A)"})
    assert out.startswith("0 matches"), out


def test_a_long_result_pages_and_says_how_to_continue(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.c", "".join(f"int f{i}(void) {{ return {i}; }}\n"
                                  for i in range(30)))
    first = {"mode": "outline", "path": "a.c", "limit": 10}
    second = {"mode": "outline", "path": "a.c", "offset": 11, "limit": 10}
    ctx.scenario("tool=code_search:" + json.dumps(first) + ",tool=code_search:"
                 + json.dumps(second) + ",final_text=searched")
    s = ctx.spawn(**ON)
    s.submit("search")
    s.wait_text("searched")
    s.wait_turn_done()
    s.close()
    out, out2 = ctx.mock.tool_results()[-2:]
    assert out.startswith("30 definitions in 1 file\na.c\n"), out
    assert "  1 fn f0\n" in out and "  10 fn f9\n" in out, out
    assert "  11 fn f10" not in out, out
    assert ('[continue with code_search {"mode":"outline","path":"a.c",'
            '"offset":11,"limit":10}]') in out, out
    assert "[full output: " in out, out
    spill = out.split("[full output: ")[1].split(",")[0]
    assert out2.split("\n")[1:3] == ["a.c", "  11 fn f10"], out2
    assert f"[full output: {spill}," in out2, "one spill file serves every page"


def test_a_page_that_starts_inside_a_file_names_the_file(ctx):
    if not have_ast_grep():
        return
    for name in ("a.c", "b.c"):
        ctx.write_file(name, "".join(f"int {name[0]}{i}(void) {{ return 0; }}\n"
                                     for i in range(5)))
    out = run(ctx, {"mode": "outline", "offset": 7, "limit": 2})
    assert out.split("\n")[:4] == ["10 definitions in 2 files", "b.c",
                                   "  2 fn b1", "  3 fn b2"], out


def test_two_calls_on_one_line_show_one_row_with_their_count(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.c", "int f(int);\n"
                          "int g(void) { return f(1) + f(2); }\n")
    out = run(ctx, {"mode": "callers", "name": "f"})
    assert out == ("2 calls to f and 1 other mention in 1 file\n"
                   "a.c\n"
                   "  1 other: int f(int);\n"
                   "  2 call in g (2 calls): int g(void) { return f(1) + f(2); }"
                   "\n"), out
    out = run(ctx, {"mode": "pattern", "lang": "c", "pattern": "f($A)"})
    assert out == ("2 matches in 1 file\n"
                   "a.c\n"
                   "  2 (2 matches): int g(void) { return f(1) + f(2); }\n"), out


def test_a_macro_definition_ends_on_its_own_line(ctx):
    """tree-sitter ends a #define at column 0 of the next line, so ast-grep
    sends that line too."""
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = run(ctx, {"mode": "definition", "name": "MAX"})
    assert out == ("1 definition of MAX\n"
                   "a.c:2 macro MAX\n"
                   "#define MAX 4\n"), out


def test_an_empty_result_names_a_missing_language(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("notes.md", "# helper\n")
    ctx.write_file("a.py", "def helper(): pass\n")
    out = run(ctx, {"mode": "outline", "path": "notes.md"})
    assert out == ("0 definitions\n"
                   "[no c, cpp, csharp, python, rust, go, javascript, "
                   "typescript, tsx, kotlin, swift file at notes.md; pattern "
                   "and rule take other languages]\n"), out
    out = run(ctx, {"mode": "definition", "name": "helper", "lang": "c"})
    assert out == "0 definitions of helper\n[no c file at .]\n", out
    out = run(ctx, {"mode": "callers", "name": "absent", "lang": "py"})
    assert out == "0 calls to absent and 0 other mentions\n", out


def test_mentions_are_found_in_a_file_too_big_for_one_json_line(ctx):
    """ast-grep would send the whole file through one JSON line; the tool
    reads the file itself instead."""
    if not have_ast_grep():
        return
    pad = "// padding line for a large source file\n" * 150_000
    ctx.write_file("big.c", pad + "int g(void) { return helper(1); }\n"
                   "/* helper */\n")
    out = run(ctx, {"mode": "callers", "name": "helper", "path": "big.c"})
    assert out.startswith("1 call to helper and 1 other mention in 1 file\n"),\
        out
    assert "  150002 other: /* helper */" in out, out
    assert "not listed" not in out, out


def test_a_file_ast_grep_skips_is_named_and_read_for_mentions(ctx):
    """ast-grep skips a file over 3 MB and 200000 lines without a word."""
    if not have_ast_grep():
        return
    pad = "// padding line for a source file over sixteen megabytes\n"
    ctx.write_file("huge.c", pad * 300_000
                   + "int g(void) { return helper(1); }\n")
    ctx.write_file("a.c", "int helper(int x) { return x; }\n")
    out = run(ctx, {"mode": "callers", "name": "helper", "path": "huge.c"})
    assert out.startswith(
        "0 calls to helper and 1 other mention in 1 file\n"
        "[huge.c is over 3 MB and 200000 lines, too large for ast-grep; its "
        "calls are listed as other]\n"
        "huge.c\n"
        "  300001 other: int g(void) { return helper(1); }\n"), out
    out = run(ctx, {"mode": "outline"})
    assert out.startswith("1 definition in 1 file\n"
                          "[not searched: huge.c is over 3 MB and 200000 "
                          "lines]\n"), out


def test_a_file_that_is_not_utf8_is_counted(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.c", "int f(void) { return 0; }\n")
    (ctx.work / "b.c").write_bytes(b"/* caf\xe9 */ int g(void) { return 0; }\n")
    (ctx.work / "empty.c").write_bytes(b"")
    out = run(ctx, {"mode": "outline"})
    assert out.startswith("1 definition in 1 file\n"
                          "[not searched: 1 file that is not UTF-8]\n"), out


def test_a_definition_too_big_for_one_json_line_is_still_listed(ctx):
    """Its source is over 4 MB as JSON, so the range and name are taken
    from either side of the big strings."""
    if not have_ast_grep():
        return
    ctx.write_file("a.c", "int big(void) {\n" + "    x = 1;\n" * 250_000
                   + "}\nint small(void) { return 0; }\n")
    out = run(ctx, {"mode": "outline"})
    assert out == ("2 definitions in 1 file\n"
                   "a.c\n"
                   "  1-250002 fn big\n"
                   "  250003 fn small\n"), out
    out = run(ctx, {"mode": "definition", "name": "big"})
    assert out == ("1 definition of big\n"
                   "a.c:1-250002 fn big\n"
                   "[too long to show; read these lines]\n"), out


def test_a_definition_with_a_line_too_long_for_a_page_still_advances(ctx):
    if not have_ast_grep():
        return
    long_line = "    int t[] = {" + ", ".join(["1"] * 4000) + "};\n"
    ctx.write_file("a.c", "int f(void) {\n" + long_line + "    return 0;\n}\n")
    out = run(ctx, {"mode": "definition", "name": "f"})
    assert '"offset":3' in out, out
    out = run(ctx, {"mode": "definition", "name": "f", "offset": 3})
    assert "int t[] = {1, 1, 1" in out, out
    assert " [line clipped]\n    return 0;\n}\n" in out, out
    assert "[full output: " in out, out


def test_an_empty_result_adds_no_note(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    assert run(ctx, {"mode": "definition", "name": "absent"}) == \
        "0 definitions of absent\n"
    assert run(ctx, {"mode": "definition", "name": "absent other"}) == \
        "0 definitions of absent, other\n"


CS_SOURCE = """\
namespace App.Core {
public interface IShape { double Area(); }
public record Point(int X, int Y);
public class Circle : IShape {
    public double Radius { get; set; }
    public Circle(double r) { Radius = r; }
    public double Area() { return Helper(Radius) * 3.14; }
    static double Helper(double x) { return x * x; }
}
static class Program {
    static void Main() { var c = new Circle(2); c.Area(); }
}
}
"""


def test_csharp_has_outline_definition_and_callers(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.cs", CS_SOURCE)
    out = run(ctx, {"mode": "outline", "path": "a.cs"})
    for line in ("  1-13 namespace App.Core", "  2 interface IShape",
                 "  3 record Point", "  4-9 class Circle",
                 "  5 property Radius", "  6 ctor Circle", "  7 method Area",
                 "  8 method Helper", "  10-12 class Program",
                 "  11 method Main"):
        assert line + "\n" in out, (line, out)
    out = run(ctx, {"mode": "definition", "name": "Helper", "lang": "cs"})
    assert "a.cs:8 method Helper\n" in out, out
    out = run(ctx, {"mode": "callers", "name": "Circle", "lang": "csharp"})
    assert "  11 call in Main: static void Main()" in out, out
    out = run(ctx, {"mode": "callers", "name": "Area"})
    assert "  11 call in Main" in out, out


KT_SOURCE = """\
package app.core
typealias Name = String
const val MAX = 4
interface Shape { fun area(): Double }
enum class Color(val hex: String) { RED("a"); fun up() = name }
data class Point(val x: Int, y: Int)
open class Circle<T>(r: Double) : Shape {
    val d: Double get() = 2.0
    constructor(n: Int) : this(n.toDouble()) { helper(n) }
    override fun area(): Double = helper(1)
    private suspend fun <A> helper(a: A): Double {
        val local = 1.0
        return local
    }
    companion object Named { fun make() = Circle<Int>(1) }
}
object Registry : Circle<Int>(2) { fun all() = Named.make() }
fun String.shout() {
    val c = pkg.Circle<Int>(2)
    c?.area()
    c.apply { area() }
    c plus 2
    helper<Int>(3)
}
"""


def test_kotlin_has_outline_definition_and_callers(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.kt", KT_SOURCE)
    out = run(ctx, {"mode": "outline", "path": "a.kt"})
    for line in ("  2 type Name", "  3 property MAX", "  4 interface Shape",
                 "  4 fn area", "  5 enum Color", "  5 param hex",
                 "  5 fn up", "  6 class Point", "  6 param x",
                 "  7-16 class Circle", "  8 property d", "  9 ctor Circle",
                 "  10 fn area", "  11-14 fn helper", "  15 object Named",
                 "  15 fn make", "  17 object Registry", "  17 fn all",
                 "  18-24 fn shout"):
        assert line + "\n" in out, (line, out)
    assert out.startswith("19 definitions in 1 file\n"), out
    out = run(ctx, {"mode": "definition", "name": "helper", "lang": "kt"})
    assert out.startswith("1 definition of helper\na.kt:11-14 fn helper\n"), out


def test_kotlin_finds_constructor_infix_and_lambda_calls(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.kt", KT_SOURCE)
    out = run(ctx, {"mode": "callers", "name": "Circle", "lang": "kotlin"})
    assert out.startswith("3 calls to Circle and "), out
    assert "  15 call in make: " in out, out
    assert "  17 call: object Registry" in out, out
    assert "  19 call in shout: val c = " in out, out
    out = run(ctx, {"mode": "callers", "name": "helper"})
    assert out.startswith("3 calls to helper and "), out
    assert "  9 call in Circle: " in out, out
    assert "  10 call in area: " in out, out
    assert "  23 call in shout: " in out, out
    out = run(ctx, {"mode": "callers", "name": "area"})
    assert "  20 call in shout: c?.area()" in out, out
    assert "  21 call in shout: c.apply { area() }" in out, out
    out = run(ctx, {"mode": "callers", "name": "apply"})
    assert "  21 call in shout: " in out, out
    out = run(ctx, {"mode": "callers", "name": "plus"})
    assert "  22 call in shout: c plus 2" in out, out
    out = run(ctx, {"mode": "callers", "name": "c"})
    assert out.startswith("0 calls to c and "), out


SWIFT_SOURCE = """\
import Foundation
typealias Name = String
let maxCount = 4
protocol Shape { associatedtype Unit
    var side: Double { get }
    func area() -> Double
}
enum Color: String { case red, green; func up() -> String { rawValue } }
struct Point: Equatable { let x: Int
    static func == (a: Point, b: Point) -> Bool { helper(a.x) }
}
open class Circle<T>: Shape {
    lazy var side: Double = helper(1)
    var width: Int {
        get { helper(2) }
        set { helper(newValue) }
    }
    init(n: Int) { helper(n) }
    deinit { helper(0) }
    subscript(i: Int) -> Int { helper(i) }
    private func helper<A>(_ a: A) async throws -> Double {
        let local = 1.0
        return local
    }
}
actor Bank { var total = 0 }
extension Outer.Circle {
    func shout() {
        let c = Circle<Int>(n: 2)
        let m = Module.Circle(n: 2)
        c?.area()
            .scaled { $0.area() }
            .area()
        items.area
        callback?(1)
        callback!(2)
    }
}
macro check(_ v: Bool) = #externalMacro(module: "M", type: "T")
func top() async {
    let sum = helper(1) + helper(2)
    if !area() { #check(true) }
    let p: Point = .area(1)
    let q: Point = sum > 0
        ? .none
        : .pick { 1 }
    let r = p ?? q.pick(2)
    let s = p == pick(3)
    cache[0] = cache[1]
    cache[2](3)
    cache(4)
}
"""


def test_swift_has_outline_and_definition(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.swift", SWIFT_SOURCE)
    out = run(ctx, {"mode": "outline", "path": "a.swift"})
    for line in ("  2 type Name", "  3 property maxCount",
                 "  4-7 protocol Shape", "  4 type Unit", "  5 property side",
                 "  6 fn area", "  8 enum Color", "  8 fn up",
                 "  9-11 struct Point", "  9 property x", "  10 fn ==",
                 "  12-25 class Circle", "  13 property side",
                 "  14-17 property width", "  18 init Circle",
                 "  19 deinit Circle", "  20 subscript Circle",
                 "  21-24 fn helper", "  26 actor Bank", "  26 property total",
                 "  27-38 extension Outer.Circle", "  28-37 fn shout",
                 "  39 macro check", "  40-52 fn top"):
        assert line + "\n" in out, (line, out)
    assert out.startswith("24 definitions in 1 file\n"), out
    out = run(ctx, {"mode": "definition", "name": "helper", "lang": "swift"})
    assert out.startswith(
        "1 definition of helper\na.swift:21-24 fn helper\n"), out
    out = run(ctx, {"mode": "definition", "name": "Circle"})
    assert "a.swift:12-25 class Circle\n" in out, out
    assert "a.swift:27-38 extension Outer.Circle\n" in out, out


def test_swift_calls_are_on_their_own_line_and_name_their_scope(ctx):
    """A call in a chain is listed where its name is, and accessors,
    initializers and property values name the member they are in."""
    if not have_ast_grep():
        return
    ctx.write_file("a.swift", SWIFT_SOURCE)
    out = run(ctx, {"mode": "callers", "name": "helper", "lang": "swift"})
    assert out.startswith("9 calls to helper and "), out
    for line in ("  10 call in ==: ", "  13 call in side: ",
                 "  15 call in width: ", "  16 call in width: ",
                 "  18 call in Circle: ", "  19 call in Circle: ",
                 "  20 call in Circle: ", "  41 call in top (2 calls): "):
        assert line in out, (line, out)
    out = run(ctx, {"mode": "callers", "name": "area"})
    assert out.startswith("5 calls to area and "), out
    for line in ("  31 call in shout: c?.area()", "  32 call in shout: ",
                 "  33 call in shout: .area()", "  34 other: items.area",
                 "  42 call in top: ", "  43 call in top: "):
        assert line in out, (line, out)


def test_swift_finds_constructor_optional_and_macro_calls(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.swift", SWIFT_SOURCE)
    out = run(ctx, {"mode": "callers", "name": "Circle"})
    assert out.startswith("2 calls to Circle and "), out
    assert "  29 call in shout: let c = " in out, out
    assert "  30 call in shout: let m = " in out, out
    out = run(ctx, {"mode": "callers", "name": "callback"})
    assert out.startswith("2 calls to callback"), out
    out = run(ctx, {"mode": "callers", "name": "check"})
    assert "  42 call in top: if !area() { #check(true) }" in out, out


def test_swift_finds_a_call_that_ends_an_operator_expression(ctx):
    """The grammar reads `a ?? b()` as a call of `a ?? b`."""
    if not have_ast_grep():
        return
    ctx.write_file("a.swift", SWIFT_SOURCE)
    out = run(ctx, {"mode": "callers", "name": "pick"})
    assert out.startswith("3 calls to pick and 0 other "), out
    assert "  46 call in top: : .pick { 1 }" in out, out
    assert "  47 call in top: let r = " in out, out
    assert "  48 call in top: let s = " in out, out


def test_a_swift_subscript_is_a_mention_and_not_a_call(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.swift", SWIFT_SOURCE)
    out = run(ctx, {"mode": "callers", "name": "cache"})
    assert out == ("1 call to cache and 2 other mentions in 1 file\n"
                   "a.swift\n"
                   "  49 other: cache[0] = cache[1]\n"
                   "  50 other: cache[2](3)\n"
                   "  51 call in top: cache(4)\n"), out


KT_ACCESSORS = """\
class Box(val width: Int, private val depth: Int) {
    val label: String
        get() {
            return name(width)
        }
    var size: Int = 0
        // set by resize
        private set
    val inline: Int get() = 1
}
enum class Mode(val id: Int) {
    A(1);
    constructor() : this(0)
}
"""


def test_kotlin_accessors_on_their_own_lines_are_listed(ctx):
    """ast-grep's Kotlin tree puts such a getter or setter beside its
    property, so the property's own range leaves it out."""
    if not have_ast_grep():
        return
    ctx.write_file("a.kt", KT_ACCESSORS)
    out = run(ctx, {"mode": "outline"})
    assert out == ("11 definitions in 1 file\n"
                   "a.kt\n"
                   "  1-10 class Box\n"
                   "  1 param width\n"
                   "  1 param depth\n"
                   "  2 property label\n"
                   "  3-5 getter label\n"
                   "  6 property size\n"
                   "  8 setter size\n"
                   "  9 property inline\n"
                   "  11-14 enum Mode\n"
                   "  11 param id\n"
                   "  13 ctor Mode\n"), out
    out = run(ctx, {"mode": "definition", "name": "label"})
    assert out.startswith("2 definitions of label\n"), out
    assert "a.kt:3-5 getter label\n        get() {\n" in out, out
    out = run(ctx, {"mode": "callers", "name": "name"})
    assert "  4 call in label: return name(width)" in out, out


def test_pattern_takes_any_language_ast_grep_knows(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("A.java", "class A { void m() { foo(1); } }\n")
    ctx.write_file("a.py", "foo(1)\n")
    out = run(ctx, {"mode": "pattern", "lang": "java", "pattern": "foo($X)"})
    assert out.startswith("1 match in 1 file\nA.java\n"), out
    out = run(ctx, {"mode": "pattern", "lang": "Py", "pattern": "foo($X)"})
    assert out.startswith("1 match in 1 file\na.py\n"), out


def test_outside_the_project_asks_first(ctx):
    if not have_ast_grep():
        return
    outside = ctx.tmp / "elsewhere"
    outside.mkdir()
    (outside / "b.c").write_text("int g(void) { return 1; }\n")
    ctx.scenario("tool=code_search:" + json.dumps(
        {"mode": "outline", "path": str(outside)}) + ",final_text=searched")
    s = ctx.spawn(**ON, ARQAN_PERMISSIONS="ask")
    s.submit("search")
    s.wait_status("allow read outside the project?")
    s.close()


def test_the_transcript_names_the_mode_the_name_and_the_path(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("src/a.c", C_SOURCE)
    ctx.scenario('tool=code_search:{"mode":"callers","name":"square",'
                 '"path":"src"},final_text=searched')
    s = ctx.spawn(**ON)
    s.submit("search")
    s.wait_text("searched")
    s.wait_turn_done()
    text = s.text()
    assert "\u25c6  code_search callers square in src" in text, text
    assert "1 call to square and 1 other mention in 1 file" in text, text


def test_a_call_without_a_path_shows_no_json(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    ctx.scenario('tool=code_search:{"mode":"outline"},final_text=searched')
    s = ctx.spawn(**ON)
    s.submit("search")
    s.wait_text("searched")
    s.wait_turn_done()
    text = s.text()
    assert "\u25c6  code_search outline" in text, text
    assert '{"mode"' not in text, text


def test_the_prompt_suggests_code_search_only_when_offered(ctx):
    def prompt(**env):
        ctx.scenario("final_text=done")
        s = ctx.spawn(ARQAN_SYSTEM_PROMPT=None, **env)
        s.submit("hello")
        s.wait_turn_done()
        s.close()
        return ctx.mock.requests[-1]["messages"][0]["content"]

    without = prompt()
    assert "code_search" not in without
    assert "bash with rg, ls or find to search; a pipeline" in without, without

    path = fake_ast_grep(ctx, "exit 0\n")
    offered = prompt(**ON, PATH=path)
    assert "- To find where a symbol is defined or called, or what a file " \
        "defines, use code_search, not rg; outline a file before reading " \
        "it, then read only the lines you need\n" in offered, offered
    assert "bash with rg, ls or find to search text, strings, config and " \
        "file names; a pipeline" in offered, offered
    assert offered.index("use code_search, not rg") \
        < offered.index("bash with rg"), offered


def test_the_description_says_what_the_tool_finds(ctx):
    """The description leads with the questions the tool answers, so the
    model picks it over rg for a symbol."""
    ctx.scenario("final_text=done")
    s = ctx.spawn(**ON, PATH=fake_ast_grep(ctx, "exit 0\n"))
    s.submit("hello")
    s.wait_turn_done()
    s.close()
    tools = {t["function"]["name"]: t["function"]
             for t in ctx.mock.requests[-1]["tools"]}
    assert tools["code_search"]["description"].startswith(
        "Find where a symbol is defined or called, or what a file defines, "
        "by parsing the code with ast-grep instead of matching text. "), tools


# ---- definition hunks in patch -------------------------------------------


def patch(ctx, diff: str, **env) -> str:
    """One patch call, and what the model got back for it."""
    ctx.scenario("tool=patch:" + json.dumps({"patch": diff},
                                            separators=(",", ":"))
                 + ",final_text=patched")
    s = ctx.spawn(**{**ON, **env})
    s.submit("patch")
    s.wait_text("patched")
    s.wait_turn_done()
    s.close()
    return ctx.mock.tool_results()[-1]


def c_lines(ctx) -> list:
    return (ctx.work / "a.c").read_text().split("\n")


def test_patch_says_it_takes_definition_hunks_only_with_ast_grep(ctx):
    def patch_description(**env):
        ctx.scenario("final_text=done")
        s = ctx.spawn(**env)
        s.submit("hello")
        s.wait_turn_done()
        s.close()
        tools = {t["function"]["name"]: t["function"]
                 for t in ctx.mock.requests[-1]["tools"]}
        return tools["patch"]["description"]

    assert "@@ replace definition NAME" not in patch_description()
    offered = patch_description(**ON, PATH=fake_ast_grep(ctx, "exit 0\n"))
    assert "@@ replace definition NAME holds only + lines" in offered, offered


def test_a_definition_header_without_ast_grep_is_an_ordinary_header(ctx):
    """Without ast-grep the description leaves definition hunks out, so a
    hunk of only + lines has nothing to locate it by."""
    ctx.write_file("a.c", C_SOURCE)
    out = patch(ctx, "--- a/a.c\n+++ b/a.c\n@@ replace fn square\n+int x;\n",
                ARQAN_TEST_CODE_SEARCH="0")
    assert "a.c hunk 1: nothing to locate it by" in out, out
    assert (ctx.work / "a.c").read_text() == C_SOURCE


def test_a_literal_anchor_shaped_like_a_definition_header_still_anchors(ctx):
    """A hunk with context lines keeps the old meaning of its header. When
    no line matches it, the error says a definition hunk holds only + lines."""
    ctx.write_file("notes.txt", "intro\nreplace fn helper\nold\n")
    out = patch(ctx, "--- a/notes.txt\n+++ b/notes.txt\n"
                     "@@ replace fn helper\n-old\n+new\n")
    assert out.startswith("notes.txt +1 -1"), out
    assert (ctx.work / "notes.txt").read_text() == \
        "intro\nreplace fn helper\nnew\n"
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = patch(ctx, "--- a/a.c\n+++ b/a.c\n"
                     "@@ replace fn square\n-    return x;\n+    return 1;\n")
    assert ('a.c hunk 1: anchor "replace fn square" not found; a definition '
            "hunk holds only + lines") in out, out


def test_replace_puts_new_lines_in_place_of_the_whole_definition(ctx):
    """Only the function is replaced, not the prototype of the same name.
    A blank line without a prefix is a blank line of the new text, and a
    trailing one is dropped."""
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = patch(ctx, "--- a/a.c\n+++ b/a.c\n@@ replace fn helper @@\n"
                     "+int helper(int x) {\n"
                     "\n"
                     "+    return x;\n"
                     "+}\n"
                     "\n")
    assert out.startswith("a.c +4 -6 at line 15"), out
    lines = c_lines(ctx)
    assert lines[8] == "int helper(int x);", lines
    assert lines[13:20] == ["", "int helper(int x) {", "", "    return x;",
                            "}", "", "int main(void) {"], lines


def test_a_name_with_several_definitions_lists_the_headers_to_use(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = patch(ctx, "--- a/a.c\n+++ b/a.c\n"
                     "@@ replace definition helper\n+int helper(int x);\n")
    assert ("a.c hunk 1: helper has 2 definitions that match; head the hunk "
            "with one of these:\n"
            "@@ replace proto helper 9 (lines 9-9)\n"
            "@@ replace fn helper 15 (lines 15-20)\n") in out, out
    assert "nothing was written" in out, out
    out = patch(ctx, "--- a/a.c\n+++ b/a.c\n"
                     "@@ replace fn helper 16\n+int helper(int x);\n")
    assert "a.c hunk 1: no fn helper at line 16; head the hunk" in out, out
    out = patch(ctx, "--- a/a.c\n+++ b/a.c\n"
                     "@@ replace proto helper 9\n+int helper(int y);\n")
    assert out.startswith("a.c +1 -1 at line 9"), out
    assert c_lines(ctx)[8] == "int helper(int y);"
    assert (ctx.work / "a.c").read_text().count("helper(int y)") == 1


def test_a_definition_hunk_never_cuts_a_kotlin_property_short(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.kt", KT_ACCESSORS)
    out = patch(ctx, "--- a/a.kt\n+++ b/a.kt\n"
                     "@@ replace definition label\n+    val label = \"x\"\n")
    assert ("@@ replace property label 2 (lines 2-2)\n"
            "@@ replace getter label 3 (lines 3-5)\n") in out, out
    assert (ctx.work / "a.kt").read_text() == KT_ACCESSORS
    out = patch(ctx, "--- a/a.kt\n+++ b/a.kt\n"
                     "@@ replace getter label\n+        get() = \"x\"\n")
    assert out.startswith("a.kt +1 -3 at line 3"), out


def test_a_definition_hunk_replaces_a_swift_member_whole(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.swift", SWIFT_SOURCE)
    out = patch(ctx, "--- a/a.swift\n+++ b/a.swift\n"
                     "@@ replace definition width\n+    var width = 1\n"
                     "@@ delete init Circle\n")
    assert out.startswith("a.swift +1 -5 at "), out
    assert (ctx.work / "a.swift").read_text() == SWIFT_SOURCE.replace(
        "    var width: Int {\n        get { helper(2) }\n"
        "        set { helper(newValue) }\n    }\n"
        "    init(n: Int) { helper(n) }\n", "    var width = 1\n")


def test_a_definition_hunk_refuses_a_kotlin_constructor_parameter(ctx):
    """The parameter shares its line with the class, and a definition hunk
    replaces whole lines."""
    if not have_ast_grep():
        return
    ctx.write_file("a.kt", KT_ACCESSORS)
    out = patch(ctx, "--- a/a.kt\n+++ b/a.kt\n@@ delete definition width\n")
    assert ("a.kt hunk 1: width in a.kt is a constructor parameter; change "
            "it with an ordinary hunk") in out, out
    assert (ctx.work / "a.kt").read_text() == KT_ACCESSORS


def test_delete_removes_the_definition_and_one_blank_line_around_it(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = patch(ctx, "--- a/a.c\n+++ b/a.c\n@@ delete fn square\n")
    assert out.startswith("a.c +0 -4 at line 11"), out
    assert c_lines(ctx)[8:12] == ["int helper(int x);", "",
                                  "int helper(int x) {",
                                  "    /* helper is cited in a comment */"]
    out = patch(ctx, "--- a/a.c\n+++ b/a.c\n@@ delete fn main\n+int x;\n")
    assert "a.c hunk 1: @@ delete takes no + lines" in out, out
    out = patch(ctx, "--- a/a.c\n+++ b/a.c\n@@ replace fn main\n\n")
    assert ("a.c hunk 1: this definition hunk has no + lines; use @@ delete "
            "to remove a definition") in out, out


def test_before_and_after_insert_next_to_the_definition(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    out = patch(ctx, "--- a/a.c\n+++ b/a.c\n"
                     "@@ after fn square\n+\n+static int cube(int x) {\n"
                     "+    return x * x * x;\n+}\n"
                     "@@ before fn main\n+/* the entry point */\n")
    assert out.startswith("a.c +5 -0 at lines 14, 26"), out
    lines = c_lines(ctx)
    assert lines[12:19] == ["}", "", "static int cube(int x) {",
                            "    return x * x * x;", "}", "",
                            "int helper(int x) {"], lines
    assert lines[25:27] == ["/* the entry point */", "int main(void) {"], \
        lines


def test_a_definition_hunk_after_other_hunks_finds_the_definition_again(ctx):
    """An earlier hunk moved the definition; its text is found again. When
    the earlier hunk changed the definition itself, the hunk is refused."""
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    moved = ("--- a/a.c\n+++ b/a.c\n"
             "@@\n #include <stdio.h>\n+#include <stdlib.h>\n"
             "@@ replace fn main\n+int main(void) {\n+    return 0;\n+}\n")
    out = patch(ctx, moved)
    assert out.startswith("a.c +4 -4 at lines 1, 23"), out
    assert c_lines(ctx)[22:25] == ["int main(void) {", "    return 0;", "}"]

    ctx.write_file("a.c", C_SOURCE)
    changed = ("--- a/a.c\n+++ b/a.c\n"
               "@@\n-    return x * x;\n+    return x * 2;\n"
               "@@ replace fn square\n+int square(int x) { return x; }\n")
    out = patch(ctx, changed)
    assert ("a.c hunk 2: an earlier hunk in this patch changed square; put "
            "the definition hunk first") in out, out
    assert (ctx.work / "a.c").read_text() == C_SOURCE


def test_a_definition_hunk_in_a_file_ast_grep_cannot_parse_names_why(ctx):
    if not have_ast_grep():
        return
    ctx.write_file("notes.txt", "helper\n")
    out = patch(ctx, "--- a/notes.txt\n+++ b/notes.txt\n"
                     "@@ replace fn helper\n+x\n")
    assert ("notes.txt hunk 1: no definition of helper in notes.txt; "
            "definitions are found in c, cpp, csharp") in out, out


def test_a_definition_hunk_works_in_other_languages_and_at_the_end(ctx):
    """A definition on the last line, with no newline after it, still gets
    the inserted lines on lines of their own."""
    if not have_ast_grep():
        return
    ctx.write_file("a.py", "import os\n\ndef first():\n    return 1\n\n"
                           "def last():\n    return 2")
    out = patch(ctx, "--- a/a.py\n+++ b/a.py\n"
                     "@@ replace fn first\n+def first():\n+    return 10\n"
                     "@@ after fn last\n+\n+def extra():\n+    return 3\n")
    assert out.startswith("a.py +5 -2 at lines 3, 8"), out
    assert (ctx.work / "a.py").read_text() == (
        "import os\n\ndef first():\n    return 10\n\n"
        "def last():\n    return 2\n\ndef extra():\n    return 3\n")


def test_the_transcript_numbers_the_lines_a_definition_hunk_adds(ctx):
    """The removed lines are not in the call, so only the added ones show,
    numbered from where the definition starts."""
    if not have_ast_grep():
        return
    ctx.write_file("a.c", C_SOURCE)
    diff = ("--- a/a.c\n+++ b/a.c\n@@ replace fn square\n"
            "+static int square(int x) {\n+    return x * x * 1;\n+}\n")
    ctx.scenario("tool=patch:" + json.dumps({"patch": diff})
                 + ",final_text=patched")
    s = ctx.spawn(**ON)
    s.submit("patch")
    s.wait_text("patched")
    s.wait_turn_done()
    rows = [s.screen.row_text(r).strip() for r in range(s.screen.rows)]
    first = rows.index("\u2502    @@ replace fn square")
    assert rows[first:first + 4] == [
        "\u2502    @@ replace fn square",
        "\u2502 11 +static int square(int x) {",
        "\u2502 12 +    return x * x * 1;",
        "\u2502 13 +}",
    ], s.text()
    assert rows[first + 4].startswith(
        "\u2514\u2500 a.c +3 -3 at line 11"), s.text()
