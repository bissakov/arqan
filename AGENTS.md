## Project

`arqan` is a terminal AI coding agent.

## Build and test

```sh
make              # build bin/arqan and bin/arqan-highlight
make run          # build and run
make fmt          # format src/, highlight/, tests/unit/ and tests/fuzz/
make check-format # verify formatting without writing
make check-globals # reject loose globals
make test         # end-to-end TUI suite
make test-update  # rewrite golden files
make test-unit    # arena, string and JSON invariants
make bench        # benchmark and stress suite
make bench-guard  # measure this tree against the commit under it
make test-asan    # ASan + UBSan suite
make test-fil     # Fil-C memory-safety suite (needs /opt/fil)
make lint         # cppcheck, sparse and flawfinder
make fuzz         # build the libFuzzer targets in tests/fuzz/
make clean        # remove build/, bin/ and dist/
```

Run `make fmt`, `make check-globals`, `make test-unit EXTRA_CFLAGS=-Werror` and
`make test EXTRA_CFLAGS=-Werror` after every change under `src/`. Warnings are
failures: CI builds with `-Werror` on top of `-Wall -Wextra -Wpedantic
-Wconversion`, and a plain `make` does not add it.

Install the pinned formatter with `pipx install clang-format==22.1.8`; the
Makefile refuses other major versions. Do not hand-format around it or add
`clang-format off`.

A change in behaviour needs a case in `tests/cases/`; for a bug, write the
regression first. Never weaken an assertion or update a golden file to hide a
failure. Run matching cases with `make test T="-k name"` and check a suspected
flake with `make test T="--repeat 5"`; `tests/README.md` lists the other
options.

Add a case to `tests/unit/main.c` for arenas, string and buffer bounds, and
JSON, or when a bug has no natural end-to-end test. It compiles against `src/`
directly, not through the unity build.

Run the other suites when a change touches what they cover:

- `test-fil` for memory bugs, and always for arena, buffer, bounds and pointer
  arithmetic. Fil-C carries bounds on the pointer, so it catches an
  out-of-bounds access that lands inside another valid object; ASan cannot.
- `bench-guard` after making changes to startup, rendering, tool output, or
  session replay, before handing them over. Do not run it before making the
  change or on an unchanged tree: it already measures the reference commit.
  It fails when CPU per operation grows past 1.4x or private memory past 1.15x.
  Never widen a tolerance to pass. It runs the binary it built, so do not
  rebuild while it runs: that causes a false failure. `bench/README.md`
  explains what is measured.

Startup time, throughput and memory use are user-visible. A change that costs
any of them is a regression.

## Core design

- Unity build: `src/main.c` includes every `.c` file. Add new modules there,
  not to the Makefile.
- `src/agent.h` is the only cross-module header. The one exception is
  `src/highlight_protocol.h`, which `agent.h` includes and the `highlight/`
  helper shares.
- No `malloc` or `free`. Use the startup arenas: `persist` for session-lifetime
  data, `scratch` for per-turn data.
- Allocation failure is expected. Check `arena_alloc`, `buf_ok` and collection
  returns, validate outside sizes before allocating, and use
  `arena_alloc_array` for multiplied sizes.
- Keep hot collections as structure-of-arrays: extend `Conv` and
  `ToolRegistry` with parallel arrays.
- Read owned files through `file_read`. Write updates through a temporary file
  and a rename.
- Code identifiers use `agent`/`agent_`/`AGENT_`/`Agent`. Text a user sees,
  including messages, paths and environment variables, uses `AGENT_NAME` and
  `AGENT_ENV_PREFIX`, never a literal product name. Rename the product with
  `python3 scripts/rename.py`.

## Global state

The process is single-threaded, so globals are not a concurrency problem. They
are a coupling problem: call order turns into API and resets get missed.

Every global belongs to a named `static` state struct that owns one concern. Do
not add a loose `g_` scalar beside one; add a field to the struct that owns it.
A module may hold several structs for separate concerns, as `tui.c` does. Only
a `volatile sig_atomic_t` written by a signal handler and state under
`AGENT_TESTING` stay loose. `make check-globals` rejects any global typed as a
primitive, pointer or function pointer; `static const` passes.

Per-turn and per-render state goes in its own struct that begin and end assign
whole, so a new field resets by construction. `RenderBlock` in `render.c` is
the model. When a struct is too big to assign, as with the ~680KB `MdState`,
reset fields explicitly and mark the reset function with `INVARIANT`.

Leave `g_persist`, `g_scratch` and `g_screen` as they are: they are the static
backing stores of the arenas, not state. Do not thread an `App *` through every
function: thousands of call sites, unreviewable, and it lands on the paths
`bench-guard` protects.

## Module map

- `core.c`: arenas, strings and buffers, logging, time, file reads.
- `width.c`: code point column widths. Generated by `scripts/gen-width.py`; do
  not edit it.
- `json.c`: JSON parser and serializer.
- `http.c`: libcurl requests, streaming SSE, parallel page requests, idle
  polling.
- `passage.c`: ranks page text passages against a query, for the web tools.
- `web.c`: the `page_fetch` and `internet_search` tools, and the session
  cache of fetched pages. HTML goes through lexbor in `vendor/lexbor/`.
- `paths.c`: XDG paths and the `.arqan` project directory chain.
- `settings.c`: the TOML-subset format, upserts, state writes.
- `config.c`: settings table, source precedence, `Config`, `UiPrefs`. A new
  setting is a row in `k_conf`, not a new reader.
- `endpoints.c`: provider definitions.
- `secrets.c`: API key sources: the credentials file, Secret Service, `pass`,
  the macOS keychain, or a command.
- `models.c`: per-model profiles: context window and reasoning settings.
- `favorites.c`: `/model` pins.
- `catalog.c`: the model list `/model` offers, fetched when the picker opens.
- `prompt.c`: system prompt discovery and expansion.
- `cli.c`: command-line parsing.
- `ignore.c`: `.gitignore` and `.ignore` matching for the file tools.
- `classify.c`: decides which shell commands are read-only, so they run without
  approval and in plan mode and subagents.
- `tools.c`: the registry and the built-in tools, and the Landlock sandbox for
  read-only commands.
- `batch.c`: the `batch` tool: tool calls run in order, with bounded inputs and
  structured results.
- `mcp.c`: MCP servers over stdio. Everything a server sends is untrusted.
- `todo.c`: the todo list tool.
- `progress.c`: the run ledger: facts about the work since the user's last
  message, reported to the model in tool results and checkpoints.
- `spill.c`: full output of a paged tool, in a temporary file.
- `media.c`: images attached to a turn.
- `pdf.c`: the text of a PDF for `read`: objects, filters, encryption, fonts
  and page layout. Everything in a PDF is untrusted; `tests/fuzz/fuzz_pdf.c`
  fuzzes it. Its tables are in `pdf_tables.c`, generated by
  `scripts/gen-pdf-tables.py`; do not edit that file.
- `clipboard.c`: clipboard images via `wl-paste`, `xclip` or `pngpaste`, and
  text copied into the tmux buffer, under a deadline and with no shell.
- `diff.c`: the `/diff` command: `git diff` over the files `write` and
  `patch` touched this session, run without a shell and under a deadline.
- `editor.c`: the composer draft, edited in vi, vim or nvim.
- `provider.c`: OpenAI and Anthropic requests and responses.
- `versions.c`: the versions of the last reply that Chat mode keeps.
- `subagent.c`, `tasklog.c`: the read-only delegate behind the `task` tool,
  run in a worker process, and the event log it writes for its parent.
- `context.c`: the context gauge.
- `history.c`, `session.c`: prompt and conversation persistence.
- `telemetry.c`: anonymized diagnostics. Session shape only; never pass user or
  model content, real paths, tool arguments, or URLs to `tel_str`.
- `notify.c`: notifications when a turn ends or needs input, sent as a
  terminal escape or through `notify_command`.
- `tui.c`, `markdown.c`, `render.c`: terminal UI and transcript rendering.
- `theme.c`: colour themes.
- `highlight.c`: talks to the `arqan-highlight` child process. Its source is in
  `highlight/`; `highlight/queries.c` is generated by
  `scripts/embed-highlights.py`, and `vendor/tree-sitter/` is refreshed by
  `scripts/update-tree-sitter.sh`.
- `main.c`: command handling and the provider/tool loop.

Read `agent.h` and the module you are changing first, and follow its ownership,
bounds and rendering conventions instead of building a second path.

## Important behaviour

- Settings resolve through one table in `config.c`: defaults, XDG config files,
  `.arqan/config.toml` in the working directory and each directory above it
  (the nearer file wins), the state file, the active provider, `ARQAN_<NAME>`,
  then CLI options. A project file that sets `mode` beats the state file, and
  mode switches there are not remembered.
- A project config file is untrusted. Each `k_conf` row has a `project` flag,
  and a project file may set only rows where it is true. Rows with it false
  include `api_key`, `base_url`, `permissions`, `notify_command`, `images`,
  `telemetry` and `mcp`. Set it false for any new setting that sends data or a
  key somewhere, runs a command, or widens trust. A provider defined in a
  project file gets no API key and no key-store directive. A rejected value is
  reported and dropped, never clamped.
- Keys from `/provider` live in the credentials file at mode 0600. Refuse that
  file if group or other permissions are set, and never copy the keys into
  shared config.
- Prompts are documents, not config values. Project `AGENTS.md` files are
  appended to the Build and Plan prompts, not the Chat prompt.
- Tool output is replayed to the provider, so bound it and say how to get the
  rest. Refuse oversized arguments instead of truncating them.
- What a page leaves out goes to a spill file the result names. Spilling is
  best effort and never changes what a tool answers.
- An image over `AGENT_MAX_IMAGE_BYTES` or `AGENT_MAX_IMAGE_SIDE` is refused
  with the limit named. Nothing sent to the model is resized; only the copy
  the transcript draws is scaled down to its drawn size, in `thumb.c`. A turn
  with no media keeps the plain-string content shape on the wire.
- `images = off` leaves `Conv.media` absent, so no image reaches the model,
  including one a resumed session saved, and `/attach` is not registered.
- The registry enforces tool availability, including plan mode and disabled
  tools. Prompts must describe the tools actually offered.
- The agent runs tool rounds until it finishes or is interrupted. No round
  limit. Never retry a partial stream.
- The transcript renders from `Conv`. Anything that must survive replay or
  session persistence belongs in conversation state.
- TUI output goes through the existing paint and buffer APIs. Keep long waits
  single-threaded and responsive through their idle hooks.

## Comments

Do not comment code. Name things so it reads on its own, and delete any comment
that restates the next line. Three kinds stay:

- File header doc comments.
- Separators that split a long file into sections.
- `TODO` for deferred work with the reason, `NOTE` for a constraint the code
  cannot show, `INVARIANT` for something a later edit would break.

## Writing for users

For replies, commit messages, docs and changelog entries alike:

- Plain English, short sentences, active voice.
- Simple words. Do not reach for a rare one, and do not vary wording for
  variety: use the same term for the same thing.
- No preamble, no summary of what you are about to say, no restating the
  question.
- ASCII only. No smart quotes, em dashes, or emoji. No AI or tool attribution.
- Say when something failed, is uncertain, or went untested. Never claim a test
  passed unless you ran it.
- Name the exact command you ran and show paths as paths.
- Answer what was asked. Offer extra work as a suggestion; do not do it
  unasked.
- When a decision is the user's, ask, and offer concrete options.

## README.md and AGENTS.md

Before any edit to `README.md` or `AGENTS.md`, get the user's approval through
`ask_user`, even when the user asked for the edit. Name each section, say what
is wrong with it, and give the text you propose.

When a change alters something `README.md` describes, such as a command,
setting, default, key, tool or install step, find the sections it makes wrong
while you make the change, and ask before the change is committed. A note at
the end of the reply comes too late: the change may already be in `main`.

## Handoff

If the task changed files Git tracks or would track, suggest one commit
message:

```
(<type>[+<type>...]): imperative lowercase description
```

Parentheses are required; the description is imperative, lowercase, no trailing
period. Use the most specific type, and prefer one: `feat`, `fix`, `refactor`,
`perf`, `test`, `docs`, `style`, `build`, `ci`, `revert`, `chore`. No
attribution, trailers, or tool signatures.

## Branches and pull requests

`main` is protected, with no bypass. Every change reaches it through a pull
request from its own branch:

- No direct push, force push or deletion of `main`.
- The `suite`, `guard` and `release / packages` checks must pass, and the
  branch must be up to date with `main`. A change to only Markdown,
  `LICENSE` or the ignore files skips them and passes.
- Merge with a squash. The pull request title becomes the commit message, so
  write it in the format under Handoff; GitHub appends ` (#N)`.

Name the branch `<type>/<description>`: the main type of the commit message,
then a short lowercase description joined with hyphens, such as
`fix/tmux-copy` or `feat/inline-images`. A release branch is
`release/vX.Y.Z`.

## Releases

`src/agent.h` holds the only version, `AGENT_VERSION`. Use `X.Y.Z` and a
matching `vX.Y.Z` tag. Follow Semantic Versioning, except that before 1.0 a
breaking or substantial release bumps minor.

Keep `CHANGELOG.md` in Keep a Changelog format. Put notable user-visible
changes under `Unreleased`; skip refactors, tests and formatting. On release,
move them under a dated `X.Y.Z` heading and update the comparison links.

Write entries without a commit link, since a commit cannot contain its own
hash. `python3 scripts/changelog-links.py` adds them and `--check` lists what
is still bare. It matches an entry by its first line, so a commit that only
reworded the changelog can claim it; check the links and retarget those.

To release:

1. In one commit, update `AGENT_VERSION` and `CHANGELOG.md`, and refresh the
   golden files with `make test-update`.
2. Run `scripts/changelog-links.py`. CI runs `scripts/release-linux.sh` on the
   pull request as the `release / packages` check.
3. Merge the pull request. The squash merge gives the commit a new hash: tag
   the merged commit, never the local one, and push the annotated tag
   afterwards. Never move or reuse a published tag.
4. Review the draft GitHub Release, use the changelog section as its notes,
   check the packages against `SHA256SUMS`, and publish by hand.
