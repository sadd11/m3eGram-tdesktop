/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QVariant>
#include <QtCore/QVariantList>

#include <functional>

namespace Plugins {

// WafGram: in-process CPython plugin runtime (a desktop port of the
// exteraGram plugin concept). A single shared interpreter hosts every
// Python plugin; each plugin gets its own module namespace inside
// plugin_runtime.py's registry. All calls into Python happen with the
// GIL held and route host requests through the same Manager::
// hostCallFromPlugin bridge the QuickJS plugins use.
//
// The interpreter is optional: when Telegram is built without
// M3E_PYTHON_PLUGIN (no Python SDK found at configure time) every method
// reports a clean "Python support is not available" error instead of
// crashing.
class PythonRuntime final {
public:
	PythonRuntime(QString fileName);
	~PythonRuntime();

	PythonRuntime(const PythonRuntime &other) = delete;
	PythonRuntime &operator=(const PythonRuntime &other) = delete;

	// Host bridge: the manager installs this once; it forwards a plugin's
	// `_m3e.call` into Manager::hostCallFromPlugin and returns the result
	// as a JSON string (possibly containing "__async" / "__error__").
	using HostCallFn = std::function<QString(
		const QString &token,
		const QString &method,
		const QString &argsJson)>;
	static void SetHostCall(HostCallFn fn);

	// Initialize the shared interpreter once. `sdkFolder` is where the
	// bundled SDK .py files are extracted (tdata/plugins/sdk).
	// Returns false (with `error` filled) when Python is unavailable.
	[[nodiscard]] static bool EnsureRuntime(
		const QString &sdkFolder,
		QString *error = nullptr);
	[[nodiscard]] static bool Available();

	// AST-based metadata scan (no plugin code is executed). Returns a
	// JSON object string; on failure contains "__error__".
	[[nodiscard]] static QString ScanMeta(const QString &source);

	// Extract the bundled SDK files from qrc into `folder` (once).
	[[nodiscard]] static bool EnsureSdkExtracted(const QString &folder);

	// Execute the plugin module and register its BasePlugin instance.
	// `extraPaths` are prepended to sys.path while the module runs
	// (plugin folder, Elyx environment dirs).
	bool load(
		const QString &moduleName,
		const QByteArray &code,
		const QStringList &extraPaths,
		QString *error = nullptr);

	[[nodiscard]] bool loaded() const;

	// Dispatch a lifecycle/hook call into the plugin instance.
	// Returns the decoded JSON result as a QVariant (empty on no-op).
	[[nodiscard]] QVariant callInstance(
		const QString &method,
		const QVariant &arg = QVariant());

	// create_settings() rows as a QVariantList of row maps.
	[[nodiscard]] QVariantList settingsRows();

	void fireCallback(const QString &callbackId, const QVariant &value);
	void resolveAsync(const QString &asyncId, const QVariant &result, bool ok);
	void unload();

	// Hook names the plugin registered via add_on_*_hook().
	[[nodiscard]] QStringList hooks() const;

	[[nodiscard]] const QString &fileName() const;

private:
	QString _fileName;
	bool _loaded = false;
};

} // namespace Plugins
