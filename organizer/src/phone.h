/*
 * The phone's side of zacOrganizer.
 *
 * The Phone extra connects a phone with KDE Connect (its Share action saves
 * files in the Downloads folder) and Syncthing (the "ZacOS Share" folder and
 * any other folder in ~/.local/state/syncthing/config.xml).  This watches
 * those folders for .ics exports and keeps their appointments in phone.ics.
 *
 * The phone is the source: its events are read-only in the organizer.  An
 * already imported file is not imported again until its contents change.
 */
#pragma once

#include "model.h"

#include <QFileSystemWatcher>
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QStringList>
#include <QTimer>

#include <functional>

namespace organizer {

class PhoneCalendar {
public:
	explicit PhoneCalendar(const QString &dataDirectory);

	void start(const std::function<void()> &changed);
	void stop();
	void scanNow();

	/* Import one .ics directly, e.g. from an MTP phone.  Returns true when
	 * the file was new or changed; *error says why not otherwise. */
	bool importExternalFile(const QString &path, QString *error = nullptr);

	QList<Event> events() const { return m_events; }
	QString statusText() const;
	QStringList watchedDirectories() const { return m_directories; }
	QStringList sourceFiles() const;
	QString shareDirectory() const;
	bool syncthingFound() const { return m_syncthingFound; }
	bool kdeConnectFound() const { return m_kdeConnectFound; }
	QString lastError() const { return m_lastError; }

private:
	struct FileState {
		QString hash;
		QStringList uids;
	};

	void discoverDirectories();
	void loadState();
	bool saveState();
	bool savePhoneFile();
	void scheduleScan();
	void scanDirectory(const QString &directory, int depth);
	void importFile(const QString &path);
	bool importFilePath(const QString &path, QString *error);
	QList<Event> parsePhoneFile(const QString &path, const QByteArray &data, QString *error);

	QString m_dataDirectory;
	QList<Event> m_events;
	QMap<QString, FileState> m_files;
	QStringList m_directories;
	QString m_shareDirectory;
	QString m_lastError;
	QDateTime m_lastScan;
	bool m_syncthingFound = false;
	bool m_kdeConnectFound = false;
	bool m_changed = false;
	bool m_started = false;
	std::function<void()> m_changedCallback;

	QFileSystemWatcher m_watcher;
	QTimer m_debounce;
	QTimer m_rescan;
	QSet<QString> m_seenFiles;
};

/* A phone's MTP storage often appears under $XDG_RUNTIME_DIR/gvfs as
 * mtp:host=... directories.  These helpers list those mounts and the .ics
 * files in the places a phone's calendar export is normally saved. */
struct UsbCalendarFile {
	QString path;
	qint64 size = 0;
	QDateTime modified;
};

QStringList phoneUsbMounts();
QList<UsbCalendarFile> phoneUsbCalendarFiles(QString *error = nullptr);

} // namespace organizer
