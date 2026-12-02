/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/required.h"

#include <QtCore/QString>

namespace Window {
class SessionController;
} // namespace Window

namespace Plugins {

void InstallPluginFromFile(
	not_null<Window::SessionController*> controller,
	const QString &path);

} // namespace Plugins
