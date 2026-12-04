# WafGram plugin SDK - ui package: dialogs, toasts, settings rows.

import plugin_runtime

from . import settings  # noqa: F401
from .settings import (  # noqa: F401
    Divider,
    Header,
    Input,
    Selector,
    Switch,
    Text,
)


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


def _call(method, args, plugin=None):
    token = _token(plugin)
    return plugin_runtime.host_call(token, method, args or {})


def _call_async(method, args, callback, plugin=None):
    token = _token(plugin)
    return plugin_runtime.host_call_async(
        token, method, args or {}, callback
    )


def _wallpaper_call(method, args, plugin):
    result = _call(method, args, plugin)
    if isinstance(result, dict) and "__error__" in result:
        raise RuntimeError(result["__error__"])
    return result


def set_wallpaper(path, plugin=None):
    """Apply an image file as the default chat wallpaper."""
    return _wallpaper_call("ui.setWallpaper", {"path": str(path)}, plugin)


def reset_wallpaper(plugin=None):
    """Restore the built-in Telegram chat wallpaper."""
    return _wallpaper_call("ui.resetWallpaper", {}, plugin)


def show_overlay(text, plugin=None):
    """Show or update a plain-text overlay inside the active WafGram window."""
    return _call("ui.showOverlay", {"text": text}, plugin)


def hide_overlay(plugin=None):
    """Remove the overlay owned by this plugin."""
    return _call("ui.hideOverlay", {}, plugin)


def show_toast(text, plugin=None):
    return _call("ui.showToast", {"text": text}, plugin)


def show_alert(text, title="", plugin=None):
    return _call("ui.showAlert", {"text": text, "title": title}, plugin)


def show_confirm(text, title="", confirm_text="", cancel_text="",
                 plugin=None):
    """Returns a Future resolving to True/False."""
    from client_utils import Future

    future = Future()
    args = {
        "text": text,
        "title": title,
        "confirmText": confirm_text,
        "cancelText": cancel_text,
    }
    _call_async(
        "ui.showConfirm",
        args,
        lambda result, error: future._set(bool(result), error),
        plugin,
    )
    return future


def clipboard_copy(text, plugin=None):
    return _call("ui.clipboardCopy", {"text": text}, plugin)
