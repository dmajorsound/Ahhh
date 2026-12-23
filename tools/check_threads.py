#!/usr/bin/env python3
"""A function used by both the audio thread and the window must keep nothing between two calls.

@slider, @block and @sample run on the audio thread, @gfx on the message thread, at the same time. The translator keeps
parameters and locals in registers wherever it can prove that they are written before they are read; a function that has
only such locals can be called from both sides. A local it cannot prove stays static storage, and two threads in the same
function would overwrite each other's values.

Rationale (2026-12-23, code cleanup): the script used to carry twins of such functions (name / g_name / a_name), because
every local is static in REAPER. In the plug-in they were plain copies and were removed; this check keeps it safe.

    python3 tools/check_threads.py jsfx/Ahh.jsfx
"""
import sys
import eelgen, parseall
from eelparse import N

AUDIO, WINDOW = ('slider', 'block', 'sample'), ('gfx',)

# Looked at and accepted: the window only calls these through geo_if_changed, while no audio is running.
KNOWN = {'btrans', 'bxing', 'compute_geo'}

def called(node, funcs, out):
    """Adds every script function that is called somewhere in node to out."""
    if isinstance(node, N):
        if node.t == 'call' and node.a[0] in funcs: out.add(node.a[0])
        for x in node.a: called(x, funcs, out)

def reached(sections, trees, funcs):
    """All functions the given sections call, directly or through other functions."""
    found, todo = set(), set()
    for s in sections:
        if s in trees: called(trees[s], funcs, todo)
    while todo:
        name = todo.pop()
        if name in found: continue
        found.add(name)
        called(funcs[name].body, funcs, todo)
    return found

def main(path):
    _, funcs, trees = parseall.load(path)
    shared = reached(AUDIO, trees, funcs) & reached(WINDOW, trees, funcs)
    bad = 0
    for name in sorted(shared - KNOWN):
        f = funcs[name]
        static = (set(f.params) | set(f.locals)) - eelgen.promotable(f)
        if static:
            bad += 1
            print('line %d: %s() runs in the audio thread and in the window, but keeps static locals: %s'
                  % (f.line, name, ', '.join(sorted(static))))
    if not bad: print('check_threads: ok (%d functions shared by audio and window)' % len(shared))
    return 1 if bad else 0

if __name__ == '__main__':
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else 'jsfx/Ahh.jsfx'))
