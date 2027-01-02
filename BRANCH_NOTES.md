# feat: experiment with trusscli share on a branch

This branch adds `trusscli share --github-pages` and `trusscli share --github-pages --unshare`. It builds the existing Web target, requires a reviewed native screenshot, confirms the upload, publishes one orphan commit to gh-pages, and offers a separate gallery listing. `.trussc-share` protects branches created by hand, and every push uses an explicit lease on the inspected commit (or an absent branch). Unshare removes the listing while keeping the app online.

This is a branch-only experiment. Do not open a PR to main. The owner has now exercised publish, listing, and unshare against real GitHub on Linux (`trussc-ask`, head `4593623d8`, `tettou771/trussc-share-test`). Earlier validation below was offline; this follow-up made no GitHub requests.

Follow-up validation: all 28 share tests and 3 help tests pass with the rebuilt CLI. The full tools sweep passes 81 of 84 scripts; the remaining three reproduce origin/main's read-only Emscripten cache failures. One real Linux Xvfb capture configured/built in scratch and preserved the normal native cache/bin byte for byte. The PNG was inspected. Mac and Windows execution remain unverified.

## Try the branch on a Mac

Use a separate checkout of this branch next to your usual TrussC checkout and build its trusscli with CMake only. Do not use `build_mac.command`: it rewrites `/usr/local/bin` and `.zshrc`, which would replace your everyday trusscli.

```sh
cd ~/Nextcloud/Make/TrussC/worktree/share
cmake -S tools/trusscli -B tools/trusscli/build
cmake --build tools/trusscli/build
```

Call the result by its full path, never through PATH:

```sh
TC_SHARE="$HOME/Nextcloud/Make/TrussC/worktree/share/tools/trusscli/bin/TrussC Hub.app/Contents/MacOS/TrussC Hub"
"$TC_SHARE" info | grep "TrussC root"
```

trusscli can detect its TrussC root from its installed location, so `info` must report this checkout. The shared build pipeline used by share respects the project's saved framework selection; `update` explicitly selects the checkout when preparing this trial. So try share on a throwaway app made for it, outside the worktree (it becomes its own git repository), with a public GitHub repository as its origin, Emscripten installed, and GitHub CLI authentication:

```sh
mkdir -p ~/share-trial
cd ~/share-trial
"$TC_SHARE" new shareTest --tc-root ~/Nextcloud/Make/TrussC/worktree/share
gh auth status
cd shareTest
"$TC_SHARE" update --web
"$TC_SHARE" share --github-pages
```

If an existing app ever gets pointed at the worktree by mistake, running your usual `trusscli update` in it restores TRUSSC_DIR.

Run these publish commands only when the owner starts the online trial. The command lists all outgoing files and asks before pushing. Answer `n` at that prompt to try the build and screenshot preview without publishing. Native auto-capture temporarily builds with MCP development tools, launches with `TRUSSC_MCP=1`, calls the existing localhost HTTP MCP screenshot tool, and quits the app. Check the OS viewer, fade-ins, and retake. Skipping cancels publication; a failed capture returns an error. If a camera/microphone permission dialog prevents capture, supply a reviewed `screenshot.png` or `screenshot.jpg` and rerun `share --github-pages`. No TrussC API grants those OS permissions. An accepted capture becomes `screenshot.png` in the project root only after publication is confirmed. Declining publication leaves the capture in scratch, which is removed; user-supplied screenshots remain in place. Piped answers print the screenshot path without opening a viewer.

Auto-capture builds its MCP development binary in a temporary build directory and removes it after sharing. It links to the project's `bin/data` for runtime assets. The project's normal native build directory, cache, and binary are preserved.

The publish preview comes from the staged Git tree, including files ignored by global Git rules. It includes only the exact HTML (renamed to `index.html`), JS, WASM, and optional data products, plus the share marker and selected screenshot. A separate “Bundled into” list shows the `bin/data` inputs with sizes and symlink targets before confirmation.

If Pages already serves another branch/path or uses a workflow, share stops before offering listing and prints a command to select `gh-pages:/`. It leaves that setting for the owner to change. If another writer changes gh-pages during share, the push stops; run `trusscli share --github-pages` again to inspect and approve the current state.

Answer the separate listing prompt after publishing. To withdraw the listing later:

```sh
trusscli share --github-pages --unshare
```

The first Pages deploy takes about a minute. Pthread/SharedArrayBuffer Web builds require headers that GitHub Pages cannot provide; share stops for these outputs. No service worker is added.


## December sync for #2153 (step 1)

The approved scope for this worker is the body of #2153 plus the owner/auditor notes. There is no Decision comment. Steps 2 and 3 (real GitHub publication and observations) remain owner-run; see `SHARE_REAL_TEST.md` for the exact commands, expected output, undo steps, and network inventory. This experiment stays on the branch.

The source layout is now `tools/trusscli/src`, with tests in `.github/scripts/tests`. `trussc_app()` already recursively discovers the share sources; no private CMake source list is needed. The merge's unqualified native-preset reference now includes `PresetRoot.h` and uses `projectOps::kNativePreset`. Native capture also honors the current `TC_APP_OUTPUT_NAME` cache entry. The source builds with today's CLI, `pack`/deprecated `dist`, and both shell completions.

Share's Web callback invokes the ordinary `cmdBuild --web`, which delegates to `projectOps::build`, including filtered output, `build-web/build.log`, cache handling, and SDK acquisition. There is no new pre-build Yes/No question: the existing SDK/cache download consent is asked once when needed. It does not authorize publication. After the build, the user reviews the screenshot and upload list, then approves publication; gallery listing remains a separate default-No question. Piped `y` input cannot bypass SDK consent, and share does not accept `--yes`.

Native capture now uses `ProcessCapture`/`runProcess` with child-only loopback MCP environment settings and its process-group/job cancellation handle. It preserves the ordinary native build and binary, and uses a detached OS viewer. Existing or captured screenshots are required: skipping or EOF cancels without pushing; capture failure exits before publication. Only the known `.trussc-share` generator marker is accepted when replacing/unsharing gh-pages.

The offline suite adds checks for screenshot-required cancellation, separate SDK consent (including a terminal decline), default-No listing, unshare's exact preserved files, unrelated remote branches, completion/help alignment, custom native output names, and loopback MCP capture. Four race fixtures assert the exact gh-pages-only leased push command.

November's 28-share-test / 84-script results above are historical, not the result of this sync. Current validation results and limitations are recorded in `REPORT.md`.


Current Linux result: all 44 CLI modules pass (510 tests, 4 skips), including all 37 share tests. Real native capture passed in private Xvfb `:92153` using Mesa software rendering, including a native output name with a space, preserving the normal native cache/bin byte for byte and deleting capture scratch. The PNG was inspected; publication was declined. The default Xvfb startup crashed in the installed NVIDIA EGL stack, so physical desktop/viewer and other-driver checks remain open. The official regeneration script completed with no checked generated-file changes (optional website example links were unavailable). Encoding, generated-test-file, header-state, whitespace, and CLI guard checks pass. No GitHub access or downloads occurred.


## Follow-up 1: first real run

The owner's first publish returned an enable-Pages error even though Pages was already `building` from `gh-pages:/`; the URL answered about a minute later. A second share completed normally. Publish, listing, and unshare worked against the real repository. The precise first POST response was not captured, so an automatic-enablement race is a hypothesis, not a confirmed HTTP 409.

After a failed create-Pages POST, share now re-reads the configuration. `gh-pages:/` continues through the listing prompt; another branch/path or workflow retains the existing refusal and corrective command. If the re-read fails, the error includes gh's POST diagnostic. Successful creation does not depend on its response body.

The screenshot viewer starts with all three standard handles on the null device and no lifetime wait. POSIX uses the existing detached launcher with optional null streams; Windows uses a detached association helper with an explicit NUL-only handle list. Non-terminal stdin suppresses the viewer. Approved auto-captures are staged as `screenshot.png`, then copied into the project only after the publishing Yes. Canceling and rerunning captures again, while user-supplied screenshots retain the existing behavior.

Offline regression fixtures cover recovery from 409, a genuine creation failure and its stderr, a conflicting source after POST failure, an empty successful POST response, canceled/repeated captures, preservation of supplied screenshots on cancel, and terminal/piped viewer behavior. The noisy sleeping viewer test checks null handles and output EOF while the viewer remains alive. `SHARE_REAL_TEST.md` now documents the roughly one-minute first deploy and `gh api repos/SLUG/pages -q .status` (`building` → `built`).

Follow-up validation: all 45 share tests pass, including a second run inside the complete CLI sweep against the final rebuilt binary. All 44 CLI modules are verified: 518 tests, 4 skips (514 passed). The full runner initially passed 43/44 modules; the remaining module had a stale two-argument `launchDetached` test stub. Updating that stub to the new signature and rerunning the complete project-name module passed (5 tests, 1 skip). The original full-run failure is retained in the logs rather than relabeled as a clean single run. Encoding, generated-test-file, header-state, whitespace, and CLI guard checks pass. No GitHub access, downloads, or checkout Git metadata writes occurred; Git fixture writes were local and disposable. No new Xvfb/desktop or macOS/Windows runtime check was performed.


## Explicit destination (#2153 follow-up 2)

Owner decision 2027-01-02: publishing is hard to undo and more destinations are expected, so the command line names where it goes. `--github-pages` is the only destination. `trusscli share` or `trusscli share --unshare` without it prints the destinations with one example and exits 1; it builds nothing, runs no git/gh command and asks nothing. There is no default, alias, config key or environment variable for the destination, and the check lives in one place in `cmdShare`.
