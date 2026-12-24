"""The XDK 4361's headers, copied into the build folder for this compiler.

The XDK's include folder also holds Microsoft's C and C++ library headers. Here the C library is VitaSDK's, so only
the headers that neither VitaSDK nor clang has are copied, under lower-case names (the sources and the XDK's own
headers spell them in several cases, and this file system tells the cases apart). The headers are the user's own and
are never committed."""
import shutil
import subprocess
from pathlib import Path

import patch_xdk


def prepare(paths):
    if not ((paths.xdk / 'XTL.h').is_file() or (paths.xdk / 'xtl.h').is_file()):
        raise SystemExit(f'xdk: {paths.xdk} has no XTL.h')
    if paths.xdk_copy.exists():
        if paths.out not in paths.xdk_copy.parents:
            raise SystemExit(f'xdk: {paths.xdk_copy} is not inside the output folder')
        shutil.rmtree(paths.xdk_copy)
    paths.xdk_copy.mkdir()
    resource = subprocess.run(['clang', '-print-resource-dir'], capture_output=True, text=True, check=True).stdout.strip()
    clang_include = Path(resource) / 'include'
    sdk_include = paths.sdk / 'arm-vita-eabi' / 'include'
    for header in sorted(paths.xdk.iterdir()):
        lower = header.name.lower()
        if not header.is_file() or not lower.endswith(('.h', '.inl')):
            continue   # the names without a suffix are Microsoft's C++ library
        if (sdk_include / lower).exists() or (clang_include / lower).exists():
            continue
        shutil.copyfile(header, paths.xdk_copy / lower)
        for other in (header.name, header.name.upper()):
            link = paths.xdk_copy / other
            if other != lower and not link.exists():
                link.symlink_to(lower)
    patch_xdk.apply(paths.xdk_copy)
