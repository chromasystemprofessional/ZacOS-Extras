#include "phone.h"

#include "ical.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QXmlStreamReader>

#include <algorithm>

namespace organizer {
namespace {

QString expandedPath(const QString &path)
{
	if (path.startsWith(QStringLiteral("~/"))) {
		return QDir::homePath() + path.mid(1);
	}
	if (path == QStringLiteral("~")) {
		return QDir::homePath();
	}
	if (QDir::isRelativePath(path)) {
		return QDir::home().absoluteFilePath(path);
	}
	return path;
}

QString statePath()
{
	QString base = qEnvironmentVariable("XDG_STATE_HOME");
	if (base.isEmpty()) {
		base = QDir::homePath() + QStringLiteral("/.local/state");
	}
	return base + QStringLiteral("/syncthing/config.xml");
}

QString hashBytes(const QByteArray &data)
{
	return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

} // namespace

PhoneCalendar::PhoneCalendar(const QString &dataDirectory)
	: m_dataDirectory(dataDirectory)
{
	QDir().mkpath(m_dataDirectory);
	QFile::setPermissions(m_dataDirectory, QFileDevice::ReadOwner | QFileDevice::WriteOwner
		| QFileDevice::ExeOwner);
	m_debounce.setSingleShot(true);
	m_debounce.setInterval(1200);
	QObject::connect(&m_debounce, &QTimer::timeout, [this] { scanNow(); });
	m_rescan.setInterval(30000);
	QObject::connect(&m_rescan, &QTimer::timeout, [this] { scanNow(); });

	QFile phone(m_dataDirectory + QStringLiteral("/phone.ics"));
	if (phone.open(QIODevice::ReadOnly)) {
		QString error;
		m_events = parseCalendar(phone.readAll(), &error);
		for (Event &event : m_events) {
			event.phone = true;
			event.google = false;
			event.googleCalendarId.clear();
			event.googleId.clear();
			event.googleEtag.clear();
		}
		if (!error.isEmpty()) {
			m_lastError = QStringLiteral("phone.ics: %1").arg(error);
		}
	}
}

void PhoneCalendar::start(const std::function<void()> &changed)
{
	m_changedCallback = changed;
	if (m_started) {
		return;
	}
	m_started = true;
	loadState();
	discoverDirectories();
	if (!m_directories.isEmpty()) {
		m_watcher.addPaths(m_directories);
	}
	QObject::connect(&m_watcher, &QFileSystemWatcher::directoryChanged,
		[this](const QString &) { scheduleScan(); });
	m_rescan.start();
	scanNow();
}

void PhoneCalendar::stop()
{
	m_started = false;
	m_rescan.stop();
	m_debounce.stop();
	if (!m_watcher.directories().isEmpty()) {
		m_watcher.removePaths(m_watcher.directories());
	}
}

void PhoneCalendar::scheduleScan()
{
	m_debounce.start();
}

void PhoneCalendar::discoverDirectories()
{
	m_directories.clear();
	m_syncthingFound = false;
	m_kdeConnectFound = false;
	m_shareDirectory.clear();

	const QString configured = qEnvironmentVariable("ZACOS9_ORGANIZER_PHONE_DIRS");
	if (!configured.isEmpty()) {
		for (const QString &part : configured.split(QLatin1Char(':'), Qt::SkipEmptyParts)) {
			const QString dir = expandedPath(part.trimmed());
			if (QFileInfo(dir).isDir() && !m_directories.contains(dir)) {
				m_directories.append(dir);
			}
		}
		m_shareDirectory = m_directories.value(0);
	} else {
		QFile config(statePath());
		if (config.exists()) {
			m_syncthingFound = true;
			if (config.open(QIODevice::ReadOnly)) {
				QXmlStreamReader xml(&config);
				int depth = 0;
				while (!xml.atEnd()) {
					const QXmlStreamReader::TokenType token = xml.readNext();
					if (token == QXmlStreamReader::StartElement) {
						depth++;
						/* Syncthing's config has a top-level <folder> for each
						 * real share, and nested <folder> entries under
						 * <defaults> and <device>.  Only the top-level ones are
						 * folders: <defaults><folder path="~"> is not. */
						if (depth == 2 && xml.name() == QStringLiteral("folder")) {
							const QString path = expandedPath(
								xml.attributes().value(QStringLiteral("path")).toString());
							if (!path.isEmpty() && QFileInfo(path).isDir()
									&& !m_directories.contains(path)) {
								m_directories.append(path);
								if (m_shareDirectory.isEmpty()
										&& xml.attributes().value(QStringLiteral("label"))
											== QStringLiteral("ZacOS Share")) {
									m_shareDirectory = path;
								}
							}
						}
					} else if (token == QXmlStreamReader::EndElement) {
						depth--;
					}
				}
			}
		}

		const QString home = QDir::homePath();
		const QStringList standard = {
			home + QStringLiteral("/Documents/ZacOS Share"),
			home + QStringLiteral("/Documents/ZacOS Share/Calendar"),
			QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
			home + QStringLiteral("/Downloads"),
		};
		for (const QString &dir : standard) {
			if (QFileInfo(dir).isDir() && !m_directories.contains(dir)) {
				m_directories.append(dir);
			}
		}

		if (m_shareDirectory.isEmpty()) {
			const QString share = home + QStringLiteral("/Documents/ZacOS Share");
			if (QFileInfo(share).isDir()) {
				m_shareDirectory = share;
			}
		}
		if (m_shareDirectory.isEmpty()) {
			m_shareDirectory = m_directories.value(0);
		}

		const QString trusted = QDir::homePath() + QStringLiteral("/.config/kdeconnect/trusted_devices");
		QFile devices(trusted);
		if (QStandardPaths::findExecutable(QStringLiteral("kdeconnect-cli")).size() > 0
				|| (devices.exists() && devices.size() > 0)) {
			m_kdeConnectFound = true;
		}
	}
}

void PhoneCalendar::loadState()
{
	QFile file(m_dataDirectory + QStringLiteral("/phone-imports.json"));
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
	if (!document.isObject()) {
		return;
	}
	const QJsonObject files = document.object().value(QStringLiteral("files")).toObject();
	for (auto it = files.begin(); it != files.end(); ++it) {
		const QJsonObject entry = it.value().toObject();
		FileState state;
		state.hash = entry.value(QStringLiteral("hash")).toString();
		for (const QJsonValue &uid : entry.value(QStringLiteral("uids")).toArray()) {
			state.uids.append(uid.toString());
		}
		m_files.insert(it.key(), state);
	}
}

bool PhoneCalendar::saveState()
{
	QJsonObject files;
	for (auto it = m_files.begin(); it != m_files.end(); ++it) {
		QJsonObject entry;
		entry.insert(QStringLiteral("hash"), it.value().hash);
		QJsonArray uids;
		for (const QString &uid : it.value().uids) {
			uids.append(uid);
		}
		entry.insert(QStringLiteral("uids"), uids);
		files.insert(it.key(), entry);
	}
	QJsonObject root;
	root.insert(QStringLiteral("version"), 1);
	root.insert(QStringLiteral("files"), files);
	const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Indented);

	QSaveFile out(m_dataDirectory + QStringLiteral("/phone-imports.json"));
	if (!out.open(QIODevice::WriteOnly)) {
		m_lastError = QStringLiteral("phone-imports.json couldn't be written.");
		return false;
	}
	if (out.write(data) != data.size() || !out.commit()) {
		m_lastError = QStringLiteral("phone-imports.json couldn't be written.");
		return false;
	}
	QFile::setPermissions(m_dataDirectory + QStringLiteral("/phone-imports.json"),
		QFileDevice::ReadOwner | QFileDevice::WriteOwner);
	return true;
}

bool PhoneCalendar::savePhoneFile()
{
	QSaveFile out(m_dataDirectory + QStringLiteral("/phone.ics"));
	if (!out.open(QIODevice::WriteOnly)) {
		m_lastError = QStringLiteral("phone.ics couldn't be written.");
		return false;
	}
	const QByteArray data = writeCalendar(m_events);
	if (out.write(data) != data.size() || !out.commit()) {
		m_lastError = QStringLiteral("phone.ics couldn't be written.");
		return false;
	}
	QFile::setPermissions(m_dataDirectory + QStringLiteral("/phone.ics"),
		QFileDevice::ReadOwner | QFileDevice::WriteOwner);
	return true;
}

QList<Event> PhoneCalendar::parsePhoneFile(const QString &path, const QByteArray &data,
		QString *error)
{
	QList<Event> events = parseCalendar(data, error);
	for (Event &event : events) {
		event.phone = true;
		event.google = false;
		event.googleCalendarId.clear();
		event.googleId.clear();
		event.googleEtag.clear();
		event.sourceFile = path;
		if (event.generatedUid) {
			/* A file without UIDs must still produce the same UID for the same
			 * appointment, even if the export gets a new file name. */
			const QByteArray seed = (event.summary + QLatin1Char('|')
				+ event.start.toString(Qt::ISODate) + QLatin1Char('|')
				+ event.effectiveEnd().toString(Qt::ISODate) + QLatin1Char('|')
				+ event.location).toUtf8();
			event.uid = QStringLiteral("phone-")
				+ QString::fromLatin1(QCryptographicHash::hash(seed, QCryptographicHash::Sha1).toHex().left(24));
			event.generatedUid = false;
		}
	}
	return events;
}

void PhoneCalendar::importFile(const QString &path)
{
	const QString absolute = QFileInfo(path).absoluteFilePath();
	if (m_seenFiles.contains(absolute) || m_seenFiles.size() > 400) {
		return;
	}
	m_seenFiles.insert(absolute);
	QString error;
	if (importFilePath(absolute, &error)) {
		m_changed = true;
	}
	if (!error.isEmpty()) {
		m_lastError = error;
	}
}

bool PhoneCalendar::importFilePath(const QString &path, QString *error)
{
	const QString absolute = QFileInfo(path).absoluteFilePath();
	QFile file(absolute);
	if (!file.open(QIODevice::ReadOnly)) {
		if (error) {
			*error = QStringLiteral("%1 couldn't be read: %2")
				.arg(QFileInfo(absolute).fileName(), file.errorString());
		}
		return false;
	}
	if (file.size() > 4 * 1024 * 1024) {
		if (error) {
			*error = QStringLiteral("%1 is too large for a calendar export.")
				.arg(QFileInfo(absolute).fileName());
		}
		return false;
	}
	const QByteArray data = file.readAll();
	if (file.error() != QFileDevice::NoError) {
		if (error) {
			*error = QStringLiteral("%1 couldn't be read: %2")
				.arg(QFileInfo(absolute).fileName(), file.errorString());
		}
		return false;
	}
	const QString hash = hashBytes(data);

	const FileState old = m_files.value(absolute);
	if (!old.hash.isEmpty() && old.hash == hash) {
		return false;
	}

	QString parseError;
	const QList<Event> imported = parsePhoneFile(absolute, data, &parseError);
	if (!parseError.isEmpty()) {
		if (error) {
			*error = QStringLiteral("%1: %2").arg(QFileInfo(absolute).fileName(), parseError);
		}
		return false;
	}
	QStringList uids;
	for (const Event &event : imported) {
		uids.append(event.uid);
	}

	/* Take the previous version of this file out before adding the new one. */
	if (!old.uids.isEmpty()) {
		QSet<QString> remove;
		for (const QString &uid : old.uids) {
			remove.insert(uid);
		}
		m_events.erase(std::remove_if(m_events.begin(), m_events.end(), [&](const Event &event) {
			return remove.contains(event.uid)
				&& (event.sourceFile.isEmpty() || event.sourceFile == absolute);
		}), m_events.end());
	}

	for (const Event &source : imported) {
		Event event = source;
		bool replaced = false;
		for (Event &existing : m_events) {
			if (existing.uid == event.uid) {
				existing = event;
				replaced = true;
				break;
			}
		}
		if (!replaced) {
			m_events.append(event);
		}
	}

	FileState state;
	state.hash = hash;
	state.uids = uids;
	m_files.insert(absolute, state);
	return true;
}

bool PhoneCalendar::importExternalFile(const QString &path, QString *error)
{
	m_lastError.clear();
	QString localError;
	if (!importFilePath(path, &localError)) {
		if (!localError.isEmpty()) {
			m_lastError = localError;
			if (error) {
				*error = localError;
			}
		} else if (error) {
			*error = QStringLiteral("That calendar has already been imported.");
		}
		return false;
	}
	if (!savePhoneFile() || !saveState()) {
		if (error) {
			*error = m_lastError;
		}
		return false;
	}
	if (m_changedCallback) {
		m_changedCallback();
	}
	return true;
}

void PhoneCalendar::scanDirectory(const QString &directory, int depth)
{
	QDir dir(directory);
	if (!dir.exists() || depth > 3) {
		return;
	}
	const QFileInfoList entries = dir.entryInfoList(
		QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
	for (const QFileInfo &entry : entries) {
		if (entry.isDir()) {
			if (entry.fileName().startsWith(QLatin1Char('.'))
					|| entry.fileName() == QStringLiteral("node_modules")) {
				continue;
			}
			scanDirectory(entry.absoluteFilePath(), depth + 1);
			continue;
		}
		if (!entry.fileName().endsWith(QStringLiteral(".ics"), Qt::CaseInsensitive)) {
			continue;
		}
		if (entry.size() <= 0 || entry.size() > 4 * 1024 * 1024) {
			continue;
		}
		importFile(entry.absoluteFilePath());
	}
}

void PhoneCalendar::scanNow()
{
	m_seenFiles.clear();
	m_changed = false;
	m_lastError.clear();
	for (const QString &directory : m_directories) {
		scanDirectory(directory, 0);
	}
	m_lastScan = QDateTime::currentDateTime();

	if (m_changed) {
		savePhoneFile();
		saveState();
		if (m_changedCallback) {
			m_changedCallback();
		}
	} else {
		/* The watch list can be stale after a folder is created or removed. */
		discoverDirectories();
		const QStringList current = m_watcher.directories();
		QSet<QString> wanted;
		for (const QString &directory : m_directories) {
			wanted.insert(directory);
		}
		for (const QString &directory : current) {
			if (!wanted.contains(directory)) {
				m_watcher.removePath(directory);
			}
		}
		for (const QString &directory : m_directories) {
			if (!current.contains(directory)) {
				m_watcher.addPath(directory);
			}
		}
	}
}

QStringList PhoneCalendar::sourceFiles() const
{
	QStringList files = m_files.keys();
	files.sort();
	return files;
}

QString PhoneCalendar::shareDirectory() const
{
	return m_shareDirectory;
}

QString PhoneCalendar::statusText() const
{
	QString count = QStringLiteral("Phone: %1 event%2")
		.arg(m_events.size())
		.arg(m_events.size() == 1 ? QString() : QStringLiteral("s"));
	if (m_events.isEmpty() && m_files.isEmpty()) {
		count = QStringLiteral("Phone: no calendar exported yet");
	}
	if (m_lastScan.isValid()) {
		count += QStringLiteral(" · checked %1").arg(m_lastScan.toString(QStringLiteral("h:mm AP")));
	}
	return count;
}

QStringList phoneUsbMounts()
{
	QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
	if (runtime.isEmpty()) {
		runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
	}
	if (runtime.isEmpty()) {
		return {};
	}
	QDir gvfs(runtime + QStringLiteral("/gvfs"));
	if (!gvfs.exists()) {
		return {};
	}
	QStringList mounts;
	for (const QString &name : gvfs.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
		if (name.startsWith(QStringLiteral("mtp:"))) {
			mounts.append(gvfs.absoluteFilePath(name));
		}
	}
	mounts.sort();
	return mounts;
}

QList<UsbCalendarFile> phoneUsbCalendarFiles(QString *error)
{
	if (error) {
		error->clear();
	}
	const QStringList mounts = phoneUsbMounts();
	if (mounts.isEmpty()) {
		if (error) {
			*error = QStringLiteral("No phone storage is mounted.  Plug the phone in, choose "
				"“File transfer” or “Android Auto” on its USB notification, then try again.");
		}
		return {};
	}

	QList<UsbCalendarFile> files;
	QSet<QString> seen;
	std::function<void(const QString &, int)> scan;
	scan = [&](const QString &directory, int depth) {
		QDir dir(directory);
		if (!dir.exists() || files.size() >= 100) {
			return;
		}
		const QFileInfoList entries = dir.entryInfoList(
			QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
		for (const QFileInfo &entry : entries) {
			if (entry.isDir()) {
				if (depth > 0 && !entry.fileName().startsWith(QLatin1Char('.'))) {
					scan(entry.absoluteFilePath(), depth - 1);
				}
				continue;
			}
			if (!entry.fileName().endsWith(QStringLiteral(".ics"), Qt::CaseInsensitive)) {
				continue;
			}
			const QString path = entry.absoluteFilePath();
			if (seen.contains(path)) {
				continue;
			}
			seen.insert(path);
			UsbCalendarFile file;
			file.path = path;
			file.size = entry.size();
			file.modified = entry.lastModified();
			files.append(file);
			if (files.size() >= 100) {
				return;
			}
		}
	};

	for (const QString &mount : mounts) {
		const QStringList roots = {
			mount,
			mount + QStringLiteral("/Internal storage"),
			mount + QStringLiteral("/Internal shared storage"),
			mount + QStringLiteral("/Phone"),
			mount + QStringLiteral("/Card"),
			mount + QStringLiteral("/SD card"),
			mount + QStringLiteral("/Storage"),
		};
		for (const QString &root : roots) {
			scan(root, 0);
			for (const QString &name : { QStringLiteral("Download"), QStringLiteral("Documents"),
				     QStringLiteral("Calendar"), QStringLiteral("Downloads") }) {
				scan(root + QLatin1Char('/') + name, 1);
			}
		}
	}

	std::sort(files.begin(), files.end(), [](const UsbCalendarFile &a, const UsbCalendarFile &b) {
		return a.modified > b.modified;
	});
	if (files.isEmpty() && error) {
		*error = QStringLiteral("The phone is connected, but no .ics file was found.  On the "
			"phone, open Calendar, export the calendar, and save it in Download or Documents.");
	}
	return files;
}

} // namespace organizer
