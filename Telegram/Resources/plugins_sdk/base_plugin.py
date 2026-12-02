# m3eGram plugin SDK - base plugin class, hook results and enums.
#
# Plugins import this module (it ships inside the app's plugin SDK folder,
# which is on sys.path while a plugin is being loaded):
#
#     from base_plugin import AppEvent, BasePlugin, HookResult, HookStrategy
#
# Metadata is declared as plain module-level constants, exactly like in
# exteraGram plugins.

import enum
import json

import plugin_runtime


class AppEvent(enum.IntEnum):
    START = 0
    STOP = 1
    PAUSE = 2
    RESUME = 3


class HookStrategy(enum.IntEnum):
    PASS = DEFAULT = 0
    CANCEL = 1
    MODIFY = 2
    FINAL = MODIFY_FINAL = 3


class HookResult:
    """Return value of message hooks.

    strategy: HookStrategy (default PASS = do nothing)
    params:   dict of fields to merge back into the hook params
              (e.g. {"text": "new text"} for the send-message hook)
    """

    def __init__(self, strategy=HookStrategy.PASS, params=None):
        self.strategy = strategy
        self.params = params or {}

    def to_dict(self):
        return {
            "strategy": int(self.strategy),
            "params": self.params,
        }


class Logger:
    def __init__(self, plugin):
        self._plugin = plugin

    def _token(self):
        return getattr(self._plugin, "_m3e_token", "")

    def _log(self, level, *args):
        text = " ".join(str(a) for a in args)
        plugin_runtime._log(self._token(), level, text)

    def debug(self, *args):
        self._log("debug", *args)

    def info(self, *args):
        self._log("info", *args)

    def warning(self, *args):
        self._log("warning", *args)

    def error(self, *args):
        self._log("error", *args)

    # print() compatibility used by some plugins.
    def log(self, *args):
        self.info(*args)


class BasePlugin:
    """Base class for m3eGram Python plugins.

    Lifecycle (all optional):
        on_plugin_load() / on_plugin_unload()
        on_app_event(event: AppEvent)

    Hooks (enable with add_on_*_hook() inside on_plugin_load):
        on_send_message_hook(account, params) -> HookResult
        on_new_message_hook(account, params)

    Settings:
        create_settings() -> list of row dicts / ui.settings objects
        get_setting(key, default) / set_setting(key, value)
    """

    def __init__(self):
        self.logger = Logger(self)
        self._hooks = set()

    # ---- hook registration -------------------------------------------------

    def add_on_send_message_hook(self):
        self._enable_hook("send_message")

    def add_on_new_message_hook(self):
        self._enable_hook("new_message")

    def _enable_hook(self, name):
        token = getattr(self, "_m3e_token", "")
        if token:
            plugin_runtime._register_hook(token, name)
        self._hooks.add(name)

    # ---- settings / storage -------------------------------------------------

    def get_setting(self, key, default=None):
        token = getattr(self, "_m3e_token", "")
        result = plugin_runtime.host_call(
            token,
            "settings.get",
            {"key": key, "fallback": default},
        )
        return default if result is None else result

    def set_setting(self, key, value):
        token = getattr(self, "_m3e_token", "")
        plugin_runtime.host_call(
            token,
            "settings.set",
            {"key": key, "value": value},
        )

    def get_storage(self, key, default=None):
        token = getattr(self, "_m3e_token", "")
        result = plugin_runtime.host_call(
            token,
            "storage.get",
            {"key": key, "fallback": default},
        )
        return default if result is None else result

    def set_storage(self, key, value):
        token = getattr(self, "_m3e_token", "")
        plugin_runtime.host_call(
            token,
            "storage.set",
            {"key": key, "value": value},
        )

    # ---- menus / misc --------------------------------------------------------

    def create_settings(self):
        return []

    # ---- defaults ------------------------------------------------------------

    def on_plugin_load(self):
        pass

    def on_plugin_unload(self):
        pass

    def on_app_event(self, event):
        pass

    def on_send_message_hook(self, account, params):
        return HookResult()

    def on_new_message_hook(self, account, params):
        pass
