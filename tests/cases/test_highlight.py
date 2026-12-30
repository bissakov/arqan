"""Optional Tree-sitter syntax highlighting and its companion protocol."""

from __future__ import annotations

import json
import select
import struct
import subprocess
import time

from tests.context import HIGHLIGHT_BIN


HELPER = HIGHLIGHT_BIN
MAGIC = b"YHL1"
REQ = struct.Struct("<4sIB3xII")
RESP = struct.Struct("<4sIB3xI")
RUN = struct.Struct("<IIB3x")

OK = 0
UNKNOWN = 1
TOO_LARGE = 2
TOO_COMPLEX = 3

TEXT = 253
MUTED = 245
SUBTLE = 250
GREEN = 114
YELLOW = 221
PURPLE = 177
CYAN = 81
BLUE = 75
MONO = 180
CODE_BG = 235


def request(proc, request_id: int, hint_kind: int, hint: bytes, source: bytes):
    proc.stdin.write(REQ.pack(MAGIC, request_id, hint_kind, len(hint), len(source)))
    proc.stdin.write(hint + source)
    proc.stdin.flush()
    header = proc.stdout.read(RESP.size)
    assert len(header) == RESP.size, header
    magic, got_id, status, count = RESP.unpack(header)
    assert magic == MAGIC and got_id == request_id
    runs = [RUN.unpack(proc.stdout.read(RUN.size)) for _ in range(count)]
    return status, runs


def timed_request(proc, request_id: int, hint: bytes, source: bytes,
                  limit: float):
    """A request that fails instead of blocking when the helper overruns."""
    proc.stdin.write(REQ.pack(MAGIC, request_id, 1, len(hint), len(source)))
    proc.stdin.write(hint + source)
    proc.stdin.flush()
    before = time.monotonic()
    ready, _, _ = select.select([proc.stdout], [], [], limit)
    assert ready, f"no answer for {hint!r} within {limit}s"
    elapsed = time.monotonic() - before
    magic, got_id, status, count = RESP.unpack(proc.stdout.read(RESP.size))
    assert magic == MAGIC and got_id == request_id
    runs = [RUN.unpack(proc.stdout.read(RUN.size)) for _ in range(count)]
    return status, runs, elapsed


def helper():
    return subprocess.Popen(
        [str(HELPER)], stdin=subprocess.PIPE, stdout=subprocess.PIPE
    )


def cell(s, needle: str, offset: int = 0):
    for row in range(s.screen.rows):
        text = s.screen.row_text(row)
        if needle in text:
            return s.screen.attr_at(row, text.index(needle) + offset)
    raise AssertionError(f"{needle!r} is not on screen:\n{s.text()}")


def test_helper_diagnostics_are_stable(ctx):
    """The private diagnostic commands expose only version and language names."""
    version = subprocess.run([HELPER, "--version"], capture_output=True, text=True)
    assert version.returncode == 0
    assert version.stdout == "arqan-highlight 1 (tree-sitter 0.26.11)\n"
    listed = subprocess.run(
        [HELPER, "--list-languages"], capture_output=True, text=True
    )
    assert listed.returncode == 0
    assert listed.stdout.splitlines() == [
        "c", "cpp", "rust", "go", "python", "javascript", "typescript",
        "tsx", "bash", "json", "toml", "yaml", "csharp", "ini", "properties",
        "gitattributes", "requirements", "xml", "dockerfile", "cmake", "nix",
        "hcl", "make", "kotlin", "swift",
    ]


def test_helper_highlights_repeated_requests(ctx):
    """One helper handles several languages without restarting."""
    cases = [
        (b"c", b"// note\nint main(void) { return 7; }\n"),
        (b"python", b"# note\ndef f():\n    return 'yes'\n"),
        (b"json", b'{"ready": true, "count": 3}\n'),
        (b"bash", b"# note\nif true; then echo 'yes'; fi\n"),
        (b"typescript", b"interface Item { name: string }\nconst n = 3;\n"),
    ]
    proc = helper()
    try:
        for request_id, (hint, source) in enumerate(cases, 1):
            status, runs = request(proc, request_id, 1, hint, source)
            assert status == OK, (hint, status)
            assert runs, hint
            assert len(runs) <= 16384
            assert all(0 <= a < b <= len(source) and 1 <= kind <= 7
                       for a, b, kind in runs)
            assert all(runs[i - 1][1] <= runs[i][0]
                       for i in range(1, len(runs)))
    finally:
        proc.terminate()
        proc.wait(timeout=2)


def test_every_bundled_language_has_a_capture(ctx):
    """Each shipped parser and query pair produces at least one useful run."""
    cases = {
        b"c": b"int n = 1; // c\n",
        b"cpp": b"class C { public: int n = 1; }; // c\n",
        b"rust": b"fn main() { let n: i32 = 1; } // c\n",
        b"go": b"package main\nfunc main() { n := 1 } // c\n",
        b"python": b"def f(): return 1 # c\n",
        b"javascript": b"function f() { return 1; } // c\n",
        b"typescript": b"const n: number = 1; // c\n",
        b"tsx": b"const x = <div title='s'>x</div>; // c\n",
        b"bash": b"if true; then echo 1; fi # c\n",
        b"json": b'{"n": 1, "ok": true}\n',
        b"toml": b"n = 1 # c\n",
        b"yaml": b"ok: true # c\n",
        b"csharp": b"class C { int n = 1; } // c\n",
        b"ini": b"; c\n[core]\nname = 1\n",
        b"properties": b"# c\nkey = value\n",
        b"gitattributes": b"# c\n*.c text eol=lf\n",
        b"requirements": b"# c\nrequests>=2.0\n",
        b"xml": b'<a href="x"><!-- c --></a>\n',
        b"dockerfile": b"# c\nFROM alpine:3\nRUN echo 1\n",
        b"cmake": b"# c\nset(N 1)\n",
        b"nix": b'{ n = 1; s = "x"; } # c\n',
        b"hcl": b'resource "a" "b" { n = 1 } # c\n',
        b"make": b"# c\nall: main.o\n\tcc -o all main.o\n",
        b"kotlin": b"fun main() { val n = 1 } // c\n",
        b"swift": b"func main() { let n = 1 } // c\n",
    }
    proc = helper()
    try:
        for request_id, (hint, source) in enumerate(cases.items(), 1):
            status, runs = request(proc, request_id, 1, hint, source)
            assert status == OK and runs, (hint, status, runs)
    finally:
        proc.terminate()
        proc.wait(timeout=2)


def test_helper_request_local_fallbacks_keep_it_alive(ctx):
    """Unknown and oversized requests do not terminate the persistent helper."""
    proc = helper()
    try:
        status, runs = request(proc, 1, 1, b"unknown", b"plain\n")
        assert status == UNKNOWN and runs == []
        status, runs = request(proc, 2, 1, b"c", b"x" * 65537)
        assert status == TOO_LARGE and runs == []
        dense = b"1 " * 17000
        status, runs = request(proc, 3, 1, b"c", dense)
        assert status == TOO_COMPLEX and runs == []
        status, runs = request(proc, 4, 1, b"c", b"int n = 1;\n")
        assert status == OK and runs
    finally:
        proc.terminate()
        proc.wait(timeout=2)


def test_csharp_resolves_by_alias_and_extension(ctx):
    """C# answers to its fence names and to the .cs and .csx extensions."""
    source = b'class C { string s = "x"; } // c\n'
    quote = source.index(b'"')
    hints = [
        (1, b"csharp"), (1, b"cs"), (1, b"c#"), (1, b"C#"),
        (2, b"Program.cs"), (2, b"src/App/Main.CS"), (2, b"script.csx"),
    ]
    proc = helper()
    try:
        for request_id, (hint_kind, hint) in enumerate(hints, 1):
            status, runs = request(proc, request_id, hint_kind, hint, source)
            assert status == OK and runs, (hint, status)
            assert any(a <= quote < b and kind == 2 for a, b, kind in runs)
    finally:
        proc.terminate()
        proc.wait(timeout=2)


def test_csharp_fence_gains_syntax_colours(ctx):
    """A closed C# fence colours keywords, strings and comments."""
    ctx.scenario(
        "text=```csharp\n//+note\npublic+class+Greeter+{+string+s+=+\"hi\";+}\n```"
    )
    s = ctx.spawn()
    s.submit("show C#")
    s.wait_turn_done()
    assert cell(s, "public class").bg == CODE_BG
    assert cell(s, "public class").fg == PURPLE
    assert cell(s, '"hi"').fg == GREEN
    assert cell(s, "// note").fg == MUTED


def test_kotlin_resolves_by_alias_and_extension(ctx):
    """Kotlin answers to its fence names and to .kt and .kts files."""
    source = b'fun f(): String { return "x" } // c\n'
    quote = source.index(b'"')
    hints = [
        (1, b"kotlin"), (1, b"kt"), (1, b"kts"), (1, b"Kotlin"),
        (2, b"Main.kt"), (2, b"app/build.gradle.kts"),
    ]
    proc = helper()
    try:
        for request_id, (hint_kind, hint) in enumerate(hints, 1):
            status, runs = request(proc, request_id, hint_kind, hint, source)
            assert status == OK and runs, (hint, status)
            assert any(a <= quote < b and kind == 2 for a, b, kind in runs)
    finally:
        proc.terminate()
        proc.wait(timeout=2)


def test_kotlin_colours_only_the_tokens_it_means(ctx):
    """A return colours its keyword, not the value, and a primary constructor
    leaves its parameter names plain."""
    source = (b"package demo\n"
              b"class Box private constructor(val width: Int)\n"
              b"fun f(): Int { return total }\n")

    def kinds(runs, word):
        at = source.index(word)
        return {kind for a, b, kind in runs if a < at + len(word) and b > at}

    proc = helper()
    try:
        status, runs = request(proc, 1, 1, b"kotlin", source)
        assert status == OK
        assert kinds(runs, b"package") == {4}, runs
        assert kinds(runs, b"return") == {4}, runs
        assert kinds(runs, b"total") == set(), runs
        assert kinds(runs, b"width") == set(), runs
    finally:
        proc.terminate()
        proc.wait(timeout=2)


def test_kotlin_fence_gains_syntax_colours(ctx):
    """A closed Kotlin fence colours keywords, strings and comments."""
    ctx.scenario(
        "text=```kotlin\n//+note\nclass+Greeter+{+val+s+=+\"hi\"+}\n```"
    )
    s = ctx.spawn()
    s.submit("show Kotlin")
    s.wait_turn_done()
    assert cell(s, "class Greeter").bg == CODE_BG
    assert cell(s, "class Greeter").fg == PURPLE
    assert cell(s, '"hi"').fg == GREEN
    assert cell(s, "// note").fg == MUTED


def test_swift_resolves_by_alias_and_extension(ctx):
    """Swift answers to its fence name and to .swift files."""
    source = b'func f() -> String { return "x" } // c\n'
    quote = source.index(b'"')
    hints = [(1, b"swift"), (1, b"Swift"), (2, b"App/Main.swift"),
             (2, b"Package.swift")]
    proc = helper()
    try:
        for request_id, (hint_kind, hint) in enumerate(hints, 1):
            status, runs = request(proc, request_id, hint_kind, hint, source)
            assert status == OK and runs, (hint, status)
            assert any(a <= quote < b and kind == 2 for a, b, kind in runs)
    finally:
        proc.terminate()
        proc.wait(timeout=2)


def test_swift_colours_only_the_tokens_it_means(ctx):
    """A keyword is coloured without the name or value beside it."""
    source = (b"import Foundation\n"
              b"@MainActor final class Box { private let width = 12 }\n"
              b"func area() async throws -> Int {\n"
              b"    guard ready else { return total }\n"
              b"    return await side()\n"
              b"}\n")

    def kinds(runs, word):
        at = source.index(word)
        return {kind for a, b, kind in runs if a < at + len(word) and b > at}

    proc = helper()
    try:
        status, runs = request(proc, 1, 1, b"swift", source)
        assert status == OK
        for word in (b"import", b"final", b"class", b"private", b"let",
                     b"func", b"async", b"throws", b"guard", b"else",
                     b"return", b"await"):
            assert kinds(runs, word) == {4}, (word, runs)
        for word in (b"Foundation", b"width", b"ready", b"total"):
            assert kinds(runs, word) == set(), (word, runs)
    finally:
        proc.terminate()
        proc.wait(timeout=2)


def test_swift_source_may_end_inside_a_directive_or_a_string(ctx):
    """The scanner looks ahead for the end of these tokens, and at the end of
    the source there is none."""
    source = b"let a = 1\n"
    tails = [b"#if", b"#else", b"#endif", b"#", b'#"raw', b'##"a"#', b'"""\nx',
             b"/* a /* b */", b"/", b'#"\\#(']
    proc = helper()
    try:
        for request_id, tail in enumerate(tails, 1):
            status, runs = request(proc, request_id, 1, b"swift",
                                   source + tail)
            assert status == OK and runs, (tail, status)
    finally:
        proc.terminate()
        proc.wait(timeout=2)


def test_swift_strings_and_comments_end_where_they_should(ctx):
    source = (b'let a = #"x " y"#; let n = 1\n'
              b'let b = """\n  "quoted"\n  """; let m = 2\n'
              b"/* outer /* inner */ still */ let k = 3\n")

    def kinds(runs, word):
        at = source.index(word)
        return {kind for a, b, kind in runs if a < at + len(word) and b > at}

    proc = helper()
    try:
        status, runs = request(proc, 1, 1, b"swift", source)
        assert status == OK
        assert kinds(runs, b'x " y') == {2}, runs
        assert kinds(runs, b'"quoted"') == {2}, runs
        assert kinds(runs, b"inner */ still") == {1}, runs
        for number in (b"1", b"2", b"3"):
            assert kinds(runs, number) == {3}, (number, runs)
    finally:
        proc.terminate()
        proc.wait(timeout=2)


def test_swift_fence_gains_syntax_colours(ctx):
    """A closed Swift fence colours keywords, strings and comments."""
    ctx.scenario(
        "text=```swift\n//+note\nstruct+Greeter+{+let+s+=+\"hi\"+}\n```"
    )
    s = ctx.spawn()
    s.submit("show Swift")
    s.wait_turn_done()
    assert cell(s, "struct Greeter").bg == CODE_BG
    assert cell(s, "struct Greeter").fg == PURPLE
    assert cell(s, '"hi"').fg == GREEN
    assert cell(s, "// note").fg == MUTED


def test_cargo_lock_is_toml_by_name(ctx):
    """Cargo.lock has no TOML extension and still resolves to TOML."""
    source = b'name = "arqan" # c\n'
    proc = helper()
    try:
        for request_id, hint in enumerate(
            (b"Cargo.lock", b"dir/Cargo.lock", b"/abs/CARGO.LOCK"), 1
        ):
            status, runs = request(proc, request_id, 2, hint, source)
            assert status == OK and runs, (hint, status)
            quote = source.index(b'"')
            assert any(a <= quote < b and kind == 2 for a, b, kind in runs)
        status, runs = request(proc, 9, 2, b"other.lock", source)
        assert status == UNKNOWN and runs == []
    finally:
        proc.terminate()
        proc.wait(timeout=2)


UNITY_SHADER = b'''Shader "Custom/Toon"
{
    Properties { _MainTex ("Texture", 2D) = "white" {} }
    SubShader
    {
        Pass
        {
            HLSLPROGRAM
            #pragma vertex vert
            struct v2f { float4 vertex : SV_POSITION; };
            // tint
            half4 frag (v2f i) : SV_Target
            {
                return tex2D(_MainTex, i.uv) * 0.5;
            }
            ENDHLSL
        }
    }
}
'''


def test_unity_shaders_highlight_with_the_c_grammar(ctx):
    """Unity shader files and fences get approximate colours from C."""
    def kind_at(runs, needle):
        at = UNITY_SHADER.index(needle)
        return next((k for a, b, k in runs if a <= at < b), 0)

    hints = [
        (2, b"Assets/Shaders/Toon.shader"), (2, b"Lighting.cginc"),
        (2, b"Common.hlsl"), (2, b"Blur.compute"), (2, b"Toon.SHADER"),
        (1, b"hlsl"), (1, b"shaderlab"),
    ]
    proc = helper()
    try:
        status, expected = request(proc, 1, 1, b"c", UNITY_SHADER)
        assert status == OK
        assert kind_at(expected, b'"Custom/Toon"') == 2
        assert kind_at(expected, b"// tint") == 1
        assert kind_at(expected, b"0.5") == 3
        assert kind_at(expected, b"#pragma") == 4
        assert kind_at(expected, b"return") == 4
        assert kind_at(expected, b"float4") == 5
        assert kind_at(expected, b"tex2D") == 6
        for request_id, (hint_kind, hint) in enumerate(hints, 2):
            status, runs = request(proc, request_id, hint_kind, hint,
                                   UNITY_SHADER)
            assert status == OK and runs == expected, (hint, status)
    finally:
        proc.terminate()
        proc.wait(timeout=2)


GLSL_SHADER = b'''#version 450
layout(location = 0) in vec3 in_position;
layout(push_constant) uniform Push { mat4 clip; } push;
// tint
void main() {
    gl_Position = push.clip * vec4(in_position, 1.0);
}
'''


def test_glsl_shaders_highlight_with_the_c_grammar(ctx):
    """GLSL shader files and fences get approximate colours from C."""
    def kind_at(runs, needle):
        at = GLSL_SHADER.index(needle)
        return next((k for a, b, k in runs if a <= at < b), 0)

    hints = [
        (2, b"shaders/mesh.vert"), (2, b"mesh.frag"), (2, b"blur.comp"),
        (2, b"common.glsl"), (2, b"hair.geom"), (2, b"hair.tesc"),
        (2, b"hair.tese"), (2, b"cull.task"), (2, b"cull.mesh"),
        (2, b"trace.rgen"), (2, b"trace.rchit"), (2, b"trace.rmiss"),
        (2, b"trace.rahit"), (2, b"trace.rint"), (2, b"trace.rcall"),
        (2, b"MESH.VERT"), (1, b"glsl"),
    ]
    proc = helper()
    try:
        status, expected = request(proc, 1, 1, b"c", GLSL_SHADER)
        assert status == OK
        assert kind_at(expected, b"#version") == 4
        assert kind_at(expected, b"// tint") == 1
        assert kind_at(expected, b"1.0") == 3
        assert kind_at(expected, b"vec3") == 5
        assert kind_at(expected, b"mat4") == 5
        assert kind_at(expected, b"void") == 5
        for request_id, (hint_kind, hint) in enumerate(hints, 2):
            status, runs = request(proc, request_id, hint_kind, hint,
                                   GLSL_SHADER)
            assert status == OK and runs == expected, (hint, status)
    finally:
        proc.terminate()
        proc.wait(timeout=2)


CONFIG_SAMPLES = {
    b"ini": b"; c\n[core]\nname = 1\n",
    b"properties": b"# c\nkey = value\n",
    b"gitattributes": b"# c\n*.c text eol=lf\n",
    b"requirements": b"# c\nrequests>=2.0\n",
    b"xml": b'<a href="x"><!-- c --></a>\n',
    b"dockerfile": b"# c\nFROM alpine:3\nRUN echo 1\n",
    b"cmake": b"# c\nset(N 1)\n",
    b"nix": b'{ n = 1; s = "x"; } # c\n',
    b"hcl": b'resource "a" "b" { n = 1 } # c\n',
    b"make": b"# c\nall: main.o\n\tcc -o all main.o\n",
    b"json": b'// c\n{"n": 1}\n',
    b"toml": b'n = "x" # c\n',
    b"yaml": b"ok: true # c\n",
    b"bash": b"export N=1 # c\n",
    b"python": b'load("x") # c\n',
}


def test_config_files_resolve_by_name_and_extension(ctx):
    """Config files reach the grammar their format needs."""
    hints = [
        (b"ini", 2, b"setup.cfg"), (b"ini", 2, b".editorconfig"),
        (b"ini", 2, b"home/.gitconfig"), (b"ini", 2, b".gitmodules"),
        (b"ini", 2, b"app.service"), (b"ini", 2, b"tox.ini"),
        (b"ini", 1, b"dosini"),
        (b"properties", 2, b"app.properties"),
        (b"gitattributes", 2, b".gitattributes"),
        (b"requirements", 2, b"requirements.txt"),
        (b"requirements", 2, b"requirements-dev.txt"),
        (b"requirements", 2, b"constraints.txt"),
        (b"xml", 2, b"pom.xml"), (b"xml", 2, b"App.csproj"),
        (b"xml", 2, b"Info.plist"), (b"xml", 2, b"icon.svg"),
        (b"dockerfile", 2, b"Dockerfile"), (b"dockerfile", 2, b"Containerfile"),
        (b"dockerfile", 2, b"app.dockerfile"), (b"dockerfile", 1, b"docker"),
        (b"cmake", 2, b"CMakeLists.txt"), (b"cmake", 2, b"cmake/deps.cmake"),
        (b"nix", 2, b"flake.nix"),
        (b"hcl", 2, b"main.tf"), (b"hcl", 2, b"prod.tfvars"),
        (b"hcl", 2, b"job.hcl"), (b"hcl", 1, b"terraform"), (b"hcl", 1, b"tf"),
        (b"make", 2, b"Makefile"), (b"make", 2, b"GNUmakefile"),
        (b"make", 2, b"rules.mk"), (b"make", 1, b"makefile"),
        (b"json", 2, b"settings.jsonc"), (b"json", 2, b"flake.lock"),
        (b"json", 2, b"a.code-workspace"), (b"json", 1, b"jsonc"),
        (b"toml", 2, b"uv.lock"), (b"toml", 2, b"poetry.lock"),
        (b"toml", 2, b"Pipfile"),
        (b"yaml", 2, b".clang-format"), (b"yaml", 2, b".clang-tidy"),
        (b"bash", 2, b".zshrc"), (b"bash", 2, b".envrc"),
        (b"bash", 2, b".env"), (b"bash", 2, b"PKGBUILD"),
        (b"python", 2, b"defs.bzl"), (b"python", 2, b"BUILD.bazel"),
        (b"python", 2, b"typing.pyi"),
    ]
    proc = helper()
    try:
        request_id = 0
        expected = {}
        for name, source in CONFIG_SAMPLES.items():
            request_id += 1
            status, runs = request(proc, request_id, 1, name, source)
            assert status == OK and runs, (name, status)
            expected[name] = runs
        for name, kind, hint in hints:
            request_id += 1
            status, runs = request(
                proc, request_id, kind, hint, CONFIG_SAMPLES[name]
            )
            assert status == OK and runs == expected[name], (hint, status, runs)
        for hint in (b"nginx.conf", b"build", b"requirements.in"):
            request_id += 1
            status, runs = request(proc, request_id, 2, hint, b"x = 1\n")
            assert status == UNKNOWN and runs == [], hint
    finally:
        proc.terminate()
        proc.wait(timeout=2)


def test_pathological_nesting_answers_within_budget(ctx):
    """Deep nesting that makes the query quadratic is cut off, not waited on."""
    proc = helper()
    try:
        for request_id, hint in enumerate((b"c", b"bash", b"python"), 1):
            status, runs, elapsed = timed_request(
                proc, request_id, hint, b"(" * 65536, 2.0
            )
            assert status == TOO_COMPLEX and runs == [], (hint, status)
            assert elapsed < 0.45, (hint, elapsed)
        status, runs, _ = timed_request(proc, 9, b"c", b"int n = 1;\n", 2.0)
        assert status == OK and runs
    finally:
        proc.kill()
        proc.wait(timeout=2)


def test_predicate_patterns_are_disabled(ctx):
    """A capture that depends on a predicate is not applied speculatively."""
    source = b"const X = value;\n"
    proc = helper()
    try:
        status, runs = request(proc, 1, 1, b"javascript", source)
        assert status == OK and runs
        x = source.index(b"X")
        assert not any(a <= x < b for a, b, _ in runs), runs
    finally:
        proc.terminate()
        proc.wait(timeout=2)


def test_closed_fence_gains_syntax_colours(ctx):
    """A closed C fence keeps its code panel and gains semantic foregrounds."""
    ctx.scenario("text=```c\n//+note\nint+main(void)+{+return+\"ok\"[0];+}\n```")
    s = ctx.spawn()
    s.submit("show C")
    s.wait_text('return "ok"')
    s.wait_turn_done()
    assert cell(s, "int main").bg == CODE_BG
    assert cell(s, "int main").fg == CYAN
    assert cell(s, "return").fg == PURPLE
    assert cell(s, '"ok"').fg == GREEN
    assert cell(s, "// note").fg == MUTED


def test_open_fence_streams_before_retroactive_colour(ctx):
    """Code is readable immediately and is recoloured only after the close."""
    ctx.scenario("text=```c\nint+n+=+1;\n```\nafter,chunk=1,delay=0.12")
    s = ctx.spawn()
    s.submit("stream C")
    s.wait_text("int n")
    assert cell(s, "int n").fg == TEXT
    assert cell(s, "int n").bg == CODE_BG
    s.wait_text("after")
    s.wait_turn_done()
    assert cell(s, "int n").fg == CYAN
    assert cell(s, "= 1", 2).fg == YELLOW


def test_tilde_and_unterminated_fences_highlight(ctx):
    """Tilde fences and a final unterminated fence use the same close-time path."""
    ctx.scenario("text=~~~python\ndef+f():\n++++return+7\n~~~\n```json\n{\"ok\":true}")
    s = ctx.spawn()
    s.submit("show two")
    s.wait_turn_done()
    assert cell(s, "def f").fg == PURPLE
    assert cell(s, "return 7").fg == PURPLE
    assert cell(s, "return 7", 7).fg == YELLOW
    assert cell(s, '"ok"').fg == GREEN


def test_unknown_fence_and_no_color_stay_plain(ctx):
    """Unavailable languages and NO_COLOR retain readable base styling."""
    ctx.scenario("text=```not-a-language\nkeyword+\"string\"\n```")
    s = ctx.spawn()
    s.submit("unknown")
    s.wait_turn_done()
    assert cell(s, 'keyword "string"').fg == TEXT
    assert cell(s, 'keyword "string"').bg == CODE_BG

    s2 = ctx.spawn(NO_COLOR="1")
    s2.submit("no color")
    s2.wait_turn_done()
    assert cell(s2, 'keyword "string"').fg is None


def test_read_result_uses_call_path(ctx):
    """A read result is highlighted from its call path without changing gutters."""
    ctx.write_file("sample.c", "// note\nint answer = 42;\n")
    ctx.scenario('tool=read:{"path":"sample.c"},final_text=done')
    s = ctx.spawn()
    s.submit("read it")
    s.wait_turn_done()
    assert cell(s, "// note").fg == MUTED
    assert cell(s, "int answer").fg == CYAN
    assert cell(s, "int answer", 4).fg == TEXT
    assert cell(s, "= 42", 2).fg == YELLOW
    assert cell(s, "   // note").fg == MUTED


def test_raw_mode_disables_tool_syntax_highlighting(ctx):
    """The raw display switch governs tool syntax as well as Markdown."""
    ctx.write_file("sample.c", "int answer = 42;\n")
    ctx.scenario('tool=read:{"path":"sample.c"},final_text=done')
    s = ctx.spawn(ARQAN_RAW_MARKDOWN="true")
    s.submit("read it")
    s.wait_turn_done()
    assert cell(s, "int answer").fg == TEXT
    assert cell(s, "= 42", 2).fg == TEXT

    s.settings_toggle("Display raw")
    ctx.write_file("sample.c", "int restored = 7;\n")
    ctx.scenario('tool=read:{"path":"sample.c"},tool_rounds=2,final_text=again')
    s.submit("read it again")
    s.wait_turn_done()
    assert cell(s, "int restored").fg == CYAN
    assert cell(s, "= 7", 2).fg == YELLOW


def test_patch_preview_highlights_code_but_not_diff_markers(ctx):
    """A patch path types its hunk while markers keep their diff colours."""
    ctx.write_file("sample.c", "int answer = 1;\n")
    diff = (
        "--- a/sample.c\n+++ b/sample.c\n@@ -1 +1 @@\n"
        "-int answer = 1;\n+int answer = 42;\n"
    )
    args = json.dumps({"patch": diff})
    ctx.scenario(f"tool=patch:{args},final_text=done")
    s = ctx.spawn()
    s.submit("patch it")
    s.wait_turn_done()
    assert cell(s, "-int answer").fg == 203
    assert cell(s, "+int answer").fg == GREEN
    assert cell(s, "-int answer", 1).fg == CYAN
    assert cell(s, "+int answer", 1).fg == CYAN
    assert cell(s, "+int answer", 5).fg == TEXT
    assert cell(s, "= 42", 2).fg == YELLOW


def test_patch_preview_without_shared_indent_keeps_colours(ctx):
    """A hunk shown without its shared indent keeps its colours on the code."""
    ctx.write_file("sample.c", "            int answer = 1;\n")
    diff = (
        "--- a/sample.c\n+++ b/sample.c\n@@ -1 +1 @@\n"
        "-            int answer = 1;\n+            int answer = 42;\n"
    )
    args = json.dumps({"patch": diff})
    ctx.scenario(f"tool=patch:{args},final_text=done")
    s = ctx.spawn()
    s.submit("patch it")
    s.wait_turn_done()
    assert "\u00b7 indent 12" in s.text(), s.text()
    assert cell(s, "-int answer").fg == 203
    assert cell(s, "+int answer").fg == GREEN
    assert cell(s, "-int answer", 1).fg == CYAN
    assert cell(s, "+int answer", 1).fg == CYAN
    assert cell(s, "+int answer", 5).fg == TEXT
    assert cell(s, "= 42", 2).fg == YELLOW


def test_envelope_patch_preview_highlights_code(ctx):
    """Envelope file headers supply the same language hint as unified diffs."""
    ctx.write_file("sample.c", "int answer = 1;\n")
    diff = (
        "*** Begin Patch\n*** Update File: sample.c\n@@\n"
        "-int answer = 1;\n+int answer = 42;\n*** End Patch\n"
    )
    args = json.dumps({"patch": diff})
    ctx.scenario(f"tool=patch:{args},final_text=done")
    s = ctx.spawn()
    s.submit("patch it")
    s.wait_turn_done()
    assert cell(s, "-int answer").fg == 203
    assert cell(s, "+int answer").fg == GREEN
    assert cell(s, "-int answer", 1).fg == CYAN
    assert cell(s, "+int answer", 1).fg == CYAN
    assert cell(s, "= 42", 2).fg == YELLOW
    assert "\u25c6  patch sample.c" in s.text(), s.text()
    assert (ctx.work / "sample.c").read_text() == "int answer = 42;\n"

    s.settings_toggle("Display raw")
    assert cell(s, "+int answer", 1).fg == TEXT
    s.settings_toggle("Display raw")
    assert cell(s, "+int answer", 1).fg == CYAN


def test_patch_preview_uses_each_files_language(ctx):
    """Both patch formats keep each file's syntax and leave unknown files plain."""
    diffs = [
        "*** Begin Patch\n*** Update File: sample.c\n@@\n"
        "-int answer = 1;\n+int answer = 42;\n"
        "*** Update File: sample.py\n@@\n"
        "-def answer(): return 'no'\n+def answer(): return 'yes'\n"
        "*** Add File: plain.txt\n+int plain = 7;\n*** End Patch\n",
        "--- a/sample.c\n+++ b/sample.c\n@@ -1 +1 @@\n"
        "-int answer = 1;\n+int answer = 42;\n"
        "--- a/sample.py\n+++ b/sample.py\n@@ -1 +1 @@\n"
        "-def answer(): return 'no'\n+def answer(): return 'yes'\n"
        "--- /dev/null\n+++ b/plain.txt\n@@ -0,0 +1 @@\n+int plain = 7;\n",
    ]
    for index, diff in enumerate(diffs):
        diff = diff.replace("plain.txt", f"plain{index}.txt")
        ctx.write_file("sample.c", "int answer = 1;\n")
        ctx.write_file("sample.py", "def answer(): return 'no'\n")
        args = json.dumps({"patch": diff})
        ctx.scenario(f"tool=patch:{args},final_text=done")
        s = ctx.spawn(rows=32)
        s.submit("patch both")
        s.wait_turn_done()
        assert cell(s, "+int answer", 1).fg == CYAN
        assert cell(s, "= 42", 2).fg == YELLOW
        assert cell(s, "+def answer").fg == GREEN
        assert cell(s, "+def answer", 1).fg == PURPLE
        assert cell(s, "+def answer", 5).fg == BLUE
        assert cell(s, "'yes'").fg == GREEN
        assert cell(s, "+int plain", 1).fg == TEXT
        assert "\u25c6  patch sample.c +2 more" in s.text(), s.text()


def test_startup_resume_keeps_patch_and_fence_syntax(ctx):
    """Startup replay colours saved patches and fences without a rewind."""
    ctx.write_file("sample.c", "int answer = 1;\n")
    ctx.write_file("sample.py", "def answer(): return 'no'\n")
    diff = (
        "*** Begin Patch\n*** Update File: sample.c\n@@\n"
        "-int answer = 1;\n+int answer = 42;\n"
        "*** Update File: sample.py\n@@\n"
        "-def answer(): return 'no'\n+def answer(): return 'yes'\n"
        "*** End Patch\n"
    )
    args = json.dumps({"patch": diff})
    reply = '```json\n{"saved":true}\n```'
    ctx.scenario(f"tool=patch:{args},final_text={reply}")
    original = ctx.spawn(rows=48)
    original.submit("patch both")
    original.wait_turn_done()
    assert cell(original, "+int answer", 1).fg == CYAN
    assert cell(original, "+def answer", 1).fg == PURPLE
    assert cell(original, '"saved"').fg == GREEN
    original.submit("/exit")
    assert original.wait_exit() == 0

    for automatic in (True, False):
        s = ctx.spawn(rows=48, ARQAN_RESUME_LAST=str(automatic).lower())
        if not automatic:
            s.submit("/resume")
            s.wait_status("pick a session")
            s.key("enter")
        s.wait_text('"saved"')
        s.wait_status("ready")
        assert cell(s, "-int answer").fg == 203
        assert cell(s, "+int answer").fg == GREEN
        assert cell(s, "+int answer", 1).fg == CYAN
        assert cell(s, "= 42", 2).fg == YELLOW
        assert cell(s, "+def answer", 1).fg == PURPLE
        assert cell(s, "'yes'").fg == GREEN
        assert cell(s, '"saved"').fg == GREEN

        ctx.scenario("text=still+here")
        s.submit("continue")
        s.wait_turn_done()
        assert cell(s, "+int answer", 1).fg == CYAN
        assert cell(s, "+def answer", 1).fg == PURPLE
        assert cell(s, '"saved"').fg == GREEN
        s.submit("/exit")
        assert s.wait_exit() == 0


def test_patch_preview_highlights_created_and_deleted_files(ctx):
    """New envelope files and deleted unified files use their real paths."""
    ctx.write_file("old.c", "int gone = 1;\n")
    diff = (
        "--- a/old.c\n+++ /dev/null\n@@ -1 +0,0 @@\n-int gone = 1;\n"
    )
    args = json.dumps({"patch": diff})
    ctx.scenario(f"tool=patch:{args},final_text=done")
    s = ctx.spawn()
    s.submit("delete it")
    s.wait_turn_done()
    assert cell(s, "-int gone").fg == 203
    assert cell(s, "-int gone", 1).fg == CYAN
    assert "\u25c6  patch old.c" in s.text(), s.text()
    assert not (ctx.work / "old.c").exists()

    diff = (
        "*** Begin Patch\n*** Add File: new.py\n"
        "+def answer():\n+    return 'yes'\n*** End Patch\n"
    )
    args = json.dumps({"patch": diff})
    ctx.scenario(f"tool=patch:{args},final_text=created")
    s2 = ctx.spawn()
    s2.submit("create it")
    s2.wait_turn_done()
    assert cell(s2, "+def answer", 1).fg == PURPLE
    assert cell(s2, "return 'yes'").fg == PURPLE
    assert cell(s2, "'yes'").fg == GREEN
    assert (ctx.work / "new.py").read_text() == "def answer():\n    return 'yes'\n"


def test_empty_patch_fragments_survive_syntax_batching(ctx):
    """A patch line that adds nothing has an empty fragment and no bytes."""
    ctx.write_file("sample.c", "int answer = 1;\n")
    diff = (
        "--- a/sample.c\n+++ b/sample.c\n@@ -1 +1,3 @@\n"
        " int answer = 1;\n+\n+int more = 2;\n"
    )
    args = json.dumps({"patch": diff})
    ctx.scenario(f"tool=patch:{args},final_text=done")
    s = ctx.spawn()
    s.submit("patch it")
    s.wait_turn_done()
    assert cell(s, "+int more").fg == GREEN
    assert cell(s, "int more").fg == CYAN


def test_source_bearing_tool_calls_are_highlighted(ctx):
    """Write previews and shell commands use their reliable source context."""
    content = "def answer():\n    return 'yes'\n"
    args = json.dumps({"path": "answer.py", "content": content})
    ctx.scenario(f"tool=write:{args},final_text=written")
    s = ctx.spawn()
    s.submit("write it")
    s.wait_turn_done()
    assert cell(s, "def answer").fg == PURPLE
    assert cell(s, "return 'yes'").fg == PURPLE
    assert cell(s, "'yes'").fg == GREEN
    assert cell(s, "def answer", 4).fg == BLUE

    command = "if true; then echo 'yes'; fi"
    # TODO: placeholder description; write a real one
    args = json.dumps({"command": command, "description": "qzx"})
    ctx.scenario(f"tool=bash:{args},final_text=ran")
    s2 = ctx.spawn()
    s2.submit("run it")
    s2.wait_turn_done()
    assert cell(s2, "if true").fg == PURPLE
    assert cell(s2, "'yes'").fg == GREEN


def test_shell_like_source_stays_plain(ctx):
    """Arbitrary shell output is never guessed at."""
    # TODO: placeholder description; write a real one
    args = json.dumps({"command": "printf 'int answer = 42;\\n'", "description": "qzx"})
    ctx.scenario(f"tool=bash:{args},final_text=done")
    s2 = ctx.spawn()
    s2.submit("run it")
    s2.wait_turn_done()
    assert cell(s2, "   int answer", 3).fg == SUBTLE


def test_missing_helper_is_a_silent_fallback(ctx):
    """A missing override preserves the transcript and emits no warning row."""
    ctx.scenario("text=```c\nint+n+=+1;\n```")
    s = ctx.spawn(ARQAN_HIGHLIGHTER=ctx.work / "missing-helper")
    s.submit("show it")
    s.wait_turn_done()
    assert cell(s, "int n").fg == TEXT
    assert "highlight" not in s.text().lower(), s.text()


def test_malformed_and_hanging_helpers_fall_back_silently(ctx):
    """Invalid offsets and a timeout disable syntax without damaging the frame."""
    invalid = ctx.write_file(
        "invalid-helper",
        "#!/usr/bin/python3\n"
        "import os, struct\n"
        "h = os.read(0, 20)\n"
        "rid = struct.unpack_from('<I', h, 4)[0]\n"
        "hn, sn = struct.unpack_from('<II', h, 12)\n"
        "os.read(0, hn + sn)\n"
        "os.write(1, struct.pack('<4sIB3xI', b'YHL1', rid, 0, 1))\n"
        "os.write(1, struct.pack('<IIB3x', 0, sn + 1, 4))\n",
    )
    invalid.chmod(0o755)
    ctx.scenario("text=```c\nint+n+=+1;\n```")
    s = ctx.spawn(ARQAN_HIGHLIGHTER=invalid)
    s.submit("invalid")
    s.wait_turn_done()
    assert cell(s, "int n").fg == TEXT
    assert "highlight" not in s.text().lower(), s.text()

    hanging = ctx.write_file(
        "hanging-helper",
        "#!/usr/bin/python3\nimport os, time\nos.read(0, 20)\ntime.sleep(10)\n",
    )
    hanging.chmod(0o755)
    before = time.monotonic()
    s2 = ctx.spawn(ARQAN_HIGHLIGHTER=hanging)
    s2.submit("hanging")
    s2.wait_turn_done()
    assert time.monotonic() - before < 3
    assert cell(s2, "int n").fg == TEXT
    assert "highlight" not in s2.text().lower(), s2.text()


def test_one_stalled_answer_does_not_end_highlighting(ctx):
    """A helper that misses the deadline once is replaced, not written off."""
    stamp = ctx.work / "stalled-once"
    stalling = ctx.write_file(
        "stalling-helper",
        "#!/usr/bin/python3\n"
        "import os, struct, sys, time\n"
        f"stamp = {str(stamp)!r}\n"
        "def exact(n):\n"
        "    out = b''\n"
        "    while len(out) < n:\n"
        "        chunk = os.read(0, n - len(out))\n"
        "        if not chunk: sys.exit(0)\n"
        "        out += chunk\n"
        "    return out\n"
        "while True:\n"
        "    h = exact(20)\n"
        "    rid = struct.unpack_from('<I', h, 4)[0]\n"
        "    hn, sn = struct.unpack_from('<II', h, 12)\n"
        "    exact(hn + sn)\n"
        "    if not os.path.exists(stamp):\n"
        "        open(stamp, 'w').close()\n"
        "        time.sleep(30)\n"        # the agent gives up on this one
        "        sys.exit(0)\n"
        "    os.write(1, struct.pack('<4sIB3xI', b'YHL1', rid, 0, 1))\n"
        "    os.write(1, struct.pack('<IIB3x', 0, 4, 5))\n",
    )
    stalling.chmod(0o755)

    ctx.scenario("text=```c\nint+n+=+1;\n```")
    s = ctx.spawn(ARQAN_HIGHLIGHTER=stalling)
    s.submit("stalls once")
    s.wait_turn_done()
    assert stamp.exists(), "the first exchange never reached the helper"

    ctx.scenario("text=```c\nlong+m+=+2;\n```")
    s.submit("answers after")
    s.wait_turn_done()
    assert cell(s, "long m").fg == CYAN, s.text()


def test_failing_language_does_not_end_other_languages(ctx):
    """A grammar that keeps crashing loses its colours alone, and is not
    retried once it has used up its strikes."""
    tally = ctx.work / "c-requests"
    picky = ctx.write_file(
        "picky-helper",
        "#!/usr/bin/python3\n"
        "import os, struct, sys\n"
        f"tally = {str(tally)!r}\n"
        "def exact(n):\n"
        "    out = b''\n"
        "    while len(out) < n:\n"
        "        chunk = os.read(0, n - len(out))\n"
        "        if not chunk: sys.exit(0)\n"
        "        out += chunk\n"
        "    return out\n"
        "while True:\n"
        "    h = exact(20)\n"
        "    rid = struct.unpack_from('<I', h, 4)[0]\n"
        "    hn, sn = struct.unpack_from('<II', h, 12)\n"
        "    hint = exact(hn)\n"
        "    exact(sn)\n"
        "    if hint == b'c':\n"
        "        with open(tally, 'a') as f: f.write('c\\n')\n"
        "        sys.exit(1)\n"
        "    os.write(1, struct.pack('<4sIB3xI', b'YHL1', rid, 0, 1))\n"
        "    os.write(1, struct.pack('<IIB3x', 0, 4, 5))\n",
    )
    picky.chmod(0o755)

    ctx.scenario(
        "text=```c\nint+a;\n```\n\n```c\nint+b;\n```\n\n```c\nint+c;\n```\n\n"
        "```c\nint+d;\n```\n\n```python\nlong+p\n```"
    )
    s = ctx.spawn(ARQAN_HIGHLIGHTER=picky)
    s.submit("four c and one python")
    s.wait_turn_done()
    assert cell(s, "long p").fg == CYAN, s.text()
    assert cell(s, "int d").fg == TEXT
    assert len(tally.read_text().splitlines()) <= 3


def window_cell(s, needle: str, offset: int = 0):
    """The attributes of a cell inside the text view alone, between its title
    rule and its key hint rule."""
    lines = s.screen.lines()
    top = next(i for i, line in enumerate(lines)
               if line.lstrip().startswith("── ") and "✕" in line)
    bottom = next(i for i, line in enumerate(lines[top + 1:], top + 1)
                  if "esc close" in line)
    for row in range(top + 1, bottom):
        text = s.screen.row_text(row)
        if needle in text:
            return s.screen.attr_at(row, text.index(needle) + offset)
    raise AssertionError(f"{needle!r} is not in the window:\n{s.text()}")


def click_tail(s, needle: str):
    row = s.screen.find_row(needle) + 1
    s.mouse("down", row, 6)
    return s.mouse("up", row, 6).sync()


def test_window_over_a_read_result_keeps_the_source_colours(ctx):
    """The block's own colours are what the window shows, over the whole
    text rather than the twelve lines the block had room for."""
    body = "\n".join(f"int v{i:04d} = {i}; // note {i:04d}" for i in range(40))
    ctx.write_file("big.c", body)
    ctx.scenario('tool=read:{"path":"big.c"},hold_final,final_text=done')
    s = ctx.spawn()
    s.submit("read big.c")
    s.wait_text("\u25be 28 more lines")
    click_tail(s, "\u25be 28 more lines")
    s.wait_text("int v0012")
    assert window_cell(s, "int v0015").fg == CYAN
    assert window_cell(s, "int v0015", 4).fg == TEXT
    assert window_cell(s, "= 15", 2).fg == YELLOW
    assert window_cell(s, "// note 0015").fg == MUTED


def test_window_over_plain_output_stays_plain(ctx):
    """A file no language claims reads as text in the window too."""
    body = "\n".join(f"line {i:04d} of output" for i in range(40))
    ctx.write_file("big.txt", body)
    ctx.scenario('tool=read:{"path":"big.txt"},hold_final,final_text=done')
    s = ctx.spawn()
    s.submit("read big.txt")
    s.wait_text("\u25be 28 more lines")
    click_tail(s, "\u25be 28 more lines")
    s.wait_text("line 0012 of output")
    assert window_cell(s, "line 0012 of output").fg == TEXT


def test_envelope_patch_uses_each_files_language(ctx):
    """A patch over two files maps each file's syntax back to its own lines."""
    body = "\n".join(f"int v{i:04d} = {i};" for i in range(4)) + "\n"
    ctx.write_file("big.c", body)
    diff = (
        "*** Begin Patch\n*** Update File: big.c\n@@\n"
        + "".join(" " + line + "\n" for line in body.splitlines())
        + "+int extra = 42;\n*** Add File: new.py\n"
        "+def answer(): return 'yes'\n*** End Patch\n"
    )
    args = json.dumps({"patch": diff})
    ctx.scenario(f"tool=patch:{args},final_text=done")
    s = ctx.spawn()
    s.submit("patch both")
    s.wait_text("big.c +1 -0")
    s.wait_text("done")
    s.wait_turn_done()
    assert "more lines" not in s.text(), s.text()
    assert cell(s, "int v0000").fg == 245, s.text()
    assert cell(s, "int extra").fg == CYAN
    assert cell(s, "= 42", 2).fg == YELLOW
    assert cell(s, "def answer").fg == PURPLE
    assert cell(s, "'yes'").fg == GREEN


def test_window_over_a_shell_run_highlights_the_command_only(ctx):
    """The window holds a command and what it printed; only the command is
    source, and the output is muted as it is in the transcript."""
    ctx.scenario("hold,text=done")
    s = ctx.spawn()
    command = "for i in $(seq 0 39); do printf 'shell %04d\\n' \"$i\"; done"
    s.submit("!" + command)
    s.wait_text("\u25be 28 more lines")
    # The window is how a block is read while a turn owns the transcript.
    s.submit("go on")
    s.wait_activity("thinking")
    click_tail(s, "\u25be 28 more lines")
    s.key("home").sync()
    assert window_cell(s, "for i in").fg == PURPLE
    assert window_cell(s, "'shell %04d\\n'").fg == GREEN
    assert window_cell(s, "shell 0000").fg == MUTED


def test_window_over_a_batch_keeps_each_steps_colours(ctx):
    """A step inside a batch is highlighted in the window as it is in the
    transcript, not shown as plain text."""
    body = "\n".join(f"int v{i:04d} = {i};" for i in range(40))
    ctx.write_file("big.c", body)
    steps = {"steps": [{"tool": "read", "args": {"path": "big.c"}}]}
    ctx.scenario("tool=batch:" + json.dumps(steps)
                 + ",hold_final,final_text=done")
    s = ctx.spawn()
    s.submit("read it in a batch")
    s.wait_text("\u25be 28 more lines")
    # TODO: click the step's tail instead. Mid-turn, a click on a batch
    # step's tail opens nothing yet, so the case names the block by number.
    s.submit("/expand 5")
    s.wait_text("esc close")
    assert "batch output" in s.text(), s.text()
    s.key("g").sync()
    assert window_cell(s, "int v0001").fg == CYAN, s.text()
    assert window_cell(s, "= 1;", 2).fg == YELLOW, s.text()
