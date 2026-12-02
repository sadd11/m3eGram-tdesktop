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

#include <optional>

namespace Plugins::Archive {

// WafGram: shared read-only minizip helpers for plugin packages
// (.plugin / .elyx / .eaf archives).

[[nodiscard]] bool IsZipFile(const QString &path);

// Read one entry: first tries `preferredNames` (exact match), then any
// entry ending with `extension`. Returns the bytes and the entry name.
[[nodiscard]] std::optional<QByteArray> ReadEntry(
	const QString &path,
	const QStringList &preferredNames,
	const QString &extension,
	QString *entryName = nullptr);

// Extract every file of the archive into `destDir` (created as needed).
// Returns false on open/extract failure.
[[nodiscard]] bool ExtractAll(
	const QString &path,
	const QString &destDir,
	QString *error = nullptr);

// WafGram: extract a .tar.gz (python-build-standalone "install_only"
// archives) into `destDir`. Handles ustar prefixes, GNU long names and
// basic pax path overrides; symlinks and exotic types are skipped.
[[nodiscard]] bool ExtractTarGz(
	const QString &path,
	const QString &destDir,
	QString *error = nullptr);

} // namespace Plugins::Archive
