/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "plugins/plugins_python_runtime.h"

#include "settings.h"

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
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <cstdint>
#include <cstdlib>
#endif

namespace Plugins {
namespace {

#ifdef M3E_PYTHON_PLUGIN

// ---------------------------------------------------------------- host router

// ---- minimal CPython ABI -------------------------------------------------
//
// m3eGram does not link against a Python SDK at build time: the
// interpreter (python-build-standalone, downloaded at runtime into
// tdata/python) is loaded dynamically and every Py* entry point used
// below is resolved with GetProcAddress/dlsym. The declarations mirror
// the public C API of CPython 3.8+ closely enough for the subset we
// call; opaque structs stay incomplete on purpose.

typedef intptr_t Py_ssize_t;
struct _object;
typedef _object PyObject;
typedef int PyGILState_STATE;
enum { METH_VARARGS = 0x0001 };
typedef PyObject *(*PyCFunction)(PyObject *, PyObject *);
struct PyMethodDef {
	const char *ml_name;
	PyCFunction ml_meth;
	int ml_flags;
	const char *ml_doc;
};

struct PyApi {
	PyGILState_STATE (*PyGILState_Ensure)();
	void (*PyGILState_Release)(PyGILState_STATE);
	int (*Py_IsInitialized)();
	void (*Py_Initialize)();
	PyObject *(*PyImport_ImportModule)(const char *);
	PyObject *(*PyImport_AddModule)(const char *);
	PyObject *(*PyCFunction_New)(PyMethodDef *, PyObject *);
	int (*PyModule_AddObject)(PyObject *, const char *, PyObject *);
	PyObject *(*PyObject_GetAttrString)(PyObject *, const char *);
	PyObject *(*PyObject_CallObject)(PyObject *, PyObject *);
	PyObject *(*PyObject_Str)(PyObject *);
	char *(*PyUnicode_AsUTF8)(PyObject *);
	PyObject *(*PyUnicode_DecodeUTF8)(
		const char *,
		Py_ssize_t,
		const char *);
	int (*PyObject_IsInstance)(PyObject *, PyObject *);
	PyObject *(*PyUnicode_FromString)(const char *);
	PyObject *(*PyUnicode_Join)(PyObject *, PyObject *);
	PyObject *(*PyErr_Occurred)();
	void (*PyErr_Fetch)(PyObject **, PyObject **, PyObject **);
	void (*PyErr_NormalizeException)(
		PyObject **,
		PyObject **,
		PyObject **);
	void (*PyErr_Clear)();
	PyObject *(*PyTuple_New)(Py_ssize_t);
	int (*PyTuple_SetItem)(PyObject *, Py_ssize_t, PyObject *);
	PyObject *(*PyTuple_Pack)(Py_ssize_t, ...);
	int (*PyList_Append)(PyObject *, PyObject *);
	PyObject *(*PySys_GetObject)(const char *);
	int (*PyArg_ParseTuple)(PyObject *, const char *, ...);
	void (*Py_IncRef)(PyObject *);
	void (*Py_DecRef)(PyObject *);
	PyObject *noneObject;
	PyObject *unicodeType;
	PyObject *listType;
};

PyApi _py = {};
void *_pythonModule = nullptr;

template <typename T>
[[nodiscard]] bool ResolvePythonSymbol(const char *name, T &slot) {
#ifdef Q_OS_WIN
	const auto proc = GetProcAddress(
		reinterpret_cast<HMODULE>(_pythonModule),
		name);
#else
	const auto proc = dlsym(_pythonModule, name);
#endif
	if (!proc) {
		return false;
	}
	slot = reinterpret_cast<T>(proc);
	return true;
}

[[nodiscard]] bool ResolvePythonSymbols(QString *error) {
	const auto fail = [&](const char *name) {
		if (error) {
			*error = u"Missing python export: %1"_q.arg(
				QString::fromLatin1(name));
		}
		return false;
	};
#define M3E_PY_RESOLVE(member) \
	if (!ResolvePythonSymbol(#member, _py.member)) { \
		return fail(#member); \
	}
	M3E_PY_RESOLVE(PyGILState_Ensure)
	M3E_PY_RESOLVE(PyGILState_Release)
	M3E_PY_RESOLVE(Py_IsInitialized)
	M3E_PY_RESOLVE(Py_Initialize)
	M3E_PY_RESOLVE(PyImport_ImportModule)
	M3E_PY_RESOLVE(PyImport_AddModule)
	M3E_PY_RESOLVE(PyCFunction_New)
	M3E_PY_RESOLVE(PyModule_AddObject)
	M3E_PY_RESOLVE(PyObject_GetAttrString)
	M3E_PY_RESOLVE(PyObject_CallObject)
	M3E_PY_RESOLVE(PyObject_Str)
	M3E_PY_RESOLVE(PyUnicode_AsUTF8)
	M3E_PY_RESOLVE(PyUnicode_DecodeUTF8)
	M3E_PY_RESOLVE(PyObject_IsInstance)
	M3E_PY_RESOLVE(PyUnicode_FromString)
	M3E_PY_RESOLVE(PyUnicode_Join)
	M3E_PY_RESOLVE(PyErr_Occurred)
	M3E_PY_RESOLVE(PyErr_Fetch)
	M3E_PY_RESOLVE(PyErr_NormalizeException)
	M3E_PY_RESOLVE(PyErr_Clear)
	M3E_PY_RESOLVE(PyTuple_New)
	M3E_PY_RESOLVE(PyTuple_SetItem)
	M3E_PY_RESOLVE(PyTuple_Pack)
	M3E_PY_RESOLVE(PyList_Append)
	M3E_PY_RESOLVE(PySys_GetObject)
	M3E_PY_RESOLVE(PyArg_ParseTuple)
	M3E_PY_RESOLVE(Py_IncRef)
	M3E_PY_RESOLVE(Py_DecRef)
#undef M3E_PY_RESOLVE
	if (!ResolvePythonSymbol("_Py_NoneStruct", _py.noneObject)) {
		return fail("_Py_NoneStruct");
	}
	if (!ResolvePythonSymbol("PyUnicode_Type", _py.unicodeType)) {
		return fail("PyUnicode_Type");
	}
	if (!ResolvePythonSymbol("PyList_Type", _py.listType)) {
		return fail("PyList_Type");
	}
	return true;
}

#define PyGILState_Ensure _py.PyGILState_Ensure
#define PyGILState_Release _py.PyGILState_Release
#define Py_IsInitialized _py.Py_IsInitialized
#define Py_Initialize _py.Py_Initialize
#define PyImport_ImportModule _py.PyImport_ImportModule
#define PyImport_AddModule _py.PyImport_AddModule
#define PyCFunction_New _py.PyCFunction_New
#define PyModule_AddObject _py.PyModule_AddObject
#define PyObject_GetAttrString _py.PyObject_GetAttrString
#define PyObject_CallObject _py.PyObject_CallObject
#define PyObject_Str _py.PyObject_Str
#define PyUnicode_AsUTF8 _py.PyUnicode_AsUTF8
#define PyUnicode_DecodeUTF8 _py.PyUnicode_DecodeUTF8
#define PyUnicode_Check(o) (_py.PyObject_IsInstance(o, _py.unicodeType) == 1)
#define PyUnicode_FromString _py.PyUnicode_FromString
#define PyUnicode_Join _py.PyUnicode_Join
#define PyErr_Occurred _py.PyErr_Occurred
#define PyErr_Fetch _py.PyErr_Fetch
#define PyErr_NormalizeException _py.PyErr_NormalizeException
#define PyErr_Clear _py.PyErr_Clear
#define PyTuple_New _py.PyTuple_New
#define PyTuple_SetItem _py.PyTuple_SetItem
#define PyTuple_Pack _py.PyTuple_Pack
#define PyList_Check(o) (_py.PyObject_IsInstance(o, _py.listType) == 1)
#define PyList_Append _py.PyList_Append
#define PySys_GetObject _py.PySys_GetObject
#define PyArg_ParseTuple _py.PyArg_ParseTuple
#define Py_INCREF(o) _py.Py_IncRef(o)
#define Py_DECREF(o) _py.Py_DecRef(o)
#define Py_XDECREF(o) do { if (o) { _py.Py_DecRef(o); } } while (0)
#define Py_XINCREF(o) do { if (o) { _py.Py_IncRef(o); } } while (0)
#define Py_None (_py.noneObject)
#define Py_RETURN_NONE do { \
		_py.Py_IncRef(Py_None); \
		return Py_None; \
	} while (0)

void InstallM3eModule();

PythonRuntime::HostCallFn _hostCall;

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
		PyTuple_SetItem(tuple, index++, item);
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

// The bundled SDK .py files are plain resources; _m3e is a tiny C
// module created after Py_Initialize (no PyImport_AppendInittab needed
// with a dynamically loaded interpreter).
void InstallM3eModule() {
	const auto module = PyImport_AddModule("_m3e");
	if (!module) {
		return;
	}
	for (auto def = _m3eMethods; def->ml_name; ++def) {
		// PyModule_AddObject steals the reference.
		if (const auto fn = PyCFunction_New(def, nullptr)) {
			PyModule_AddObject(module, def->ml_name, fn);
		}
	}
}

// ------------------------------------------------------------- interpreter

// Highest-versioned python3xx.dll in a Python home (python3.dll is the
// stable-ABI shim and lacks the full API, so it is skipped).
[[nodiscard]] QString FindPythonDll(const QString &home) {
	const QDir dir(home);
	auto best = QString();
	auto bestVersion = 0;
	const auto consider = [&](const QString &name) {
		// "python311.dll" -> 311, "libpython3.11.so" -> 311
		const auto start = name.indexOf(u"python"_q) + 6;
		auto end = start;
		while (end < name.size()
				&& (name[end].isDigit() || name[end] == u'.')) {
			++end;
		}
		const auto version = name.mid(start, end - start)
			.remove(u'.')
			.toInt();
		if (version > bestVersion) {
			bestVersion = version;
			best = name;
		}
	};
	for (const auto &info : dir.entryInfoList(
			QStringList{
				u"python3??.dll"_q,
				u"libpython3*.so*"_q,
				u"libpython3*.dylib"_q,
			},
			QDir::Files)) {
		const auto name = info.fileName();
		if (name == u"python3.dll"_q || name == u"libpython3.so"_q) {
			continue;
		}
		consider(name);
	}
	return best.isEmpty() ? QString() : dir.filePath(best);
}

[[nodiscard]] bool LooksLikePythonHome(const QString &path) {
	return QFile::exists(path + u"/Lib/os.py"_q)
		|| QFile::exists(path + u"/lib/python3.11/os.py"_q)
		|| !FindPythonDll(path).isEmpty();
}

[[nodiscard]] QString FindPythonHome() {
	if (const auto env = qEnvironmentVariable("M3E_PYTHONHOME");
		!env.isEmpty()) {
		return QDir(env).absolutePath();
	}
	const auto appDir = QCoreApplication::applicationDirPath();
	for (const auto &candidate : {
			cWorkingDir() + u"tdata/python"_q,
			appDir + u"/python"_q,
			appDir + u"/../python"_q,
			appDir + u"/../../python"_q,
		}) {
		if (QFile::exists(candidate + u"/python3.dll"_q)
			|| QFile::exists(candidate + u"/python311.dll"_q)
			|| !FindPythonDll(candidate).isEmpty()) {
			return QDir(candidate).absolutePath();
		}
	}
	return QString();
}

bool _pythonReady = false;
QString _pythonError;
QString _sdkPath;

#endif // M3E_PYTHON_PLUGIN

} // namespace

void PythonRuntime::SetHostCall(HostCallFn fn) {
#ifdef M3E_PYTHON_PLUGIN
	_hostCall = std::move(fn);
#endif // M3E_PYTHON_PLUGIN
}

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
		const auto resource = QResource(u":/plugins_sdk/"_q + name);
		const auto bytes = resource.uncompressedData();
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

	auto fail = [&](const QString &message) {
		_pythonError = message;
		if (error) {
			*error = message;
		}
		return false;
	};

	auto home = FindPythonHome();
	if (home.isEmpty()) {
		// Not downloaded yet - deliberately NOT cached in _pythonError so
		// a retry after the runtime download can still succeed.
		if (error) {
			*error = u"Python runtime is not downloaded yet"_q;
		}
		return false;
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

	const auto dllPath = FindPythonDll(home);
	if (dllPath.isEmpty()) {
		return fail(u"No python shared library in "_q + home);
	}

#ifdef Q_OS_WIN
	// Let the loader find python3xx.dll next to the stdlib.
	AddDllDirectory(reinterpret_cast<LPCWSTR>(
		home.toStdWString().c_str()));
	_pythonModule = LoadLibraryW(reinterpret_cast<LPCWSTR>(
		dllPath.toStdWString().c_str()));
#else
	_pythonModule = dlopen(
		QFile::encodeName(dllPath).constData(),
		RTLD_NOW | RTLD_GLOBAL);
#endif
	if (!_pythonModule) {
		return fail(u"Cannot load "_q + dllPath);
	}
	QString symbolError;
	if (!ResolvePythonSymbols(&symbolError)) {
		return fail(symbolError);
	}

	// Point the interpreter at the downloaded home before Py_Initialize
	// (plain Py_Initialize still reads PYTHONHOME/PYTHONPATH).
#ifdef Q_OS_WIN
	SetEnvironmentVariableW(
		L"PYTHONHOME",
		home.toStdWString().c_str());
	SetEnvironmentVariableW(L"PYTHONNOUSERSITE", L"1");
	SetEnvironmentVariableW(L"PYTHONDONTWRITEBYTECODE", L"1");
#else
	setenv("PYTHONHOME", home.toUtf8().constData(), 1);
	setenv("PYTHONNOUSERSITE", "1", 1);
	setenv("PYTHONDONTWRITEBYTECODE", "1", 1);
#endif

	if (!Py_IsInitialized()) {
		Py_Initialize();
	}
	const GILGuard guard;

	InstallM3eModule();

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

bool PythonRuntime::EnsureSdkExtracted(const QString &) {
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
