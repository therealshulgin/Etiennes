"""Offline validation of Défilé. Python 3 and NumPy, no D3D dependency."""
from itertools import islice
from pathlib import Path
import json
import math

import numpy as np


HERE = Path(__file__).resolve().parent
SOURCE = HERE.parents[1] / "Champ" / "Defile"


def original_mesh():
    """Reconstruct the 17 instances separately from the GPU readback."""
    vertices, triangles = [], []
    base = 0
    for row in (SOURCE / "placement.txt").read_text(encoding="utf-8-sig").splitlines():
        parts = row.partition("#")[0].split()
        if not parts:
            continue
        path = SOURCE / f"pose{int(parts[0])}.bin"
        tx, tz, deg, scale = map(np.float32, parts[1:])
        angle = math.radians(float(deg))
        c, s = np.float32(math.cos(angle)), np.float32(math.sin(angle))
        with path.open("rb") as f:
            nv, ni = map(int, np.fromfile(f, "<u4", 2))
            x, y, z, nx, ny, nz = np.fromfile(f, "<f4", 6 * nv).reshape(nv, 6).T
            indices = np.fromfile(f, "<u4").reshape(ni // 3, 3)
            assert indices.max() < nv
        vertices.append(np.column_stack((
            tx + scale * (x*c + z*s), scale*y, tz + scale * (z*c - x*s),
            nx*c + nz*s, ny, nz*c - nx*s)))
        triangles.append(base + indices)
        base += nv
    assert len(vertices) == 17
    return np.concatenate(vertices), np.concatenate(triangles)


def mesh(path):
    with path.open("rb") as f:
        def lines(prefix):
            for line in islice(f, 248222):
                if not line.startswith(prefix):
                    raise ValueError(f"Expected {prefix!r}")
                yield line[len(prefix):]
        v = np.loadtxt(lines(b"v "), dtype="<f4")
        n = np.loadtxt(lines(b"vn "), dtype="<f4")
        faces = f.read()
    assert faces.count(b"f ") == faces.count(b"\n") == 496392
    a = np.fromstring(faces.replace(b"f ", b" ").replace(b"//", b" "),
                      sep=" ", dtype="<u4").reshape(496392, 3, 2)
    np.testing.assert_array_equal(a[:, :, 0], a[:, :, 1])
    np.testing.assert_allclose(np.linalg.norm(n, axis=1), 1., atol=5e-7)
    return np.column_stack((v, n)), a[:, :, 0] - 1


def permutation():
    accents = [2*x + 256*(row + col % 2) for row in (1, 10)
               for col, x in enumerate((3, 10, 20, 28))]
    cells = accents.copy()
    for layer in (0, 3, 1, 2):
        for j in range(1024):
            k = (461*j + 161 + 109*layer) % 1024
            cells.append(2*(k % 32) + layer % 2 + 64*(2*(k // 32) + layer // 2))
    return np.array(list(dict.fromkeys(cells)))


def expected_lights():
    """Independent analytic check. The issued CSV always uses shader values."""
    cell = permutation()
    ix, iz = cell % 64, cell // 64
    x, z = (ix - 31)*.203125, -3.60 + (iz + 1)*(10.85/64.)
    idx = (ix//2 + 32*(iz//2) + 1024*(ix % 2) + 2048*(iz % 2)).astype("f4")
    # The two fractional parts are sensitive to float32 rounding.
    phase = (idx*np.float32(.618034) % 1).astype(float) * (2*math.pi)
    theta = 1.5*math.pi
    u, v, w = .76*x+.51*z+3.50, .66*z-.52*x-2.10, 1.75*x+.76*z+2.85
    y = 4.26 + .89*np.sin(u+theta) + .75*np.sin(v-theta-.27) + .31*np.cos(w+theta)
    y = np.maximum(y, 2.86) + np.maximum(0., .16 - np.abs(y-2.86))**2 / .64
    t = np.clip((x + 1.26*np.sin(.82*z+2.25) + 1.6)/3.6, 0, 1)
    blend = (t*t*(3-2*t))[:, None]
    cold = [.018, .19, 1.] + (.55+.45*np.cos(v+phase*.21))[:, None]*[.007, .77, -.07]
    warm = [1., .052, .013] + (.52+.48*np.sin(u+phase*.27))[:, None]*[0., .528, .127]
    color = (cold + blend*(warm-cold))*.935 + .065
    color[:8] = .79*color[:8] + .21
    frac = (idx*np.float32(.343) % 1).astype(float)
    power = (.67+.19*np.cos(u*1.35-v*.40)+.16*np.sin(phase+5*(.8+frac))) * (154/1024)
    strong = 8+7*np.sin(theta+x+.53*z)+71*(.5+.5*np.cos(theta+np.arctan2(z,x)-.88))**5
    power[:8] = strong[:8]
    return np.column_stack((x, y, z, color*power[:, None]))


def same_float32(a, b):
    np.testing.assert_array_equal(a.view("<u4"), b.view("<u4"))


def check(folder=HERE, gpu=None):
    obj, csv = folder / "defile.obj", folder / "lights.csv"
    with csv.open("r", encoding="ascii") as f:
        assert f.readline().strip() == "rank,x,y,z,r,g,b"
        content = np.loadtxt(f, delimiter=",", dtype="<f4")
    np.testing.assert_array_equal(content[:, 0], np.arange(4096))
    lights = content[:, 1:]
    expected = expected_lights()
    print("Maximum errors vs analytic lights, XYZ and RGB", np.abs(expected - lights).max(axis=0))
    np.testing.assert_allclose(lights[:, :3], expected[:, :3], rtol=0, atol=6e-6)
    np.testing.assert_allclose(lights[:, 3:], expected[:, 3:], rtol=2e-5, atol=3e-6)
    v, f = mesh(obj)
    scene = json.loads((HERE / "scene.json").read_text(encoding="utf-8"))
    assert len(v) == scene["mesh"]["vertices"] == scene["mesh"]["normals"]
    assert len(f) == scene["mesh"]["triangles"] and len(lights) == scene["lighting"]["count"]
    for xyz in (v[:, :3], lights[:, :3]):
        assert (xyz >= scene["room"]["min"]).all() and (xyz <= scene["room"]["max"]).all()
    cpu_v, cpu_f = original_mesh()
    same_float32(v, cpu_v)
    np.testing.assert_array_equal(f, cpu_f)
    if gpu is not None:
        order = np.fromfile(gpu / "order.bin", "<u4").reshape(4096, 2)
        np.testing.assert_array_equal(order[:, 1], permutation())
        field = np.fromfile(gpu / "field.bin", "<f4").reshape(4232, 8)
        same_float32(lights, field[order[:, 1]][:, [0, 1, 2, 4, 5, 6]])
        same_float32(v, np.fromfile(gpu / "vertices.bin", "<f4").reshape(-1, 6))
        np.testing.assert_array_equal(f, np.fromfile(gpu / "indices.bin", "<u4").reshape(-1, 3))
        print("GPU readback verified. All positions, normals, indices, ranks and RGB match exactly.")
    print("OK", len(v), "vertices + normals,", len(f), "triangles,", len(lights), "lights")
    print("Linear RGB sum", lights[:, 3:].sum(0, dtype=np.float64))


if __name__ == "__main__":
    check()
