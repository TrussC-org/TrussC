# First online share trial (owner-run only)

This checklist is for steps 2 and 3 of #2153. No online trial was performed in step 1. Use a disposable public repository owned by the authenticated account, outside the TrussC checkout. Keep the repository until the observations have been recorded. All commands below are for a POSIX terminal; Windows execution still needs a separate check.

## Prepare

Use the rebuilt experimental CLI by its full path, never an installed CLI selected through PATH. On Linux, the worker build is `.build/cli/bin/trusscli` inside this checkout. On macOS, build `tools/trusscli` in a separate build directory and use its `TrussC Hub.app/Contents/MacOS/TrussC Hub` executable. Do not use the old `tools` CMake source directory or an installation script. Set these paths before changing directories:

```sh
TC_ROOT="$PWD"
TC_SHARE="$TC_ROOT/.build/cli/bin/trusscli"
TRIAL_PARENT="$HOME/trussc-share-trial"
OWNER="YOUR_GITHUB_LOGIN"
REPO="trussc-share-2153-trial"
SLUG="$OWNER/$REPO"
export TRUSSC_DIR="$TC_ROOT"
"$TC_SHARE" info
```

`info` must identify this branch's checkout. Inspect `env | sort` locally and unset every `TRUSSC_INTERNAL_SHARE_*` variable used by offline fixtures; also unset test-only `GIT_CONFIG_*` overrides and use the ordinary `git` and `gh` executables. Do not paste credentials into the evidence.

Install Git, GitHub CLI, CMake, the native compiler, and a supported browser. Use an existing Emscripten SDK by sourcing its `emsdk_env.sh`, or allow the normal SDK consent prompt during share. Dependencies needed by the native/Web project must already be available, or be explicitly prepared by the owner before the trial. SDK installation downloads pinned archives; that is a separate permission from uploading the app. The worker must not perform that installation or any other download.

Authenticate as an account with repository administration and content-write permissions. A classic token with `repo` scope covers this disposable public-repo trial; authorize it for SSO if applicable. `gh auth status` must succeed. No token should be put in the origin URL. The repository's plan/policy must allow public GitHub Pages and branch-based Pages builds.

```sh
gh auth status
mkdir -p "$TRIAL_PARENT"
cd "$TRIAL_PARENT"
"$TC_SHARE" new "$REPO" --tc-root "$TC_ROOT" --web
cd "$REPO"
git config user.name "YOUR NAME"
git config user.email "YOUR VERIFIED OR NOREPLY EMAIL"
git add .
git commit -m "Create disposable share trial"
gh repo create "$SLUG" --public --source=. --remote=origin --push
gh repo view "$SLUG" --json visibility,url
git ls-remote --heads origin
```

Expect `visibility: PUBLIC`, an ordinary GitHub origin, and only the initial development branch. Do not use a pre-existing repository, a repository with existing Pages content, or a user-site repository named `OWNER.github.io`. Leave Pages disabled initially. Share will create branch-based Pages with source `gh-pages:/`. If Pages already uses another branch/path or Actions, share publishes the branch and then stops with the corrective `gh api -X PUT ...` command; it never changes that existing setting automatically. Review it before using it.

## Preview, publish, list, and inspect

Use a normal desktop session. For an owner-run Linux headless check, use an explicitly chosen unused high display number:

```sh
mkdir -p .build
Xvfb :92153 -screen 0 1280x720x24 -nolisten tcp > .build/xvfb.log 2>&1 &
XVFB_PID=$!
export DISPLAY=:92153
```

No framework API grants camera/microphone permissions. If a permission dialog prevents capture, dismiss/approve it in the OS, or supply a reviewed `screenshot.png`/`screenshot.jpg` in the project root and rerun `share --github-pages`. A failed capture exits with an error; `skip` cancels publication. A screenshot is required for every published site.

```sh
"$TC_SHARE" share --github-pages
```

First do a dry publishing rehearsal: if asked `Download now? [Y/n]`, decide only whether to install the displayed SDK/cache item. That prompt occurs before the build and grants no upload permission. Inspect the screenshot in the OS viewer; choose `retake` if needed, then `y`. Check the displayed staged file names, sizes, total, and any `Bundled into ...data` asset list. For this root-project trial the site must include `screenshot.png` or `screenshot.jpg`, `.trussc-share`, `.nojekyll`, `index.html`, JS, WASM, and optional data, without native binaries/source. The data bundle includes ignored on-disk assets too: check their `[git-ignored]` tags and count before approving. Answer `n` at `Publish these files ... ? [y/N]`. Expect `Publish canceled; nothing pushed.` and no gh-pages branch. A newly captured screenshot stays in scratch until publication is confirmed; canceling leaves no screenshot in the project. A screenshot supplied by the user remains in place. With piped answers/CI, share prints the screenshot path without opening a viewer.

```sh
git ls-remote --heads origin
"$TC_SHARE" share --github-pages
```

For the actual run, approve the screenshot, answer `y` to publishing, then `y` to the separate `List this app on trussc.org/share? [y/N]` prompt. Expect `Pages: https://OWNER.github.io/REPO/` and the first-deploy notice before the listing question. The first deploy needs about a minute before the URL answers. Run `gh api repos/SLUG/pages -q .status` (replace `SLUG` with the owner/repo) to see `building` → `built`. Leaving the listing answer blank means No. Pthread/shared-memory outputs stop with a COOP/COEP error: GitHub Pages cannot supply those headers; no framework API enables those response headers on Pages. Use a non-threaded Web build for this trial.

```sh
gh api "repos/$SLUG/pages"
gh api "repos/$SLUG/pages" -q .status
git fetch origin gh-pages
git rev-list --count origin/gh-pages
git cat-file -p origin/gh-pages
git ls-tree -r --name-only origin/gh-pages
git show origin/gh-pages:.trussc-share
git show origin/gh-pages:trussc-share.json
gh repo view "$SLUG" --json repositoryTopics
git ls-remote --heads origin
gh browse --repo "$SLUG" --branch gh-pages
```

Expect one commit with no `parent` line; the marker is `generator: trusscli share`; the listing JSON has schema 1, title, description, author, TrussC version, and screenshot file name. Expect the `trussc-share` topic. Compare development-branch hashes with the pre-run values. Open `https://OWNER.github.io/REPO/` in the browser after Pages finishes building (check the repo's Pages/Actions status). Verify the app actually renders, input works, JS/WASM/data load without errors, the screenshot URL opens, and reload works. Record browser/OS/SDK/backend versions and the Pages build result. Gallery ingestion can lag; record its actual behavior separately rather than assuming a topic proves ingestion.

Republish once with `y` for screenshot/publication and blank for listing. Verify one parentless commit again and no topic/JSON listing. Republish with listing Yes again before testing unshare.

```sh
"$TC_SHARE" share --github-pages --unshare
git fetch origin gh-pages
git rev-list --count origin/gh-pages
git ls-tree -r --name-only origin/gh-pages
gh repo view "$SLUG" --json repositoryTopics
git ls-remote --heads origin
```

Expect `Listing removed. Pages and gh-pages remain.` The JSON listing and topic disappear; all other site bytes, screenshot, Pages settings, and development branches remain. The page must still load after redeployment. Record what the real GitHub/browser/viewer experience reveals beyond fixtures in the issue and `BRANCH_NOTES.md`.

## Follow-up 3: two examples in one repository (owner-run only)

Use this separate disposable repository for the sub-directory review, after setting `TC_ROOT`, `TC_SHARE`, `TRIAL_PARENT`, and `OWNER` as above. These commands are a real online trial for the reviewer; the worker did not run them. Use the authenticated owner's desktop and prepared SDK/dependency cache. On the Linux worker host, wrap commands that build/configure with the build guard as shown. On another machine use its normal approved build wrapper in place of `TC_BUILD_GUARD`.

```sh
TC_BUILD_GUARD="/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh"
REPO="trussc-share-2153-two-examples"
SLUG="$OWNER/$REPO"
TRIAL="$TRIAL_PARENT/$REPO"
mkdir -p "$TRIAL"
cd "$TRIAL"
git init
git config user.name "YOUR NAME"
git config user.email "YOUR VERIFIED OR NOREPLY EMAIL"
mkdir -p examples .build/review
"$TC_BUILD_GUARD" "$TC_SHARE" cp "$TC_ROOT/examples/graphics/graphicsExample" examples/graphicsExample --tc-root "$TC_ROOT" --web
"$TC_BUILD_GUARD" "$TC_SHARE" cp "$TC_ROOT/examples/graphics/curvesExample" examples/curvesExample --tc-root "$TC_ROOT" --web
printf '.build/\n' >> .gitignore
mkdir -p examples/graphicsExample/bin/data
printf 'Harmless ignored review asset\n' > examples/graphicsExample/bin/data/review-note.txt
printf 'examples/graphicsExample/bin/data/review-note.txt\n' >> .git/info/exclude
git add .
git commit -m "Add two disposable share examples"
gh repo create "$SLUG" --public --source=. --remote=origin --push
git rev-parse HEAD > .build/review/development-before.txt
```

Do not create a Git repository inside either example. `git -C examples/graphicsExample rev-parse --show-toplevel` and the same command for `curvesExample` must both print `$TRIAL`. Inspect `git status --ignored --short examples/graphicsExample/bin/data` locally. The harmless review asset should be ignored; it will still be bundled. Other global ignore rules may also match, so compare the preview count to the actual tagged entries rather than assuming the count is one.

```sh
"$TC_BUILD_GUARD" "$TC_SHARE" share --github-pages -p examples/graphicsExample
```

First accept the screenshot but decline publication. Confirm that the list uses `examples/graphicsExample/` for the app/screenshot/marker, `.nojekyll` is at the branch root, the bundle preview tags `review-note.txt` as `[git-ignored]`, and the ignored-file count precedes `[y/N]`. Expect no remote `gh-pages` branch after this rehearsal. Rerun and answer Yes to screenshot, publication, and listing, then inspect:

```sh
"$TC_BUILD_GUARD" "$TC_SHARE" share --github-pages -p examples/graphicsExample
git fetch origin gh-pages
git ls-tree -r --name-only origin/gh-pages
git show origin/gh-pages:examples/graphicsExample/.trussc-share
git show origin/gh-pages:examples/graphicsExample/trussc-share.json
git rev-parse origin/gh-pages:examples/graphicsExample > .build/review/graphics-before.txt
"$TC_BUILD_GUARD" "$TC_SHARE" share --github-pages -p examples/curvesExample
git fetch origin gh-pages
test "$(git rev-parse origin/gh-pages:examples/graphicsExample)" = "$(cat .build/review/graphics-before.txt)"
git rev-parse origin/gh-pages:examples/curvesExample > .build/review/curves-before.txt
git ls-tree -r --name-only origin/gh-pages
git show origin/gh-pages:examples/curvesExample/.trussc-share
git show origin/gh-pages:examples/curvesExample/trussc-share.json
git rev-list --count origin/gh-pages
git cat-file -p origin/gh-pages
gh api "repos/$SLUG/pages" -q .status
gh repo view "$SLUG" --json repositoryTopics
```

For the second share, answer Yes to screenshot, publication, and listing too. Expect both directories, both listings and screenshots, a single root `.nojekyll`, and one parentless commit. There must be no root `index.html`, `.trussc-share`, or `trussc-share.json`. Wait for Pages to build and open these URLs (replace the owner/repo variables in the browser):

```sh
printf '%s\n' "https://$OWNER.github.io/$REPO/examples/graphicsExample/" "https://$OWNER.github.io/$REPO/examples/curvesExample/"
```

Both apps must render and load their JS/WASM/data and screenshot paths. No root landing page is generated; the root URL has no published app. A root-only gallery crawler will miss these listings: a crawler needs recursive marker/JSON discovery as described in `BRANCH_NOTES.md`.

Republish the first example with listing No (screenshot and publication Yes). The second example's entire tree, including listing and screenshot bytes/modes, must remain identical:

```sh
"$TC_BUILD_GUARD" "$TC_SHARE" share --github-pages -p examples/graphicsExample
git fetch origin gh-pages
test "$(git rev-parse origin/gh-pages:examples/curvesExample)" = "$(cat .build/review/curves-before.txt)"
git ls-tree -r --name-only origin/gh-pages
gh repo view "$SLUG" --json repositoryTopics
```

Only `examples/graphicsExample/trussc-share.json` disappears; the topic remains for the second listing. List the first again, then unshare only the second:

```sh
"$TC_BUILD_GUARD" "$TC_SHARE" share --github-pages -p examples/graphicsExample
git fetch origin gh-pages
git rev-parse origin/gh-pages:examples/graphicsExample > .build/review/graphics-listed.txt
"$TC_SHARE" share --github-pages --unshare -p examples/curvesExample
git fetch origin gh-pages
test "$(git rev-parse origin/gh-pages:examples/graphicsExample)" = "$(cat .build/review/graphics-listed.txt)"
git ls-tree -r --name-only origin/gh-pages
gh repo view "$SLUG" --json repositoryTopics
"$TC_SHARE" share --github-pages --unshare -p examples/graphicsExample
git fetch origin gh-pages
git ls-tree -r --name-only origin/gh-pages
gh repo view "$SLUG" --json repositoryTopics
test "$(git rev-parse HEAD)" = "$(cat .build/review/development-before.txt)"
```

Answer Yes to all three prompts when listing the first again. The first unshare retains the topic; the last removes it. Both app directories, screenshots, markers, and their final URLs remain. Unshare prints the selected project's full URL. The development branch stays unchanged. Record actual Pages/browser/gallery behavior and preserve `.build/review` evidence before using the cleanup commands below, which remove Pages and `gh-pages` for **both** examples.

## Undo the disposable trial

Unshare deliberately does not delete the site. After collecting evidence, the owner can remove it explicitly:

```sh
gh api -X DELETE "repos/$SLUG/pages"
git push origin --delete gh-pages
```

Optionally delete the entire throwaway repository after reviewing its name (requires GitHub's separate `delete_repo` scope):

```sh
gh repo delete "$SLUG" --yes
```

If Xvfb was started, stop only its recorded PID:

```sh
kill "$XVFB_PID"
```

Remove the disposable local project only after preserving the results. No installed CLI or shell configuration is changed by this checklist.

## Network command inventory for the implementation

Here `PROJECT`, `STAGE`, `ORIGIN`, `SLUG`, `COMMIT`, and `INSPECTED` are values computed by share, not shell-expanded fragments. Every subprocess receives an argument vector. The staging repository is temporary; share never checks out or commits in the user's repository.

| Invocation | Effect |
| --- | --- |
| `git -C PROJECT rev-parse --is-inside-work-tree` | Local validation only. |
| `git -C PROJECT rev-parse --show-toplevel` | Local repository-relative publishing path lookup. |
| `git -C PROJECT -c core.quotePath=false check-ignore -- bin/data/FILES...` | One local batched ignore check for bundled assets; failure prints a notice and continues. |
| `git -C PROJECT remote get-url origin` | Local GitHub URL validation only. |
| `git -C PROJECT config --get user.name` / `user.email` | Local staging identity lookup only. |
| `gh auth status` | Checks login; gh may contact GitHub to validate it. |
| `gh repo view SLUG --json visibility` | Reads visibility; non-public is refused before building. |
| `git -C STAGE init -q`, `config ...` | Local staging setup. |
| `git ls-remote --heads ORIGIN refs/heads/gh-pages` | Reads exactly the publishing branch. |
| `git -C STAGE fetch -q --depth=1 ORIGIN refs/heads/gh-pages` | Fetches the publishing branch to inspect its marker and commit. |
| `git -C STAGE rev-parse FETCH_HEAD`, `ls-tree -rz FETCH_HEAD`, `show FETCH_HEAD:DIR/.trussc-share`, `read-tree FETCH_HEAD` | Local per-directory ownership checks and preservation of the existing index tree; no remote symlinks are checked out. |
| `git -C STAGE update-index --force-remove -- FILES...`, `add --force -- :(literal)FILES...`, `ls-files -z`, `cat-file -s :FILE` | Local replacement of selected files, exact new-file preview, and retained-listing discovery. Other project index entries remain. |
| `git -C STAGE write-tree`, `commit-tree TREE -m "Publish with trusscli share"`, `update-ref HEAD COMMIT` | Local parentless commit, including listing/unshare passes. |
| `git -C STAGE push --force-with-lease=refs/heads/gh-pages:INSPECTED ORIGIN HEAD:refs/heads/gh-pages` | The only remote Git write. Initial absence uses an empty lease. Listing repeats the same command with the just-published commit as lease. A concurrent update refuses the push. |
| `gh api repos/SLUG/pages` | Reads Pages configuration. |
| `gh api -X POST repos/SLUG/pages -f source[branch]=gh-pages -f source[path]=/` | Creates Pages only after a missing (404) endpoint. On failure, re-reads configuration; accepts gh-pages:/, refuses another source, otherwise reports the gh error. |
| `gh repo view SLUG --json description` | Reads listing description only after listing Yes. |
| `gh repo edit SLUG --add-topic trussc-share` | Keeps/adds the repository topic while any owned directory has a listing. |
| `gh repo edit SLUG --remove-topic trussc-share` | Removes the repository topic only when no owned directory has a listing. |
| `git -C STAGE update-index --force-remove -- DIR/trussc-share.json` | Local per-directory unshare staging; the same leased push publishes it. |

`share` never runs `git push` for any other ref or deletes a remote branch. Printed `gh api -X PUT`, `gh api -X DELETE`, and `git push origin --delete gh-pages` commands are advice only, never executed by share. Share contacts no gallery endpoint directly; topic/JSON discovery is external.

The build callback is the ordinary `projectOps::build` via `cmdBuild --web`: it can acquire the selected framework/addons with their existing archive/registry/cache machinery and download the pinned Emscripten SDK after the normal consent prompt. Prepare those sources/cache first when only publishing traffic is intended. SDK acquisition invokes the embedded CMake installer and downloads its pinned HTTPS release archives; these are additional download operations, not git/gh publishing operations. Native capture configures `cmake -S PROJECT -B SCRATCH --preset NATIVE -DCMAKE_BUILD_TYPE=RelWithDebInfo -DTRUSSC_MCP_DEV=ON -DFETCHCONTENT_FULLY_DISCONNECTED=ON -DCMAKE_PROJECT_INCLUDE=HOOK`, builds scratch, and talks HTTP only to its spawned app on `127.0.0.1` (`tc_get_screenshot`, `tc_quit`). Custom project build steps can run their own commands; inspect the throwaway project's CMake/addons before approving a build.


Inherited build acquisition commands (only when the selected framework/addons/SDK are missing and their normal consent is granted):

- Registry: `curl -sfL --connect-timeout 10 --max-time 60 https://raw.githubusercontent.com/TrussC-org/trussc-addons/gh-pages/registry.json`.
- Framework/addon archive: `curl --location --fail --silent --show-error --max-filesize 1073741824 --max-time 300 --output ARCHIVE --write-out "\n%{http_code}" --url https://github.com/OWNER/REPOSITORY/archive/ENCODED_REF.tar.gz` (tag lookup may fall back from `refs/tags/REF` to `REF`).
- Short commit resolution when needed: `curl --location --fail --silent --show-error --max-filesize 1048576 --max-time 300 --output RESPONSE --write-out "\n%{http_code}" --url https://api.github.com/repos/OWNER/REPOSITORY/commits/ENCODED_REF`.
- SDK: `cmake -Dcommand=install -Dcache=CACHE -Dversion=PINNED_VERSION -Dmanifest=PIN_JSON -Dhost=HOST -P PRIVATE_INSTALL_SCRIPT`; the script uses CMake `file(DOWNLOAD ...)` for the `storage.googleapis.com/webassembly/emscripten-releases-builds/` URLs in `EmscriptenPin.inc`. It does not use git/gh or a Python installer. Cleanup may run the same command with `-Dcommand=clean` and without the manifest/host options.

These inherited acquisition paths are avoided by preparing the explicit local framework, empty addon selection, and existing SDK for the disposable trial. They do not add any remote branch-writing command.
