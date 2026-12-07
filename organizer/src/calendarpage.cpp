#include "calendarpage.h"

#include "platinum.h"

#include <QApplication>
#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>
#include <QTime>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace organizer {

CalendarPage::CalendarPage(QWidget *parent)
	: QWidget(parent)
	, m_date(QDate::currentDate())
{
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(8, 6, 8, 6);
	layout->setSpacing(5);

	auto *bar = new QHBoxLayout;
	m_previous = new QToolButton(this);
	m_previous->setIcon(arrowIcon(true));
	m_previous->setAutoRaise(true);
	m_previous->setFixedSize(26, 26);
	m_previous->setToolTip(QStringLiteral("Previous"));
	m_today = new QToolButton(this);
	m_today->setText(QStringLiteral("Today"));
	m_today->setAutoRaise(true);
	m_next = new QToolButton(this);
	m_next->setIcon(arrowIcon(false));
	m_next->setAutoRaise(true);
	m_next->setFixedSize(26, 26);
	m_next->setToolTip(QStringLiteral("Next"));
	bar->addWidget(m_previous);
	bar->addWidget(m_today);
	bar->addWidget(m_next);

	m_title = new QLabel(this);
	m_title->setFont(uiFont(14, true));
	m_title->setMinimumWidth(240);
	bar->addSpacing(8);
	bar->addWidget(m_title, 1);

	m_new = new QToolButton(this);
	m_new->setText(QStringLiteral("New Event"));
	m_new->setToolButtonStyle(Qt::ToolButtonTextOnly);
	bar->addWidget(m_new);
	bar->addSpacing(8);

	m_views = new QButtonGroup(this);
	m_views->setExclusive(true);
	auto addView = [&](const QString &text, CalendarView::Mode mode) {
		auto *button = new QToolButton(this);
		button->setText(text);
		button->setCheckable(true);
		button->setAutoRaise(false);
		button->setMinimumWidth(54);
		m_views->addButton(button, int(mode));
		bar->addWidget(button);
	};
	addView(QStringLiteral("Day"), CalendarView::Mode::Day);
	addView(QStringLiteral("Week"), CalendarView::Mode::Week);
	addView(QStringLiteral("Month"), CalendarView::Mode::Month);
	layout->addLayout(bar);

	m_view = new CalendarView(this);
	m_view->setDate(m_date);
	m_view->setMode(m_mode);
	layout->addWidget(m_view, 1);

	m_taskPanel = new QFrame(this);
	m_taskPanel->setFrameShape(QFrame::StyledPanel);
	auto *taskLayout = new QVBoxLayout(m_taskPanel);
	taskLayout->setContentsMargins(4, 4, 4, 4);
	taskLayout->setSpacing(3);
	auto *taskHeader = new QHBoxLayout;
	m_taskTitle = new QLabel(QStringLiteral("Tasks"), m_taskPanel);
	m_taskTitle->setFont(uiFont(11, true));
	taskHeader->addWidget(m_taskTitle, 1);
	auto *newTask = new QToolButton(m_taskPanel);
	newTask->setText(QStringLiteral("New Task…"));
	newTask->setAutoRaise(true);
	taskHeader->addWidget(newTask);
	taskLayout->addLayout(taskHeader);
	m_taskList = new QListWidget(m_taskPanel);
	m_taskList->setFrameShape(QFrame::NoFrame);
	m_taskList->setAlternatingRowColors(false);
	m_taskList->setSelectionMode(QAbstractItemView::SingleSelection);
	taskLayout->addWidget(m_taskList, 1);
	layout->addWidget(m_taskPanel, 0);
	m_taskPanel->hide();

	QObject::connect(m_previous, &QToolButton::clicked, this, [this] { changeDate(-1); });
	QObject::connect(m_next, &QToolButton::clicked, this, [this] { changeDate(1); });
	QObject::connect(m_today, &QToolButton::clicked, this, [this] { goToday(); });
	QObject::connect(m_new, &QToolButton::clicked, this, [this] {
		if (createRequested) {
			createRequested(QDateTime(m_date, QTime(9, 0)), false);
		}
	});
	QObject::connect(m_views, &QButtonGroup::idClicked, this, [this](int id) {
		setMode(CalendarView::Mode(id));
	});
	QObject::connect(newTask, &QToolButton::clicked, this, [this] {
		if (newTaskRequested) {
			newTaskRequested();
		}
	});
	QObject::connect(m_taskList, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
		if (m_rebuildingTasks || !item) {
			return;
		}
		const QString uid = item->data(Qt::UserRole).toString();
		Task changedTask;
		bool found = false;
		for (Task &task : m_tasks) {
			if (task.uid == uid) {
				const bool completed = item->checkState() == Qt::Checked;
				if (task.completed != completed) {
					task.completed = completed;
					task.completedAt = completed ? QDateTime::currentDateTime() : QDateTime();
					changedTask = task;
					found = true;
				}
				break;
			}
		}
		if (found && taskChanged) {
			taskChanged(changedTask);
		}
	});
	QObject::connect(m_taskList, &QListWidget::itemDoubleClicked, this,
		[this](QListWidgetItem *item) {
			if (!item) {
				return;
			}
			const QString uid = item->data(Qt::UserRole).toString();
			for (const Task &task : m_tasks) {
				if (task.uid == uid && editTaskRequested) {
					editTaskRequested(task);
					break;
				}
			}
		});

	m_view->dateSelected = [this](const QDate &date) { setDate(date); };
	m_view->eventActivated = [this](const Event &event) {
		if (eventActivated) {
			eventActivated(event);
		}
	};
	m_view->createRequested = [this](const QDateTime &when, bool allDay) {
		if (createRequested) {
			createRequested(when, allDay);
		}
	};

	updateModeButtons();
	updateTitle();
	rebuildTasks();
}

void CalendarPage::setEvents(const QList<Event> &events)
{
	m_events = events;
	m_view->setEvents(m_events);
}

void CalendarPage::setTasks(const QList<Task> &tasks)
{
	m_tasks = tasks;
	rebuildTasks();
}

void CalendarPage::setDate(const QDate &date)
{
	if (!date.isValid()) {
		return;
	}
	m_date = date;
	m_view->setDate(m_date);
	updateTitle();
	rebuildTasks();
}

void CalendarPage::setMode(CalendarView::Mode mode)
{
	m_mode = mode;
	m_view->setMode(mode);
	m_taskPanel->setVisible(mode == CalendarView::Mode::Day);
	updateModeButtons();
	updateTitle();
	rebuildTasks();
	/* The day's task list changes the viewport height; put the morning at the
	 * top after the layout has settled rather than during the first paint. */
	if (mode != CalendarView::Mode::Month) {
		QTimer::singleShot(0, m_view, [this] { m_view->scrollToMorning(); });
	}
	if (modeChanged) {
		modeChanged(mode);
	}
}

void CalendarPage::updateModeButtons()
{
	if (QAbstractButton *button = m_views->button(int(m_mode))) {
		const QSignalBlocker blocker(m_views);
		button->setChecked(true);
	}
}

void CalendarPage::updateTitle()
{
	switch (m_mode) {
	case CalendarView::Mode::Day:
		m_title->setText(dayTitle(m_date));
		break;
	case CalendarView::Mode::Week:
		m_title->setText(weekTitle(m_date));
		break;
	case CalendarView::Mode::Month:
		m_title->setText(monthTitle(m_date));
		break;
	}
	if (m_mode == CalendarView::Mode::Day) {
		m_taskTitle->setText(QStringLiteral("Tasks for %1").arg(longDate(m_date)));
	}
}

void CalendarPage::changeDate(int direction)
{
	switch (m_mode) {
	case CalendarView::Mode::Day:
		setDate(m_date.addDays(direction));
		break;
	case CalendarView::Mode::Week:
		setDate(m_date.addDays(direction * 7));
		break;
	case CalendarView::Mode::Month:
		setDate(m_date.addMonths(direction));
		break;
	}
}

void CalendarPage::goToday()
{
	setDate(QDate::currentDate());
}

void CalendarPage::addTaskItem(const Task &task, const QString &suffix)
{
	auto *item = new QListWidgetItem;
	item->setText(QStringLiteral("%1%2").arg(task.summary, suffix));
	item->setData(Qt::UserRole, task.uid);
	item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
	item->setCheckState(task.completed ? Qt::Checked : Qt::Unchecked);
	if (task.completed) {
		QFont font = item->font();
		font.setStrikeOut(true);
		item->setFont(font);
	}
	m_taskList->addItem(item);
}

void CalendarPage::rebuildTasks()
{
	const QSignalBlocker blocker(m_taskList);
	m_rebuildingTasks = true;
	m_taskList->clear();
	if (m_mode != CalendarView::Mode::Day) {
		m_rebuildingTasks = false;
		return;
	}

	QList<Task> due;
	for (const Task &task : m_tasks) {
		if (!task.due.isValid()) {
			continue;
		}
		if (task.due == m_date || (!task.completed && task.due < m_date)) {
			due.append(task);
		}
	}
	std::sort(due.begin(), due.end(), [](const Task &a, const Task &b) {
		if (a.completed != b.completed) {
			return !a.completed;
		}
		if (a.due != b.due) {
			return a.due < b.due;
		}
		if (a.priority != b.priority) {
			return a.priority < b.priority;
		}
		return a.summary.localeAwareCompare(b.summary) < 0;
	});
	if (due.isEmpty()) {
		auto *item = new QListWidgetItem(QStringLiteral("No tasks for this day."));
		item->setFlags(Qt::NoItemFlags);
		item->setForeground(palette().color(QPalette::Disabled, QPalette::WindowText));
		m_taskList->addItem(item);
	} else {
		for (const Task &task : due) {
			QString suffix;
			if (task.due < m_date && !task.completed) {
				suffix = QStringLiteral("  (overdue)");
			} else if (task.priority <= 2) {
				suffix = QStringLiteral("  (priority %1)").arg(task.priority);
			}
			addTaskItem(task, suffix);
		}
	}
	m_rebuildingTasks = false;
}

} // namespace organizer
