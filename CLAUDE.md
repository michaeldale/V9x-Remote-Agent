# Claude Code notes

Read [AGENTS.md](AGENTS.md) first: it is the operating manual for driving the
Windows 9x guest (verbs, exit codes, conventions, the golden loop).

## Commands

```powershell
.\scripts\build-guest.ps1 -BuildId dev-001      # build agent + assemble build\install
.\scripts\build-guest-dos.ps1 -BuildId dev-001  # build the DOS agent -> build\dos-install
.\scripts\build-host-tests.ps1                  # native protocol test + host suites
.\scripts\make-install-media.ps1 -Validate      # build build\V9XREMOTE.ISO from build\install
.\scripts\v9xctl.ps1 <verb> ...                 # drive the guest (see AGENTS.md)
.\scripts\set-autologon.ps1 -Dismiss            # Win9x autologon; clear a logon dialog
.\scripts\capture-emulator-window.ps1 <vm> -OutFile shot.png   # host-side window grab
.\scripts\make-release.ps1                      # build\release: zips + ISO + SHA256SUMS
.\scripts\build-watt32.ps1                      # pinned upstream Watt-32 -> build\watt32 (needs NASM)
.\scripts\publish-github.ps1 -Message "..." -Tag  # sanitized snapshot -> public repo
```

Host tests that need no live guest: `tests\host\Test-*.ps1` (fixture-based)
and the native `test_protocol.exe` built by `build-host-tests.ps1`.
`tests\integration\` needs a live guest.

## Facts

- Version source of truth: `include\v9xremote\version.h`
  (`V9X_AGENT_VERSION`). The build stamps the package README from it and
  fails if the top `CHANGELOG.md` entry disagrees.
- Guest code is C89 built with Open Watcom (`WATCOM` env or `C:\WATCOM`),
  runtime-free; the build audits imports, so new Win32 calls must be added to
  the allowlist in `scripts\build-guest.ps1`.
- A DOS target lives in `src\guest-dos\` (DOS/4GW + Watt-32, needs `WATT_ROOT`).
  It reuses `include\v9xremote\` and `src\common\` and speaks the same protocol,
  but keeps only exec + file transfer; it uses the normal Watcom DOS CRT (no
  import audit). See `docs\dos-agent.md`.
- `build\install` is the canonical install package; `build\` is gitignored.
- The wire protocol is documented in `docs\protocol.md`; the PowerShell
  encoder/decoder is `scripts\V9xProtocol.ps1`, the Python one is
  `mcp\v9x_mcp.py`. Changes must keep all three in sync.
- Windows PowerShell 5.1 syntax only in scripts (no `&&`, no ternary).

## Publishing (this is a mirrored repo, treat it as special)

This folder lives inside a larger private repository, which stays primary. The
public repo is a mirror that **never receives history**: one squashed snapshot
commit per release. Publish only when explicitly asked.

```powershell
.\scripts\make-release.ps1                                # artifacts first
.\scripts\publish-github.ps1 -Message "Release 0.6.2" -Tag
```

- `publish-github.ps1` robocopy-mirrors the working tree (excluding `.git`,
  `.claude`, `build`, `__pycache__`), then a **hard scrub gate** refuses to
  publish if any mirrored text file contains the private workspace path, the
  user-profile root, or the owner's personal name. When it trips, fix the
  source file and re-run; never bypass it. This file is mirrored too, which is
  why nothing here quotes those strings, the public repo URL included.
- Snapshot message convention: `Release <version>`, nothing else. The script's
  default message (`v9x-remote-agent <version>`) does **not** match it, so
  always pass `-Message`. `-Tag` creates and pushes `v<version>`. The
  "V9x Remote Agent" that appears against each public commit is the mirror's
  author identity, not part of the message.
- A fresh mirror clone carries no committer identity and the script does not
  set one, so the snapshot would be attributed to the local git identity. Set
  it on the mirror before the first commit:
  `git -C build\github-mirror config user.name "V9x Remote Agent"` and
  `... user.email "v9x-remote-agent@users.noreply.github.com"`.
- If git rejects the mirror directory for dubious ownership (an older mirror
  created under a different local account), delete `build\github-mirror` and
  let the script re-clone it with `-Remote <public repo URL>`, which the old
  mirror's `.git\config` still holds. Prefer that over a `safe.directory`
  exception.
- **Do not create the GitHub release by hand.** Pushing the `v<version>` tag
  fires `.github/workflows/release.yml`, which builds the artifacts on a clean
  runner and creates the release itself, named `V9x Remote Agent v<version>`
  with every `CHANGELOG.md` section newer than the previous `v*` tag as its
  body (the public repo skips versions) and the `build\release` artifacts
  attached (`v9xremote-<version>.zip`, `V9XREMOTE.ISO`, the self-update
  package `v9x-remote-agent-<version>-win32.zip` (0.12.0+), the DOS agent
  package `v9xremote-dos-<version>.zip` (0.20.1+; CI installs NASM and builds
  Watt-32 at the commit pinned in `scripts\build-watt32.ps1`) and `SHA256SUMS`).
  A manual `gh release create` races that workflow and makes it
  fail with "a release with the same tag name already exists", which is exactly
  what happened on 0.6.2. Push the tag, then watch
  `gh run list --repo <public repo> --limit 3`.
- Because CI builds the published artifacts, the release contents come from the
  tagged tree on a clean machine, not from the dev box. That is the point: do
  not replace them with local builds.
- **Self-update (0.12.0+).** Once the workflow has published the release, run
  `.\scripts\sign-release.ps1 -Version <version> -Upload`: it downloads the
  CI-built update zip, writes SIGNED.TXT, signs it with
  `%USERPROFILE%\.v9x\release-signing.key` (refusing a key that does not match
  `include\v9xremote\release_key.h`) and attaches it. Then mirror it onto the
  update server with the `updates_publish_github_release` MCP tool, app
  `v9x-remote-agent` (register the app once with `updates_add_app` and the
  public repo). The signing keys never go to CI or the server.
- **Never pipe these scripts through `2>&1`.** `git push` and
  `python -m unittest` write progress to stderr, and PowerShell 5.1 turns a
  native command's redirected stderr into `NativeCommandError` records, which
  `$ErrorActionPreference = 'Stop'` then makes terminating. It aborts
  `make-release.ps1` at the MCP tests and `publish-github.ps1` between the
  branch push and the tag push, both of which look like real failures and are
  not. If it happens, check what actually landed with `git ls-remote` before
  re-running anything.
- `build\install` is not cleaned between builds, so anything dropped in there
  by hand persists and ends up inside the release zip. `make-install-media.ps1`
  is the backstop: it rejects file names that are not ISO9660 Level 2, which is
  how a stray `v9xra061.zip` from August was caught. Check that directory if
  the ISO step fails on a name.

## Working documents

The parent workspace's `CLAUDE.md` convention applies here: dated
`docs\decisions\`, `docs\issues\` and `docs\handoffs\` files, each with a `Status:`
line as its second line, created on first use and linked from `README.md`.
(That path is deliberately not written out: this file is published, and the
publish scrub gate below rejects it.)

The existing `docs\*.md` files (`protocol.md`, `design.md`, `host-cli.md`,
`guest-agent.md`, `dos-agent.md`, `ai-workflows.md`, `physical-machine.md`,
`quickstart-86box.md`) are stable reference material, not working documents. They stay
where they are and are exempt from the `Status:` line.

This is the one folder large enough to justify `docs\plans\<topic>.md` over a single
root `PLAN.md` if more than one effort is ever live at once.
