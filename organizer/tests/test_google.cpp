/* Google Calendar API sync against a local fake server: OAuth token refresh,
 * calendar discovery, full sync, create/update/delete and the event cache. */

#include "googlecalendar.h"
#include "ical.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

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

class FakeGoogle : public QObject {
public:
	explicit FakeGoogle(QObject *parent = nullptr)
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
					const QList<QByteArray> lines = header.split('\n');
					const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
					if (first.size() < 2) {
						return;
					}
					handle(socket, QString::fromLatin1(first.at(0)), QString::fromLatin1(first.at(1)),
						header, body);
				});
			}
		});
		if (!server.listen(QHostAddress::LocalHost, 0)) {
			fprintf(stderr, "fake Google couldn't listen\n");
		}
	}

	quint16 port() const { return server.serverPort(); }
	QList<QByteArray> requests;

private:
	void respond(QTcpSocket *socket, int status, const QByteArray &body)
	{
		const QByteArray reason = status == 200 ? "OK" : status == 204 ? "No Content" : "Not Found";
		QByteArray response = "HTTP/1.1 " + QByteArray::number(status) + " " + reason
			+ "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
			+ QByteArray::number(body.size()) + "\r\n\r\n" + body;
		socket->write(response);
		socket->disconnectFromHost();
	}

	void handle(QTcpSocket *socket, const QString &method, const QString &target,
		const QByteArray &header, const QByteArray &body)
	{
		requests.append(method.toUtf8() + " " + target.toUtf8() + "\n" + header + "\n\n" + body);
		const QUrl url(QStringLiteral("http://127.0.0.1") + target);
		const QString path = url.path();

		if (path == QStringLiteral("/token") && method == QStringLiteral("POST")) {
			QJsonObject object;
			object.insert(QStringLiteral("access_token"), QStringLiteral("access-2"));
			object.insert(QStringLiteral("expires_in"), 3600);
			respond(socket, 200, QJsonDocument(object).toJson(QJsonDocument::Compact));
			return;
		}
		if (path == QStringLiteral("/calendar/v3/users/me/calendarList")
				&& method == QStringLiteral("GET")) {
			QJsonObject primary;
			primary.insert(QStringLiteral("id"), QStringLiteral("primary"));
			primary.insert(QStringLiteral("summary"), QStringLiteral("person@example.com"));
			primary.insert(QStringLiteral("accessRole"), QStringLiteral("owner"));
			primary.insert(QStringLiteral("primary"), true);
			QJsonObject holidays;
			holidays.insert(QStringLiteral("id"), QStringLiteral("holidays"));
			holidays.insert(QStringLiteral("summary"), QStringLiteral("Holidays"));
			holidays.insert(QStringLiteral("accessRole"), QStringLiteral("reader"));
			QJsonArray items;
			items.append(primary);
			items.append(holidays);
			QJsonObject object;
			object.insert(QStringLiteral("items"), items);
			respond(socket, 200, QJsonDocument(object).toJson(QJsonDocument::Compact));
			return;
		}
		if (path.endsWith(QStringLiteral("/events")) && method == QStringLiteral("GET")) {
			QJsonObject event;
			event.insert(QStringLiteral("id"), QStringLiteral("evt1"));
			event.insert(QStringLiteral("iCalUID"), QStringLiteral("evt1@google"));
			event.insert(QStringLiteral("etag"), QStringLiteral("\"etag-1\""));
			event.insert(QStringLiteral("summary"), QStringLiteral("Existing event"));
			event.insert(QStringLiteral("location"), QStringLiteral("Office"));
			event.insert(QStringLiteral("description"), QStringLiteral("A description"));
			QJsonObject start;
			start.insert(QStringLiteral("dateTime"), QStringLiteral("2026-12-07T09:00:00-05:00"));
			QJsonObject end;
			end.insert(QStringLiteral("dateTime"), QStringLiteral("2026-12-07T10:00:00-05:00"));
			event.insert(QStringLiteral("start"), start);
			event.insert(QStringLiteral("end"), end);
			event.insert(QStringLiteral("created"), QStringLiteral("2026-12-01T12:00:00Z"));
			event.insert(QStringLiteral("updated"), QStringLiteral("2026-12-02T12:00:00Z"));

			QJsonObject allDay;
			allDay.insert(QStringLiteral("id"), QStringLiteral("allday"));
			allDay.insert(QStringLiteral("iCalUID"), QStringLiteral("allday@google"));
			allDay.insert(QStringLiteral("etag"), QStringLiteral("\"etag-day\""));
			allDay.insert(QStringLiteral("summary"), QStringLiteral("All day"));
			QJsonObject dayStart;
			dayStart.insert(QStringLiteral("date"), QStringLiteral("2026-12-08"));
			QJsonObject dayEnd;
			dayEnd.insert(QStringLiteral("date"), QStringLiteral("2026-12-09"));
			allDay.insert(QStringLiteral("start"), dayStart);
			allDay.insert(QStringLiteral("end"), dayEnd);
			QJsonArray recurrence;
			recurrence.append(QStringLiteral("RRULE:FREQ=DAILY;COUNT=2"));
			allDay.insert(QStringLiteral("recurrence"), recurrence);

			QJsonObject cancelled;
			cancelled.insert(QStringLiteral("id"), QStringLiteral("gone"));
			cancelled.insert(QStringLiteral("status"), QStringLiteral("cancelled"));
			cancelled.insert(QStringLiteral("start"), start);
			cancelled.insert(QStringLiteral("end"), end);

			QJsonArray items;
			items.append(event);
			items.append(allDay);
			items.append(cancelled);
			QJsonObject object;
			object.insert(QStringLiteral("items"), items);
			respond(socket, 200, QJsonDocument(object).toJson(QJsonDocument::Compact));
			return;
		}
		if (method == QStringLiteral("POST") && path.endsWith(QStringLiteral("/events"))) {
			QJsonObject object = QJsonDocument::fromJson(body).object();
			object.insert(QStringLiteral("id"), QStringLiteral("created1"));
			object.insert(QStringLiteral("iCalUID"), QStringLiteral("created1@google"));
			object.insert(QStringLiteral("etag"), QStringLiteral("\"etag-created\""));
			object.insert(QStringLiteral("created"), QStringLiteral("2026-12-07T12:00:00Z"));
			object.insert(QStringLiteral("updated"), QStringLiteral("2026-12-07T12:00:00Z"));
			respond(socket, 200, QJsonDocument(object).toJson(QJsonDocument::Compact));
			return;
		}
		if (method == QStringLiteral("PATCH") && path.contains(QStringLiteral("/events/"))) {
			QJsonObject object = QJsonDocument::fromJson(body).object();
			object.insert(QStringLiteral("id"), path.section(QLatin1Char('/'), -1));
			object.insert(QStringLiteral("iCalUID"), path.section(QLatin1Char('/'), -1) + QStringLiteral("@google"));
			object.insert(QStringLiteral("etag"), QStringLiteral("\"etag-updated\""));
			object.insert(QStringLiteral("created"), QStringLiteral("2026-12-07T12:00:00Z"));
			object.insert(QStringLiteral("updated"), QStringLiteral("2026-12-07T13:00:00Z"));
			respond(socket, 200, QJsonDocument(object).toJson(QJsonDocument::Compact));
			return;
		}
		if (method == QStringLiteral("DELETE") && path.contains(QStringLiteral("/events/"))) {
			respond(socket, 204, QByteArray());
			return;
		}
		respond(socket, 404, "{}");
	}

	QTcpServer server;
};

template <typename Callback>
static void waitFor(Callback start)
{
	QEventLoop loop;
	bool finished = false;
	QTimer::singleShot(10000, &loop, [&] {
		fprintf(stderr, "timed out\n");
		loop.quit();
	});
	start([&](bool ok, const QString &error) {
		CHECK(ok);
		if (!error.isEmpty()) {
			fprintf(stderr, "error: %s\n", qPrintable(error));
		}
		finished = true;
		loop.quit();
	});
	loop.exec();
	CHECK(finished);
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	QTemporaryDir temp;
	CHECK(temp.isValid());
	if (!temp.isValid()) {
		return 1;
	}
	FakeGoogle fake;
	CHECK(fake.port() != 0);
	const QString dataDir = temp.filePath(QStringLiteral("data"));
	const QString tokenFile = temp.filePath(QStringLiteral("token.json"));
	QDir().mkpath(dataDir);
	qputenv("ZACOS9_GOOGLE_API_BASE",
		QStringLiteral("http://127.0.0.1:%1/calendar/v3").arg(fake.port()).toUtf8());
	qputenv("ZACOS9_GOOGLE_TOKEN_URL",
		QStringLiteral("http://127.0.0.1:%1/token").arg(fake.port()).toUtf8());
	qputenv("ZACOS9_GOOGLE_TOKEN_FILE", tokenFile.toUtf8());

	GoogleCalendar google(dataDir);
	google.load();
	google.setCredentials(QStringLiteral("client-id"), QStringLiteral("client-secret"));

	const QString builtInFile = temp.filePath(QStringLiteral("google-client.json"));
	QFile builtInOutput(builtInFile);
	CHECK(builtInOutput.open(QIODevice::WriteOnly));
	builtInOutput.write(QStringLiteral("{\"client_id\":\"builtin-id\","
		"\"client_secret\":\"builtin-secret\"}").toUtf8());
	builtInOutput.close();
	qputenv("ZACOS9_GOOGLE_CLIENT_FILE", builtInFile.toUtf8());
	GoogleCalendar builtin(temp.filePath(QStringLiteral("builtin-data")));
	builtin.load();
	CHECK(builtin.hasBuiltInClient());
	CHECK(builtin.usingBuiltInClient());
	CHECK(builtin.configured());
	CHECK(builtin.clientId() == QStringLiteral("builtin-id"));
	CHECK(!builtin.hasAccount());
	CHECK(builtin.saveConfig());
	GoogleCalendar builtinReloaded(temp.filePath(QStringLiteral("builtin-data")));
	builtinReloaded.load();
	CHECK(builtinReloaded.usingBuiltInClient());
	CHECK(builtinReloaded.clientId() == QStringLiteral("builtin-id"));
	builtin.setCredentials(QStringLiteral("own-id"), QStringLiteral("own-secret"));
	CHECK(!builtin.usingBuiltInClient());
	CHECK(builtin.saveConfig());
	GoogleCalendar own(temp.filePath(QStringLiteral("builtin-data")));
	own.load();
	CHECK(!own.usingBuiltInClient());
	CHECK(own.clientId() == QStringLiteral("own-id"));
	builtin.removeAccount();
	CHECK(builtin.usingBuiltInClient());
	CHECK(builtin.clientId() == QStringLiteral("builtin-id"));
	qunsetenv("ZACOS9_GOOGLE_CLIENT_FILE");

	QJsonObject token;
	token.insert(QStringLiteral("access_token"), QStringLiteral("access-old"));
	token.insert(QStringLiteral("refresh_token"), QStringLiteral("refresh-1"));
	token.insert(QStringLiteral("expires_at"), QStringLiteral("2020-01-01T00:00:00Z"));
	QFile tokenOutput(tokenFile);
	CHECK(tokenOutput.open(QIODevice::WriteOnly));
	tokenOutput.write(QJsonDocument(token).toJson(QJsonDocument::Compact));
	tokenOutput.close();

	bool calendarsDone = false;
	waitFor([&](auto done) {
		google.fetchCalendars([&, done](bool ok, const QString &error) {
			calendarsDone = true;
			done(ok, error);
		});
	});
	CHECK(calendarsDone);
	CHECK(google.calendars().size() == 2);
	CHECK(google.writableCalendars().size() == 1);
	CHECK(google.writableCalendars().value(0).id == QStringLiteral("primary"));
	CHECK(google.accountLabel() == QStringLiteral("person@example.com"));

	bool syncDone = false;
	waitFor([&](auto done) {
		google.syncNow([&, done](bool ok, const QString &error) {
			syncDone = true;
			done(ok, error);
		});
	});
	CHECK(syncDone);
	CHECK(google.events().size() == 2);
	bool existing = false;
	bool allDay = false;
	for (const Event &event : google.events()) {
		if (event.googleId == QStringLiteral("evt1")) {
			existing = event.google && event.googleCalendarId == QStringLiteral("primary")
				&& event.summary == QStringLiteral("Existing event")
				&& event.start.toUTC() == QDateTime(QDate(2026, 12, 7), QTime(14, 0), QTimeZone::UTC);
		}
		if (event.googleId == QStringLiteral("allday")) {
			allDay = event.allDay && event.rrule == QStringLiteral("FREQ=DAILY;COUNT=2");
		}
	}
	CHECK(existing);
	CHECK(allDay);
	CHECK(google.lastSync().isValid());
	CHECK(QFile::exists(dataDir + QStringLiteral("/google.ics")));

	/* The token was expired.  It was refreshed, and the calendar request used
	 * the new access token. */
	QFile refreshed(tokenFile);
	CHECK(refreshed.open(QIODevice::ReadOnly));
	const QJsonObject refreshedToken = QJsonDocument::fromJson(refreshed.readAll()).object();
	CHECK(refreshedToken.value(QStringLiteral("access_token")).toString()
		== QStringLiteral("access-2"));
	bool sawRefresh = false;
	bool sawBearer = false;
	for (const QByteArray &request : fake.requests) {
		if (request.startsWith("POST /token")) {
			sawRefresh = request.contains("refresh_token=refresh-1");
		}
		if (request.contains("calendar/v3/calendars/primary/events")
				&& request.toLower().contains("authorization: bearer access-2")) {
			sawBearer = true;
		}
	}
	CHECK(sawRefresh);
	CHECK(sawBearer);

	Event createdEvent;
	createdEvent.summary = QStringLiteral("Created");
	createdEvent.start = QDateTime(QDate(2026, 12, 10), QTime(9, 0));
	createdEvent.end = QDateTime(QDate(2026, 12, 10), QTime(10, 0));
	waitFor([&](auto done) {
		google.createEvent(createdEvent, QStringLiteral("primary"),
			[&, done](bool ok, Event event, const QString &error) {
				createdEvent = event;
				done(ok, error);
			});
	});
	CHECK(createdEvent.googleId == QStringLiteral("created1"));
	CHECK(createdEvent.googleCalendarId == QStringLiteral("primary"));
	CHECK(google.events().size() == 3);

	Event edited = createdEvent;
	edited.summary = QStringLiteral("Created edited");
	waitFor([&](auto done) {
		google.updateEvent(edited, [&, done](bool ok, Event event, const QString &error) {
			edited = event;
			done(ok, error);
		});
	});
	CHECK(edited.summary == QStringLiteral("Created edited"));
	CHECK(edited.googleEtag == QStringLiteral("\"etag-updated\""));
	bool sawIfMatch = false;
	for (const QByteArray &request : fake.requests) {
		if (request.startsWith("PATCH ") && request.toLower().contains("if-match: \"etag-created\"")) {
			sawIfMatch = true;
		}
	}
	CHECK(sawIfMatch);

	waitFor([&](auto done) {
		google.deleteEvent(edited, [&, done](bool ok, const QString &error) { done(ok, error); });
	});
	CHECK(google.events().size() == 2);

	GoogleCalendar reloaded(dataDir);
	reloaded.load();
	CHECK(reloaded.events().size() == 2);
	for (const Event &event : reloaded.events()) {
		CHECK(event.google);
	}

	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("Google Calendar tests passed\n");
	return 0;
}
