"""CPU checks for the conservative culling geometry. Python standard library only."""
from math import floor, sqrt
from random import Random

rng = Random(1977)


def transpose(values):
    """Same bit permutations as exchangeBits and the final gather."""
    interleaved = []
    for z in range(0, 64, 8):
        tile = values[z:z+8]
        for step, mask in ((4, 0x0f0f0f0f), (2, 0x33333333), (1, 0x55555555)):
            for i in range(8):
                if i & step:
                    continue
                tmp = ((tile[i] >> step) ^ tile[i+step]) & mask
                tile[i] ^= tmp << step
                tile[i+step] ^= tmp
        interleaved.append(tile)
    return [sum(((b[i % 8] >> (8*(i//8))) & 255) << (8*j)
                for j, b in enumerate(interleaved)) for i in range(32)]


def rows_from(n):
    return (0xffffffff << min(32, max(n, 0))) & 0xffffffff


def check_layout():
    for case in range(128):
        original = [rng.getrandbits(32) for _ in range(64)]
        result = transpose(original)
        for j in range(32):
            expected = sum(((w >> j) & 1) << i for i, w in enumerate(original))
            assert result[j] == expected, (case, j)
    for start in range(65):
        for end in range(start, 65):
            span = (rows_from(start) ^ rows_from(end)) | (
                (rows_from(start-32) ^ rows_from(end-32)) << 32)
            assert span == (1 << end) - (1 << start)


def key(x):
    return int(min(125, max(0, (x/.203125+31)*2)))


def check_bounds():
    counts = [0, 0, 0]
    for row in range(64):
        z = (-3.60 + (.5*row+.5)*(10.85/32.)) + 7.77
        for ix in range(1024):
            centre = z*((ix+.5)/512.-1.)
            pad = z/1024.+.0005
            k0, k1 = key(centre-pad), key(centre+pad)
            assert 0 <= k1-k0 <= 1
            # Include both limits of a slope interval and a random interior.
            for u in (0., rng.random(), 1.-1.e-9):
                sx = (ix+u)/512.-1.
                x = sx*z
                fx = x/.203125+31
                if not -1 <= fx <= 64:
                    continue
                k = key(x)
                assert k in (k0, k1)
                # Either endpoint can win if its neighbour is inactive.
                col = k//2+rng.randrange(2)
                lx = (col-31)*.203125
                ly = rng.uniform(2.86, 6.21)
                h = rng.choice((96, 720, 1080, 2160, 4320, 8192))
                wire_pad = pad+1.415*(.004+min(.03, max(.00085,z*1.501*.67/h)))
                for reflected in (0, 1):
                    oy = -2.05 if reflected else 2.05
                    sy = rng.random()*.5
                    if rng.random() < .5:
                        sy = min(.5-1.e-9, max(0., (ly-oy+rng.uniform(-.48,.48))/z))
                    dist = sqrt(1+sx*sx+sy*sy)
                    dx, dy = sx/dist, sy/dist
                    qx, qy = x-lx, oy+sy*z-ly
                    vy = qy-min(.072,max(-.072,qy))
                    d2 = qx*qx+vy*vy-(qx*dx+vy*dy)**2
                    halo = d2 <= .115
                    w = min(.03, max(.00085, dist*z*.67/h))
                    wire = (not reflected and qy > .08 and
                            abs(qx)*sqrt(1-dx*dx) < .004+w)
                    lo = floor((ly-oy-.454)*64/z)
                    hi = floor((ly-oy+.454)*64/z)+1
                    if not reflected and abs(lx-centre) <= wire_pad:
                        hi = 32
                    mask = rows_from(lo) ^ rows_from(hi)
                    if halo or wire:
                        assert (mask >> int(sy*64)) & 1, (row,ix,sx,sy,qx,qy,reflected)
                    if halo:
                        assert abs(qy) <= .074+.34*sqrt(1+sy*sy)
                        counts[reflected] += 1
                    if wire:
                        counts[2] += 1
    assert min(counts)>0
    print('Retained CPU candidates (primary halos, reflected halos, wires):', *counts)


if __name__ == '__main__':
    check_layout()
    check_bounds()
