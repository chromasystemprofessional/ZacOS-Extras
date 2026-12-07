/*
 * The Tasks module: Claris Organizer's sortable to-do list with priorities,
 * due dates, completion and a show-completed switch.
 */
#pragma once

#include "model.h"

#include <QWidget>

#include <functional>

class QCheckBox;
class QTableWidget;

namespace organizer {

class TasksPage : public QWidget {
public:
	explicit TasksPage(QList<Task> *tasks, QWidget *parent = nullptr);

	void refresh();
	void newTask(const QDate &due = QDate());
	void editTask(const Task &task);
	void deleteSelected();

	std::function<void()> changed;

private:
	void rebuild();
	int selectedRowUid(const QString &uid) const;
	QString dueText(const Task &task) const;

	QList<Task> *m_tasks = nullptr;
	QTableWidget *m_table = nullptr;
	QCheckBox *m_showCompleted = nullptr;
	bool m_rebuilding = false;
};

} // namespace organizer
