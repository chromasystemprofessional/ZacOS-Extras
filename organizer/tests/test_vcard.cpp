/* vCard 3.0 and 2.1 reading, writing and folding. */

#include "vcard.h"

#include <QCoreApplication>

#include <cstdio>

using namespace organizer;

static int failures = 0;
#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++; \
		} \
	} while (0)

static void testVcard3()
{
	const char *sample = R"(BEGIN:VCARD
VERSION:3.0
UID:c1
N:Smith;Jane;Q;;
FN:Jane Q. Smith
ORG:Acme;Sales
TITLE:Manager
TEL;TYPE=WORK,VOICE:+1-555-0100
TEL;TYPE=CELL:+1-555-0101
EMAIL;TYPE=INTERNET:jane@example.com
ADR;TYPE=WORK:;;123 Main St;Springfield;IL;62701;USA
NOTE:First line\nSecond line\, with comma\; and semicolon
URL:https://example.com
BDAY:1980-01-02
END:VCARD
)";
	QString error;
	const QList<Contact> contacts = parseContacts(QByteArray(sample), &error);
	CHECK(error.isEmpty());
	CHECK(contacts.size() == 1);
	if (contacts.size() != 1) {
		return;
	}
	const Contact &contact = contacts[0];
	CHECK(contact.uid == QStringLiteral("c1"));
	CHECK(contact.firstName == QStringLiteral("Jane"));
	CHECK(contact.lastName == QStringLiteral("Smith"));
	CHECK(contact.company == QStringLiteral("Acme"));
	CHECK(contact.jobTitle == QStringLiteral("Manager"));
	CHECK(contact.phones.size() == 2);
	if (contact.phones.size() == 2) {
		CHECK(contact.phones[0].label == QStringLiteral("Work"));
		CHECK(contact.phones[0].number == QStringLiteral("+1-555-0100"));
		CHECK(contact.phones[1].label == QStringLiteral("Mobile"));
	}
	CHECK(contact.emails.size() == 1);
	CHECK(contact.addresses.size() == 1);
	if (contact.addresses.size() == 1) {
		CHECK(contact.addresses[0].street == QStringLiteral("123 Main St"));
		CHECK(contact.addresses[0].city == QStringLiteral("Springfield"));
		CHECK(contact.addresses[0].postal == QStringLiteral("62701"));
	}
	CHECK(contact.notes == QStringLiteral("First line\nSecond line, with comma; and semicolon"));
	CHECK(contact.birthday == QStringLiteral("1980-01-02"));

	const QList<Contact> again = parseContacts(writeContacts(contacts));
	CHECK(again.size() == 1);
	if (again.size() == 1) {
		CHECK(again[0].firstName == contact.firstName);
		CHECK(again[0].lastName == contact.lastName);
		CHECK(again[0].company == contact.company);
		CHECK(again[0].phones.size() == 2);
		CHECK(again[0].addresses.size() == 1);
		CHECK(again[0].notes == contact.notes);
	}
}

static void testVcard21()
{
	const char *sample = "BEGIN:VCARD\r\n"
		"VERSION:2.1\r\n"
		"N:Doe;John\r\n"
		"FN:John Doe\r\n"
		"TEL;HOME;VOICE:(555) 123-4567\r\n"
		"NOTE;ENCODING=QUOTED-PRINTABLE:Hello=20World=0D=0A\r\n"
		"END:VCARD\r\n";
	const QList<Contact> contacts = parseContacts(QByteArray(sample));
	CHECK(contacts.size() == 1);
	if (contacts.size() == 1) {
		CHECK(contacts[0].firstName == QStringLiteral("John"));
		CHECK(contacts[0].lastName == QStringLiteral("Doe"));
		CHECK(contacts[0].phones.size() == 1);
		if (contacts[0].phones.size() == 1) {
			CHECK(contacts[0].phones[0].label == QStringLiteral("Home"));
			CHECK(contacts[0].phones[0].number == QStringLiteral("(555) 123-4567"));
		}
		CHECK(contacts[0].notes.startsWith(QStringLiteral("Hello World")));
	}

	const QString longNote = QStringLiteral("This is a long note that must be folded across "
		"more than one physical line because vCard limits a line to seventy-five octets.");
	Contact folded;
	folded.uid = QStringLiteral("folded");
	folded.firstName = QStringLiteral("Fold");
	folded.lastName = QStringLiteral("Test");
	folded.notes = longNote;
	const QByteArray written = writeContacts({ folded });
	CHECK(written.contains("\r\n "));
	const QList<Contact> read = parseContacts(written);
	CHECK(read.size() == 1 && read[0].notes == longNote);
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	testVcard3();
	testVcard21();
	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("vCard tests passed\n");
	return 0;
}
