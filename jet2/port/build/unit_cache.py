"""The compiled units, kept by what went into them: going back to an earlier version of a file, or to another branch,
compiles nothing.

A unit's identity is its command, its path and the tools; under it the cache holds a few versions, each with the files
the compiler read (its own list, clang's -MD) and one digest over their contents. A version is used again when that
digest is still the same. The list says nothing about a file that did not exist, so the digest also holds which of the
folders the compiler searches have a file of the same name as one it read: a new edited copy of a host header, in a
folder that is searched first, makes the unit compile again.

A file written while the build runs may not be the text the compiler read. An object made of one is used for that build
only."""
import hashlib
import json
import os
import re
import time
from pathlib import Path

VERSIONS_KEPT = 8        # of a unit; the oldest goes
UNUSED_DAYS = 14         # after which a version goes (UnitCache.prune)


def read_dependencies(text):
    """The files a makefile rule written by -MD names, without its target."""
    text = text.replace('\\\n', ' ')
    _, _, names = text.partition(': ')
    return [re.sub(r'\\([ #])', r'\1', name).replace('$$', '$') for name in re.findall(r'(?:\\.|[^\\\s])+', names)]


class Files:
    """Digests of files and the names in folders, each read once."""

    def __init__(self):
        self._digests, self._listed, self._holders = {}, set(), {}

    def digest(self, path):
        if path not in self._digests:
            try:
                self._digests[path] = hashlib.sha256(Path(path).read_bytes()).hexdigest()
            except OSError:
                self._digests[path] = 'missing'
        return self._digests[path]

    def holders(self, name, folders):
        """Which of the folders have a file of that name. A unit asks for hundreds of names in dozens of folders, so
        this goes by the name, which few folders share."""
        for folder in folders - self._listed:
            self._listed.add(folder)
            try:
                names = os.listdir(folder)
            except OSError:
                continue
            for held in names:
                self._holders.setdefault(held, []).append(folder)
        return sorted(folder for folder in self._holders.get(name, ()) if folder in folders)


class UnitCache:
    def __init__(self, folder, files=None):
        self.folder = Path(folder)
        self.folder.mkdir(parents=True, exist_ok=True)
        self.files = files or Files()
        self._began = self._now()

    def _now(self):
        """The time by the clock that stamps files, which runs a little behind the system's."""
        mark = self.folder / 'began'
        mark.write_bytes(b'')
        now = mark.stat().st_mtime_ns
        mark.unlink()
        return now

    def _written_since(self, dependencies):
        """Whether one of the files was written since this build began, or is gone."""
        try:
            return any(os.stat(path).st_mtime_ns >= self._began for path in dependencies)
        except OSError:
            return True

    @staticmethod
    def identity(command, source, tools):
        """command: the compiler's words without the output's name; tools: what stands for the programs' versions."""
        return hashlib.sha256(json.dumps([list(map(str, command)), str(source), tools]).encode()).hexdigest()[:32]

    def contents(self, dependencies, search):
        digest = hashlib.sha256()
        for path in dependencies:
            digest.update(f'{path}\0{self.files.digest(path)}\n'.encode())
        folders = {*map(str, search), *(os.path.dirname(path) for path in dependencies)}
        for name in sorted({os.path.basename(path) for path in dependencies}):
            digest.update(f'{name}\0{self.files.holders(name, folders)}\n'.encode())
        return digest.hexdigest()

    def _manifest(self, identity):
        return self.folder / f'{identity}.json'

    def _versions(self, identity):
        try:
            return json.loads(self._manifest(identity).read_text())
        except (OSError, ValueError):
            return []

    def object_of(self, identity, digest):
        return self.folder / f'{identity}-{digest[:32]}.o'

    def find(self, identity, search):
        """The kept object made from what the files hold now, or None."""
        for version in self._versions(identity):
            if self.contents(version['dependencies'], search) == version['digest']:
                kept = self.object_of(identity, version['digest'])
                if kept.is_file():
                    os.utime(kept)   # used now (prune)
                    os.utime(self._manifest(identity))
                    return kept
        return None

    def store(self, identity, search, compiled, dependencies):
        """Takes the object `compiled` over and returns where it is kept."""
        if self._written_since(dependencies):
            once = self.folder / f'{identity}.once.o'
            os.replace(compiled, once)
            return once
        digest = self.contents(dependencies, search)
        kept = self.object_of(identity, digest)
        os.replace(compiled, kept)
        versions = [version for version in self._versions(identity) if version['digest'] != digest]
        versions.insert(0, {'digest': digest, 'dependencies': dependencies})
        for old in versions[VERSIONS_KEPT:]:
            self.object_of(identity, old['digest']).unlink(missing_ok=True)
        fresh = self.folder / f'{identity}.json.new'
        fresh.write_text(json.dumps(versions[:VERSIONS_KEPT]))
        os.replace(fresh, self._manifest(identity))
        return kept

    def prune(self, now=None):
        """Removes what no build used for UNUSED_DAYS."""
        oldest = (now or time.time()) - UNUSED_DAYS * 86400
        for path in self.folder.iterdir():
            if path.is_file() and path.stat().st_mtime < oldest:
                path.unlink(missing_ok=True)
