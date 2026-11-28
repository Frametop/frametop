#!/usr/bin/env python3
"""Save a camera recording: the two eyes and the sound in a recording's folder, as one MP4.

  saving.py DIR        # ~/Videos/Frametop/.camera-STAMP -> ~/Videos/Frametop/camera-STAMP.mp4

The MP4 is what the Arcturus camera app writes: two HEVC video tracks, left eye first, each at
the cameras' full size, and the microphone as AAC. Nothing is encoded again but the sound: the
eyes' streams are copied, with the encoder's padding columns cropped off in the stream's own
header (the Frame's encoder takes widths in steps of 128) and a time for every picture, 1/fps
apart. The sound starts before the pictures and is cut to start with them: it started at the
moment pw-record was stopped, less its length.

The folder goes once the MP4 is whole. If saving fails, the folder stays and this can run again.
"""
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, HERE)
import tell  # noqa: E402

WAV_HEADER, BYTES_A_SECOND = 44, 48000 * 2 * 2   # recording.py's pw-record: 48 kHz, stereo, s16


def read_values(path):
    """A key=value file ft-camgrab wrote ({} without one)."""
    try:
        with open(path) as f:
            return dict(line.rstrip("\n").split("=", 1) for line in f if "=" in line)
    except OSError:
        return {}


def sound_inputs(folder, start_ns, seconds):
    """ffmpeg's input arguments for the microphone, lined up with the first picture ([]: no sound)."""
    wav = os.path.join(folder, "mic.wav")
    try:
        length = (os.path.getsize(wav) - WAV_HEADER) / BYTES_A_SECOND
        with open(os.path.join(folder, "mic_stopped")) as f:
            began_ns = int(f.read()) - int(length * 1e9)
    except (OSError, ValueError):
        return []
    if length < 0.5:
        return []
    early = (start_ns - began_ns) / 1e9   # how long the sound ran before the first picture
    lined = ["-ss", f"{early:.3f}"] if early >= 0 else ["-itsoffset", f"{-early:.3f}"]
    # ignore_length: a pw-record that was killed leaves a header that says no sound follows
    return [*lined, *(["-t", f"{seconds:.3f}"] if seconds else []), "-ignore_length", "1", "-i", wav]


def command(folder, out):
    started = read_values(os.path.join(folder, "started"))
    finished = read_values(os.path.join(folder, "finished"))
    fps = int(started.get("fps", 60))
    crop = int(started.get("encoded_width", 0)) - int(started.get("width", 0))
    start_ns = int(started.get("start_realtime_ns", 0)) or time.time_ns()
    pictures = min(int(finished.get("left_pictures", 0)), int(finished.get("right_pictures", 0)))
    eyes = [x for eye in ("left", "right") for x in ("-f", "hevc", "-framerate", str(fps), "-i", os.path.join(folder, eye + ".hevc"))]
    sound = sound_inputs(folder, start_ns, pictures / fps)
    fix = (f"hevc_metadata=crop_right={crop}," if crop > 0 else "") + f"setts=ts=N/({fps}*TB)"
    return ["ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-y", *eyes, *sound,
            "-map", "0:v", "-map", "1:v", *(["-map", "2:a", "-c:a", "aac", "-b:a", "192k"] if sound else []),
            "-c:v", "copy", "-bsf:v", fix, "-tag:v", "hvc1",
            "-metadata:s:v:0", "handler_name=Left camera", "-metadata:s:v:1", "handler_name=Right camera",
            "-metadata", "creation_time=" + time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(start_ns / 1e9)),
            "-f", "mp4", out], pictures / fps


def main(folder):
    name = os.path.basename(folder).lstrip(".")
    final = os.path.join(os.path.dirname(folder), name + ".mp4")
    part = os.path.join(folder, "saving.mp4")
    cmd, seconds = command(folder, part)
    try:
        done = subprocess.run(cmd, stdin=subprocess.DEVNULL, capture_output=True, text=True)
        problem = done.stderr.strip().splitlines()[-1] if done.returncode else ""
    except OSError as e:
        problem = str(e)
    if problem:
        tell.say(f"The recording couldn't be saved ({problem}). It's kept in {folder}: ft-camrec save {folder}",
                 "error", problem=True)
        return 1
    os.replace(part, final)
    shutil.rmtree(folder, ignore_errors=True)
    length = f"{int(seconds) // 60}:{int(seconds) % 60:02d}" if seconds else "recording"
    tell.say(f"Saved {length} to Videos/Frametop/{name}.mp4", "saved")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2 or not os.path.isfile(os.path.join(sys.argv[1], "left.hevc")):
        sys.exit("usage: saving.py DIR   (a recording's folder: ft-camrec save DIR)")
    sys.exit(main(os.path.abspath(sys.argv[1].rstrip("/"))))
