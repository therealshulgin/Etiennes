"""Reproduce the scene from Champ/Defile on Windows with MinGW-w64 and NumPy.

python -B generate.py          Read back the GPU buffers and export OBJ and CSV.
python -B generate.py --check  Compare existing assets against fresh D3D11 buffers.
python -B verify.py            CPU-only checks of the exported files on any platform.
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

import numpy as np


HERE = Path(__file__).resolve().parent
SRC = HERE.parents[1] / "Champ" / "Defile"


def readback(folder):
    libraries = "d3d11 dxgi d3dcompiler_47 dxguid windowscodecs ole32 uuid user32 winmm"
    subprocess.run(["g++", "-std=c++17", "-O2", "-static", "-municode", "-finput-charset=UTF-8",
                    HERE / "readback.cpp", "-o", folder / "readback.exe",
                    *("-l" + lib for lib in libraries.split())], check=True)
    for name in ["Defile.hlsl", "placement.txt", *(f"{p}{i}.bin"
                 for p in ("pose", "ombre") for i in range(4))]:
        shutil.copyfile(SRC / name, folder / name)
    subprocess.run([folder / "readback.exe"], cwd=folder, check=True)


def write(folder):
    order = np.fromfile(folder / "order.bin", "<u4").reshape(4096, 2)
    field = np.fromfile(folder / "field.bin", "<f4").reshape(4096 + 136, 8)
    lamps = field[order[:, 1]]
    np.testing.assert_array_equal(order[order[:, 1], 0], np.arange(4096))
    np.testing.assert_array_equal(lamps[:8], field[4096:4104])
    np.testing.assert_array_equal(lamps[:, 7], np.arange(4096) < 8)
    assert (lamps[:, 3] == 1).all() and (lamps[:, 4:7] > 0).all()
    with (folder / "lights.csv").open("w", encoding="ascii", newline="\n") as out:
        out.write("rank,x,y,z,r,g,b\n")
        for i, row in enumerate(lamps):
            out.write("%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g\n" % (i, *row[:3], *row[4:7]))
    vertices = np.fromfile(folder / "vertices.bin", "<f4").reshape(248222, 6)
    faces = np.fromfile(folder / "indices.bin", "<u4").reshape(496392, 3)
    assert faces.max() < len(vertices) and np.isfinite(vertices).all()
    with (folder / "defile.obj").open("w", encoding="ascii", newline="\n") as out:
        for x, y, z, *_ in vertices:
            out.write("v %.9g %.9g %.9g\n" % (x, y, z))
        for x, y, z in vertices[:, 3:]:
            out.write("vn %.9g %.9g %.9g\n" % (x, y, z))
        for i, j, k in faces + 1:
            out.write(f"f {i}//{i} {j}//{j} {k}//{k}\n")


if __name__ == "__main__":
    from verify import check
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--check", action="store_true", help="Compare existing assets without replacing them")
    args = cli.parse_args()
    with tempfile.TemporaryDirectory(dir=HERE) as tmp:
        folder = Path(tmp)
        readback(folder)
        if args.check:
            check(HERE, folder)
        else:
            write(folder)
            check(folder, folder)
            for name in ("lights.csv", "defile.obj"):
                (folder / name).replace(HERE / name)
