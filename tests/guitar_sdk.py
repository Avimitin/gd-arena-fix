"""Check the built DLL's SDK entry point before game initialization."""

import ctypes
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


def probe(dll, expected):
    calls = []
    init_type = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_uint32, ctypes.c_void_p, ctypes.c_void_p)

    @init_type
    def init(version, shutdown, sdk):
        calls.append(version)
        return 1  # Simulate an unavailable reader without retaining callbacks.

    entry = ctypes.CDLL(str(dll)).spice_sdk_entry_point
    entry.argtypes = [init_type]
    result = entry(init)
    assert calls == ([0] if expected else []), calls
    assert result == int(expected), result


if len(sys.argv) == 3:
    probe(sys.argv[1], sys.argv[2] == "1")
else:
    with tempfile.TemporaryDirectory() as directory:
        dll = Path(directory) / "renamed.dll"
        shutil.copyfile(sys.argv[1], dll)
        ini = dll.with_suffix(".ini")
        for value, keyboard, override, keyboard_override, expected in [
            (None, None, None, None, 0),
            ("0", "1", None, None, 0),
            ("2", "1", None, None, 0),
            ("1", "2", None, None, 0),
            ("1", "1", None, None, 1),
            ("1", "0", None, None, 0),
            ("1", "1", "0", None, 0),
            ("1", "1", None, "0", 0),
            ("0", None, "1", "1", 1),
            ("0", "0", None, "1", 0),
        ]:
            if value is not None:
                ini.write_text(
                    f"[display]\nExperimentalGuitar2P={value}\nKeyboardNavigation={keyboard}\n",
                    encoding="utf-16",
                )
            env = os.environ.copy()
            exp_key = "GDMOD_ExperimentalGuitar2P"
            kb_key = "GDMOD_KeyboardNavigation"
            for name in (exp_key, kb_key):
                env.pop(name.upper(), None)
            if override is not None:
                env[exp_key] = override
            if keyboard_override is not None:
                env[kb_key] = keyboard_override
            subprocess.run([sys.executable, __file__, dll, str(expected)], env=env, check=True)
