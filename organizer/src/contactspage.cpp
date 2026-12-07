#include "contactspage.h"

#include "dialogs.h"
#include "googlecontacts.h"
#include "platinum.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace organizer {
namespace {

void clearLayout(QLayout *layout)
{
	while (QLayoutItem *item = layout->takeAt(0)) {
		if (QWidget *widget = item->widget()) {
			delete widget;
		}
		if (QLayout *child = item->layout()) {
			clearLayout(child);
			delete child;
		}
		delete item;
	}
}

QLabel *cardLabel(QWidget *parent, const QString &text, bool bold = false, int size = 12)
{
	auto *label = new QLabel(parent);
	label->setTextFormat(Qt::PlainText);
	label->setText(text);
	label->setFont(uiFont(size, bold));
	label->setWordWrap(true);
	label->setTextInteractionFlags(Qt::TextSelectableByMouse);
	return label;
}

} // namespace

ContactsPage::ContactsPage(QList<Contact> *contacts, QList<Contact> *googleContacts,
	GoogleContacts *google, QWidget *parent)
	: QWidget(parent)
	, m_contacts(contacts)
	, m_googleContacts(googleContacts)
	, m_google(google)
{
	auto *layout = new QHBoxLayout(this);
	layout->setContentsMargins(8, 6, 8, 6);
	layout->setSpacing(6);

	auto *left = new QWidget(this);
	auto *leftLayout = new QVBoxLayout(left);
	leftLayout->setContentsMargins(0, 0, 0, 0);
	leftLayout->setSpacing(5);
	auto *bar = new QHBoxLayout;
	auto *newButton = new QToolButton(left);
	newButton->setText(QStringLiteral("New Contact"));
	bar->addWidget(newButton);
	auto *editButton = new QToolButton(left);
	editButton->setText(QStringLiteral("Edit"));
	bar->addWidget(editButton);
	auto *deleteButton = new QToolButton(left);
	deleteButton->setText(QStringLiteral("Delete"));
	bar->addWidget(deleteButton);
	leftLayout->addLayout(bar);
	m_search = new QLineEdit(left);
	m_search->setPlaceholderText(QStringLiteral("Search contacts"));
	m_search->setClearButtonEnabled(true);
	leftLayout->addWidget(m_search);
	m_list = new QListWidget(left);
	m_list->setMinimumWidth(230);
	m_list->setMaximumWidth(300);
	m_list->setAlternatingRowColors(true);
	leftLayout->addWidget(m_list, 1);
	layout->addWidget(left);

	auto *right = new QFrame(this);
	right->setFrameShape(QFrame::StyledPanel);
	auto *rightLayout = new QVBoxLayout(right);
	rightLayout->setContentsMargins(0, 0, 0, 0);
	auto *scroll = new QScrollArea(right);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	auto *card = new QWidget(scroll);
	m_cardLayout = new QVBoxLayout(card);
	m_cardLayout->setContentsMargins(14, 12, 14, 12);
	m_cardLayout->setSpacing(6);
	m_empty = cardLabel(card, QStringLiteral("Select a contact, or make a new one."),
		false, 12);
	m_empty->setAlignment(Qt::AlignCenter);
	m_cardLayout->addWidget(m_empty);
	m_cardLayout->addStretch();
	scroll->setWidget(card);
	rightLayout->addWidget(scroll);
	layout->addWidget(right, 1);

	QObject::connect(newButton, &QToolButton::clicked, this, [this] { newContact(); });
	QObject::connect(editButton, &QToolButton::clicked, this, [this] { editSelected(); });
	QObject::connect(deleteButton, &QToolButton::clicked, this, [this] { deleteSelected(); });
	QObject::connect(m_search, &QLineEdit::textChanged, this,
		[this] { rebuildList(m_selectedUid); });
	QObject::connect(m_list, &QListWidget::currentItemChanged, this,
		[this](QListWidgetItem *, QListWidgetItem *) {
			if (!m_rebuilding) {
				showSelected();
			}
		});
	QObject::connect(m_list, &QListWidget::itemDoubleClicked, this,
		[this](QListWidgetItem *) { editSelected(); });

	refresh();
}

void ContactsPage::refresh()
{
	rebuildList(m_selectedUid);
}

void ContactsPage::rebuildList(const QString &selectedUid)
{
	m_rebuilding = true;
	const QSignalBlocker blocker(m_list);
	m_list->clear();
	const QString filter = m_search->text().trimmed();
	QList<const Contact *> shown;
	auto collect = [&](const QList<Contact> *contacts) {
		if (!contacts) {
			return;
		}
		for (const Contact &contact : *contacts) {
			if (!filter.isEmpty()) {
				const QString haystack = QStringList{ contact.displayName(), contact.company,
					contact.jobTitle, contact.notes }.join(QLatin1Char(' '));
				bool found = haystack.contains(filter, Qt::CaseInsensitive);
				if (!found) {
					for (const ContactPhone &phone : contact.phones) {
						if (phone.number.contains(filter, Qt::CaseInsensitive)) {
							found = true;
							break;
						}
					}
				}
				if (!found) {
					for (const auto &email : contact.emails) {
						if (email.second.contains(filter, Qt::CaseInsensitive)) {
							found = true;
							break;
						}
					}
				}
				if (!found) {
					continue;
				}
			}
			shown.append(&contact);
		}
	};
	collect(m_contacts);
	collect(m_googleContacts);
	std::sort(shown.begin(), shown.end(), [](const Contact *a, const Contact *b) {
		return a->sortName().localeAwareCompare(b->sortName()) < 0;
	});
	int selectRow = -1;
	for (const Contact *contact : shown) {
		auto *item = new QListWidgetItem(contact->sortName());
		QString detail = contact->company;
		if (!contact->jobTitle.isEmpty()) {
			detail = detail.isEmpty() ? contact->jobTitle
						  : detail + QStringLiteral(" · ") + contact->jobTitle;
		}
		if (contact->google) {
			detail = detail.isEmpty() ? QStringLiteral("Google")
						  : detail + QStringLiteral(" · Google");
		}
		if (!detail.isEmpty()) {
			item->setText(item->text() + QLatin1Char('\n') + detail);
		}
		item->setData(Qt::UserRole, contact->uid);
		m_list->addItem(item);
		if (contact->uid == selectedUid) {
			selectRow = m_list->count() - 1;
		}
	}
	m_rebuilding = true;
	if (m_list->count() == 0) {
		m_selectedUid.clear();
		m_rebuilding = false;
		clearCard();
		const QString message = filter.isEmpty()
			? QStringLiteral("No contacts yet.  Choose New Contact.")
			: QStringLiteral("No contact matches “%1”.").arg(filter);
		m_empty = cardLabel(m_cardLayout->parentWidget(), message);
		m_empty->setAlignment(Qt::AlignCenter);
		m_cardLayout->addWidget(m_empty);
		m_cardLayout->addStretch();
		return;
	}
	if (selectRow >= 0) {
		m_list->setCurrentRow(selectRow);
	} else {
		m_list->setCurrentRow(0);
	}
	m_rebuilding = false;
	showSelected();
}

void ContactsPage::showSelected()
{
	QListWidgetItem *item = m_list->currentItem();
	if (!item) {
		m_selectedUid.clear();
		return;
	}
	m_selectedUid = item->data(Qt::UserRole).toString();
	if (Contact *contact = contactByUid(m_selectedUid)) {
		showContact(*contact);
	}
}

void ContactsPage::clearCard()
{
	clearLayout(m_cardLayout);
	m_empty = nullptr;
}

void ContactsPage::showContact(const Contact &contact)
{
	clearCard();
	auto *card = m_cardLayout->parentWidget();

	m_cardLayout->addWidget(cardLabel(card, contact.displayName(), true, 16));
	QString sub;
	if (!contact.jobTitle.isEmpty()) {
		sub = contact.jobTitle;
	}
	if (!contact.company.isEmpty()) {
		sub = sub.isEmpty() ? contact.company : sub + QStringLiteral(", ") + contact.company;
	}
	if (!sub.isEmpty()) {
		m_cardLayout->addWidget(cardLabel(card, sub));
	}
	if (contact.google) {
		auto *badge = cardLabel(card, QStringLiteral("Google Contacts"), true, 10);
		badge->setStyleSheet(QStringLiteral("color: #6b4fb5;"));
		m_cardLayout->addWidget(badge);
	}
	auto *line = new QFrame(card);
	line->setFrameShape(QFrame::HLine);
	line->setFrameShadow(QFrame::Sunken);
	m_cardLayout->addWidget(line);

	for (const ContactPhone &phone : contact.phones) {
		auto *row = new QWidget(card);
		auto *rowLayout = new QHBoxLayout(row);
		rowLayout->setContentsMargins(0, 0, 0, 0);
		auto *label = cardLabel(row, phone.label + QLatin1Char(':'), true, 11);
		label->setFixedWidth(64);
		auto *value = cardLabel(row, phone.number, false, 12);
		value->setTextInteractionFlags(Qt::TextSelectableByMouse);
		rowLayout->addWidget(label);
		rowLayout->addWidget(value, 1);
		m_cardLayout->addWidget(row);
	}
	for (const auto &email : contact.emails) {
		auto *row = new QWidget(card);
		auto *rowLayout = new QHBoxLayout(row);
		rowLayout->setContentsMargins(0, 0, 0, 0);
		auto *label = cardLabel(row, email.first + QLatin1Char(':'), true, 11);
		label->setFixedWidth(64);
		auto *value = cardLabel(row, email.second, false, 12);
		rowLayout->addWidget(label);
		rowLayout->addWidget(value, 1);
		m_cardLayout->addWidget(row);
	}
	for (const ContactAddress &address : contact.addresses) {
		QStringList lines;
		if (!address.street.isEmpty()) {
			lines.append(address.street);
		}
		QString cityLine;
		if (!address.city.isEmpty()) {
			cityLine = address.city;
		}
		if (!address.region.isEmpty()) {
			cityLine += (cityLine.isEmpty() ? QString() : QStringLiteral(", ")) + address.region;
		}
		if (!address.postal.isEmpty()) {
			cityLine += (cityLine.isEmpty() ? QString() : QStringLiteral("  ")) + address.postal;
		}
		if (!cityLine.isEmpty()) {
			lines.append(cityLine);
		}
		if (!address.country.isEmpty()) {
			lines.append(address.country);
		}
		auto *block = new QWidget(card);
		auto *blockLayout = new QVBoxLayout(block);
		blockLayout->setContentsMargins(0, 0, 0, 0);
		blockLayout->setSpacing(0);
		blockLayout->addWidget(cardLabel(block, address.label, true, 11));
		blockLayout->addWidget(cardLabel(block, lines.join(QLatin1Char('\n')), false, 12));
		m_cardLayout->addWidget(block);
	}
	if (!contact.url.isEmpty()) {
		m_cardLayout->addWidget(cardLabel(card, contact.url, false, 12));
	}
	if (!contact.birthday.isEmpty()) {
		m_cardLayout->addWidget(cardLabel(card, QStringLiteral("Birthday: %1").arg(contact.birthday)));
	}
	if (!contact.notes.isEmpty()) {
		auto *line2 = new QFrame(card);
		line2->setFrameShape(QFrame::HLine);
		line2->setFrameShadow(QFrame::Sunken);
		m_cardLayout->addWidget(line2);
		m_cardLayout->addWidget(cardLabel(card, contact.notes, false, 11));
	}
	m_cardLayout->addStretch();
}

Contact *ContactsPage::contactByUid(const QString &uid)
{
	for (Contact &contact : *m_contacts) {
		if (contact.uid == uid) {
			return &contact;
		}
	}
	if (m_googleContacts) {
		for (Contact &contact : *m_googleContacts) {
			if (contact.uid == uid) {
				return &contact;
			}
		}
	}
	return nullptr;
}

void ContactsPage::setBusy(bool busy)
{
	m_busy = busy;
	setEnabled(!busy);
}

void ContactsPage::showError(const QString &title, const QString &message)
{
	QMessageBox box(QMessageBox::Warning, title, message, QMessageBox::Ok, this);
	box.setTextInteractionFlags(Qt::TextSelectableByMouse);
	box.exec();
}

void ContactsPage::newContact()
{
	if (m_busy) {
		return;
	}
	QList<ContactOption> options = {
		{ QStringLiteral("local"), QStringLiteral("My Contacts"), false }
	};
	const bool google = m_google && m_google->hasAccount();
	if (google) {
		QString name = m_google->accountLabel();
		if (name.isEmpty()) {
			name = QStringLiteral("Google Contacts");
		}
		options.append({ QStringLiteral("google"), QStringLiteral("Google — %1").arg(name), true });
	}
	const ContactEditResult result = ContactDialog::edit(Contact(), options, this);
	if (!result.accepted) {
		return;
	}
	if (result.google) {
		if (!m_google) {
			return;
		}
		setBusy(true);
		QPointer<ContactsPage> self(this);
		m_google->createContact(result.contact,
			[self](bool ok, Contact created, const QString &error) {
				if (!self) {
					return;
				}
				self->setBusy(false);
				if (!ok) {
					self->showError(QStringLiteral("Google Contacts"), error);
					return;
				}
				self->rebuildList(created.uid);
			});
		return;
	}
	m_contacts->append(result.contact);
	if (changed) {
		changed();
	}
	rebuildList(result.contact.uid);
}

void ContactsPage::editSelected()
{
	if (m_busy || m_selectedUid.isEmpty()) {
		return;
	}
	Contact *contact = contactByUid(m_selectedUid);
	if (!contact) {
		return;
	}
	if (contact->google) {
		if (!m_google) {
			return;
		}
		const QList<ContactOption> options = {
			{ QStringLiteral("google"), QStringLiteral("Google Contacts"), true }
		};
		const ContactEditResult result = ContactDialog::edit(*contact, options, this);
		if (!result.accepted) {
			return;
		}
		setBusy(true);
		QPointer<ContactsPage> self(this);
		m_google->updateContact(result.contact,
			[self](bool ok, Contact updated, const QString &error) {
				if (!self) {
					return;
				}
				self->setBusy(false);
				if (!ok) {
					self->showError(QStringLiteral("Google Contacts"), error);
					return;
				}
				self->rebuildList(updated.uid);
			});
		return;
	}
	const QList<ContactOption> options = {
		{ QStringLiteral("local"), QStringLiteral("My Contacts"), false }
	};
	const ContactEditResult result = ContactDialog::edit(*contact, options, this);
	if (!result.accepted) {
		return;
	}
	*contact = result.contact;
	if (changed) {
		changed();
	}
	rebuildList(result.contact.uid);
}

void ContactsPage::deleteSelected()
{
	if (m_busy || m_selectedUid.isEmpty()) {
		return;
	}
	Contact *contact = contactByUid(m_selectedUid);
	if (!contact) {
		return;
	}
	const QString question = contact->google
		? QStringLiteral("Delete “%1” from Google Contacts?").arg(contact->displayName())
		: QStringLiteral("Delete “%1”?").arg(contact->displayName());
	if (QMessageBox::question(this, QStringLiteral("Delete Contact"), question,
			QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
		return;
	}
	if (contact->google) {
		if (!m_google) {
			return;
		}
		const Contact copy = *contact;
		setBusy(true);
		QPointer<ContactsPage> self(this);
		m_google->deleteContact(copy, [self](bool ok, const QString &error) {
			if (!self) {
				return;
			}
			self->setBusy(false);
			if (!ok) {
				self->showError(QStringLiteral("Google Contacts"), error);
				return;
			}
			self->m_selectedUid.clear();
			self->refresh();
		});
		return;
	}
	for (int i = 0; i < m_contacts->size(); i++) {
		if (m_contacts->at(i).uid == m_selectedUid) {
			m_contacts->removeAt(i);
			break;
		}
	}
	m_selectedUid.clear();
	if (changed) {
		changed();
	}
	refresh();
}

} // namespace organizer
