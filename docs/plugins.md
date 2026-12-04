# WafGram plugin development

Create a plugin as a UTF-8 JavaScript (`.js`) or Python (`.py`) file. The examples below use WafGram’s built-in SDK and work as standalone files.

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

## Show an overlay

For a persistent text label in the WafGram window, use `ui.showOverlay(text)` in JavaScript or `from ui import show_overlay, hide_overlay` in Python. Call `show_overlay(text, plugin=self)` from your Python plugin. Pass new text to update the label, and call `ui.hideOverlay()` or `hide_overlay(plugin=self)` to remove it.

## Change the chat wallpaper

Use these methods from an enabled plugin callback after WafGram has opened a chat window:

- JavaScript: `ui.setWallpaper(path)` and `ui.resetWallpaper()`.
- Python: `from ui import set_wallpaper, reset_wallpaper`, then call `set_wallpaper(path, plugin=self)` or `reset_wallpaper(plugin=self)`.

Pass an absolute path to a local image, such as a PNG or JPEG. These calls affect the default wallpaper for the current theme mode. Individual chats with a custom wallpaper keep their own background. You can also change or restore the wallpaper in **WafGram Settings → Appearance → Chat wallpaper**.

## Troubleshooting

- If a plugin fails to load, open **Plugin log** from the Plugins page. Check the filename and error message, then reload after fixing the installed copy.
- WafGram has limited compatibility with Android plugins. Android views and `WindowManager` overlays need to be rewritten using the desktop SDK. Use the text overlay API above for a text label.
- If a plugin interferes with startup, launch WafGram with `-no-plugins`, then disable or remove the plugin.

For more examples and APIs, see the [Python SDK](https://github.com/wafuv/WafGram/tree/main/Telegram/Resources/plugins_sdk), the [JavaScript bridge](https://github.com/wafuv/WafGram/blob/main/Telegram/SourceFiles/plugins/plugins_bridge.cpp), and the [bundled examples](https://github.com/wafuv/WafGram/blob/main/Telegram/SourceFiles/plugins/plugins_manager.cpp).
