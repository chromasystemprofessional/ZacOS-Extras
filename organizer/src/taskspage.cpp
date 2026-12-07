#include "taskspage.h"

#include "dialogs.h"
#include "platinum.h"

#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QDate>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace organizer {
namespace {

bool taskLess(const Task &a, const Task &b)
{
	if (a.completed != b.completed) {
		return !a.completed;
	}
	if (a.due != b.due) {
		if (!a.due.isValid()) {
			return false;
		}
		if (!b.due.isValid()) {
			return true;
		}
		return a.due < b.due;
	}
	if (a.priority != b.priority) {
		return a.priority < b.priority;
	}
	return a.summary.localeAwareCompare(b.summary) < 0;
}

} // namespace

TasksPage::TasksPage(QList<Task> *tasks, QWidget *parent)
	: QWidget(parent)
	, m_tasks(tasks)
{
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(8, 6, 8, 6);
	layout->setSpacing(5);

	auto *bar = new QHBoxLayout;
	auto *newButton = new QToolButton(this);
	newButton->setText(QStringLiteral("New Task"));
	bar->addWidget(newButton);
	auto *editButton = new QToolButton(this);
	editButton->setText(QStringLiteral("Edit"));
	bar->addWidget(editButton);
	auto *deleteButton = new QToolButton(this);
	deleteButton->setText(QStringLiteral("Delete"));
	bar->addWidget(deleteButton);
	bar->addStretch();
	m_showCompleted = new QCheckBox(QStringLiteral("Show completed"), this);
	m_showCompleted->setChecked(true);
	bar->addWidget(m_showCompleted);
	layout->addLayout(bar);

	auto *hint = new QLabel(QStringLiteral("Double-click a task to edit it; click its "
		"checkbox when it is done."), this);
	QPalette hintPalette = hint->palette();
	hintPalette.setColor(QPalette::WindowText,
		hintPalette.color(QPalette::Disabled, QPalette::WindowText));
	hint->setPalette(hintPalette);
	layout->addWidget(hint);

	m_table = new QTableWidget(this);
	m_table->setColumnCount(4);
	m_table->setHorizontalHeaderLabels({ QStringLiteral("Done"), QStringLiteral("Priority"),
		QStringLiteral("Task"), QStringLiteral("Due") });
	m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
	m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
	m_table->verticalHeader()->hide();
	m_table->setShowGrid(false);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::SingleSelection);
	m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_table->setAlternatingRowColors(true);
	m_table->setWordWrap(false);
	layout->addWidget(m_table, 1);

	QObject::connect(newButton, &QToolButton::clicked, this, [this] { newTask(); });
	QObject::connect(editButton, &QToolButton::clicked, this, [this] {
		const int row = m_table->currentRow();
		if (row < 0) {
			return;
		}
		const QString uid = m_table->item(row, 0)->data(Qt::UserRole).toString();
		for (const Task &task : *m_tasks) {
			if (task.uid == uid) {
				editTask(task);
				break;
			}
		}
	});
	QObject::connect(deleteButton, &QToolButton::clicked, this, [this] { deleteSelected(); });
	QObject::connect(m_showCompleted, &QCheckBox::toggled, this, [this] { rebuild(); });
	QObject::connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
		if (m_rebuilding || !item || item->column() != 0) {
			return;
		}
		const QString uid = item->data(Qt::UserRole).toString();
		for (Task &task : *m_tasks) {
			if (task.uid == uid) {
				const bool completed = item->checkState() == Qt::Checked;
				if (task.completed != completed) {
					task.completed = completed;
					task.completedAt = completed ? QDateTime::currentDateTime() : QDateTime();
					task.modified = QDateTime::currentDateTime();
					if (changed) {
						changed();
					}
					rebuild();
				}
				break;
			}
		}
	});
	QObject::connect(m_table, &QTableWidget::itemDoubleClicked, this,
		[this](QTableWidgetItem *item) {
			if (!item) {
				return;
			}
			const QString uid = m_table->item(item->row(), 0)->data(Qt::UserRole).toString();
			for (const Task &task : *m_tasks) {
				if (task.uid == uid) {
					editTask(task);
					break;
				}
			}
		});

	rebuild();
}

void TasksPage::refresh()
{
	rebuild();
}

void TasksPage::newTask(const QDate &due)
{
	Task task;
	task.due = due;
	task.priority = 3;
	if (!TaskDialog::edit(task, this)) {
		return;
	}
	m_tasks->append(task);
	if (changed) {
		changed();
	}
	rebuild();
	const int row = selectedRowUid(task.uid);
	if (row >= 0) {
		m_table->selectRow(row);
	}
}

void TasksPage::editTask(const Task &task)
{
	Task edited = task;
	if (!TaskDialog::edit(edited, this)) {
		return;
	}
	for (Task &existing : *m_tasks) {
		if (existing.uid == task.uid) {
			existing = edited;
			break;
		}
	}
	if (changed) {
		changed();
	}
	rebuild();
	const int row = selectedRowUid(task.uid);
	if (row >= 0) {
		m_table->selectRow(row);
	}
}

void TasksPage::deleteSelected()
{
	const int row = m_table->currentRow();
	if (row < 0) {
		return;
	}
	const QString uid = m_table->item(row, 0)->data(Qt::UserRole).toString();
	QString summary;
	for (const Task &task : *m_tasks) {
		if (task.uid == uid) {
			summary = task.summary;
			break;
		}
	}
	if (QMessageBox::question(this, QStringLiteral("Delete Task"),
			QStringLiteral("Delete “%1”?").arg(summary),
			QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
		return;
	}
	for (int i = 0; i < m_tasks->size(); i++) {
		if (m_tasks->at(i).uid == uid) {
			m_tasks->removeAt(i);
			break;
		}
	}
	if (changed) {
		changed();
	}
	rebuild();
}

int TasksPage::selectedRowUid(const QString &uid) const
{
	for (int row = 0; row < m_table->rowCount(); row++) {
		if (m_table->item(row, 0) && m_table->item(row, 0)->data(Qt::UserRole).toString() == uid) {
			return row;
		}
	}
	return -1;
}

QString TasksPage::dueText(const Task &task) const
{
	if (!task.due.isValid()) {
		return QStringLiteral("—");
	}
	const QDate today = QDate::currentDate();
	if (task.due == today) {
		return QStringLiteral("Today");
	}
	if (task.due == today.addDays(1)) {
		return QStringLiteral("Tomorrow");
	}
	if (task.due == today.addDays(-1)) {
		return QStringLiteral("Yesterday");
	}
	return task.due.toString(QStringLiteral("MMM d, yyyy"));
}

void TasksPage::rebuild()
{
	const QString selected = m_table->currentRow() >= 0 && m_table->item(m_table->currentRow(), 0)
		? m_table->item(m_table->currentRow(), 0)->data(Qt::UserRole).toString()
		: QString();
	const QSignalBlocker blocker(m_table);
	m_rebuilding = true;
	m_table->setRowCount(0);

	QList<Task> shown;
	for (const Task &task : *m_tasks) {
		if (task.completed && !m_showCompleted->isChecked()) {
			continue;
		}
		shown.append(task);
	}
	std::sort(shown.begin(), shown.end(), taskLess);

	for (const Task &task : shown) {
		const int row = m_table->rowCount();
		m_table->insertRow(row);
		auto *done = new QTableWidgetItem;
		done->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
		done->setCheckState(task.completed ? Qt::Checked : Qt::Unchecked);
		done->setData(Qt::UserRole, task.uid);
		m_table->setItem(row, 0, done);

		auto *priority = new QTableWidgetItem(QString::number(task.priority));
		priority->setTextAlignment(Qt::AlignCenter);
		if (task.priority == 1) {
			priority->setForeground(QColor(168, 32, 28));
		} else if (task.priority == 2) {
			priority->setForeground(QColor(176, 96, 24));
		}
		m_table->setItem(row, 1, priority);

		auto *summary = new QTableWidgetItem(task.summary);
		if (task.completed) {
			QFont font = summary->font();
			font.setStrikeOut(true);
			summary->setFont(font);
			summary->setForeground(palette().color(QPalette::Disabled, QPalette::WindowText));
		}
		m_table->setItem(row, 2, summary);

		auto *due = new QTableWidgetItem(dueText(task));
		if (task.due.isValid() && !task.completed && task.due < QDate::currentDate()) {
			due->setForeground(QColor(168, 32, 28));
		}
		m_table->setItem(row, 3, due);
	}

	m_rebuilding = false;
	const int row = selectedRowUid(selected);
	if (row >= 0) {
		m_table->selectRow(row);
	} else if (m_table->rowCount() > 0) {
		m_table->selectRow(0);
	}
}

} // namespace organizer
