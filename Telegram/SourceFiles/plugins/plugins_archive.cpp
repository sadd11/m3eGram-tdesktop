/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "plugins/plugins_archive.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>

#include <gsl/gsl>
#include <minizip/unzip.h>
#include <zlib.h>

#include <algorithm>
#include <cstring>

namespace Plugins::Archive {
namespace {

constexpr int kReadChunk = 128 * 1024;

// Read-only minizip IO on a QFile (unicode path support), mirroring the
// ZipToFile writer from storage_folder_archive.cpp.
class ZipFromFile {
public:
	explicit ZipFromFile(const QString &path) : _file(path) {
	}

	[[nodiscard]] zlib_filefunc64_def funcs() {
		auto result = zlib_filefunc64_def();
		result.opaque = this;
		result.zopen64_file = &ZipFromFile::Open;
		result.zread_file = &ZipFromFile::Read;
		result.zwrite_file = &ZipFromFile::Write;
		result.ztell64_file = &ZipFromFile::Tell;
		result.zseek64_file = &ZipFromFile::Seek;
		result.zclose_file = &ZipFromFile::Close;
		result.zerror_file = &ZipFromFile::Error;
		return result;
	}

private:
	voidpf open() {
		return _file.open(QIODevice::ReadOnly) ? this : nullptr;
	}

	uLong read(void *buf, uLong size) {
		const auto result = _file.read(static_cast<char*>(buf), size);
		return (result > 0) ? uLong(result) : 0;
	}

	uLong write(const void *, uLong) {
		return 0;
	}

	[[nodiscard]] ZPOS64_T tell() {
		return ZPOS64_T(_file.pos());
	}

	long seek(ZPOS64_T offset, int origin) {
		const auto position = (origin == ZLIB_FILEFUNC_SEEK_SET)
			? int64(offset)
			: (origin == ZLIB_FILEFUNC_SEEK_CUR)
			? (_file.pos() + int64(offset))
			: (_file.size() + int64(offset));
		return _file.seek(position) ? 0 : -1;
	}

	int close() {
		_file.close();
		return 0;
	}

	[[nodiscard]] int error() {
		return (_file.error() == QFileDevice::NoError) ? 0 : -1;
	}

	static voidpf Open(voidpf opaque, const void *, int) {
		return static_cast<ZipFromFile*>(opaque)->open();
	}

	static uLong Read(voidpf opaque, voidpf, void *buf, uLong size) {
		return static_cast<ZipFromFile*>(opaque)->read(buf, size);
	}

	static uLong Write(
			voidpf opaque,
			voidpf,
			const void *buf,
			uLong size) {
		return static_cast<ZipFromFile*>(opaque)->write(buf, size);
	}

	static ZPOS64_T Tell(voidpf opaque, voidpf) {
		return static_cast<ZipFromFile*>(opaque)->tell();
	}

	static long Seek(
			voidpf opaque,
			voidpf,
			ZPOS64_T offset,
			int origin) {
		return static_cast<ZipFromFile*>(opaque)->seek(offset, origin);
	}

	static int Close(voidpf opaque, voidpf) {
		return static_cast<ZipFromFile*>(opaque)->close();
	}

	static int Error(voidpf opaque, voidpf) {
		return static_cast<ZipFromFile*>(opaque)->error();
	}

	QFile _file;

};

} // namespace

bool IsZipFile(const QString &path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return false;
	}
	return file.peek(4).startsWith("PK");
}

std::optional<QByteArray> ReadEntry(
		const QString &path,
		const QStringList &preferredNames,
		const QString &extension,
		QString *entryName) {
	auto io = ZipFromFile(path);
	auto funcs = io.funcs();
	const auto zip = unzOpen2_64("", &funcs);
	if (!zip) {
		return std::nullopt;
	}
	auto guard = gsl::finally([&] { unzClose(zip); });
	auto names = QStringList();
	for (auto pass = 0; pass != 2; ++pass) {
		auto status = unzGoToFirstFile(zip);
		while (status == UNZ_OK) {
			auto info = unz_file_info64();
			char name[2048] = { 0 };
			if (unzGetCurrentFileInfo64(
					zip,
					&info,
					name,
					sizeof(name) - 1,
					nullptr,
					0,
					nullptr,
					0) != UNZ_OK) {
				break;
			}
			const auto entry = QString::fromUtf8(name);
			const auto matched = (pass == 0)
				? preferredNames.contains(entry)
				: entry.endsWith(extension, Qt::CaseInsensitive);
			if (matched
				&& unzOpenCurrentFile(zip) == UNZ_OK) {
				auto data = QByteArray();
				auto buffer = QByteArray(kReadChunk, 0);
				while (true) {
					const auto read = unzReadCurrentFile(
						zip,
						buffer.data(),
						kReadChunk);
					if (read < 0) {
						break;
					} else if (!read) {
						break;
					}
					data.append(buffer.data(), int(read));
				}
				unzCloseCurrentFile(zip);
				if (entryName) {
					*entryName = entry;
				}
				return data;
			}
			status = unzGoToNextFile(zip);
		}
	}
	return std::nullopt;
}

bool ExtractAll(
		const QString &path,
		const QString &destDir,
		QString *error) {
	auto io = ZipFromFile(path);
	auto funcs = io.funcs();
	const auto zip = unzOpen2_64("", &funcs);
	if (!zip) {
		if (error) {
			*error = u"Cannot open archive"_q;
		}
		return false;
	}
	auto guard = gsl::finally([&] { unzClose(zip); });
	QDir().mkpath(destDir);
	auto status = unzGoToFirstFile(zip);
	while (status == UNZ_OK) {
		auto info = unz_file_info64();
		char name[2048] = { 0 };
		if (unzGetCurrentFileInfo64(
				zip,
				&info,
				name,
				sizeof(name) - 1,
				nullptr,
				0,
				nullptr,
				0) != UNZ_OK) {
			break;
		}
		const auto entry = QString::fromUtf8(name);
		// Reject absolute paths and parent traversal.
		if (entry.startsWith(u'/'_q)
			|| entry.contains(u".."_q)
			|| entry.contains(u'\\'_q)) {
			status = unzGoToNextFile(zip);
			continue;
		}
		const auto target = QDir(destDir).filePath(entry);
		if (entry.endsWith(u'/'_q)) {
			QDir().mkpath(target);
		} else {
			QDir().mkpath(QFileInfo(target).absolutePath());
			if (unzOpenCurrentFile(zip) == UNZ_OK) {
				QFile out(target);
				if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
					auto buffer = QByteArray(kReadChunk, 0);
					while (true) {
						const auto read = unzReadCurrentFile(
							zip,
							buffer.data(),
							kReadChunk);
						if (read <= 0) {
							break;
						}
						out.write(buffer.constData(), int(read));
					}
				}
				unzCloseCurrentFile(zip);
			}
		}
		status = unzGoToNextFile(zip);
	}
	return true;
}

namespace {

// Streaming reader over a gzipped tar (install_only SDKs are ~50 MB
// compressed / ~200 MB unpacked, so nothing is buffered whole).
class TarReader final {
public:
	explicit TarReader(const QString &path) {
		_file = gzopen(QFile::encodeName(path).constData(), "rb");
	}
	~TarReader() {
		if (_file) {
			gzclose(_file);
		}
	}
	TarReader(const TarReader &) = delete;
	TarReader &operator=(const TarReader &) = delete;

	[[nodiscard]] bool ok() const {
		return _file != nullptr;
	}
	[[nodiscard]] bool read(void *dst, size_t size) {
		size_t done = 0;
		while (done < size) {
			const auto got = gzread(
				_file,
				static_cast<char*>(dst) + done,
				unsigned(size - done));
			if (got <= 0) {
				return false;
			}
			done += size_t(got);
		}
		return true;
	}
	[[nodiscard]] bool skip(quint64 size) {
		auto buffer = QByteArray(64 * 1024, 0);
		while (size > 0) {
			const auto chunk = std::min<quint64>(size, buffer.size());
			if (!read(buffer.data(), size_t(chunk))) {
				return false;
			}
			size -= chunk;
		}
		return true;
	}

private:
	gzFile _file = nullptr;
};

[[nodiscard]] QString TarField(
		const char *header,
		int offset,
		int length) {
	const auto raw = QByteArray::fromRawData(header + offset, length);
	return QString::fromUtf8(raw.constData(), raw.indexOf('\0'));
}

[[nodiscard]] quint64 TarSize(const char *header) {
	// Size is an octal ASCII field; base-256 (binary) sizes are not used
	// by python-build-standalone archives.
	auto value = quint64(0);
	for (auto i = 124; i < 136; ++i) {
		const auto c = uchar(header[i]);
		if (c < '0' || c > '7') {
			break;
		}
		value = value * 8 + quint64(c - '0');
	}
	return value;
}

} // namespace

bool ExtractTarGz(
		const QString &path,
		const QString &destDir,
		QString *error) {
	auto tar = TarReader(path);
	if (!tar.ok()) {
		if (error) {
			*error = u"Cannot open archive"_q;
		}
		return false;
	}
	QDir().mkpath(destDir);
	auto header = QByteArray(512, 0);
	auto longName = QString();
	auto files = 0;
	while (tar.read(header.data(), 512)) {
		if (header.startsWith(QByteArray(512, 0))) {
			break; // end-of-archive marker
		}
		const auto type = header[156];
		const auto size = TarSize(header.constData());
		const auto name = TarField(header.constData(), 0, 100);
		const auto prefix = TarField(header.constData(), 345, 155);
		auto entry = name;
		if (!prefix.isEmpty() && !name.isEmpty()) {
			entry = prefix + u'/' + name;
		}
		const auto pad = (512 - (size % 512)) % 512;

		if (type == 'L') { // GNU long name: data is the real entry name
			auto data = QByteArray(int(size), 0);
			if (!tar.read(data.data(), data.size())
				|| !tar.skip(pad)) {
				break;
			}
			longName = QString::fromUtf8(
				data.constData(),
				data.indexOf('\0'));
			continue;
		}
		if (type == 'x' || type == 'g') { // pax extended header
			auto data = QByteArray(int(size), 0);
			if (!tar.read(data.data(), data.size())
				|| !tar.skip(pad)) {
				break;
			}
			if (type == 'x') {
				// Records look like "27 path=python/Lib/foo.py\n".
				const auto text = QString::fromUtf8(data);
				const auto pos = text.indexOf(u" path="_q);
				if (pos >= 0) {
					const auto end = text.indexOf(
						u'\n',
						pos + 6);
					longName = text.mid(
						pos + 6,
						(end < 0 ? text.size() : end) - pos - 6);
				}
			}
			continue;
		}
		if (!longName.isEmpty()) {
			entry = longName;
			longName.clear();
		}

		if (entry.isEmpty()
			|| entry.startsWith(u'/'_q)
			|| entry.contains(u".."_q)
			|| entry.contains(u'\\'_q)) {
			if (!tar.skip(size + pad)) {
				break;
			}
			continue;
		}
		const auto target = QDir(destDir).filePath(entry);
		if (type == '5') { // directory
			QDir().mkpath(target);
			if (!tar.skip(size + pad)) {
				break;
			}
			continue;
		}
		if (type != '0' && type != '\0' && type != 0) {
			// symlinks, devices, etc: skip payload entirely.
			if (!tar.skip(size + pad)) {
				break;
			}
			continue;
		}
		QDir().mkpath(QFileInfo(target).absolutePath());
		QFile out(target);
		if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			if (!tar.skip(size + pad)) {
				break;
			}
			continue;
		}
		auto buffer = QByteArray(kReadChunk, 0);
		auto left = size;
		while (left > 0) {
			const auto chunk = std::min<quint64>(left, buffer.size());
			if (!tar.read(buffer.data(), size_t(chunk))) {
				break;
			}
			out.write(buffer.constData(), int(chunk));
			left -= chunk;
		}
		out.close();
		if (!tar.skip(pad)) {
			break;
		}
		++files;
	}
	if (error && files == 0) {
		*error = u"Archive contains no files"_q;
		return false;
	}
	return true;
}

} // namespace Plugins::Archive
