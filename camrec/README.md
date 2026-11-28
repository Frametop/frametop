# Camera recording

`ft-camrec` records the Arcturus camera module's two colour cameras from Frametop: both eyes at
the sensors' full 2464x2464 and 60 pictures a second, with the headset's microphone, without
starting the Arcturus camera app. Save `ft-camrec toggle` as a command and give it a button, a palm menu tile or a voice
command ([docs/commands.md](../docs/commands.md)): one press starts a recording, the next ends it.

`install.sh` offers it on a headset that has the camera module (yes by default; `--no-camera`
skips it), and the Frametop Installer lists it as Camera recording. Installed, the Frametop menu
has Start/Stop Camera Recording under Tools. To add it later, or by hand:

```
camrec/build.sh                 # a clone only: build ft-camgrab (in the dev container)
camrec/install.sh               # ft-camgrab's file capabilities (sudo), the menu entry, full size on
ft-camrec fullsize on --now     # full size now, not from SteamVR's next start (below)
ft-camrec toggle                # start, and stop
ft-camrec status
```

`camrec/install.sh uninstall` takes all three back, and so does `uninstall.sh`; recordings stay.

A recording lands in `~/Videos/Frametop/camera-STAMP.mp4`, in the camera app's own layout: two
HEVC video tracks (left eye first, about 50 Mbit/s each) and an AAC sound track. A sound in the
headset says when the recording has started, when it stopped and when the file is saved, and the
Frametop desktop shows the same as notifications. Saving runs after the stop, in the background,
and a new recording can start meanwhile.

It records while the cameras run: the headset is worn and Room View is in colour. Taking the
headset off, or Room View going to black and white (the camera module's own helper switches it
in the dark), ends the recording, and what was recorded is saved.

## How it works

SteamVR's XRService runs the two cameras for Room View the whole time the headset is worn.
`ft-camgrab` doesn't open the cameras: it reads the buffers XRService fills, the way hand
tracking's ft-camd reads the tracking cameras ([hands/README.md](../hands/README.md)),
so Room View goes on as it was. Each picture is copied into the Frame's hardware HEVC encoder,
one encoder for each eye.

| Part | Does |
| --- | --- |
| `grab/source.*` | finds XRService's two colour cameras, borrows their buffers and says when each has a new picture |
| `grab/eye.*` | one eye's encoder: a picture for every 1/60 s, into `left.hevc` or `right.hevc` |
| `grab/whole.h` | tells whole pictures from half-size ones |
| `grab/privs.*` | checks the capabilities, and drops them once the buffers are borrowed |
| `grab/main.cpp` | `ft-camgrab DIR`: pairs the eyes, and says in `DIR/started` and `DIR/finished` what it did |
| `recording.py` | one recording: the microphone and `ft-camgrab`, as `frametop-camrec.service` |
| `saving.py` | muxes a recording's folder into the MP4 (ffmpeg, video copied, not encoded again) |
| `units.py`, `tell.py` | the transient units, and the sounds and notifications |
| `camsize.py` | the full-size switch |
| `lab/` | the probes this was measured with (`build.sh --lab`) |

Measured on SteamOS 0.5 with SteamVR's XRService, 2026-11-28: each camera's V4L2 buffer is one
plane of 8-bit NV12, 3328 bytes a row, the picture's 2464 rows first and its 1232 rows of
colour after them; 16 buffers a camera, 60 a second, both cameras within 1.5 ms of each other.
The encoder takes widths in steps of 128, so each eye is encoded 2560 wide and the 96 extra
columns are cropped off in the stream's header.

## Full size

The camera module's installer has SteamVR bin the sensors 2x2 for Room View
(`enableV2H2Binning` in `XRServiceSettings.json`), and then XRService only streams 1232x1232
pictures. `ft-camrec fullsize on` turns the binning off, so Room View and the recorder both get
whole pictures; `off` puts back what was there. XRService reads the setting as it starts:
`--now` restarts it (head tracking drops for about 15 seconds), otherwise it counts from
SteamVR's next start. `ft-camgrab` refuses to record half-size pictures and says so.

## Privileges

`ft-camgrab` needs CAP_SYS_PTRACE, CAP_PERFMON and CAP_DAC_READ_SEARCH to borrow the buffers
(`install.sh` sets them as file capabilities; `uninstall.sh` takes them back). It gives them up
before it opens an encoder or writes a file, and maps the buffers read-only.
