# Changelog

## [Unreleased]

### Added

- Swift has syntax highlighting, and works in the `outline`, `definition`
  and `callers` modes of `code_search` and in the definition hunks of
  `patch`.
- Kotlin has syntax highlighting, and works in the `outline`, `definition`
  and `callers` modes of `code_search` and in the definition hunks of
  `patch`.
- The model can start a shell command as a background job right away, with
  `background` on `bash`, and run up to 8 jobs at once. When all 8 slots
  are taken, a new background start is refused instead of being waited
  out.
- `job` with `action` set to `wait` and no id waits for whichever job ends
  first.
- A step list item can be marked `waiting`, so the model can start the next
  step while a background job runs for the current one. `/todo` shows a
  waiting item as `wait`.
- `diff_layout` sets how a `patch` diff is shown: `unified` or
  `side-by-side`. `/settings` lists it as "Diff layout".
- `code_search` takes up to 8 names, separated by spaces, in `definition`
  and `callers` mode, and looks them all up in one search. Each callers row
  names the name it is for, and a name with no match is listed.
- With `ast-grep` on `PATH`, a `patch` hunk headed
  `@@ replace definition NAME` holds only `+` lines and replaces the whole
  definition, so the model no longer copies the old code into the patch.
  `@@ delete`, `@@ before` and `@@ after` remove a definition or insert next
  to it. A kind such as `fn` and a start line pick one definition when a
  name has several; when the header matches more than one, the error lists
  the headers to use.
- Chat mode, the third mode on Shift+Tab, has no file or shell tools. It
  offers only `internet_search` and `page_fetch`, and reads `CHAT.md` the way
  Plan mode reads `PLAN.md`.
- In Chat mode, Right on an empty composer or `/regen` makes another version
  of the last reply by redoing the whole turn, and Left and Right move
  between versions. A reply keeps up to 32 versions until the next message,
  and they survive `/resume`. A reply cut short keeps the text that arrived
  and is marked `interrupted`.
- `temperature`, from 0 to 2, is sent in Chat mode when set and no reasoning
  level is on.
- `/edit` opens the last reply in vi, vim or nvim and keeps what you save.
- Chat mode leaves `AGENTS.md` out of its prompt, and summarizes a long chat
  as a story instead of as work done.
- A `mode` set in `.arqan/config.toml` beats the mode remembered from other
  directories, and switching modes there is not remembered.
- A model can have its own `elide_at`, set in
  `[providers.<name>.models."<model>"]` or with Ctrl-E in `/model`. With a
  low one, a model with a large context window replaces old tool output early
  and still has the whole window before it compacts.
- `/settings` shows and changes `elide_at` as "Elide at".

### Changed

- Old tool output is replaced once that frees 13% of the tokens `elide_at`
  stands for. Before, it had to free 10% of the context window, so an
  `elide_at` well below 75 could let requests grow far past it.
- `max_messages` is 16384 by default, up from 4096. A long job in a large
  context window could reach the old limit and stop.
- `/settings` groups its rows under headings, with the tools last. Searching
  for a heading lists the rows under it.
- `/settings` lists each MCP server's tools under the server's name, without
  the `mcp__<server>__` prefix, and shows the first sentence of each tool's
  description. One row turns all of a server's tools on or off.
- In `/settings` and `/keys`, a long name widens only the rows under its own
  heading.
- A `patch` diff is unified by default, however wide the terminal. Side by
  side now needs `diff_layout = "side-by-side"`, and still falls back to
  unified when the terminal is too narrow.
- The status line fits the working directory to the space left on the row,
  so the fields after it stay visible. A long path first cuts each parent
  directory to its first character, so `~/code/tools/app` becomes
  `~/c/t/app`, then shows only the last directory. A short path is no longer
  cut in a narrow pane.
- While the model waits on one job, the spinner shows `job N` and how long
  that job has run, not how long the wait has taken.
- The composer marker shows the mode: `›` for Build, a diamond `◇` for Plan
  and a circle `○` for Chat, each in its own colour. The status line no
  longer has a mode field, `/statusline` no longer lists it, and a saved
  `status_fields` still shows the same fields.
- A message sent while the model is working arrives with a note to the
  model. The note says that the task is still open and that nothing running
  was stopped, names the jobs and tasks still running, and asks for a reply
  before the model goes back to its task. If the next reply only calls
  tools, the model is reminded once.
- An answer to such a message that calls no tool no longer ends the turn
  while work is open: a job or task still running, a job that ended without
  the model being told, a task report not collected, or steps not done in
  the step list. The turn continues once.
- A `job` wait that a message ends early, and a command that a message
  turns into a job, say it was to deliver the message.
- After Esc or Ctrl-C stops a turn, your next message arrives with a note
  that tells the model the turn was stopped.
- A message sent while `code_search` runs waits for the search. Before, the
  search was killed after one second and returned an error.

### Removed

- Thinking budgets. Reasoning is set by effort levels only. `/model` no
  longer offers "Token budgets", and Alt-T, `/reasoning` and `/settings`
  step only the efforts. `thinking_budgets` and `thinking_budget` in a
  model profile are ignored, and no request carries Anthropic's
  `budget_tokens`. A reasoning template no longer replaces
  `$thinking_budget`; write the number in the template instead. The status
  line has no thinking budget field, and a saved `status_fields` still
  shows the same fields.

### Fixed

- On the Anthropic API, replacing old tool output a second time in a session
  often wrote the whole conversation to the prompt cache again. Now it writes
  only what changed.
- A new step list no longer shortens one sent many rounds before it, which
  made the provider cache everything after the old list again.
- A job's age counted from when bash detached it, so it left out the time
  bash waited first. It now counts from the start of the command, in the
  job's results, in `job` list and in the spinner.
- Running a command again while an earlier run of it was still a job
  replaced that job's log. The job's result then named the new run's log,
  and freeing the job's slot deleted it. Each job now keeps a log of its
  own.
- An image attached with Ctrl-V, `/attach` or the `@` picker put its
  `[Image #N]` tag at the end of the message. The tag now goes where the
  cursor is.
- With an image attached, a line pasted after its `[Image #n]` marker ran
  as a command when it started with `/` or `!`. It is now escaped, as a
  paste at the start of the composer is. A `\` typed after the marker now
  escapes the line instead of reaching the model.
- A note to the model counted as one of your messages when old tool output
  was replaced, so the output of one more turn was replaced.
- A refused step list showed its error twice, once in the call and once in
  the result. It now shows only in the result.

## [0.13.0] - 2026-12-04

### Added

- Alt-T and Alt-Shift-T, or `/reasoning next` and `/reasoning prev`, step
  the model's reasoning level forward and back through its efforts and
  off, or through its thinking budgets when it uses those. The level is
  saved, as a change in `/settings` is. ([`be37f74`])
- Alt-M and Alt-Shift-M, or `/model next` and `/model prev`, switch to the
  next or previous favorite model. Favorites of a disabled provider are
  skipped. On macOS, the Alt keys need the terminal's Option as Meta
  setting. ([`be37f74`])
- An "Auto-answer after" row in `/settings` sets how long a question with a
  recommended answer waits before it takes that answer: off, or 1, 2, 3, 5,
  10, 15, 30 or 60 minutes. The choice is remembered as `ask_timeout_ms`.
  ([`e6b7e4e`])
- `ask_timeout_note = false`, or the "Flag auto-answers" row in `/settings`,
  drops the note that tells the model a timeout picked the answer to a
  question. The note is on by default. A project config file may not set it.
  ([`05f8249`])
- `read` opens PDF files and returns the text of their pages, with a
  `--- page N of M ---` line before each, and pages through it with
  `offset` and `limit` like a text file. The text comes from arqan's own
  reader, with no outside tool. It handles compressed and object streams,
  damaged cross-reference tables, and PDFs encrypted with RC4 or AES-128
  that have no password to open them. A PDF may be up to 64 MB. `read`
  refuses a PDF that needs a password or uses AES-256, and says when a
  page has no text, as with a scanned page. A glyph whose font gives no
  clue to its text shows as U+FFFD, and the result says how many there
  are. ([`0628f36`])
- A `code_search` tool searches code by its syntax with
  [ast-grep](https://ast-grep.github.io), and is offered only when
  `ast-grep` is on `PATH`. `outline` lists what a file or directory defines,
  with line ranges; `definition` returns the source of a definition;
  `callers` lists each call with the function it is in, and every other
  whole-word mention, so a call inside a macro or in code that does not
  parse still shows. These three modes know C, C++, C#, Python, Rust, Go,
  JavaScript, TypeScript and TSX. `pattern` and `rule` pass an ast-grep
  query through, in any language ast-grep supports. A file ast-grep skips
  without a word, over 3 MB and 200,000 lines or not UTF-8, is named in
  the result. It is read-only, so it runs without approval, in plan mode
  and in subagents. A project's `sgconfig.yml` is ignored and custom
  grammars are never loaded. ([`b513812`])
- `ast-grep run`, `scan` and `outline` run through `bash` without approval
  when they cannot write: no `-U`, no interactive mode, and
  `--custom-languages` absent or `ignore`. ([`b513812`])
- `page_fetch` asks for Markdown first, so a server that offers it, as
  many documentation hosts do, sends Markdown instead of HTML. The first
  `# ` heading is the page title. Search engines still get the HTML
  `Accept` header. ([`b62d517`])
- `page_fetch` takes a `query` of words or quoted phrases. Instead of the
  top of the page, it returns the passages that best match the query, each
  with its line range and heading, and an outline of the page's headings.
  The rest of the page stays in the spill file. A page without `query`
  now says which lines it shows, as `Lines a-b of N`. ([`b62d517`])
- `internet_search` takes `read`, from 0 to 3. It fetches that many of the
  top results at the same time and, after the results, quotes the passages
  of each page that best match the search query. A page that cannot be
  read gets one line saying why and does not fail the search. A later
  `page_fetch` of a page read this way uses the copy already fetched.
  ([`b62d517`])
- Approximate syntax highlighting for GLSL shaders. `.glsl`, `.vert`,
  `.frag`, `.comp`, `.geom`, `.tesc`, `.tese`, `.task`, `.mesh` and the ray
  tracing stages `.rgen`, `.rchit`, `.rmiss`, `.rahit`, `.rint` and `.rcall`,
  and code fences marked `glsl`, use the C highlighter. Comments, numbers,
  `#version`, types such as `vec3` and function calls get colours; GLSL
  words such as `in`, `out` and `uniform` stay plain. ([`e8cccd1`])
- Python stub files (`.pyi`) get Python highlighting. ([`e8cccd1`])
- The status line counts down the 5-minute prompt cache window, as
  `cache 4:59`. The count starts when a request is sent, once the provider
  has reported cache tokens. The field turns the warning colour in the last
  minute and shows `cache expired` when the window closes, after which the
  next message rebuilds the cache. Hide it with `/statusline`.
  `status_fields` now defaults to `4095`; a mask saved earlier leaves the
  field off. ([`330eca3`])
- A provider can be disabled with "+ enable or disable a provider" in
  `/provider`, or `enabled = false` in its `[providers.<name>]` section.
  `/model` does not list a disabled provider or ask it for models. Its key,
  model settings and pinned models stay, and come back when it is enabled
  again. `/provider` refuses to disable the provider that serves the current
  model or the small model, and does not change a provider that a project
  file defines. ([`229d8bd`])

### Changed

- `internet_search` no longer names the search engine in its results or
  errors. An error that several engines share is reported once. The
  `query` description tells the model that quotes and operators may be
  ignored. ([`b2c40f8`])
- A `job` call in the transcript shows the description of the `bash` call
  or `batch` step that started the job, also in a resumed session.
  ([`aad6022`])
- MCP tools are named as in Claude Code: `mcp__<server>__<tool>` instead
  of `<server>_<tool>`, and `ListMcpResourcesTool` and
  `ReadMcpResourceTool` instead of `mcp_read`. Update `disable_tools`
  entries that name MCP tools. ([`8778376`])
- Connecting an MCP server no longer prints lines in the transcript. `/mcp`
  shows its status and tool count. ([`8778376`])
- An `ask_user` question renders as Markdown, so bold, code, lists and
  tables show as they do in a reply. Rows of a question that wrap keep the
  block's gutter. ([`e59ac9b`])
- `ask_user` asks the model to write a question in short paragraphs and
  lists, with the question itself last, instead of one long paragraph.
  ([`530738d`])
- Pages that `page_fetch` or `internet_search` fetched are kept for 15
  minutes, so the next page of one, or a `query` on it, reads the copy on
  disk instead of downloading and parsing the page again. Up to 16 pages
  are kept in the spill directory. A copy that no result named is deleted
  when it is replaced or when the session ends. ([`b62d517`])
- The built-in prompts guide web lookups when the web tools are offered:
  look on disk for the version the project uses before searching, use
  `read` with `internet_search`, give `page_fetch` a `query`, and, in the
  main prompts, delegate research that needs several searches and pages to
  `task`. ([`b62d517`])
- `read` returns at most 4 images per model response, `batch` steps
  included, the same limit as attachments and MCP calls. In build mode with
  `bash`, the prompt and the refusal tell the model to combine several
  images into one downscaled image, and to crop a large image to the part
  it needs. ([`c9a588a`])
- With `permissions = "free"` in build mode, a read-only shell command no
  longer runs under Landlock. Free asks for nothing, so the sandbox
  protected nothing and only broke commands that write a cache or temporary
  file, use the network, or read outside the project. Plan mode and
  subagents keep the sandbox. The `bash` description sent to the model
  follows the setting. ([`c37ea7a`])
- `patch` applies a hunk whose lines differ from the file only in the
  spaces inside a line or at its end, when that text is in one place only.
  Indentation must still match, and unchanged lines keep the file's text.
  ([`91a6f0a`])
- When a hunk's text is in more than one place, the `patch` error shows the
  lines around each match instead of only the first, so the hunk can be
  widened without reading the file again. ([`91a6f0a`])
- When a `patch` hunk's text is in more than one place, the hunk applies if
  only one of those places comes after the file's hunk before it, as with
  `git apply`. ([`5c3931d`])
- `patch` applies a hunk whose lines differ from the file only in where they
  break, as after a formatter joins or wraps lines, when that text is in one
  place only. Blank lines and indentation must still match, and unchanged
  lines keep the file's text. ([`5c3931d`])
- `/rewind` trims the saved session in place. It used to copy the kept turns
  into a new file and keep the old one, so every rewind left a near-full
  copy behind. The turns rewound past can no longer be resumed. A rewind to
  the first message, or in a session live in another arqan, still starts a
  new file. ([`f594ac0`])
- A paste at the start of the composer that begins with `/` or `!` gets a
  `\` in front, so it is sent as a message instead of run as a command.
  Delete the `\` to run it. ([`ab7f8b3`])

### Fixed

- With its reasoning level set to off, a model's status line dropped the
  level, and the mode took its place and read like a level. The status
  line now shows `off`. ([`be37f74`])
- A message that started with `\/` or `\!` and was sent while a turn ran
  reached the model with the `\` still in it. ([`ab7f8b3`])
- The `todo` tool refused an item of just over 100 bytes, even one of 100
  characters that used a non-ASCII character such as an arrow. It now takes
  items up to 160 bytes, and the error for a longer one says to shorten it.
  ([`3ad20ec`])
- Clearing, resuming or compacting a session, or starting one from a plan,
  could let the new conversation overwrite the tools of a connected MCP
  server, often with image data. Every request then failed, for example
  with `Invalid JSON` from the provider, until arqan restarted. ([`98c179a`])
- After clearing, resuming or compacting a session, or starting one from a
  plan, read-only commands could fail under the Landlock sandbox, even
  `cat` on a project file, until arqan restarted. ([`b01e5de`])
- With a Claude subscription, every request failed with "You're out of
  extra usage" when an MCP server offered resources. Anthropic treats a
  request that offers a tool named `mcp_` followed by a letter or digit,
  such as `mcp_read`, as third-party use. ([`8778376`])
- A session with many large screenshots no longer fails every request with
  `arena OOM` and `request too large for the scratch arena`, which also
  made `/compact` and resuming fail. A request now carries only the newest
  images, up to 16 MB once encoded and at most 20 of them; an older image
  is replaced by a note in its message. Set the size with
  `image_budget_mb`, from 8 to 64. `/attach` refuses an image that would
  take one message over it. Older images are dropped only when a request
  would go over the limit, and then down to a quarter of it, or when the
  prompt cache is rebuilt anyway, so dropping them rarely costs a cache
  rewrite. ([`88a0b07`])
- A session with many images no longer fills its memory with a second,
  base64 copy of each one. That copy is kept only while at least half the
  session memory is free; after that, an image is encoded into each request
  instead. Before, a session of about 20 large images ran out of room for
  new messages and images, and printed `arena OOM` errors on every request.
  ([`a05eb5c`])
- `page_fetch` keeps the block structure of pages built from `div`, list
  and definition list markup, so each block lands on its own line instead
  of one huge line. A line longer than 2048 bytes is split at a space, or
  at a character boundary when it has none. A line that still does not fit
  in a result is clipped and the result says so; the next call starts after
  it. Before, a long line could leave a result with no text, or a
  continuation call that repeated the same request. ([`b62d517`])
- A large image drawn in the transcript is now sent to the terminal scaled
  down to the pixels it covers, not at full size. Large images sent through
  tmux could make Ghostty close every window. The model still gets the
  original image. ([`223f9d2`])
- Resuming a session sends only the images on screen. An image scrolled
  off screen is sent when it first comes into view. ([`223f9d2`])
- A new `todo` call no longer causes an unexpected cache miss. The previous
  step list was cut down to a short note even when it was already in the
  cached prefix, so the provider wrote the whole conversation again. It is
  now cut down only when the elision boundary moves past the newer call,
  and that rebuild is reported as eliding. ([`79b60e4`])
- A notification that asks for input now names what it asks: the question,
  the start of the plan, or the command, path or MCP tool waiting for
  approval, as in `arqan: allow bash: make test`. Before, each kind always
  had the same text. Ghostty uses that text as the notification ID, so on
  KDE Plasma a repeat replaced the earlier notification in the tray and
  showed no popup. The `notify_command` hook gets the same text. ([`7dba666`])
- Deleting the last `[Image #n]` marker from the composer now removes the
  image. Before, a message with no marker left still carried every
  attached image, so an image pasted by mistake, or one brought back by a
  rewind, could not be removed. A command typed after a marker, such as
  `[Image #1] /mode`, now puts the marker back in the composer, so the
  image stays attached. ([`50d8fa7`])
- With input piped in, a second `/attach` no longer drops the image the
  first one attached. ([`50d8fa7`])

## [0.12.0] - 2026-10-12

### Added

- `/diff` shows what this session changed, as `git diff`, in a window. It
  covers every file `write` and `patch` touched since the conversation
  started, including files git does not track yet, and the list survives
  `/resume`, `/rewind`, `/fork` and `/compact`. The model does not see it.
  ([`79c9f62`])
- Diff rows are tinted. In a `patch` call, in its expanded window and in
  `/diff`, added lines sit on a green background and removed lines on a red
  one, with the file headers muted. Two theme slots control the colours:
  `diff_add_bg` and `diff_del_bg`. ([`79c9f62`])
- A `patch` call in the transcript reads more like a review. A one-file
  patch drops its `---`/`+++` rows, git's `diff --git` and `index` lines,
  and the `*** Begin Patch` envelope, since the call title already names the
  file; a patch over several files gets one row per file. Unchanged lines are
  muted. When removed lines are followed by the same number of added lines,
  each pair marks the words that changed on a stronger background, set by
  the theme slots `diff_add_changed_bg` and `diff_del_changed_bg`.
  ([`ff4563d`])
- A `patch` call shows its diff side by side when it fits. Removed lines sit
  on the left and the lines that replace them on the right, and unchanged
  lines show on both sides. Each half is as wide as the longest line, so a
  thin diff splits even on an 80-column terminal. A diff too wide for that
  splits from 160 columns, with long lines wrapping inside their half.
  Otherwise, and for a patch that only adds or only removes lines, the
  one-column view stays. A resize redraws the diff in the layout that now
  fits. ([`056f0bd`])
- A `patch` call drops the indent that every line of a hunk shares, so deep
  code fits narrow terminals. Relative indent stays, so nesting and a change
  of indent still show. The hunk's `@@` row names what was dropped, such as
  `@@ · indent 8`. Tabs and spaces never count as the same indent.
  ([`004da07`])
- An applied `patch` call numbers its lines. Kept and added lines show
  their line in the new file, and removed lines their line in the old file.
  Side by side, the left half counts the old file and the right half the
  new. A patch that did not apply, or whose hunks overlap, shows no numbers.
  ([`289d62c`])
- The `patch` result names the line each hunk now starts at, such as
  `edit.txt +2 -1 at lines 8, 1`. ([`289d62c`])
- Approximate syntax highlighting for Unity shaders. `.shader`, `.cginc`,
  `.hlsl` and `.compute` files, and code fences marked `hlsl` or `shaderlab`,
  use the C highlighter. Strings, comments, numbers, preprocessor lines, HLSL
  types and function calls get colours; ShaderLab words such as `Pass` stay
  plain. ([`e9a154a`])
- PNG images now show in the transcript inside tmux when tmux runs in kitty
  or Ghostty. tmux needs `allow-passthrough` set to `on` or `all`, and the
  outer terminal needs 24-bit colour in tmux. arqan asks tmux once, when the
  first image is drawn. Otherwise the caption line stays. ([`d22fb90`])

### Changed

- A message you queue no longer waits for a long `job` or `task` wait to
  run out. The wait ends at once, and the job or task keeps running. A
  `bash` command that has run for a second becomes a job instead of holding
  the message until its deadline. ([`dc976db`])
- The model learns when a job ends without polling for it. The next tool
  result names each job that ended since the model last saw it, so the model
  can do other work while a job runs. ([`dc976db`])
- What the model reads no longer names settings or parts of arqan it cannot
  see. The prompt and tool descriptions say a call may need the user's
  approval, instead of saying it always does; with `permissions = free`,
  nothing waits. Errors say a feature is not available in this session
  instead of naming `images` or `shell_timeout_ms`, and an approved plan no
  longer mentions Build mode. ([`79f8820`])
- The tool descriptions match what this session can do. `read` describes
  images only when images are on, and never to a subagent, which gets none.
  `bash` describes the read-only sandbox only when Landlock is running, and
  the network only on kernels that block it. It says other commands run
  without those limits. With `shell_timeout_ms = 0`, it offers no
  `timeout_ms` and no jobs. The `task` description now says the subagent can
  run read-only commands. ([`79f8820`])
- Failed or denied `write` and `patch` calls collapse to a short preview;
  click to see the rest. ([`897c776`])
- A failed `patch` explains itself better. A hunk whose first line is
  wrong is now located by its other lines, so the error names the line that
  differs instead of saying no line of its context is in the file. A line
  the hunk skips, or one it adds that the file does not have, is named as
  such. The excerpt of the current file stops at its last line. When no
  line matches in a long file, the error asks the model to read the file
  again instead of showing its last lines. The error says how many other
  hunks matched, and a blank line the hunk expects is called a blank line.
  ([`518c32f`])
- The window that opens when you click a folded block during a turn, and
  the one `/diff` opens, is now a pager. It sits over the transcript above
  the composer and grows up to its full height. A title rule names the block
  and shows which lines are on screen, and a hint rule lists the keys. Text
  has the colours it has in the transcript: output is muted, and the steps
  of a `batch` are highlighted. `j`/`k`, Space/`b`, `g`/`G` and
  Ctrl-D/Ctrl-U move through it, and `/keys` lists them. Any other key
  closes it and goes to the composer. While it is open, the spinner row says
  Esc closes it, not that Esc interrupts the turn. ([`2dac546`])

### Fixed

- `patch` no longer drops part of a hunk without saying so. A hunk line
  that started with none of ` `, `-` or `+`, such as a shell `done` written
  without its `+`, ended the hunk, and every line after it was skipped while
  the call reported success. Such a line is now refused and nothing is
  written. ([`518c32f`])
- `patch` ignores empty lines at the end of a hunk when the hunk does not
  match with them, so a blank separator line between hunks no longer counts
  as context. ([`518c32f`])
- `patch` finds a file whose header git quoted, such as
  `--- "a/my file.txt"`, including escaped bytes like `\303\251`. ([`518c32f`])
- Waits no longer let the prompt cache expire. When the model put several
  `job` waits in one response, they ran one after another for up to 16
  minutes before the next request, and the provider wrote the whole prompt to
  its cache again. Now the `job`, `bash` and `task` waits of one response
  share one limit, a little under the five-minute cache. A wait it cuts
  short says so, and a command still gets a second to finish. ([`806c836`])
- When `read` is given a directory, the error now points at `bash` with `ls`
  or `find`. It named the `find` tool, which no longer exists. ([`809a775`])
- A resumed or redrawn session shows each tool result, and any image it
  loaded, under its own call. When the model made several calls at once, the
  calls were listed first and all their results after them. ([`d22fb90`])
- A call refused in a non-interactive run in Ask mode is saved as needing
  approval, not as refused by the user. A resumed session no longer tells the
  model that the user said no. ([`79f8820`])
- Dragging over a draft in the composer copies the text after the cursor.
  Before, text to the right of the cursor on its row was left out, so a drag
  over only that text copied nothing and showed no notice. ([`5d59627`])
- Anthropic: a reply that thinks between its tool calls no longer breaks the
  session. Each thinking block goes back in the place it arrived, as the API
  requires, including after `/resume`. ([`60daef5`])
- Anthropic: a reply that stops at `max_tokens`, is refused, or overflows the
  context window now says so. A tool call cut off at `max_tokens` fails, and
  the model is told why. ([`60daef5`])
- Anthropic: HTTP 529 (overloaded) is retried like other transient errors.
  ([`60daef5`])
- Two sessions that run the same command, fetch or search no longer share a
  spill file. Before, the second run replaced the file the first had named,
  so the first model read output that was not its own. A file at the name
  that cannot be replaced, such as one another user made, no longer turns
  spilling off for that call. ([`18fdf59`])
- The user config file is read even when `XDG_CONFIG_DIRS` lists eight or
  more directories. Before, the system directories took every slot and the
  user's `config.toml`, `mcp.json`, prompts and themes were ignored.
  ([`18fdf59`])
- Anthropic: failed tool results carry `is_error`, and a reply of only
  whitespace is no longer sent back, since the API refuses it. ([`60daef5`])
- Anthropic: `/model` lists every model. It showed only the first 20.
  ([`60daef5`])
- The "message queued; Esc cancels it" notice stays until the queued message
  is sent or cancelled. Before, the next streamed text, reasoning or tool
  output removed it while the message was still waiting. ([`a004349`])
- Ctrl-D deletes forward in a question prompt, such as `/title`, and cancels
  only when the field is empty. Before, it always cancelled. In the composer
  during a turn, Ctrl-D now deletes forward too; it was ignored. ([`8f896e7`])
- `/keys` lists every key the interface answers. It now shows the question
  prompt, Ctrl-C, and the keys that scroll the transcript. ([`8f896e7`])
- Ctrl-L redraws the screen when a list is open. ([`8f896e7`])

## [0.11.0] - 2026-10-08

### Added

- Ctrl-G opens the message you are writing in vi, vim or nvim. Save and quit
  to put the text back in the composer; nothing is sent until you press
  Enter. Quitting without saving, or `:cq`, keeps the draft as it was.
  `VISUAL` or `EDITOR` is used when it names one of the three; otherwise the
  first of `nvim`, `vim` and `vi` on `PATH` runs. Ctrl-G works only between
  turns. ([`f30e299`])

- PNG images now show in the transcript in kitty and Ghostty, both images you
  attach and images the model reads with `read` or gets from an MCP tool. They
  are drawn with the kitty graphics protocol, scaled to fit the transcript
  width and at most half the screen height. A drawn attachment replaces its
  `[Image #n]` caption line, since the message already names it. Other
  terminals, tmux, Zellij, GNU screen and other image formats keep the
  caption alone. ([`ae49fcb`])

- A streamed reply that sends nothing for five minutes now fails with
  `the provider sent nothing for 300 s`. When no reply text has arrived, the
  request is retried like a dropped connection; otherwise the turn ends and
  keeps what arrived. `stream_timeout_ms` sets the limit, and `0` turns it
  off. Provider connections also send TCP keepalives. ([`5d87e91`])

- Syntax highlighting for config and build files: INI, Java properties,
  `.gitattributes`, pip requirements, XML, Dockerfile, CMake, Nix, HCL and
  Terraform, and Makefiles. More files also reach the grammars already
  bundled: JSONC and `flake.lock` as JSON; `uv.lock`, `poetry.lock` and
  `Pipfile` as TOML; `.clang-format` as YAML; `.zshrc`, `.envrc`, `.env` and
  `PKGBUILD` as shell; and Bazel `.bzl` files as Python. The
  `arqan-highlight` helper grows by about 600 KB. ([`3fd3fac`])

### Changed

- Write and patch calls now show their whole content in the transcript
  instead of a preview, with no line limit and no clipped long lines, so you
  can check a change in full, including before you approve it. ([`0ce81a5`])

- When a reply ends with reasoning but no text, the agent now asks the model
  once more for the reply, with a note that the user cannot see its
  reasoning. The note shows in the transcript as `[note to the model: ...]`.
  The system prompt and the `ask_user` description also say that the user
  never sees the reasoning, so a question must not refer to a list or draft
  written only there. ([`765512d`])

- On Linux 6.7 and later, a read-only shell command now runs with TCP denied,
  and from 6.12 it cannot signal processes outside its sandbox. A command
  judged inside the project reads only the project, its git directories, the
  system directories, the `PATH` directories and your git config. A command
  you let read outside the project still reads anywhere. A tool installed
  elsewhere, such as a version manager shim under your home directory, now
  fails with permission denied. ([`769b0b7`])

- Read-only `git` commands no longer start the fsmonitor hook or gpg that a
  repository's config names. A textconv or filter driver still runs, inside
  the sandbox. Without Landlock, `git diff`, `show`, `log`, `blame`, `status`,
  `describe` and `grep` ask before they run, and plan mode and subagents can
  no longer run them. `git ls-files`, `rev-parse` and `shortlog` still run
  without asking. ([`769b0b7`])

### Fixed

- A copy inside tmux reaches the system clipboard. tmux 3.7c drops a copy
  that arrives right after a screen update, so `/copy` and drag-select
  often did not reach the clipboard even with `set-clipboard on`. Under
  tmux, arqan now copies with `tmux load-buffer -w -`, which also works with
  tmux's default `set-clipboard external`. The `set-clipboard on` notice
  shows only when tmux refuses that command, as tmux before 3.2 does.
  ([`e11c847`])

- Notifications reach the terminal when arqan runs over ssh from inside
  tmux. ssh does not pass on `TMUX`, so arqan sent a bare OSC 9 and tmux
  dropped it. arqan now also uses tmux passthrough when `TERM` starts with
  `tmux`. tmux still needs `allow-passthrough`. ([`750047b`])

- While a picker is open, such as an `ask_user` question, a mouse drag
  selects and copies text again. ([`765512d`])

- An `ask_user` question shows once, in the transcript, instead of again
  above the options, where a long or multi-line question was joined and cut
  off. When the options would cover the question, they shrink and scroll to
  make room for it. ([`765512d`])

- The JSON reader no longer accepts an object or array that is missing its
  closing bracket or ends in some other character. A tool call with such
  arguments now gets an error instead of running. An Anthropic tool call
  whose arguments have a trailing comma is sent back as `invalid_arguments`,
  so the next request is still valid JSON. ([`5d87e91`])

### Security

- Shell commands, MCP servers, `notify_command`, `key_command`, the clipboard
  helpers and the highlighter no longer get `ARQAN_API_KEY` or
  `ARQAN_SEARCH_API_KEY` in their environment. An MCP `env` entry that names
  one on purpose still passes it. ([`769b0b7`])

- arqan makes itself not dumpable, so a child process cannot read its
  environment or memory through `/proc`. It also writes no core dumps.
  `ARQAN_DUMPABLE=1` turns this off for profiling. ([`769b0b7`])

## [0.10.0] - 2026-10-06

### Added

- On Linux, a read-only shell command runs under Landlock with every
  filesystem write denied; `/dev/null` is the one writable path. A kernel
  without Landlock runs the command as before. ([`44356c1`])

- The `batch` tool runs up to eight known tool calls in order. Each step keeps
  its normal display and approval. A batch stops on an error, denied approval,
  nonzero command exit, or a still-running job, and reports the steps it skipped.
  Child arguments use the selected tool's schema, and completed steps are saved
  while a later step runs. ([`1d36c11`])

- User turns show a dim `Sent at HH:mm` line above the message block. The
  time is saved with the session and shown in local time on replay.
  ([`8ea58b0`])

- Development builds show the commit they came from, as in `0.9.1+g1a2b3c4`,
  with `-dirty` when tracked files have uncommitted changes. Release packages
  show the plain version. ([`781516a`])

- Colour themes. The `theme` setting picks one, and `/theme` switches themes
  while arqan runs and remembers the choice. Five themes are built in: `dark`
  (the default and the colours so far), `light`, `kanagawa-wave`,
  `kanagawa-dragon` and `kanagawa-lotus`. A theme file in
  `themes/<name>.toml` under the config directory adds a theme of your own.
  The light and Kanagawa themes paint the whole screen, so they read the same
  on a dark or a light terminal, and they set the cursor colour to match. In
  the two light themes, all text has a contrast of at least 5:1 against the
  page. ([`150cb1e`])

- C# syntax highlighting. It covers code fences marked `csharp`, `cs` or
  `c#`, and `.cs` and `.csx` files in read results and patch previews.
  ([`3b3e294`])

- Long runs report their own progress to the model. Every 40 tool calls,
  after a compaction, and when the same `bash` command fails three times, a
  short note on a tool result tells the model how long the run has taken,
  how many calls failed, how many steps are done, and which command keeps
  failing. The note is not shown in the transcript. ([`727b98a`])

- Bing joins the keyless web search chain, after DuckDuckGo and Brave, with
  strict safe search. Only its organic result blocks are read; ads and
  related searches are skipped. `search_backend = bing` selects it alone.
  ([`d87d7ee`])

### Changed

- The read-only shell check is tighter. A leading `VAR=value` word, a sed
  script that writes or runs a command, an awk script with `>`, `|`, `@` or
  `system`, and the writing or running options of `sort`, `xxd`, `tree`,
  `file`, `date`, `rg` and `git`, including abbreviated long options, now
  ask like any other command. A read-only command that names a path
  outside the project (absolute, `~` or `..`) or a variable asks
  `allow read outside the project?` like `read` does, in plan mode too.
  ([`44356c1`])

- DuckDuckGo and Brave searches ask for strict safe search. ([`d87d7ee`])

- A search engine that refuses or challenges a request is paused for two
  minutes, then ten minutes, then one hour on repeated refusals. A search
  that succeeds resets the ladder. The pause used to be one hour at once.
  ([`d87d7ee`])

- Web tool errors no longer carry transport detail. A failed connection,
  lookup, TLS handshake or timeout is reported in fixed words; the raw
  reason goes to the debug log only. ([`d87d7ee`])

- Web requests send the request headers a current Firefox sends, and search
  queries have runs of whitespace collapsed before they are sent. ([`d87d7ee`])

- A shell command made only of reading programs, such as `rg`, `grep`,
  `cat`, `sed -n`, `ls`, `wc`, `find` and `git log`, with no redirection,
  substitution, grouping or inline script, runs without asking under
  `permissions = "ask"`. Plan mode and subagents now offer `bash` and run
  only such commands; anything else is refused with an error, and the
  user is not asked. Plan mode also offers `job` to follow a command that
  outran its deadline. The check is a first-word allowlist that fails
  closed. ([`6814dd8`])

- A `bash` call needs a `description` that says in a few words what the
  command does. A call without one runs nothing and returns an error. The
  transcript shows the description in the accent colour after the tool
  name and a dim dot, with the command below it. ([`32d7a46`])

- `ask_user` questions and options are written in the third person, as in
  "Should the agent keep the old API?", instead of "I" or "you". The user
  picks an option, so first and second person were ambiguous. ([`b0b18cc`])

- A context checkpoint keeps the user's requests word for word, in a
  `User requests` section the model does not write, and carries them
  forward through later compactions. A `Run` line counts the compactions.
  The summary now separates verified work from unverified work and records
  failed attempts. ([`727b98a`])

- The system prompt tells the model to stop and report when the same
  approach has failed three times, when the work has grown well beyond the
  request, or when it is no longer sure of the path. ([`727b98a`])

- Unexpected cache miss warnings no longer call the miss a bug or link to
  the project's issue tracker. ([`84d0f35`])

- The preparing-tool-call spinner shows how many bytes of tool arguments
  have arrived. The count updates while the provider streams, without
  restarting the timers. ([`dbe434f`])

- Batch children are indented inside a dim left rail. The rail continues
  through blank lines and wrapped output, and the batch summary closes it.
  ([`a48cd71`])

- File editing tools create missing parent directories for new files. Patches
  accept repeated update headers for one file and `@@ literal line` anchors
  to narrow the search for matching context. ([`1d36c11`])

- Tool output, tool arguments and block quotes use a brighter grey and are
  easier to read. Reasoning, gutters, separators and timings keep the dim
  grey, so reasoning stays easy to tell apart from the reply. Emphasis and
  strikeout text no longer turn grey. ([`6ff44ee`])

- With no model set, arqan now uses `gpt-5.6-sol` for the OpenAI API and
  `claude-opus-5` for the Anthropic API, instead of `gpt-4o-mini` and
  `claude-sonnet-4-5`. ([`a99b29a`])

- The syntax highlighter binary is about 5 MB smaller: 8 MB instead of 13 MB.
  Highlighting takes up to about 10% longer. ([`9516d3c`])

### Removed

- The `grep` and `find` tools. The model reached for shell `grep` fourteen
  times for every call of the tool, and `find` was used no more than its
  shell namesake, so the two definitions cost tokens on every request for
  little use. Use `bash` with `rg`, `grep` or `find`; a read-only pipeline
  needs no approval. `read` stays: it pages, reads images, and asks before
  it leaves the project. ([`6814dd8`])

### Fixed

- Saved code gets syntax highlighting when the last session resumes at
  startup. Before, it stayed plain until the transcript was rebuilt.
  ([`0917297`])

- Patch previews and expansion windows highlight code in both patch formats.
  Each file uses its own language, including patches that change several files.
  ([`0917297`])

- Patches match whole lines, never a suffix inside another line. Context
  errors show the text near a known mismatch instead of the end of the file.
  ([`1d36c11`])

- A question from `ask_user` that wraps now reads in one colour. Its first
  row took the grey of the gutter, while the rows after it used the text
  colour. ([`2bfe54d`])

- Text copied with the mouse no longer carries the layout. The left margin
  and the prompt marker stay behind, rows the screen wrapped join back into
  one line, and the extra spaces of justified text are dropped. ([`14d73bc`])

- Deeply nested code no longer stalls the screen while it is highlighted.
  The highlighter gives up after 200 ms and shows the code plain. Before,
  such a block held the screen for about a second and counted as a failure.
  ([`3729795`])

- A language whose highlighter keeps failing loses its colours alone. Before,
  three failures in a row turned off highlighting for every language until
  restart. ([`3729795`])

- Todo items read in the text colour whatever their status. Before, some
  were drawn in the dim grey. ([`8d923ee`])

- `job` calls no longer show their raw JSON arguments. ([`fe94d53`])

- An `ask_user` question shows again when the transcript is redrawn, and
  long questions and answers are kept whole instead of cut short.
  ([`fe94d53`])

- A session lock file is removed when the session ends, on exit and on
  `/clear`. A lock file left behind by a killed process no longer marks
  its session as live elsewhere; it is removed when sessions are listed.
  ([`840cf20`])

- `--help` names every project config file that applies:
  `.arqan/config.toml` in the working directory or any directory above
  it, with the nearest one winning. ([`a99b29a`])

## [0.9.1] - 2026-09-24

### Added

- Press Tab on an `ask_user` option to choose it and add your own words.
  The model gets the option and, on the next line, your note. Esc while
  typing the note goes back to the options. ([`c8e2184`])

- Read PNG, JPEG, GIF and WebP files with `read` to send their image content
  to the model. Formats are detected from file contents, not extensions.
  Images use the attachment limits and session sidecars. `offset` and `limit`
  apply only to text. `images = off` and text-only subagents load no
  conversation images. ([`1b5a667`])

- Send images from MCP tool results to the model. Images use the same size
  and format checks as attachments and survive session replay. `images = off`
  blocks them, including images saved in a session. Anthropic receives images
  inside the tool result; OpenAI receives a follow-up user message naming the
  source calls. Each result carries at most four images. ([`5dc3e0f`])

- Use tools, resources and prompts from MCP servers. Set `mcp = on` and list
  stdio commands or streamable HTTP URLs in `mcp.json`. Servers connect before
  the first turn. Edits to `mcp.json` take effect on the next turn: a new
  server starts, an edited one restarts, and a removed one stops. Both the
  initialize and per-request protocol eras work, including HTTP sessions,
  JSON and SSE replies, bearer tokens from the environment or a key store,
  and session recovery. Remote tools use `<server>_<tool>`, and `mcp_read`
  lists or reads resources. `/mcp prompts` lists server prompts, and `/mcp
  prompt` loads one into the composer for review. ([`5dc3e0f`])

- Add `mcp` to turn MCP on and `mcp_timeout_ms` to bound how long a server has
  to answer. `/mcp` lists and manages servers. Project servers need approval
  tied to their full definition before they can start. MCP tools keep the
  usual tool disable, plan mode and per-call approval rules, and their results
  use the usual paging and spill path. ([`5dc3e0f`])

### Changed

- Say what the provider said when a request fails. A refusal used to show the
  status alone, so the reason had to be fetched by hand with `curl`. The
  transcript, the retry notice and the model list now carry the provider's
  message beside the status. The body is bounded, flattened to one line, and
  stripped of the key if the provider echoed it back. Telemetry keeps the
  status alone. ([`167d1a8`])

- Ask before `read`, `grep` or `find` touches a path outside the project. A
  link that leads out of the project counts as outside. Spill files and job
  logs the agent wrote stay readable without a prompt. "Yes and remember" or
  `permissions = free` stops the prompts. A subagent cannot ask, so it reads
  outside the project only when the session already allows it. ([`d000eee`])

- Pin MCP server approvals with SHA-256 instead of a 64-bit hash. Approvals
  saved in the old form no longer match, so approve project MCP servers
  again once. ([`d000eee`])

### Fixed

- Build the portable Linux archive from a pinned builder image. The image was
  rebuilt from the Alpine repositories on every release, so one package update
  changed the binary and the archive could not be checked by rebuilding it.
  ([`8d0d370`])

- Stop a project config from sending your API key to an address it chooses.
  A project `.arqan/config.toml` can no longer set `base_url` or `api`, or
  redefine a provider that a user or system config already defines. A
  provider that only the project defines gets no API key until you add it
  with `/provider`. If you used a project `base_url` for a shared proxy, add
  that proxy with `/provider`. ([`d000eee`])

- Ignore project config files, `mcp.json`, prompts and `AGENTS.md` files that
  another user owns, or that others can write, and say which one was skipped.
  Before, a file planted in a shared directory such as `/tmp` was trusted.
  ([`d000eee`])

- Refuse redirects on provider requests. The request fails and names the
  host it was sent to, so set `base_url` to the final address. Before, the
  key went along to the new host. ([`d000eee`])

- Finish `!cmd &` and `bash` calls when the shell exits, even if a background
  process still holds the output open. They used to wait for the background
  process, so `!sleep 30 &` hung until Ctrl-C. ([`d000eee`])

- Stop commands, helpers and MCP servers from inheriting the agent's open
  files, such as provider sockets and pipes to other children. ([`d000eee`])

## [0.8.0] - 2026-09-03

### Added

- Delegate an investigation with the `task` tool. It starts a subagent with
  its own conversation that can only read, search and fetch. It runs in the
  background while the parent keeps working. Poll it with `task(id=N)`, or
  add `wait_ms` to wait for the report, which names the model it ran on.
  ([`13b0d6b`])

- Add `subagents` to turn the `task` tool on and off, `subagent_model` to run
  the delegate on the small model, `subagent_tasks` to set how many tasks run
  at once, up to eight, and `subagent_slice_ms` to set the fallback slice.
  All four are rows of the settings screen. A project config file may not set
  `subagent_tasks`, so a repository cannot widen what a turn spends.
  ([`13b0d6b`])

- Watch a delegated task. It now has its own transcript, shown the same way
  the conversation is. Ctrl-O switches to it and back, and it names the model
  and provider the task runs on. It stays until the next task starts or the
  conversation is cleared. ([`7bb66a9`])

- Keep the description of a picked answer in the transcript. An `ask` result
  used to show the label alone; it now shows the detail offered with it.
  ([`c3b47af`])

- Send `prompt_cache_key` on every OpenAI request. An OpenAI-compatible
  endpoint routes a request by the prompt's prefix and this key, so a
  session's turns, and the next session in the same directory, land on the
  machine that already holds the prefix. The value is a hash; the path is not
  sent. A `reasoning_template` that sets the same field is now refused.
  ([`7716054`])

### Changed

- Name Ctrl-C in the hint shown while a turn runs. It read `esc to
  interrupt` and now reads `esc or ctrl-c to interrupt`. ([`01b69c2`])

### Fixed

- Let the transcript scroll while the search box is open. Page Up, Page Down
  and the wheel used to snap the view back to the current match. It now
  follows a match only when the search moves to it. ([`9f1ba8f`])

- Keep a `/model` row for the model the session is on, even when its provider
  does not list it, so Ctrl-F can pin a model entered by hand and Ctrl-E can
  reach its settings. ([`8ae12cf`])

- Check a custom reasoning template where it is typed. Ctrl-E used to store
  anything, so text that is not a JSON object failed the next turn instead of
  the dialog. ([`8ae12cf`])

- Keep the other reasoning list when the control changes. Ctrl-E offers named
  efforts, token budgets and a custom template; choosing one used to delete
  the lists of the others. Only `Off` clears them now. ([`8ae12cf`])

- Keep the ask for a step list out of the transcript. The ask is appended to
  a tool result for the model to read, so a shell result ended with it
  instead of with its exit line. ([`241fd8c`])

- Drop the search highlight when the box closes. Matches stayed painted after
  Escape until the query was cleared by hand. ([`9f1ba8f`])

- Keep the leading backslash when a rewind reloads a message. A message that
  starts with `/` or `!` is typed with a `\` in front so it is sent instead of
  run; the picker used to put it back without it. ([`0c2edb3`])

- Link the math library, so a build without link-time optimization and
  section garbage collection resolves the `ceil` call in the vendored HTML
  parser. `make asan` and `make test-asan` failed to link on some systems.
  ([`e598376`])

- Open a session read-only when another instance already has it live. Two
  runs used to append to the same file at once. The second one replays the
  transcript, says it is read-only, and refuses to send, so `/fork` is how to
  carry on in a copy. The picker marks such a session. ([`61d1498`])

- Stop leaving a note in place of an older call's arguments where the model
  reads it as an example. A `read`, `grep` or `find` call old enough to be
  dropped now leaves the conversation whole, with its result, as does a call
  the tool refused. `patch` and `write` keep their arguments. ([`143cc85`])

- Refuse a tool call built from the note left where an older call's arguments
  were dropped. A model that read the note as an example used to have the call
  run and fail with a missing argument. ([`cc33579`])

- Keep one result per tool call when a session was answered twice, which
  happens when a second run resumes a session the first is still writing.
  The provider used to refuse the whole conversation. ([`cc33579`])

- Redraw tables and rules when the terminal is resized. A table drawn for a
  wide window used to break apart once the window narrowed. The scrolled
  transcript also stays in place instead of sliding towards the end.
  ([`0429772`])

## [0.7.0] - 2026-08-25

### Added

- Track long work as a step list. The model keeps a checklist for a task of
  several steps: the transcript shows it, the status line counts what is
  left, and `/todo` prints it. The list is part of the conversation, so it
  survives a resumed session and a `/compact`. Turn it off with `-d todo`.
  ([`f46c4ca`])

- Publish signed apt, dnf and pacman repositories on GitHub Pages, so a
  release installs and upgrades with the system package manager. The landing
  page carries the install steps and the signing key. ([`a48577c`])

- Add `elide_at`, the share of the context window at which old tool output
  goes out as a note instead of in full. It defaults to 75 and must stay
  below `compact_at`. ([`403fec6`])

- Report a rebuilt prompt cache in the transcript, with what caused it and
  how much room it bought. A rebuild the session did not cause stops the
  turn; set `cache_guard` to `warn` to keep the report without the stop, or
  to `off` for neither. ([`403fec6`])

### Fixed

- Grant a `bash` or `job` wait that asks for longer than the deadline allows
  as the longest wait allowed, instead of refusing the call. ([`16e12b8`])

- Keep going when an OpenAI-compatible endpoint answers from an older
  request's cached prefix. The turn now says the cache is behind instead of
  stopping as if the session were at fault. ([`2da0497`])

- Refuse a malformed number in JSON instead of reading part of it. A tool
  argument written as `1.2.3` used to arrive as `1.2`. ([`6234220`])

- Keep wide table rows inside the table. A row longer than the line buffer,
  which non-Latin scripts reach quickly, closed the table early and printed
  the rest as raw pipes. ([`98e1ab8`])

### Changed

- With `resume_last` on, a directory left at the welcome screen by `/clear`
  is greeted again on the next start instead of reopening the cleared
  conversation. ([`c203546`])

- Elide old tool output far less often. The boundary now moves only under
  context pressure instead of every few rounds, so it stops throwing away the
  provider's cached prefix. ([`403fec6`])

- Keep prompt history per directory, so one project no longer recalls
  another's prompts. The old shared file is kept as `history.global`.
  ([`a8a3a8e`])

- Draw a rule between table rows when a cell wraps, so a row that spans
  several lines has a visible end. Tables whose rows fit on one line are
  unchanged. ([`98e1ab8`])

## [0.6.0] - 2026-08-21

### Added

- Add `resume_last` to reopen the newest session in the current directory. It
  is off by default. ([`da28f93`])

- Add `/restart` to restart the process and reload settings. ([`da28f93`])

- Add PNG, JPEG, GIF and WebP attachments with `/attach <path>`. A message can
  contain four images. Sessions preserve attachments. Images over 5 MB or
  8000 pixels per side are refused. ([`7c753bd`])

- Add clipboard image attachments with Ctrl-V or `/attach` without a path.
  ([`7c753bd`])

- Attach supported images selected from the `@` path picker. ([`7c753bd`])

- Add `images = off` to disable image tools and resumed attachments. Project
  configuration cannot enable images. ([`7c753bd`])

- Add manual and automatic context compaction. It summarizes older messages
  and preserves recent rounds. Settings control the mode, threshold and model.
  ([`a770655`])

### Changed

- Store session titles in the first JSONL record instead of separate files.
  ([`38e87f7`])

- Make `read` identify binary files instead of returning invalid text. Image
  results include the type, size and dimensions. ([`7c753bd`])

- Add syntax highlighting to tool blocks opened in a separate window.
  ([`a6777b3`])

### Fixed

- Keep the previous file when a `write` tool call cannot finish safely. A
  destination symlink is replaced instead of changing its target. ([`4a425a2`])

- Report failed session saves and retry messages that were not persisted.
  ([`47f24a6`])

- Improve tool errors for failed patches, invalid JSON, limits and file access.
  ([`7c55970`])

- Accept common patch envelopes, return current context after failed hunks and
  keep patch diagnostics valid UTF-8. ([`49b007e`])

- Make the advertised shell output limit match the accepted limit.
  ([`49b007e`])

- Retry syntax highlighting after a slow response instead of disabling it.
  ([`c83b9c2`])

- Exclude omitted older tool output from the context usage estimate.
  ([`a770655`])

- Preserve recent rounds when `/compact` uses a declared context window.
  ([`a770655`])

- Show an estimated context size immediately after resuming a session.
  ([`a770655`])

- Show the delete key when the session picker opens. ([`c83b9c2`])

- Preserve output received while a background job exits. ([`a186c42`])

## [0.5.0] - 2026-08-16

### Added

- Run long commands in the background. A `bash` command still going after two
  minutes keeps running as a job, and the new `job` tool waits for it, lists
  jobs, or stops one. `shell_timeout_ms` sets the two minutes; 0 waits for
  every command. Jobs end with the session. ([`6efb5bf`])

- Ship an Arch Linux package. The release now carries a
  `arqan-X.Y.Z-1-x86_64.pkg.tar.zst` next to the `.deb`, the `.rpm` and the
  portable archive, so Arch and its derivatives install with `pacman -U`
  and remove with `pacman -R`. It carries the same binaries as the `.rpm`,
  and a file manifest `pacman -Qkk` verifies. ([`3af8d2c`])

### Changed

- Start about 1.5 ms sooner. libcurl's dependency tree - OpenSSL, krb5,
  nghttp2, brotli, zstd and a dozen others - was loaded at exec, which cost
  some four times everything else the program did before its first frame, and
  a session that never asks a provider anything never needs it. It is now
  opened at the first request, and a machine without it is told so there
  rather than refusing to start. What must be installed is unchanged: every
  package names libcurl itself. ([`0c7a904`])

- Mark a user turn on every row. What the reader wrote was told from what the
  model answered by a background one shade off the transcript's, and a fenced
  code block inside a user turn dropped even that and took the same slab the
  model's code is painted with, so a message carrying code or a table read as
  a reply. A user turn now carries a rule down its left edge on every row it
  covers - code, tables and the padding around it included - and its panel
  runs unbroken, with a fence inside it shaded as part of the turn. The rule
  is a glyph, so the turn is still marked under `NO_COLOR`. ([`21b4801`])

- Show a command instead of summarising it. A tool call's header used to cut
  its command at a row's worth of bytes, which hid the tail of most pipelines
  and every quoted argument past it; it now shows what will run. A command
  longer than the new width still ends in an ellipsis, and the block offers a
  "show in full" row that expands it in one click, so nothing a call does is
  out of reach without turning verbose output on. Tool *output* is unchanged.
  ([`b3baa6d`])

- Lift the transcript for a notice. A one-line answer to a command that
  opens nothing - "copied the last response", "exported session to ..." -
  used to cover the newest transcript row for as long as it stayed up, which
  hid the end of the last reply. It now takes a row of its own, the way the
  activity spinner does. Pickers, the settings screen and the completion
  popup still cover the transcript instead of moving it. ([`abde625`])

- Paint every frame inside a synchronized update. Terminals that support
  DEC mode 2026 (kitty, WezTerm, Ghostty, foot, recent tmux) now hold the
  display until the frame is complete, so a repaint that leaves the process
  in several writes - a fast stream, a slow pipe, an ssh link - is shown
  whole rather than half drawn. Terminals without the mode ignore it.
  ([`44afdd2`])

### Fixed

- Stop reading ready with a message in hand. Pressing Enter emptied the
  composer one frame before the status left ready, so an accepted message
  spent that frame on screen under an idle status, looking like a message
  that had gone nowhere. The frame that takes the message now says so, and a
  form that stops to ask for a value reads ready while it waits, since
  waiting on the reader is not work. ([`0b6afa1`])

- Keep a wrapped command out of the justifier. With justified wrapping on, a
  command, file content or diff that ran past one row had the gaps of its
  wrapped rows widened like prose, which moved the columns of the code under
  it. Those rows now keep the spacing they were written with. ([`25131e2`])

- Keep a session through a power loss. Each save now reaches the disk before
  the call returns, instead of sitting in the page cache behind whatever the
  next tool does, and the directory entry of a new session file is persisted
  with it. A session cut off between a round asking for tools and running
  them now resumes: the calls nothing answered are answered as interrupted,
  which the provider accepts and the model can act on, and the answer is
  written back so the next resume finds the file whole. A line torn in half
  by the cut is also closed before the next append, which used to run onto
  its tail and cost the first message after it. ([`331950f`])

- Keep a command's password prompt off the screen. A command that wanted a
  human, `sudo` above all, opened the terminal behind the closed standard
  streams: its `[sudo] password for ...` was painted into the composer box
  and its read of the keyboard either raced the composer or stopped the
  command until Ctrl-C. Commands now run in a session of their own with no
  terminal to open, so `sudo` reports that it cannot ask for a password and
  exits, and the agent is told as much. Run `arqan` itself under `sudo` if
  that is what the work needs. ([`21a7cf1`])

- Stop a Ctrl-C from ending the next `!` command as well. Interrupting a
  local run left the interrupt pending, so the command after it reported
  itself interrupted without running. ([`21a7cf1`])

- Stop claiming a copy under tmux succeeded. tmux ships with `set-clipboard
  external`, which forbids an application inside it from setting the
  clipboard and answers nothing, so `/copy` and a drag-select reported
  "copied" for text that never left tmux. Both now name the option that
  carries it, and the README says what to set for the clipboard and for
  desktop notifications. ([`c283505`])

- Stop the `libcurl.so.4: no version information available` warning the rpm
  printed on every run. Debian versions libcurl's symbols and the rpm
  distributions do not, so the package's binaries, built on Debian 11, asked
  each rpm host for a `CURL_OPENSSL_4` that is not defined there. The rpm is
  now built on EL9 against its own family's libcurl and its dependencies are
  no longer filtered, so it declares what it actually needs: glibc 2.34 or
  newer. Hosts below that take the portable archive, which needs nothing.
  ([`2021585`])

## [0.4.0] - 2026-08-15

### Changed

- Ship the portable archive as one relocatable executable. `arqan` and
  `arqan-highlight` in `arqan-X.Y.Z-linux-x86_64.tar.gz` are now static-pie
  musl builds that borrow no shared library and name no interpreter, so the
  archive runs on a musl distribution, on a glibc older than the packages
  ask for, and in a container with no libcurl installed. The `.deb` and
  `.rpm` still link the distribution's libc and libcurl and are the better
  choice where they install. ([`6566f35`])

- Give a picker the room the terminal has. A modal list - the question the
  agent asks, `/model`, `/resume`, the settings screen - now grows to about
  two thirds of the body instead of the eight rows the composer's completion
  popup uses, and a question too long for one row wraps over as many as four
  rather than being cut. A page of answers is read at once where before every
  question past the third had to be scrolled through. ([`686df1a`])

- Name a session from its first response instead of at the end of the turn.
  A build that runs tools for minutes was unnamed until it finished, and one
  that was interrupted was never named at all. The naming now happens as soon
  as the turn's first response is whole, from the user's message alone when
  the model opened with tool calls, and a Ctrl-C during it stops the turn.
  ([`614b416`])

- Measure glyph widths from an owned Unicode table instead of the C library's
  `wcwidth`, and decode UTF-8 without consulting the locale. A transcript of
  CJK, emoji or combining marks now frames identically whatever the C library
  and its Unicode version are, and under `LC_ALL=C` as under a UTF-8 locale,
  where before every byte of a wide glyph took a column of its own.
  ([`54cd5f7`])

### Fixed

- Find the TLS trust store at run time. libcurl's CA location is chosen when
  libcurl is built, so a binary that runs somewhere else - a container, a
  relocated build - could fail every HTTPS request with a verification error.
  `CURL_CA_BUNDLE`, `SSL_CERT_FILE` and `SSL_CERT_DIR` are honoured first, a
  working built-in default is left alone, and otherwise the usual
  distribution locations are searched.
  A default is now taken as working only when every store it names exists,
  and a resolved store answers for both of libcurl's options rather than
  leaving the other at a build-time path: libcurl loads the bundle and the
  hashed directory into one trust store, so either one naming somewhere
  absent failed the handshake on its own. ([`54cd5f7`])

- Leave a reasoning small model room to answer when it names a session. The
  naming request was capped at a line's worth of tokens, which a model that
  thinks first spent entirely on reasoning, so the session was never named.
  ([`8b6777b`])

## [0.3.0] - 2026-08-14

### Added

- Answer an unattended `ask_user` question automatically: after
  `ask_timeout_ms` (three minutes by default) with no key pressed, the picker
  takes the option the model recommended and tells it nobody read the
  question, so a user who stepped away costs a wait rather than the
  provider's prompt cache. Any key restarts the wait, a question that
  recommends nothing waits as before, and `ask_timeout_ms = 0` waits forever.
  A project config file may not set it. ([`73fa08d`])
- Name a saved session: set or edit the name with `/title`, see it in
  `/resume`, and let a configured small model name a session after its first
  turn. ([`0d187c3`])
- Pick the small model with `Ctrl-S` in `/model`, including one served by
  another provider: the choice is one model at one endpoint, and errands such
  as naming a session are sent there with that provider's key while the
  conversation stays where it is. Turn automatic session naming off with the
  `Name sessions` setting. ([`e98fc9a`])
- Offer every configured provider's models in one `/model` list. An entry is a
  model at a provider, named `<model> @ <provider>` when more than one
  provider serves the list, so one id offered by several endpoints stays
  several rows and can be searched for by provider name. Each open asks every
  provider for its models; one that cannot answer is named with the reason,
  and the models pinned on it are still offered. ([`e98fc9a`])

### Changed

- Make a provider a connection and nothing else. `/provider` adds, edits and
  removes endpoints and no longer switches between them, and `/model` is the
  one place a model is chosen: picking one selects the connection that serves
  it, with its URL, API and key. The choice is remembered as a `provider` and
  `model` pair in the state file, so a `model` line under a
  `[providers.<name>]` section is now only a default for a run that has chosen
  none, and pinned models are pinned per provider. ([`e98fc9a`])
- Keep the block a modal screen asks about on screen: the question of
  `ask_user`, a submitted plan, and the call awaiting approval lift the
  transcript out from under their options instead of being covered by them.
  Every other overlay still leaves the transcript where it was. ([`aac2dee`])
- Answer a click on a folded tool block mid-turn with a separate centered,
  scrollable and selectable window containing the complete block text,
  instead of deferring the fold until the turn ends. ([`6ac01f4`])

### Fixed

- Stop `/model` from writing a raw transport error into the transcript when a
  provider is unreachable. The listing failure is reported once, with the
  reason, in the line that names the providers the list is missing.
  ([`a79c5c2`])
- Stop the model picker from reading past the command table when a picked
  entry sits beyond it. ([`946fa99`])

## [0.2.0] - 2026-08-14

### Added

- Add native Debian/Ubuntu and RPM Linux release packages. ([`e44b0ca`])
- Let Build mode agents use `ask_user` to resolve a decision and continue the
  same turn. ([`44b4173`])
- Let users configure context windows and reasoning controls for exact
  provider/model pairs, without a built-in provider or model registry.
  ([`b700a1e`])

### Changed

- Make the portable Linux archive installer-free and replace its sidecar
  checksum with one manifest covering the archive and native packages.
  ([`e44b0ca`])
- Abbreviate context token counts in the status line with compact `k` and `M`
  units, matching the context window. ([`abdcee2`])
- Keep provider setup focused on transport and credentials; configure model
  capabilities from the model picker's visible key actions instead.
  ([`b700a1e`])
- Stop inferring context windows from non-standard model-listing fields.
  ([`b700a1e`])

### Fixed

- Keep `ask_user` questions visible above tall or multiline option lists.
  ([`8a0f493`])
- Wrap picker values as well as their descriptions, and keep section
  separators out of keyboard selection. ([`0515ece`])

## [0.1.0] - 2026-08-13

### Added

- Initial public release.
- Interactive terminal agent for OpenAI-compatible and Anthropic APIs.
- Streaming responses with built-in file, search, shell, patch, and web tools.
- Local configuration, credentials, conversation history, and sessions.
- Syntax highlighting through the bundled `arqan-highlight` executable.
- Portable Linux x86_64 archive, installer, checksum, and draft release
  automation.

[Unreleased]: https://github.com/bissakov/arqan/compare/v0.13.0...HEAD
[0.13.0]: https://github.com/bissakov/arqan/compare/v0.12.0...v0.13.0
[0.12.0]: https://github.com/bissakov/arqan/compare/v0.11.0...v0.12.0
[0.11.0]: https://github.com/bissakov/arqan/compare/v0.10.0...v0.11.0
[0.10.0]: https://github.com/bissakov/arqan/compare/v0.9.1...v0.10.0
[0.9.1]: https://github.com/bissakov/arqan/compare/v0.8.0...v0.9.1
[0.8.0]: https://github.com/bissakov/arqan/compare/v0.7.0...v0.8.0
[0.7.0]: https://github.com/bissakov/arqan/compare/v0.6.0...v0.7.0
[0.6.0]: https://github.com/bissakov/arqan/compare/v0.5.0...v0.6.0
[0.5.0]: https://github.com/bissakov/arqan/compare/v0.4.0...v0.5.0
[0.4.0]: https://github.com/bissakov/arqan/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/bissakov/arqan/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/bissakov/arqan/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/bissakov/arqan/releases/tag/v0.1.0

[`be37f74`]: https://github.com/bissakov/arqan/commit/be37f7428e6492a51a3b1ac97a81b4b5313b3335
[`e6b7e4e`]: https://github.com/bissakov/arqan/commit/e6b7e4e900795ec0ed4ea15d276292bf021cc1d1
[`05f8249`]: https://github.com/bissakov/arqan/commit/05f8249240667fcde9811b83e1d7593c0941fdb7
[`0628f36`]: https://github.com/bissakov/arqan/commit/0628f367700f728263bfc6bb01a584b90cb3f5a8
[`b513812`]: https://github.com/bissakov/arqan/commit/b5138122258bee634c8e8e88078b79f9c7cf64ea
[`b62d517`]: https://github.com/bissakov/arqan/commit/b62d517ceeba0373bb846132aa173d3f7d0640c9
[`e8cccd1`]: https://github.com/bissakov/arqan/commit/e8cccd19f78659cf185f8e551a6eb53e53d6696b
[`330eca3`]: https://github.com/bissakov/arqan/commit/330eca30261aa3fd2f01ddfab7dc8433667fc884
[`229d8bd`]: https://github.com/bissakov/arqan/commit/229d8bd1a3a652532da415dd69efb5dda2bfce01
[`b2c40f8`]: https://github.com/bissakov/arqan/commit/b2c40f839d2f7804eb34153d179f85f310ba0b84
[`aad6022`]: https://github.com/bissakov/arqan/commit/aad60220150b4912bf615055eccd66d937428ae7
[`8778376`]: https://github.com/bissakov/arqan/commit/8778376a117a2b4a835939cf8bf8c5a9927bbb7e
[`e59ac9b`]: https://github.com/bissakov/arqan/commit/e59ac9b547831d0767f87b948bbe21038fb39040
[`530738d`]: https://github.com/bissakov/arqan/commit/530738ddb64e37205fd76dcf6783298710c029ab
[`c9a588a`]: https://github.com/bissakov/arqan/commit/c9a588a70eda7377f7c7d42c1c515feb68774d52
[`c37ea7a`]: https://github.com/bissakov/arqan/commit/c37ea7ae123f33e6b2c900b3b1945a7c62201eee
[`91a6f0a`]: https://github.com/bissakov/arqan/commit/91a6f0a3e243d17fcc53eeab7f4d4065c9635770
[`5c3931d`]: https://github.com/bissakov/arqan/commit/5c3931d2319d4357b710432a1bee745b3dd60a7d
[`f594ac0`]: https://github.com/bissakov/arqan/commit/f594ac08d6d7fcd0bd413c440b36d606d0c2e28d
[`ab7f8b3`]: https://github.com/bissakov/arqan/commit/ab7f8b38d282cc7ae47daee06b8f34802edfcb75
[`3ad20ec`]: https://github.com/bissakov/arqan/commit/3ad20ecb8d677d6808e8b4d3602c13623965e8a3
[`98c179a`]: https://github.com/bissakov/arqan/commit/98c179a3f1e43836e4bba3672f6465dc8b353e4c
[`b01e5de`]: https://github.com/bissakov/arqan/commit/b01e5de4a9816376e8d82a01bea0690b61e2debf
[`88a0b07`]: https://github.com/bissakov/arqan/commit/88a0b075dec28a0394db115fe5f812ab2a3bde83
[`a05eb5c`]: https://github.com/bissakov/arqan/commit/a05eb5c6533aa087ec633347f0233900316eba21
[`223f9d2`]: https://github.com/bissakov/arqan/commit/223f9d2ba46de4fb579c3fc0f66cd1bcedaea0c1
[`79b60e4`]: https://github.com/bissakov/arqan/commit/79b60e4a48860fc7ce4e1260be617a6ec646923f
[`7dba666`]: https://github.com/bissakov/arqan/commit/7dba6664b6792bcd94dca681fc5a66fa423ec01d
[`50d8fa7`]: https://github.com/bissakov/arqan/commit/50d8fa714d0455e4a21cb7e7f77b64d024dbd3af
[`79c9f62`]: https://github.com/bissakov/arqan/commit/79c9f628a4537693a1493bf6d34886d745adc07c
[`ff4563d`]: https://github.com/bissakov/arqan/commit/ff4563d6e9071c9437c76ebe135909f1bb43d5e1
[`056f0bd`]: https://github.com/bissakov/arqan/commit/056f0bd1033ed06b0440f8d9b925f6baf2f97cf3
[`004da07`]: https://github.com/bissakov/arqan/commit/004da075bca0f5213965dc334f86f5d9acd1f7a7
[`289d62c`]: https://github.com/bissakov/arqan/commit/289d62c7fe708a3aa4765799be0f8b09da9e35e3
[`e9a154a`]: https://github.com/bissakov/arqan/commit/e9a154a666ff7eb54865e124e6a213ca76ab02ff
[`d22fb90`]: https://github.com/bissakov/arqan/commit/d22fb90febdc653647d48d02e0b2bc0cc90cce96
[`dc976db`]: https://github.com/bissakov/arqan/commit/dc976dbf69b8b4a1dcd8863c63c6b2cbf264ac5a
[`79f8820`]: https://github.com/bissakov/arqan/commit/79f88202a95b8e826d8f67b8bb9f680123d5f182
[`897c776`]: https://github.com/bissakov/arqan/commit/897c776e676ee24b78f533da8f85ccf98dbb7fb9
[`518c32f`]: https://github.com/bissakov/arqan/commit/518c32ffcb71000e01e45f71c800a7be6e9e8d9b
[`2dac546`]: https://github.com/bissakov/arqan/commit/2dac546349fed48b0fc5b266657f7b3fd2464628
[`806c836`]: https://github.com/bissakov/arqan/commit/806c836bebafc1dbc8156b7f533cad98d552e87d
[`809a775`]: https://github.com/bissakov/arqan/commit/809a775a832a7a4c54d22364925a8c7d8adc23f4
[`5d59627`]: https://github.com/bissakov/arqan/commit/5d59627d82ebdf52147e6b6ac2c31aaa756bca27
[`60daef5`]: https://github.com/bissakov/arqan/commit/60daef5c1ea7a36871efda23e2054a11f0944646
[`18fdf59`]: https://github.com/bissakov/arqan/commit/18fdf59177432a344752bef50df1a338e6450b97
[`a004349`]: https://github.com/bissakov/arqan/commit/a0043492682c98666040729d4edc787f1c9d38de
[`8f896e7`]: https://github.com/bissakov/arqan/commit/8f896e76847fcb6fab3e3bf716d90c2fab8090f5
[`f30e299`]: https://github.com/bissakov/arqan/commit/f30e2998679f07559ffb5854ebdfbdb221ced59f
[`ae49fcb`]: https://github.com/bissakov/arqan/commit/ae49fcbdda4e73b37a27c85b7421b0e325b225d8
[`5d87e91`]: https://github.com/bissakov/arqan/commit/5d87e91188175710cf1f30f17157e9d396007eae
[`3fd3fac`]: https://github.com/bissakov/arqan/commit/3fd3fac3a8cd1d2278fa571880723363cb51e745
[`0ce81a5`]: https://github.com/bissakov/arqan/commit/0ce81a5b30cb26549da47d26deaec99eea600dfc
[`765512d`]: https://github.com/bissakov/arqan/commit/765512d777efce97b573d1eece52451dc6e2dc35
[`769b0b7`]: https://github.com/bissakov/arqan/commit/769b0b720ff23bea8ce2c2d06d8b214351b4090e
[`e11c847`]: https://github.com/bissakov/arqan/commit/e11c84748fe6ad33b7abb9c61284229600d7ad40
[`750047b`]: https://github.com/bissakov/arqan/commit/750047b9272f3dd9cfad382a0e3f604ea35aa915
[`44356c1`]: https://github.com/bissakov/arqan/commit/44356c1166bf7f64903f12d2ab89483dd3871c00
[`1d36c11`]: https://github.com/bissakov/arqan/commit/1d36c1144a49d152993d3cba0d90c005638d117d
[`8ea58b0`]: https://github.com/bissakov/arqan/commit/8ea58b0e512b4e2d7a3ef35d254e3646112a4de0
[`781516a`]: https://github.com/bissakov/arqan/commit/781516a71de7e2cecadc655f1876d12c39686aaf
[`150cb1e`]: https://github.com/bissakov/arqan/commit/150cb1e78e70c24812611c9e9b50b891ae038697
[`3b3e294`]: https://github.com/bissakov/arqan/commit/3b3e29499dca7b238389d94619a8fbdad631c48e
[`727b98a`]: https://github.com/bissakov/arqan/commit/727b98aad390d61c98d1ddc85bd2a630c535a4db
[`d87d7ee`]: https://github.com/bissakov/arqan/commit/d87d7ee6b876921efa907adfe3b1fdde146c42a9
[`6814dd8`]: https://github.com/bissakov/arqan/commit/6814dd85272adde3866d0048ab920000a0fb3a33
[`32d7a46`]: https://github.com/bissakov/arqan/commit/32d7a4681e06d547fc39af317cbc98525bd340a4
[`b0b18cc`]: https://github.com/bissakov/arqan/commit/b0b18cc325301a937dd23a0ef6e66f23fb1e6c1c
[`84d0f35`]: https://github.com/bissakov/arqan/commit/84d0f3579b4743f788a4eefdf07ab9e409d05418
[`dbe434f`]: https://github.com/bissakov/arqan/commit/dbe434f0df3b56f68fb33e1378501149d7cc5439
[`a48cd71`]: https://github.com/bissakov/arqan/commit/a48cd71306373b647f551436c60c64af587ab185
[`6ff44ee`]: https://github.com/bissakov/arqan/commit/6ff44eef5bd71b92411161eea87c1662f2783e77
[`a99b29a`]: https://github.com/bissakov/arqan/commit/a99b29a8236621222827ae46e76f0af58d76e5de
[`9516d3c`]: https://github.com/bissakov/arqan/commit/9516d3c1022d8c7cb10f05cb720e87e89363ed85
[`0917297`]: https://github.com/bissakov/arqan/commit/09172972c8c70b286775e66610466758172f0027
[`2bfe54d`]: https://github.com/bissakov/arqan/commit/2bfe54d3eda4022d4707de87020c8ce2f6b97488
[`14d73bc`]: https://github.com/bissakov/arqan/commit/14d73bcfdceeed171cf35fb46f447d811fa0366e
[`3729795`]: https://github.com/bissakov/arqan/commit/3729795441e9480289b4fad1441505e777d7b824
[`8d923ee`]: https://github.com/bissakov/arqan/commit/8d923eed5070d1747eb5bc39cd151c5ccad8581c
[`fe94d53`]: https://github.com/bissakov/arqan/commit/fe94d53ac2c74529fd999c0a8633d7959ce95012
[`840cf20`]: https://github.com/bissakov/arqan/commit/840cf2048cf7e8c55b6c311ee621641fdeede6ac
[`c8e2184`]: https://github.com/bissakov/arqan/commit/c8e21848d9ac96ba3c5789b5f32829d96a177667
[`1b5a667`]: https://github.com/bissakov/arqan/commit/1b5a66778c895a3d1999fc67b876e02a938634ac
[`5dc3e0f`]: https://github.com/bissakov/arqan/commit/5dc3e0fc5016089544cd14e4e021da7aa5db032d
[`167d1a8`]: https://github.com/bissakov/arqan/commit/167d1a814d81cd2e8126e729039555fa24d46087
[`d000eee`]: https://github.com/bissakov/arqan/commit/d000eeee87ac729abab97f0e92152b6f14cffd43
[`8d0d370`]: https://github.com/bissakov/arqan/commit/8d0d370854d0cafc8a138a322b842eda9d51e4f2
[`13b0d6b`]: https://github.com/bissakov/arqan/commit/13b0d6bfd60d97bb318cecddf1dffef0a7fefc07
[`7bb66a9`]: https://github.com/bissakov/arqan/commit/7bb66a97ad127ef20ea341577a91c7996bcdd416
[`c3b47af`]: https://github.com/bissakov/arqan/commit/c3b47af1ea783fd5e2baae425f7d2b065b4c120b
[`7716054`]: https://github.com/bissakov/arqan/commit/7716054a385c7d820ba1486c987373af585b2d73
[`01b69c2`]: https://github.com/bissakov/arqan/commit/01b69c2634a2c2eeb3efd6541e85e6e9976596fe
[`9f1ba8f`]: https://github.com/bissakov/arqan/commit/9f1ba8ffaa0f2964030353f6f193cc7b0cb208ed
[`8ae12cf`]: https://github.com/bissakov/arqan/commit/8ae12cfce18ebf8d0323dcc9c6e8b4f04d1dae9b
[`241fd8c`]: https://github.com/bissakov/arqan/commit/241fd8c61754ab823564756d51cfe2fc6375d44e
[`0c2edb3`]: https://github.com/bissakov/arqan/commit/0c2edb30218e56d0bbc241fa03461d2d3e6ce708
[`e598376`]: https://github.com/bissakov/arqan/commit/e5983761f5e80eba4bcdab2339f384bf25ff7371
[`61d1498`]: https://github.com/bissakov/arqan/commit/61d1498f32cfa9d14e0e37270f4054050d89b3fc
[`143cc85`]: https://github.com/bissakov/arqan/commit/143cc85f367d21bbd96d212c2fe91b34febb5d52
[`cc33579`]: https://github.com/bissakov/arqan/commit/cc33579d75d08ecfd88cbbe77ce1edd56b2e418b
[`0429772`]: https://github.com/bissakov/arqan/commit/042977259a6079bff96add074666b4c2c7ecde54
[`f46c4ca`]: https://github.com/bissakov/arqan/commit/f46c4ca47365d0c4dbb1e01af0b170ca9bfb2c39
[`a48577c`]: https://github.com/bissakov/arqan/commit/a48577c779726db76ccdf9989df95473eea0f3dd
[`403fec6`]: https://github.com/bissakov/arqan/commit/403fec613497120afa8423faacc22a97856e180e
[`16e12b8`]: https://github.com/bissakov/arqan/commit/16e12b86324b52d0cdee5589b8fad52761fb3f80
[`2da0497`]: https://github.com/bissakov/arqan/commit/2da0497296a25187fdbf5a32de30cc1dd7649930
[`6234220`]: https://github.com/bissakov/arqan/commit/623422017dbc0cab9cf280d15d1e8daad0666700
[`98e1ab8`]: https://github.com/bissakov/arqan/commit/98e1ab867fbd13198093f56d5864c5b5a3c627b5
[`c203546`]: https://github.com/bissakov/arqan/commit/c2035468fd878b5a0015b767f1561c0d9235ff7e
[`a8a3a8e`]: https://github.com/bissakov/arqan/commit/a8a3a8ee4555b2fc8914139be510558dd9967e29
[`da28f93`]: https://github.com/bissakov/arqan/commit/da28f9386de009c4327772815dc7058499d52304
[`7c753bd`]: https://github.com/bissakov/arqan/commit/7c753bdc35cf19af3d93ffddb21cc330901909d6
[`a770655`]: https://github.com/bissakov/arqan/commit/a770655380d68cb56fe994b4c9af757dca1ce511
[`38e87f7`]: https://github.com/bissakov/arqan/commit/38e87f742998210bf778e12ccca75b959084a305
[`a6777b3`]: https://github.com/bissakov/arqan/commit/a6777b3ff277427de140a913ab00010b74aac1f5
[`4a425a2`]: https://github.com/bissakov/arqan/commit/4a425a23804e668662a8d1c983f9f40ce647b0a6
[`47f24a6`]: https://github.com/bissakov/arqan/commit/47f24a68f77149c28b1d1344fa5be5726a5c4a4c
[`7c55970`]: https://github.com/bissakov/arqan/commit/7c55970a96fd013d1ce74b11fcf4fcadef88b814
[`49b007e`]: https://github.com/bissakov/arqan/commit/49b007eaf2a0f2e9f32eeac6e5b59ce7afde9acc
[`c83b9c2`]: https://github.com/bissakov/arqan/commit/c83b9c271832c1e2b67113a6bd3b9a157ba05f02
[`a186c42`]: https://github.com/bissakov/arqan/commit/a186c426f05a2b9acb16cf1ed38de047c2f5cd44
[`6efb5bf`]: https://github.com/bissakov/arqan/commit/6efb5bf697325810417ca7e0a0f8c7200e53cbef
[`3af8d2c`]: https://github.com/bissakov/arqan/commit/3af8d2c7e512f266f87ca341f514e88373ccb32e
[`0c7a904`]: https://github.com/bissakov/arqan/commit/0c7a9042fb2af783b05a20ba2ed5c5a049b36f80
[`21b4801`]: https://github.com/bissakov/arqan/commit/21b48017f3cab4b10751ecb8d7517e1901978b5c
[`b3baa6d`]: https://github.com/bissakov/arqan/commit/b3baa6dc7775dedfd2bca82de3c995d476266d55
[`abde625`]: https://github.com/bissakov/arqan/commit/abde62581ee3607af3a75f471159b3e0dc6807eb
[`44afdd2`]: https://github.com/bissakov/arqan/commit/44afdd2f3eab6b2635986807bf9a4b8b703e3d29
[`0b6afa1`]: https://github.com/bissakov/arqan/commit/0b6afa182b420c95c44d08186e1c8a3855e1160c
[`25131e2`]: https://github.com/bissakov/arqan/commit/25131e29c9429a15e60e1ed2a74cc1d9a230fba0
[`331950f`]: https://github.com/bissakov/arqan/commit/331950f3e506f4763701cc3e1cae0abb787b3469
[`21a7cf1`]: https://github.com/bissakov/arqan/commit/21a7cf14e62e8fc030b1960f3dbb21776439139e
[`c283505`]: https://github.com/bissakov/arqan/commit/c28350532070cd8d268bba1f0f13722f585b3958
[`2021585`]: https://github.com/bissakov/arqan/commit/202158580abd54ad75e6ad0a287c9336c688bb4d
[`6566f35`]: https://github.com/bissakov/arqan/commit/6566f35f11a17baf50ded550c68ec1a684852ae4
[`686df1a`]: https://github.com/bissakov/arqan/commit/686df1ab7cdc072c8fd229b66d30f46f80b6110b
[`614b416`]: https://github.com/bissakov/arqan/commit/614b41641aa115e89fb2dd47f0804798584fba72
[`54cd5f7`]: https://github.com/bissakov/arqan/commit/54cd5f78c07c91520b6293a9d97b4d03c8d84f5b
[`8b6777b`]: https://github.com/bissakov/arqan/commit/8b6777b4ccb4bfa30451adc908edebc241e2641d
[`73fa08d`]: https://github.com/bissakov/arqan/commit/73fa08d9b39c18378ccfef3af0617390a26636f6
[`0d187c3`]: https://github.com/bissakov/arqan/commit/0d187c32dc098d11f6b7c13f55c8e6053691ed3a
[`e98fc9a`]: https://github.com/bissakov/arqan/commit/e98fc9a60dca8eca563f4579cb32d59ef038a637
[`aac2dee`]: https://github.com/bissakov/arqan/commit/aac2deefbe4e18b5104cfffd02c2722ee2b372bb
[`6ac01f4`]: https://github.com/bissakov/arqan/commit/6ac01f4ead97e861365149a2f09e7feeb2294e78
[`a79c5c2`]: https://github.com/bissakov/arqan/commit/a79c5c23f37ae38a24e3cbc0fdef467fac8323cf
[`946fa99`]: https://github.com/bissakov/arqan/commit/946fa99a0bc75301ea3835e95ff6f9af7a749f73
[`e44b0ca`]: https://github.com/bissakov/arqan/commit/e44b0ca3628069c32acfbd0e2cd337f42f514add
[`44b4173`]: https://github.com/bissakov/arqan/commit/44b41738e25ed038807474616ea5f89a70c75302
[`b700a1e`]: https://github.com/bissakov/arqan/commit/b700a1ec55cea080448f96ccfefef3ef35326748
[`abdcee2`]: https://github.com/bissakov/arqan/commit/abdcee22870239b1bcaeafff6598cd05af8c1d91
[`8a0f493`]: https://github.com/bissakov/arqan/commit/8a0f493c2b84cc765eb12cc1bf2a58f7613e624d
[`0515ece`]: https://github.com/bissakov/arqan/commit/0515ece970c025a303b868d75dd3941b649ce158
