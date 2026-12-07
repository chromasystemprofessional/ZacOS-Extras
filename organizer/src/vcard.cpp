#include "vcard.h"

#include <QMap>
#include <QSet>
#include <QTimeZone>

namespace organizer {
namespace {

struct Prop {
	QString name;
	QMap<QString, QString> params;
	QString value;
};

QStringList unfoldLines(const QByteArray &data)
{
	QByteArray text = data;
	text.replace("\r\n", "\n");
	text.replace('\r', '\n');
	const QStringList raw = QString::fromUtf8(text).split(QLatin1Char('\n'));
	QStringList lines;
	for (const QString &line : raw) {
		if ((line.startsWith(QLatin1Char(' ')) || line.startsWith(QLatin1Char('\t')))
				&& !lines.isEmpty()) {
			lines.last() += line.mid(1);
		} else if (!line.isEmpty()) {
			lines.append(line);
		}
	}
	return lines;
}

QString unquote(const QString &value)
{
	if (value.size() >= 2 && value.startsWith(QLatin1Char('"'))
			&& value.endsWith(QLatin1Char('"'))) {
		return value.mid(1, value.size() - 2);
	}
	return value;
}

int findValueColon(const QString &line)
{
	bool quoted = false;
	for (int i = 0; i < line.size(); i++) {
		const QChar c = line.at(i);
		if (c == QLatin1Char('"')) {
			quoted = !quoted;
		} else if (c == QLatin1Char(':') && !quoted) {
			return i;
		}
	}
	return -1;
}

QString decodeQuotedPrintable(const QString &value)
{
	QByteArray input = value.toLatin1();
	QByteArray out;
	for (int i = 0; i < input.size(); i++) {
		if (input.at(i) == '=') {
			if (i + 2 < input.size()) {
				const QByteArray hex = input.mid(i + 1, 2);
				bool ok = false;
				const int byte = hex.toInt(&ok, 16);
				if (ok) {
					out.append(char(byte));
					i += 2;
					continue;
				}
			}
			if (i + 1 < input.size() && (input.at(i + 1) == '\r' || input.at(i + 1) == '\n')) {
				continue;
			}
			out.append('=');
		} else {
			out.append(input.at(i));
		}
	}
	return QString::fromUtf8(out);
}

Prop parseProp(const QString &line)
{
	Prop prop;
	const int colon = findValueColon(line);
	if (colon < 0) {
		return prop;
	}
	QString head = line.left(colon);
	prop.value = line.mid(colon + 1);

	/* item1.TEL -> TEL */
	const int semi = head.indexOf(QLatin1Char(';'));
	const int dot = (semi < 0 ? head : head.left(semi)).lastIndexOf(QLatin1Char('.'));
	if (dot >= 0) {
		head = head.mid(dot + 1);
	}

	QStringList parts;
	QString current;
	bool quoted = false;
	for (const QChar c : head) {
		if (c == QLatin1Char('"')) {
			quoted = !quoted;
			current += c;
		} else if (c == QLatin1Char(';') && !quoted) {
			parts.append(current);
			current.clear();
		} else {
			current += c;
		}
	}
	parts.append(current);
	prop.name = parts.takeFirst().trimmed().toUpper();

	for (const QString &part : parts) {
		const int eq = part.indexOf(QLatin1Char('='));
		if (eq > 0) {
			const QString key = part.left(eq).trimmed().toUpper();
			const QString value = unquote(part.mid(eq + 1).trimmed());
			if (prop.params.contains(key) && !prop.params.value(key).isEmpty()) {
				prop.params[key] += QLatin1Char(',') + value;
			} else {
				prop.params.insert(key, value);
			}
		} else if (!part.trimmed().isEmpty()) {
			/* vCard 2.1 puts the type straight in the property line:
			 * TEL;HOME;VOICE. */
			const QString value = part.trimmed().toUpper();
			const QString old = prop.params.value(QStringLiteral("TYPE"));
			prop.params.insert(QStringLiteral("TYPE"),
				old.isEmpty() ? value : old + QLatin1Char(',') + value);
		}
	}
	return prop;
}

QString unescapeText(const QString &value)
{
	QString out;
	out.reserve(value.size());
	for (int i = 0; i < value.size(); i++) {
		const QChar c = value.at(i);
		if (c == QLatin1Char('\\') && i + 1 < value.size()) {
			const QChar next = value.at(++i);
			if (next == QLatin1Char('n') || next == QLatin1Char('N')) {
				out += QLatin1Char('\n');
			} else {
				out += next;
			}
		} else {
			out += c;
		}
	}
	return out;
}

QString propText(const Prop &prop)
{
	if (prop.params.value(QStringLiteral("ENCODING")).compare(
			QStringLiteral("QUOTED-PRINTABLE"), Qt::CaseInsensitive) == 0) {
		return unescapeText(decodeQuotedPrintable(prop.value));
	}
	return unescapeText(prop.value);
}

QStringList splitEscaped(const QString &value, QChar separator)
{
	QStringList parts;
	QString current;
	for (int i = 0; i < value.size(); i++) {
		const QChar c = value.at(i);
		if (c == QLatin1Char('\\') && i + 1 < value.size()) {
			current += c;
			current += value.at(++i);
		} else if (c == separator) {
			parts.append(current);
			current.clear();
		} else {
			current += c;
		}
	}
	parts.append(current);
	return parts;
}

QString labelFor(const Prop &prop, const QString &fallback)
{
	const QStringList types = prop.params.value(QStringLiteral("TYPE"))
		.split(QLatin1Char(','), Qt::SkipEmptyParts);
	QSet<QString> set;
	for (const QString &type : types) {
		set.insert(type.trimmed().toUpper());
	}
	if (set.contains(QStringLiteral("CELL")) || set.contains(QStringLiteral("MOBILE"))) {
		return QStringLiteral("Mobile");
	}
	if (set.contains(QStringLiteral("FAX"))) {
		return QStringLiteral("Fax");
	}
	if (set.contains(QStringLiteral("WORK"))) {
		return QStringLiteral("Work");
	}
	if (set.contains(QStringLiteral("HOME"))) {
		return QStringLiteral("Home");
	}
	if (set.contains(QStringLiteral("PAGER"))) {
		return QStringLiteral("Pager");
	}
	return fallback;
}

QString escapeText(const QString &value)
{
	QString out;
	out.reserve(value.size() + 8);
	for (const QChar c : value) {
		switch (c.unicode()) {
		case '\\':
			out += QStringLiteral("\\\\");
			break;
		case ';':
			out += QStringLiteral("\\;");
			break;
		case ',':
			out += QStringLiteral("\\,");
			break;
		case '\n':
			out += QStringLiteral("\\n");
			break;
		case '\r':
			break;
		default:
			out += c;
			break;
		}
	}
	return out;
}

QByteArray foldLine(const QString &line)
{
	const QByteArray bytes = line.toUtf8();
	QByteArray out;
	int start = 0;
	int content = 75;
	while (bytes.size() - start > content) {
		int take = content;
		while (take > 0 && start + take < bytes.size()
				&& (static_cast<unsigned char>(bytes.at(start + take)) & 0xC0) == 0x80) {
			take--;
		}
		if (take <= 0) {
			take = content;
		}
		out += bytes.mid(start, take);
		out += "\r\n ";
		start += take;
		content = 74;
	}
	out += bytes.mid(start);
	out += "\r\n";
	return out;
}

QByteArray foldDocument(const QString &text)
{
	QByteArray out;
	const QStringList lines = text.split(QStringLiteral("\r\n"));
	for (int i = 0; i < lines.size(); i++) {
		if (i == lines.size() - 1 && lines.at(i).isEmpty()) {
			break;
		}
		out += foldLine(lines.at(i));
	}
	return out;
}

QString stamp(const QDateTime &value)
{
	if (!value.isValid()) {
		return QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
	}
	return value.toUTC().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
}

Contact parseCard(const QList<Prop> &props)
{
	Contact contact;
	if (const Prop *prop = [&]() -> const Prop * {
		for (const Prop &p : props) {
			if (p.name == QStringLiteral("UID")) {
				return &p;
			}
		}
		return nullptr;
	}()) {
		contact.uid = propText(*prop).trimmed();
	}
	QString fullName;
	for (const Prop &prop : props) {
		QString raw = prop.value;
		if (prop.params.value(QStringLiteral("ENCODING")).compare(
				QStringLiteral("QUOTED-PRINTABLE"), Qt::CaseInsensitive) == 0) {
			raw = decodeQuotedPrintable(raw);
		}
		if (prop.name == QStringLiteral("N")) {
			const QStringList parts = splitEscaped(raw, QLatin1Char(';'));
			if (parts.size() > 0) {
				contact.lastName = unescapeText(parts.value(0)).trimmed();
			}
			if (parts.size() > 1) {
				contact.firstName = unescapeText(parts.value(1)).trimmed();
			}
		} else if (prop.name == QStringLiteral("FN")) {
			fullName = unescapeText(raw).trimmed();
		} else if (prop.name == QStringLiteral("ORG")) {
			contact.company = unescapeText(splitEscaped(raw, QLatin1Char(';')).value(0)).trimmed();
		} else if (prop.name == QStringLiteral("TITLE")) {
			contact.jobTitle = propText(prop).trimmed();
		} else if (prop.name == QStringLiteral("TEL")) {
			const QString number = propText(prop).trimmed();
			if (!number.isEmpty()) {
				contact.phones.append({ labelFor(prop, QStringLiteral("Phone")), number });
			}
		} else if (prop.name == QStringLiteral("EMAIL")) {
			const QString address = propText(prop).trimmed();
			if (!address.isEmpty()) {
				contact.emails.append({ labelFor(prop, QStringLiteral("Email")), address });
			}
		} else if (prop.name == QStringLiteral("ADR")) {
			const QStringList parts = splitEscaped(raw, QLatin1Char(';'));
			ContactAddress address;
			address.label = labelFor(prop, QStringLiteral("Address"));
			address.street = unescapeText(parts.value(2)).trimmed();
			if (address.street.isEmpty()) {
				address.street = unescapeText(parts.value(1)).trimmed();
			}
			address.city = unescapeText(parts.value(3)).trimmed();
			address.region = unescapeText(parts.value(4)).trimmed();
			address.postal = unescapeText(parts.value(5)).trimmed();
			address.country = unescapeText(parts.value(6)).trimmed();
			if (!address.street.isEmpty() || !address.city.isEmpty()
					|| !address.region.isEmpty() || !address.postal.isEmpty()
					|| !address.country.isEmpty()) {
				contact.addresses.append(address);
			}
		} else if (prop.name == QStringLiteral("URL")) {
			contact.url = propText(prop).trimmed();
		} else if (prop.name == QStringLiteral("NOTE")) {
			contact.notes = propText(prop);
		} else if (prop.name == QStringLiteral("BDAY")) {
			contact.birthday = propText(prop).trimmed();
		} else if (prop.name == QStringLiteral("REV")) {
			contact.modified = QDateTime::fromString(prop.value.trimmed(), Qt::ISODate);
			if (contact.modified.isValid()) {
				contact.modified.setTimeZone(QTimeZone::UTC);
				contact.modified = contact.modified.toLocalTime();
			}
		} else if (prop.name == QStringLiteral("X-GOOGLE-RESOURCE-NAME")) {
			contact.googleResourceName = propText(prop).trimmed();
			contact.google = !contact.googleResourceName.isEmpty();
		} else if (prop.name == QStringLiteral("X-GOOGLE-ETAG")) {
			contact.googleEtag = propText(prop).trimmed();
		}
	}
	if (contact.firstName.isEmpty() && contact.lastName.isEmpty() && !fullName.isEmpty()) {
		const int space = fullName.lastIndexOf(QLatin1Char(' '));
		if (space > 0) {
			contact.firstName = fullName.left(space);
			contact.lastName = fullName.mid(space + 1);
		} else {
			contact.firstName = fullName;
		}
	}
	if (contact.uid.isEmpty()) {
		contact.uid = newUid();
	}
	return contact;
}

} // namespace

QList<Contact> parseContacts(const QByteArray &data, QString *error)
{
	Q_UNUSED(error);
	const QStringList lines = unfoldLines(data);
	QList<Contact> contacts;
	for (int i = 0; i < lines.size(); i++) {
		if (lines.at(i).compare(QStringLiteral("BEGIN:VCARD"), Qt::CaseInsensitive) != 0) {
			continue;
		}
		QList<Prop> props;
		for (i++; i < lines.size(); i++) {
			if (lines.at(i).compare(QStringLiteral("END:VCARD"), Qt::CaseInsensitive) == 0) {
				break;
			}
			const Prop prop = parseProp(lines.at(i));
			if (!prop.name.isEmpty()) {
				props.append(prop);
			}
		}
		contacts.append(parseCard(props));
	}
	return contacts;
}

QByteArray writeContacts(const QList<Contact> &contacts)
{
	QByteArray out;
	for (const Contact &contact : contacts) {
		QString card;
		card += QStringLiteral("BEGIN:VCARD\r\n");
		card += QStringLiteral("VERSION:3.0\r\n");
		card += QStringLiteral("UID:") + escapeText(contact.uid) + QStringLiteral("\r\n");
		if (!contact.googleResourceName.isEmpty()) {
			card += QStringLiteral("X-GOOGLE-RESOURCE-NAME:")
				+ escapeText(contact.googleResourceName) + QStringLiteral("\r\n");
		}
		if (!contact.googleEtag.isEmpty()) {
			card += QStringLiteral("X-GOOGLE-ETAG:") + escapeText(contact.googleEtag)
				+ QStringLiteral("\r\n");
		}
		card += QStringLiteral("N:") + escapeText(contact.lastName) + QLatin1Char(';')
			+ escapeText(contact.firstName) + QStringLiteral(";;;\r\n");
		card += QStringLiteral("FN:") + escapeText(contact.displayName()) + QStringLiteral("\r\n");
		if (!contact.company.isEmpty()) {
			card += QStringLiteral("ORG:") + escapeText(contact.company) + QStringLiteral("\r\n");
		}
		if (!contact.jobTitle.isEmpty()) {
			card += QStringLiteral("TITLE:") + escapeText(contact.jobTitle) + QStringLiteral("\r\n");
		}
		for (const ContactPhone &phone : contact.phones) {
			if (phone.number.isEmpty()) {
				continue;
			}
			QString type = phone.label.toUpper();
			if (type == QStringLiteral("MOBILE")) {
				type = QStringLiteral("CELL");
			}
			if (type.isEmpty()) {
				type = QStringLiteral("VOICE");
			}
			card += QStringLiteral("TEL;TYPE=") + type + QLatin1Char(':')
				+ escapeText(phone.number) + QStringLiteral("\r\n");
		}
		for (const auto &email : contact.emails) {
			if (email.second.isEmpty()) {
				continue;
			}
			QString type = email.first.toUpper();
			if (type.isEmpty()) {
				type = QStringLiteral("INTERNET");
			}
			card += QStringLiteral("EMAIL;TYPE=") + type + QLatin1Char(':')
				+ escapeText(email.second) + QStringLiteral("\r\n");
		}
		for (const ContactAddress &address : contact.addresses) {
			if (address.street.isEmpty() && address.city.isEmpty() && address.region.isEmpty()
					&& address.postal.isEmpty() && address.country.isEmpty()) {
				continue;
			}
			QString type = address.label.toUpper();
			if (type.isEmpty()) {
				type = QStringLiteral("HOME");
			}
			card += QStringLiteral("ADR;TYPE=") + type + QStringLiteral(":;;")
				+ escapeText(address.street) + QLatin1Char(';')
				+ escapeText(address.city) + QLatin1Char(';')
				+ escapeText(address.region) + QLatin1Char(';')
				+ escapeText(address.postal) + QLatin1Char(';')
				+ escapeText(address.country) + QStringLiteral("\r\n");
		}
		if (!contact.url.isEmpty()) {
			card += QStringLiteral("URL:") + escapeText(contact.url) + QStringLiteral("\r\n");
		}
		if (!contact.birthday.isEmpty()) {
			card += QStringLiteral("BDAY:") + escapeText(contact.birthday) + QStringLiteral("\r\n");
		}
		if (!contact.notes.isEmpty()) {
			card += QStringLiteral("NOTE:") + escapeText(contact.notes) + QStringLiteral("\r\n");
		}
		card += QStringLiteral("REV:") + stamp(contact.modified) + QStringLiteral("\r\n");
		card += QStringLiteral("END:VCARD\r\n");
		out += foldDocument(card);
	}
	return out;
}

} // namespace organizer
