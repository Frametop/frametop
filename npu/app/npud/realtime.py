"""ft-npud's process, set up to meet the DSP's deadline: once the DSP finishes a job, the daemon must see it within
the stock gate's 40 ms, or the DSP needs a reboot. An ordinary process on a hot, busy headset can wait longer than
that for a core (2026-12-11, after 2 h 20 min), and a page read back from disk mid-job can too.

prepare_process runs first, as root, before anything touches the DSP; real_time just before the image is sealed,
so the planning and checks before it run at the unit's ordinary priority and the self-test's jobs, like every
request's, at real-time priority."""
import ctypes, os, sys

# The DSP loop's real-time priority (the self-test, then serving): under SteamVR's tracking threads (round robin
# 20 to 30), above everything else. It sleeps between its checks and works about a millisecond a request (the
# self-test's host reference, once, longer). This kernel doesn't throttle real-time tasks (sched_rt_runtime_us -1),
# so its waits sleep; the one that doesn't, framenpu's HMX power sequence poll, spins at most 50 ms a step, and
# only as a client connects or leaves. NPUD_RT_PRIORITY=0 leaves it ordinary. scripts/update-check.py checks
# SteamVR's threads still sit above it.
RT_PRIORITY = 10


def prepare_process(cpus):
    """1 us timer slack (framenpu's completion polls sleep 0.1 ms at a time), every page locked in RAM, code
    included (the unit's MemorySwapMax=0 covers only what would be swapped), and its cores (affinity.pick_cpus)"""
    libc = ctypes.CDLL(None, use_errno=True)
    libc.prctl(29, 1000, 0, 0, 0)                                 # PR_SET_TIMERSLACK
    if libc.mlockall(3) != 0:                                     # MCL_CURRENT | MCL_FUTURE
        print('mlockall: %s' % os.strerror(ctypes.get_errno()), file=sys.stderr, flush=True)
    if cpus:
        os.sched_setaffinity(0, cpus)


def real_time(log, raw=None):
    """the serving loop at RT_PRIORITY (SCHED_FIFO), or NPUD_RT_PRIORITY's: 1 to 19, 0 to leave it as it is.
    Anything else is logged and the default taken: the priority is what keeps the DSP out of a reboot"""
    raw = os.environ.get('NPUD_RT_PRIORITY', '') if raw is None else raw
    try:
        prio = int(raw) if raw else RT_PRIORITY
    except ValueError:
        log('NPUD_RT_PRIORITY=%s: not a number' % raw)
        prio = RT_PRIORITY
    if prio == 0:
        log('real-time priority: off')
        return
    if not 0 < prio < 20:          # never at or over SteamVR's tracking threads
        log('NPUD_RT_PRIORITY=%s: 1 to 19, or 0 for off' % raw)
        prio = RT_PRIORITY
    try:
        os.sched_setscheduler(0, os.SCHED_FIFO | getattr(os, 'SCHED_RESET_ON_FORK', 0), os.sched_param(prio))
        log('real-time priority: FIFO %d' % prio)
    except OSError as e:
        log('real-time priority: not set (%s)' % e)
