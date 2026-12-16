"""Exact label-level check of the extended process in Section 9.

Each slot stores all original tables consistent with its own past.  Split
on the first matching slot, then enumerate the original label vector and
all possible fresh sibling labels.  The observation is the ordered list
of the three labels away from the queried row. This tests the trace
identity, not a PRG or the numerical cap bound. It deliberately uses three
calls on four rows and two labels so full enumeration stays small.
"""
from fractions import Fraction as F
from collections import Counter
from itertools import product

tables = tuple(product(range(2), repeat=4))
empty = (tables, None, ())
mass = [Counter() for i in range(3)]
misses = [Counter() for i in range(3)]
events = Counter()


def address(history):
    if not history:
        return 0, 0
    x, y, z = history[0]
    if len(history) == 1:
        return 1 + x, y ^ z
    a, b, c = history[1]
    return (3 if a else 2 - x), b ^ c ^ x


def outputs(roots, anchor, negatives, r):
    # The far sibling (two ordered leaves) precedes the near sibling.
    rows = (2 - (r & 2), 3 - (r & 2), r ^ 1)
    if anchor is None:
        return Counter(tuple(t[i] for i in rows) for t in roots), len(roots)
    v, positive = anchor
    changed = rows[:2] if v in rows[:2] else rows[2:]
    assert v in changed
    tests = [(u, c) for u, c in negatives if u in changed and u != v]
    if tests:
        events['constrained'] += 1
    samples = []
    for bits in product(range(2), repeat=len(changed)):
        f = dict(zip(changed, bits))
        if f[v] == positive and all(f[u] != c for u, c in tests):
            samples.append(f)
    assert samples
    counts = Counter(tuple(f.get(i, t[i]) for i in rows)
                     for t in roots for f in samples)
    return counts, len(samples) * len(roots)


def visit(history, slots, chance):
    level = len(history)
    if level == 3:
        return
    r, c = address(history)
    assert all(r != address(history[:k])[0] for k in range(level))
    survivors = list(slots)
    for i, (roots, anchor, neg) in enumerate(slots):
        yes = tuple(t for t in roots if t[r] == c)
        no = tuple(t for t in roots if t[r] != c)
        if yes:
            counts, denom = outputs(yes, anchor, neg, r)
            survivors[i] = tables, (r, c), ()
            for z, count in counts.items():
                weight = chance * F(len(yes), len(roots)) * F(count, denom)
                path = history + (z,)
                mass[level][path] += weight
                visit(path, tuple(survivors), weight)
        if not no:
            return
        chance *= F(len(no), len(roots))
        survivors[i] = no, anchor, neg + ((r, c),)
    # This is the proof-only extension. The implemented epoch stops on a miss.
    for z in product(range(2), repeat=3):
        path = history + (z,)
        weight = chance / 8
        mass[level][path] += weight
        misses[level][path] += weight
        visit(path, tuple(survivors), weight)


if __name__ == '__main__':
    visit((), (empty, empty), F(1))
    for depth, (all_paths, miss_paths) in enumerate(zip(mass, misses), 1):
        assert len(all_paths) == len(miss_paths) == 8 ** depth
        assert set(all_paths.values()) == {F(1, 8 ** depth)}
        assert set(miss_paths.values()) == {F(1, 4 * 8 ** depth)}
    assert events['constrained']
    print('adaptive prefixes', sum(map(len, mass)), 'constrained branches',
          events['constrained'], 'miss mass per prefix 1/4')
