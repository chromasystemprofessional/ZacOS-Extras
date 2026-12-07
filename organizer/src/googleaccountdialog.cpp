#include "googleaccountdialog.h"

#include "googlecontacts.h"
#include "platinum.h"

#include <QApplication>
#include <QDesktopServices>
#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

namespace organizer {

GoogleAccountDialog::GoogleAccountDialog(GoogleCalendar *google, GoogleContacts *googleContacts,
	QWidget *parent)
	: QDialog(parent)
	, m_google(google)
	, m_googleContacts(googleContacts)
{
	setWindowTitle(QStringLiteral("Google Account"));
	setMinimumSize(700, 600);
	auto *layout = new QVBoxLayout(this);

	auto *heading = new QLabel(QStringLiteral("Connect a Google account"), this);
	heading->setFont(uiFont(14, true));
	layout->addWidget(heading);

	m_builtInLabel = new QLabel(QStringLiteral("Using zacOrganizer's Google client, so there "
		"is no client ID or secret to enter."), this);
	m_builtInLabel->setWordWrap(true);
	layout->addWidget(m_builtInLabel);
	m_advanced = new QPushButton(QStringLiteral("Use my own OAuth client"), this);
	QObject::connect(m_advanced, &QPushButton::clicked, this, [this] {
		m_clientId->clear();
		m_clientSecret->clear();
		setBuiltInMode(false);
	});
	layout->addWidget(m_advanced);

	m_clientBox = new QGroupBox(QStringLiteral("Paste your Google Cloud OAuth client here"), this);
	auto *form = new QFormLayout(m_clientBox);
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	m_clientId = new QLineEdit(m_clientBox);
	m_clientId->setPlaceholderText(QStringLiteral("1234567890-abc.apps.googleusercontent.com"));
	m_clientSecret = new QLineEdit(m_clientBox);
	m_clientSecret->setPlaceholderText(QStringLiteral("GOCSPX-…"));
	m_clientSecret->setEchoMode(QLineEdit::Password);
	form->addRow(QStringLiteral("Client ID:"), m_clientId);
	form->addRow(QStringLiteral("Client secret:"), m_clientSecret);
	auto *showSecret = new QCheckBox(QStringLiteral("Show client secret"), m_clientBox);
	QObject::connect(showSecret, &QCheckBox::toggled, this, [this](bool on) {
		m_clientSecret->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
	});
	form->addRow(QString(), showSecret);
	layout->addWidget(m_clientBox);

	m_helper = new QLabel(QStringLiteral("Copy both values from Google Cloud Console → "
		"Credentials → OAuth 2.0 Client IDs → your Desktop app.  The client ID ends in "
		"“apps.googleusercontent.com”; the secret starts with “GOCSPX-”."), this);
	m_helper->setTextFormat(Qt::PlainText);
	m_helper->setWordWrap(true);
	m_helper->setFont(uiFont(10));
	layout->addWidget(m_helper);

	auto *signRow = new QHBoxLayout;
	m_signIn = new QPushButton(QStringLiteral("Sign in with Google…"), this);
	QObject::connect(m_signIn, &QPushButton::clicked, this, [this] { signIn(); });
	signRow->addWidget(m_signIn);
	m_load = new QPushButton(QStringLiteral("Load Calendars"), this);
	QObject::connect(m_load, &QPushButton::clicked, this, [this] { fetchCalendars(); });
	signRow->addWidget(m_load);
	m_console = new QPushButton(QStringLiteral("Open Google Cloud"), this);
	QObject::connect(m_console, &QPushButton::clicked, this, [] {
		QDesktopServices::openUrl(QUrl(QStringLiteral(
			"https://console.cloud.google.com/apis/credentials")));
	});
	signRow->addWidget(m_console);
	signRow->addStretch();
	layout->addLayout(signRow);

	m_status = new QLabel(this);
	m_status->setWordWrap(true);
	layout->addWidget(m_status);

	layout->addWidget(new QLabel(QStringLiteral("Calendars to sync (two-way):"), this));
	m_calendars = new QListWidget(this);
	m_calendars->setAlternatingRowColors(true);
	layout->addWidget(m_calendars, 1);

	m_autoSync = new QCheckBox(QStringLiteral("Sync automatically every 15 minutes"), this);
	m_autoSync->setChecked(m_google->autoSync());
	QObject::connect(m_autoSync, &QCheckBox::toggled, this,
		[this](bool on) { m_google->setAutoSync(on); });
	layout->addWidget(m_autoSync);

	m_contactsSync = new QCheckBox(QStringLiteral("Sync contacts with Google"), this);
	m_contactsSync->setChecked(!m_googleContacts || m_googleContacts->autoSync());
	m_google->setContactsScope(m_contactsSync->isChecked());
	QObject::connect(m_contactsSync, &QCheckBox::toggled, this, [this](bool on) {
		m_google->setContactsScope(on);
		if (m_googleContacts) {
			m_googleContacts->setAutoSync(on);
		}
		updateContactsStatus();
	});
	layout->addWidget(m_contactsSync);
	m_contactsStatus = new QLabel(this);
	m_contactsStatus->setWordWrap(true);
	m_contactsStatus->setFont(uiFont(10));
	layout->addWidget(m_contactsStatus);

	m_firstTime = new QLabel(QStringLiteral("First time: enable Google Calendar API and "
		"People API, set the OAuth consent screen to External and add your Gmail as a test "
		"user, then create an OAuth client of type Desktop app."), this);
	m_firstTime->setTextFormat(Qt::PlainText);
	m_firstTime->setWordWrap(true);
	m_firstTime->setFont(uiFont(10));
	layout->addWidget(m_firstTime);

	auto *buttons = new QHBoxLayout;
	m_remove = new QPushButton(QStringLiteral("Remove Account"), this);
	QObject::connect(m_remove, &QPushButton::clicked, this, [this] { removeAccount(); });
	buttons->addWidget(m_remove);
	buttons->addStretch();
	auto *close = new QPushButton(QStringLiteral("Close"), this);
	close->setAutoDefault(false);
	QObject::connect(close, &QPushButton::clicked, this, &QDialog::reject);
	buttons->addWidget(close);
	m_sync = new QPushButton(QStringLiteral("Sync Now"), this);
	QObject::connect(m_sync, &QPushButton::clicked, this, [this] { syncNow(); });
	buttons->addWidget(m_sync);
	m_save = new QPushButton(QStringLiteral("Save and Sync"), this);
	m_save->setDefault(true);
	QObject::connect(m_save, &QPushButton::clicked, this, [this] { saveSelection(); });
	buttons->addWidget(m_save);
	layout->addLayout(buttons);

	fillFields();
	setBuiltInMode(m_google->usingBuiltInClient());
	populateCalendars();
	updateContactsStatus();
	if (m_google->hasAccount()) {
		fetchCalendars();
	} else if (m_google->hasBuiltInClient()) {
		setStatus(QStringLiteral("Using zacOrganizer's Google client.  Sign in to connect."));
	} else {
		setStatus(QStringLiteral("No Google account connected yet."));
	}
}

void GoogleAccountDialog::reject()
{
	m_google->cancelSignIn();
	QDialog::reject();
}

void GoogleAccountDialog::setBuiltInMode(bool builtIn)
{
	m_usingBuiltIn = builtIn && m_google->hasBuiltInClient();
	m_clientBox->setVisible(!m_usingBuiltIn);
	m_helper->setVisible(!m_usingBuiltIn);
	m_firstTime->setVisible(!m_usingBuiltIn);
	m_console->setVisible(!m_usingBuiltIn);
	m_builtInLabel->setVisible(m_usingBuiltIn);
	m_advanced->setVisible(m_usingBuiltIn);
}

void GoogleAccountDialog::fillFields()
{
	m_clientId->setText(m_google->clientId());
	m_clientSecret->setText(m_google->clientSecret());
	m_remove->setEnabled(m_google->hasAccount()
		|| (m_googleContacts && m_googleContacts->hasAccount()));
}

void GoogleAccountDialog::setStatus(const QString &text)
{
	m_status->setText(text);
}

void GoogleAccountDialog::setBusy(bool busy)
{
	m_busy = busy;
	m_clientId->setEnabled(!busy);
	m_clientSecret->setEnabled(!busy);
	m_signIn->setEnabled(!busy);
	m_load->setEnabled(!busy);
	m_save->setEnabled(!busy);
	m_sync->setEnabled(!busy);
	m_remove->setEnabled(!busy && (m_google->hasAccount()
		|| (m_googleContacts && m_googleContacts->hasAccount())));
	m_calendars->setEnabled(!busy);
	m_contactsSync->setEnabled(!busy);
}

void GoogleAccountDialog::populateCalendars()
{
	m_calendars->clear();
	for (const GoogleCalendarInfo &info : m_google->calendars()) {
		QString text = info.summary;
		if (info.primary) {
			text += QStringLiteral("  (primary)");
		}
		if (!info.writable()) {
			text += QStringLiteral("  — read-only");
		}
		auto *item = new QListWidgetItem(text, m_calendars);
		item->setData(Qt::UserRole, info.id);
		if (info.writable()) {
			item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
			item->setCheckState(info.selected ? Qt::Checked : Qt::Unchecked);
		} else {
			item->setFlags(Qt::NoItemFlags);
			item->setForeground(palette().color(QPalette::Disabled, QPalette::WindowText));
		}
	}
	if (m_google->calendars().isEmpty()) {
		auto *item = new QListWidgetItem(
			QStringLiteral("No calendars loaded yet.  Sign in, then fetch them again."),
			m_calendars);
		item->setFlags(Qt::NoItemFlags);
	}
}

void GoogleAccountDialog::signIn()
{
	if (m_busy) {
		return;
	}
	if (!m_usingBuiltIn) {
		const QString clientId = m_clientId->text().trimmed();
		const QString clientSecret = m_clientSecret->text().trimmed();
		if (clientId.isEmpty() || clientSecret.isEmpty()) {
			QApplication::beep();
			m_clientId->setFocus();
			setStatus(QStringLiteral("Enter both the client ID and client secret from Google Cloud."));
			return;
		}
		m_google->setCredentials(clientId, clientSecret);
	}
	m_google->setContactsScope(m_contactsSync->isChecked());
	setBusy(true);
	setStatus(QStringLiteral("Complete the Google sign-in in your browser…"));
	QPointer<GoogleAccountDialog> self(this);
	m_google->beginSignIn([self](bool ok, const QString &error) {
		if (!self) {
			return;
		}
		self->setBusy(false);
		if (!ok) {
			self->setStatus(error);
			QMessageBox box(QMessageBox::Warning, QStringLiteral("Google Sign-in"), error,
				QMessageBox::Ok, self);
			box.setTextInteractionFlags(Qt::TextSelectableByMouse);
			box.exec();
			return;
		}
		self->m_google->saveConfig();
		self->m_syncContactsAfterCalendars = self->m_contactsSync->isChecked();
		self->setStatus(QStringLiteral("Signed in.  Loading the calendar list…"));
		self->fetchCalendars();
	});
}

void GoogleAccountDialog::fetchCalendars()
{
	if (m_busy) {
		return;
	}
	if (!m_usingBuiltIn) {
		m_google->setCredentials(m_clientId->text().trimmed(), m_clientSecret->text().trimmed());
	}
	setBusy(true);
	setStatus(QStringLiteral("Loading calendars from Google…"));
	QPointer<GoogleAccountDialog> self(this);
	m_google->fetchCalendars([self](bool ok, const QString &error) {
		if (!self) {
			return;
		}
		self->setBusy(false);
		if (!ok) {
			self->setStatus(error);
			return;
		}
		self->populateCalendars();
		self->updateContactsStatus();
		const int count = self->m_google->calendars().size();
		self->setStatus(QStringLiteral("Loaded %1 calendar%2.  Tick the ones to keep in sync.")
			.arg(count).arg(count == 1 ? QString() : QStringLiteral("s")));
		if (self->m_syncContactsAfterCalendars) {
			self->m_syncContactsAfterCalendars = false;
			self->syncContacts();
		}
	});
}

bool GoogleAccountDialog::applySelection()
{
	QStringList selected;
	for (int row = 0; row < m_calendars->count(); row++) {
		QListWidgetItem *item = m_calendars->item(row);
		const QString id = item->data(Qt::UserRole).toString();
		if (!id.isEmpty() && item->checkState() == Qt::Checked) {
			selected.append(id);
		}
	}
	if (selected.isEmpty()) {
		QApplication::beep();
		setStatus(QStringLiteral("Tick at least one writable calendar."));
		return false;
	}
	if (!m_usingBuiltIn) {
		m_google->setCredentials(m_clientId->text().trimmed(), m_clientSecret->text().trimmed());
	}
	m_google->setCalendarSelection(selected);
	return true;
}

void GoogleAccountDialog::saveSelection()
{
	if (m_busy) {
		return;
	}
	if (!applySelection()) {
		return;
	}
	syncNow();
}

void GoogleAccountDialog::syncNow()
{
	if (m_busy) {
		return;
	}
	if (!applySelection()) {
		return;
	}
	setBusy(true);
	setStatus(QStringLiteral("Syncing with Google…"));
	QPointer<GoogleAccountDialog> self(this);
	m_google->syncNow([self](bool ok, const QString &error) {
		if (!self) {
			return;
		}
		self->setBusy(false);
		if (!ok) {
			self->setStatus(error);
			QMessageBox::warning(self, QStringLiteral("Google Calendar"), error);
			return;
		}
		const int count = self->m_google->events().size();
		self->setStatus(QStringLiteral("Synced %1 event%2 at %3.")
			.arg(count).arg(count == 1 ? QString() : QStringLiteral("s"))
			.arg(self->m_google->lastSync().toString(QStringLiteral("h:mm AP"))));
		if (self->m_contactsSync->isChecked() && self->m_googleContacts) {
			self->syncContacts();
		}
	});
}

void GoogleAccountDialog::syncContacts()
{
	if (!m_googleContacts || !m_contactsSync->isChecked()) {
		updateContactsStatus();
		return;
	}
	if (m_busy) {
		return;
	}
	m_googleContacts->load();
	m_googleContacts->setAutoSync(true);
	setBusy(true);
	setStatus(QStringLiteral("Syncing contacts with Google…"));
	QPointer<GoogleAccountDialog> self(this);
	m_googleContacts->syncNow([self](bool ok, const QString &error) {
		if (!self) {
			return;
		}
		self->setBusy(false);
		self->updateContactsStatus();
		if (!ok) {
			self->setStatus(QStringLiteral("Google Contacts: %1").arg(error));
			QMessageBox::warning(self, QStringLiteral("Google Contacts"), error);
			return;
		}
		const int count = self->m_googleContacts->contacts().size();
		self->setStatus(QStringLiteral("Synced %1 contact%2 at %3.")
			.arg(count).arg(count == 1 ? QString() : QStringLiteral("s"))
			.arg(self->m_googleContacts->lastSync().toString(QStringLiteral("h:mm AP"))));
	});
}

void GoogleAccountDialog::updateContactsStatus()
{
	if (!m_contactsStatus) {
		return;
	}
	if (!m_contactsSync->isChecked()) {
		m_contactsStatus->setText(QStringLiteral("Contacts: not syncing."));
		return;
	}
	if (!m_googleContacts || !m_googleContacts->hasAccount()) {
		m_contactsStatus->setText(m_google->hasAccount()
			? QStringLiteral("Contacts: not synced yet.  Choose Sync Now to bring them over.")
			: QStringLiteral("Contacts: not connected.  Sign in, then sync to bring them over."));
		return;
	}
	const int count = m_googleContacts->contacts().size();
	QString text = QStringLiteral("Contacts: %1 contact%2").arg(count)
		.arg(count == 1 ? QString() : QStringLiteral("s"));
	if (m_googleContacts->lastSync().isValid()) {
		text += QStringLiteral(" · synced %1")
			.arg(m_googleContacts->lastSync().toString(QStringLiteral("h:mm AP")));
	} else {
		text += QStringLiteral(" · not synced");
	}
	if (!m_googleContacts->lastError().isEmpty()) {
		text += QStringLiteral(" · %1").arg(m_googleContacts->lastError());
	}
	m_contactsStatus->setText(text);
}

void GoogleAccountDialog::removeAccount()
{
	if (m_busy) {
		return;
	}
	if (QMessageBox::question(this, QStringLiteral("Remove Google Account"),
			QStringLiteral("Remove the Google account and its cached events and contacts?  "
				"The Google calendar and contacts themselves are not changed."),
			QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
		return;
	}
	m_google->removeAccount();
	if (m_googleContacts) {
		m_googleContacts->removeAccount();
	}
	fillFields();
	setBuiltInMode(m_google->usingBuiltInClient());
	populateCalendars();
	updateContactsStatus();
	m_remove->setEnabled(false);
	setStatus(QStringLiteral("Google account removed."));
}

} // namespace organizer
