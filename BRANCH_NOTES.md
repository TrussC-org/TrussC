# feat: experiment with trusscli share on a branch

This branch adds `trusscli share --github-pages` and `trusscli share --github-pages --unshare`. It builds the existing Web target, requires a reviewed native screenshot, confirms the upload, publishes one orphan commit containing all shared projects to gh-pages, and offers a separate gallery listing per project. `.trussc-share` protects branches created by hand, and every push uses an explicit lease on the inspected commit (or an absent branch). Unshare removes the listing while keeping the app online.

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

The publish preview comes from the staged Git index for the selected project, including files ignored by global Git rules. It includes only the exact HTML (renamed to `index.html`), JS, WASM, and optional data products, plus the share marker and selected screenshot. A separate “Bundled into” list shows the `bin/data` inputs with sizes and symlink targets before confirmation.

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


## Follow-up 3: ignored data notice and project sub-directories (2027-01-02)

`bin/data` still bundles all on-disk inputs. Its preview now runs one batched `git -c core.quotePath=false check-ignore -- ...` using the project working tree, honoring global and repository rules (including negations and Git's treatment of tracked files). Each ignored entry gets `[git-ignored]`; a line before the publication confirmation reports the number of ignored files in the data bundle. Directory symlinks are still shown as not preloaded and do not count as published files. No matching files means no notice. If Git fails, the full list has no tags and one line says that share continues. There is no secret detection, new option, or extra confirmation.

The repository root publishes at `https://OWNER.github.io/REPO/`. A project at `example-basic/` publishes at `https://OWNER.github.io/REPO/example-basic/`; `examples/foo/` publishes at `https://OWNER.github.io/REPO/examples/foo/`. The relative path retains its spelling and uses forward slashes. Each segment must use only RFC 3986 unreserved ASCII (`A-Z a-z 0-9 - _ . ~`); dot-only segments and `.git` in any case are refused. This deliberately small rule avoids URL escaping, dot-segment normalization, percent decoding, and Git metadata paths. Move/rename unsupported project directories before sharing; no path override or automatic URL encoding is added.

The ownership layout is one `.trussc-share` per published directory, with the existing exact generator value `generator: trusscli share` followed by a newline. The old root marker remains compatible. There is no branch-global marker claiming every path. On an existing branch, at least one recognized regular-file marker is required. Re-publication replaces only the selected directory's files, excluding independently marked descendants; siblings and all other paths keep their index entries and bytes. An unmarked target containing foreign files is refused, even when an ancestor is owned. A container containing only marked descendant projects may receive a new parent/root publication. File/directory collisions with preserved publications and file/symlink ancestors of the target are refused. The remote tree is loaded into the index without checking out its symlinks. Every push still writes one orphan commit under the explicit inspected-commit lease.

`.nojekyll` is shared at the branch root. Share generates no root index for a branch containing only sub-directory projects, so there is no application or generated landing page at the root URL. A root project may coexist with sub-directory projects, published in either order. Messages and the publication confirmation print the final URL with its full sub-path.

`trussc-share.json`, screenshot, and listing choice belong to each published directory. `--unshare` removes only that directory's JSON; re-publishing with listing No does the same. Apps, screenshots, markers, and other listings remain. The GitHub repository's `trussc-share` topic stays while any owned directory has a listing and is removed only after the last one is withdrawn. Printed manual Pages/branch deletion commands affect all projects.

A crawler would need to enumerate the `gh-pages` tree recursively, find regular `.trussc-share` markers with the recognized generator value, and look for a sibling `trussc-share.json`. It would derive the app URL from that directory's path and resolve the JSON's screenshot file name relative to the same directory. A repository topic identifies a candidate repository, not a single root listing. Existing root-only gallery discovery cannot find the new sub-directory listings; no crawler is implemented here.

Offline fixtures cover the ignored/no-ignored/failure cases and verify exactly one batched ignore query; root, one and two sub-directory projects, root plus sub-directory in both orders, depth two, byte-identical preserved Git subtrees, per-directory unshare/topic behavior, foreign targets, path collisions, and URL path refusals. `SHARE_REAL_TEST.md` contains exact owner-run commands for two examples in one disposable repository. No GitHub access or real publication was performed for this follow-up. Final validation and logs are in `REPORT.md`.

Final follow-up 3 validation on Linux: guarded scratch CLI build passed; all 52 CLI modules passed (578 tests: 570 passed, 8 skipped), including all 61 share tests. Encoding, generated-test-file, header-state, whitespace, CLI guard comparison, and syntax checks for all 16 reviewer shell blocks passed. Logs are under `.build/logs/fu3-*`; earlier failed attempts are retained and explained in `REPORT.md`. Real GitHub/Pages/browser and macOS/Windows checks remain owner-run.
