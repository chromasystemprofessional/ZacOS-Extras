#include "googlecalendar.h"

#include "ical.h"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QHostAddress>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimeZone>
#include <QUrlQuery>

#include <memory>

namespace organizer {
namespace {

const char *Scope = "https://www.googleapis.com/auth/calendar";
const char *ContactsScope = "https://www.googleapis.com/auth/contacts";
const char *TokenService = "zacos9-organizer";
const char *TokenAccount = "google-calendar";

QString envOr(const char *name, const QString &fallback)
{
	const QString value = qEnvironmentVariable(name);
	return value.isEmpty() ? fallback : value;
}

QByteArray base64Url(const QByteArray &data)
{
	return data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

QByteArray randomBytes(int count)
{
	QByteArray bytes(count, Qt::Uninitialized);
	for (int i = 0; i < count; i++) {
		bytes[i] = char(QRandomGenerator::system()->bounded(256));
	}
	return bytes;
}

QDateTime parseGoogleTime(const QString &text)
{
	QDateTime value = QDateTime::fromString(text, Qt::ISODate);
	if (!value.isValid()) {
		value = QDateTime::fromString(text, QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
		if (value.isValid()) {
			value.setTimeZone(QTimeZone::UTC);
		}
	}
	if (value.isValid()) {
		return value.toLocalTime();
	}
	return value;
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


} // namespace

GoogleCalendar::GoogleCalendar(const QString &dataDirectory, QObject *parent)
	: QObject(parent)
	, m_dataDirectory(dataDirectory)
{
	QDir().mkpath(m_dataDirectory);
	QFile::setPermissions(m_dataDirectory, QFileDevice::ReadOwner | QFileDevice::WriteOwner
		| QFileDevice::ExeOwner);
}

void GoogleCalendar::loadBuiltInClient()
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

void GoogleCalendar::load()
{
	m_lastError.clear();
	loadBuiltInClient();
	m_events.clear();
	m_calendars.clear();
	m_clientId.clear();
	m_clientSecret.clear();
	m_usingBuiltIn = false;
	if (!m_builtInClientId.isEmpty()) {
		m_clientId = m_builtInClientId;
		m_clientSecret = m_builtInClientSecret;
		m_usingBuiltIn = true;
	}
	m_accountLabel.clear();
	m_lastSync = QDateTime();
	m_autoSync = true;
	m_token = Token();
	m_tokenLoaded = false;

	QFile cache(m_dataDirectory + QStringLiteral("/google.ics"));
	if (cache.open(QIODevice::ReadOnly)) {
		QString error;
		m_events = parseCalendar(cache.readAll(), &error);
		for (Event &event : m_events) {
			event.google = true;
			event.phone = false;
		}
		if (!error.isEmpty()) {
			m_lastError = QStringLiteral("google.ics: %1").arg(error);
		}
	}

	QFile config(m_dataDirectory + QStringLiteral("/google-account.json"));
	if (!config.open(QIODevice::ReadOnly)) {
		return;
	}
	const QJsonDocument document = QJsonDocument::fromJson(config.readAll());
	if (!document.isObject()) {
		return;
	}
	const QJsonObject object = document.object();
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
	} else if (!m_builtInClientId.isEmpty()) {
		m_clientId = m_builtInClientId;
		m_clientSecret = m_builtInClientSecret;
		m_usingBuiltIn = true;
	}
	m_accountLabel = object.value(QStringLiteral("account")).toString();
	m_autoSync = object.value(QStringLiteral("auto_sync")).toBool(true);
	m_lastSync = QDateTime::fromString(object.value(QStringLiteral("last_sync")).toString(),
		Qt::ISODate);
	for (const QJsonValue &value : object.value(QStringLiteral("calendars")).toArray()) {
		const QJsonObject calendar = value.toObject();
		GoogleCalendarInfo info;
		info.id = calendar.value(QStringLiteral("id")).toString();
		info.summary = calendar.value(QStringLiteral("summary")).toString();
		info.accessRole = calendar.value(QStringLiteral("access")).toString();
		info.primary = calendar.value(QStringLiteral("primary")).toBool();
		info.selected = calendar.value(QStringLiteral("selected")).toBool();
		if (!info.id.isEmpty()) {
			m_calendars.append(info);
		}
	}
}

bool GoogleCalendar::saveConfig()
{
	QJsonObject object;
	object.insert(QStringLiteral("client_id"), m_usingBuiltIn ? QString() : m_clientId);
	object.insert(QStringLiteral("client_secret"), m_usingBuiltIn ? QString() : m_clientSecret);
	object.insert(QStringLiteral("account"), m_accountLabel);
	object.insert(QStringLiteral("auto_sync"), m_autoSync);
	object.insert(QStringLiteral("last_sync"), m_lastSync.toString(Qt::ISODate));
	QJsonArray calendars;
	for (const GoogleCalendarInfo &info : m_calendars) {
		QJsonObject calendar;
		calendar.insert(QStringLiteral("id"), info.id);
		calendar.insert(QStringLiteral("summary"), info.summary);
		calendar.insert(QStringLiteral("access"), info.accessRole);
		calendar.insert(QStringLiteral("primary"), info.primary);
		calendar.insert(QStringLiteral("selected"), info.selected);
		calendars.append(calendar);
	}
	object.insert(QStringLiteral("calendars"), calendars);

	QSaveFile file(m_dataDirectory + QStringLiteral("/google-account.json"));
	if (!file.open(QIODevice::WriteOnly)) {
		m_lastError = QStringLiteral("google-account.json couldn't be written.");
		return false;
	}
	const QByteArray data = QJsonDocument(object).toJson(QJsonDocument::Indented);
	if (file.write(data) != data.size() || !file.commit()) {
		m_lastError = QStringLiteral("google-account.json couldn't be written.");
		return false;
	}
	QFile::setPermissions(m_dataDirectory + QStringLiteral("/google-account.json"),
		QFileDevice::ReadOwner | QFileDevice::WriteOwner);
	return true;
}

void GoogleCalendar::setCredentials(const QString &clientId, const QString &clientSecret)
{
	if (m_clientId != clientId) {
		clearToken();
	}
	m_clientId = clientId;
	m_clientSecret = clientSecret;
	m_usingBuiltIn = !m_builtInClientId.isEmpty()
		&& clientId == m_builtInClientId && clientSecret == m_builtInClientSecret;
}

void GoogleCalendar::setAutoSync(bool enabled)
{
	m_autoSync = enabled;
	saveConfig();
}

QList<GoogleCalendarInfo> GoogleCalendar::writableCalendars() const
{
	QList<GoogleCalendarInfo> result;
	for (const GoogleCalendarInfo &info : m_calendars) {
		if (info.selected && info.writable()) {
			result.append(info);
		}
	}
	return result;
}

void GoogleCalendar::setCalendarSelection(const QStringList &calendarIds)
{
	QSet<QString> selected;
	for (const QString &id : calendarIds) {
		selected.insert(id);
	}
	for (GoogleCalendarInfo &info : m_calendars) {
		info.selected = selected.contains(info.id) && info.writable();
	}
	saveConfig();
}

QString GoogleCalendar::tokenStoreLabel() const
{
	return QStringLiteral("zacOrganizer Google Calendar");
}

QString GoogleCalendar::tokenEndpoint() const
{
	return envOr("ZACOS9_GOOGLE_TOKEN_URL", QStringLiteral("https://oauth2.googleapis.com/token"));
}

QString GoogleCalendar::authEndpoint() const
{
	return envOr("ZACOS9_GOOGLE_AUTH_URL",
		QStringLiteral("https://accounts.google.com/o/oauth2/v2/auth"));
}

QUrl GoogleCalendar::apiUrl(const QString &path) const
{
	QString base = envOr("ZACOS9_GOOGLE_API_BASE", QStringLiteral("https://www.googleapis.com/calendar/v3"));
	while (base.endsWith(QLatin1Char('/'))) {
		base.chop(1);
	}
	return QUrl(base + path);
}

QString GoogleCalendar::eventUrl(const QString &calendarId, const QString &eventId) const
{
	const QByteArray calendar = QUrl::toPercentEncoding(calendarId);
	QString path = QStringLiteral("/calendars/%1/events")
		.arg(QString::fromLatin1(calendar));
	if (!eventId.isEmpty()) {
		path += QLatin1Char('/') + QString::fromLatin1(QUrl::toPercentEncoding(eventId));
	}
	return path;
}

QString GoogleCalendar::primaryCalendarId() const
{
	for (const GoogleCalendarInfo &info : m_calendars) {
		if (info.selected && info.primary) {
			return info.id;
		}
	}
	for (const GoogleCalendarInfo &info : m_calendars) {
		if (info.selected && info.writable()) {
			return info.id;
		}
	}
	for (const GoogleCalendarInfo &info : m_calendars) {
		if (info.primary) {
			return info.id;
		}
	}
	return QString();
}

void GoogleCalendar::finishTokenWaiters(bool ok, const QString &error)
{
	const auto waiters = m_tokenWaiters;
	m_tokenWaiters.clear();
	for (const auto &waiter : waiters) {
		waiter(ok, error);
	}
}

void GoogleCalendar::ensureToken(const std::function<void(bool, const QString &)> &done)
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

void GoogleCalendar::refreshAccessToken()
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

void GoogleCalendar::loadToken(const std::function<void(bool, const QString &)> &done)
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

void GoogleCalendar::saveToken(const std::function<void(bool, const QString &)> &done)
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

void GoogleCalendar::clearToken()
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

void GoogleCalendar::beginSignIn(const std::function<void(bool, const QString &)> &done)
{
	if (m_clientId.isEmpty() || m_clientSecret.isEmpty()) {
		done(false, QStringLiteral("Enter the Google Cloud OAuth client ID and client secret first."));
		return;
	}
	cancelSignIn();
	m_signInDone = done;
	m_oauthVerifier = QString::fromLatin1(base64Url(randomBytes(48)));
	m_oauthState = QString::fromLatin1(base64Url(randomBytes(24)));
	const QByteArray challenge = base64Url(QCryptographicHash::hash(
		m_oauthVerifier.toUtf8(), QCryptographicHash::Sha256));

	m_oauthServer = new QTcpServer(this);
	if (!m_oauthServer->listen(QHostAddress::LocalHost, 0)) {
		m_oauthServer->deleteLater();
		m_oauthServer = nullptr;
		finishSignIn(false, QStringLiteral("Couldn't open a local port for the Google sign-in."));
		return;
	}
	m_oauthRedirect = QStringLiteral("http://127.0.0.1:%1").arg(m_oauthServer->serverPort());
	QObject::connect(m_oauthServer, &QTcpServer::newConnection, this, [this] { acceptOAuth(); });

	QUrl url(authEndpoint());
	QUrlQuery query;
	query.addQueryItem(QStringLiteral("client_id"), m_clientId);
	query.addQueryItem(QStringLiteral("redirect_uri"), m_oauthRedirect);
	query.addQueryItem(QStringLiteral("response_type"), QStringLiteral("code"));
	QString scope = QString::fromLatin1(Scope);
	if (m_contactsScope) {
		scope += QLatin1Char(' ') + QString::fromLatin1(ContactsScope);
	}
	query.addQueryItem(QStringLiteral("scope"), scope);
	query.addQueryItem(QStringLiteral("access_type"), QStringLiteral("offline"));
	query.addQueryItem(QStringLiteral("prompt"), QStringLiteral("consent"));
	query.addQueryItem(QStringLiteral("include_granted_scopes"), QStringLiteral("true"));
	query.addQueryItem(QStringLiteral("code_challenge"), QString::fromLatin1(challenge));
	query.addQueryItem(QStringLiteral("code_challenge_method"), QStringLiteral("S256"));
	query.addQueryItem(QStringLiteral("state"), m_oauthState);
	url.setQuery(query);

	if (!QDesktopServices::openUrl(url)) {
		finishSignIn(false, QStringLiteral("Open this address in a browser to sign in:\n%1")
			.arg(url.toString(QUrl::FullyEncoded)));
		return;
	}
}

void GoogleCalendar::cancelSignIn()
{
	if (m_oauthServer) {
		m_oauthServer->close();
		m_oauthServer->deleteLater();
		m_oauthServer = nullptr;
	}
	m_signInDone = nullptr;
}

void GoogleCalendar::finishSignIn(bool ok, const QString &error)
{
	if (m_oauthServer) {
		m_oauthServer->close();
		m_oauthServer->deleteLater();
		m_oauthServer = nullptr;
	}
	const auto done = m_signInDone;
	m_signInDone = nullptr;
	if (done) {
		done(ok, error);
	}
}

void GoogleCalendar::acceptOAuth()
{
	if (!m_oauthServer) {
		return;
	}
	QTcpSocket *socket = m_oauthServer->nextPendingConnection();
	if (!socket) {
		return;
	}
	auto buffer = std::make_shared<QByteArray>();
	QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
		buffer->append(socket->readAll());
		if (!buffer->contains("\r\n")) {
			return;
		}
		const QString line = QString::fromUtf8(buffer->left(buffer->indexOf("\r\n")));
		const QStringList parts = line.split(QLatin1Char(' '));
		if (parts.size() < 2) {
			return;
		}
		const QUrl target(QStringLiteral("http://127.0.0.1") + parts.at(1));
		const QUrlQuery query(target);
		const QString code = query.queryItemValue(QStringLiteral("code"));
		const QString state = query.queryItemValue(QStringLiteral("state"));
		const QString error = query.queryItemValue(QStringLiteral("error"));

		QByteArray body;
		if (!error.isEmpty()) {
			body = QStringLiteral("<html><body><h3>Google sign-in was cancelled.</h3>"
				"<p>You can close this window.</p></body></html>").toUtf8();
		} else {
			body = QStringLiteral("<html><body><h3>zacOrganizer received Google's response.</h3>"
				"<p>You can close this window and return to ZacOS.</p></body></html>").toUtf8();
		}
		const QByteArray response = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
			"Connection: close\r\nContent-Length: " + QByteArray::number(body.size())
			+ "\r\n\r\n" + body;
		socket->write(response);
		socket->disconnectFromHost();

		if (!error.isEmpty()) {
			finishSignIn(false, QStringLiteral("Google sign-in was cancelled."));
			return;
		}
		if (state != m_oauthState || code.isEmpty()) {
			finishSignIn(false, QStringLiteral("Google sign-in returned an invalid response."));
			return;
		}
		if (m_oauthServer) {
			m_oauthServer->close();
			m_oauthServer->deleteLater();
			m_oauthServer = nullptr;
		}
		exchangeCode(code, m_oauthRedirect);
	});
}

void GoogleCalendar::exchangeCode(const QString &code, const QString &redirectUri)
{
	QUrlQuery form;
	form.addQueryItem(QStringLiteral("client_id"), m_clientId);
	form.addQueryItem(QStringLiteral("client_secret"), m_clientSecret);
	form.addQueryItem(QStringLiteral("code"), code);
	form.addQueryItem(QStringLiteral("code_verifier"), m_oauthVerifier);
	form.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("authorization_code"));
	form.addQueryItem(QStringLiteral("redirect_uri"), redirectUri);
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
		if (code != QNetworkReply::NoError || status < 200 || status >= 300) {
			finishSignIn(false, errorMessage(data, networkError));
			return;
		}
		const QJsonDocument document = QJsonDocument::fromJson(data);
		if (!document.isObject()) {
			finishSignIn(false, QStringLiteral("Google returned an invalid sign-in response."));
			return;
		}
		const QJsonObject object = document.object();
		const QString refresh = object.value(QStringLiteral("refresh_token")).toString();
		const QString access = object.value(QStringLiteral("access_token")).toString();
		if (access.isEmpty()) {
			finishSignIn(false, QStringLiteral("Google didn't return an access token."));
			return;
		}
		if (refresh.isEmpty()) {
			finishSignIn(false, QStringLiteral("Google didn't return a refresh token.  Remove "
				"zacOrganizer's access at myaccount.google.com/permissions, then sign in again."));
			return;
		}
		m_token.access = access;
		m_token.refresh = refresh;
		m_token.expiry = QDateTime::currentDateTimeUtc().addSecs(
			object.value(QStringLiteral("expires_in")).toInt(3600));
		m_tokenLoaded = true;
		saveToken([this](bool ok, const QString &error) {
			if (!ok) {
				finishSignIn(false, error);
				return;
			}
			finishSignIn(true, QString());
		});
	});
}

void GoogleCalendar::send(const QByteArray &verb, const QUrl &url, const QByteArray &body,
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

void GoogleCalendar::sendJson(const QByteArray &verb, const QUrl &url, const QJsonObject &body,
	const QList<QPair<QByteArray, QByteArray>> &headers,
	std::function<void(bool, int, QJsonObject, QString)> done)
{
	QList<QPair<QByteArray, QByteArray>> all = headers;
	if (!body.isEmpty()) {
		all.append(qMakePair(QByteArray("Content-Type"), QByteArray("application/json")));
	}
	const QByteArray data = body.isEmpty() ? QByteArray() : QJsonDocument(body).toJson(QJsonDocument::Compact);
	send(verb, url, data, all,
		[this, done = std::move(done)](bool ok, int status, const QByteArray &reply, const QString &error) {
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

void GoogleCalendar::fetchCalendars(const std::function<void(bool, const QString &)> &done)
{
	ensureToken([this, done](bool ok, const QString &error) {
		if (!ok) {
			done(false, error);
			return;
		}
		QList<QPair<QByteArray, QByteArray>> headers = {
			{ "Authorization", "Bearer " + m_token.access.toUtf8() }
		};
		sendJson("GET", apiUrl(QStringLiteral("/users/me/calendarList")), QJsonObject(),
			headers, [this, done](bool ok, int, const QJsonObject &object, const QString &error) {
				if (!ok) {
					m_lastError = error;
					done(false, error);
					return;
				}
				if (!object.contains(QStringLiteral("items"))) {
					m_lastError = QStringLiteral("Google returned no calendar list.");
					done(false, m_lastError);
					return;
				}
				QList<GoogleCalendarInfo> calendars;
				for (const QJsonValue &value : object.value(QStringLiteral("items")).toArray()) {
					const QJsonObject calendar = value.toObject();
					GoogleCalendarInfo info;
					info.id = calendar.value(QStringLiteral("id")).toString();
					info.summary = calendar.value(QStringLiteral("summary")).toString();
					info.accessRole = calendar.value(QStringLiteral("accessRole")).toString();
					info.primary = calendar.value(QStringLiteral("primary")).toBool();
					if (info.id.isEmpty()) {
						continue;
					}
					for (const GoogleCalendarInfo &old : m_calendars) {
						if (old.id == info.id) {
							info.selected = old.selected;
							break;
						}
					}
					calendars.append(info);
				}
				bool anySelected = false;
				for (const GoogleCalendarInfo &info : calendars) {
					if (info.selected) {
						anySelected = true;
					}
				}
				if (!anySelected) {
					for (GoogleCalendarInfo &info : calendars) {
						if (info.primary && info.writable()) {
							info.selected = true;
							anySelected = true;
							break;
						}
					}
				}
				if (!anySelected) {
					for (GoogleCalendarInfo &info : calendars) {
						if (info.writable()) {
							info.selected = true;
							break;
						}
					}
				}
				m_calendars = calendars;
				for (const GoogleCalendarInfo &info : m_calendars) {
					if (info.primary && !info.summary.isEmpty()) {
						m_accountLabel = info.summary;
						break;
					}
				}
				if (m_accountLabel.isEmpty()) {
					m_accountLabel = QStringLiteral("Google Calendar");
				}
				m_lastError.clear();
				saveConfig();
				done(true, QString());
			});
	});
}

void GoogleCalendar::syncNow(const std::function<void(bool, const QString &)> &done)
{
	ensureToken([this, done](bool ok, const QString &error) {
		if (!ok) {
			m_lastError = error;
			done(false, error);
			return;
		}
		const QList<GoogleCalendarInfo> calendars = writableCalendars();
		if (calendars.isEmpty()) {
			m_lastError = QStringLiteral("Choose at least one writable Google calendar first.");
			done(false, m_lastError);
			return;
		}
		auto remaining = std::make_shared<QList<GoogleCalendarInfo>>(calendars);
		auto collected = std::make_shared<QList<Event>>();
		auto next = std::make_shared<std::function<void()>>();
		*next = [this, remaining, collected, next, done] {
			if (remaining->isEmpty()) {
				m_events = *collected;
				m_lastSync = QDateTime::currentDateTime();
				m_lastError.clear();
				saveCache();
				saveConfig();
				done(true, QString());
				return;
			}
			const GoogleCalendarInfo calendar = remaining->takeFirst();
			fetchCalendarEvents(calendar, [this, remaining, collected, next, done](
				bool ok, const QList<Event> &events, const QString &error) {
				if (!ok) {
					m_lastError = error;
					done(false, error);
					return;
				}
				collected->append(events);
				(*next)();
			});
		};
		(*next)();
	});
}

void GoogleCalendar::fetchCalendarEvents(const GoogleCalendarInfo &calendar,
	const std::function<void(bool, QList<Event>, const QString &)> &done)
{
	QList<Event> events;
	fetchEventsPage(calendar, QString(), events, done);
}

void GoogleCalendar::fetchEventsPage(const GoogleCalendarInfo &calendar, const QString &pageToken,
	QList<Event> &events,
	const std::function<void(bool, QList<Event>, const QString &)> &done)
{
	QUrl url = apiUrl(eventUrl(calendar.id));
	QUrlQuery query;
	query.addQueryItem(QStringLiteral("maxResults"), QStringLiteral("2500"));
	query.addQueryItem(QStringLiteral("singleEvents"), QStringLiteral("false"));
	query.addQueryItem(QStringLiteral("showDeleted"), QStringLiteral("false"));
	if (!pageToken.isEmpty()) {
		query.addQueryItem(QStringLiteral("pageToken"), pageToken);
	}
	url.setQuery(query);
	QList<QPair<QByteArray, QByteArray>> headers = {
		{ "Authorization", "Bearer " + m_token.access.toUtf8() }
	};
	sendJson("GET", url, QJsonObject(), headers,
		[this, calendar, events, done](bool ok, int, const QJsonObject &object,
			const QString &error) mutable {
			if (!ok) {
				done(false, QList<Event>(), error);
				return;
			}
			for (const QJsonValue &value : object.value(QStringLiteral("items")).toArray()) {
				const QJsonObject item = value.toObject();
				if (item.value(QStringLiteral("status")).toString() == QStringLiteral("cancelled")) {
					continue;
				}
				if (!item.value(QStringLiteral("recurringEventId")).toString().isEmpty()) {
					/* Exceptions to a repeating series are not expanded yet. */
					continue;
				}
				const QString type = item.value(QStringLiteral("eventType")).toString();
				if (type == QStringLiteral("workingLocation")) {
					continue;
				}
				const Event event = eventFromJson(item, calendar.id);
				if (event.start.isValid()) {
					events.append(event);
				}
			}
			const QString next = object.value(QStringLiteral("nextPageToken")).toString();
			if (!next.isEmpty()) {
				fetchEventsPage(calendar, next, events, done);
				return;
			}
			done(true, events, QString());
		});
}

Event GoogleCalendar::eventFromJson(const QJsonObject &object, const QString &calendarId) const
{
	Event event;
	event.google = true;
	event.phone = false;
	event.googleCalendarId = calendarId;
	event.googleId = object.value(QStringLiteral("id")).toString();
	event.googleEtag = object.value(QStringLiteral("etag")).toString();
	event.uid = object.value(QStringLiteral("iCalUID")).toString();
	if (event.uid.isEmpty()) {
		event.uid = event.googleId;
	}
	event.summary = object.value(QStringLiteral("summary")).toString();
	event.location = object.value(QStringLiteral("location")).toString();
	event.description = object.value(QStringLiteral("description")).toString();

	const QJsonObject start = object.value(QStringLiteral("start")).toObject();
	const QJsonObject end = object.value(QStringLiteral("end")).toObject();
	if (start.contains(QStringLiteral("date"))) {
		const QDate date = QDate::fromString(start.value(QStringLiteral("date")).toString(),
			QStringLiteral("yyyy-MM-dd"));
		const QDate endDate = QDate::fromString(end.value(QStringLiteral("date")).toString(),
			QStringLiteral("yyyy-MM-dd"));
		if (date.isValid()) {
			event.allDay = true;
			event.start = QDateTime(date, QTime(0, 0));
			event.end = QDateTime(endDate.isValid() ? endDate : date.addDays(1), QTime(0, 0));
		}
	} else {
		event.start = parseGoogleTime(start.value(QStringLiteral("dateTime")).toString());
		event.end = parseGoogleTime(end.value(QStringLiteral("dateTime")).toString());
	}
	if (!event.start.isValid()) {
		return Event();
	}
	if (!event.end.isValid() || event.end <= event.start) {
		event.end = event.allDay ? event.start.addDays(1) : event.start.addSecs(3600);
	}
	event.created = parseGoogleTime(object.value(QStringLiteral("created")).toString());
	event.modified = parseGoogleTime(object.value(QStringLiteral("updated")).toString());

	const QJsonArray recurrence = object.value(QStringLiteral("recurrence")).toArray();
	for (const QJsonValue &value : recurrence) {
		const QString rule = value.toString();
		if (rule.startsWith(QStringLiteral("RRULE:")) && event.rrule.isEmpty()) {
			event.rrule = rule.mid(6);
		} else if (rule.startsWith(QStringLiteral("EXDATE"))) {
			const int colon = rule.indexOf(QLatin1Char(':'));
			if (colon < 0) {
				continue;
			}
			const QString params = rule.left(colon);
			const bool dateOnly = params.contains(QStringLiteral("VALUE=DATE"));
			QString tzid;
			for (const QString &parameter : params.split(QLatin1Char(';'))) {
				if (parameter.startsWith(QStringLiteral("TZID="), Qt::CaseInsensitive)) {
					tzid = parameter.mid(5);
					if (tzid.startsWith(QLatin1Char('"')) && tzid.endsWith(QLatin1Char('"'))) {
						tzid = tzid.mid(1, tzid.size() - 2);
					}
				}
			}
			for (const QString &part : rule.mid(colon + 1).split(QLatin1Char(','),
					Qt::SkipEmptyParts)) {
				const QString value = part.trimmed();
				if (dateOnly) {
					const QDate date = QDate::fromString(value, QStringLiteral("yyyyMMdd"));
					if (date.isValid()) {
						event.exdates.append(QDateTime(date, QTime(0, 0)));
					}
				} else if (value.endsWith(QLatin1Char('Z'))) {
					QDateTime date = QDateTime::fromString(value,
						QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
					if (date.isValid()) {
						date.setTimeZone(QTimeZone::UTC);
						event.exdates.append(date.toLocalTime());
					}
				} else {
					const QDateTime local = QDateTime::fromString(value,
						QStringLiteral("yyyyMMdd'T'HHmmss"));
					if (local.isValid()) {
						QTimeZone zone(tzid.toUtf8());
						if (zone.isValid()) {
							event.exdates.append(QDateTime(local.date(), local.time(),
								zone).toLocalTime());
						} else {
							event.exdates.append(local);
						}
					}
				}
			}
		}
	}
	if (event.summary.isEmpty()) {
		event.summary = QStringLiteral("(no title)");
	}
	if (event.uid.isEmpty()) {
		event.uid = newUid();
	}
	return event;
}

QJsonObject GoogleCalendar::eventJson(const Event &event, bool forPatch) const
{
	QJsonObject object;
	object.insert(QStringLiteral("summary"), event.summary);
	if (forPatch || !event.location.isEmpty()) {
		object.insert(QStringLiteral("location"), event.location);
	}
	if (forPatch || !event.description.isEmpty()) {
		object.insert(QStringLiteral("description"), event.description);
	}
	const QDateTime end = event.effectiveEnd();
	if (event.allDay) {
		QJsonObject start;
		start.insert(QStringLiteral("date"), event.start.date().toString(QStringLiteral("yyyy-MM-dd")));
		QJsonObject finish;
		finish.insert(QStringLiteral("date"), end.date().toString(QStringLiteral("yyyy-MM-dd")));
		object.insert(QStringLiteral("start"), start);
		object.insert(QStringLiteral("end"), finish);
	} else {
		const QDateTime startOffset = event.start.toOffsetFromUtc(event.start.offsetFromUtc());
		const QDateTime endOffset = end.toOffsetFromUtc(end.offsetFromUtc());
		QJsonObject start;
		start.insert(QStringLiteral("dateTime"), startOffset.toString(Qt::ISODate));
		const QString zone = QString::fromUtf8(QTimeZone::systemTimeZoneId());
		if (!zone.isEmpty()) {
			start.insert(QStringLiteral("timeZone"), zone);
		}
		QJsonObject finish;
		finish.insert(QStringLiteral("dateTime"), endOffset.toString(Qt::ISODate));
		if (!zone.isEmpty()) {
			finish.insert(QStringLiteral("timeZone"), zone);
		}
		object.insert(QStringLiteral("start"), start);
		object.insert(QStringLiteral("end"), finish);
	}
	QJsonArray recurrence;
	if (!event.rrule.isEmpty()) {
		recurrence.append(QStringLiteral("RRULE:") + event.rrule);
	}
	if (!event.exdates.isEmpty()) {
		QStringList dates;
		for (const QDateTime &date : event.exdates) {
			if (event.allDay) {
				dates.append(date.date().toString(QStringLiteral("yyyyMMdd")));
			} else {
				dates.append(date.toUTC().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'")));
			}
		}
		recurrence.append((event.allDay ? QStringLiteral("EXDATE;VALUE=DATE:")
					      : QStringLiteral("EXDATE:"))
			+ dates.join(QLatin1Char(',')));
	}
	if (forPatch || !recurrence.isEmpty()) {
		object.insert(QStringLiteral("recurrence"), recurrence);
	}
	return object;
}

void GoogleCalendar::saveCache()
{
	QSaveFile file(m_dataDirectory + QStringLiteral("/google.ics"));
	if (!file.open(QIODevice::WriteOnly)) {
		m_lastError = QStringLiteral("google.ics couldn't be written.");
		return;
	}
	const QByteArray data = writeCalendar(m_events);
	if (file.write(data) != data.size() || !file.commit()) {
		m_lastError = QStringLiteral("google.ics couldn't be written.");
		return;
	}
	QFile::setPermissions(m_dataDirectory + QStringLiteral("/google.ics"),
		QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

void GoogleCalendar::createEvent(const Event &event, const QString &calendarId,
	std::function<void(bool, Event, QString)> done)
{
	ensureToken([this, event, calendarId, done](bool ok, const QString &error) {
		if (!ok) {
			done(false, Event(), error);
			return;
		}
		const QString id = calendarId.isEmpty() ? primaryCalendarId() : calendarId;
		if (id.isEmpty()) {
			done(false, Event(), QStringLiteral("Choose a Google calendar first."));
			return;
		}
		QList<QPair<QByteArray, QByteArray>> headers = {
			{ "Authorization", "Bearer " + m_token.access.toUtf8() }
		};
		sendJson("POST", apiUrl(eventUrl(id)), eventJson(event, false), headers,
			[this, id, done](bool ok, int, const QJsonObject &object, const QString &error) {
				if (!ok) {
					done(false, Event(), error);
					return;
				}
				const Event created = eventFromJson(object, id);
				if (!created.start.isValid()) {
					done(false, Event(), QStringLiteral("Google returned an event without a start."));
					return;
				}
				m_events.append(created);
				saveCache();
				done(true, created, QString());
			});
	});
}

void GoogleCalendar::updateEvent(const Event &event, std::function<void(bool, Event, QString)> done)
{
	if (event.googleId.isEmpty() || event.googleCalendarId.isEmpty()) {
		done(false, Event(), QStringLiteral("That event isn't linked to Google."));
		return;
	}
	ensureToken([this, event, done](bool ok, const QString &error) {
		if (!ok) {
			done(false, Event(), error);
			return;
		}
		QList<QPair<QByteArray, QByteArray>> headers = {
			{ "Authorization", "Bearer " + m_token.access.toUtf8() }
		};
		if (!event.googleEtag.isEmpty()) {
			headers.append({ "If-Match", event.googleEtag.toUtf8() });
		}
		sendJson("PATCH", apiUrl(eventUrl(event.googleCalendarId, event.googleId)),
			eventJson(event, true), headers,
			[this, event, done](bool ok, int status, const QJsonObject &object,
				const QString &error) {
				if (!ok) {
					if (status == 412) {
						done(false, Event(), QStringLiteral("The event changed on Google.  "
							"Sync now and try again."));
					} else {
						done(false, Event(), error);
					}
					return;
				}
				Event updated = eventFromJson(object, event.googleCalendarId);
				if (!updated.start.isValid()) {
					done(false, Event(), QStringLiteral("Google returned an event without a start."));
					return;
				}
				for (int i = 0; i < m_events.size(); i++) {
					if (m_events.at(i).googleId == event.googleId) {
						m_events[i] = updated;
						saveCache();
						done(true, updated, QString());
						return;
					}
				}
				m_events.append(updated);
				saveCache();
				done(true, updated, QString());
			});
	});
}

void GoogleCalendar::deleteEvent(const Event &event, std::function<void(bool, QString)> done)
{
	if (event.googleId.isEmpty() || event.googleCalendarId.isEmpty()) {
		done(false, QStringLiteral("That event isn't linked to Google."));
		return;
	}
	ensureToken([this, event, done](bool ok, const QString &error) {
		if (!ok) {
			done(false, error);
			return;
		}
		QList<QPair<QByteArray, QByteArray>> headers = {
			{ "Authorization", "Bearer " + m_token.access.toUtf8() }
		};
		send("DELETE", apiUrl(eventUrl(event.googleCalendarId, event.googleId)), QByteArray(),
			headers, [this, event, done](bool ok, int status, const QByteArray &,
				const QString &error) {
				if (!ok && status != 404 && status != 410) {
					done(false, error);
					return;
				}
				for (int i = m_events.size(); i-- > 0;) {
					if (m_events.at(i).googleId == event.googleId) {
						m_events.removeAt(i);
					}
				}
				saveCache();
				done(true, QString());
			});
	});
}

void GoogleCalendar::signOut()
{
	clearToken();
}

void GoogleCalendar::removeAccount()
{
	signOut();
	m_events.clear();
	m_calendars.clear();
	m_lastSync = QDateTime();
	m_accountLabel.clear();
	m_lastError.clear();
	saveCache();
	QFile::remove(m_dataDirectory + QStringLiteral("/google-account.json"));
	m_clientId = m_builtInClientId;
	m_clientSecret = m_builtInClientSecret;
	m_usingBuiltIn = !m_builtInClientId.isEmpty();
}

} // namespace organizer
