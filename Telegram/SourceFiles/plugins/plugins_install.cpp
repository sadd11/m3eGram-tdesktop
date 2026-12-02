/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "plugins/plugins_install.h"

#include "lang/lang_keys.h"
#include "plugins/plugins_archive.h"
#include "plugins/plugins_manager.h"
#include "plugins/plugins_runtime.h"
#include "ui/boxes/confirm_box.h"
#include "window/window_session_controller.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>

namespace Plugins {

void InstallPluginFromFile(
		not_null<Window::SessionController*> controller,
		const QString &path) {
	const auto manager = &Manager::Instance();
	const auto info = QFileInfo(path);
	const auto suffix = info.suffix().toLower();
	const auto packagedJs = (suffix == u"jplugin");
	const auto js = (suffix == u"js") || packagedJs;
	if (!js && suffix != u"plugin" && suffix != u"py"
		&& suffix != u"elyx" && suffix != u"eaf") {
		controller->showToast(tr::lng_m3e_plugins_unknown_format(tr::now));
		return;
	}
	auto base = info.completeBaseName();
	base.replace(QRegularExpression(u"[^\\w\\-. ]"_q), u"_"_q);
	if (base.isEmpty()) {
		base = u"plugin"_q;
	}
	const auto name = base + u'.' + (js ? u"js"_q : suffix);
	const auto folder = QDir(manager->pluginsFolder());
	const auto target = folder.filePath(name);
	if (QFileInfo::exists(target)) {
		controller->showToast(tr::lng_m3e_plugins_exists(tr::now));
		return;
	}

	const auto reportError = [=](const QString &details = QString()) {
		const auto title = tr::lng_m3e_plugins_install_failed(tr::now);
		controller->show(Ui::MakeInformBox({
			.text = details.isEmpty() ? title : title + u"\n\n"_q + details,
		}));
	};
	auto data = QByteArray();
	if (packagedJs) {
		const auto entry = Archive::ReadEntry(
			path,
			{ u"plugin.js"_q, u"main.js"_q },
			u".js"_q,
			nullptr);
		if (!entry) {
			reportError(tr::lng_m3e_plugins_no_script(tr::now));
			return;
		}
		data = *entry;
	} else {
		auto file = QFile(path);
		if (!file.open(QIODevice::ReadOnly)) {
			reportError(file.errorString());
			return;
		}
		data = file.readAll();
		if (file.error() != QFileDevice::NoError) {
			reportError(file.errorString());
			return;
		}
	}

	if (js) {
		auto runtime = Runtime();
		const auto guard = DispatchGuard(&runtime);
		if (!runtime.checkSyntax(data, name)) {
			reportError(runtime.lastError());
			return;
		}
	}

	auto out = QSaveFile(target);
	if (!out.open(QIODevice::WriteOnly)
		|| out.write(data) != data.size()
		|| !out.commit()) {
		reportError(out.errorString());
		return;
	}
	manager->reload();
	controller->showToast(tr::lng_m3e_plugins_installed(tr::now));
}

} // namespace Plugins
