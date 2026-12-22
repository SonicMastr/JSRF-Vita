"""Imports the reusable parts of Jet2's build.py and tools without writing anything into the clone."""
import importlib.util
import sys

import config


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def load_jet2_build(paths):
    """Jet2's build.py as a module. Its main() is guarded; loading it only reads files."""
    sys.dont_write_bytecode = True   # no __pycache__ in the clone
    sys.path.append(str(paths.jet2 / 'tools'))
    return _load('jet2_build', paths.jet2 / 'build.py')


def load_vita(name):
    """A module of the earlier Vita build, jet2/vita/<name>.py."""
    sys.dont_write_bytecode = True
    return _load(f'vita_{name}', config.VITA / f'{name}.py')
