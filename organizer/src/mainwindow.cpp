#include "mainwindow.h"

#include "calendarpage.h"
#include "contactspage.h"
#include "dialogs.h"
#include "googleaccountdialog.h"
#include "notes_page.h"
#include "platinum.h"
#include "taskspage.h"
#include "usbphone.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QDate>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSet>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace organizer {
namespace {

enum class TextOp {
	Undo,
	Redo,
	Cut,
	Copy,
	Paste,
	SelectAll,
};

void applyTextOp(QWidget *widget, TextOp op)
{
	if (auto *line = qobject_cast<QLineEdit *>(widget)) {
		switch (op) {
		case TextOp::Undo: line->undo(); break;
		case TextOp::Redo: line->redo(); break;
		case TextOp::Cut: line->cut(); break;
		case TextOp::Copy: line->copy(); break;
		case TextOp::Paste: line->paste(); break;
		case TextOp::SelectAll: line->selectAll(); break;
		}
		return;
	}
	if (auto *plain = qobject_cast<QPlainTextEdit *>(widget)) {
		switch (op) {
		case TextOp::Undo: plain->undo(); break;
		case TextOp::Redo: plain->redo(); break;
		case TextOp::Cut: plain->cut(); break;
		case TextOp::Copy: plain->copy(); break;
		case TextOp::Paste: plain->paste(); break;
		case TextOp::SelectAll: plain->selectAll(); break;
		}
		return;
	}
	if (auto *text = qobject_cast<QTextEdit *>(widget)) {
		switch (op) {
		case TextOp::Undo: text->undo(); break;
		case TextOp::Redo: text->redo(); break;
		case TextOp::Cut: text->cut(); break;
		case TextOp::Copy: text->copy(); break;
		case TextOp::Paste: text->paste(); break;
		case TextOp::SelectAll: text->selectAll(); break;
		}
	}
}

QString moduleName(int module)
{
	switch (module) {
	case 0: return QStringLiteral("Calendar");
	case 1: return QStringLiteral("Contacts");
	case 2: return QStringLiteral("Tasks");
	case 3: return QStringLiteral("Notes");
	}
	return QStringLiteral("Calendar");
}

QString settingsPath()
{
	const QString dir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
		+ QStringLiteral("/zacos9");
	QDir().mkpath(dir);
	return dir + QStringLiteral("/organizer.conf");
}

QAction *menuAction(QMenu *menu, const QString &text, const QKeySequence &shortcut,
	QObject *receiver, const std::function<void()> &run)
{
	QAction *action = menu->addAction(text);
	if (!shortcut.isEmpty()) {
		action->setShortcut(shortcut);
	}
	QObject::connect(action, &QAction::triggered, receiver, run);
	return action;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
	: QMainWindow(parent)
	, m_phone(m_store.directory())
	, m_google(m_store.directory())
	, m_googleContacts(m_store.directory())
{
	setWindowTitle(QStringLiteral("zacOrganizer"));
	setWindowIcon(QIcon::fromTheme(QStringLiteral("zacos9-organizer"), applicationIcon()));
	setMinimumSize(860, 560);
	resize(980, 650);

	QString loadError;
	m_store.load(&loadError);
	m_google.load();
	m_googleContacts.load();

	buildMenus();
	buildModuleBar();
	buildPages();

	m_googleStatus = new QLabel(this);
	m_googleStatus->setFont(uiFont(10));
	m_phoneStatus = new QLabel(this);
	m_phoneStatus->setFont(uiFont(10));
	statusBar()->setSizeGripEnabled(false);
	statusBar()->addPermanentWidget(m_googleStatus);
	statusBar()->addPermanentWidget(m_phoneStatus);
	statusBar()->showMessage(QStringLiteral("Ready"), 1500);

	loadSettings();

	m_phone.start([this] { phoneChanged(); });
	m_store.phoneEvents = m_phone.events();

	m_googleTimer = new QTimer(this);
	m_googleTimer->setInterval(15 * 60 * 1000);
	QObject::connect(m_googleTimer, &QTimer::timeout, this, [this] {
		syncGoogle(true);
		syncGoogleContacts(true);
	});
	if ((m_google.hasAccount() && m_google.autoSync())
			|| (m_googleContacts.hasAccount() && m_googleContacts.autoSync())) {
		m_googleTimer->start();
		QTimer::singleShot(3000, this, [this] {
			syncGoogle(true);
			syncGoogleContacts(true);
		});
	}
	refreshAll();

	QTimer::singleShot(0, this, [this] {
		showLoadWarnings();
		maybeShowPhoneAlert();
	});
}

MainWindow::~MainWindow() = default;

void MainWindow::buildMenus()
{
	QMenu *file = menuBar()->addMenu(QStringLiteral("&File"));
	menuAction(file, QStringLiteral("New Event"), QKeySequence(QStringLiteral("Ctrl+N")), this,
		[this] {
			newEvent(QDateTime(m_calendar->date(), QTime(9, 0)), false);
		});
	menuAction(file, QStringLiteral("New Contact"), QKeySequence(QStringLiteral("Ctrl+Shift+C")),
		this, [this] { setModule(1); newContact(); });
	menuAction(file, QStringLiteral("New Task"), QKeySequence(QStringLiteral("Ctrl+T")), this,
		[this] { setModule(2); newTask(m_calendar->date()); });
	menuAction(file, QStringLiteral("New Note"), QKeySequence(QStringLiteral("Ctrl+Shift+N")),
		this, [this] { newNote(); });
	file->addSeparator();
	menuAction(file, QStringLiteral("Import Calendar…"), QKeySequence(QStringLiteral("Ctrl+O")),
		this, [this] { importCalendar(); });
	menuAction(file, QStringLiteral("Export Calendar…"),
		QKeySequence(QStringLiteral("Ctrl+Shift+S")), this, [this] { exportCalendar(); });
	file->addSeparator();
	menuAction(file, QStringLiteral("Close"), QKeySequence(QStringLiteral("Ctrl+W")), this,
		[this] { close(); });
	menuAction(file, QStringLiteral("Quit"), QKeySequence(QStringLiteral("Ctrl+Q")), this,
		[this] { close(); });

	QMenu *edit = menuBar()->addMenu(QStringLiteral("&Edit"));
	auto addText = [this, edit](const QString &text, const QKeySequence &shortcut, TextOp op) {
		menuAction(edit, text, shortcut, this, [op] {
			applyTextOp(QApplication::focusWidget(), op);
		});
	};
	addText(QStringLiteral("Undo"), QKeySequence::Undo, TextOp::Undo);
	addText(QStringLiteral("Redo"), QKeySequence::Redo, TextOp::Redo);
	edit->addSeparator();
	addText(QStringLiteral("Cut"), QKeySequence::Cut, TextOp::Cut);
	addText(QStringLiteral("Copy"), QKeySequence::Copy, TextOp::Copy);
	addText(QStringLiteral("Paste"), QKeySequence::Paste, TextOp::Paste);
	addText(QStringLiteral("Select All"), QKeySequence::SelectAll, TextOp::SelectAll);

	QMenu *view = menuBar()->addMenu(QStringLiteral("&View"));
	m_moduleActions = new QActionGroup(this);
	m_moduleActions->setExclusive(true);
	for (int i = 0; i < 4; i++) {
		QAction *action = view->addAction(moduleName(i));
		action->setCheckable(true);
		action->setShortcut(QKeySequence(QStringLiteral("Ctrl+%1").arg(i + 1)));
		m_moduleActions->addAction(action);
		if (i == 0) {
			action->setChecked(true);
		}
		QObject::connect(action, &QAction::triggered, this, [this, i] { setModule(i); });
	}
	view->addSeparator();
	QMenu *calendar = view->addMenu(QStringLiteral("Calendar"));
	m_viewActions = new QActionGroup(this);
	m_viewActions->setExclusive(true);
	for (int i = 0; i < 3; i++) {
		const QString name = i == 0 ? QStringLiteral("Day")
			: i == 1 ? QStringLiteral("Week") : QStringLiteral("Month");
		QAction *action = calendar->addAction(name);
		action->setCheckable(true);
		action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+%1").arg(i + 1)));
		m_viewActions->addAction(action);
		if (i == 2) {
			action->setChecked(true);
		}
		QObject::connect(action, &QAction::triggered, this, [this, i] {
			setModule(0);
			setCalendarMode(i);
		});
	}
	calendar->addSeparator();
	menuAction(calendar, QStringLiteral("Go to Today"), QKeySequence(QStringLiteral("Ctrl+Home")),
		this, [this] {
			setModule(0);
			m_calendar->setDate(QDate::currentDate());
		});

	QMenu *accounts = menuBar()->addMenu(QStringLiteral("&Calendars"));
	menuAction(accounts, QStringLiteral("Google Account…"), QKeySequence(), this,
		[this] { googleAccount(); });
	menuAction(accounts, QStringLiteral("Sync Google Calendar Now"), QKeySequence(QStringLiteral("F6")),
		this, [this] { syncGoogle(false); });

	QMenu *contacts = menuBar()->addMenu(QStringLiteral("&Contacts"));
	menuAction(contacts, QStringLiteral("Sync Google Contacts Now"),
		QKeySequence(QStringLiteral("F7")), this, [this] { syncGoogleContacts(false); });
	menuAction(contacts, QStringLiteral("Google Account…"), QKeySequence(), this,
		[this] { googleAccount(); });

	QMenu *phone = menuBar()->addMenu(QStringLiteral("&Phone"));
	menuAction(phone, QStringLiteral("Sync Calendar Now"), QKeySequence(QStringLiteral("F5")),
		this, [this] { syncPhone(); });
	menuAction(phone, QStringLiteral("Import Calendar from USB Phone…"), QKeySequence(), this,
		[this] { importFromUsbPhone(); });
	menuAction(phone, QStringLiteral("Phone Calendar Info…"), QKeySequence(), this,
		[this] { showPhoneInfo(); });
	menuAction(phone, QStringLiteral("Open Phone Share Folder"), QKeySequence(), this,
		[this] { openShareFolder(); });

	QMenu *help = menuBar()->addMenu(QStringLiteral("&Help"));
	menuAction(help, QStringLiteral("About zacOrganizer"), QKeySequence(), this,
		[this] { showAbout(); });
}

void MainWindow::buildModuleBar()
{
	auto *bar = new QWidget(this);
	auto *layout = new QHBoxLayout(bar);
	layout->setContentsMargins(7, 5, 7, 5);
	layout->setSpacing(4);

	m_moduleButtons = new QButtonGroup(this);
	m_moduleButtons->setExclusive(true);
	for (int i = 0; i < 4; i++) {
		auto *button = new QToolButton(bar);
		button->setText(moduleName(i));
		button->setIcon(moduleIcon(Module(i)));
		button->setIconSize(QSize(32, 32));
		button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
		button->setCheckable(true);
		button->setAutoRaise(false);
		button->setMinimumSize(82, 58);
		layout->addWidget(button);
		m_moduleButtons->addButton(button, i);
		if (i == 0) {
			button->setChecked(true);
		}
	}
	auto *separator = new QFrame(bar);
	separator->setFrameShape(QFrame::VLine);
	separator->setFrameShadow(QFrame::Sunken);
	layout->addWidget(separator);
	layout->addStretch();

	QObject::connect(m_moduleButtons, &QButtonGroup::idClicked, this,
		[this](int id) { setModule(id); });

	auto *central = new QWidget(this);
	auto *centralLayout = new QVBoxLayout(central);
	centralLayout->setContentsMargins(0, 0, 0, 0);
	centralLayout->setSpacing(0);
	centralLayout->addWidget(bar);
	m_pages = new QStackedWidget(central);
	centralLayout->addWidget(m_pages, 1);
	setCentralWidget(central);
}

void MainWindow::buildPages()
{
	m_calendar = new CalendarPage(m_pages);
	m_contacts = new ContactsPage(&m_store.contacts, &m_googleContacts.contacts(),
		&m_googleContacts, m_pages);
	m_tasks = new TasksPage(&m_store.tasks, m_pages);
	m_notes = new NotesPage(&m_store.notes, m_pages);

	m_pages->addWidget(m_calendar);
	m_pages->addWidget(m_contacts);
	m_pages->addWidget(m_tasks);
	m_pages->addWidget(m_notes);

	m_calendar->eventActivated = [this](const Event &event) { editEvent(event); };
	m_calendar->createRequested = [this](const QDateTime &when, bool allDay) {
		newEvent(when, allDay);
	};
	m_calendar->newTaskRequested = [this] { newTask(m_calendar->date()); };
	m_calendar->taskChanged = [this](Task &task) {
		for (Task &stored : m_store.tasks) {
			if (stored.uid == task.uid) {
				stored = task;
				break;
			}
		}
		saveTasks();
		m_tasks->refresh();
	};
	m_calendar->editTaskRequested = [this](const Task &task) { m_tasks->editTask(task); };
	m_calendar->modeChanged = [this](CalendarView::Mode mode) {
		if (!m_viewActions) {
			return;
		}
		const QSignalBlocker blocker(m_viewActions);
		const QList<QAction *> actions = m_viewActions->actions();
		if (int(mode) < actions.size()) {
			actions.at(int(mode))->setChecked(true);
		}
	};
	m_contacts->changed = [this] { saveContacts(); };
	m_tasks->changed = [this] {
		saveTasks();
		m_calendar->setTasks(m_store.tasks);
	};
	m_notes->changed = [this] { saveNotes(); };
}

void MainWindow::loadSettings()
{
	QSettings settings(settingsPath(), QSettings::IniFormat);
	const QByteArray geometry = settings.value(QStringLiteral("geometry")).toByteArray();
	if (!geometry.isEmpty()) {
		restoreGeometry(geometry);
	}
	setModule(settings.value(QStringLiteral("module"), 0).toInt());
	setCalendarMode(settings.value(QStringLiteral("calendar-mode"), 2).toInt());
	const QDate date = QDate::fromString(settings.value(QStringLiteral("calendar-date")).toString(),
		Qt::ISODate);
	if (date.isValid()) {
		m_calendar->setDate(date);
	}
}

void MainWindow::saveSettings()
{
	QSettings settings(settingsPath(), QSettings::IniFormat);
	settings.setValue(QStringLiteral("geometry"), saveGeometry());
	settings.setValue(QStringLiteral("module"), m_module);
	settings.setValue(QStringLiteral("calendar-mode"), int(m_calendar->mode()));
	settings.setValue(QStringLiteral("calendar-date"),
		m_calendar->date().toString(Qt::ISODate));
	settings.sync();
}

void MainWindow::setModule(int module)
{
	module = qBound(0, module, 3);
	if (module == m_module && m_pages->currentIndex() == module) {
		setWindowTitle(moduleName(module));
		return;
	}
	if (m_module == 3 && module != 3 && m_notes) {
		m_notes->flush();
	}
	m_module = module;
	m_pages->setCurrentIndex(module);
	if (m_moduleButtons) {
		const QSignalBlocker blocker(m_moduleButtons);
		if (QAbstractButton *button = m_moduleButtons->button(module)) {
			button->setChecked(true);
		}
	}
	if (m_moduleActions) {
		const QSignalBlocker blocker(m_moduleActions);
		const QList<QAction *> actions = m_moduleActions->actions();
		if (module >= 0 && module < actions.size()) {
			actions.at(module)->setChecked(true);
		}
	}
	setWindowTitle(moduleName(module));
}

void MainWindow::setCalendarMode(int mode)
{
	mode = qBound(0, mode, 2);
	m_calendar->setMode(CalendarView::Mode(mode));
	if (m_viewActions) {
		const QSignalBlocker blocker(m_viewActions);
		const QList<QAction *> actions = m_viewActions->actions();
		if (mode < actions.size()) {
			actions.at(mode)->setChecked(true);
		}
	}
}

void MainWindow::refreshAll()
{
	refreshCalendar();
	m_tasks->refresh();
	m_contacts->refresh();
	m_notes->refresh();
	refreshPhoneStatus();
	refreshGoogleStatus();
}

QList<Event> MainWindow::allEvents() const
{
	QList<Event> events = m_store.allEvents();
	events += m_google.events();
	return events;
}

void MainWindow::refreshCalendar()
{
	m_calendar->setEvents(allEvents());
	m_calendar->setTasks(m_store.tasks);
}

void MainWindow::refreshPhoneStatus()
{
	m_phoneStatus->setText(m_phone.statusText());
	QStringList tip = m_phone.watchedDirectories();
	if (tip.isEmpty()) {
		tip.append(QStringLiteral("No phone share folder is visible yet."));
	}
	m_phoneStatus->setToolTip(QStringLiteral("Watching:\n%1").arg(tip.join(QLatin1Char('\n'))));
}

void MainWindow::phoneChanged()
{
	m_store.phoneEvents = m_phone.events();
	refreshCalendar();
	refreshPhoneStatus();
}

void MainWindow::refreshGoogleStatus()
{
	const bool calendar = m_google.hasAccount();
	const bool contacts = m_googleContacts.hasAccount();
	if (!calendar && !contacts) {
		m_googleStatus->setText(QStringLiteral("Google: not connected"));
		m_googleStatus->setToolTip(QStringLiteral("Calendars ▸ Google Account…"));
		return;
	}
	QStringList counts;
	if (calendar) {
		const int count = m_google.events().size();
		counts.append(QStringLiteral("%1 event%2").arg(count)
			.arg(count == 1 ? QString() : QStringLiteral("s")));
	}
	if (contacts) {
		const int count = m_googleContacts.contacts().size();
		counts.append(QStringLiteral("%1 contact%2").arg(count)
			.arg(count == 1 ? QString() : QStringLiteral("s")));
	}
	QDateTime last;
	if (calendar) {
		last = m_google.lastSync();
	}
	if (contacts && (!last.isValid() || m_googleContacts.lastSync() > last)) {
		last = m_googleContacts.lastSync();
	}
	QString text = QStringLiteral("Google: %1").arg(counts.join(QStringLiteral(" · ")));
	if (last.isValid()) {
		text += QStringLiteral(" · synced %1").arg(last.toString(QStringLiteral("h:mm AP")));
	} else {
		text += QStringLiteral(" · not synced");
	}
	m_googleStatus->setText(text);
	QStringList tip;
	const QString account = !m_google.accountLabel().isEmpty()
		? m_google.accountLabel() : m_googleContacts.accountLabel();
	if (!account.isEmpty()) {
		tip.append(account);
	}
	if (calendar) {
		tip.append(QStringLiteral("Calendars ▸ Sync Google Calendar Now (F6)"));
	}
	if (contacts) {
		tip.append(QStringLiteral("Contacts ▸ Sync Google Contacts Now (F7)"));
	}
	if (!m_google.lastError().isEmpty()) {
		tip.append(QStringLiteral("Calendar: %1").arg(m_google.lastError()));
	}
	if (!m_googleContacts.lastError().isEmpty()) {
		tip.append(QStringLiteral("Contacts: %1").arg(m_googleContacts.lastError()));
	}
	m_googleStatus->setToolTip(tip.join(QLatin1Char('\n')));
}

void MainWindow::googleAccount()
{
	if (m_googleTimer) {
		m_googleTimer->stop();
	}
	GoogleAccountDialog dialog(&m_google, &m_googleContacts, this);
	dialog.exec();
	m_google.load();
	m_googleContacts.load();
	m_contacts->refresh();
	refreshCalendar();
	refreshGoogleStatus();
	if (m_googleTimer) {
		const bool any = (m_google.hasAccount() && m_google.autoSync())
			|| (m_googleContacts.hasAccount() && m_googleContacts.autoSync());
		if (any) {
			m_googleTimer->start();
			if (m_google.lastSync().isNull() && m_google.hasAccount()) {
				QTimer::singleShot(0, this, [this] { syncGoogle(true); });
			}
			if (m_googleContacts.lastSync().isNull() && m_googleContacts.hasAccount()) {
				QTimer::singleShot(0, this, [this] { syncGoogleContacts(true); });
			}
		} else {
			m_googleTimer->stop();
		}
	}
}

void MainWindow::syncGoogle(bool quiet)
{
	if (m_googleSyncing) {
		return;
	}
	if (!m_google.hasAccount()) {
		refreshGoogleStatus();
		if (!quiet) {
			QMessageBox::information(this, QStringLiteral("Google Calendar"),
				QStringLiteral("Add a Google account first from Calendars ▸ Google Account…"));
		}
		return;
	}
	m_googleSyncing = true;
	m_googleStatus->setText(QStringLiteral("Google: syncing calendar…"));
	m_google.syncNow([this, quiet](bool ok, const QString &error) {
		m_googleSyncing = false;
		refreshCalendar();
		refreshGoogleStatus();
		if (ok) {
			statusBar()->showMessage(QStringLiteral("Google Calendar synced."), 3000);
		} else if (!quiet) {
			QMessageBox::warning(this, QStringLiteral("Google Calendar"), error);
		} else {
			m_googleStatus->setText(QStringLiteral("Google: %1").arg(error));
		}
	});
}

void MainWindow::syncGoogleContacts(bool quiet)
{
	if (m_googleContactsSyncing) {
		return;
	}
	if (!m_googleContacts.hasAccount() && !m_google.hasAccount()) {
		refreshGoogleStatus();
		if (!quiet) {
			QMessageBox::information(this, QStringLiteral("Google Contacts"),
				QStringLiteral("Connect a Google account first from Contacts ▸ Google Account…"));
		}
		return;
	}
	m_googleContactsSyncing = true;
	m_googleStatus->setText(QStringLiteral("Google: syncing contacts…"));
	m_googleContacts.syncNow([this, quiet](bool ok, const QString &error) {
		m_googleContactsSyncing = false;
		m_contacts->refresh();
		refreshGoogleStatus();
		if (ok) {
			statusBar()->showMessage(QStringLiteral("Google Contacts synced."), 3000);
		} else if (!quiet) {
			QMessageBox::warning(this, QStringLiteral("Google Contacts"), error);
		} else {
			m_googleStatus->setText(QStringLiteral("Google: %1").arg(error));
		}
	});
}

void MainWindow::saveCalendar()
{
	QString error;
	if (!m_store.saveCalendar(&error)) {
		QMessageBox::warning(this, QStringLiteral("zacOrganizer"), error);
	}
	refreshCalendar();
}

void MainWindow::saveTasks()
{
	QString error;
	if (!m_store.saveTasks(&error)) {
		QMessageBox::warning(this, QStringLiteral("zacOrganizer"), error);
	}
	m_calendar->setTasks(m_store.tasks);
}

void MainWindow::saveContacts()
{
	QString error;
	if (!m_store.saveContacts(&error)) {
		QMessageBox::warning(this, QStringLiteral("zacOrganizer"), error);
	}
}

void MainWindow::saveNotes()
{
	QString error;
	if (!m_store.saveNotes(&error)) {
		QMessageBox::warning(this, QStringLiteral("zacOrganizer"), error);
	}
}

QList<CalendarOption> MainWindow::calendarOptions(const QString &extraGoogleId) const
{
	QList<CalendarOption> options;
	CalendarOption local;
	local.name = QStringLiteral("My Calendar");
	options.append(local);
	QSet<QString> seen;
	for (const GoogleCalendarInfo &info : m_google.writableCalendars()) {
		CalendarOption option;
		option.id = info.id;
		option.name = QStringLiteral("Google — %1").arg(info.summary);
		option.google = true;
		options.append(option);
		seen.insert(info.id);
	}
	if (!extraGoogleId.isEmpty() && !seen.contains(extraGoogleId)) {
		for (const GoogleCalendarInfo &info : m_google.calendars()) {
			if (info.id == extraGoogleId) {
				CalendarOption option;
				option.id = info.id;
				option.name = QStringLiteral("Google — %1").arg(info.summary);
				option.google = true;
				options.append(option);
				break;
			}
		}
	}
	return options;
}

void MainWindow::newEvent(const QDateTime &when, bool allDay)
{
	setModule(0);
	Event event;
	event.summary = QStringLiteral("New Event");
	event.allDay = allDay;
	event.start = allDay ? QDateTime(when.date(), QTime(0, 0)) : when;
	event.end = allDay ? event.start.addDays(1) : event.start.addSecs(3600);
	const EventEditResult result = EventDialog::edit(event, false, QString(),
		calendarOptions(), this);
	if (!result.accepted) {
		return;
	}
	if (result.google) {
		createGoogleEvent(result.event, result.calendarId);
		return;
	}
	m_store.localEvents.append(result.event);
	saveCalendar();
	m_calendar->setDate(result.event.start.date());
	statusBar()->showMessage(QStringLiteral("Event saved."), 3000);
}

void MainWindow::createGoogleEvent(const Event &event, const QString &calendarId)
{
	if (!m_google.hasAccount()) {
		QMessageBox::warning(this, QStringLiteral("Google Calendar"),
			QStringLiteral("Connect a Google account first from Calendars ▸ Google "
				"Account…"));
		return;
	}
	m_googleStatus->setText(QStringLiteral("Google: saving…"));
	m_google.createEvent(event, calendarId, [this, event](bool ok, Event created,
		const QString &error) {
		if (!ok) {
			const auto answer = QMessageBox::question(this, QStringLiteral("Google Calendar"),
				QStringLiteral("The event couldn't be saved to Google:\n%1\n\nSave it to "
					"My Calendar instead?").arg(error),
				QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
			if (answer == QMessageBox::Yes) {
				Event local = event;
				local.google = false;
				local.googleCalendarId.clear();
				local.googleId.clear();
				local.googleEtag.clear();
				m_store.localEvents.append(local);
				saveCalendar();
				m_calendar->setDate(local.start.date());
				statusBar()->showMessage(QStringLiteral("Saved to My Calendar."), 4000);
			}
			refreshGoogleStatus();
			return;
		}
		refreshCalendar();
		refreshGoogleStatus();
		m_calendar->setDate(created.start.date());
		statusBar()->showMessage(QStringLiteral("Event saved to Google Calendar."), 3000);
	});
}

void MainWindow::editGoogleEvent(const Event &event)
{
	const EventEditResult result = EventDialog::edit(event, false, QString(),
		calendarOptions(event.googleCalendarId), this);
	if (result.deleted) {
		m_google.deleteEvent(event, [this](bool ok, const QString &error) {
			if (!ok) {
				QMessageBox::warning(this, QStringLiteral("Google Calendar"), error);
				return;
			}
			refreshCalendar();
			refreshGoogleStatus();
			statusBar()->showMessage(QStringLiteral("Event deleted from Google Calendar."), 3000);
		});
		return;
	}
	if (!result.accepted) {
		return;
	}
	m_google.updateEvent(result.event, [this, event = result.event](bool ok, Event updated,
		const QString &error) {
		if (!ok) {
			const auto answer = QMessageBox::question(this, QStringLiteral("Google Calendar"),
				QStringLiteral("The change couldn't be saved to Google:\n%1\n\nSave a copy "
					"to My Calendar instead?").arg(error),
				QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
			if (answer == QMessageBox::Yes) {
				Event local = event;
				local.google = false;
				local.googleCalendarId.clear();
				local.googleId.clear();
				local.googleEtag.clear();
				local.uid = newUid();
				m_store.localEvents.append(local);
				saveCalendar();
				m_calendar->setDate(local.start.date());
				statusBar()->showMessage(QStringLiteral("Saved a copy to My Calendar."), 4000);
			}
			return;
		}
		refreshCalendar();
		refreshGoogleStatus();
		m_calendar->setDate(updated.start.date());
		statusBar()->showMessage(QStringLiteral("Google Calendar event saved."), 3000);
	});
}

void MainWindow::editEvent(const Event &event)
{
	if (event.google) {
		editGoogleEvent(event);
		return;
	}
	if (event.phone) {
		const EventEditResult result = EventDialog::edit(event, true,
			QStringLiteral("This appointment came from the phone and is read-only here.  "
				"Choose where to duplicate it, then Duplicate to Calendar."),
			calendarOptions(), this);
		if (!result.accepted) {
			return;
		}
		if (result.google) {
			createGoogleEvent(result.event, result.calendarId);
			return;
		}
		m_store.localEvents.append(result.event);
		saveCalendar();
		m_calendar->setDate(result.event.start.date());
		statusBar()->showMessage(QStringLiteral("Copied the phone event to My Calendar."), 4000);
		return;
	}

	Event *existing = nullptr;
	for (Event &candidate : m_store.localEvents) {
		if (candidate.uid == event.uid) {
			existing = &candidate;
			break;
		}
	}
	const Event source = existing ? *existing : event;
	const EventEditResult result = EventDialog::edit(source, false, QString(),
		calendarOptions(), this);
	if (result.deleted) {
		for (int i = 0; i < m_store.localEvents.size(); i++) {
			if (m_store.localEvents.at(i).uid == event.uid) {
				m_store.localEvents.removeAt(i);
				break;
			}
		}
		saveCalendar();
		statusBar()->showMessage(QStringLiteral("Event deleted."), 3000);
		return;
	}
	if (!result.accepted) {
		return;
	}
	if (existing) {
		*existing = result.event;
	} else {
		m_store.localEvents.append(result.event);
	}
	saveCalendar();
	m_calendar->setDate(result.event.start.date());
	statusBar()->showMessage(QStringLiteral("Event saved."), 3000);
}

void MainWindow::newTask(const QDate &due)
{
	m_tasks->newTask(due);
}

void MainWindow::newContact()
{
	m_contacts->newContact();
}

void MainWindow::newNote()
{
	setModule(3);
	m_notes->newNote();
}

void MainWindow::importCalendar()
{
	const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Import Calendar"),
		QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
		QStringLiteral("Calendar files (*.ics);;All files (*)"));
	if (file.isEmpty()) {
		return;
	}
	QString error;
	const int count = m_store.importCalendar(file, &error);
	if (count == 0) {
		QMessageBox::warning(this, QStringLiteral("Import Calendar"),
			error.isEmpty() ? QStringLiteral("That file has no appointments.")
				       : error);
		return;
	}
	saveCalendar();
	refreshCalendar();
	setModule(0);
	statusBar()->showMessage(QStringLiteral("Imported %1 appointment%2.")
		.arg(count).arg(count == 1 ? QString() : QStringLiteral("s")), 4000);
	if (!error.isEmpty()) {
		QMessageBox::warning(this, QStringLiteral("Import Calendar"), error);
	}
}

void MainWindow::exportCalendar()
{
	QString file = QFileDialog::getSaveFileName(this, QStringLiteral("Export Calendar"),
		QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
			+ QStringLiteral("/zacOrganizer.ics"),
		QStringLiteral("Calendar files (*.ics)"));
	if (file.isEmpty()) {
		return;
	}
	if (!file.endsWith(QStringLiteral(".ics"), Qt::CaseInsensitive)) {
		file += QStringLiteral(".ics");
	}
	QString error;
	if (!m_store.exportCalendar(file, allEvents(), &error)) {
		QMessageBox::warning(this, QStringLiteral("Export Calendar"), error);
		return;
	}
	statusBar()->showMessage(QStringLiteral("Calendar exported."), 3000);
}

void MainWindow::importFromUsbPhone()
{
	UsbPhoneDialog dialog(&m_phone, this);
	dialog.exec();
	m_store.phoneEvents = m_phone.events();
	refreshCalendar();
	refreshPhoneStatus();
}

void MainWindow::syncPhone()
{
	m_phone.scanNow();
	m_store.phoneEvents = m_phone.events();
	refreshCalendar();
	refreshPhoneStatus();
	statusBar()->showMessage(QStringLiteral("Phone calendar checked."), 3000);
}

QString MainWindow::phoneInfoText() const
{
	QStringList lines;
	lines.append(QStringLiteral("Phone extra: %1")
		.arg(phoneExtraInstalled() ? QStringLiteral("installed") : QStringLiteral("not found")));
	lines.append(QStringLiteral("KDE Connect: %1")
		.arg(m_phone.kdeConnectFound() ? QStringLiteral("paired devices found")
					       : QStringLiteral("not found")));
	lines.append(QStringLiteral("Syncthing: %1")
		.arg(m_phone.syncthingFound() ? QStringLiteral("folder configuration found")
					      : QStringLiteral("not found")));
	lines.append(QStringLiteral("Share folder: %1")
		.arg(m_phone.shareDirectory().isEmpty() ? QStringLiteral("(none yet)")
							: m_phone.shareDirectory()));
	lines.append(QString());
	lines.append(QStringLiteral("Watched folders:"));
	const QStringList folders = m_phone.watchedDirectories();
	if (folders.isEmpty()) {
		lines.append(QStringLiteral("  (none yet)"));
	} else {
		for (const QString &folder : folders) {
			lines.append(QStringLiteral("  %1").arg(folder));
		}
	}
	lines.append(QString());
	lines.append(QStringLiteral("Imported files:"));
	const QStringList files = m_phone.sourceFiles();
	if (files.isEmpty()) {
		lines.append(QStringLiteral("  (no .ics files imported yet)"));
	} else {
		for (const QString &file : files) {
			lines.append(QStringLiteral("  %1").arg(file));
		}
	}
	lines.append(QString());
	lines.append(QStringLiteral("Status: %1").arg(m_phone.statusText()));
	if (!m_phone.lastError().isEmpty()) {
		lines.append(QStringLiteral("Last problem: %1").arg(m_phone.lastError()));
	}
	lines.append(QString());
	lines.append(QStringLiteral("How to bring the phone's calendar over: on the phone, export or "
		"share the calendar as an .ics file into the Syncthing “ZacOS Share” folder, or send it "
		"to this computer with KDE Connect.  zacOrganizer imports it automatically and keeps "
		"the phone's appointments read-only.  With a USB cable, use Phone ▸ Import Calendar "
		"from USB Phone… after saving the export in the phone's Download or Documents folder."));
	return lines.join(QLatin1Char('\n'));
}

void MainWindow::showPhoneInfo()
{
	QDialog dialog(this);
	dialog.setWindowTitle(QStringLiteral("Phone Calendar"));
	dialog.setMinimumSize(620, 440);
	auto *layout = new QVBoxLayout(&dialog);
	auto *info = new QPlainTextEdit(&dialog);
	info->setReadOnly(true);
	info->setFont(uiFont(11));
	info->setPlainText(phoneInfoText());
	layout->addWidget(info, 1);
	auto *buttons = new QHBoxLayout;
	auto *open = new QPushButton(QStringLiteral("Open Phone Share Folder"), &dialog);
	open->setEnabled(!m_phone.shareDirectory().isEmpty());
	QObject::connect(open, &QPushButton::clicked, &dialog, [this] { openShareFolder(); });
	buttons->addWidget(open);
	auto *sync = new QPushButton(QStringLiteral("Sync Now"), &dialog);
	QObject::connect(sync, &QPushButton::clicked, &dialog, [this, info] {
		syncPhone();
		info->setPlainText(phoneInfoText());
	});
	buttons->addWidget(sync);
	buttons->addStretch();
	auto *close = new QPushButton(QStringLiteral("Close"), &dialog);
	close->setDefault(true);
	QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
	buttons->addWidget(close);
	layout->addLayout(buttons);
	dialog.exec();
}

void MainWindow::openShareFolder()
{
	const QString dir = m_phone.shareDirectory();
	if (dir.isEmpty()) {
		QMessageBox::information(this, QStringLiteral("Phone Calendar"),
			QStringLiteral("There is no Phone share folder yet.  Install the Phone extra and "
				"let Syncthing create “ZacOS Share”, or send an .ics file with KDE Connect."));
		return;
	}
	QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void MainWindow::showAbout()
{
	QMessageBox::about(this, QStringLiteral("About zacOrganizer"),
		QStringLiteral("<h3>zacOrganizer 0.1</h3>"
			"<p>Calendar, Contacts, Tasks and Notes for ZacOS 9, in the four-module "
			"spirit of Claris Organizer.  This is an independent ZacOS extra; no Claris "
			"artwork or code is used.</p>"
			"<p>Your data lives in <b>%1</b> as iCalendar, vCard and JSON files.  "
			"Phone appointments arrive through the Phone extra (KDE Connect and "
			"Syncthing) and stay read-only beside your own.</p>")
			.arg(m_store.directory().toHtmlEscaped()));
}

void MainWindow::showLoadWarnings()
{
	const QStringList warnings = m_store.warnings();
	if (warnings.isEmpty()) {
		return;
	}
	QMessageBox box(QMessageBox::Warning, QStringLiteral("zacOrganizer"),
		QStringLiteral("Some of zacOrganizer's files couldn't be read.  Your other data is "
			"intact."), QMessageBox::Ok, this);
	box.setDetailedText(warnings.join(QLatin1Char('\n')));
	box.exec();
}

void MainWindow::maybeShowPhoneAlert()
{
	if (qEnvironmentVariableIsSet("ZACOS9_ORGANIZER_NO_PHONE_ALERT")) {
		return;
	}
	if (phoneExtraInstalled()) {
		return;
	}
	QSettings settings(settingsPath(), QSettings::IniFormat);
	if (settings.value(QStringLiteral("phone-alert-shown"), false).toBool()
			&& qEnvironmentVariableIsEmpty("ZACOS9_ORGANIZER_ALWAYS_ALERT")) {
		return;
	}
	settings.setValue(QStringLiteral("phone-alert-shown"), true);
	settings.sync();

	QMessageBox box(QMessageBox::Information, QStringLiteral("Install the Phone Extra"),
		QStringLiteral("zacOrganizer gets your phone's calendar through the Phone extra "
			"(KDE Connect and Syncthing).  The Phone extra is not installed on this "
			"computer yet.\n\nOpen Software, choose Extras, and install Phone.  "
			"Then export your phone calendar as an .ics file into the “ZacOS Share” "
			"folder, or send it with KDE Connect.\n\nYou can keep using zacOrganizer "
			"on this computer in the meantime."), QMessageBox::NoButton, this);
	QPushButton *software = box.addButton(QStringLiteral("Open Software"),
		QMessageBox::AcceptRole);
	box.addButton(QStringLiteral("Continue"), QMessageBox::RejectRole);
	box.exec();
	if (box.clickedButton() == software) {
		QProcess::startDetached(QStringLiteral("zacos9-store"), QStringList());
	}
}

bool MainWindow::phoneExtraInstalled() const
{
	if (!QStandardPaths::findExecutable(QStringLiteral("zacos9-extra-phone")).isEmpty()) {
		return true;
	}
	if (QFileInfo::exists(QStringLiteral("/usr/bin/zacos9-extra-phone"))
			|| QFileInfo::exists(QStringLiteral("/usr/local/bin/zacos9-extra-phone"))) {
		return true;
	}
	/* A source-tree run on a machine where the Phone extra's two services are
	 * already present is close enough; the package check is the real gate. */
	return !QStandardPaths::findExecutable(QStringLiteral("kdeconnect-cli")).isEmpty()
		&& !QStandardPaths::findExecutable(QStringLiteral("syncthing")).isEmpty();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
	m_notes->flush();
	if (m_googleTimer) {
		m_googleTimer->stop();
	}
	m_google.saveConfig();
	saveSettings();
	QString error;
	if (!m_store.saveAll(&error)) {
		QMessageBox::warning(this, QStringLiteral("zacOrganizer"), error);
	}
	m_phone.stop();
	event->accept();
}

} // namespace organizer
