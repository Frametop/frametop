#!/usr/bin/env python3
"""ft-floatd's part for what KWin and ft-screens leave to an app that has the keyboard shortcuts (ft_appmouse.py),
offline: what ft-screens hears and when KWin's Super+button bindings and Plasma's shortcuts go off and come back, with a clock, timers
and a program runner of the test's own.

  float/test/appmouse-test.py
"""
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import ft_appmouse  # noqa: E402

failed = 0


def check(what, got, want):
    global failed
    ok = got == want
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'}  {what}" + ("" if ok else f": got {got!r}, want {want!r}"))


OFF, BACK = ["--live", "off", "none", "none", "none"], ["--live"]
mark = os.path.join(tempfile.mkdtemp(prefix="ft-appmouse-test-"), "mark")
now, panel, mod = [100.0], [5], ["meta"]
told, timers, ran, ends = [], [], [], []


def run(argv, done):
    ran.append(argv[1:])
    ends.append(done)


def take(log):
    out = log[:]
    log.clear()
    return out


def end():
    ends.pop(0)()


def second():
    now[0] += 1
    timers[:] = [fn for fn in timers if fn()]


kwin = ft_appmouse.KWinDrag(run, mark)
kwin.go()
check("nothing left over: KWin isn't touched at the start", ran, [])
blocked, answers, logged, block_mark = [], [], [], mark + "-shortcuts"


def block(on, done):
    """KGlobalAccel: answers at once, or when the test does (answers not None)."""
    blocked.append(on)
    done() if later[0] is None else answers.append(done)


later = [None]
plasma = ft_appmouse.KWinShortcuts(block, lambda s, fn: timers.append(fn), logged.append, block_mark)
plasma.go()
check("...and nor are Plasma's shortcuts", blocked, [])
mouse = ft_appmouse.AppMouse(lambda: panel[0], told.append, lambda: mod[0], kwin, plasma, lambda s, fn: timers.append(fn),
                             lambda: now[0])
mouse.said(False)
check("Frametop's already: nothing", (told, ran), ([], []))
mouse.said(True)
check("the app's: ft-screens hears its panel, KWin's bindings go off", (take(told), take(ran)), (["appkeys 5"], [OFF]))
check("...and the mark is there", os.path.exists(mark), True)
check("...Plasma's shortcuts too, once, with a mark of their own", (take(blocked), os.path.exists(block_mark)), ([True], True))
panel[0] = 0
second()
mouse.said(True)
check("docked meanwhile: no panel, and KWin isn't asked again", (take(told), take(ran), len(timers)), (["appkeys 0"], [], 1))
mouse.said(False)
check("Frametop's again before KWin's went off: that ends first", (take(told), take(ran)), (["appkeys 0"], []))
check("...Plasma's shortcuts back at once", (take(blocked), os.path.exists(block_mark)), ([False], False))
end()
check("...then the user's own come back", take(ran), [BACK])
end()
check("...and the mark is gone", os.path.exists(mark), False)
mouse.said(True)
mouse.said(False)
mouse.said(True)
second()
check("back and forth within a second: one timer, ending as last asked", (len(timers), kwin.want), (1, True))
end()
check("...with nothing more to run", (ran, kwin.off), ([OFF], True))
take(told), take(ran)
for _ in range(3):
    second()
check("the relay stops saying so: ft-screens and KWin get theirs back", (told[-1], ran, timers), ("appkeys 0", [BACK], []))
end()
take(told), take(ran)
mod[0] = "alt"
mouse.said(True)
mouse.said(False)
check("Alt moves windows: KWin leaves Super+click alone as it is", (told, ran), (["appkeys 0", "appkeys 0"], []))

with open(mark, "w", encoding="utf-8"):
    pass
left = ft_appmouse.KWinDrag(run, mark)
left.go()
check("one that died with them off: the next puts them back", ran, [BACK])
end()
check("...once", (left.off, os.path.exists(mark)), (False, False))
check("the script it runs is there", os.access(ft_appmouse.WINDOW_DRAG, os.X_OK), True)


# Plasma's shortcuts when KGlobalAccel is slow, or fails: never taken for back before it said so.
later[0] = True
take(blocked), timers.clear()
plasma.set(True)
plasma.set(False)
check("asked back before it said they're off: one at a time", (take(blocked), len(answers)), ([True], 1))
answers.pop()()
check("...then back is asked for, the mark still there", (take(blocked), os.path.exists(block_mark)), ([False], True))
answers.pop()("no reply")
check("it failed: the mark stays, it's logged, and asked again later", (os.path.exists(block_mark), len(logged), len(timers)), (True, 1, 1))
second()
answers.pop()("no reply")
second()
check("...again, logged once", (take(blocked), len(logged), os.path.exists(block_mark)), ([False, False], 1, True))
answers.pop()()
check("...until it has them back", (plasma.off, os.path.exists(block_mark), timers), (False, False, []))
plasma.set(True)
answers.pop()("no reply")
plasma.set(False)
check("a failed block may have worked: back is asked for all the same", take(blocked), [True, False])
answers.pop()("no reply")
again = ft_appmouse.KWinShortcuts(block, lambda s, fn: None, logged.append, block_mark)
again.go()
check("one that died before it worked: the next asks again", (take(blocked), os.path.exists(block_mark)), ([False], True))
answers.pop()()
check("...once it has: done", (again.off, os.path.exists(block_mark)), (False, False))
timers.clear()
plasma = ft_appmouse.KWinShortcuts(block, lambda s, fn: timers.append(fn), logged.append, os.path.join(block_mark, "gone", "mark"))
plasma.set(True)
check("no mark could be made: not blocked, and tried again later", (take(blocked), len(timers)), ([], 1))
plasma.mark = block_mark
second()
answers.pop()()
check("...then it is", (take(blocked), plasma.off, os.path.exists(block_mark)), ([True], True, True))

sys.exit(1 if failed else 0)
