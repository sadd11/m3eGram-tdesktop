# WafGram plugin SDK - client utilities (requests, sending messages).
#
# Thin wrappers over the host bridge. Everything runs through
# plugin_runtime.host_call / host_call_async.

import json

import plugin_runtime


def _token():
    # The token is stored on the plugin instance; helpers below are usually
    # called with the plugin passed explicitly or bound in plugin code via
    # `from client_utils import ...` inside methods - so resolve it from the
    # caller's frame when possible.
    import inspect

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


def _call(method, args=None, plugin=None):
    token = getattr(plugin, "_m3e_token", None) or _token()
    return plugin_runtime.host_call(token, method, args or {})


def _call_async(method, args, callback, plugin=None):
    token = getattr(plugin, "_m3e_token", None) or _token()
    return plugin_runtime.host_call_async(token, method, args or {}, callback)


class Future:
    """Minimal future returned by async helpers."""

    def __init__(self):
        import threading

        self._event = threading.Event()
        self._result = None
        self._error = None

    def _set(self, result, error):
        self._result = result
        self._error = error
        self._event.set()

    def result(self, timeout=None):
        self._event.wait(timeout)
        if self._error is not None:
            raise RuntimeError(str(self._error))
        return self._result

    def done(self):
        return self._event.is_set()


def _future_call(method, args, plugin=None):
    future = Future()
    _call_async(
        method,
        args,
        lambda result, error: future._set(result, error),
        plugin=plugin,
    )
    return future


# ---- account ----------------------------------------------------------------


def account(plugin=None):
    """Active account index (0-based)."""
    return _call("client.account", plugin=plugin)


# ---- messages ---------------------------------------------------------------


def send_text(peer_id, text, plugin=None):
    """Send a text message to a peer.

    peer_id uses the bot-api style signed id (positive = user,
    <= -1000000000000 = channel, otherwise = chat).
    """
    return _call(
        "client.sendText",
        {"peerId": peer_id, "text": text},
        plugin=plugin,
    )


def send_to_current_chat(text, plugin=None):
    """Send a text message to the chat open in the active window."""
    return _call(
        "client.sendToCurrentChat",
        {"text": text},
        plugin=plugin,
    )


# ---- http --------------------------------------------------------------------


def http_get(url, headers=None, plugin=None):
    return _future_call(
        "http.get",
        {"url": url, "headers": headers or {}},
        plugin=plugin,
    )


def http_post(url, body=None, json_body=None, headers=None, plugin=None):
    args = {"url": url, "headers": headers or {}}
    if json_body is not None:
        args["json"] = json_body
    elif body is not None:
        args["body"] = body
    return _future_call("http.post", args, plugin=plugin)


def request(method, url, **kwargs):
    """requests-like helper: request("GET", url).result() -> {status, body}."""
    method = str(method).lower()
    if method == "get":
        return http_get(url, kwargs.get("headers"), kwargs.get("plugin"))
    return http_post(
        url,
        kwargs.get("data"),
        kwargs.get("json"),
        kwargs.get("headers"),
        kwargs.get("plugin"),
    )


get = lambda url, **kw: http_get(url, kw.get("headers"), kw.get("plugin"))
post = lambda url, **kw: http_post(
    url, kw.get("data"), kw.get("json"), kw.get("headers"), kw.get("plugin")
)
