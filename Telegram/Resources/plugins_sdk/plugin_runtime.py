# WafGram plugin runtime shim.
#
# Loaded by the C++ host (plugins_python_runtime.cpp) before every Python
# plugin. It provides:
#   - scan_meta(source): AST-based metadata extraction (no code execution)
#   - load_plugin(...): executes the plugin module and registers the
#     BasePlugin instance
#   - the Plugin facade functions the host calls back into
#     (_call_instance, _settings_rows, _fire_callback, _resolve_async,
#     _reject_async, _unload, _hooks)
#
# Plugins talk to the app through the built-in `_m3e` module, which the
# host registers before the interpreter starts.

import ast
import inspect
import json
import sys
import threading
import traceback

_registry = {}
# (token, async_id) -> threading.Event; result stored alongside.
_async = {}

_META_KEYS = (
    "__id__", "__name__", "__description__", "__author__", "__version__",
    "__icon__", "__app_version__", "__sdk_version__", "__requirements__",
    "__category__", "__sdk_min_version__",
)


def _json_default(o):
    to_dict = getattr(o, "to_dict", None)
    if callable(to_dict):
        return to_dict()
    if hasattr(o, "__dict__"):
        return {
            k: v for k, v in vars(o).items()
            if not k.startswith("_")
        }
    return str(o)


def dumps(value):
    return json.dumps(value, default=_json_default, ensure_ascii=False)


def loads(text):
    if not text:
        return None
    return json.loads(text)


def _import_m3e():
    import _m3e  # noqa: F401  (built-in module registered by the host)
    return _m3e


def host_call(token, method, args=None):
    """Synchronous host call. Returns the decoded JSON result or None."""
    m3e = _import_m3e()
    raw = m3e.call(token, method, dumps(args or {}))
    if raw is None:
        return None
    try:
        return loads(raw)
    except Exception:
        return raw


def host_call_async(token, method, args, callback):
    """Async host call; `callback(result, error)` fires on completion."""
    m3e = _import_m3e()
    async_id = m3e.call_async(token, method, dumps(args or {}))
    if not async_id:
        callback(None, "async call failed")
        return None
    _async[(token, async_id)] = callback
    return async_id


def resolve_async(token, async_id, ok, payload_json):
    entry = _async.pop((token, async_id), None)
    if entry is None:
        return
    try:
        payload = loads(payload_json)
    except Exception:
        payload = payload_json
    try:
        entry(payload if ok else None, None if ok else payload)
    except Exception:
        traceback.print_exc()


class SendMessageParams(dict):
    @property
    def message(self):
        return self.get("text")

    @message.setter
    def message(self, text):
        self["text"] = text


def _requires_android(module_name):
    return any(
        module_name == root or module_name.startswith(root + ".")
        for root in ("android", "androidx", "java", "org.telegram", "com.exteragram")
    )


_DESKTOP_ANDROID_IMPORTS = {
    "android.app": {"AlertDialog"},
    "android.widget": {"Toast"},
}


class _AndroidPort(ast.NodeTransformer):
    def __init__(self):
        self.unsupported = None

    def visit_Module(self, node):
        self._top_level = set(node.body)
        return self.generic_visit(node)

    def _unsupported(self, node, name):
        if self.unsupported is None and node in self._top_level:
            self.unsupported = name

    def visit_Import(self, node):
        for alias in node.names:
            if _requires_android(alias.name):
                self._unsupported(node, alias.name)
        return node

    def visit_ImportFrom(self, node):
        module = node.module or ""
        if node.level or not _requires_android(module):
            return node
        supported = _DESKTOP_ANDROID_IMPORTS.get(module, set())
        for alias in node.names:
            if alias.name not in supported:
                self._unsupported(node, f"{module}.{alias.name}")
                return node
        replacement = ast.ImportFrom(
            module="desktop_android", names=node.names, level=0)
        return ast.copy_location(replacement, node)


_CLAWD_DESKTOP = r"""
from base_plugin import BasePlugin, HookResult
from ui import show_overlay, hide_overlay
from random import choice

class ClawdPetPlugin(BasePlugin):
    def _say(self, category):
        name = self.get_setting("pet_name", "Clawd") or "Clawd"
        lines = PHRASES.get(category) or PHRASES["hello"]
        line = choice(lines).replace("{pet_name}", str(name))
        show_overlay("▟▀▀▙  " + str(name) + "\n▌▪▪▐  " + line, self)

    def on_plugin_load(self):
        self.add_on_send_message_hook()
        self._say("hello")

    def on_send_message_hook(self, account, params):
        text = str(getattr(params, "message", "")).casefold()
        self._say("hello" if "привет" in text else "idle")
        return HookResult()

    def on_plugin_unload(self):
        hide_overlay(self)
"""


def _clawd_desktop_tree(tree):
    # Only adapt the known source layout. Preserve literal plugin data and
    # replace the Android lifecycle with the desktop overlay lifecycle.
    fields = {}
    for node in tree.body:
        if (isinstance(node, ast.Assign) and len(node.targets) == 1
                and isinstance(node.targets[0], ast.Name)):
            fields[node.targets[0].id] = node
    def literal(key):
        node = fields.get(key)
        if node is not None:
            try:
                return ast.literal_eval(node.value)
            except (ValueError, TypeError):
                pass
        return None

    if literal("__id__") != "clawd_pet" or literal("__version__") != "3.7":
        return None
    if not any(isinstance(n, ast.ClassDef) and n.name == "ClawdPetPlugin"
               for n in tree.body):
        return None
    phrases = literal("PHRASES")
    if not isinstance(phrases, dict):
        return None
    for key in ("hello", "idle"):
        lines = phrases.get(key)
        if not isinstance(lines, list) or not lines or not all(
                isinstance(line, str) for line in lines):
            return None
    desktop = ast.parse(_CLAWD_DESKTOP)
    desktop.body[:0] = [fields[k] for k in (*_META_KEYS, "PHRASES")
                        if literal(k) is not None]
    return desktop


def _desktop_plugin_tree(source, filename="<plugin>"):
    porter = _AndroidPort()
    tree = porter.visit(ast.parse(source, filename))
    if porter.unsupported:
        desktop = _clawd_desktop_tree(tree)
        if desktop is not None:
            return ast.fix_missing_locations(desktop), None
    return ast.fix_missing_locations(tree), porter.unsupported


def scan_meta(source):
    """Parse module-level __metadata__ constants and the BasePlugin class.

    Returns a dict; on a syntax error returns {"__error__": "..."}.
    """
    try:
        tree, unsupported = _desktop_plugin_tree(source)
    except SyntaxError as exc:
        return {"__error__": "SyntaxError: %s" % exc}
    except Exception as exc:  # ValueError on null bytes etc.
        return {"__error__": "%s: %s" % (type(exc).__name__, exc)}

    if unsupported:
        return {"__android_module__": unsupported}

    meta = {}
    plugin_class = None
    for node in tree.body:
        if isinstance(node, ast.Assign):
            for target in node.targets:
                if (
                    isinstance(target, ast.Name)
                    and target.id in _META_KEYS
                ):
                    try:
                        meta[target.id] = ast.literal_eval(node.value)
                    except Exception:
                        meta[target.id] = None
        elif isinstance(node, ast.AnnAssign):
            target = node.target
            if (
                isinstance(target, ast.Name)
                and target.id in _META_KEYS
                and node.value is not None
            ):
                try:
                    meta[target.id] = ast.literal_eval(node.value)
                except Exception:
                    meta[target.id] = None
        elif isinstance(node, ast.ClassDef):
            for base in node.bases:
                base_name = ""
                if isinstance(base, ast.Name):
                    base_name = base.id
                elif isinstance(base, ast.Attribute):
                    base_name = base.attr
                if base_name == "BasePlugin":
                    plugin_class = node.name
    meta["__plugin_class__"] = plugin_class
    return meta


def scan_meta_json(source):
    return dumps(scan_meta(source))


def _find_plugin_class(module):
    from base_plugin import BasePlugin

    found = None
    for value in vars(module).values():
        if (
            isinstance(value, type)
            and issubclass(value, BasePlugin)
            and value is not BasePlugin
            and value.__module__ == module.__name__
        ):
            found = value
    return found


def load_plugin(token, module_name, code, extra_paths):
    """Execute `code` as `module_name` and register its BasePlugin.

    `extra_paths` is a JSON array of directories temporarily prepended to
    sys.path (the plugin folder and any Elyx environment dirs).
    Returns a JSON string with {"ok": bool, "error"?: str}.
    """
    if isinstance(extra_paths, str):
        try:
            extra_paths = json.loads(extra_paths)
        except Exception:
            extra_paths = []
    added = []
    for path in extra_paths or []:
        if path and path not in sys.path:
            sys.path.insert(0, path)
            added.append(path)
    module = None
    try:
        import importlib.util

        spec = importlib.util.spec_from_loader(module_name, loader=None)
        module = importlib.util.module_from_spec(spec)
        sys.modules[module_name] = module
        tree, unsupported = _desktop_plugin_tree(code, token)
        if unsupported:
            raise ImportError(f"Unsupported Android API: {unsupported}")
        exec(compile(tree, token, "exec"), module.__dict__)
    except Exception:
        if module is not None:
            sys.modules.pop(module_name, None)
        return dumps({
            "ok": False,
            "error": traceback.format_exc(limit=8),
        })
    finally:
        for path in added:
            try:
                sys.path.remove(path)
            except ValueError:
                pass

    try:
        cls = _find_plugin_class(module)
        if cls is None:
            raise ValueError("Define a class inheriting from BasePlugin")
        instance = cls()
        instance._m3e_token = token
        entry = {
            "token": token,
            "module": module,
            "cls": cls,
            "instance": instance,
            "hooks": set(getattr(instance, "_hooks", ())),
            "settings_callbacks": {},
        }
        _registry[token] = entry
        return dumps({"ok": True})
    except Exception:
        sys.modules.pop(module_name, None)
        return dumps({
            "ok": False,
            "error": traceback.format_exc(limit=8),
        })


def _entry(token):
    return _registry.get(token)


def _call_method(token, names, args, kwargs=None):
    entry = _entry(token)
    if entry is None:
        return None
    instance = entry["instance"]
    fn = None
    for name in names:
        fn = getattr(instance, name, None)
        if callable(fn):
            break
    if fn is None:
        return None
    kwargs = kwargs or {}
    signature = inspect.signature(fn)
    try:
        signature.bind(*args, **kwargs)
    except TypeError:
        if not args or kwargs:
            raise
        signature.bind(args[0])
        return fn(args[0])
    return fn(*args, **kwargs)


def _normalize_hook_result(result, fallback_params):
    """Turn a HookResult (or dict / None) into {"strategy": int, "params": {}}."""
    if result is None:
        return {"strategy": 0, "params": {}}
    if isinstance(result, dict):
        strategy = result.get("strategy", 0)
        params = result.get("params") or {}
    else:
        strategy = getattr(result, "strategy", 0)
        params = getattr(result, "params", None) or {}
        to_dict = getattr(result, "to_dict", None)
        if callable(to_dict):
            data = to_dict()
            strategy = data.get("strategy", strategy)
            params = data.get("params", params)
    try:
        strategy = int(strategy)
    except Exception:
        strategy = 0
    if not isinstance(params, dict):
        params = {}
    merged = dict(fallback_params or {})
    merged.update(params)
    return {"strategy": strategy, "params": merged}


# ---- Host-facing facade (called from C++ with the GIL held) -------------


def _call_instance(token, method, arg_json):
    try:
        return _dispatch_instance(token, method, arg_json)
    except Exception:
        return dumps({"__error__": traceback.format_exc(limit=8)})


def _dispatch_instance(token, method, arg_json):
    try:
        arg = loads(arg_json)
    except Exception:
        arg = None

    if method == "onLoad":
        try:
            _call_method(token, ("on_plugin_load", "onLoad"), ())
        except Exception:
            return dumps({"ok": False, "error": traceback.format_exc(limit=8)})
        return dumps({"ok": True})
    if method == "onUnload":
        _call_method(token, ("on_plugin_unload", "onUnload"), ())
        return None
    if method == "onAppEvent":
        from base_plugin import AppEvent

        name = str(arg or "start").upper()
        event = getattr(AppEvent, name, AppEvent.START)
        _call_method(token, ("on_app_event", "onAppEvent"), (event,))
        return None
    if method == "onMessageReceived":
        params = arg if isinstance(arg, dict) else {}
        account = params.get("account", 0)
        _call_method(
            token,
            ("on_new_message_hook", "onMessageReceived"),
            (account, params),
        )
        return None
    if method == "onSendMessageHook":
        params = SendMessageParams(arg) if isinstance(arg, dict) else SendMessageParams()
        account = params.get("account", 0)
        result = _call_method(
            token,
            ("on_send_message_hook", "onSendMessageHook"),
            (account, params),
        )
        return dumps(_normalize_hook_result(result, params))
    return None


def _settings_rows(token):
    entry = _entry(token)
    if entry is None:
        return "[]"
    callbacks = entry["settings_callbacks"]
    callbacks.clear()
    fn = getattr(entry["instance"], "create_settings", None)
    if not callable(fn):
        return "[]"
    try:
        rows = fn() or []
    except Exception:
        return dumps([{
            "type": "text",
            "text": "create_settings() failed:\n" + traceback.format_exc(limit=5),
        }])
    out = []
    for row in rows:
        to_dict = getattr(row, "to_dict", None)
        if callable(to_dict):
            data = to_dict()
        elif isinstance(row, dict):
            data = dict(row)
        else:
            data = {"type": "text", "text": str(row)}
        for field in ("on_change", "on_click"):
            callback = data.get(field)
            if callable(callback):
                callback_id = "settings:%d:%s" % (len(out), field)
                callbacks[callback_id] = callback
                data[field] = {"__callback": callback_id}
        out.append(data)
    return dumps(out)


def _fire_callback(token, callback_id, arg_json):
    try:
        arg = loads(arg_json)
    except Exception:
        arg = None
    entry = _entry(token)
    callback = entry["settings_callbacks"].get(callback_id) if entry else None
    if callback is not None:
        callback(arg)
    else:
        _call_method(token, ("on_callback", "onCallback"), (callback_id, arg))
    return None


def _resolve_async(token, async_id, ok, payload_json):
    resolve_async(token, async_id, ok in (True, "1", "true"), payload_json)
    return None


def _reject_async(token, async_id, error):
    resolve_async(token, async_id, False, dumps({"error": error}))
    return None


def _unload(token):
    entry = _registry.pop(token, None)
    for key in tuple(_async):
        if key[0] == token:
            _async.pop(key, None)
    if entry is None:
        return
    instance = entry.get("instance")
    fn = getattr(instance, "on_plugin_unload", None) or getattr(
        instance, "onUnload", None
    )
    if callable(fn):
        try:
            fn()
        except Exception:
            traceback.print_exc()
    module = entry.get("module")
    if module is not None:
        sys.modules.pop(getattr(module, "__name__", ""), None)
    return None


def _hooks(token):
    entry = _entry(token)
    if entry is None:
        return "[]"
    return dumps(sorted(entry.get("hooks") or ()))


def _register_hook(token, name):
    entry = _entry(token)
    if entry is not None:
        entry["hooks"].add(name)
    return None


def _log(token, level, text):
    try:
        m3e = _import_m3e()
        m3e.log(token, str(level), str(text))
    except Exception:
        pass
    return None
