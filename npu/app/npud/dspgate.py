"""How long ft-npud waits on the DSP's operation gate, which other DSP users (SteamVR's vision) share with it.

framenpu claims the gate with Device.claim_timeout (0.5 s), and since Frametop's change waits out another
user's callback for that long too (transport.claim). That suits startup and teardown, not a client: a request
must be answered within ft-hands' 50 ms (NpuSession::kTimeoutMs) and a new client's HELLO within 200 ms
(NpuClient::kHelloMs), or the client gives up and runs on the CPU for 2 s. Past their budgets here, a request is
answered BAD (that frame runs on the CPU) and a client is turned away (it tries again in 2 s).

A gate that never frees (another user died with its callback installed) would leave every request refused for
good, with the service up and nothing saying why: after GIVE_UP_S of nothing but refusals, the daemon gives up
and exits, and its next start's health check finds the DSP as it is."""
import contextlib, time

REQUEST_CLAIM_S = 0.025     # a request's wait for the gate: its job (1 to 10 ms) and the reply fit the 50 ms
ADMIT_CLAIM_S = 0.15        # a new client's power hold, under its 200 ms wait for the HELLO
GIVE_UP_S = 10.0            # nothing but refusals this long: exit
TEARDOWN_TRIES = 4          # retiring the image and releasing power at exit, each up to this many claims


@contextlib.contextmanager
def claim_budget(dev, seconds):
    """dev's claims wait at most SECONDS inside the block"""
    saved = getattr(dev, 'claim_timeout', None)
    dev.claim_timeout = seconds
    try:
        yield
    finally:
        dev.claim_timeout = saved


def retry_busy(step, busy, log, what, tries=TEARDOWN_TRIES, pause=0.1):
    """step() again while it raises BUSY (the gate held by another user), up to TRIES times; the last raises"""
    for n in range(1, tries + 1):
        try:
            return step()
        except busy as e:
            if n == tries:
                raise
            log('%s: %s; trying again' % (what, e))
            time.sleep(pause)


def settle(check, unsettled, tries=5, pause=0.2):
    """check() again while it raises UNSETTLED with another user's job still running on the DSP ("unexpected
    post-session control": settled_health already waits its 40 ms); anything else raises at once"""
    for n in range(1, tries + 1):
        try:
            return check()
        except unsettled as e:
            if n == tries or not str(e).startswith('unexpected post-session control'):
                raise
            time.sleep(pause)


class Refusals:
    """how long requests and clients have been refused with nothing served in between"""

    def __init__(self, clock=time.monotonic):
        self.clock, self.since = clock, None

    def served(self):
        self.since = None

    def refused(self):
        """-> whether it's time to give up (GIVE_UP_S of refusals)"""
        now = self.clock()
        if self.since is None:
            self.since = now
        return now - self.since > GIVE_UP_S
