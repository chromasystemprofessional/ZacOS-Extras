/*
 * The Calendar module: navigation, the day/week/month canvas, and Claris
 * Organizer's day-view task list underneath the agenda.
 */
#pragma once

#include "calendarview.h"
#include "model.h"

#include <QWidget>

#include <functional>

class QButtonGroup;
class QFrame;
class QLabel;
class QListWidget;
class QToolButton;

namespace organizer {

class CalendarPage : public QWidget {
public:
	explicit CalendarPage(QWidget *parent = nullptr);

	void setEvents(const QList<Event> &events);
	void setTasks(const QList<Task> &tasks);
	void setDate(const QDate &date);
	QDate date() const { return m_date; }
	void setMode(CalendarView::Mode mode);
	CalendarView::Mode mode() const { return m_mode; }

	std::function<void(const Event &)> eventActivated;
	std::function<void(const QDateTime &, bool)> createRequested;
	std::function<void(Task &)> taskChanged;
	std::function<void()> newTaskRequested;
	std::function<void(const Task &)> editTaskRequested;
	std::function<void(CalendarView::Mode)> modeChanged;

private:
	void updateTitle();
	void updateModeButtons();
	void rebuildTasks();
	void addTaskItem(const Task &task, const QString &suffix);
	void changeDate(int direction);
	void goToday();

	CalendarView *m_view = nullptr;
	QToolButton *m_previous = nullptr;
	QToolButton *m_today = nullptr;
	QToolButton *m_next = nullptr;
	QToolButton *m_new = nullptr;
	QLabel *m_title = nullptr;
	QButtonGroup *m_views = nullptr;
	QFrame *m_taskPanel = nullptr;
	QLabel *m_taskTitle = nullptr;
	QListWidget *m_taskList = nullptr;
	QList<Event> m_events;
	QList<Task> m_tasks;
	QDate m_date;
	CalendarView::Mode m_mode = CalendarView::Mode::Month;
	bool m_rebuildingTasks = false;
};

} // namespace organizer
