# Releasing

The commands assume a POSIX shell in the repository root, the GitHub CLI
(`gh`) signed in with push rights, and these two variables:

```sh
V=0.14.0      # the version being released, without the v
PREV=0.13.0   # the newest released version
```

## Automation

| Workflow | Runs on | Does |
| --- | --- | --- |
| `test.yml` | pull request | `suite`: format, globals, unit and end-to-end tests |
| `bench.yml` | pull request | `guard`: CPU and memory against the base commit |
| `release-build.yml` | pull request | `release / packages`: the full Linux release build, without uploading |
| `release-linux.yml` | tag `v*` pushed | refuses a tag other than `v` plus `AGENT_VERSION`, builds, creates a draft release |
| `publish-repos.yml` | release published | rebuilds the signed apt, dnf and pacman repositories on GitHub Pages from the ten newest releases |

The three pull request checks are required to merge.

`release-build.yml` and `release-linux.yml` both call `release-jobs.yml`, which
runs `scripts/release-linux.sh` in stages: `debian`, `el9` and `musl` in
parallel, then `package`. So the pull request builds exactly what the tag will
build, and a broken package fails before anything is tagged.

## 1. Choose the version

Follow Semantic Versioning, except that before 1.0 a breaking or substantial
release bumps the minor version (`0.13.0` to `0.14.0`). A release of only
fixes bumps the patch version (`0.9.0` to `0.9.1`).

A breaking change is anything a user has to act on: a renamed setting, tool or
command, a changed default, or a removed feature. Its changelog entry must say
what to do about it.

## 2. Prepare `main`

```sh
git switch main
git pull --ff-only origin main
git status --short   # must print nothing
```

### Check the changelog is complete

List what was merged since the last release and compare it with the
`Unreleased` section:

```sh
git log --oneline "v$PREV..HEAD"
```

Every user-visible change needs an entry under `Added`, `Changed`, `Fixed`,
`Removed` or `Security`. Refactors, tests, CI and formatting do not. Neither do
changes that cancel each other out within the release, or a fix to a feature
that has not been released yet.

If an entry is missing, add it in its own pull request and merge it before
going on. Do not add it in the release commit: `scripts/changelog-links.py`
links an entry to the commit that added its first line, and the release
branch commit gets a new hash when it is squash-merged, so the link would
point at nothing.

### Optional: check for drift

Each pull request is measured against its base commit, so many small costs can
add up unnoticed. `drift.yml` measures `main` against the newest tag with
tighter tolerances (1.25x CPU, 1.1x memory). It runs every Monday; to run it
now:

```sh
gh workflow run drift.yml
gh run watch "$(gh run list --workflow drift.yml --limit 1 --json databaseId -q '.[0].databaseId')"
```

If it fails, decide whether the cost is worth releasing before you go on.

## 3. Make the release commit

```sh
git switch -c "release/v$V"
```

### Version

In `src/agent.h`, change the one line:

```c
#define AGENT_VERSION "X.Y.Z"
```

Nothing else holds the version.

### Changelog

In `CHANGELOG.md`:

1. Add a dated heading under `## [Unreleased]`, and leave `Unreleased` in
   place with nothing under it:

   ```markdown
   ## [Unreleased]

   ## [X.Y.Z] - YYYY-MM-DD

   ### Added
   ```

   Use today's date: `date +%F`.

2. At the bottom, point `Unreleased` at the new tag and add a line for the
   release:

   ```markdown
   [Unreleased]: https://github.com/bissakov/arqan/compare/vX.Y.Z...HEAD
   [X.Y.Z]: https://github.com/bissakov/arqan/compare/vPREV...vX.Y.Z
   ```

3. Link the entries to their commits:

   ```sh
   python3 scripts/changelog-links.py
   python3 scripts/changelog-links.py --check   # must print nothing
   ```

   The script appends `` ([`abc1234`]) `` to each entry and adds the link
   targets at the bottom of the file. An entry that is not committed yet is
   reported and left bare.

4. Check the links. The script matches an entry by its first line, so a
   commit that only reworded the changelog can claim an entry. This lists
   any linked commit that changed nothing but `CHANGELOG.md`:

   ```sh
   awk -v v="$V" 'index($0, "## [" v "]") == 1 { on = 1; next }
                  on && /^## \[/ { exit } on' CHANGELOG.md |
     grep -o '\[`[0-9a-f]\{7,40\}`\]' | tr -d '[]`' | sort -u |
     while read -r h; do
       git show --format= --name-only "$h" | grep -qv '^CHANGELOG.md$' ||
         echo "$h changes only CHANGELOG.md"
     done
   ```

   For each hash it prints, find the commit that made the change
   (`git log --oneline "v$PREV..HEAD"`), and replace the hash in the entry and
   in its link target at the bottom of the file by hand. Also skim a few
   entries against `git show --stat <hash>` to see that they fit.

### Golden files

The banner in the end-to-end golden files shows the version, so refresh them:

```sh
make test-update EXTRA_CFLAGS=-Werror
```

Then make sure the only change is the version:

```sh
git diff -U0 -- tests/golden | grep '^[-+][^-+]' | sort | uniq -c
```

It should print only the banner line, once with the old version and once with
the new one. Anything else is a real failure that `--update` just wrote over:
restore the files with `git checkout -- tests/golden`, fix the cause in a
separate pull request, and start again.

### Local checks

```sh
make check-format
make check-globals
make test-unit EXTRA_CFLAGS=-Werror
make test EXTRA_CFLAGS=-Werror
```

`make release-linux` runs the whole release build locally in Docker. It is
optional, because the pull request runs the same stages.

### Commit

```sh
git add CHANGELOG.md src/agent.h tests/golden
git commit -m "(chore): release $V"
```

## 4. Open and merge the pull request

```sh
git push -u origin "release/v$V"
gh pr create --base main --title "(chore): release $V" \
  --body "Bump AGENT_VERSION to $V, move the Unreleased changelog entries under $V with commit links, and refresh the golden files."
gh pr checks --watch --required --interval 30
```

The branch must be up to date with `main`. If something merged into `main` in
the meantime, update the branch. If that merge added a changelog entry, move it
under the new heading and run `scripts/changelog-links.py` again.

If a check fails, fix the cause in its own pull request, merge it, and update
the release branch. Do not fix code in the release commit.

When the checks pass, squash-merge:

```sh
N=$(gh pr view --json number -q .number)
gh pr merge "$N" --squash --subject "(chore): release $V (#$N)" --body ""
```

## 5. Tag the merged commit

The squash merge creates a new commit on `main`. Tag that one, never the
commit on the release branch:

```sh
git switch main
git pull --ff-only origin main
git log --oneline -1   # must be "(chore): release X.Y.Z (#N)"
grep -n 'define AGENT_VERSION' src/agent.h
git tag -a "v$V" -m "arqan $V" HEAD
git push origin "v$V"
```

A pushed tag is published: never move or reuse it. If it is wrong, release
the next patch version.

## 6. Wait for the draft release

Pushing the tag starts `Linux release`. It takes about five minutes.

```sh
gh run watch --exit-status \
  "$(gh run list --workflow release-linux.yml --limit 1 --json databaseId -q '.[0].databaseId')"
gh release view "v$V" --json isDraft,assets \
  -q '"draft=" + (.isDraft|tostring) + " " + ([.assets[].name]|join(" "))'
```

It should report `draft=true` and five files: the `.tar.gz`, `.deb`, `.rpm`
and `.pkg.tar.zst` packages and `SHA256SUMS`. If a job failed for a reason
outside the code, such as a network error pulling an image, rerun it with
`gh run rerun <run-id> --failed`. The draft step updates an existing draft, so
a rerun is safe. If the tag check failed, see step 5.

## 7. Replace the release notes

The draft workflow sets `generate_release_notes: true`, so the draft starts
with GitHub's list of merged pull requests. Replace it with the changelog
section, followed by its link targets and a link to the full comparison:

```sh
notes="/tmp/arqan-$V-notes.md"
awk -v v="$V" 'index($0, "## [" v "]") == 1 { on = 1; next }
               on && /^## \[/ { exit } on' CHANGELOG.md |
  sed '/./,$!d' > "$notes"
grep -o '\[`[0-9a-f]\{7,40\}`\]' "$notes" | awk '!seen[$0]++' |
  while read -r ref; do grep -F -m1 "$ref: " CHANGELOG.md; done >> "$notes"
printf '\n**Full Changelog**: https://github.com/bissakov/arqan/compare/v%s...v%s\n' \
  "$PREV" "$V" >> "$notes"
gh release edit "v$V" --notes-file "$notes" --draft=true
```

## 8. Check the packages

Download the files from the draft and check them against `SHA256SUMS`:

```sh
d=$(mktemp -d)
gh release download "v$V" -D "$d"
(cd "$d" && sha256sum -c SHA256SUMS)
```

Every line must say `OK`. To try the portable build, unpack the tarball and
run it; it must print `arqan X.Y.Z`:

```sh
tar -xzf "$d/arqan-$V-linux-x86_64.tar.gz" -C "$d"
"$d/arqan-$V-linux-x86_64/bin/arqan" --version
```

## 9. Publish

On the release page, review the draft, then press Publish. Make sure it is
marked as the latest release.

Publishing starts `Package repositories`. Check that it passed:

```sh
gh run list --workflow publish-repos.yml --limit 1
```

If it failed, fix the cause and run it again with
`gh workflow run publish-repos.yml`. The site is rebuilt from the published
releases every time, so a rerun repairs it. See
`packaging/linux/REPOSITORIES.md` for the signing key and the layout.

## 10. Clean up

The repository does not delete merged branches. Delete the release branch:

```sh
git push origin --delete "release/v$V"
git branch -D "release/v$V"
```

`-D` is needed because a squash merge leaves the branch commit out of `main`.
