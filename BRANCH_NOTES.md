# feat: experiment with trusscli share on a branch

This branch adds `trusscli share` and `trusscli share --unshare`. It builds the existing Web target, requires a reviewed native screenshot, confirms the upload, publishes one orphan commit to gh-pages, and offers a separate gallery listing. `.trussc-share` protects branches created by hand, and every push uses an explicit lease on the inspected commit (or an absent branch). Unshare removes the listing while keeping the app online.

This is a branch-only experiment. Do not open a PR to main. Publishing has only been exercised with offline fixtures, and native auto-capture was verified on Linux Xvfb; no real GitHub repo, Pages configuration, or gallery was changed.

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
"$TC_SHARE" share
```

If an existing app ever gets pointed at the worktree by mistake, running your usual `trusscli update` in it restores TRUSSC_DIR.

Run these publish commands only when the owner starts the online trial. The command lists all outgoing files and asks before pushing. Answer `n` at that prompt to try the build and screenshot preview without publishing. Native auto-capture temporarily builds with MCP development tools, launches with `TRUSSC_MCP=1`, calls the existing localhost HTTP MCP screenshot tool, and quits the app. Check the OS viewer, fade-ins, and retake. Skipping cancels publication; a failed capture returns an error. If a camera/microphone permission dialog prevents capture, supply a reviewed `screenshot.png` or `screenshot.jpg` and rerun share. No TrussC API grants those OS permissions. An accepted capture becomes `screenshot.png` in the project root.

Auto-capture builds its MCP development binary in a temporary build directory and removes it after sharing. It links to the project's `bin/data` for runtime assets. The project's normal native build directory, cache, and binary are preserved.

The publish preview comes from the staged Git tree, including files ignored by global Git rules. It includes only the exact HTML (renamed to `index.html`), JS, WASM, and optional data products, plus the share marker and selected screenshot. A separate “Bundled into” list shows the `bin/data` inputs with sizes and symlink targets before confirmation.

If Pages already serves another branch/path or uses a workflow, share stops before offering listing and prints a command to select `gh-pages:/`. It leaves that setting for the owner to change. If another writer changes gh-pages during share, the push stops; run `trusscli share` again to inspect and approve the current state.

Answer the separate listing prompt after publishing. To withdraw the listing later:

```sh
trusscli share --unshare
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
