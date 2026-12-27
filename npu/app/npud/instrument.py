"""ft-npud's Pace: sleeps through most of a request's expected DSP time before framenpu's completion polls."""
import time


class Pace:
    """framenpu polls a request's completion every 0.1 ms (~35 wakeups over a 4-crop request). This sleeps
    through most of the expected DSP time first, then leaves the same checks to framenpu's wait. The estimate
    is 80% of the fastest of the last 32 waits for that crop count, so a slower request (another DSP user)
    only polls for longer; only the completion wait after arm() is paced, never the acknowledge."""

    def __init__(self, t):
        self.wait0, self.n, self.hist = t.wait, 0, {}

    def arm(self, n):
        self.n = n

    def wait(self, predicate, timeout):
        n, self.n = self.n, 0
        if not n:
            return self.wait0(predicate, timeout)
        t0 = time.perf_counter()
        h = self.hist.setdefault(n, [])
        if h and not predicate():
            time.sleep(0.8 * min(h))
        ok = self.wait0(predicate, timeout)
        h.append(time.perf_counter() - t0)
        del h[:-32]
        return ok
