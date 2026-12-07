/*
 * A Google Contacts account, two-way, through the Google People API.
 *
 * The OAuth client and the keychain token are shared with GoogleCalendar:
 * signing in once grants both Calendar and Contacts, and either service can
 * refresh the same token.  Contacts are cached in google-contacts.vcf (with
 * the People API resource name and ETag in X-GOOGLE- properties) and the
 * sync state lives in google-contacts.json.  Edits are sent to Google
 * immediately; a failed edit is reported, not silently kept.
 */
#pragma once

#include "model.h"

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QObject>
#include <QStringList>

#include <functional>

class QJsonObject;

namespace organizer {

class GoogleContacts : public QObject {
public:
	explicit GoogleContacts(const QString &dataDirectory, QObject *parent = nullptr);

	void load();
	bool configured() const { return !m_clientId.isEmpty(); }
	bool hasBuiltInClient() const { return !m_builtInClientId.isEmpty()
		&& !m_builtInClientSecret.isEmpty(); }
	bool usingBuiltInClient() const { return m_usingBuiltIn; }
	bool hasAccount() const { return m_connected; }
	bool signedIn() const { return !m_token.refresh.isEmpty(); }
	bool autoSync() const { return m_autoSync; }
	void setAutoSync(bool enabled);
	QList<Contact> &contacts() { return m_contacts; }
	QDateTime lastSync() const { return m_lastSync; }
	QString lastError() const { return m_lastError; }
	QString accountLabel() const { return m_accountLabel; }
	void setAccountLabel(const QString &label) { m_accountLabel = label; }
	void setCredentials(const QString &clientId, const QString &clientSecret);
	bool saveConfig();

	void syncNow(const std::function<void(bool, const QString &)> &done);

	void createContact(const Contact &contact,
		std::function<void(bool, Contact, QString)> done);
	void updateContact(const Contact &contact,
		std::function<void(bool, Contact, QString)> done);
	void deleteContact(const Contact &contact,
		std::function<void(bool, QString)> done);

	void signOut();
	void removeAccount();

private:
	struct Token {
		QString access;
		QString refresh;
		QDateTime expiry;
	};

	struct ContactChange {
		Contact contact;
		bool deleted = false;
	};

	void loadBuiltInClient();
	void loadToken(const std::function<void(bool, const QString &)> &done);
	void saveToken(const std::function<void(bool, const QString &)> &done);
	void clearToken();
	void ensureToken(const std::function<void(bool, const QString &)> &done);
	void refreshAccessToken();
	void finishTokenWaiters(bool ok, const QString &error);

	void send(const QByteArray &verb, const QUrl &url, const QByteArray &body,
		const QList<QPair<QByteArray, QByteArray>> &headers,
		std::function<void(bool, int, QByteArray, QString)> done);
	void sendJson(const QByteArray &verb, const QUrl &url, const QJsonObject &body,
		const QList<QPair<QByteArray, QByteArray>> &headers,
		std::function<void(bool, int, QJsonObject, QString)> done);

	void syncFrom(bool forceFull, const std::function<void(bool, const QString &)> &done);
	void fetchConnections(const QString &pageToken, const QString &syncToken,
		bool requestSyncToken, QList<ContactChange> &changes,
		const std::function<void(bool, int, const QString &nextSyncToken,
			const QString &error)> &done);
	void applySyncPage(const QList<ContactChange> &changes, bool incremental);
	void applyFetchedContact(const Contact &contact);
	void removeFetchedContact(const QString &resourceName);
	void saveCache();
	void sortContacts();

	Contact contactFromPerson(const QJsonObject &person) const;
	QJsonObject personFromContact(const Contact &contact, bool includeEtag) const;
	QString personFields() const;

	QUrl apiUrl(const QString &path) const;
	QString tokenEndpoint() const;
	QString tokenStoreLabel() const;

	QString m_dataDirectory;
	QString m_builtInClientId;
	QString m_builtInClientSecret;
	bool m_usingBuiltIn = false;
	QString m_clientId;
	QString m_clientSecret;
	QString m_accountLabel;
	QString m_lastError;
	QList<Contact> m_contacts;
	QString m_syncToken;
	QDateTime m_lastSync;
	bool m_connected = false;
	bool m_autoSync = true;
	Token m_token;
	bool m_tokenLoaded = false;
	bool m_loadingToken = false;
	bool m_refreshing = false;
	QList<std::function<void(bool, const QString &)>> m_tokenWaiters;
	QNetworkAccessManager m_net;
};

} // namespace organizer
