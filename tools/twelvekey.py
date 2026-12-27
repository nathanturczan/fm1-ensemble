# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 fm1-ensemble contributors
"""Scale Navigator's 12-key rule, and the fitting of a chord to a scale that bends some keys.

A scale with pitches between the keys (a quarter tone, a just interval) still sits on twelve keys: each such pitch
takes a key the scale leaves free, and that key is retuned by the difference. The FM-1 keeps doing everything on
twelve keys and is told how far each key is bent (docs/PROTOCOL.md).

Ported from strudel-scalenav's scaleMessage.js (twelveKeyProjection, fitToScale, fitChordToScale), which mirrors
harmony-core's; it must give the same answers (tools/test_twelvekey.py runs harmony-core's vectors and compares
with the JavaScript on every state of a piece). Pitches are semitones above C, decimals allowed.
"""
import math

import snstate

EPS = 1e-6


def wrap(x, period=12):
    return x if 0 <= x < period else ((x % period) + period) % period


def off_grid(p):
    return abs(p - round_half_up(p)) >= 0.01


def round_half_up(x):
    """JavaScript's Math.round (Python's round goes to the even neighbour)."""
    return math.floor(x + 0.5)


_BY_MASK = None


def known_scale(mask):
    """The id of the one of the 57 scales whose keys are exactly `mask`, or None."""
    global _BY_MASK
    if _BY_MASK is None:
        _BY_MASK = {}
        names = {v: k for k, v in snstate.ROOT_PC.items() if k not in ("df", "ef", "gf", "af", "bf")}
        for cls in snstate.CLASS_PCS:
            for r in range(12):
                sid = "%s_%s" % (names[r], cls)
                _BY_MASK.setdefault(snstate.mask_of(snstate.scale_from_id(sid)[0]), sid)
        for cls, (_, count) in snstate.LIMITED.items():
            for n in range(1, count + 1):
                sid = "%s_%d" % (cls, n)
                _BY_MASK.setdefault(snstate.mask_of(snstate.scale_from_id(sid)[0]), sid)
    return _BY_MASK.get(mask)


def projection(pitch_classes):
    """The 12-key projection of a scale: (key mask, offsets[12] in semitones, stand-in scale id or None, left out).

    A pitch on the grid keeps its key. Every other pitch takes a free key: the key above or below it, and of the
    choices the first whose keys make one of the 57 scales, the key above tried first; no neighbour free: the
    nearest free key; no free key at all: the pitch is left out."""
    in_scale = [False] * 12
    bent = []
    for raw in pitch_classes:
        pc = wrap(raw)
        if not off_grid(pc):
            in_scale[round_half_up(pc) % 12] = True
        else:
            bent.append(pc)
    options = []
    for pc in bent:
        up, down = math.ceil(pc), math.floor(pc)
        opts = []
        if not in_scale[up % 12]:
            opts.append(up)
        if not in_scale[int(wrap(down))]:
            opts.append(down)
        d = 1
        while d <= 6 and not opts:
            if not in_scale[(up + d) % 12]:
                opts.append(up + d)
            elif not in_scale[int(wrap(down - d))]:
                opts.append(down - d)
            d += 1
        options.append(opts)
    base = sum(1 << k for k in range(12) if in_scale[k])
    chosen = [None] * len(bent)
    best = [None]

    def search(i, mask):
        if i == len(bent):
            if best[0] is None:
                best[0] = chosen[:]          # the first valid choice, if no scale fits
            return known_scale(mask) is not None
        for b in options[i]:
            key = int(wrap(b))
            if mask & (1 << key):
                continue                     # two bent pitches never share a key
            chosen[i] = b
            if search(i + 1, mask | (1 << key)):
                best[0] = chosen[:]
                return True
        if not options[i]:
            chosen[i] = None
            return search(i + 1, mask)
        return False

    search(0, base)
    mask, offsets, left = base, [0.0] * 12, []
    for i, pc in enumerate(bent):
        b = best[0][i] if best[0] else None
        if b is None:
            left.append(pc)
            continue
        key = int(wrap(b))
        mask |= 1 << key
        offsets[key] = pc - b                # -0.5 / +0.5, or further on a borrowed key
    return mask, offsets, known_scale(mask), left


def fit_to_scale(pitch, scale):
    """A pitch as it sounds in a scale that bends some keys: a pitch the scale does not have, while the scale has
    a pitch off the grid within a quarter tone of it, takes the scale's pitch."""
    def dist(a, b):
        d = abs(wrap(a) - wrap(b))
        return min(d, 12 - d)

    if any(dist(q, pitch) < EPS for q in scale):
        return pitch
    best = None
    for q in scale:
        if not off_grid(q):
            continue
        d = dist(q, pitch)
        if d > 0.51:
            continue
        if best is None or d < dist(best, pitch) - EPS:
            best = q
    if best is None:
        return pitch
    up = wrap(best - wrap(pitch))
    return round((pitch + (up if up <= 6 else up - 12)) * 1e6) / 1e6


def fit_chord(pitch_classes, root, scale):
    """A chord's pitch classes and root as they sound in the scale (a host sends a bent state's chord in 12-key
    terms): (pitch classes, root). A scale on the grid changes nothing."""
    if not any(off_grid(wrap(q)) for q in scale):
        return list(pitch_classes), root
    out = []
    for p in sorted(wrap(fit_to_scale(p, scale)) for p in pitch_classes):
        if not out or p - out[-1] > EPS:
            out.append(p)
    return out, (wrap(fit_to_scale(root, scale)) if root is not None else None)


def key_of(pitch, scale_offsets, scale_mask):
    """The key a pitch sounds on once the scale is projected: its own key if it is on the grid, else the key the
    scale bent to it, else None (a pitch between the keys that the scale does not have)."""
    pc = wrap(pitch)
    if not off_grid(pc):
        return round_half_up(pc) % 12
    for k in range(12):
        if scale_mask >> k & 1 and scale_offsets[k] and abs(wrap(k + scale_offsets[k]) - pc) < 0.01:
            return k
    return None
