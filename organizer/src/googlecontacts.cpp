#include "googlecontacts.h"

#include "vcard.h"

#include <QDate>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <memory>

namespace organizer {
namespace {

const char *TokenService = "zacos9-organizer";
/* The keychain entry predates contacts: it is the shared Google account
 * token for both Calendar and Contacts. */
const char *TokenAccount = "google-calendar";

QString envOr(const char *name, const QString &fallback)
{
	const QString value = qEnvironmentVariable(name);
	return value.isEmpty() ? fallback : value;
}

QString errorMessage(const QByteArray &body, const QString &fallback)
{
	const QJsonDocument document = QJsonDocument::fromJson(body);
	if (document.isObject()) {
		const QJsonObject error = document.object().value(QStringLiteral("error")).toObject();
		const QString message = error.value(QStringLiteral("message")).toString();
		if (!message.isEmpty()) {
			return message;
		}
	}
	return fallback;
}

QString googleLabel(const QString &type, const QString &formattedType, const QString &fallback)
{
	if (!formattedType.trimmed().isEmpty()) {
		return formattedType.trimmed();
	}
	const QString lower = type.toLower();
	if (lower == QStringLiteral("mobile") || lower == QStringLiteral("cell")) {
		return QStringLiteral("Mobile");
	}
	if (lower == QStringLiteral("home")) {
		return QStringLiteral("Home");
	}
	if (lower == QStringLiteral("work")) {
		return QStringLiteral("Work");
	}
	if (lower == QStringLiteral("fax") || lower == QStringLiteral("faxhome")
			|| lower == QStringLiteral("faxwork")) {
		return QStringLiteral("Fax");
	}
	if (lower == QStringLiteral("other")) {
		return QStringLiteral("Other");
	}
	return fallback;
}

QString googleType(const QString &label)
{
	const QString lower = label.toLower();
	if (lower == QStringLiteral("mobile") || lower == QStringLiteral("cell")) {
		return QStringLiteral("mobile");
	}
	if (lower == QStringLiteral("home")) {
		return QStringLiteral("home");
	}
	if (lower == QStringLiteral("work")) {
		return QStringLiteral("work");
	}
	if (lower == QStringLiteral("fax")) {
		return QStringLiteral("fax");
	}
	return QStringLiteral("other");
}

QString dateString(const QJsonObject &date)
{
	const int year = date.value(QStringLiteral("year")).toInt();
	const int month = date.value(QStringLiteral("month")).toInt();
	const int day = date.value(QStringLiteral("day")).toInt();
	if (month < 1 || month > 12 || day < 1 || day > 31) {
		return QString();
	}
	if (year > 0) {
		return QStringLiteral("%1-%2-%3")
			.arg(year, 4, 10, QLatin1Char('0'))
			.arg(month, 2, 10, QLatin1Char('0'))
			.arg(day, 2, 10, QLatin1Char('0'));
	}
	return QStringLiteral("--%1-%2")
		.arg(month, 2, 10, QLatin1Char('0'))
		.arg(day, 2, 10, QLatin1Char('0'));
}

QJsonObject dateObject(const QString &text)
{
	QJsonObject date;
	const QString value = text.trimmed();
	if (value.startsWith(QStringLiteral("--"))) {
		const QDate parsed = QDate::fromString(QStringLiteral("2000-") + value.mid(2),
			QStringLiteral("yyyy-MM-dd"));
		if (parsed.isValid()) {
			date.insert(QStringLiteral("month"), parsed.month());
			date.insert(QStringLiteral("day"), parsed.day());
		}
		return date;
	}
	const QDate parsed = QDate::fromString(value, QStringLiteral("yyyy-MM-dd"));
	if (parsed.isValid()) {
		date.insert(QStringLiteral("year"), parsed.year());
		date.insert(QStringLiteral("month"), parsed.month());
		date.insert(QStringLiteral("day"), parsed.day());
	}
	return date;
}

} // namespace

GoogleContacts::GoogleContacts(const QString &dataDirectory, QObject *parent)
	: QObject(parent)
	, m_dataDirectory(dataDirectory)
{
	QDir().mkpath(m_dataDirectory);
	QFile::setPermissions(m_dataDirectory, QFileDevice::ReadOwner | QFileDevice::WriteOwner
		| QFileDevice::ExeOwner);
}

void GoogleContacts::loadBuiltInClient()
{
	m_builtInClientId.clear();
	m_builtInClientSecret.clear();
	QStringList paths;
	const QString override = qEnvironmentVariable("ZACOS9_GOOGLE_CLIENT_FILE");
	if (!override.isEmpty()) {
		paths.append(override);
	}
	paths += QStandardPaths::locateAll(QStandardPaths::GenericDataLocation,
		QStringLiteral("zacos9/google-client.json"));
	paths.removeDuplicates();
	for (const QString &path : paths) {
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly)) {
			continue;
		}
		const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
		const QString id = object.value(QStringLiteral("client_id")).toString();
		const QString secret = object.value(QStringLiteral("client_secret")).toString();
		if (!id.isEmpty() && !secret.isEmpty()) {
			m_builtInClientId = id;
			m_builtInClientSecret = secret;
			return;
		}
	}
}

void GoogleContacts::load()
{
	m_lastError.clear();
	loadBuiltInClient();
	m_contacts.clear();
	m_syncToken.clear();
	m_lastSync = QDateTime();
	m_connected = false;
	m_autoSync = true;
	m_accountLabel.clear();
	m_clientId.clear();
	m_clientSecret.clear();
	m_usingBuiltIn = false;
	m_token = Token();
	m_tokenLoaded = false;
	if (!m_builtInClientId.isEmpty()) {
		m_clientId = m_builtInClientId;
		m_clientSecret = m_builtInClientSecret;
		m_usingBuiltIn = true;
	}

	QFile cache(m_dataDirectory + QStringLiteral("/google-contacts.vcf"));
	if (cache.open(QIODevice::ReadOnly)) {
		QString error;
		m_contacts = parseContacts(cache.readAll(), &error);
		for (Contact &contact : m_contacts) {
			contact.google = !contact.googleResourceName.isEmpty();
		}
		if (!error.isEmpty()) {
			m_lastError = QStringLiteral("google-contacts.vcf: %1").arg(error);
		}
	}

	QFile account(m_dataDirectory + QStringLiteral("/google-account.json"));
	if (account.open(QIODevice::ReadOnly)) {
		const QJsonObject object = QJsonDocument::fromJson(account.readAll()).object();
		const QString configuredId = object.value(QStringLiteral("client_id")).toString();
		const QString configuredSecret = object.value(QStringLiteral("client_secret")).toString();
		if (!configuredId.isEmpty() && configuredId == m_builtInClientId) {
			m_clientId = m_builtInClientId;
			m_clientSecret = m_builtInClientSecret;
			m_usingBuiltIn = true;
		} else if (!configuredId.isEmpty()) {
			m_clientId = configuredId;
			m_clientSecret = configuredSecret;
			m_usingBuiltIn = false;
		}
		m_accountLabel = object.value(QStringLiteral("account")).toString();
	}

	QFile config(m_dataDirectory + QStringLiteral("/google-contacts.json"));
	if (config.open(QIODevice::ReadOnly)) {
		const QJsonObject object = QJsonDocument::fromJson(config.readAll()).object();
		m_connected = object.value(QStringLiteral("connected")).toBool(false);
		m_autoSync = object.value(QStringLiteral("auto_sync")).toBool(true);
		m_syncToken = object.value(QStringLiteral("sync_token")).toString();
		m_lastSync = QDateTime::fromString(object.value(QStringLiteral("last_sync")).toString(),
			Qt::ISODate);
		if (m_accountLabel.isEmpty()) {
			m_accountLabel = object.value(QStringLiteral("account")).toString();
		}
	}
	/* An empty cache with a sync token would only apply future changes. */
	if (m_contacts.isEmpty()) {
		m_syncToken.clear();
	}
}

bool GoogleContacts::saveConfig()
{
	QJsonObject object;
	object.insert(QStringLiteral("connected"), m_connected);
	object.insert(QStringLiteral("auto_sync"), m_autoSync);
	object.insert(QStringLiteral("last_sync"), m_lastSync.toString(Qt::ISODate));
	object.insert(QStringLiteral("sync_token"), m_syncToken);
	object.insert(QStringLiteral("account"), m_accountLabel);
	const QByteArray data = QJsonDocument(object).toJson(QJsonDocument::Indented);

	QSaveFile file(m_dataDirectory + QStringLiteral("/google-contacts.json"));
	if (!file.open(QIODevice::WriteOnly)) {
		m_lastError = QStringLiteral("google-contacts.json couldn't be written.");
		return false;
	}
	if (file.write(data) != data.size() || !file.commit()) {
		m_lastError = QStringLiteral("google-contacts.json couldn't be written.");
		return false;
	}
	QFile::setPermissions(m_dataDirectory + QStringLiteral("/google-contacts.json"),
		QFileDevice::ReadOwner | QFileDevice::WriteOwner);
	return true;
}

void GoogleContacts::saveCache()
{
	QSaveFile file(m_dataDirectory + QStringLiteral("/google-contacts.vcf"));
	if (!file.open(QIODevice::WriteOnly)) {
		m_lastError = QStringLiteral("google-contacts.vcf couldn't be written.");
		return;
	}
	const QByteArray data = writeContacts(m_contacts);
	if (file.write(data) != data.size() || !file.commit()) {
		m_lastError = QStringLiteral("google-contacts.vcf couldn't be written.");
		return;
	}
	QFile::setPermissions(m_dataDirectory + QStringLiteral("/google-contacts.vcf"),
		QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

void GoogleContacts::sortContacts()
{
	std::sort(m_contacts.begin(), m_contacts.end(), [](const Contact &a, const Contact &b) {
		const int result = a.sortName().localeAwareCompare(b.sortName());
		return result != 0 ? result < 0 : a.uid < b.uid;
	});
}

void GoogleContacts::setAutoSync(bool enabled)
{
	m_autoSync = enabled;
	saveConfig();
}

void GoogleContacts::setCredentials(const QString &clientId, const QString &clientSecret)
{
	if (m_clientId != clientId) {
		clearToken();
	}
	m_clientId = clientId;
	m_clientSecret = clientSecret;
	m_usingBuiltIn = !m_builtInClientId.isEmpty()
		&& clientId == m_builtInClientId && clientSecret == m_builtInClientSecret;
}

void GoogleContacts::loadToken(const std::function<void(bool, const QString &)> &done)
{
	const QString file = qEnvironmentVariable("ZACOS9_GOOGLE_TOKEN_FILE");
	if (!file.isEmpty()) {
		QFile input(file);
		if (!input.open(QIODevice::ReadOnly)) {
			done(true, QString());
			return;
		}
		const QJsonObject object = QJsonDocument::fromJson(input.readAll()).object();
		m_token.access = object.value(QStringLiteral("access_token")).toString();
		m_token.refresh = object.value(QStringLiteral("refresh_token")).toString();
		m_token.expiry = QDateTime::fromString(object.value(QStringLiteral("expires_at")).toString(),
			Qt::ISODate);
		done(true, QString());
		return;
	}

	auto *process = new QProcess(this);
	auto finished = std::make_shared<bool>(false);
	auto finish = [done, finished](bool ok, const QString &error) {
		if (*finished) {
			return;
		}
		*finished = true;
		done(ok, error);
	};
	QObject::connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
		[this, process, finish](int exitCode, QProcess::ExitStatus) {
			const QByteArray output = process->readAllStandardOutput().trimmed();
			process->deleteLater();
			if (exitCode != 0 || output.isEmpty()) {
				finish(true, QString());
				return;
			}
			const QJsonObject object = QJsonDocument::fromJson(output).object();
			m_token.access = object.value(QStringLiteral("access_token")).toString();
			m_token.refresh = object.value(QStringLiteral("refresh_token")).toString();
			m_token.expiry = QDateTime::fromString(
				object.value(QStringLiteral("expires_at")).toString(), Qt::ISODate);
			finish(true, QString());
		});
	QObject::connect(process, &QProcess::errorOccurred, this,
		[this, finish](QProcess::ProcessError) {
			finish(true, QString());
		});
	process->start(QStringLiteral("secret-tool"),
		{ QStringLiteral("lookup"), QStringLiteral("service"), QString::fromLatin1(TokenService),
			QStringLiteral("account"), QString::fromLatin1(TokenAccount) });
}

void GoogleContacts::saveToken(const std::function<void(bool, const QString &)> &done)
{
	QJsonObject object;
	object.insert(QStringLiteral("access_token"), m_token.access);
	object.insert(QStringLiteral("refresh_token"), m_token.refresh);
	object.insert(QStringLiteral("expires_at"), m_token.expiry.toString(Qt::ISODate));
	const QByteArray data = QJsonDocument(object).toJson(QJsonDocument::Compact);

	const QString file = qEnvironmentVariable("ZACOS9_GOOGLE_TOKEN_FILE");
	if (!file.isEmpty()) {
		QSaveFile output(file);
		if (!output.open(QIODevice::WriteOnly) || output.write(data) != data.size()
				|| !output.commit()) {
			done(false, QStringLiteral("The Google token couldn't be saved."));
			return;
		}
		QFile::setPermissions(file, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
		done(true, QString());
		return;
	}

	auto *process = new QProcess(this);
	auto finished = std::make_shared<bool>(false);
	auto finish = [done, finished](bool ok, const QString &error) {
		if (*finished) {
			return;
		}
		*finished = true;
		done(ok, error);
	};
	QObject::connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
		[process, finish](int exitCode, QProcess::ExitStatus) {
			process->deleteLater();
			finish(exitCode == 0, exitCode == 0
				? QString()
				: QStringLiteral("The keychain couldn't store the Google token."));
		});
	QObject::connect(process, &QProcess::errorOccurred, this,
		[process, finish](QProcess::ProcessError) {
			process->deleteLater();
			finish(false, QStringLiteral("secret-tool isn't available for the Google token."));
		});
	process->start(QStringLiteral("secret-tool"),
		{ QStringLiteral("store"), QStringLiteral("--label"), tokenStoreLabel(),
			QStringLiteral("service"), QString::fromLatin1(TokenService),
			QStringLiteral("account"), QString::fromLatin1(TokenAccount) });
	process->write(data);
	process->closeWriteChannel();
}

void GoogleContacts::clearToken()
{
	m_token = Token();
	m_tokenLoaded = false;
	const QString file = qEnvironmentVariable("ZACOS9_GOOGLE_TOKEN_FILE");
	if (!file.isEmpty()) {
		QFile::remove(file);
		return;
	}
	QProcess::startDetached(QStringLiteral("secret-tool"),
		{ QStringLiteral("clear"), QStringLiteral("service"), QString::fromLatin1(TokenService),
			QStringLiteral("account"), QString::fromLatin1(TokenAccount) });
}

void GoogleContacts::finishTokenWaiters(bool ok, const QString &error)
{
	const auto waiters = m_tokenWaiters;
	m_tokenWaiters.clear();
	for (const auto &waiter : waiters) {
		waiter(ok, error);
	}
}

void GoogleContacts::ensureToken(const std::function<void(bool, const QString &)> &done)
{
	if (!m_tokenLoaded) {
		m_tokenWaiters.append([this, done](bool ok, const QString &error) {
			if (!ok) {
				done(false, error);
			} else {
				ensureToken(done);
			}
		});
		if (!m_loadingToken) {
			m_loadingToken = true;
			loadToken([this](bool ok, const QString &error) {
				m_loadingToken = false;
				m_tokenLoaded = true;
				finishTokenWaiters(ok, error);
			});
		}
		return;
	}
	if (!m_token.access.isEmpty() && m_token.expiry.isValid()
			&& m_token.expiry > QDateTime::currentDateTimeUtc().addSecs(60)) {
		done(true, QString());
		return;
	}
	if (m_token.refresh.isEmpty()) {
		done(false, QStringLiteral("Sign in with Google first."));
		return;
	}
	if (m_refreshing) {
		m_tokenWaiters.append(done);
		return;
	}
	m_refreshing = true;
	m_tokenWaiters.append(done);
	refreshAccessToken();
}

void GoogleContacts::refreshAccessToken()
{
	QUrlQuery form;
	form.addQueryItem(QStringLiteral("client_id"), m_clientId);
	form.addQueryItem(QStringLiteral("client_secret"), m_clientSecret);
	form.addQueryItem(QStringLiteral("refresh_token"), m_token.refresh);
	form.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("refresh_token"));
	const QByteArray body = form.toString(QUrl::FullyEncoded).toUtf8();

	QNetworkRequest request{QUrl(tokenEndpoint())};
	request.setHeader(QNetworkRequest::ContentTypeHeader,
		QStringLiteral("application/x-www-form-urlencoded"));
	request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("zacOrganizer/0.2 (ZacOS 9)"));
	request.setTransferTimeout(30000);
	QNetworkReply *reply = m_net.post(request, body);
	QObject::connect(reply, &QNetworkReply::finished, this, [this, reply] {
		const QByteArray data = reply->readAll();
		const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		const QString networkError = reply->errorString();
		const QNetworkReply::NetworkError code = reply->error();
		reply->deleteLater();
		m_refreshing = false;
		if (code != QNetworkReply::NoError || status < 200 || status >= 300) {
			const QString message = errorMessage(data, status ? networkError
				: QStringLiteral("Couldn't reach Google."));
			m_lastError = message;
			if (status == 400 && data.contains("invalid_grant")) {
				clearToken();
			}
			finishTokenWaiters(false, message);
			return;
		}
		const QJsonObject object = QJsonDocument::fromJson(data).object();
		m_token.access = object.value(QStringLiteral("access_token")).toString();
		const int expires = object.value(QStringLiteral("expires_in")).toInt(3600);
		m_token.expiry = QDateTime::currentDateTimeUtc().addSecs(expires);
		if (m_token.access.isEmpty()) {
			finishTokenWaiters(false, QStringLiteral("Google didn't return an access token."));
			return;
		}
		m_tokenLoaded = true;
		saveToken([this](bool ok, const QString &error) {
			if (!ok) {
				m_lastError = error;
			}
			finishTokenWaiters(true, QString());
		});
	});
}

void GoogleContacts::send(const QByteArray &verb, const QUrl &url, const QByteArray &body,
	const QList<QPair<QByteArray, QByteArray>> &headers,
	std::function<void(bool, int, QByteArray, QString)> done)
{
	QNetworkRequest request(url);
	request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("zacOrganizer/0.2 (ZacOS 9)"));
	request.setTransferTimeout(30000);
	for (const auto &header : headers) {
		request.setRawHeader(header.first, header.second);
	}
	QNetworkReply *reply = m_net.sendCustomRequest(request, verb, body);
	QObject::connect(reply, &QNetworkReply::finished, this,
		[reply, done = std::move(done)] {
			const QByteArray data = reply->readAll();
			const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
			const QString networkError = reply->errorString();
			const QNetworkReply::NetworkError code = reply->error();
			reply->deleteLater();
			if (code != QNetworkReply::NoError || status < 200 || status >= 300) {
				done(false, status, data,
					status ? errorMessage(data, networkError)
					       : QStringLiteral("Couldn't reach Google: %1").arg(networkError));
				return;
			}
			done(true, status, data, QString());
		});
}

void GoogleContacts::sendJson(const QByteArray &verb, const QUrl &url, const QJsonObject &body,
	const QList<QPair<QByteArray, QByteArray>> &headers,
	std::function<void(bool, int, QJsonObject, QString)> done)
{
	QList<QPair<QByteArray, QByteArray>> all = headers;
	if (!body.isEmpty()) {
		all.append(qMakePair(QByteArray("Content-Type"), QByteArray("application/json")));
	}
	const QByteArray data = body.isEmpty() ? QByteArray()
		: QJsonDocument(body).toJson(QJsonDocument::Compact);
	send(verb, url, data, all,
		[this, done = std::move(done)](bool ok, int status, const QByteArray &reply,
			const QString &error) {
			Q_UNUSED(this);
			QJsonObject object;
			if (!reply.isEmpty()) {
				const QJsonDocument document = QJsonDocument::fromJson(reply);
				if (!document.isObject()) {
					done(false, status, QJsonObject(),
						QStringLiteral("Google returned an invalid response."));
					return;
				}
				object = document.object();
			}
			done(ok, status, object, error);
		});
}

QUrl GoogleContacts::apiUrl(const QString &path) const
{
	QString base = envOr("ZACOS9_GOOGLE_PEOPLE_BASE",
		QStringLiteral("https://people.googleapis.com/v1"));
	while (base.endsWith(QLatin1Char('/'))) {
		base.chop(1);
	}
	return QUrl(base + path);
}

QString GoogleContacts::tokenEndpoint() const
{
	return envOr("ZACOS9_GOOGLE_TOKEN_URL", QStringLiteral("https://oauth2.googleapis.com/token"));
}

QString GoogleContacts::tokenStoreLabel() const
{
	return QStringLiteral("zacOrganizer Google account");
}

QString GoogleContacts::personFields() const
{
	return QStringLiteral("names,phoneNumbers,emailAddresses,addresses,organizations,urls,"
		"biographies,birthdays,metadata");
}

Contact GoogleContacts::contactFromPerson(const QJsonObject &person) const
{
	Contact contact;
	contact.google = true;
	contact.googleResourceName = person.value(QStringLiteral("resourceName")).toString();
	contact.googleEtag = person.value(QStringLiteral("etag")).toString();
	if (!contact.googleResourceName.isEmpty()) {
		contact.uid = QStringLiteral("google:") + contact.googleResourceName;
	}

	const QJsonArray names = person.value(QStringLiteral("names")).toArray();
	if (!names.isEmpty()) {
		const QJsonObject name = names.first().toObject();
		contact.firstName = name.value(QStringLiteral("givenName")).toString();
		contact.lastName = name.value(QStringLiteral("familyName")).toString();
		if (contact.firstName.isEmpty() && contact.lastName.isEmpty()) {
			const QString display = name.value(QStringLiteral("displayName")).toString();
			if (!display.isEmpty()) {
				const int space = display.lastIndexOf(QLatin1Char(' '));
				if (space > 0) {
					contact.firstName = display.left(space);
					contact.lastName = display.mid(space + 1);
				} else {
					contact.firstName = display;
				}
			}
		}
	}

	const QJsonArray organizations = person.value(QStringLiteral("organizations")).toArray();
	if (!organizations.isEmpty()) {
		const QJsonObject organization = organizations.first().toObject();
		contact.company = organization.value(QStringLiteral("name")).toString();
		contact.jobTitle = organization.value(QStringLiteral("title")).toString();
	}

	for (const QJsonValue &value : person.value(QStringLiteral("phoneNumbers")).toArray()) {
		const QJsonObject phone = value.toObject();
		const QString number = phone.value(QStringLiteral("value")).toString().trimmed();
		if (number.isEmpty()) {
			continue;
		}
		contact.phones.append({ googleLabel(phone.value(QStringLiteral("type")).toString(),
			phone.value(QStringLiteral("formattedType")).toString(), QStringLiteral("Phone")),
			number });
	}

	for (const QJsonValue &value : person.value(QStringLiteral("emailAddresses")).toArray()) {
		const QJsonObject email = value.toObject();
		const QString address = email.value(QStringLiteral("value")).toString().trimmed();
		if (address.isEmpty()) {
			continue;
		}
		contact.emails.append({ googleLabel(email.value(QStringLiteral("type")).toString(),
			email.value(QStringLiteral("formattedType")).toString(), QStringLiteral("Email")),
			address });
	}

	for (const QJsonValue &value : person.value(QStringLiteral("addresses")).toArray()) {
		const QJsonObject entry = value.toObject();
		ContactAddress address;
		address.label = googleLabel(entry.value(QStringLiteral("type")).toString(),
			entry.value(QStringLiteral("formattedType")).toString(), QStringLiteral("Address"));
		address.street = entry.value(QStringLiteral("streetAddress")).toString();
		address.city = entry.value(QStringLiteral("city")).toString();
		address.region = entry.value(QStringLiteral("region")).toString();
		address.postal = entry.value(QStringLiteral("postalCode")).toString();
		address.country = entry.value(QStringLiteral("country")).toString();
		if (!address.street.isEmpty() || !address.city.isEmpty() || !address.region.isEmpty()
				|| !address.postal.isEmpty() || !address.country.isEmpty()) {
			contact.addresses.append(address);
		}
	}

	const QJsonArray urls = person.value(QStringLiteral("urls")).toArray();
	if (!urls.isEmpty()) {
		contact.url = urls.first().toObject().value(QStringLiteral("value")).toString();
	}

	const QJsonArray birthdays = person.value(QStringLiteral("birthdays")).toArray();
	if (!birthdays.isEmpty()) {
		const QJsonObject birthday = birthdays.first().toObject();
		contact.birthday = dateString(birthday.value(QStringLiteral("date")).toObject());
		if (contact.birthday.isEmpty()) {
			contact.birthday = birthday.value(QStringLiteral("text")).toString();
		}
	}

	const QJsonArray biographies = person.value(QStringLiteral("biographies")).toArray();
	if (!biographies.isEmpty()) {
		contact.notes = biographies.first().toObject().value(QStringLiteral("value")).toString();
	}

	const QJsonArray sources = person.value(QStringLiteral("metadata")).toObject()
		.value(QStringLiteral("sources")).toArray();
	for (const QJsonValue &value : sources) {
		const QDateTime updated = QDateTime::fromString(
			value.toObject().value(QStringLiteral("updateTime")).toString(), Qt::ISODate);
		if (updated.isValid() && (!contact.modified.isValid() || updated > contact.modified)) {
			contact.modified = updated.toLocalTime();
		}
	}
	return contact;
}

QJsonObject GoogleContacts::personFromContact(const Contact &contact, bool includeEtag) const
{
	QJsonObject person;
	if (includeEtag && !contact.googleEtag.isEmpty()) {
		person.insert(QStringLiteral("etag"), contact.googleEtag);
	}

	QJsonArray names;
	if (!contact.firstName.isEmpty() || !contact.lastName.isEmpty()) {
		QJsonObject name;
		if (!contact.firstName.isEmpty()) {
			name.insert(QStringLiteral("givenName"), contact.firstName);
		}
		if (!contact.lastName.isEmpty()) {
			name.insert(QStringLiteral("familyName"), contact.lastName);
		}
		names.append(name);
		person.insert(QStringLiteral("names"), names);
	}

	if (!contact.company.isEmpty() || !contact.jobTitle.isEmpty()) {
		QJsonObject organization;
		if (!contact.company.isEmpty()) {
			organization.insert(QStringLiteral("name"), contact.company);
		}
		if (!contact.jobTitle.isEmpty()) {
			organization.insert(QStringLiteral("title"), contact.jobTitle);
		}
		QJsonArray organizations;
		organizations.append(organization);
		person.insert(QStringLiteral("organizations"), organizations);
	}

	QJsonArray phones;
	for (const ContactPhone &phone : contact.phones) {
		if (phone.number.isEmpty()) {
			continue;
		}
		QJsonObject entry;
		entry.insert(QStringLiteral("value"), phone.number);
		entry.insert(QStringLiteral("type"), googleType(phone.label));
		phones.append(entry);
	}
	if (!phones.isEmpty()) {
		person.insert(QStringLiteral("phoneNumbers"), phones);
	}

	QJsonArray emails;
	for (const auto &email : contact.emails) {
		if (email.second.isEmpty()) {
			continue;
		}
		QJsonObject entry;
		entry.insert(QStringLiteral("value"), email.second);
		entry.insert(QStringLiteral("type"), googleType(email.first));
		emails.append(entry);
	}
	if (!emails.isEmpty()) {
		person.insert(QStringLiteral("emailAddresses"), emails);
	}

	QJsonArray addresses;
	for (const ContactAddress &address : contact.addresses) {
		if (address.street.isEmpty() && address.city.isEmpty() && address.region.isEmpty()
				&& address.postal.isEmpty() && address.country.isEmpty()) {
			continue;
		}
		QJsonObject entry;
		entry.insert(QStringLiteral("type"), googleType(address.label));
		if (!address.street.isEmpty()) {
			entry.insert(QStringLiteral("streetAddress"), address.street);
		}
		if (!address.city.isEmpty()) {
			entry.insert(QStringLiteral("city"), address.city);
		}
		if (!address.region.isEmpty()) {
			entry.insert(QStringLiteral("region"), address.region);
		}
		if (!address.postal.isEmpty()) {
			entry.insert(QStringLiteral("postalCode"), address.postal);
		}
		if (!address.country.isEmpty()) {
			entry.insert(QStringLiteral("country"), address.country);
		}
		addresses.append(entry);
	}
	if (!addresses.isEmpty()) {
		person.insert(QStringLiteral("addresses"), addresses);
	}

	if (!contact.url.isEmpty()) {
		QJsonObject url;
		url.insert(QStringLiteral("value"), contact.url);
		QJsonArray urls;
		urls.append(url);
		person.insert(QStringLiteral("urls"), urls);
	}

	if (!contact.birthday.isEmpty()) {
		QJsonObject birthday;
		const QJsonObject date = dateObject(contact.birthday);
		if (!date.isEmpty()) {
			birthday.insert(QStringLiteral("date"), date);
		} else {
			birthday.insert(QStringLiteral("text"), contact.birthday);
		}
		QJsonArray birthdays;
		birthdays.append(birthday);
		person.insert(QStringLiteral("birthdays"), birthdays);
	}

	if (!contact.notes.isEmpty()) {
		QJsonObject biography;
		biography.insert(QStringLiteral("value"), contact.notes);
		biography.insert(QStringLiteral("contentType"), QStringLiteral("TEXT"));
		QJsonArray biographies;
		biographies.append(biography);
		person.insert(QStringLiteral("biographies"), biographies);
	}
	return person;
}

void GoogleContacts::applyFetchedContact(const Contact &contact)
{
	for (Contact &existing : m_contacts) {
		if (!contact.googleResourceName.isEmpty()
				&& existing.googleResourceName == contact.googleResourceName) {
			existing = contact;
			return;
		}
		if (!contact.uid.isEmpty() && existing.uid == contact.uid) {
			existing = contact;
			return;
		}
	}
	m_contacts.append(contact);
}

void GoogleContacts::removeFetchedContact(const QString &resourceName)
{
	m_contacts.erase(std::remove_if(m_contacts.begin(), m_contacts.end(),
		[&](const Contact &contact) {
			return contact.googleResourceName == resourceName;
		}), m_contacts.end());
}

void GoogleContacts::applySyncPage(const QList<ContactChange> &changes, bool incremental)
{
	if (!incremental) {
		m_contacts.clear();
	}
	for (const ContactChange &change : changes) {
		if (change.deleted) {
			removeFetchedContact(change.contact.googleResourceName);
		} else {
			applyFetchedContact(change.contact);
		}
	}
	sortContacts();
}

void GoogleContacts::fetchConnections(const QString &pageToken, const QString &syncToken,
	bool requestSyncToken, QList<ContactChange> &changes,
	const std::function<void(bool, int, const QString &nextSyncToken,
		const QString &error)> &done)
{
	QUrl url = apiUrl(QStringLiteral("/people/me/connections"));
	QUrlQuery query;
	query.addQueryItem(QStringLiteral("personFields"), personFields());
	query.addQueryItem(QStringLiteral("sources"), QStringLiteral("READ_SOURCE_TYPE_CONTACT"));
	query.addQueryItem(QStringLiteral("pageSize"), QStringLiteral("1000"));
	if (!pageToken.isEmpty()) {
		query.addQueryItem(QStringLiteral("pageToken"), pageToken);
	}
	if (!syncToken.isEmpty()) {
		query.addQueryItem(QStringLiteral("syncToken"), syncToken);
	}
	if (requestSyncToken) {
		query.addQueryItem(QStringLiteral("requestSyncToken"), QStringLiteral("true"));
	}
	url.setQuery(query);

	const QList<QPair<QByteArray, QByteArray>> headers = {
		{ "Authorization", "Bearer " + m_token.access.toUtf8() }
	};
	sendJson("GET", url, QJsonObject(), headers,
		[this, pageToken, syncToken, requestSyncToken, &changes, done](bool ok, int status,
			const QJsonObject &object, const QString &error) {
			if (!ok) {
				done(false, status, QString(), error);
				return;
			}
			for (const QJsonValue &value : object.value(QStringLiteral("connections")).toArray()) {
				const QJsonObject person = value.toObject();
				ContactChange change;
				change.deleted = person.value(QStringLiteral("metadata")).toObject()
					.value(QStringLiteral("deleted")).toBool();
				change.contact = contactFromPerson(person);
				if (change.contact.googleResourceName.isEmpty()) {
					continue;
				}
				changes.append(change);
			}
			const QString nextPage = object.value(QStringLiteral("nextPageToken")).toString();
			if (!nextPage.isEmpty()) {
				fetchConnections(nextPage, syncToken, false, changes, done);
				return;
			}
			done(true, status, object.value(QStringLiteral("nextSyncToken")).toString(), QString());
		});
}

void GoogleContacts::syncNow(const std::function<void(bool, const QString &)> &done)
{
	if (m_clientId.isEmpty() || m_clientSecret.isEmpty()) {
		done(false, QStringLiteral("Sign in with Google first."));
		return;
	}
	ensureToken([this, done](bool ok, const QString &error) {
		if (!ok) {
			m_lastError = error;
			done(false, error);
			return;
		}
		syncFrom(false, done);
	});
}

void GoogleContacts::syncFrom(bool forceFull,
	const std::function<void(bool, const QString &)> &done)
{
	const bool incremental = !m_syncToken.isEmpty() && !forceFull;
	auto changes = std::make_shared<QList<ContactChange>>();
	fetchConnections(QString(), forceFull ? QString() : m_syncToken, !incremental,
		*changes, [this, changes, incremental, done](bool ok, int status,
			const QString &nextSyncToken, const QString &error) {
			if (!ok) {
				if (incremental && status == 410) {
					m_syncToken.clear();
					syncFrom(true, done);
					return;
				}
				if (status == 403) {
					m_lastError = QStringLiteral("Google Contacts needs permission.  "
						"Sign in again from the Google account window.");
				} else {
					m_lastError = error;
				}
				done(false, m_lastError);
				return;
			}
			applySyncPage(*changes, incremental);
			m_syncToken = nextSyncToken;
			m_lastSync = QDateTime::currentDateTime();
			m_connected = true;
			m_lastError.clear();
			saveCache();
			saveConfig();
			done(true, QString());
		});
}

void GoogleContacts::createContact(const Contact &contact,
	std::function<void(bool, Contact, QString)> done)
{
	if (m_clientId.isEmpty() || m_clientSecret.isEmpty()) {
		done(false, contact, QStringLiteral("Sign in with Google first."));
		return;
	}
	ensureToken([this, contact, done = std::move(done)](bool ok, const QString &error) {
		if (!ok) {
			m_lastError = error;
			done(false, contact, error);
			return;
		}
		QUrl url = apiUrl(QStringLiteral("/people:createContact"));
		QUrlQuery query;
		query.addQueryItem(QStringLiteral("personFields"), personFields());
		url.setQuery(query);
		const QList<QPair<QByteArray, QByteArray>> headers = {
			{ "Authorization", "Bearer " + m_token.access.toUtf8() }
		};
		sendJson("POST", url, personFromContact(contact, false), headers,
			[this, contact, done](bool ok, int, const QJsonObject &object, const QString &error) {
				if (!ok) {
					m_lastError = error;
					done(false, contact, error);
					return;
				}
				Contact created = contactFromPerson(object);
				if (created.googleResourceName.isEmpty()) {
					m_lastError = QStringLiteral("Google didn't return the new contact.");
					done(false, contact, m_lastError);
					return;
				}
				created.google = true;
				m_contacts.append(created);
				sortContacts();
				m_connected = true;
				m_lastError.clear();
				saveCache();
				saveConfig();
				done(true, created, QString());
			});
	});
}

void GoogleContacts::updateContact(const Contact &contact,
	std::function<void(bool, Contact, QString)> done)
{
	if (contact.googleResourceName.isEmpty()) {
		done(false, contact, QStringLiteral("That contact isn't in Google."));
		return;
	}
	if (m_clientId.isEmpty() || m_clientSecret.isEmpty()) {
		done(false, contact, QStringLiteral("Sign in with Google first."));
		return;
	}
	ensureToken([this, contact, done = std::move(done)](bool ok, const QString &error) {
		if (!ok) {
			m_lastError = error;
			done(false, contact, error);
			return;
		}
		const Contact *existing = nullptr;
		for (const Contact &cached : m_contacts) {
			if (cached.googleResourceName == contact.googleResourceName) {
				existing = &cached;
				break;
			}
		}
		QStringList updateFields = {
			QStringLiteral("names"), QStringLiteral("phoneNumbers"),
			QStringLiteral("emailAddresses"), QStringLiteral("addresses")
		};
		if (!existing || existing->company != contact.company
				|| existing->jobTitle != contact.jobTitle) {
			updateFields.append(QStringLiteral("organizations"));
		}
		if (!existing || existing->url != contact.url) {
			updateFields.append(QStringLiteral("urls"));
		}
		if (!existing || existing->birthday != contact.birthday) {
			updateFields.append(QStringLiteral("birthdays"));
		}
		if (!existing || existing->notes != contact.notes) {
			updateFields.append(QStringLiteral("biographies"));
		}
		QJsonObject body = personFromContact(contact, true);
		for (const QString &field : { QStringLiteral("organizations"), QStringLiteral("urls"),
				QStringLiteral("birthdays"), QStringLiteral("biographies") }) {
			if (!updateFields.contains(field)) {
				body.remove(field);
			}
		}
		QUrl url = apiUrl(QStringLiteral("/") + contact.googleResourceName
			+ QStringLiteral(":updateContact"));
		QUrlQuery query;
		query.addQueryItem(QStringLiteral("updatePersonFields"),
			updateFields.join(QLatin1Char(',')));
		query.addQueryItem(QStringLiteral("personFields"), personFields());
		url.setQuery(query);
		const QList<QPair<QByteArray, QByteArray>> headers = {
			{ "Authorization", "Bearer " + m_token.access.toUtf8() }
		};
		sendJson("PATCH", url, body, headers,
			[this, contact, done](bool ok, int status, const QJsonObject &object,
				const QString &error) {
				if (!ok) {
					const QString apiStatus = object.value(QStringLiteral("error")).toObject()
						.value(QStringLiteral("status")).toString();
					m_lastError = status == 409
						|| apiStatus == QStringLiteral("FAILED_PRECONDITION")
						|| error.contains(QStringLiteral("etag"), Qt::CaseInsensitive)
						? QStringLiteral("This contact changed in Google.  Sync and try again.")
						: error;
					done(false, contact, m_lastError);
					return;
				}
				Contact updated = contactFromPerson(object);
				if (updated.googleResourceName.isEmpty()) {
					updated = contact;
				}
				updated.google = true;
				applyFetchedContact(updated);
				sortContacts();
				m_connected = true;
				m_lastError.clear();
				saveCache();
				saveConfig();
				done(true, updated, QString());
			});
	});
}

void GoogleContacts::deleteContact(const Contact &contact,
	std::function<void(bool, QString)> done)
{
	if (contact.googleResourceName.isEmpty()) {
		done(false, QStringLiteral("That contact isn't in Google."));
		return;
	}
	if (m_clientId.isEmpty() || m_clientSecret.isEmpty()) {
		done(false, QStringLiteral("Sign in with Google first."));
		return;
	}
	ensureToken([this, contact, done = std::move(done)](bool ok, const QString &error) {
		if (!ok) {
			m_lastError = error;
			done(false, error);
			return;
		}
		QUrl url = apiUrl(QStringLiteral("/") + contact.googleResourceName
			+ QStringLiteral(":deleteContact"));
		const QList<QPair<QByteArray, QByteArray>> headers = {
			{ "Authorization", "Bearer " + m_token.access.toUtf8() }
		};
		sendJson("DELETE", url, QJsonObject(), headers,
			[this, contact, done](bool ok, int status, const QJsonObject &, const QString &error) {
				if (!ok && status != 404) {
					m_lastError = error;
					done(false, error);
					return;
				}
				removeFetchedContact(contact.googleResourceName);
				m_lastError.clear();
				saveCache();
				saveConfig();
				done(true, QString());
			});
	});
}

void GoogleContacts::signOut()
{
	clearToken();
}

void GoogleContacts::removeAccount()
{
	signOut();
	m_contacts.clear();
	m_syncToken.clear();
	m_lastSync = QDateTime();
	m_accountLabel.clear();
	m_connected = false;
	m_lastError.clear();
	saveCache();
	QFile::remove(m_dataDirectory + QStringLiteral("/google-contacts.json"));
	m_clientId = m_builtInClientId;
	m_clientSecret = m_builtInClientSecret;
	m_usingBuiltIn = !m_builtInClientId.isEmpty();
}

} // namespace organizer
