/*
 * A Google Calendar account, two-way, through the Google Calendar API v3.
 *
 * Google stopped accepting passwords for CalDAV, so this uses OAuth 2.0 for
 * desktop applications (loopback redirect + PKCE).  The refresh token lives
 * in the Secret Service keychain through secret-tool; the account setup and
 * selected calendars live in google-account.json.  Event data is cached in
 * google.ics so the calendar still opens when the network is down; edits are
 * sent to Google immediately and a failed edit is reported, not silently kept.
 */
#pragma once

#include "model.h"

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QObject>
#include <QStringList>

#include <functional>

class QTcpServer;
class QJsonObject;

namespace organizer {

struct GoogleCalendarInfo {
	QString id;
	QString summary;
	QString accessRole; /* owner, writer, reader, freeBusyReader */
	bool primary = false;
	bool selected = false;

	bool writable() const { return accessRole == QStringLiteral("owner")
		|| accessRole == QStringLiteral("writer"); }
};

class GoogleCalendar : public QObject {
public:
	explicit GoogleCalendar(const QString &dataDirectory, QObject *parent = nullptr);

	void load();
	bool configured() const { return !m_clientId.isEmpty(); }
	bool hasBuiltInClient() const { return !m_builtInClientId.isEmpty()
		&& !m_builtInClientSecret.isEmpty(); }
	bool usingBuiltInClient() const { return m_usingBuiltIn; }
	bool hasAccount() const { return !m_calendars.isEmpty(); }
	bool signedIn() const { return !m_token.refresh.isEmpty(); }
	QString clientId() const { return m_clientId; }
	QString clientSecret() const { return m_clientSecret; }
	void setCredentials(const QString &clientId, const QString &clientSecret);
	void setContactsScope(bool enabled) { m_contactsScope = enabled; }
	bool contactsScope() const { return m_contactsScope; }
	QString accountLabel() const { return m_accountLabel; }
	QList<GoogleCalendarInfo> calendars() const { return m_calendars; }
	QList<GoogleCalendarInfo> writableCalendars() const;
	void setCalendarSelection(const QStringList &calendarIds);
	QList<Event> events() const { return m_events; }
	QDateTime lastSync() const { return m_lastSync; }
	QString lastError() const { return m_lastError; }
	bool autoSync() const { return m_autoSync; }
	void setAutoSync(bool enabled);

	void beginSignIn(const std::function<void(bool, const QString &)> &done);
	void cancelSignIn();
	void fetchCalendars(const std::function<void(bool, const QString &)> &done);
	void signOut();
	void removeAccount();
	bool saveConfig();

	void syncNow(const std::function<void(bool, const QString &)> &done);

	void createEvent(const Event &event, const QString &calendarId,
		std::function<void(bool, Event, QString)> done);
	void updateEvent(const Event &event, std::function<void(bool, Event, QString)> done);
	void deleteEvent(const Event &event, std::function<void(bool, QString)> done);

private:
	struct Token {
		QString access;
		QString refresh;
		QDateTime expiry;
	};

	void ensureToken(const std::function<void(bool, const QString &)> &done);
	void loadBuiltInClient();
	void loadToken(const std::function<void(bool, const QString &)> &done);
	void saveToken(const std::function<void(bool, const QString &)> &done);
	void clearToken();
	void refreshAccessToken();
	void finishTokenWaiters(bool ok, const QString &error);

	void acceptOAuth();
	void exchangeCode(const QString &code, const QString &redirectUri);
	void finishSignIn(bool ok, const QString &error);

	void send(const QByteArray &verb, const QUrl &url, const QByteArray &body,
		const QList<QPair<QByteArray, QByteArray>> &headers,
		std::function<void(bool, int, QByteArray, QString)> done);
	void sendJson(const QByteArray &verb, const QUrl &url, const QJsonObject &body,
		const QList<QPair<QByteArray, QByteArray>> &headers,
		std::function<void(bool, int, QJsonObject, QString)> done);

	void fetchCalendarEvents(const GoogleCalendarInfo &calendar,
		const std::function<void(bool, QList<Event>, const QString &)> &done);
	void fetchEventsPage(const GoogleCalendarInfo &calendar, const QString &pageToken,
		QList<Event> &events,
		const std::function<void(bool, QList<Event>, const QString &)> &done);
	void saveCache();
	QJsonObject eventJson(const Event &event, bool forPatch) const;
	Event eventFromJson(const QJsonObject &object, const QString &calendarId) const;
	QString primaryCalendarId() const;
	QString eventUrl(const QString &calendarId, const QString &eventId = QString()) const;
	QUrl apiUrl(const QString &path) const;
	QString tokenEndpoint() const;
	QString authEndpoint() const;
	QString tokenStoreLabel() const;

	QString m_dataDirectory;
	QString m_builtInClientId;
	QString m_builtInClientSecret;
	bool m_usingBuiltIn = false;
	bool m_contactsScope = true;
	QString m_clientId;
	QString m_clientSecret;
	QString m_accountLabel;
	QString m_lastError;
	QList<GoogleCalendarInfo> m_calendars;
	QList<Event> m_events;
	QDateTime m_lastSync;
	bool m_autoSync = true;
	Token m_token;
	bool m_tokenLoaded = false;
	bool m_loadingToken = false;
	bool m_refreshing = false;
	QList<std::function<void(bool, const QString &)>> m_tokenWaiters;
	QNetworkAccessManager m_net;
	QTcpServer *m_oauthServer = nullptr;
	QString m_oauthState;
	QString m_oauthVerifier;
	QString m_oauthRedirect;
	std::function<void(bool, const QString &)> m_signInDone;
};

} // namespace organizer
