# m3eGram plugin SDK - file helpers.
#
# Plugins get a per-plugin data directory: tdata/plugins/data/<plugin_id>/.
# Paths are plain strings; the host resolves them safely inside the plugin
# sandbox folder.

import os

import plugin_runtime


def _token(plugin=None):
    import inspect

    if plugin is not None:
        return getattr(plugin, "_m3e_token", "")
    frame = inspect.currentframe()
    try:
        while frame is not None:
            self_obj = frame.f_locals.get("self")
            token = getattr(self_obj, "_m3e_token", None)
            if token:
                return token
            frame = frame.f_back
    finally:
        del frame
    return ""


def data_dir(plugin=None):
    """Absolute path of the plugin's private data directory (created)."""
    token = _token(plugin)
    result = plugin_runtime.host_call(token, "files.dataDir", {})
    return result or ""


def read(path, plugin=None):
    full = _resolve(path, plugin)
    if full is None:
        return None
    try:
        with open(full, "r", encoding="utf-8") as f:
            return f.read()
    except OSError:
        return None


def write(path, content, plugin=None):
    full = _resolve(path, plugin)
    if full is None:
        return False
    try:
        os.makedirs(os.path.dirname(full), exist_ok=True)
        mode = "wb" if isinstance(content, (bytes, bytearray)) else "w"
        kwargs = {} if "b" in mode else {"encoding": "utf-8"}
        with open(full, mode, **kwargs) as f:
            f.write(content)
        return True
    except OSError:
        return False


def exists(path, plugin=None):
    full = _resolve(path, plugin)
    return full is not None and os.path.exists(full)


def list_dir(path="", plugin=None):
    full = _resolve(path or ".", plugin)
    if full is None or not os.path.isdir(full):
        return []
    try:
        return sorted(os.listdir(full))
    except OSError:
        return []


def _resolve(path, plugin):
    """Resolve `path` inside the plugin data dir (or as given if absolute
    and already inside it)."""
    if os.path.isabs(path):
        return path
    base = data_dir(plugin)
    if not base:
        return None
    return os.path.normpath(os.path.join(base, path))
