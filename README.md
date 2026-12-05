# WafGram

**Telegram Desktop with a Material Design 3 Expressive interface.**

WafGram is an unofficial fork of [Telegram Desktop](https://github.com/telegramdesktop/tdesktop) with an interface redesigned around Material Design 3 Expressive. Builds run on GitHub Actions.

> WafGram is an experimental third-party client. It has no affiliation with or endorsement from Telegram FZ-LLC.
> You need your own `api_id` and `api_hash`, available for free under *API development tools* at <https://my.telegram.org>.

## What changed

**Shapes and components**

- The chat list uses pill shapes for selected and hovered chats. Chat folder tabs use tinted pills.
- The message field is pill-shaped. Dialogs, settings, profiles, calls, the editor, payments, and other screens share a set of corner radii (8, 12, 16, 20, and 28).
- Material 3 switches measure 52×32. Menus and settings lists use pill-shaped items, and menus, toasts, and tooltips have rounded corners.
- Incoming message notifications use rounded cards.
- Corner radii are capped at half the smaller dimension where oversized radii previously caused gaps or stripes, including bot buttons, timestamps, topic tabs, and top bars.

**Blur and live background**

- Dialogs, settings, and the main menu use a blurred snapshot of the window as their backdrop.
- Sticker and GIF previews have a blurred background.
- On Windows, the **Live background (real-time blur)** toggle below the interface scale slider in Settings makes the media viewer translucent and blurs what is behind the window.
- Link buttons in the media viewer are easier to read on dark backgrounds.

**Icons**

- 579 interface icons use [Material Symbols](https://github.com/google/material-design-icons) (Rounded). The 1×, 2×, and 3× variants total 1,737 PNGs and retain the original icon dimensions.
- The taskbar, window, and Windows executable use the WafGram app icon.

## Builds

GitHub Actions produces binaries and attaches them to each run as artifacts.

| Platform | Workflow | Trigger | Artifact |
|---|---|---|---|
| Windows x64 | `build-windows.yml` | Manual (*Run workflow*) | `WafGram-win64` |
| Linux x64 | `build-linux.yml` | Push to `main` | `WafGram-linux` |

A Windows build can take around five hours when Qt, FFmpeg, OpenSSL, and other dependencies are built from scratch.

Before your first build, add `TDESKTOP_API_ID` and `TDESKTOP_API_HASH` as repository secrets under *Settings → Secrets and variables → Actions*.

## Plugin development

See the [plugin development guide](docs/plugins.md) for JavaScript and Python examples, installation steps, and the complete SDK API reference.

## Repository layout

- `Telegram/SourceFiles` contains the client source and WafGram changes.
- `Telegram/lib_ui` is a submodule. CI applies `patches/lib-ui-md3.patch` to the pinned submodule commit to update styles and widgets.
- `tools/m3e_icons` contains the icon generator and `mapping.json`, which maps Telegram icons to Material Symbols. See [the icon generator README](tools/m3e_icons/README.md).
- `patches/README.md` lists the changes by file.

### Regenerate the `lib_ui` patch

```powershell
git clone https://github.com/desktop-app/lib_ui.git lib_ui-work
cd lib_ui-work
git checkout <commit pinned by Telegram/lib_ui>
git apply ..\patches\lib-ui-md3.patch
# Make your changes.
git add -A
git diff --cached <pinned commit> --output=..\patches\lib-ui-md3.patch
git apply --check ..\patches\lib-ui-md3.patch   # Run on a clean checkout.
```

### Regenerate icons

```powershell
pip install pillow
cd tools\m3e_icons
python generate.py --apply        # Interface icons
python make_app_icon.py --apply   # App icon
python generate.py --restore      # Restore the original icons
```

## License

WafGram uses the GPLv3 with the OpenSSL exception, following Telegram Desktop. See [LICENSE](LICENSE).

The [upstream Telegram Desktop README](docs/README.upstream.md) lists third-party components. Local build instructions are available for [Windows](docs/building-win.md), [macOS](docs/building-mac.md), and [Linux](docs/building-linux.md).
