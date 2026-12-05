# WafGram plugin development

Create a plugin as a UTF-8 JavaScript (`.js`) or Python (`.py`) file. The examples below use WafGram’s built-in SDK and work as standalone files.

[Jump to the message sending examples](#send-messages).

## Install and test

1. Save one of the examples below using the filename shown.
2. In WafGram, open **Settings → WafGram Settings → Plugins**. Choose **Install plugin from file…**, select the file, then enable the plugin if its switch is off. Python plugins may download the Python runtime the first time you enable one.
3. Test in **Saved Messages**. Type the command for your example and press Send. The hook shows a local toast and cancels sending the command.
4. After changing a file, open **Open plugins folder**, edit the installed copy, then choose **Reload plugins**.

## JavaScript

Save as `hello_js.js`, then try `.hello-js`. Give each plugin a unique ID in `Plugin.register()`.

```js
class HelloPlugin extends Plugin.Base {
  onLoad() {
    this.addOnSendMessageHook();
  }

  onSendMessageHook(params) {
    if (params.text?.trim() !== ".hello-js") return HookResult();
    ui.showToast("Hello from JavaScript!");
    return HookResult({ strategy: HookStrategy.Cancel });
  }
}

Plugin.register({
  id: "hello_js",
  name: "Hello (JavaScript)",
  version: "1.0.0",
  description: "Shows a toast for .hello-js",
  author: "Your name",
}, new HelloPlugin());
```

## Python

Save as `hello_python.py`, then try `.hello-py`. Declare metadata at module level and subclass `BasePlugin`. WafGram supplies `base_plugin` and `ui` when it loads the file.

```python
from base_plugin import BasePlugin, HookResult, HookStrategy
from ui import show_toast

__id__ = "hello_python"
__name__ = "Hello (Python)"
__version__ = "1.0.0"
__description__ = "Shows a toast for .hello-py"
__author__ = "Your name"


class HelloPlugin(BasePlugin):
    def on_plugin_load(self):
        self.add_on_send_message_hook()

    def on_send_message_hook(self, account, params):
        if (params.get("text") or "").strip() != ".hello-py":
            return HookResult()
        show_toast("Hello from Python!", plugin=self)
        return HookResult(strategy=HookStrategy.CANCEL)
```

## API reference

[Plugin manager and package formats](#plugin-manager-and-package-formats) · [What plugins can change](#what-plugins-can-change) · [Execution and event scope](#execution-and-event-scope) · [JavaScript host bridge](#javascript-host-bridge)

[Lifecycle](#registration-and-lifecycle) · [Hooks](#message-hooks) · [Settings rows](#settings-rows) · [Storage](#settings-and-storage) · [Window and clipboard](#window-and-clipboard) · [Send messages](#send-messages) · [HTTP](#http-and-asynchronous-results) · [Files](#python-file-helpers) · [Logging and compatibility](#logging-and-compatibility)

## Registration and lifecycle

- JavaScript registers one instance with `Plugin.register(meta, instance)`. Extend `Plugin.Base` to inherit the hook and settings helpers. Metadata keys are `id`, `name`, `description`, `author`, `version` and `icon`.
- Python subclasses `base_plugin.BasePlugin`. Set literal module-level values for `__id__`, `__name__`, `__description__`, `__author__`, `__version__` and `__icon__`. If omitted, the ID defaults to the filename stem and the name defaults to the ID. The metadata scanner also recognizes `__app_version__`, `__sdk_version__`, `__requirements__`, `__category__` and `__sdk_min_version__`. The desktop loader currently uses only the six display fields.
- `onLoad()` / `on_plugin_load()` runs when the plugin is enabled. Register message hooks here.
- `onUnload()` / `on_plugin_unload()` runs when the plugin is unloaded. Use it to clean up work started by the plugin.
- `onAppEvent(event)` / `on_app_event(event)` receives `AppEvent.Start` / `AppEvent.START` after load. JavaScript defines the strings `start`, `stop`, `pause` and `resume`. Python defines `START=0`, `STOP=1`, `PAUSE=2` and `RESUME=3`. The desktop manager currently dispatches only the start event.
- `createSettings()` / `create_settings()` returns the rows for the plugin's settings page. See [Settings rows](#settings-rows).

The installer also accepts JavaScript ZIP bundles named `.jplugin`. It installs `plugin.js`, `main.js` or the first matching `.js` entry as a single script. Python accepts `.py` and `.plugin` source files and `.elyx` and `.eaf` packages. Use the standalone formats for the examples in this guide.

## Message hooks

### Before sending

Enable the hook in JavaScript with `this.addOnSendMessageHook()` and implement `onSendMessageHook(params)`. In Python call `self.add_on_send_message_hook()` and implement `on_send_message_hook(account, params)`.

The payload contains `account` (the zero-based index), `text`, `peerId`, `peerType` (`user`, `chat` or `channel`) and `replyTo` (message ID or `0`). Python also exposes `params.message` as an alias for `params["text"]`. Hook IDs use WafGram's internal representation. The sending helpers below take Bot API IDs.

Return `HookResult({ strategy, params })` in JavaScript or `HookResult(strategy=..., params=...)` from Python's `base_plugin`. Each strategy has the same numeric value in both languages.

- `Default` / `PASS` or `DEFAULT` (`0`) leaves the message unchanged and continues the chain. This is the default for `HookResult()`.
- `Cancel` / `CANCEL` (`1`) stops the send.
- `Modify` / `MODIFY` (`2`) applies a nonempty replacement `params.text` and continues the chain.
- `ModifyFinal` / `MODIFY_FINAL` or `FINAL` (`3`) applies the same replacement rule and skips the remaining hooks.

Python also accepts a dict with `strategy` and `params`, or `None` to pass through. `HookResult.to_dict()` exposes those two fields. Return promptly and synchronously. The host consumes the replacement text, so extra result fields cannot change recipients, replies or attachments.

### When a new message is reported

Implement `onMessageReceived(message)` in JavaScript. No registration is required. In Python call `self.add_on_new_message_hook()` at load time and implement `on_new_message_hook(account, params)`.

The payload contains `account`, `msgId`, `peerId`, `peerType`, `senderId`, `text`, `date` (Unix seconds) and `out` (whether the message is outgoing). Service messages are omitted. This callback observes the message and its return value is ignored.

## Settings rows

JavaScript returns row objects from `createSettings()`. Python returns dicts with the same fields or row objects from `ui.settings`.

- `header` / `Header(text="")` displays a section heading.
- `divider` / `Divider()` displays a separator.
- `text` / `Text(text="", on_click=callback)` displays an action row. `on_click(value)` receives an empty argument value (`null` / `None`).
- `switch` / `Switch(key, text="", default=False, on_change=callback)` stores a boolean.
- `selector` / `Selector(key, text="", items=[...], default=0, on_change=callback)` stores a zero-based item index. In Python, `options` is an alias for `items`.
- `input` / `Input(key, text="", default=None, hint="", on_change=callback)` stores a string. `hint` is the placeholder.
- `edittext` / `EditText(key, ...)` uses the same fields as `input` with a taller control.

Set the JavaScript row discriminator with `type`. Fields are snake case in both languages. WafGram saves a value under `key` before calling `on_change(value)`. Input callbacks may run on each edit. The Python aliases `HeaderRow`, `TextRow`, `InputRow`, `SwitchRow` and `SelectorRow` are also available in `ui.settings`. Row objects expose `to_dict()`. The Python constructors accept `subtext` on several row types, but the desktop settings renderer currently ignores it.

## Settings and storage

- JavaScript uses `this.getSetting(key, fallback)` and `this.setSetting(key, value)` for settings. Use `storage.get(key, fallback)` and `storage.set(key, value)` for separate plugin data.
- Python uses `self.get_setting(key, default=None)`, `self.set_setting(key, value)`, `self.get_storage(key, default=None)` and `self.set_storage(key, value)`.
- Both stores are scoped to the installed plugin. Use JSON-compatible values such as strings, numbers, booleans, arrays/lists and objects/dicts. Setters persist values across reloads.

## Window and clipboard

Python functions in this section are in `ui`. They accept an optional `plugin=self` keyword. Pass it explicitly when invoking a helper outside a bound plugin method.

- `ui.showToast(text)` or `ui.bulletin(text)` / `show_toast(text)` displays a transient notification.
- `ui.showAlert({text, title})` / `show_alert(text, title="")` opens an informational dialog.
- `ui.showConfirm({text, title, confirmText, cancelText})` / `show_confirm(text, title="", confirm_text="", cancel_text="")` returns a JavaScript promise or Python `Future`. The result is `true` / `True` when confirmed and `false` / `False` when cancelled.
- `ui.showOverlay(text)` / `show_overlay(text)` displays one plain-text label per plugin in the active WafGram window. Calling it again replaces the text. The host keeps up to 512 characters. Empty text removes it, as do `ui.hideOverlay()` / `hide_overlay()`.
- `ui.setWallpaper(path)` / `set_wallpaper(path)` changes the default chat wallpaper for the current theme mode. Pass an absolute path to a readable image, such as PNG or JPEG. Chats with their own wallpapers keep them.
- `ui.resetWallpaper()` / `reset_wallpaper()` restores the built-in Telegram wallpaper for that mode. Both wallpaper calls return true on success and raise on failure. Call them after the plugin is loaded and a chat window is open.
- Python `clipboard_copy(text)` copies plain text to the system clipboard. The JavaScript SDK has no clipboard wrapper.

## Send messages

The desktop SDK sends plain text through your signed-in WafGram account. Call the send method from a plugin callback while an account is active. These methods initiate a send and leave your draft in place. They return no message ID or delivery acknowledgement.

### Send to the open chat

Install and enable either example below. Open **Saved Messages** first, then open that plugin's settings and click **Send test message**. Each click sends one real message to the chat open in the active window. The plugin sends nothing on load.

**JavaScript · `send_example.js`**

```js
class SendExample extends Plugin.Base {
  createSettings() {
    return [{
      type: "text",
      text: "Send test message",
      on_click: () => client.sendToCurrentChat("Hello from WafGram JavaScript!"),
    }];
  }
}

Plugin.register({ id: "send_example_js", name: "Send example (JavaScript)" },
                new SendExample());
```

**Python · `send_example.py`**

```python
from base_plugin import BasePlugin
from client_utils import send_to_current_chat
from ui.settings import Text

__id__ = "send_example_py"
__name__ = "Send example (Python)"


class SendExample(BasePlugin):
    def create_settings(self):
        return [Text("Send test message", on_click=self.send_test)]

    def send_test(self, _value):
        send_to_current_chat("Hello from WafGram Python!", plugin=self)
```

### Send to a specific chat

Use the same callback, passing the destination's **numeric Bot API chat ID** as the first argument. The chat must already be loaded by the active account. Open it once in WafGram before testing.

```js
client.sendText(peerId, "Hello from a WafGram plugin!");
```

```python
from client_utils import send_text

send_text(peer_id, "Hello from a WafGram plugin!", plugin=self)
```

Replace `peerId` / `peer_id` with the destination ID. For example, raw user ID `123456` uses `123456`, raw basic group ID `123456` uses `-123456`, and raw channel or supergroup ID `123456` uses `-1000000123456`. These are illustrative IDs. A hook's `params.peerId` uses WafGram's internal representation. To reply to whichever chat is currently open, use the open-chat helper instead.

If the send does not appear, check the active account, the open chat or destination ID, and the account's ability to send messages there. Use `client.account()` in JavaScript or `client_utils.account(plugin=self)` in Python to read the active account's zero-based index.

## HTTP and asynchronous results

- JavaScript `http.get(url, {headers})` and `http.post(url, {headers, body, json})` return a promise. Options are optional.
- Python `client_utils.http_get(url, headers=None, plugin=None)` and `http_post(url, body=None, json_body=None, headers=None, plugin=None)` return a `Future`.
- Python also supplies `get(url, headers=..., plugin=...)`, `post(url, data=..., json=..., headers=..., plugin=...)` and `request(method, url, **kwargs)`. Use GET or POST with `request`. It routes any method other than GET to POST.
- Supply a header map of strings. POST sends a nonempty JSON object as `application/json` or a text body as UTF-8. When using JSON, parse the returned body yourself.
- Results contain `status` (HTTP status number) and `body` (UTF-8 text). HTTP failures with a status code still return this object. Check the status yourself. Transport failures reject the promise or raise `RuntimeError` when reading the future.
- Python `Future.done()` tests completion. `Future.result(timeout=None)` waits and raises `RuntimeError` on failure. A timed wait can return `None` before completion. Avoid blocking the UI thread while waiting for a host result, including a confirmation dialog.

## Python file helpers

Import these functions from `file_utils`. They accept `plugin=self` and use the plugin's data directory for relative paths.

- `data_dir()` creates the per-plugin folder on demand and returns its absolute path, or an empty string when unavailable.
- `read(path)` reads UTF-8 text and returns `None` on an I/O error.
- `write(path, content)` writes UTF-8 text or bytes, creates parent folders and returns a boolean for I/O success.
- `exists(path)` returns whether the path exists.
- `list_dir(path="")` returns a sorted list of names, or an empty list when the directory is unavailable.

Keep plugin-owned files under the folder from `data_dir()`. These are filesystem helpers for Python and do not enforce a security sandbox. JavaScript's runtime has no bundled filesystem module or file-helper wrapper.

## Logging and compatibility

- JavaScript `console.log(...args)`, `console.warn(...args)` and `console.error(...args)` write to **Plugin log**. `logger.info`, `logger.debug`, `logger.warning` and `logger.error` are aliases.
- Python `self.logger.debug(*args)`, `info(*args)`, `warning(*args)`, `error(*args)` and `log(*args)` write through the host logger. `base_plugin.Logger(plugin)` is the same logger type.
- Python `hook_utils.safe_call(fn, *args, **kwargs)` returns the function's result or `None` on exception.
- Python `android_utils.run_on_ui_thread(fn, *args, **kwargs)` currently calls the function inline and returns `None` on exception. It does not schedule work onto another thread. `android_utils.Logger(name="plugin")` and `android_utils.log` expose `d`, `i`, `w` and `e` methods that print to Python's standard output.
- The compatibility loader maps `from android.widget import Toast` and `from android.app import AlertDialog` to `desktop_android`. `Toast.makeText(context, text, duration).show()` shows a desktop toast. `LENGTH_SHORT` and `LENGTH_LONG` are accepted constants. `AlertDialog.Builder(context)` supports `setTitle`, `setMessage`, `setPositiveButton(text, listener)`, `setNegativeButton(text, listener)`, `create()` and `show()`. Listeners can be callable or have an `onClick(dialog, which)` method. `which` is `-1` for confirm and `-2` for cancel. Android context and toast duration are compatibility arguments.
- Android views, Java reflection and other Android modules need a desktop rewrite. The public API is documented above. Low-level host dispatch and runtime lifecycle internals can change independently of the SDK.

## Plugin manager and package formats

Open **Settings → WafGram Settings → Plugins**. The manager lists discovered plugins, shows their load status and metadata, and lets you enable or disable each plugin. Open a plugin's row to see its settings when the plugin provides them. Use **Install plugin from file…** to copy a package into the plugins folder. An existing file with the same installed name is kept. Use **Open plugins folder** to edit or replace a plugin you develop, then **Reload plugins** to rescan the folder and restart enabled plugins.

- **JavaScript source (`.js`)** is loaded as one UTF-8 script. Top-level code can run during discovery, including for disabled JavaScript plugins. Keep message sends, requests and other side effects inside enabled callbacks.
- **JavaScript package (`.jplugin`)** is a ZIP provided to the installer. The installer takes a root `plugin.js` or `main.js` when present, otherwise the first matching `.js` entry, and saves the script as `.js`. Other archive contents are not installed. Dropping the original `.jplugin` into the folder skips that extraction step.
- **Python source (`.py`, `.plugin`)** is loaded by embedded CPython. The metadata scanner reads the entry file before executing it. If the interpreter is absent, WafGram downloads a desktop runtime when the first Python plugin is enabled and may show filename-based metadata until the runtime is available.
- **Python ZIP package** can use the `.plugin` extension. The loader extracts the archive and prefers a root `main.py` or `plugin.py`, otherwise it uses the first Python entry. Package and plugin-folder modules can be imported during loading.
- **Elyx and EAF (`.elyx`, `.eaf`)** are extracted packages. Use a root `main.py` or set `main: src/main.py` in a root `refmap.yml`. The extracted root, `src` and `_vendor` are on the Python import path during loading. Wheels from the package root or `wheels/` are extracted into `_vendor`. Include dependencies compatible with the desktop OS and bundled Python. Metadata requirements do not install dependencies.
- **Persistent data** lives under `tdata/plugins` in the application's working directory. Enablement, settings and storage are keyed by installed filename in `state.json`. Python file helpers use `tdata/plugins/files/<filename-stem>/`. Keeping the installed filename makes existing preferences available after edits and reloads.
- **Recovery** is available through the **Safe mode** switch, which takes effect after a restart, or by starting with `-no-plugins`. When safe mode is active, plugin loading and reloading are skipped. Move a troublesome plugin file out of the plugins folder before returning to normal startup. **Plugin log** shows recent messages and loading errors, with controls to refresh or copy the log.

## What plugins can change

- **Messages** can be observed when added, or intercepted before a text send to replace or cancel it. Plugins can also initiate plain-text sends. See [Message hooks](#message-hooks) and [Send messages](#send-messages).
- **Plugin interface** can show settings rows, toasts, alerts, confirmation dialogs and a plain-text window overlay. Overlay text is scoped to the plugin and removed on unload. See [Settings rows](#settings-rows) and [Window and clipboard](#window-and-clipboard).
- **Chat appearance** can be changed through the default wallpaper of the active theme mode. The API supports setting a local image and restoring Telegram's default wallpaper.
- **Data and integrations** include per-plugin settings and storage, HTTP GET and POST, desktop clipboard writes and Python file helpers. The host also exposes the active account index.
- **Additional capabilities without a desktop SDK API** include sending files, editing or deleting messages, searching or enumerating chat history, reading the clipboard, and adding native menu entries, custom widgets or interactive overlays. Loading an Android package does not add Android views, sensors, Java reflection or Telegram Android classes to the desktop runtime.

## JavaScript host bridge

The JavaScript SDK wraps most host operations. Two operations exposed by the host have no named JavaScript wrapper. For those, the current implementation provides the global `__hostCall(method, args)`. This is a lower-level interface. Prefer the named SDK helpers wherever they exist.

- `__hostCall("ui.clipboardCopy", {text: "Text to copy"})` writes text to the clipboard, matching Python's `ui.clipboard_copy()`.
- `__hostCall("files.dataDir", {})` returns the plugin's data directory path or an error object. QuickJS has no bundled filesystem module to open that path.
- The raw JavaScript bridge returns errors as `{__error: "message"}`. Some void-returning JavaScript helpers discard this response. In Python, raw host errors use `__error__`. The wallpaper helpers raise on error in both SDKs. Internal promise registration and runtime callbacks are implementation details.

## Execution and event scope

- JavaScript plugins use QuickJS. A synchronous dispatch has a 2-second budget and a 32 MiB runtime memory limit. The bridge limits serialized values to 8 levels, 4,096 array items and 256 object keys. Use short callbacks and the asynchronous HTTP API for network requests.
- Python plugins share an embedded interpreter and can use Python's standard library. Run only plugins you trust. Keep time-consuming work out of UI callbacks, and pass `plugin=self` when a helper needs to resolve the calling plugin from another context.
- The receive hook reports ordinary messages newly added to a loaded account's session and can report outgoing messages as well. Use `out` to distinguish them. It is an event stream, with no history query.
- Plugin-initiated sends go through the same outgoing hook chain. For a replacement, return `Modify` / `MODIFY` from your hook. Calling a send helper directly from that hook can re-enter it. To issue an independent send, use a settings action or another callback.
- On unload, clean up any work you started. For Python, stop your own workers and timers. The desktop manager sends the start event after load and uses the unload callback for teardown.

## Troubleshooting

- If a plugin fails to load, open **Plugin log** from the Plugins page. Check the filename and error message, then reload after fixing the installed copy.
- WafGram has limited compatibility with Android plugins. Android views and `WindowManager` overlays need to be rewritten using the desktop SDK. Use the text overlay API above for a text label.
- If a plugin interferes with startup, use the [recovery steps](#plugin-manager-and-package-formats).

For more examples and APIs, see the [Python SDK](https://github.com/wafuv/WafGram/tree/main/Telegram/Resources/plugins_sdk), the [JavaScript bridge](https://github.com/wafuv/WafGram/blob/main/Telegram/SourceFiles/plugins/plugins_bridge.cpp), and the [bundled examples](https://github.com/wafuv/WafGram/blob/main/Telegram/SourceFiles/plugins/plugins_manager.cpp).
