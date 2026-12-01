/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "plugins/plugins_python_runtime.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>
#include <QtCore/QResource>

#include <optional>

#ifdef M3E_PYTHON_PLUGIN
#include <Python.h>
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace Plugins {
namespace {

#ifdef M3E_PYTHON_PLUGIN

// ---------------------------------------------------------------- host router

PythonRuntime::HostCallFn _hostCall;

void PythonRuntime::SetHostCall(HostCallFn fn) {
	_hostCall = std::move(fn);
}

[[nodiscard]] QString HostErrorJson(const QString &message) {
	return QString::fromUtf8(QJsonDocument(QJsonObject{
		{ u"__error__"_q, message },
	}).toJson(QJsonDocument::Compact));
}

// ------------------------------------------------------------------ helpers

struct GILGuard final {
	GILGuard() { _state = PyGILState_Ensure(); }
	~GILGuard() { PyGILState_Release(_state); }
	GILGuard(const GILGuard &) = delete;
	GILGuard &operator=(const GILGuard &) = delete;
	PyGILState_STATE _state;
};

[[nodiscard]] PyObject *ToPyString(const QString &value) {
	const auto utf8 = value.toUtf8();
	return PyUnicode_DecodeUTF8(utf8.constData(), utf8.size(), nullptr);
}

[[nodiscard]] QString FromPyString(PyObject *object) {
	if (!object || !PyUnicode_Check(object)) {
		return QString();
	}
	const char *utf8 = PyUnicode_AsUTF8(object);
	return utf8 ? QString::fromUtf8(utf8) : QString();
}

[[nodiscard]] QString TakePythonError() {
	if (!PyErr_Occurred()) {
		return QString();
	}
	PyObject *type = nullptr;
	PyObject *value = nullptr;
	PyObject *traceback = nullptr;
	PyErr_Fetch(&type, &value, &traceback);
	PyErr_NormalizeException(&type, &value, &traceback);
	auto result = QString();
	if (value) {
		PyObject *text = PyObject_Str(value);
		if (text) {
			result = FromPyString(text);
			Py_DECREF(text);
		}
	}
	if (type) {
		PyObject *name = PyObject_GetAttrString(type, "__name__");
		const auto typeName = FromPyString(name);
		Py_XDECREF(name);
		if (!typeName.isEmpty()) {
			result = typeName + u": "_q + result;
		}
	}
	if (traceback) {
		auto *mod = PyImport_ImportModule("traceback");
		if (mod) {
			auto *format = PyObject_GetAttrString(mod, "format_exception");
			if (format) {
				auto *args = PyTuple_Pack(3, type, value, traceback);
				if (args) {
					PyObject *lines = PyObject_CallObject(format, args);
					Py_DECREF(args);
					if (lines) {
						auto *sep = PyUnicode_FromString("");
						PyObject *joined = sep
							? PyUnicode_Join(sep, lines)
							: nullptr;
						Py_XDECREF(sep);
						if (joined) {
							const auto full = FromPyString(joined);
							if (!full.isEmpty()) {
								result = full;
							}
							Py_DECREF(joined);
						}
						Py_XDECREF(lines);
					}
				}
				Py_DECREF(format);
			}
			Py_DECREF(mod);
		}
	}
	Py_XDECREF(type);
	Py_XDECREF(value);
	Py_XDECREF(traceback);
	return result.isEmpty() ? u"Unknown Python error"_q : result;
}

[[nodiscard]] QString VariantToJson(const QVariant &value) {
	if (value.isNull()) {
		return QString();
	}
	const auto json = QJsonValue::fromVariant(value);
	if (json.isObject()) {
		return QString::fromUtf8(QJsonDocument(json.toObject())
			.toJson(QJsonDocument::Compact));
	}
	if (json.isArray()) {
		return QString::fromUtf8(QJsonDocument(json.toArray())
			.toJson(QJsonDocument::Compact));
	}
	// Scalars have no standalone QJsonDocument: wrap in an array and
	// strip the brackets so json.loads() yields the bare value.
	auto text = QString::fromUtf8(QJsonDocument(QJsonArray{ json })
		.toJson(QJsonDocument::Compact));
	return text.mid(1, text.size() - 2);
}

[[nodiscard]] PyObject *RuntimeModule() {
	auto *module = PyImport_ImportModule("plugin_runtime");
	if (!module) {
		TakePythonError();
	}
	return module;
}

// Call plugin_runtime.<name>(args...) and return its string result.
// Returns an empty QString on Python-level failure (error is consumed).
[[nodiscard]] QString CallRuntimeFunction(
		const char *name,
		std::initializer_list<QString> args) {
	auto *module = RuntimeModule();
	if (!module) {
		return QString();
	}
	auto *fn = PyObject_GetAttrString(module, name);
	Py_DECREF(module);
	if (!fn) {
		TakePythonError();
		return QString();
	}
	auto *tuple = PyTuple_New(int(args.size()));
	int index = 0;
	for (const auto &arg : args) {
		auto *item = ToPyString(arg);
		if (!item) {
			Py_DECREF(tuple);
			Py_DECREF(fn);
			TakePythonError();
			return QString();
		}
		PyTuple_SET_ITEM(tuple, index++, item);
	}
	auto *result = PyObject_CallObject(fn, tuple);
	Py_DECREF(tuple);
	Py_DECREF(fn);
	if (!result) {
		TakePythonError();
		return QString();
	}
	QString out;
	if (result != Py_None) {
		PyObject *text = PyObject_Str(result);
		if (text) {
			out = FromPyString(text);
			Py_DECREF(text);
		}
	}
	Py_DECREF(result);
	return out;
}

// ------------------------------------------------------------------ _m3e module

PyObject *m3e_call(PyObject *, PyObject *args) {
	const char *token = nullptr;
	const char *method = nullptr;
	const char *argsJson = nullptr;
	if (!PyArg_ParseTuple(args, "sss", &token, &method, &argsJson)) {
		return nullptr;
	}
	if (!_hostCall) {
		Py_RETURN_NONE;
	}
	const auto result = _hostCall(
		QString::fromUtf8(token),
		QString::fromUtf8(method),
		QString::fromUtf8(argsJson));
	if (result.isEmpty()) {
		Py_RETURN_NONE;
	}
	return ToPyString(result);
}

PyObject *m3e_call_async(PyObject *, PyObject *args) {
	const char *token = nullptr;
	const char *method = nullptr;
	const char *argsJson = nullptr;
	if (!PyArg_ParseTuple(args, "sss", &token, &method, &argsJson)) {
		return nullptr;
	}
	if (!_hostCall) {
		Py_RETURN_NONE;
	}
	const auto resultJson = _hostCall(
		QString::fromUtf8(token),
		QString::fromUtf8(method),
		QString::fromUtf8(argsJson));
	// Async host methods answer with {"__async": "<id>"}.
	const auto doc = QJsonDocument::fromJson(resultJson.toUtf8());
	const auto asyncId = doc.object().value(u"__async"_q).toString();
	if (asyncId.isEmpty()) {
		// Not an async method (or an immediate error) - report failure.
		Py_RETURN_NONE;
	}
	return ToPyString(asyncId);
}

PyObject *m3e_log(PyObject *, PyObject *args) {
	const char *token = nullptr;
	const char *level = nullptr;
	const char *text = nullptr;
	if (!PyArg_ParseTuple(args, "sss", &token, &level, &text)) {
		return nullptr;
	}
	qInfo().noquote() << "[plugins]"
		<< QString::fromUtf8(token) << ":"
		<< QString::fromUtf8(level) << QString::fromUtf8(text);
	Py_RETURN_NONE;
}

PyMethodDef _m3eMethods[] = {
	{ "call", m3e_call, METH_VARARGS,
		"call(token, method, args_json) -> result_json" },
	{ "call_async", m3e_call_async, METH_VARARGS,
		"call_async(token, method, args_json) -> async_id" },
	{ "log", m3e_log, METH_VARARGS,
		"log(token, level, text)" },
	{ nullptr, nullptr, 0, nullptr },
};

PyModuleDef _m3eModule = {
	PyModuleDef_HEAD_INIT,
	"_m3e",
	nullptr,
	-1,
	_m3eMethods,
};

PyObject *PyInit__m3e(void) {
	return PyModule_Create(&_m3eModule);
}

// ------------------------------------------------------------- interpreter

[[nodiscard]] QString FindPythonHome() {
	if (const auto env = qEnvironmentVariable("M3E_PYTHONHOME");
		!env.isEmpty()) {
		return QDir(env).absolutePath();
	}
#ifdef M3E_PYTHON_ROOT
	return QString::fromUtf8(M3E_PYTHON_ROOT);
#else
	const auto appDir = QCoreApplication::applicationDirPath();
	for (const auto &candidate : {
			appDir + u"/python"_q,
			appDir + u"/../python"_q,
			appDir + u"/../../python"_q,
		}) {
		if (QFile::exists(candidate + u"/python3.dll"_q)
			|| QFile::exists(candidate + u"/python311.dll"_q)) {
			return QDir(candidate).absolutePath();
		}
	}
	return QString();
#endif
}

[[nodiscard]] bool LooksLikePythonHome(const QString &path) {
	return QFile::exists(path + u"/Lib/os.py"_q)
		|| QFile::exists(path + u"/python311.zip"_q)
		|| QFile::exists(path + u"/lib/python3.11/os.py"_q);
}

bool _pythonReady = false;
QString _pythonError;
QString _sdkPath;

} // namespace

#else // !M3E_PYTHON_PLUGIN

// ------------------------------------------------------- stub implementation

void PythonRuntime::SetHostCall(HostCallFn) {
}

#endif // M3E_PYTHON_PLUGIN

// =============================================================== public API

PythonRuntime::PythonRuntime(QString fileName)
: _fileName(std::move(fileName)) {
}

PythonRuntime::~PythonRuntime() = default;

#ifdef M3E_PYTHON_PLUGIN

bool PythonRuntime::EnsureSdkExtracted(const QString &folder) {
	QDir().mkpath(folder);
	const QStringList files = {
		u"plugin_runtime.py"_q,
		u"base_plugin.py"_q,
		u"client_utils.py"_q,
		u"file_utils.py"_q,
		u"hook_utils.py"_q,
		u"android_utils.py"_q,
		u"ui/__init__.py"_q,
		u"ui/settings.py"_q,
	};
	for (const auto &name : files) {
		const auto bytes = QResource(u":/plugins_sdk/"_q + name).data();
		if (bytes.isEmpty()) {
			continue;
		}
		const auto target = folder + u'/' + name;
		QFile existing(target);
		if (existing.open(QIODevice::ReadOnly)
			&& existing.readAll() == bytes) {
			continue;
		}
		QDir().mkpath(QFileInfo(target).absolutePath());
		QFile out(target);
		if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			return false;
		}
		out.write(bytes);
	}
	return true;
}

bool PythonRuntime::EnsureRuntime(const QString &sdkFolder, QString *error) {
	if (_pythonReady) {
		return true;
	}
	if (!_pythonError.isEmpty()) {
		if (error) {
			*error = _pythonError;
		}
		return false;
	}

	// First call performs Py_Initialize on the calling (main) thread;
	// afterwards every entry guards the GIL like a normal embedded call.
	const auto alreadyInitialized = Py_IsInitialized();
	std::optional<GILGuard> guard;
	if (alreadyInitialized) {
		guard.emplace();
	}

	auto fail = [&](const QString &message) {
		_pythonError = message;
		if (error) {
			*error = message;
		}
		return false;
	};

	auto home = FindPythonHome();
	if (home.isEmpty()) {
		return fail(u"Python runtime not found (set M3E_PYTHONHOME)"_q);
	}
	if (!LooksLikePythonHome(home)) {
		// Maybe the parent of the `python` folder was passed.
		const auto nested = home + u"/python"_q;
		if (LooksLikePythonHome(nested)) {
			home = nested;
		} else {
			return fail(u"Not a Python home: "_q + home);
		}
	}

#ifdef Q_OS_WIN
	// Let the loader find python3xx.dll next to the stdlib.
	const auto homeNative = reinterpret_cast<LPCWSTR>(
		home.toStdWString().c_str());
	AddDllDirectory(homeNative);
#endif

	PyImport_AppendInittab("_m3e", PyInit__m3e);

	PyConfig config;
	PyConfig_InitIsolatedConfig(&config);
	config.install_signal_handlers = 0;
	config.use_hash_seed = -1;
	const auto programName = u"m3eGram"_q.toStdWString();
	const auto homeWide = home.toStdWString();
	PyConfig_SetString(&config, &config.program_name, programName.c_str());
	PyConfig_SetString(&config, &config.home, homeWide.c_str());

	const auto status = Py_InitializeFromConfig(&config);
	PyConfig_Clear(&config);
	if (PyStatus_Exception(status)) {
		QString detail;
		if (status.err_msg) {
			detail = QString::fromUtf8(status.err_msg);
			PyMem_RawFree(const_cast<char *>(status.err_msg));
		}
		return fail(u"Py_InitializeFromConfig failed: "_q + detail);
	}

	// Make sure the SDK folder is importable.
	_sdkPath = sdkFolder;
	if (!_sdkPath.isEmpty()) {
		auto *sysPath = PySys_GetObject("path"); // borrowed reference
		if (sysPath && PyList_Check(sysPath)) {
			auto *item = ToPyString(_sdkPath);
			if (item) {
				PyList_Append(sysPath, item);
				Py_DECREF(item);
			}
		}
	}

	// Sanity check: the runtime module must import.
	auto *module = RuntimeModule();
	if (!module) {
		const auto detail = TakePythonError();
		return fail(u"plugin_runtime import failed: "_q + detail);
	}
	Py_DECREF(module);

	_pythonReady = true;
	return true;
}

bool PythonRuntime::Available() {
	return _pythonReady;
}

QString PythonRuntime::ScanMeta(const QString &source) {
	if (!_pythonReady) {
		return QString::fromUtf8(QJsonDocument(QJsonObject{
			{ u"__error__"_q, u"Python runtime is not initialized"_q },
		}).toJson(QJsonDocument::Compact));
	}
	const GILGuard guard;
	const auto result = CallRuntimeFunction(
		"scan_meta",
		{ source });
	return result.isEmpty()
		? HostErrorJson(u"scan_meta failed"_q)
		: result;
}

bool PythonRuntime::load(
		const QString &moduleName,
		const QByteArray &code,
		const QStringList &extraPaths,
		QString *error) {
	if (!_pythonReady) {
		if (error) {
			*error = _pythonError.isEmpty()
				? u"Python runtime is not initialized"_q
				: _pythonError;
		}
		return false;
	}
	const GILGuard guard;
	// load_plugin(token, module_name, code, extra_paths-json)
	QJsonArray paths;
	for (const auto &path : extraPaths) {
		paths.append(path);
	}
	const auto pathsJson = QString::fromUtf8(
		QJsonDocument(paths).toJson(QJsonDocument::Compact));
	const auto codeString = QString::fromUtf8(code);
	const auto resultJson = CallRuntimeFunction(
		"load_plugin",
		{ _fileName, moduleName, codeString, pathsJson });
	const auto doc = QJsonDocument::fromJson(resultJson.toUtf8());
	const auto object = doc.object();
	if (object.value(u"ok"_q).toBool()) {
		_loaded = true;
		return true;
	}
	const auto message = object.value(u"error"_q).toString();
	if (error) {
		*error = message.isEmpty()
			? u"Unknown plugin load error"_q
			: message;
	}
	return false;
}

bool PythonRuntime::loaded() const {
	return _loaded;
}

QVariant PythonRuntime::callInstance(
		const QString &method,
		const QVariant &arg) {
	if (!_loaded) {
		return QVariant();
	}
	const GILGuard guard;
	const auto argJson = VariantToJson(arg);
	const auto resultJson = CallRuntimeFunction(
		"_call_instance",
		{ _fileName, method, argJson });
	if (resultJson.isEmpty()) {
		return QVariant();
	}
	const auto doc = QJsonDocument::fromJson(resultJson.toUtf8());
	return doc.isObject()
		? doc.object().toVariantMap()
		: QVariant(resultJson);
}

QVariantList PythonRuntime::settingsRows() {
	if (!_loaded) {
		return {};
	}
	const GILGuard guard;
	const auto resultJson = CallRuntimeFunction(
		"_settings_rows",
		{ _fileName });
	const auto doc = QJsonDocument::fromJson(resultJson.toUtf8());
	return doc.isArray() ? doc.array().toVariantList() : QVariantList();
}

void PythonRuntime::fireCallback(
		const QString &callbackId,
		const QVariant &value) {
	if (!_loaded) {
		return;
	}
	const GILGuard guard;
	const auto argJson = VariantToJson(value);
	CallRuntimeFunction(
		"_fire_callback",
		{ _fileName, callbackId, argJson });
}

void PythonRuntime::resolveAsync(
		const QString &asyncId,
		const QVariant &result,
		bool ok) {
	if (!_loaded) {
		return;
	}
	const GILGuard guard;
	// Rejections carry a plain error string, not a JSON payload.
	const auto payloadJson = (!ok
		&& result.typeId() == QMetaType::QString)
		? result.toString()
		: VariantToJson(result);
	CallRuntimeFunction(
		ok ? "_resolve_async" : "_reject_async",
		ok
			? std::initializer_list<QString>{
				_fileName, asyncId, u"1"_q, payloadJson }
			: std::initializer_list<QString>{
				_fileName, asyncId, payloadJson });
}

void PythonRuntime::unload() {
	if (!_loaded) {
		return;
	}
	_loaded = false;
	const GILGuard guard;
	CallRuntimeFunction("_unload", { _fileName });
}

QStringList PythonRuntime::hooks() const {
	if (!_loaded) {
		return {};
	}
	const GILGuard guard;
	const auto resultJson = CallRuntimeFunction(
		"_hooks",
		{ _fileName });
	const auto doc = QJsonDocument::fromJson(resultJson.toUtf8());
	QStringList out;
	for (const auto &value : doc.array()) {
		out.append(value.toString());
	}
	return out;
}

const QString &PythonRuntime::fileName() const {
	return _fileName;
}

#else // !M3E_PYTHON_PLUGIN

bool PythonRuntime::EnsureSdkExtracted(const QString &, QString *) {
	return false;
}

bool PythonRuntime::EnsureRuntime(const QString &, QString *error) {
	if (error) {
		*error = u"Python plugin support is not available in this build"_q;
	}
	return false;
}

bool PythonRuntime::Available() {
	return false;
}

QString PythonRuntime::ScanMeta(const QString &) {
	return QString::fromUtf8(QJsonDocument(QJsonObject{
		{ u"__error__"_q, u"Python plugin support is not available"_q },
	}).toJson(QJsonDocument::Compact));
}

bool PythonRuntime::load(
		const QString &,
		const QByteArray &,
		const QStringList &,
		QString *error) {
	if (error) {
		*error = u"Python plugin support is not available in this build"_q;
	}
	return false;
}

bool PythonRuntime::loaded() const {
	return false;
}

QVariant PythonRuntime::callInstance(const QString &, const QVariant &) {
	return QVariant();
}

QVariantList PythonRuntime::settingsRows() {
	return {};
}

void PythonRuntime::fireCallback(const QString &, const QVariant &) {
}

void PythonRuntime::resolveAsync(
		const QString &,
		const QVariant &,
		bool) {
}

void PythonRuntime::unload() {
}

QStringList PythonRuntime::hooks() const {
	return {};
}

const QString &PythonRuntime::fileName() const {
	return _fileName;
}

#endif // M3E_PYTHON_PLUGIN

} // namespace Plugins
