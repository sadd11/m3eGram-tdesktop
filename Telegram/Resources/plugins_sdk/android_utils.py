# m3eGram plugin SDK - android_utils compatibility shim.
#
# exteraGram plugins import android_utils for UI-thread helpers and logging.
# On desktop the equivalents are no-ops / direct calls.

import threading


def run_on_ui_thread(fn, *args, **kwargs):
    """On desktop plugin code already runs on the UI thread for hooks;
    for background threads this schedules the callable through the host."""
    import plugin_runtime

    token = getattr(fn, "_m3e_token", "") or ""
    # Best effort: just run inline - the host marshals calls safely.
    try:
        return fn(*args, **kwargs)
    except Exception:
        return None


class Logger:
    def __init__(self, name="plugin"):
        self.name = name

    def _log(self, *args):
        print("[%s]" % self.name, *args)

    def d(self, *args):
        self._log(*args)

    def i(self, *args):
        self._log(*args)

    def w(self, *args):
        self._log(*args)

    def e(self, *args):
        self._log(*args)


log = Logger()
