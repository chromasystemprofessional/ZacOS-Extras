#include "usbphone.h"

#include "platinum.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

namespace organizer {
namespace {

QString findMtpUri(const QString &text)
{
	for (const QString &line : text.split(QLatin1Char('\n'))) {
		const int at = line.indexOf(QStringLiteral("mtp://"));
		if (at < 0) {
			continue;
		}
		QString rest = line.mid(at).trimmed();
		int end = 0;
		while (end < rest.size() && !rest.at(end).isSpace()
				&& rest.at(end) != QLatin1Char('"') && rest.at(end) != QLatin1Char(')')
				&& rest.at(end) != QLatin1Char('\'')) {
			end++;
		}
		if (end > 0) {
			return rest.left(end);
		}
	}
	return QString();
}

} // namespace

UsbPhoneDialog::UsbPhoneDialog(PhoneCalendar *phone, QWidget *parent)
	: QDialog(parent)
	, m_phone(phone)
{
	setWindowTitle(QStringLiteral("Import Calendar from USB Phone"));
	setMinimumSize(640, 430);
	auto *layout = new QVBoxLayout(this);

	auto *instructions = new QLabel(QStringLiteral(
		"On the phone, open Calendar and export the calendar as an .ics file, saved in "
		"Download or Documents.\n"
		"Then connect the USB cable and choose “File transfer” or “Android Auto” on the "
		"phone's USB notification.  Select the export below and choose Import Selected."),
		this);
	instructions->setWordWrap(true);
	instructions->setFont(uiFont(11));
	layout->addWidget(instructions);

	m_status = new QLabel(this);
	m_status->setWordWrap(true);
	layout->addWidget(m_status);

	m_list = new QListWidget(this);
	m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_list->setAlternatingRowColors(true);
	layout->addWidget(m_list, 1);

	auto *buttons = new QHBoxLayout;
	m_scan = new QPushButton(QStringLiteral("Scan Again"), this);
	QObject::connect(m_scan, &QPushButton::clicked, this, [this] { scan(); });
	buttons->addWidget(m_scan);
	m_mount = new QPushButton(QStringLiteral("Mount Phone"), this);
	QObject::connect(m_mount, &QPushButton::clicked, this, [this] { mountPhone(); });
	buttons->addWidget(m_mount);
	buttons->addStretch();
	m_close = new QPushButton(QStringLiteral("Close"), this);
	QObject::connect(m_close, &QPushButton::clicked, this, &QDialog::accept);
	buttons->addWidget(m_close);
	m_import = new QPushButton(QStringLiteral("Import Selected"), this);
	m_import->setDefault(true);
	QObject::connect(m_import, &QPushButton::clicked, this, [this] { importSelected(); });
	buttons->addWidget(m_import);
	layout->addLayout(buttons);

	scan();
}

void UsbPhoneDialog::scan()
{
	setBusy(true);
	m_status->setText(QStringLiteral("Looking for .ics files on the phone…"));
	QApplication::setOverrideCursor(Qt::WaitCursor);
	QString error;
	m_files = phoneUsbCalendarFiles(&error);
	QApplication::restoreOverrideCursor();

	m_list->clear();
	for (const UsbCalendarFile &file : m_files) {
		const QFileInfo info(file.path);
		QString when;
		if (file.modified.isValid()) {
			when = file.modified.toString(QStringLiteral("MMM d, yyyy h:mm AP"));
		}
		QString text = info.fileName();
		if (!when.isEmpty()) {
			text += QStringLiteral("  —  ") + when;
		}
		if (file.size > 0) {
			text += QStringLiteral("  (%1 KB)").arg(qMax<qint64>(1, file.size / 1024));
		}
		text += QLatin1Char('\n') + file.path;
		auto *item = new QListWidgetItem(text, m_list);
		item->setData(Qt::UserRole, file.path);
		item->setToolTip(file.path);
	}
	if (!m_files.isEmpty()) {
		m_list->setCurrentRow(0);
		m_status->setText(QStringLiteral("Found %1 calendar file%2 on the phone.")
			.arg(m_files.size())
			.arg(m_files.size() == 1 ? QString() : QStringLiteral("s")));
	} else {
		m_status->setText(error.isEmpty()
			? QStringLiteral("No phone storage is mounted.  Connect the phone by USB, choose "
				"File transfer on the phone, then choose Scan Again.")
			: error);
	}
	setBusy(false);
	m_import->setEnabled(!m_files.isEmpty());
}

void UsbPhoneDialog::mountPhone()
{
	if (m_process) {
		return;
	}
	if (QStandardPaths::findExecutable(QStringLiteral("gio")).isEmpty()) {
		m_status->setText(QStringLiteral("GIO isn't installed, so the phone can't be mounted "
			"from here.  Open the phone once in the Sniffer or Files, then choose Scan Again."));
		return;
	}
	setBusy(true);
	m_status->setText(QStringLiteral("Looking for a connected phone…"));
	m_process = new QProcess(this);
	QObject::connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
		if (!m_process) {
			return;
		}
		const QString error = m_process->errorString();
		m_process->deleteLater();
		m_process = nullptr;
		m_status->setText(QStringLiteral("Couldn't look for the phone: %1").arg(error));
		setBusy(false);
	});
	QObject::connect(m_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
		this, [this](int, QProcess::ExitStatus) {
			if (!m_process) {
				return;
			}
			const QString output = QString::fromUtf8(m_process->readAllStandardOutput())
				+ QString::fromUtf8(m_process->readAllStandardError());
			m_process->deleteLater();
			m_process = nullptr;
			const QString uri = findMtpUri(output);
			if (uri.isEmpty()) {
				m_status->setText(QStringLiteral("No phone was found.  Check that the USB "
					"cable is connected, choose “File transfer” or “Android Auto” on the "
					"phone, then try Mount Phone again or open the phone once in the "
					"Sniffer/Files."));
				setBusy(false);
				return;
			}
			m_status->setText(QStringLiteral("Mounting %1…").arg(uri));
			m_process = new QProcess(this);
			QObject::connect(m_process, &QProcess::errorOccurred, this,
				[this](QProcess::ProcessError) {
					if (!m_process) {
						return;
					}
					const QString error = m_process->errorString();
					m_process->deleteLater();
					m_process = nullptr;
					m_status->setText(QStringLiteral("Couldn't mount the phone: %1").arg(error));
					setBusy(false);
				});
			QObject::connect(m_process,
				QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
				this, [this](int, QProcess::ExitStatus) {
					if (!m_process) {
						return;
					}
					m_process->deleteLater();
					m_process = nullptr;
					scan();
				});
			m_process->start(QStringLiteral("gio"),
				{ QStringLiteral("mount"), uri });
		});
	m_process->start(QStringLiteral("gio"), { QStringLiteral("mount"), QStringLiteral("-li") });
}

void UsbPhoneDialog::importSelected()
{
	const QList<QListWidgetItem *> selected = m_list->selectedItems();
	if (selected.isEmpty()) {
		QApplication::beep();
		return;
	}
	int imported = 0;
	int skipped = 0;
	QStringList problems;
	for (QListWidgetItem *item : selected) {
		const QString path = item->data(Qt::UserRole).toString();
		QString error;
		if (m_phone->importExternalFile(path, &error)) {
			imported++;
		} else if (error.contains(QStringLiteral("already"))) {
			skipped++;
		} else if (!error.isEmpty()) {
			problems.append(QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), error));
		}
	}
	QString message = QStringLiteral("Imported %1 calendar%2.")
		.arg(imported).arg(imported == 1 ? QString() : QStringLiteral("s"));
	if (skipped > 0) {
		message += QStringLiteral("\n%1 was already imported.").arg(skipped);
	}
	if (!problems.isEmpty()) {
		message += QStringLiteral("\n\n") + problems.join(QLatin1Char('\n'));
	}
	QMessageBox::information(this, QStringLiteral("USB Phone Calendar"), message);
	m_status->setText(message.split(QLatin1Char('\n')).value(0));
}

void UsbPhoneDialog::setBusy(bool busy)
{
	m_scan->setEnabled(!busy);
	m_import->setEnabled(!busy && !m_files.isEmpty());
	m_list->setEnabled(!busy);
	m_mount->setEnabled(!busy);
}

} // namespace organizer
