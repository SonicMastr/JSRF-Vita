"""Inspect synthetic packages after building this directory's CMake project."""
import pathlib
import sys
import zipfile

folder = pathlib.Path(sys.argv[1])
for name in ("first", "second"):
    with zipfile.ZipFile(folder / f"{name}.vpk") as package:
        assert package.testzip() is None
        assert set(package.namelist()) == {"eboot.bin", "sce_sys/param.sfo", f"data/{name}.txt"}
        assert package.read(f"data/{name}.txt") == f"{name} resource\n".encode()
        assert package.read("eboot.bin") == b"synthetic test executable\n"
print("Two VPKs have distinct resources and intact contents")
