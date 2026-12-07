/* Google Contacts (People API) sync against a local fake server: OAuth token
 * refresh, full and incremental sync, create/update/delete and the vCard
 * cache. */

#include "googlecontacts.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <cstdio>
#include <memory>

using namespace organizer;

static int failures = 0;
#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++; \
		} \
	} while (0)

static QJsonObject person(const QString &resource, const QString &given, const QString &family,
	const QString &phone, const QString &email, const QString &etag)
{
	QJsonObject object;
	object.insert(QStringLiteral("resourceName"), resource);
	object.insert(QStringLiteral("etag"), etag);
	QJsonObject name;
	name.insert(QStringLiteral("givenName"), given);
	name.insert(QStringLiteral("familyName"), family);
	name.insert(QStringLiteral("displayName"), given + QLatin1Char(' ') + family);
	QJsonArray names;
	names.append(name);
	object.insert(QStringLiteral("names"), names);
	QJsonObject phoneObject;
	phoneObject.insert(QStringLiteral("value"), phone);
	phoneObject.insert(QStringLiteral("type"), QStringLiteral("mobile"));
	phoneObject.insert(QStringLiteral("formattedType"), QStringLiteral("Mobile"));
	QJsonArray phones;
	phones.append(phoneObject);
	object.insert(QStringLiteral("phoneNumbers"), phones);
	QJsonObject emailObject;
	emailObject.insert(QStringLiteral("value"), email);
	emailObject.insert(QStringLiteral("type"), QStringLiteral("home"));
	emailObject.insert(QStringLiteral("formattedType"), QStringLiteral("Home"));
	QJsonArray emails;
	emails.append(emailObject);
	object.insert(QStringLiteral("emailAddresses"), emails);
	QJsonObject organization;
	organization.insert(QStringLiteral("name"), QStringLiteral("Analytical Engines"));
	organization.insert(QStringLiteral("title"), QStringLiteral("Mathematician"));
	QJsonArray organizations;
	organizations.append(organization);
	object.insert(QStringLiteral("organizations"), organizations);
	QJsonObject address;
	address.insert(QStringLiteral("type"), QStringLiteral("home"));
	address.insert(QStringLiteral("formattedType"), QStringLiteral("Home"));
	address.insert(QStringLiteral("streetAddress"), QStringLiteral("1 Analytical Way"));
	address.insert(QStringLiteral("city"), QStringLiteral("London"));
	address.insert(QStringLiteral("postalCode"), QStringLiteral("N1"));
	address.insert(QStringLiteral("country"), QStringLiteral("UK"));
	QJsonArray addresses;
	addresses.append(address);
	object.insert(QStringLiteral("addresses"), addresses);
	QJsonObject biography;
	biography.insert(QStringLiteral("value"), QStringLiteral("First programmer"));
	biography.insert(QStringLiteral("contentType"), QStringLiteral("TEXT"));
	QJsonArray biographies;
	biographies.append(biography);
	object.insert(QStringLiteral("biographies"), biographies);
	QJsonObject birthday;
	QJsonObject date;
	date.insert(QStringLiteral("year"), 1815);
	date.insert(QStringLiteral("month"), 12);
	date.insert(QStringLiteral("day"), 10);
	birthday.insert(QStringLiteral("date"), date);
	QJsonArray birthdays;
	birthdays.append(birthday);
	object.insert(QStringLiteral("birthdays"), birthdays);
	QJsonObject metadata;
	QJsonObject source;
	source.insert(QStringLiteral("type"), QStringLiteral("CONTACT"));
	source.insert(QStringLiteral("updateTime"), QStringLiteral("2026-12-01T12:00:00Z"));
	QJsonArray sources;
	sources.append(source);
	metadata.insert(QStringLiteral("sources"), sources);
	object.insert(QStringLiteral("metadata"), metadata);
	return object;
}

class FakePeople : public QObject {
public:
	explicit FakePeople(QObject *parent = nullptr)
		: QObject(parent)
	{
		QObject::connect(&server, &QTcpServer::newConnection, this, [this] {
			while (QTcpSocket *socket = server.nextPendingConnection()) {
				auto buffer = std::make_shared<QByteArray>();
				QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
					buffer->append(socket->readAll());
					const int headerEnd = buffer->indexOf("\r\n\r\n");
					if (headerEnd < 0) {
						return;
					}
					const QByteArray header = buffer->left(headerEnd);
					int contentLength = 0;
					for (const QByteArray &line : header.split('\n')) {
						if (line.toLower().startsWith("content-length:")) {
							contentLength = line.mid(15).trimmed().toInt();
						}
					}
					if (buffer->size() < headerEnd + 4 + contentLength) {
						return;
					}
					const QByteArray body = buffer->mid(headerEnd + 4, contentLength);
					const QList<QByteArray> first = header.split('\n').value(0).trimmed().split(' ');
					if (first.size() < 2) {
						return;
					}
					handle(socket, QString::fromLatin1(first.at(0)),
						QString::fromLatin1(first.at(1)), body);
				});
			}
		});
		if (!server.listen(QHostAddress::LocalHost, 0)) {
			fprintf(stderr, "fake People server couldn't listen\n");
		}
	}

	quint16 port() const { return server.serverPort(); }
	QList<QByteArray> requests;
	bool expireSyncToken = false;

private:
	void respond(QTcpSocket *socket, int status, const QJsonObject &object)
	{
		const QByteArray body = QJsonDocument(object).toJson(QJsonDocument::Compact);
		const QByteArray response = "HTTP/1.1 " + QByteArray::number(status) + " OK"
			+ "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
			+ QByteArray::number(body.size()) + "\r\n\r\n" + body;
		socket->write(response);
		socket->disconnectFromHost();
	}

	void handle(QTcpSocket *socket, const QString &method, const QString &target,
		const QByteArray &body)
	{
		requests.append(method.toUtf8() + " " + target.toUtf8() + "\n" + body);
		const QUrl url(QStringLiteral("http://127.0.0.1") + target);
		const QString path = url.path();
		const QUrlQuery query(url);

		if (path == QStringLiteral("/token") && method == QStringLiteral("POST")) {
			QJsonObject object;
			object.insert(QStringLiteral("access_token"), QStringLiteral("access-2"));
			object.insert(QStringLiteral("expires_in"), 3600);
			respond(socket, 200, object);
			return;
		}
		if (path == QStringLiteral("/v1/people/me/connections")
				&& method == QStringLiteral("GET")) {
			const QString syncToken = query.queryItemValue(QStringLiteral("syncToken"));
			if (syncToken == QStringLiteral("token-2") && expireSyncToken) {
				expireSyncToken = false;
				QJsonObject detail;
				detail.insert(QStringLiteral("status"), QStringLiteral("FAILED_PRECONDITION"));
				detail.insert(QStringLiteral("message"),
					QStringLiteral("Sync token is no longer valid"));
				QJsonObject error;
				error.insert(QStringLiteral("error"), detail);
				respond(socket, 410, error);
				return;
			}
			if (syncToken.isEmpty()) {
				QJsonArray connections;
				connections.append(person(QStringLiteral("people/c1"), QStringLiteral("Ada"),
					QStringLiteral("Lovelace"), QStringLiteral("555-0100"),
					QStringLiteral("ada@example.com"), QStringLiteral("\"etag-1\"")));
				QJsonObject object;
				object.insert(QStringLiteral("connections"), connections);
				object.insert(QStringLiteral("nextSyncToken"), QStringLiteral("token-1"));
				respond(socket, 200, object);
				return;
			}
			if (syncToken == QStringLiteral("token-1")) {
				QJsonArray connections;
				connections.append(person(QStringLiteral("people/c2"), QStringLiteral("Grace"),
					QStringLiteral("Hopper"), QStringLiteral("555-0200"),
					QStringLiteral("grace@example.com"), QStringLiteral("\"etag-2b\"")));
				QJsonObject deleted;
				deleted.insert(QStringLiteral("resourceName"), QStringLiteral("people/c3"));
				QJsonObject metadata;
				metadata.insert(QStringLiteral("deleted"), true);
				deleted.insert(QStringLiteral("metadata"), metadata);
				connections.append(deleted);
				QJsonObject object;
				object.insert(QStringLiteral("connections"), connections);
				object.insert(QStringLiteral("nextSyncToken"), QStringLiteral("token-2"));
				respond(socket, 200, object);
				return;
			}
			QJsonObject object;
			object.insert(QStringLiteral("connections"), QJsonArray());
			object.insert(QStringLiteral("nextSyncToken"), QStringLiteral("token-3"));
			respond(socket, 200, object);
			return;
		}
		if (method == QStringLiteral("POST")
				&& path == QStringLiteral("/v1/people:createContact")) {
			QJsonObject object = QJsonDocument::fromJson(body).object();
			object.insert(QStringLiteral("resourceName"), QStringLiteral("people/c2"));
			object.insert(QStringLiteral("etag"), QStringLiteral("\"etag-2\""));
			QJsonObject metadata;
			QJsonObject source;
			source.insert(QStringLiteral("type"), QStringLiteral("CONTACT"));
			source.insert(QStringLiteral("updateTime"), QStringLiteral("2026-12-02T12:00:00Z"));
			QJsonArray sources;
			sources.append(source);
			metadata.insert(QStringLiteral("sources"), sources);
			object.insert(QStringLiteral("metadata"), metadata);
			respond(socket, 200, object);
			return;
		}
		if (method == QStringLiteral("PATCH")
				&& path.contains(QStringLiteral(":updateContact"))) {
			QJsonObject object = QJsonDocument::fromJson(body).object();
			object.insert(QStringLiteral("resourceName"), QStringLiteral("people/c2"));
			object.insert(QStringLiteral("etag"), QStringLiteral("\"etag-2c\""));
			QJsonObject metadata;
			QJsonObject source;
			source.insert(QStringLiteral("type"), QStringLiteral("CONTACT"));
			source.insert(QStringLiteral("updateTime"), QStringLiteral("2026-12-03T12:00:00Z"));
			QJsonArray sources;
			sources.append(source);
			metadata.insert(QStringLiteral("sources"), sources);
			object.insert(QStringLiteral("metadata"), metadata);
			respond(socket, 200, object);
			return;
		}
		if (method == QStringLiteral("DELETE")
				&& path.contains(QStringLiteral(":deleteContact"))) {
			respond(socket, 200, QJsonObject());
			return;
		}
		respond(socket, 404, QJsonObject());
	}

	QTcpServer server;
};

static bool waitFor(std::function<void(std::function<void()>)> start, int timeout = 5000)
{
	QEventLoop loop;
	bool finished = false;
	QTimer timer;
	timer.setSingleShot(true);
	QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
	start([&] {
		finished = true;
		loop.quit();
	});
	if (!finished) {
		timer.start(timeout);
		loop.exec();
	}
	return finished;
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	QTemporaryDir temp;
	if (!temp.isValid()) {
		fprintf(stderr, "couldn't make a temporary directory\n");
		return 1;
	}

	const QString clientFile = temp.filePath(QStringLiteral("google-client.json"));
	QFile client(clientFile);
	if (!client.open(QIODevice::WriteOnly)) {
		return 1;
	}
	client.write(QStringLiteral("{\"client_id\":\"builtin-id\","
		"\"client_secret\":\"builtin-secret\"}").toUtf8());
	client.close();
	qputenv("ZACOS9_GOOGLE_CLIENT_FILE", clientFile.toUtf8());

	const QString tokenFile = temp.filePath(QStringLiteral("token.json"));
	QJsonObject token;
	token.insert(QStringLiteral("access_token"), QStringLiteral("access-old"));
	token.insert(QStringLiteral("refresh_token"), QStringLiteral("refresh-1"));
	token.insert(QStringLiteral("expires_at"), QStringLiteral("2020-01-01T00:00:00Z"));
	QFile tokenOutput(tokenFile);
	if (!tokenOutput.open(QIODevice::WriteOnly)) {
		return 1;
	}
	tokenOutput.write(QJsonDocument(token).toJson(QJsonDocument::Compact));
	tokenOutput.close();
	qputenv("ZACOS9_GOOGLE_TOKEN_FILE", tokenFile.toUtf8());

	FakePeople fake;
	qputenv("ZACOS9_GOOGLE_PEOPLE_BASE",
		QStringLiteral("http://127.0.0.1:%1/v1").arg(fake.port()).toUtf8());
	qputenv("ZACOS9_GOOGLE_TOKEN_URL",
		QStringLiteral("http://127.0.0.1:%1/token").arg(fake.port()).toUtf8());

	const QString dataDir = temp.filePath(QStringLiteral("data"));
	GoogleContacts contacts(dataDir);
	contacts.load();
	CHECK(contacts.hasBuiltInClient());
	CHECK(contacts.configured());
	CHECK(!contacts.hasAccount());

	bool ok = false;
	QString error;
	CHECK(waitFor([&](std::function<void()> finished) {
		contacts.syncNow([&, finished](bool success, const QString &message) {
			ok = success;
			error = message;
			finished();
		});
	}));
	CHECK(ok);
	CHECK(error.isEmpty());
	CHECK(contacts.hasAccount());
	CHECK(contacts.contacts().size() == 1);
	const Contact first = contacts.contacts().value(0);
	CHECK(first.google);
	CHECK(first.googleResourceName == QStringLiteral("people/c1"));
	CHECK(first.googleEtag == QStringLiteral("\"etag-1\""));
	CHECK(first.firstName == QStringLiteral("Ada"));
	CHECK(first.lastName == QStringLiteral("Lovelace"));
	CHECK(first.company == QStringLiteral("Analytical Engines"));
	CHECK(first.jobTitle == QStringLiteral("Mathematician"));
	CHECK(first.phones.size() == 1 && first.phones.value(0).label == QStringLiteral("Mobile"));
	CHECK(first.emails.size() == 1 && first.emails.value(0).second == QStringLiteral("ada@example.com"));
	CHECK(first.addresses.size() == 1 && first.addresses.value(0).city == QStringLiteral("London"));
	CHECK(first.birthday == QStringLiteral("1815-12-10"));
	CHECK(first.notes == QStringLiteral("First programmer"));

	QFile cached(dataDir + QStringLiteral("/google-contacts.vcf"));
	CHECK(cached.open(QIODevice::ReadOnly));
	const QByteArray cachedData = cached.readAll();
	CHECK(cachedData.contains("X-GOOGLE-RESOURCE-NAME:people/c1"));
	CHECK(cachedData.contains("X-GOOGLE-ETAG:"));

	QFile tokenAfter(tokenFile);
	CHECK(tokenAfter.open(QIODevice::ReadOnly));
	const QJsonObject tokenObject = QJsonDocument::fromJson(tokenAfter.readAll()).object();
	CHECK(tokenObject.value(QStringLiteral("access_token")).toString()
		== QStringLiteral("access-2"));

	Contact created;
	created.firstName = QStringLiteral("Grace");
	created.lastName = QStringLiteral("Hopper");
	created.phones.append({ QStringLiteral("Work"), QStringLiteral("555-0200") });
	created.emails.append({ QStringLiteral("Work"), QStringLiteral("grace@example.com") });
	ok = false;
	CHECK(waitFor([&](std::function<void()> finished) {
		contacts.createContact(created, [&, finished](bool success, Contact result,
			const QString &message) {
			ok = success;
			error = message;
			created = result;
			finished();
		});
	}));
	CHECK(ok);
	CHECK(created.googleResourceName == QStringLiteral("people/c2"));
	CHECK(contacts.contacts().size() == 2);

	created.firstName = QStringLiteral("Grace B.");
	ok = false;
	CHECK(waitFor([&](std::function<void()> finished) {
		contacts.updateContact(created, [&, finished](bool success, Contact result,
			const QString &message) {
			ok = success;
			error = message;
			created = result;
			finished();
		});
	}));
	CHECK(ok);
	CHECK(created.googleEtag == QStringLiteral("\"etag-2c\""));
	CHECK(created.firstName == QStringLiteral("Grace B."));

	ok = false;
	CHECK(waitFor([&](std::function<void()> finished) {
		contacts.deleteContact(first, [&, finished](bool success, const QString &message) {
			ok = success;
			error = message;
			finished();
		});
	}));
	CHECK(ok);
	CHECK(contacts.contacts().size() == 1);

	ok = false;
	CHECK(waitFor([&](std::function<void()> finished) {
		contacts.syncNow([&, finished](bool success, const QString &message) {
			ok = success;
			error = message;
			finished();
		});
	}));
	CHECK(ok);
	CHECK(contacts.contacts().size() == 1);
	CHECK(contacts.contacts().value(0).googleResourceName == QStringLiteral("people/c2"));
	CHECK(contacts.contacts().value(0).firstName == QStringLiteral("Grace"));
	CHECK(contacts.contacts().value(0).lastName == QStringLiteral("Hopper"));

	/* An expired sync token falls back to a full sync. */
	fake.expireSyncToken = true;
	ok = false;
	CHECK(waitFor([&](std::function<void()> finished) {
		contacts.syncNow([&, finished](bool success, const QString &message) {
			ok = success;
			error = message;
			finished();
		});
	}));
	CHECK(ok);
	CHECK(contacts.contacts().size() == 1);
	CHECK(contacts.contacts().value(0).googleResourceName == QStringLiteral("people/c1"));

	GoogleContacts reloaded(dataDir);
	reloaded.load();
	CHECK(reloaded.hasAccount());
	CHECK(reloaded.contacts().size() == 1);
	CHECK(reloaded.contacts().value(0).googleResourceName == QStringLiteral("people/c1"));

	contacts.removeAccount();
	CHECK(!contacts.hasAccount());
	CHECK(contacts.contacts().isEmpty());
	CHECK(!QFile::exists(dataDir + QStringLiteral("/google-contacts.json")));

	qunsetenv("ZACOS9_GOOGLE_CLIENT_FILE");
	qunsetenv("ZACOS9_GOOGLE_TOKEN_FILE");
	qunsetenv("ZACOS9_GOOGLE_PEOPLE_BASE");
	qunsetenv("ZACOS9_GOOGLE_TOKEN_URL");

	if (failures == 0) {
		printf("Google Contacts tests passed\n");
	}
	return failures == 0 ? 0 : 1;
}
