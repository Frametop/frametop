# Working on Frametop

Rules for people and coding agents changing this repo. The README covers what Frametop is and how to install it; `docs/reference.md` covers each component, and `docs/design.md` records how SteamVR on the Frame behaves and why things are built the way they are. Read its notes on SteamVR before changing how the screens, the pointer, or the input relay talk to SteamVR.

## Charts and models

`docs/charts/` holds state charts and TLA+ models of how Frametop's parts start, stop, hand things over and fail. When a question or change touches lifecycle, pausing for VR games, worn or away, remote displays and host input, input and the pointer, gaze, hand tracking, the desktop's screens and panels, or another charted area, read the matching chart's `.mmd` and model first. [docs/charts/README.md](docs/charts/README.md) says which group covers what and shows how to re-run a check with `frame-job`; each group's notes beside its chart (`docs/charts/G1-lifecycle.md` ... `G9-together.md`) list the rules its model checks and its fixed and open bugs with their tickets.

## Two ways to run the scripts

Every script works in both modes, and must keep working in both:

- On the Frame (SteamOS, VR variant), commands run locally, in this checkout.
- From a PC over SSH, the repo is synced to `~/dev/frametop` on the Frame (`scripts/sync.sh`), and commands run there. `scripts/_env.sh` works out which mode applies (`FRAME_LOCAL`, `FRAME_HOST`, `FRAME_REPO`).

```
scripts/sync.sh                          # PC -> ~/dev/frametop on the Frame
scripts/frame.sh -C <dir> '<build cmd>'  # runs in the "dev" Fedora distrobox
scripts/frame.sh --host '<cmd>'          # runs on the SteamOS host
```

- From a PC, edit only on the PC. The Frame's copy is a mirror that `sync.sh` overwrites.
- Build inside the `dev` container. The SteamOS host has a read-only root and no compilers. Container builds link against the container's libraries, so they run in the container (`distrobox enter dev -- ...`); the SteamVR driver is built to run on the host.
- Container packages the build needs go in `setup/packages.txt`, the one list the dev container (`setup/dev-container.sh`) and the image (`pack/Containerfile`) install, so either can be rebuilt.
- Build output goes in `build/` next to the sources. It's gitignored and never synced.

## Trying a change on the headset

Commit it, then put the commit into the live release with `scripts/fast-install`. It rebuilds only the components whose sources changed since the release's commit (in the release's own container, so they link against what the release runs), puts the changed files and programs in place, and restarts the services running them, the Frametop desktop included. Python, QML and scripts take seconds, a rebuilt component a minute or two (the first build of hands, voice, stream or keyboard takes longer: it fetches and builds their libraries). `scripts/fast-install status` shows what's on top of the release, `undo` puts the release back as it was, `--dry-run` shows what would change, and `--no-restart` leaves the services alone.

- It installs commits, not the working tree: what runs is a commit you can name.
- Changes the image carries (`uv.lock`, `pyproject.toml`, `pack/Containerfile`, the container's packages) need the full build; it refuses them unless `--partial`. Changes an installer puts in place (units, menu entries, the SteamVR driver, `/etc` files) are copied into the tree and listed as steps left (exit 3), and so are restarts it left: run that installer from the live release, then `scripts/fast-install done PATH`, or do the full build. A changed ft-camd holds hand tracking back (a new one needs file capabilities): that takes the full build.
- The full build comes before a push: `ft dev build` and `get.sh --zip` locally, or CI for a release. That's also the only way to test the installers.
- It never restarts SteamVR. Restarting the desktop ends what's open on it, so while the headset is worn it leaves the desktop alone unless `--worn-ok`: ask the wearer first.
- To build somewhere other than the headset, use another arm64 machine with podman or docker (an Apple Silicon Mac runs the image natively). Load the release's own image from the `frametop-image.tar` in its `Frametop.zip` (`docker load -i`), run `scripts/fast-install prebuild HEAD --image=localhost/frametop:VERSION` there, copy the `build/prebuilt-COMMIT` folder it writes to the headset whole, and install the same commit with `scripts/fast-install --prebuilt=DIR`. It builds in that image with the stage at the headset's path, so the programs come out as the headset would build them. `--prebuilt` refuses unless the folder was built in this release's image from the same sources for every component it needs, with every file unchanged.

## The headset may be in use

A Steam Frame is someone's personal headset, and they may be wearing it while you work.

- Don't kill or restart `gamescope`, `steam`, `vrserver`, `vrcompositor`, the gamescope session, or the Frametop desktop without asking. Each one ends or disrupts whatever is happening in VR.
- Don't run host `sudo`, `steamos-readonly disable`, `steamos-devmode` changes, pacman installs, or reboots without explicit approval. Three installers need host `sudo`, and they ask for it: the Bluetooth fixes (`setup/bluetooth/install.sh`), hand tracking (`hands/run.sh install` and `caps`, which set ft-camd's file capabilities with `setcap`, and `uninstall` and `uncaps`, which take them back), and our own eye tracker's frame grabber (`gaze/tracker/install.sh`).
- Write only inside the repo, `/tmp`, and the container unless told otherwise. `scripts/fast-install` writes into the live release and `~/.cache/frametop-fast`; its `prebuild` writes `~/.cache/frametop-prebuild` and `build/prebuilt-*` on the machine it runs on. The installers are the exception: they write the user services, launchers, and the SteamVR driver into the home folder. The Bluetooth fixes and the eye tracker's frame grabber also install root-owned files and system services under `/etc` (`/etc/steamframe`, `/etc/frametop`, `/etc/systemd/system`). When an installer starts writing something new outside the repo, or sets file capabilities, add it to `uninstall.sh` too: users uninstall with that script, not with each installer's `uninstall`.
- The testbench (`testbench/`) is the one exception: a development tool that never ships, so `uninstall.sh` leaves it alone and `testbench/install.sh uninstall` removes it. Its preload runs inside vrserver. A SteamVR that keeps crashing makes SteamOS repair Steam after three failed sessions and fall back to the other OS slot after four, so its loader leaves the proxy out after a failed session. Restart SteamVR with the testbench only through `testbench/install.sh install|uninstall --restart`, which checks for that, and never drive the pose while someone wears the headset.
- Never copy `.netrc`, SSH keys, or Steam config off the Frame or into this repo.
- To prove a change in the headset, use the verification skill in `.claude/skills/verify-frametop/`: it drives the live Frametop through the testbench with nobody wearing the headset, and refuses otherwise.

## SteamOS updates

A SteamOS update replaces SteamVR, KWin, and gamescope with the rest of the OS image. When a change starts depending on something from the image (a host file, an OpenVR interface outside the bundled header, an undocumented layout or output format, a SteamVR or KWin quirk), add a check for it to `scripts/update-check.py`, or a retest hint for its package there. [docs/design-session.md](docs/design-session.md#steamos-updates) has the background.

## The image (`pack/`)

`pack/Containerfile` builds Frametop as an OCI image; releases ship it inside `Frametop.zip` (`get.sh --release`, FrameDrop), so they install without building on the headset. [pack/design.md](pack/design.md) explains why and what is open, and [pack/README.md](pack/README.md) documents the specifics. Rules:

- **Pin every input.** Base images by digest, Python via `uv.lock` (commit the lock, never a bare `uv pip install`), downloads by tag or commit and sha256, CI actions by commit SHA. One exception, by Daenon's request (2026-11-20): Frametop's keyboard is Full Keyboard's newest stable release at each build (`keyboard/fetch.py`: TaiKeid's repository only, checked against the release's SHA256SUMS). `FULLKB_VERSION=x.y.z` takes an exact release instead, for going back to a known-good one.
- **One build recipe.** The image runs the components' own `build.sh` scripts (`FRAME_IN_BOX=1`), and the OpenVR SDK they build against is pinned in `scripts/openvr.sh`. Change a build there, not in the Containerfile, and keep the Containerfile buildable on arm64, the only architecture the Frame has.
- **Keep the tests green in the image.** `./ft dev test` runs `just test` inside it, and CI runs the same recipes. A new offline test that needs no headset goes in too: a Python file under a pattern in `scripts/testgate/python-suites.txt`, a C/C++ test in `scripts/testgate/cprograms.py`, anything else in the `justfile`. While working, `just test-changed` runs only the tests a change since the last green `just test` reaches (seconds to a few minutes); `just test` is still the gate before a push. `FT_TEST_JOBS` sets how many compiles and test files run at once (`scripts/testgate/jobs.py` picks otherwise); use `FT_TEST_JOBS=1` while someone wears the headset (`FT_TEST_JOBS=1 ./ft dev test`, or `podman exec -e FT_TEST_JOBS=1 dev ...`), since the container's processes escape a cap on whatever started them. A Python test file that can't share the machine with others (a fixed port or path) says `# testgate: alone` in its first lines. `nohup just test` doesn't outlive its terminal (`just` ends on a hangup itself, and its run with it): for one that should, use tmux, or `mkdir -p build/tests && setsid just test > build/tests/test.log 2>&1 < /dev/null` (with its output still on the closed terminal, `just` dies at its next line).
- **Installers put units and menu entries in place with `scripts/install-lib.sh`.** Source it after `scripts/_env.sh` and use `install_unit`, `enable_units` and `install_menu_entry` rather than writing a template into `~/.config/systemd/user` or `~/.local/share/applications` by hand; `scripts/tests/test_install_lib.py` checks what it writes for each one.
- **`frame-job` is the maintainer's job runner, not part of Frametop.** Docs and lab tools show commands through it (it sends heavy jobs to another machine or caps them on the Frame). Without it, run the command after `--` directly. A `.frame-job` file is one machine's settings, so `.gitignore` lists it; `gaze/tracker/.frame-job.example` shows one.
- **Docs name files that exist.** `docs/tests/test_doc_links.py` (in `just test`) checks that every relative link in a doc, and every repo path a doc or a comment names, exists. `frame-hands/notes/...` is the separate frame-hands project's research notes, not this repo, so it's skipped. A doc past about 50 KB gets split into files beside it, leaving its headings with a link to where each went.

## Names

User-facing names are "Frametop" and "Frametop Settings" (the one settings app; its pages are sections, such as Frametop Settings' Gaze page). Programs and files use the `ft-` / `ft_` prefix (`ft-screens`, `ft-pointer`, `ft-layout`, the `ft_pointer` driver); config, units, and overlay keys use `frametop`. Program names must stay within 15 characters: Linux truncates process names there, and the scripts find programs with `pgrep -x` / `pkill -x`. One waiver: Full Keyboard's programs keep upstream's names, `framekeyboard` and `framekeyboard-native-guard` ([keyboard/FRAMETOP.md](keyboard/FRAMETOP.md#names)).
