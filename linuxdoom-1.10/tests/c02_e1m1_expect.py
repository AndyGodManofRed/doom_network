#!/usr/bin/env python3
"""C02: the -mapsummary output the engine should print, from the WAD alone.

Usage: c02_e1m1_expect.py WAD MAP MODE
  MAP   ExMy, for example E1M1
  MODE  fixed     the whole MAPSUMMARY line and every MAPSECTOR line the
                  engine prints with -fixedrules. No things are left in a
                  fixed level, so the hash can be computed here as well.
        original  the MAPSUMMARY line up to "things=" (which things spawn
                  depends on skill and flags, not modelled here), then
                  every MAPSECTOR line.

This reads the map lumps with its own parser and applies the rules
written down in plans/C/tasks/C02.md. It does not reuse engine code, so a
mistake in the engine's loading, rules or hash shows up as a difference.
"""

import struct
import sys

# Manual doors ("press use to open"): DR 1, 26-28; D1 31-34; blazing 117/118.
MANUAL_DOORS = {1, 26, 27, 28, 31, 32, 33, 34, 117, 118}
SCROLLING_WALL = 48
# P_SpawnSpecials turns these sector specials into light or timed-door
# effects and clears them. Every other sector special stays set.
CONSUMED_BY_SPAWN = {1, 2, 3, 8, 10, 12, 13, 14, 17}
ML_TWOSIDED = 4
ML_MAPPED = 256
FNV_OFFSET = 2166136261
FNV_PRIME = 16777619


def map_lumps(wad, name):
    ident, count, offset = struct.unpack_from('<4sii', wad, 0)
    if ident not in (b'IWAD', b'PWAD'):
        sys.exit('not a WAD file')
    entries = []
    for i in range(count):
        pos, size, raw = struct.unpack_from('<ii8s', wad, offset + 16 * i)
        entries.append((raw.rstrip(b'\0').decode('ascii'), pos, size))
    names = [e[0] for e in entries]
    if name not in names:
        sys.exit('map %s not in the WAD' % name)
    first = names.index(name)
    return {e[0]: (e[1], e[2]) for e in entries[first + 1:first + 11]}


def records(wad, lump, fmt):
    pos, size = lump
    step = struct.calcsize(fmt)
    return [struct.unpack_from(fmt, wad, pos + step * i)
            for i in range(size // step)]


def fnv(hash_value, value):
    """32-bit FNV-1a over the 4 bytes of value, lowest byte first."""
    v = value & 0xffffffff
    for i in range(4):
        hash_value ^= (v >> (8 * i)) & 0xff
        hash_value = (hash_value * FNV_PRIME) & 0xffffffff
    return hash_value


def main():
    if len(sys.argv) != 4 or sys.argv[3] not in ('fixed', 'original'):
        sys.exit(__doc__)
    path, mapname, mode = sys.argv[1:]
    if len(mapname) != 4 or mapname[0] != 'E' or mapname[2] != 'M':
        sys.exit('MAP must look like E1M1')
    episode, mapnum = int(mapname[1]), int(mapname[3])
    fixed = mode == 'fixed'

    wad = open(path, 'rb').read()
    lumps = map_lumps(wad, mapname)
    vertexes = records(wad, lumps['VERTEXES'], '<2h')
    side_sector = [s[5] for s in records(wad, lumps['SIDEDEFS'], '<hh8s8s8sh')]
    sectors = [{'floor': s[0], 'ceiling': s[1], 'special': s[5], 'tag': s[6]}
               for s in records(wad, lumps['SECTORS'], '<hh8s8shhh')]
    lines = [{'v1': l[0], 'v2': l[1], 'flags': l[2], 'special': l[3],
              'tag': l[4], 'side0': l[5], 'side1': l[6]}
             for l in records(wad, lumps['LINEDEFS'], '<7h')]
    for line in lines:
        line['front'] = side_sector[line['side0']]
        line['back'] = side_sector[line['side1']] if line['side1'] != -1 else None

    # Loading the level: light and timed-door specials are used up.
    for sector in sectors:
        if sector['special'] in CONSUMED_BY_SPAWN:
            sector['special'] = 0

    def lowest_ceiling_around(index):
        """DOOM's lowest surrounding ceiling, or None with no neighbour."""
        lowest = None
        for line in lines:
            if index not in (line['front'], line['back']):
                continue
            if not line['flags'] & ML_TWOSIDED:
                continue
            other = line['back'] if line['front'] == index else line['front']
            if other is None:
                continue
            ceiling = sectors[other]['ceiling']
            if lowest is None or ceiling < lowest:
                lowest = ceiling
        return lowest

    doors_opened = 0
    if fixed:
        # Lines in order: open each manual door's back sector to the lowest
        # surrounding ceiling minus 4, then clear every line special but 48.
        for line in lines:
            if line['special'] in MANUAL_DOORS and line['back'] is not None:
                top = lowest_ceiling_around(line['back'])
                if top is not None:
                    top -= 4
                    door = sectors[line['back']]
                    if door['ceiling'] != top:
                        door['ceiling'] = top
                        doors_opened += 1
            if line['special'] != SCROLLING_WALL:
                line['special'] = 0
        for sector in sectors:
            sector['special'] = 0

    line_specials = sum(1 for l in lines if l['special'])
    sector_specials = sum(1 for s in sectors if s['special'])
    head = ('MAPSUMMARY v1 map=%s fixedrules=%d vertexes=%d linedefs=%d'
            ' sidedefs=%d sectors=%d doors_opened=%d line_specials=%d'
            ' sector_specials=%d things=' % (
                mapname, fixed, len(vertexes), len(lines), len(side_sector),
                len(sectors), doors_opened, line_specials, sector_specials))

    if fixed:
        h = FNV_OFFSET
        h = fnv(h, episode)
        h = fnv(h, mapnum)
        h = fnv(h, len(vertexes))
        for x, y in vertexes:
            h = fnv(h, x << 16)
            h = fnv(h, y << 16)
        h = fnv(h, len(sectors))
        for s in sectors:
            for value in (s['floor'] << 16, s['ceiling'] << 16,
                          s['special'], s['tag']):
                h = fnv(h, value)
        h = fnv(h, len(side_sector))
        for sector in side_sector:
            h = fnv(h, sector)
        h = fnv(h, len(lines))
        for l in lines:
            for value in (l['v1'], l['v2'], l['flags'] & ~ML_MAPPED,
                          l['special'], l['tag'], l['side0'], l['side1']):
                h = fnv(h, value)
        h = fnv(h, 0)       # no non-player things in a fixed level
        print('%s0 hash=%08x' % (head, h))
    else:
        print(head)

    for index, s in enumerate(sectors):
        print('MAPSECTOR %d floor=%d ceiling=%d special=%d'
              % (index, s['floor'], s['ceiling'], s['special']))


if __name__ == '__main__':
    main()
