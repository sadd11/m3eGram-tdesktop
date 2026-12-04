/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "plugins/plugins_manager.h"

#include "apiwrap.h"
#include "plugins/plugins_archive.h"
#include "api/api_common.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/launcher.h"
#include "storage/localstorage.h"
#include "data/data_changes.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "data/data_thread.h"
#include "data/data_wall_paper.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "mainwidget.h"
#include "mainwindow.h"
#include "styles/palette.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "settings.h"
#include "ui/boxes/confirm_box.h"
#include "ui/image/image_prepare.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>
#include <QtCore/QRegularExpression>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtWidgets/QLabel>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace Plugins {
namespace {

constexpr auto kExampleFileName = "example.js";
constexpr auto kStateFileName = "state.json";
constexpr auto kLogLinesLimit = 500;
constexpr auto kSafeModePreference = "m3e/plugins/safe-mode";

// WafGram: bot-api style signed peer id -> tdesktop PeerId
// (>= 0: user, <= -1000000000000: channel, otherwise: chat).
[[nodiscard]] PeerId PeerIdFromBotApi(qint64 id) {
	if (id >= 0) {
		return peerFromUser(BareId(id));
	} else if (id <= -1000000000000LL) {
		return peerFromChannel(BareId(-id - 1000000000000LL));
	}
	return peerFromChat(BareId(-id));
}

[[nodiscard]] QString PeerTypeOf(not_null<PeerData*> peer) {
	return peer->isUser()
		? u"user"_q
		: peer->isChannel()
		? u"channel"_q
		: u"chat"_q;
}

[[nodiscard]] QJsonObject ToJsonObject(const QVariant &value) {
	return (value.typeId() == QMetaType::QJsonObject)
		? value.toJsonObject()
		: QJsonObject::fromVariantMap(value.toMap());
}

class OverlayLabel final : public QLabel {
public:
	explicit OverlayLabel(not_null<Ui::RpWidget*> parent)
	: QLabel(parent.get()) {
		setTextFormat(Qt::PlainText);
		setAttribute(Qt::WA_TransparentForMouseEvents);
		setAutoFillBackground(true);
		setMargin(8);
		const auto updateColors = [=] {
			auto colors = palette();
			colors.setColor(QPalette::Window, st::windowBg->c);
			colors.setColor(QPalette::WindowText, st::windowFg->c);
			setPalette(colors);
		};
		updateColors();
		style::PaletteChanged() | rpl::on_next(updateColors, _lifetime);
		parent->sizeValue() | rpl::on_next([=](QSize) {
			reposition();
		}, _lifetime);
	}

	void reposition() {
		const auto available = parentWidget()->size() - QSize(16, 16);
		resize(sizeHint().boundedTo(available.expandedTo(QSize(0, 0))));
		move(std::max(0, parentWidget()->width() - width() - 8), 8);
	}

private:
	rpl::lifetime _lifetime;
};

} // namespace

Manager::Manager() = default;

Manager &Manager::Instance() {
	static auto instance = Manager();
	return instance;
}

QString Manager::pluginsFolder() const {
	return _folder;
}

bool Manager::safeModeActive() const {
	return _safeMode;
}

bool Manager::safeModeOnStartup() const {
	return Core::App().settings().readPref<bool>(kSafeModePreference, false);
}

void Manager::setSafeModeOnStartup(bool enabled) {
	if (safeModeOnStartup() != enabled) {
		Core::App().settings().writePref<bool>(kSafeModePreference, enabled);
		Local::writeSettings();
	}
}

QString Manager::logText() const {
	return _logLines.join(u'\n');
}

void Manager::init() {
	if (_inited) {
		return;
	}
	_inited = true;
	ensureFolder();
	_safeMode = Core::Launcher::Instance().withoutPlugins()
		|| safeModeOnStartup();
	if (_safeMode) {
		return;
	}
	_nam = std::make_unique<QNetworkAccessManager>();

	// WafGram: Python plugin runtime (shared interpreter + bundled SDK).
	const auto sdkFolder = _folder + u"/sdk"_q;
	PythonRuntime::EnsureSdkExtracted(sdkFolder);
	PythonRuntime::SetHostCall(
		[this](const QString &token, const QString &method,
				const QString &argsJson) {
			return hostCallJson(token, method, argsJson);
		});
	QString pythonError;
	if (!PythonRuntime::EnsureRuntime(sdkFolder, &pythonError)
		&& !pythonError.contains(u"not downloaded"_q)) {
		appendLog(u"Python"_q, u"error"_q, pythonError);
		qWarning() << "[plugins] python:" << pythonError;
	}

	writeExample();
	loadState();
	scan();
	loadEnabled();
	// Python plugins whose interpreter is not on disk yet are deferred;
	// ensurePythonRuntime() downloads python-build-standalone on demand.
	for (const auto &descriptor : _descriptors) {
		if (descriptor.python && descriptor.state.enabled) {
			ensurePythonRuntime();
			break;
		}
	}
	subscribeAccounts();
}

void Manager::ensureFolder() {
	_folder = cWorkingDir() + u"tdata/plugins"_q;
	QDir().mkpath(_folder);
}

void Manager::writeExample() {
	const QDir dir(_folder);
	if (!dir.entryList(QStringList(u"*.js"_q), QDir::Files).isEmpty()) {
		return;
	}
	QFile file(dir.filePath(kExampleFileName));
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return;
	}
	file.write(R"JS(
// WafGram example plugin: a port of the exteraGram "Hello World" plugin.
// Rewrites ".hello <name>" into a friendly message.
"use strict";

const DEFAULT_TEMPLATE = "Hello, {name}! 👋";

class HelloWorldPlugin extends Plugin.Base {
	onLoad() {
		this.addOnSendMessageHook();
		console.log("Hello World plugin loaded");
	}

	onSendMessageHook(params) {
		const text = (params.text || "").trim();
		if (!text.startsWith(".hello")) {
			return HookResult();
		}
		let name = text.split(" ").slice(1).join(" ").trim();
		const template = String(this.getSetting("template", DEFAULT_TEMPLATE));
		if (!name) {
			return HookResult({
				strategy: HookStrategy.Modify,
				params: { text: "Usage: .hello <name>" },
			});
		}
		let result = "";
		try {
			result = template.replace("{name}", name);
		} catch (e) {
			result = "Template must contain a {name} placeholder.";
		}
		return HookResult({
			strategy: HookStrategy.Modify,
			params: { text: result },
		});
	}

	createSettings() {
		return [
			{ type: "header", text: "Hello World" },
			{
				type: "input",
				key: "template",
				text: "Message template",
				default: DEFAULT_TEMPLATE,
				subtext: "Use {name} for the name",
			},
		];
	}
}

Plugin.register({
	id: "hello_world",
	name: "Hello World",
	description: "Rewrites .hello commands into a friendly message",
	author: "WafGram",
	version: "1.0.0",
}, new HelloWorldPlugin());
)JS");

	// WafGram: bundled Python example (exteraGram-style). It stays
	// disabled by default; enabling it triggers the on-demand download
	// of the Python runtime.
	if (!QFile::exists(dir.filePath(u"example.py"_q))
		&& dir.entryList(QStringList(u"*.py"_q), QDir::Files).isEmpty()) {
		QFile file(dir.filePath(u"example.py"_q));
		if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			file.write(R"PY(
# WafGram example Python plugin (exteraGram-style).
# Rewrites ".hello <name>" into a friendly message.

from base_plugin import AppEvent, BasePlugin, HookResult, HookStrategy

__id__ = "hello_world_py"
__name__ = "Hello World (Python)"
__description__ = "Rewrites .hello commands into a friendly message"
__author__ = "WafGram"
__version__ = "1.0.0"

DEFAULT_TEMPLATE = "Hello, {name}!"


class HelloWorldPlugin(BasePlugin):
    def on_plugin_load(self):
        self.add_on_send_message_hook()
        self.logger.info("Hello World (Python) plugin loaded")

    def on_app_event(self, event):
        if event == AppEvent.START:
            self.logger.info("app started")

    def create_settings(self):
        from ui.settings import Header, Input
        return [
            Header(text="Hello World"),
            Input(
                key="template",
                text="Message template",
                default=DEFAULT_TEMPLATE,
                subtext="Use {name} for the name",
            ),
        ]

    def on_send_message_hook(self, account, params):
        text = (params.get("text") or "").strip()
        if not text.startswith(".hello"):
            return HookResult()
        name = " ".join(text.split(" ")[1:]).strip()
        template = self.get_setting("template", DEFAULT_TEMPLATE)
        if not name:
            return HookResult(
                strategy=HookStrategy.MODIFY,
                params={"text": "Usage: .hello <name>"},
            )
        try:
            result = template.replace("{name}", name)
        except Exception:
            result = "Template must contain a {name} placeholder."
        return HookResult(
            strategy=HookStrategy.MODIFY,
            params={"text": result},
        )
)PY");
		}
	}
}

void Manager::loadState() {
	QFile file(QDir(_folder).filePath(kStateFileName));
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	const auto root = doc.object();
	for (auto it = root.begin(); it != root.end(); ++it) {
		const auto value = it->toObject();
		auto state = PluginState();
		state.enabled = value.value(u"enabled"_q).toBool();
		state.settings = value.value(u"settings"_q).toObject();
		state.storage = value.value(u"storage"_q).toObject();
		_state.insert_or_assign(it.key(), std::move(state));
	}
}

void Manager::saveState() {
	auto root = QJsonObject();
	for (const auto &descriptor : _descriptors) {
		auto value = QJsonObject();
		value.insert(u"enabled"_q, descriptor.state.enabled);
		value.insert(u"settings"_q, descriptor.state.settings);
		value.insert(u"storage"_q, descriptor.state.storage);
		root.insert(descriptor.fileName, value);
	}
	QFile file(QDir(_folder).filePath(kStateFileName));
	if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
	}
}

void Manager::scan() {
	unloadAll();
	_descriptors.clear();
	const QDir dir(_folder);
	const auto files = dir.entryList(
		QStringList{
			u"*.js"_q, u"*.py"_q, u"*.plugin"_q, u"*.elyx"_q, u"*.eaf"_q },
		QDir::Files,
		QDir::Name);
	for (const auto &fileName : files) {
		auto descriptor = PluginDescriptor();
		descriptor.fileName = fileName;
		if (const auto it = _state.find(fileName); it != _state.end()) {
			descriptor.state = it->second;
		} else if (fileName == kExampleFileName) {
			// The bundled example starts enabled on the very first run so
			// the feature is visible; it can be disabled any time.
			descriptor.state.enabled = true;
		}

		const auto suffix = QFileInfo(fileName).suffix().toLower();
		if (suffix != u"js"_q) {
			scanPythonPlugin(descriptor, dir.filePath(fileName));
			if (descriptor.loadFailed) {
				appendLog(fileName, u"error"_q, descriptor.error);
			}
			_descriptors.push_back(std::move(descriptor));
			continue;
		}

		auto runtime = std::make_unique<Runtime>();
		auto bridge = std::make_unique<Bridge>(runtime.get(), fileName);
		bridge->setState(descriptor.state.settings, descriptor.state.storage);
		bridge->install();
		QFile file(dir.filePath(fileName));
		if (file.open(QIODevice::ReadOnly)) {
			const auto code = file.readAll();
			const DispatchGuard guard(runtime.get());
			const auto base = QFileInfo(fileName).completeBaseName();
			const auto converted = dir.exists(base + u".converted.log"_q);
			const auto hasOriginal = dir.exists(base + u".plugin"_q)
				|| dir.exists(base + u".py"_q);
			if (hasOriginal && !runtime->checkSyntax(code, fileName)) {
				// Prefer the original Python source over a broken converter output.
				continue;
			}
			if (!runtime->eval(code, fileName)) {
				descriptor.loadFailed = true;
				descriptor.error = converted
					? tr::lng_m3e_plugins_conversion_error(tr::now)
					: runtime->lastError();
			}
		} else {
			descriptor.loadFailed = true;
			descriptor.error = u"Cannot read file"_q;
		}
		if (!descriptor.loadFailed) {
			auto info = bridge->registeredInfo();
			if (info.typeId() == QMetaType::QJsonObject) {
				info = info.toJsonObject().toVariantMap();
			}
			const auto map = info.toMap();
			const auto meta = map.value(u"meta"_q).toMap();
			descriptor.meta.id = meta.value(u"id"_q).toString();
			descriptor.meta.name = meta.value(u"name"_q).toString();
			descriptor.meta.description = meta.value(u"description"_q).toString();
			descriptor.meta.author = meta.value(u"author"_q).toString();
			descriptor.meta.version = meta.value(u"version"_q).toString();
			descriptor.meta.icon = meta.value(u"icon"_q).toString();
			if (descriptor.meta.id.isEmpty()) {
				descriptor.meta.id = fileName.chopped(3);
			}
			if (descriptor.meta.name.isEmpty()) {
				descriptor.meta.name = descriptor.meta.id;
			}
			descriptor.hasInstance = map.value(u"hasInstance"_q).toBool();
		}
		if (descriptor.loadFailed) {
			const auto detail = runtime->lastError();
			appendLog(fileName, u"error"_q, detail.isEmpty()
				? descriptor.error
				: detail);
		}
		_descriptors.push_back(std::move(descriptor));
	}
}

void Manager::scanPythonPlugin(
		PluginDescriptor &descriptor,
		const QString &path) {
	descriptor.python = true;
	const auto base = QFileInfo(path).completeBaseName();
	const auto suffix = QFileInfo(path).suffix().toLower();
	auto code = QByteArray();
	QStringList paths{ _folder };

	if (suffix == u"elyx"_q || suffix == u"eaf"_q) {
		const auto destDir = _folder + u"/elyx/"_q + base;
		QString error;
		if (!Archive::ExtractAll(path, destDir, &error)) {
			removeOverlay(descriptor.fileName);
			descriptor.loadFailed = true;
			descriptor.error = error.isEmpty()
				? u"Cannot extract plugin archive"_q
				: error;
			return;
		}
		paths = QStringList{ destDir, destDir + u"/src"_q };
		const auto vendorDir = destDir + u"/_vendor"_q;
		for (const auto &dirName : { QString(), u"wheels"_q }) {
			const auto wheelsDir = dirName.isEmpty()
				? destDir
				: destDir + u'/' + dirName;
			const QDir wheels(wheelsDir);
			for (const auto &wheel : wheels.entryList(
					QStringList(u"*.whl"_q), QDir::Files)) {
				Archive::ExtractAll(
					wheels.filePath(wheel),
					vendorDir,
					nullptr);
			}
		}
		paths.append(vendorDir);
		auto entry = QString(u"main.py"_q);
		QFile refmap(destDir + u"/refmap.yml"_q);
		if (refmap.open(QIODevice::ReadOnly)) {
			const auto text = QString::fromUtf8(refmap.readAll());
			const auto match = QRegularExpression(
				u"(?m)^\\s*main\\s*:\\s*([^\\s#]+)"_q).match(text);
			if (match.hasMatch()) {
				entry = match.captured(1);
			}
		}
		QFile main(destDir + u'/' + entry);
		if (!main.open(QIODevice::ReadOnly)) {
			descriptor.loadFailed = true;
			descriptor.error = u"Entry point not found: "_q + entry;
			return;
		}
		code = main.readAll();
	} else if (Archive::IsZipFile(path)) {
		const auto destDir = _folder + u"/pkg/"_q + base;
		Archive::ExtractAll(path, destDir, nullptr);
		paths = QStringList{ destDir, _folder };
		auto entry = QString();
		const auto data = Archive::ReadEntry(
			path,
			{ u"main.py"_q, u"plugin.py"_q },
			u".py"_q,
			&entry);
		if (!data) {
			descriptor.loadFailed = true;
			descriptor.error = u"No python file inside the package"_q;
			return;
		}
		code = *data;
	} else {
		QFile in(path);
		if (!in.open(QIODevice::ReadOnly)) {
			descriptor.loadFailed = true;
			descriptor.error = u"Cannot read file"_q;
			return;
		}
		code = in.readAll();
	}

	descriptor.pythonCode = code;
	descriptor.pythonPaths = paths;
	descriptor.pythonModule = u"m3e_plugin_"_q + QString::fromLatin1(
		QCryptographicHash::hash(
			descriptor.fileName.toUtf8(),
			QCryptographicHash::Sha256).toHex());

	if (!PythonRuntime::Available()) {
		descriptor.pythonMetadataPending = true;
		descriptor.meta.id = base;
		descriptor.meta.name = base;
		descriptor.hasInstance = true;
		return;
	}

	scanPythonMetadata(descriptor);
}

void Manager::scanPythonMetadata(PluginDescriptor &descriptor) {
	descriptor.pythonMetadataPending = false;
	const auto base = QFileInfo(descriptor.fileName).completeBaseName();
	descriptor.loadFailed = false;
	descriptor.error = QString();
	descriptor.hasInstance = false;
	const auto metaJson = PythonRuntime::ScanMeta(
		QString::fromUtf8(descriptor.pythonCode));
	const auto doc = QJsonDocument::fromJson(metaJson.toUtf8());
	const auto object = doc.object();
	if (const auto module = object.value(u"__android_module__"_q).toString();
		!module.isEmpty()) {
		descriptor.loadFailed = true;
		descriptor.error = tr::lng_m3e_plugins_android_required(
			tr::now,
			lt_module,
			module);
		return;
	}
	if (const auto error = object.value(u"__error__"_q).toString();
		!error.isEmpty()) {
		descriptor.loadFailed = true;
		descriptor.error = error;
		return;
	}
	descriptor.meta.id = object.value(u"__id__"_q).toString();
	descriptor.meta.name = object.value(u"__name__"_q).toString();
	descriptor.meta.description =
		object.value(u"__description__"_q).toString();
	descriptor.meta.author = object.value(u"__author__"_q).toString();
	descriptor.meta.version = object.value(u"__version__"_q).toString();
	descriptor.meta.icon = object.value(u"__icon__"_q).toString();
	if (descriptor.meta.id.isEmpty()) {
		descriptor.meta.id = base;
	}
	if (descriptor.meta.name.isEmpty()) {
		descriptor.meta.name = descriptor.meta.id;
	}
	descriptor.hasInstance = true;
}

void Manager::loadOne(PluginDescriptor &descriptor) {
	if (!descriptor.hasInstance) {
		return;
	}
	unloadOne(descriptor.fileName);
	if (descriptor.python) {
		if (!PythonRuntime::Available()) {
			// Interpreter not ready (usually not downloaded yet): defer
			// instead of failing - ensurePythonRuntime() retries later.
			if (!_pythonPending.contains(descriptor.fileName)) {
				_pythonPending.push_back(descriptor.fileName);
			}
			return;
		}
		auto python = std::make_unique<PythonRuntime>(descriptor.fileName);
		QString error;
		if (!python->load(
				descriptor.pythonModule,
				descriptor.pythonCode,
				descriptor.pythonPaths,
				&error)) {
			descriptor.loadFailed = true;
			descriptor.error = error;
			recordError(descriptor.fileName, error);
			return;
		}
		const auto started = python->callInstance(u"onLoad"_q).toMap();
		if (!started.value(u"ok"_q).toBool()) {
			python->unload();
			removeOverlay(descriptor.fileName);
			const auto error = started.value(u"error"_q).toString();
			recordError(descriptor.fileName, error.isEmpty()
				? tr::lng_m3e_plugins_load_error(tr::now)
				: error);
			return;
		}
		const auto startedEvent = python->callInstance(
			u"onAppEvent"_q,
			u"start"_q).toMap();
		Loaded loaded;
		loaded.fileName = descriptor.fileName;
		loaded.id = descriptor.meta.id;
		loaded.pythonHooks = python->hooks();
		loaded.python = std::move(python);
		_loaded.push_back(std::move(loaded));
		descriptor.loadFailed = false;
		descriptor.error = QString();
		if (const auto error = startedEvent.value(u"__error__"_q).toString();
			!error.isEmpty()) {
			recordError(descriptor.fileName, error);
		}
		return;
	}
	auto runtime = std::make_unique<Runtime>();
	auto bridge = std::make_unique<Bridge>(
		runtime.get(),
		descriptor.meta.id);
	bridge->setState(descriptor.state.settings, descriptor.state.storage);
	bridge->install();
	QFile file(QDir(_folder).filePath(descriptor.fileName));
	auto failed = false;
	if (file.open(QIODevice::ReadOnly)) {
		const auto code = file.readAll();
		const DispatchGuard guard(runtime.get());
		failed = !runtime->eval(code, descriptor.fileName);
		if (!failed) {
			runtime->callGlobal(
				u"Plugin._callInstance"_q,
				{ u"onLoad"_q, QVariant() });
			if (!runtime->lastError().isEmpty()) {
				failed = true;
			}
		}
	} else {
		failed = true;
	}
	if (failed) {
		removeOverlay(descriptor.meta.id);
		descriptor.loadFailed = true;
		descriptor.error = runtime->lastError();
		recordError(descriptor.fileName, descriptor.error);
		return;
	}
	descriptor.loadFailed = false;
	descriptor.error = QString();
	{
		const DispatchGuard guard(runtime.get());
		runtime->callGlobal(
			u"Plugin._callInstance"_q,
			{ u"onAppEvent"_q, u"start"_q });
		if (!runtime->lastError().isEmpty()) {
			recordError(descriptor.fileName, runtime->lastError());
		}
	}
	_loaded.push_back(Loaded{
		descriptor.fileName,
		descriptor.meta.id,
		std::move(runtime),
		std::move(bridge) });
}

void Manager::updateOverlayWindow(Window::Controller *window) {
	const auto parent = window ? window->widget()->body().get() : nullptr;
	for (auto &[id, overlay] : _overlays) {
		if (overlay.label && overlay.label->parentWidget() != parent) {
			delete overlay.label.data();
		}
		if (!parent) {
			continue;
		}
		const auto label = overlay.label
			? static_cast<OverlayLabel*>(overlay.label.data())
			: new OverlayLabel(parent);
		overlay.label = label;
		label->setText(overlay.text);
		label->reposition();
		label->show();
		label->raise();
	}
}

void Manager::removeOverlay(const QString &pluginId) {
	const auto it = _overlays.find(pluginId);
	if (it != _overlays.end()) {
		delete it->second.label.data();
		_overlays.erase(it);
	}
}

void Manager::unloadOne(const QString &fileName) {
	auto it = _loaded.begin();
	while (it != _loaded.end()) {
		if (it->fileName == fileName) {
			if (it->python) {
				it->python->unload();
			}
			removeOverlay(it->python ? it->fileName : it->id);
			it = _loaded.erase(it);
		} else {
			++it;
		}
	}
	if (const auto descriptor = findDescriptor(fileName)) {
		descriptor->loadFailed = false;
		descriptor->error = QString();
	}
}

void Manager::unloadAll() {
	for (auto &loaded : _loaded) {
		if (loaded.python) {
			loaded.python->unload();
		}
	}
	_loaded.clear();
	while (!_overlays.empty()) {
		removeOverlay(_overlays.begin()->first);
	}
}

void Manager::loadEnabled() {
	for (auto &descriptor : _descriptors) {
		if (descriptor.state.enabled) {
			loadOne(descriptor);
		}
	}
}

void Manager::ensurePythonRuntime() {
	if (PythonRuntime::Available()) {
		loadPendingPython();
		return;
	}
	if (_pythonEnsuring) {
		return;
	}
	const auto sdkFolder = _folder + u"/sdk"_q;
	QString error;
	if (PythonRuntime::EnsureRuntime(sdkFolder, &error)) {
		loadPendingPython();
		return;
	}

	// Interpreter not on disk: fetch python-build-standalone
	// "install_only" for this platform into tdata/python.
	_pythonEnsuring = true;
	const auto apiReply = _nam->get(QNetworkRequest(QUrl(
		u"https://api.github.com/repos/astral-sh/"
			"python-build-standalone/releases/latest"_q)));
	QObject::connect(
		apiReply,
		&QNetworkReply::finished,
		_nam.get(),
		[this, apiReply] {
			apiReply->deleteLater();
			if (apiReply->error() != QNetworkReply::NoError) {
				pythonRuntimeReady(
					false,
					apiReply->errorString());
				return;
			}
			const auto doc = QJsonDocument::fromJson(apiReply->readAll());
			const auto arch =
#ifdef Q_OS_WIN
				u"x86_64-pc-windows-msvc"_q;
#elif defined(Q_OS_MAC)
			u"aarch64-apple-darwin"_q;
#else
			u"x86_64-unknown-linux-gnu"_q;
#endif
			auto url = QString();
			auto fallback = QString();
			const auto assets = doc.object()
				.value(u"assets"_q)
				.toArray();
			for (const auto &asset : assets) {
				const auto object = asset.toObject();
				const auto name = object
					.value(u"name"_q)
					.toString();
				const auto link = object
					.value(u"browser_download_url"_q)
					.toString();
				if (!name.endsWith(u"install_only.tar.gz"_q)
					|| !name.contains(arch)) {
					continue;
				}
				if (name.contains(u"cpython-3.11"_q)) {
					url = link;
					break;
				}
				if (fallback.isEmpty()) {
					fallback = link;
				}
			}
			if (url.isEmpty()) {
				url = fallback;
			}
			if (url.isEmpty()) {
				pythonRuntimeReady(
					false,
					u"Python SDK asset not found"_q);
				return;
			}
			const auto tmp = QDir::temp().filePath(
				u"m3e-python-runtime.tar.gz"_q);
			auto *out = new QFile(tmp);
			if (!out->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
				delete out;
				pythonRuntimeReady(
					false,
					u"Cannot write "_q + tmp);
				return;
			}
			const auto download = _nam->get(QNetworkRequest(QUrl(url)));
			QObject::connect(
				download,
				&QNetworkReply::readyRead,
				_nam.get(),
				[out, download] {
					out->write(download->readAll());
				});
			QObject::connect(
				download,
				&QNetworkReply::finished,
				_nam.get(),
				[this, download, out, tmp] {
					const auto failed =
						download->error() != QNetworkReply::NoError;
					const auto errorText = download->errorString();
					download->deleteLater();
					out->close();
					const auto path = out->fileName();
					delete out;
					if (failed) {
						QFile::remove(path);
						pythonRuntimeReady(false, errorText);
						return;
					}
					// install_only archives unpack to a top-level
					// python/ directory -> extract into tdata/.
					QString extractError;
					if (!Archive::ExtractTarGz(
							path,
							cWorkingDir() + u"tdata"_q,
							&extractError)) {
						QFile::remove(path);
						pythonRuntimeReady(false, extractError);
						return;
					}
					QFile::remove(path);
					pythonRuntimeReady(true, QString());
				});
		});
}

void Manager::loadPendingPython() {
	const auto pending = std::move(_pythonPending);
	_pythonPending.clear();
	QString error;
	if (!PythonRuntime::Available()
		&& !PythonRuntime::EnsureRuntime(_folder + u"/sdk"_q, &error)) {
		for (const auto &fileName : pending) {
			recordError(fileName, error);
		}
		_changed.fire({});
		return;
	}
	for (auto &descriptor : _descriptors) {
		if (descriptor.pythonMetadataPending) {
			scanPythonMetadata(descriptor);
			if (descriptor.loadFailed) {
				appendLog(descriptor.fileName, u"error"_q, descriptor.error);
			}
		}
	}
	for (const auto &fileName : pending) {
		if (const auto descriptor = findDescriptor(fileName);
			descriptor && descriptor->state.enabled) {
			loadOne(*descriptor);
		}
	}
	_changed.fire({});
}

void Manager::pythonRuntimeReady(bool ok, const QString &error) {
	_pythonEnsuring = false;
	if (!ok) {
		for (const auto &fileName : _pythonPending) {
			recordError(fileName, error);
		}
		_pythonPending.clear();
		_changed.fire({});
		return;
	}
	loadPendingPython();
}

void Manager::setEnabled(const QString &fileName, bool enabled) {
	const auto descriptor = findDescriptor(fileName);
	if (!descriptor || descriptor->state.enabled == enabled) {
		return;
	}
	descriptor->state.enabled = enabled;
	saveState();
	if (enabled) {
		loadOne(*descriptor);
		if (descriptor->python) {
			ensurePythonRuntime();
		}
	} else {
		unloadOne(fileName);
	}
	_changed.fire({});
}

void Manager::reload() {
	if (_safeMode) {
		return;
	}
	unloadAll();
	loadState();
	scan();
	saveState();
	loadEnabled();
	for (const auto &descriptor : _descriptors) {
		if (descriptor.python && descriptor.state.enabled) {
			ensurePythonRuntime();
			break;
		}
	}
	_changed.fire({});
}

rpl::producer<> Manager::changed() const {
	return _changed.events();
}

QVariant Manager::settingValue(
		const QString &fileName,
		const QString &key,
		const QVariant &fallback) const {
	for (const auto &descriptor : _descriptors) {
		if (descriptor.fileName == fileName) {
			const auto it = descriptor.state.settings.constFind(key);
			return (it != descriptor.state.settings.constEnd())
				? it->toVariant()
				: fallback;
		}
	}
	return fallback;
}

void Manager::settingChanged(
		const QString &fileName,
		const QString &key,
		const QVariant &value) {
	const auto descriptor = findDescriptor(fileName);
	if (!descriptor) {
		return;
	}
	descriptor->state.settings.insert(key, QJsonValue::fromVariant(value));
	saveState();
	for (auto &loaded : _loaded) {
		if (loaded.fileName == fileName && loaded.bridge) {
			loaded.bridge->settingsSet(key, value);
			break;
		}
	}
}

void Manager::fireCallback(
		const QString &fileName,
		const QString &callbackId,
		const QVariant &value) {
	for (auto &loaded : _loaded) {
		if (loaded.fileName != fileName) {
			continue;
		}
		if (loaded.python) {
			loaded.python->fireCallback(callbackId, value);
			break;
		}
		const DispatchGuard guard(loaded.runtime.get());
		bool ok = false;
		loaded.runtime->callGlobal(
			u"Plugin._fireCallback"_q,
			{ callbackId, value },
			&ok);
		if (!ok) {
			recordError(loaded.fileName, loaded.runtime->lastError());
		}
		break;
	}
}

bool Manager::isLoaded(const QString &fileName) const {
	for (const auto &loaded : _loaded) {
		if (loaded.fileName == fileName) {
			return true;
		}
	}
	return false;
}

QVariantList Manager::settingsRows(const QString &fileName) {
	const auto descriptor = findDescriptor(fileName);
	if (!descriptor || !descriptor->hasInstance) {
		return {};
	}
	// Use the live runtime when loaded, so that the callback ids of the
	// rows reference the same context the plugin instance lives in.
	for (auto &loaded : _loaded) {
		if (loaded.fileName != fileName) {
			continue;
		}
		if (loaded.python) {
			return loaded.python->settingsRows();
		}
		const DispatchGuard guard(loaded.runtime.get());
		bool ok = false;
		const auto rows = loaded.runtime->callGlobal(
			u"Plugin._settings"_q,
			{},
			&ok);
		return (ok && rows.typeId() == QMetaType::QVariantList)
			? rows.toList()
			: QVariantList();
	}
	if (descriptor->python) {
		return {};
	}
	auto runtime = std::make_unique<Runtime>();
	auto bridge = std::make_unique<Bridge>(
		runtime.get(),
		descriptor->meta.id);
	bridge->setState(descriptor->state.settings, descriptor->state.storage);
	bridge->install();
	QFile file(QDir(_folder).filePath(fileName));
	if (!file.open(QIODevice::ReadOnly)) {
		return {};
	}
	const DispatchGuard guard(runtime.get());
	if (!runtime->eval(file.readAll(), fileName)) {
		return {};
	}
	bool ok = false;
	const auto rows = runtime->callGlobal(u"Plugin._settings"_q, {}, &ok);
	return (ok && rows.typeId() == QMetaType::QVariantList)
		? rows.toList()
		: QVariantList();
}

PluginDescriptor *Manager::findDescriptor(const QString &fileName) {
	for (auto &descriptor : _descriptors) {
		if (descriptor.fileName == fileName) {
			return &descriptor;
		}
	}
	return nullptr;
}

Manager::Loaded *Manager::findLoaded(const QString &pluginId) {
	for (auto &loaded : _loaded) {
		// Python plugins address the host by file name (their _m3e token),
		// QuickJS plugins by their registered meta id.
		if (loaded.id == pluginId || loaded.fileName == pluginId) {
			return &loaded;
		}
	}
	return nullptr;
}

void Manager::appendLog(
		const QString &fileName,
		const QString &level,
		const QString &text) {
	_logLines.push_back(u"%1  [%2] %3\n%4"_q.arg(
		QDateTime::currentDateTime().toString(u"HH:mm:ss"_q),
		level,
		fileName,
		text));
	if (_logLines.size() > kLogLinesLimit) {
		_logLines.removeFirst();
	}
}

void Manager::recordError(const QString &fileName, const QString &error) {
	appendLog(fileName, u"error"_q, error);
	qInfo() << "[plugins]" << fileName << ":" << error;
	if (const auto descriptor = findDescriptor(fileName)) {
		descriptor->loadFailed = true;
		descriptor->error = error;
	}
}

void Manager::subscribeAccounts() {
	const auto domain = &Core::App().domain();
	for (const auto &withIndex : domain->accounts()) {
		subscribeAccount(withIndex.index, withIndex.account.get());
	}
	domain->accountsChanges(
	) | rpl::on_next([=] {
		for (const auto &withIndex : domain->accounts()) {
			subscribeAccount(withIndex.index, withIndex.account.get());
		}
	}, _lifetime);
}

void Manager::subscribeAccount(int index, not_null<Main::Account*> account) {
	if (_accountSubs.contains(account.get())) {
		return;
	}
	// Kept alive by the shared_ptr captured into the subscription itself.
	const auto sub = std::make_shared<AccountSub>();
	account->sessionValue(
	) | rpl::on_next([=](Main::Session *session) {
		sub->inner.destroy();
		if (!session) {
			return;
		}
		session->changes().messageUpdates(
			Data::MessageUpdate::Flag::NewAdded
		) | rpl::on_next([=](const Data::MessageUpdate &update) {
			onNewMessage(session, index, update.item);
		}, sub->inner);
	}, sub->outer);
	_accountSubs.emplace(account.get(), sub);
}

void Manager::onNewMessage(
		not_null<Main::Session*>,
		int accountIndex,
		not_null<HistoryItem*> item) {
	if (!_inited || _loaded.empty()) {
		return;
	}
	if (item->isService()) {
		return;
	}
	const auto peer = item->history()->peer;
	const auto sender = item->from();
	const auto params = QVariantMap{
		{ u"account"_q, accountIndex },
		{ u"msgId"_q, double(item->id.bare) },
		{ u"peerId"_q, double(peer->id.value) },
		{ u"peerType"_q, PeerTypeOf(peer) },
		{ u"senderId"_q, double(sender->id.value) },
		{ u"text"_q, item->originalText().text },
		{ u"date"_q, double(item->date()) },
		{ u"out"_q, item->out() },
	};
	for (auto &loaded : _loaded) {
		if (loaded.python) {
			if (!loaded.pythonHooks.contains(u"new_message"_q)) {
				continue;
			}
			const auto result = loaded.python->callInstance(
				u"onMessageReceived"_q,
				params);
			const auto error = result.toMap().value(u"__error__"_q).toString();
			if (!error.isEmpty()) {
				recordError(loaded.fileName, error);
			}
			continue;
		}
		const DispatchGuard guard(loaded.runtime.get());
		bool ok = false;
		loaded.runtime->callGlobal(
			u"Plugin._callInstance"_q,
			{ u"onMessageReceived"_q, params },
			&ok);
		if (!ok) {
			recordError(loaded.fileName, loaded.runtime->lastError());
		} else if (guard.interrupted()) {
			recordError(loaded.fileName, u"onMessageReceived timed out"_q);
		}
	}
}

int Manager::indexOfAccount(not_null<Main::Account*> account) const {
	for (const auto &withIndex : Core::App().domain().accounts()) {
		if (withIndex.account.get() == account.get()) {
			return withIndex.index;
		}
	}
	return 0;
}

void Manager::resolveForPlugin(
		const QString &pluginId,
		const QString &asyncId,
		const QVariant &result) {
	if (const auto loaded = findLoaded(pluginId)) {
		if (loaded->python) {
			loaded->python->resolveAsync(asyncId, result, true);
		} else {
			loaded->bridge->resolveAsync(asyncId, result);
		}
	}
}

void Manager::rejectForPlugin(
		const QString &pluginId,
		const QString &asyncId,
		const QString &error) {
	if (const auto loaded = findLoaded(pluginId)) {
		if (loaded->python) {
			loaded->python->resolveAsync(asyncId, error, false);
		} else {
			loaded->bridge->rejectAsync(asyncId, error);
		}
	}
}

bool Manager::beginAsyncForPlugin(
		const QString &pluginId,
		QString &asyncId) {
	if (!findLoaded(pluginId)) {
		return false;
	}
	asyncId = u"a%1"_q.arg(++_asyncCounter);
	return true;
}

QVariant Manager::hostCallFromPlugin(
		const QString &pluginId,
		const QString &method,
		const QVariantMap &args,
		QString *error) {
	const auto fail = [&](const QString &message) {
		if (error) {
			*error = message;
		}
		return QVariant();
	};
	if (method == u"ui.setWallpaper" || method == u"ui.resetWallpaper") {
		if (!findLoaded(pluginId)) {
			return fail(u"Plugin is not loaded"_q);
		}
		const auto window = Core::App().activeWindow();
		const auto controller = window ? window->sessionController() : nullptr;
		if (!controller) {
			return fail(u"No active window"_q);
		}
		const auto content = controller->content();
		if (method == u"ui.resetWallpaper") {
			content->setChatBackground(Data::DefaultWallPaper());
			return true;
		}
		const auto path = args.value(u"path"_q).toString();
		const auto file = QFileInfo(path);
		if (!file.isAbsolute() || !file.isFile()) {
			return fail(u"Wallpaper must be an absolute path to an image file"_q);
		}
		auto image = Images::Read({
			.path = path,
			.maxSize = QSize(4096, 4096),
			.forceOpaque = true,
		}).image;
		if (image.isNull()) {
			return fail(u"Could not read the wallpaper image"_q);
		}
		content->setChatBackground(Data::CustomWallPaper(), std::move(image));
		return true;
	} else if (method == u"ui.showOverlay") {
		if (pluginId.isEmpty()) {
			return fail(u"No plugin identity"_q);
		}
		const auto text = args.value(u"text"_q).toString().left(512);
		if (text.isEmpty()) {
			removeOverlay(pluginId);
		} else {
			_overlays[pluginId].text = text;
			updateOverlayWindow(Core::App().activeWindow());
		}
		return true;
	} else if (method == u"ui.hideOverlay") {
		removeOverlay(pluginId);
		return true;
	} else if (method == u"ui.showToast") {
		const auto window = Core::App().activeWindow();
		const auto controller = window ? window->sessionController() : nullptr;
		if (!controller) {
			return fail(u"No active window"_q);
		}
		controller->showToast(args.value(u"text"_q).toString());
		return QVariant();
	} else if (method == u"ui.showAlert") {
		const auto window = Core::App().activeWindow();
		if (!window) {
			return fail(u"No active window"_q);
		}
		window->show(Ui::MakeInformBox({
			.text = args.value(u"text"_q).toString(),
			.title = args.value(u"title"_q).toString(),
		}));
		return QVariant();
	} else if (method == u"ui.showConfirm") {
		const auto window = Core::App().activeWindow();
		const auto controller = window ? window->sessionController() : nullptr;
		if (!controller) {
			return fail(u"No active window"_q);
		}
		auto asyncId = QString();
		if (!beginAsyncForPlugin(pluginId, asyncId)) {
			return fail(u"Plugin is not loaded"_q);
		}
		const auto confirmText = args.value(u"confirmText"_q).toString();
		const auto cancelText = args.value(u"cancelText"_q).toString();
		controller->show(Ui::MakeConfirmBox({
			.text = args.value(u"text"_q).toString(),
			.confirmed = [=](Fn<void()> close) {
				close();
				resolveForPlugin(pluginId, asyncId, true);
			},
			.cancelled = [=] {
				resolveForPlugin(pluginId, asyncId, false);
			},
			.confirmText = confirmText,
			.cancelText = cancelText,
			.title = args.value(u"title"_q).toString(),
		}));
		return QVariantMap{ { u"__async"_q, asyncId } };
	} else if (method == u"client.account") {
		const auto &domain = Core::App().domain();
		return indexOfAccount(&domain.active());
	} else if (method == u"client.sendToCurrentChat") {
		const auto window = Core::App().activeWindow();
		const auto controller = window ? window->sessionController() : nullptr;
		if (!controller) {
			return fail(u"No active window"_q);
		}
		const auto history = controller->activeChatCurrent().history();
		if (!history) {
			return fail(u"No active chat"_q);
		}
		auto to = Api::MessageToSend(Api::SendAction(history));
		to.textWithTags = TextWithTags{
			args.value(u"text"_q).toString(),
			TextWithTags::Tags()
		};
		to.action.clearDraft = false;
		history->session().api().sendMessage(std::move(to));
		return QVariant();
	} else if (method == u"client.sendText") {
		const auto &domain = Core::App().domain();
		const auto session = domain.active().maybeSession();
		if (!session) {
			return fail(u"No session"_q);
		}
		const auto peerId = PeerIdFromBotApi(
			args.value(u"peerId"_q).toLongLong());
		const auto peer = session->data().peerLoaded(peerId);
		if (!peer) {
			return fail(u"Peer not found"_q);
		}
		const auto history = session->data().history(peerId);
		auto to = Api::MessageToSend(Api::SendAction(history));
		to.textWithTags = TextWithTags{
			args.value(u"text"_q).toString(),
			TextWithTags::Tags()
		};
		to.action.clearDraft = false;
		session->api().sendMessage(std::move(to));
		return QVariant();
	} else if (method == u"http.get" || method == u"http.post") {
		auto asyncId = QString();
		if (!beginAsyncForPlugin(pluginId, asyncId)) {
			return fail(u"Plugin is not loaded"_q);
		}
		const auto url = args.value(u"url"_q).toString();
		auto request = QNetworkRequest(QUrl(url));
		const auto headers = args.value(u"headers"_q).toMap();
		for (auto it = headers.begin(); it != headers.end(); ++it) {
			request.setRawHeader(
				it.key().toUtf8(),
				it.value().toString().toUtf8());
		}
		auto *reply = (method == u"http.get")
			? _nam->get(request)
			: [&] {
				const auto json = args.value(u"json"_q);
				auto body = QByteArray();
				const auto object = ToJsonObject(json);
				if (!json.isNull() && !object.isEmpty()) {
					request.setHeader(
						QNetworkRequest::ContentTypeHeader,
						u"application/json"_q);
					body = QJsonDocument(object).toJson(
						QJsonDocument::Compact);
				} else {
					request.setHeader(
						QNetworkRequest::ContentTypeHeader,
						u"text/plain; charset=utf-8"_q);
					body = args.value(u"body"_q).toString().toUtf8();
				}
				return _nam->post(request, body);
			}();
		QObject::connect(
			reply,
			&QNetworkReply::finished,
			[=, this] {
				const auto status = reply->attribute(
					QNetworkRequest::HttpStatusCodeAttribute).toInt();
				const auto body = QString::fromUtf8(reply->readAll());
				const auto err = reply->error();
				const auto errText = reply->errorString();
				reply->deleteLater();
				if (status == 0 && err != QNetworkReply::NoError) {
					rejectForPlugin(pluginId, asyncId, errText);
					return;
				}
				resolveForPlugin(pluginId, asyncId, QVariantMap{
					{ u"status"_q, status },
					{ u"body"_q, body },
				});
			});
		return QVariantMap{ { u"__async"_q, asyncId } };
	} else if (method == u"settings.get" || method == u"settings.set"
			|| method == u"storage.get" || method == u"storage.set") {
		QString fileName;
		if (const auto descriptor = findDescriptor(pluginId)) {
			fileName = pluginId;
		} else {
			for (const auto &descriptor : _descriptors) {
				if (descriptor.meta.id == pluginId) {
					fileName = descriptor.fileName;
					break;
				}
			}
		}
		if (fileName.isEmpty()) {
			return fail(u"Unknown plugin"_q);
		}
		const auto key = args.value(u"key"_q).toString();
		if (method.endsWith(u".get"_q)) {
			const auto fallback = args.value(u"fallback"_q);
			return method.startsWith(u"settings"_q)
				? settingValue(fileName, key, fallback)
				: storageValue(fileName, key, fallback);
		}
		const auto value = args.value(u"value"_q);
		if (method.startsWith(u"settings"_q)) {
			settingChanged(fileName, key, value);
		} else {
			storageChanged(fileName, key, value);
		}
		return QVariant();
	} else if (method == u"files.dataDir") {
		QString fileName;
		if (findDescriptor(pluginId)) {
			fileName = pluginId;
		} else {
			for (const auto &descriptor : _descriptors) {
				if (descriptor.meta.id == pluginId) {
					fileName = descriptor.fileName;
					break;
				}
			}
		}
		if (fileName.isEmpty()) {
			return fail(u"Unknown plugin"_q);
		}
		const auto dir = _folder + u"/files/"_q
			+ QFileInfo(fileName).completeBaseName();
		QDir().mkpath(dir);
		return dir;
	} else if (method == u"ui.clipboardCopy") {
		QGuiApplication::clipboard()->setText(
			args.value(u"text"_q).toString());
		return QVariant();
	} else if (method == u"console.log") {
		const auto level = args.value(u"level"_q).toString();
		const auto text = args.value(u"text"_q).toString();
		const auto loaded = findLoaded(pluginId);
		appendLog(loaded ? loaded->fileName : pluginId, level, text);
		if (level == u"error") {
			qWarning() << "[plugins]" << pluginId << ":" << text;
		} else {
			qInfo() << "[plugins]" << pluginId << ":" << text;
		}
		return QVariant();
	}
	return fail(u"Unknown method: "_q + method);
}

QString Manager::hostCallJson(
		const QString &pluginId,
		const QString &method,
		const QString &argsJson) {
	const auto doc = QJsonDocument::fromJson(argsJson.toUtf8());
	const auto args = doc.isObject()
		? doc.object().toVariantMap()
		: QVariantMap();
	QString error;
	const auto result = hostCallFromPlugin(pluginId, method, args, &error);
	if (!error.isEmpty()) {
		return QString::fromUtf8(QJsonDocument(QJsonObject{
			{ u"__error__"_q, error },
		}).toJson(QJsonDocument::Compact));
	}
	const auto json = QJsonValue::fromVariant(result);
	if (json.isObject()) {
		return QString::fromUtf8(QJsonDocument(json.toObject())
			.toJson(QJsonDocument::Compact));
	}
	if (json.isArray()) {
		return QString::fromUtf8(QJsonDocument(json.toArray())
			.toJson(QJsonDocument::Compact));
	}
	if (result.isNull()) {
		return u"null"_q;
	}
	// Scalars have no standalone QJsonDocument: wrap in an array and
	// strip the brackets.
	auto text = QString::fromUtf8(QJsonDocument(QJsonArray{ json })
		.toJson(QJsonDocument::Compact));
	return text.mid(1, text.size() - 2);
}

QVariant Manager::storageValue(
		const QString &fileName,
		const QString &key,
		const QVariant &fallback) const {
	for (const auto &descriptor : _descriptors) {
		if (descriptor.fileName == fileName) {
			const auto it = descriptor.state.storage.constFind(key);
			return (it != descriptor.state.storage.constEnd())
				? it->toVariant()
				: fallback;
		}
	}
	return fallback;
}

void Manager::storageChanged(
		const QString &fileName,
		const QString &key,
		const QVariant &value) {
	const auto descriptor = findDescriptor(fileName);
	if (!descriptor) {
		return;
	}
	descriptor->state.storage.insert(
		key,
		QJsonValue::fromVariant(value));
	saveState();
	for (auto &loaded : _loaded) {
		if (loaded.fileName == fileName && loaded.bridge) {
			loaded.bridge->storageSet(key, value);
			break;
		}
	}
}

bool Manager::processOutgoingMessage(
		not_null<Main::Session*> session,
		Api::MessageToSend &message) {
	if (!_inited || _loaded.empty()) {
		return true;
	}
	const auto accountIndex = indexOfAccount(&session->account());
	const auto peer = message.action.history->peer;
	auto text = message.textWithTags.text;
	auto cancelled = false;
	auto modified = false;
	for (auto &loaded : _loaded) {
		if (loaded.python) {
			if (!loaded.pythonHooks.contains(u"send_message"_q)) {
				continue;
			}
			const auto params = QVariantMap{
				{ u"account"_q, accountIndex },
				{ u"text"_q, text },
				{ u"peerId"_q, double(peer->id.value) },
				{ u"peerType"_q, PeerTypeOf(peer) },
				{ u"replyTo"_q, double(
					message.action.replyTo.messageId
						? message.action.replyTo.messageId.msg.bare
						: 0) },
			};
			const auto result = loaded.python->callInstance(
				u"onSendMessageHook"_q,
				params);
			const auto map = result.typeId() == QMetaType::QVariantMap
				? result.toMap()
				: QVariantMap();
			if (const auto error = map.value(u"__error__"_q).toString();
				!error.isEmpty()) {
				recordError(loaded.fileName, error);
				continue;
			}
			const auto strategy = map.value(u"strategy"_q).toInt();
			if (strategy == 1 /* HookStrategy.Cancel */) {
				cancelled = true;
				break;
			} else if (strategy == 2 || strategy == 3) {
				const auto newText = map
					.value(u"params"_q)
					.toMap()
					.value(u"text"_q)
					.toString();
				if (!newText.isEmpty() && newText != text) {
					text = newText;
					modified = true;
				}
				if (strategy == 3) {
					break;
				}
			}
			continue;
		}
		if (!loaded.bridge->sendHookEnabled()) {
			continue;
		}
		const auto params = QVariantMap{
			{ u"account"_q, accountIndex },
			{ u"text"_q, text },
			{ u"peerId"_q, double(peer->id.value) },
			{ u"peerType"_q, PeerTypeOf(peer) },
			{ u"replyTo"_q, double(
				message.action.replyTo.messageId
					? message.action.replyTo.messageId.msg.bare
					: 0) },
		};
		const DispatchGuard guard(loaded.runtime.get());
		bool ok = false;
		const auto result = loaded.runtime->callGlobal(
			u"Plugin._callInstance"_q,
			{ u"onSendMessageHook"_q, params },
			&ok);
		if (!ok) {
			recordError(loaded.fileName, loaded.runtime->lastError());
			continue;
		}
		if (guard.interrupted()) {
			recordError(loaded.fileName, u"onSendMessageHook timed out"_q);
			continue;
		}
		const auto map = result.typeId() == QMetaType::QJsonObject
			? result.toJsonObject().toVariantMap()
			: result.toMap();
		const auto strategy = map.value(u"strategy"_q).toInt();
		if (strategy == 1 /* HookStrategy.Cancel */) {
			cancelled = true;
			break;
		} else if (strategy == 2 || strategy == 3 /* Modify / Final */) {
			const auto newText = map
				.value(u"params"_q)
				.toMap()
				.value(u"text"_q)
				.toString();
			if (!newText.isEmpty() && newText != text) {
				text = newText;
				modified = true;
			}
			if (strategy == 3) {
				break;
			}
		}
	}
	if (cancelled) {
		return false;
	}
	if (modified) {
		message.textWithTags.text = text;
	}
	return true;
}

bool ProcessOutgoingMessage(
		not_null<Main::Session*> session,
		Api::MessageToSend &message) {
	return Manager::Instance().processOutgoingMessage(session, message);
}

void Init() {
	Manager::Instance().init();
}

} // namespace Plugins
