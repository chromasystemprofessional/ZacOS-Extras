/* A stack window, offscreen: opening a stack file, clicking a button whose
 * script goes to the next card, the Message Box, arrow keys and Back. */

#include "cardview.h"
#include "palettes.h"
#include "pictimage.h"
#include "stackbuilder.h"
#include "zaccardwindow.h"

#include <QApplication>
#include <QBuffer>
#include <QLineEdit>
#include <QDialog>
#include <QCheckBox>
#include <QKeyEvent>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTextEdit>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>

using namespace zaccard;
using namespace zaccard::test;

static int failures = 0;
#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++; \
		} \
	} while (0)

static void putPict16(QByteArray &b, quint16 v) {
	b.append(char(v >> 8));
	b.append(char(v));
}
static void putPict32(QByteArray &b, quint32 v) {
	b.append(char(v >> 24));
	b.append(char(v >> 16));
	b.append(char(v >> 8));
	b.append(char(v));
}
static void putPictRect(QByteArray &b, int top, int left, int bottom, int right) {
	putPict16(b, quint16(qint16(top)));
	putPict16(b, quint16(qint16(left)));
	putPict16(b, quint16(qint16(bottom)));
	putPict16(b, quint16(qint16(right)));
}
/* A 2x2 24-bit PICT filled with red pixels, as a 512-byte-headed file. */
static QByteArray makeRedPict() {
	QByteArray p(512, '\0');
	putPict16(p, 0);
	putPictRect(p, 0, 0, 2, 2);
	p.append(char(0x00));
	p.append(char(0x11));
	p.append(char(0x02));
	p.append(char(0xFF));
	putPict16(p, 0x0C00);
	p.append(QByteArray(24, '\0'));
	putPict16(p, 0x009A); /* DirectBitsRect */
	putPict32(p, 0);
	putPict16(p, quint16(0x8000 | 6));
	putPictRect(p, 0, 0, 2, 2);
	putPict16(p, 0);
	putPict16(p, 0); /* packType */
	putPict32(p, 0);
	putPict32(p, 0);
	putPict32(p, 0);
	putPict16(p, 0);
	putPict16(p, 24); /* pixelSize */
	putPict16(p, 3);  /* components */
	putPict16(p, 8);  /* componentSize */
	putPict32(p, 0);
	putPict32(p, 0);
	putPict32(p, 0);
	putPictRect(p, 0, 0, 2, 2);
	putPictRect(p, 0, 0, 2, 2);
	putPict16(p, 0);
	QByteArray row;
	for (int x = 0; x < 2; x++) {
		row.append(char(0xFF));
		row.append(char(0x00));
		row.append(char(0x00));
	}
	for (int y = 0; y < 2; y++) p.append(row);
	putPict16(p, 0x00FF);
	return p;
}

static void click(QWidget *w, QPoint p) {
	QMouseEvent press(QEvent::MouseButtonPress, p, w->mapToGlobal(p), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
	QApplication::sendEvent(w, &press);
	QMouseEvent release(QEvent::MouseButtonRelease, p, w->mapToGlobal(p), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
	QApplication::sendEvent(w, &release);
}

static void key(QWidget *w, int k) {
	QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier);
	QApplication::sendEvent(w, &press);
}

static void drag(QWidget *w, QPoint from, QPoint to) {
	QMouseEvent press(QEvent::MouseButtonPress, from, w->mapToGlobal(from), Qt::LeftButton,
		Qt::LeftButton, Qt::NoModifier);
	QApplication::sendEvent(w, &press);
	QMouseEvent move(QEvent::MouseMove, to, w->mapToGlobal(to), Qt::NoButton, Qt::LeftButton,
		Qt::NoModifier);
	QApplication::sendEvent(w, &move);
	QMouseEvent release(QEvent::MouseButtonRelease, to, w->mapToGlobal(to), Qt::LeftButton,
		Qt::NoButton, Qt::NoModifier);
	QApplication::sendEvent(w, &release);
}

int main(int argc, char **argv) {
	QApplication app(argc, argv);
	QTemporaryDir dir;

	/* PICT encoding round-trips through the native decoder for both a
	 * resource body and a 512-byte-headed PICT file, including odd widths. */
	{
		QImage source(5, 3, QImage::Format_RGB32);
		for (int y = 0; y < 3; y++) {
			for (int x = 0; x < 5; x++) {
				source.setPixel(x, y, qRgb(x * 40, y * 80, (x + y) * 30));
			}
		}
		QImage solid(100, 100, QImage::Format_RGB32);
		solid.fill(qRgb(10, 20, 30));
		CHECK(encodePict(solid, false).size() < 2000);
		for (bool header : { false, true }) {
			const QByteArray encoded = encodePict(source, header);
			CHECK(!encoded.isEmpty());
			CHECK(encoded.size() == (header ? 512 : 0) + encoded.mid(header ? 512 : 0).size());
			QString error;
			const QImage decoded = decodePict(encoded, &error);
			CHECK(decoded.size() == source.size());
			if (decoded.size() == source.size()) {
				for (int y = 0; y < 3; y++) {
					for (int x = 0; x < 5; x++) {
						CHECK((decoded.pixel(x, y) & 0xFFFFFF)
							== (source.pixel(x, y) & 0xFFFFFF));
					}
				}
			}
		}
		/* QuickDraw font/glyph/reserved opcodes before the bitmap are skipped. */
		const QByteArray red = makeRedPict();
		QByteArray withExtras(512, '\0');
		putPict16(withExtras, 0);
		putPictRect(withExtras, 0, 0, 2, 2);
		withExtras.append(char(0x00));
		withExtras.append(char(0x11));
		withExtras.append(char(0x02));
		withExtras.append(char(0xFF));
		putPict16(withExtras, 0x0C00);
		withExtras.append(QByteArray(24, '\0'));
		putPict16(withExtras, 0x002C);
		putPict16(withExtras, 4);
		putPict16(withExtras, 21);
		withExtras.append(char(1));
		withExtras.append('A');
		putPict16(withExtras, 0x002E);
		putPict16(withExtras, 8);
		withExtras.append(QByteArray(8, '\0'));
		putPict16(withExtras, 0x002D);
		putPict16(withExtras, 8);
		withExtras.append(QByteArray(8, '\0'));
		putPict16(withExtras, 0x0092);
		putPict16(withExtras, 4);
		withExtras.append(QByteArray(4, '\0'));
		withExtras.append(red.mid(552));
		QString extraError;
		const QImage extras = decodePict(withExtras, &extraError);
		CHECK(extras.size() == QSize(2, 2));
		if (extras.size() == QSize(2, 2)) {
			CHECK((extras.pixel(0, 0) & 0xFFFFFF) == 0xFF0000);
		}

		/* CompressedQuickTime (0x8200) with an embedded JPEG image. */
		QImage qtSource(8, 8, QImage::Format_RGB32);
		qtSource.fill(qRgb(220, 20, 20));
		QByteArray jpeg;
		QBuffer jpegBuffer(&jpeg);
		CHECK(jpegBuffer.open(QIODevice::WriteOnly));
		CHECK(qtSource.save(&jpegBuffer, "JPEG", 95));
		jpegBuffer.close();
		if (!jpeg.isEmpty()) {
			QByteArray payload;
			auto p16 = [&payload](quint16 v) {
				payload.append(char(v >> 8)); payload.append(char(v));
			};
			auto p32 = [&payload](quint32 v) {
				payload.append(char(v >> 24)); payload.append(char(v >> 16));
				payload.append(char(v >> 8)); payload.append(char(v));
			};
			p16(1); /* version */
			payload.append(QByteArray(36, '\0')); /* matrix */
			p32(0); /* matte size */
			payload.append(QByteArray(8, '\0')); /* matte rect */
			p16(0); /* transfer mode */
			p16(0); p16(0); p16(8); p16(8); /* srcRect */
			p32(0); /* accuracy */
			p32(0); /* mask size */
			p32(86); /* idsc size */
			payload.append("jpeg", 4);
			payload.append(QByteArray(8, '\0'));
			p16(0); p16(0); /* version, revision */
			payload.append(QByteArray(4, '\0')); /* vendor */
			p32(0); p32(0); /* qualities */
			p16(8); p16(8); /* dimensions */
			p32(0x00480000); p32(0x00480000); /* resolution */
			p32(quint32(jpeg.size())); /* data size */
			p16(1); /* frame count */
			payload.append(QByteArray(32, '\0')); /* Str31 name */
			p16(24); /* depth */
			p16(0xFFFF); /* no color table */
			payload.append(jpeg);
			QByteArray qt(512, '\0');
			putPict16(qt, 0);
			putPictRect(qt, 0, 0, 8, 8);
			qt.append(char(0x00)); qt.append(char(0x11));
			qt.append(char(0x02)); qt.append(char(0xFF));
			putPict16(qt, 0x0C00);
			qt.append(QByteArray(24, '\0'));
			putPict16(qt, 0x8200);
			putPict32(qt, quint32(payload.size()));
			qt.append(payload);
			if (payload.size() % 2) qt.append('\0');
			putPict16(qt, 0x00FF);
			QString qtError;
			const QImage decodedQt = decodePict(qt, &qtError);
			CHECK(decodedQt.size() == QSize(8, 8));
			if (decodedQt.size() == QSize(8, 8)) {
				CHECK(qRed(decodedQt.pixel(4, 4)) > 180);
				CHECK(qGreen(decodedQt.pixel(4, 4)) < 80);
			}
		}
	}

	/* HyperCard sends startUp once to the first visible stack at launch
	 * (not to stacks opened later); Click Me relies on this to initialise
	 * globals such as `showing`. */
	{
		StackOptions options;
		options.stackScript = "on startUp\r  put \"started\" into field 1\rend startUp";
		const Bytes startupBytes = buildStack(options);
		const QString startupPath = dir.path() + "/Startup.stack";
		QFile startupFile(startupPath);
		CHECK(startupFile.open(QIODevice::WriteOnly));
		startupFile.write(reinterpret_cast<const char *>(startupBytes.data()),
			qint64(startupBytes.size()));
		startupFile.close();
		ZacCardWindow *startup = ZacCardWindow::open(startupPath);
		CHECK(startup != nullptr);
		if (startup) {
			const Part &field = startup->background().parts[0];
			CHECK(startup->text(startup->partRef(field, true)) == "started");
			startup->close();
			QApplication::processEvents();
		}
	}

	/* Field scroll is a readable property in pixels, and arithmetic after
	 * the object reference stays outside it: "get the scroll of bg fld
	 * 1 + 26" must mean field 1 plus 26, as History of Psychology uses it. */
	{
		StackOptions options;
		options.stackScript =
			"on openStack\r"
			"  set the scroll of bg fld \"Title\" to 26\r"
			"  get the scroll of bg fld 1 + 26\r"
			"  put it into field 1\r"
			"end openStack";
		const Bytes scrollBytes = buildStack(options);
		const QString scrollPath = dir.path() + "/Scroll.stack";
		QFile scrollFile(scrollPath);
		CHECK(scrollFile.open(QIODevice::WriteOnly));
		scrollFile.write(reinterpret_cast<const char *>(scrollBytes.data()),
			qint64(scrollBytes.size()));
		scrollFile.close();
		ZacCardWindow *scroll = ZacCardWindow::open(scrollPath);
		CHECK(scroll != nullptr);
		if (scroll) {
			const Part &field = scroll->background().parts[0];
			CHECK(scroll->text(scroll->partRef(field, true)) == "52");
			scroll->close();
			QApplication::processEvents();
		}
	}

	/* Button families: hilite is exclusive within a family, set hilite
	 * clears the rest, clicking an autoHilite family button selects it, and
	 * selectedButton reads it back as a descriptor in property and
	 * function forms (HyperCard 2.4 Reference p. 334, p. 379/405). */
	{
		StackOptions options;
		options.stackScript = "on openStack\rend openStack";
		options.firstCardScript = "on mouseUp\rend mouseUp";
		options.extraFirstCardParts = {
			{ true, 9, 0, { 20, 350, 50, 420 }, 0, 0x25, 0, "Alpha", "" },
			{ true, 10, 0, { 20, 440, 50, 500 }, 0, 0x25, 0, "Beta", "" },
		};
		options.extraBackgroundParts = {
			{ true, 8, 0, { 60, 20, 90, 100 }, 0, 0x27, 0, "Back", "" },
		};
		const Bytes familyBytes = buildStack(options);
		const QString familyPath = dir.path() + "/Families.stack";
		QFile familyFile(familyPath);
		CHECK(familyFile.open(QIODevice::WriteOnly));
		familyFile.write(reinterpret_cast<const char *>(familyBytes.data()),
			qint64(familyBytes.size()));
		familyFile.close();
		ZacCardWindow *families = ZacCardWindow::open(familyPath);
		CHECK(families != nullptr);
		if (families) {
			CHECK(families->runMessageBox("the selectedButton of card family 5").ok);
			CHECK(families->runMessageBox("the selectedButton of card family 5").value.empty());
			CHECK(families->runMessageBox("set the hilite of card button \"Alpha\" to true").ok);
			CHECK(families->runMessageBox("the selectedButton of card family 5").value
				== "card button \"Alpha\"");
			CHECK(families->runMessageBox("the selectedButton of family 5").value
				== "card button \"Alpha\"");
			CHECK(families->runMessageBox("selectedButton(5)").value
				== "card button \"Alpha\"");
			CHECK(families->runMessageBox("selectedButton(card family 5)").value
				== "card button \"Alpha\"");
			CHECK(families->runMessageBox("set the hilite of card button \"Beta\" to true").ok);
			CHECK(families->runMessageBox("the hilite of card button \"Alpha\"").value == "false");
			CHECK(families->runMessageBox("the selectedButton of card family 5").value
				== "card button \"Beta\"");
			click(families->cardView(), QPoint(380, 30));
			CHECK(families->runMessageBox("the selectedButton of card family 5").value
				== "card button \"Alpha\"");
			CHECK(families->runMessageBox("the hilite of card button \"Beta\"").value == "false");

			/* Assigning a family turns autoHilite on; going back to 0
			 * restores the previous autoHilite setting. */
			CHECK(families->runMessageBox("set the family of card button \"Alpha\" to 0").ok);
			CHECK(families->runMessageBox("set the autoHilite of card button \"Alpha\" to false").ok);
			CHECK(families->runMessageBox("set the family of card button \"Alpha\" to 6").ok);
			CHECK(families->runMessageBox("the autoHilite of card button \"Alpha\"").value == "true");
			CHECK(families->runMessageBox("set the family of card button \"Alpha\" to 0").ok);
			CHECK(families->runMessageBox("the autoHilite of card button \"Alpha\"").value == "false");

			/* Background families report their background-button descriptor. */
			CHECK(families->runMessageBox("set the family of bg btn \"Next\" to 7").ok);
			CHECK(families->runMessageBox("the autoHilite of bg btn \"Next\"").value == "true");
			CHECK(families->runMessageBox("set the hilite of bg btn \"Next\" to true").ok);
			CHECK(families->runMessageBox("the selectedButton of bg family 7").value
				== "bkgnd button \"Next\"");
			CHECK(families->runMessageBox("selectedButton(bg family 7)").value
				== "bkgnd button \"Next\"");
			CHECK(families->runMessageBox("selectedButton(7)").value.empty());
			CHECK(families->runMessageBox("set the hilite of bg btn \"Back\" to true").ok);
			CHECK(families->runMessageBox("the hilite of bg btn \"Next\"").value == "false");
			CHECK(families->runMessageBox("the selectedButton of bg family 7").value
				== "bkgnd button \"Back\"");
			families->close();
			QApplication::processEvents();
		}
	}

	/* A scripted "click at loc of ..." presses a button (History of
	 * Psychology's Travel button uses it for its Time Machine easter egg). */
	{
		StackOptions options;
		options.stackScript =
			"on openStack\r"
			"  click at loc of bg btn \"Next\"\r"
			"end openStack";
		const Bytes clickAtBytes = buildStack(options);
		const QString clickAtPath = dir.path() + "/ClickAt.stack";
		QFile clickAtFile(clickAtPath);
		CHECK(clickAtFile.open(QIODevice::WriteOnly));
		clickAtFile.write(reinterpret_cast<const char *>(clickAtBytes.data()),
			qint64(clickAtBytes.size()));
		clickAtFile.close();
		ZacCardWindow *clicked = ZacCardWindow::open(clickAtPath);
		CHECK(clicked != nullptr);
		if (clicked) {
			CHECK(clicked->currentCard() == 1);
			clicked->close();
			QApplication::processEvents();
		}
	}

	/* start using stack: a sibling library supplies stack-script handlers,
	 * XCMDs and snd resources; the hidden library joins stacksInUse and
	 * leaves the message path on stop using. */
	{
		StackOptions libOptions;
		libOptions.stackScript =
			"on libGreet\r  put \"from library\" into field 1\rend libGreet\r"
			"on libName\r  put the short name of me into field 1\rend libName";
		const Bytes libBytes = buildStack(libOptions);
		const QString libPath = dir.path() + "/HelperLib";
		QFile libFile(libPath);
		CHECK(libFile.open(QIODevice::WriteOnly));
		libFile.write(reinterpret_cast<const char *>(libBytes.data()), qint64(libBytes.size()));
		libFile.close();
		ResourceFork fork;
		fork.set(fourCC("XCMD"), 400, "FPlay",
			Bytes{ 'F', 'a', 'r', 'a', 'l', 'l', 'o', 'n', ' ', 'C', 'o', 'm', 'p',
				'u', 't', 'i', 'n', 'g', 0 });
		/* A tiny uncompressed format-2 `snd ` resource. */
		const Bytes click = {
			0x00, 0x02, 0x00, 0x00, 0x00, 0x01,
			0x80, 0x50, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0E,
			0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08,
			0x56, 0xEE, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00, 0x00, 0x3C,
			0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80
		};
		fork.set(fourCC("snd "), 128, "click", click);
		std::string forkError;
		const Bytes libFork = fork.serialize(forkError);
		CHECK(forkError.empty());
		CHECK(QDir(dir.path()).mkpath(".rsrc"));
		QFile rsrcFile(dir.path() + "/.rsrc/HelperLib");
		CHECK(rsrcFile.open(QIODevice::WriteOnly));
		rsrcFile.write(reinterpret_cast<const char *>(libFork.data()), qint64(libFork.size()));
		rsrcFile.close();

		StackOptions userOptions;
		userOptions.stackScript =
			"on openStack\r"
			"  get the stacksInUse\r"
			"  if \"HelperLib\" is not in it then start using stack \"HelperLib\"\r"
			"  libGreet\r"
			"end openStack";
		const Bytes userBytes = buildStack(userOptions);
		const QString userPath = dir.path() + "/LibraryUser.stack";
		QFile userFile(userPath);
		CHECK(userFile.open(QIODevice::WriteOnly));
		userFile.write(reinterpret_cast<const char *>(userBytes.data()), qint64(userBytes.size()));
		userFile.close();
		ZacCardWindow *user = ZacCardWindow::open(userPath);
		CHECK(user != nullptr);
		if (user) {
			const Part &field = user->background().parts[0];
			CHECK(user->text(user->partRef(field, true)) == "from library");
			const std::string inUse = user->runMessageBox("the stacksInUse").value;
			CHECK(inUse.find("HelperLib") != std::string::npos);
			const hypertalk::Result named = user->sendMessage(user->thisCard(), "libName", {}, true);
			CHECK(named.ok && named.handled);
			CHECK(user->text(user->partRef(field, true)) == "HelperLib");
			CHECK(user->hasExternal("fplay", false));
			const hypertalk::Result played = user->runMessageBox("fplay \"click\"");
			CHECK(played.ok);
			CHECK(played.error.empty());
			const hypertalk::Result stopped = user->runMessageBox("stop using stack \"HelperLib\"");
			CHECK(stopped.ok);
			QApplication::processEvents();
			QApplication::processEvents();
			CHECK(user->runMessageBox("the stacksInUse").value.empty());
			CHECK(!user->hasExternal("fplay", false));
			const hypertalk::Result gone = user->sendMessage(user->thisCard(), "libGreet", {}, true);
			CHECK(gone.ok && !gone.handled);
			user->close();
			QApplication::processEvents();
		}
	}

	/* Expanded Books library: the book finds The Library from its long name,
	 * starts using it, gets MacRoman CSTR scripts with getStr, navigates with
	 * goPage and builds its Books menu from return-separated items. */
	{
		StackOptions libOptions;
		libOptions.stackScript =
			"on goPage which\r  do getStr(\"goPageCSTR\")\rend goPage";
		const Bytes libBytes = buildStack(libOptions);
		const QString libPath = dir.path() + "/The Library";
		QFile libFile(libPath);
		CHECK(libFile.open(QIODevice::WriteOnly));
		libFile.write(reinterpret_cast<const char *>(libBytes.data()), qint64(libBytes.size()));
		libFile.close();
		ResourceFork fork;
		/* MacRoman not-equal (0xAD) must survive getStr as raw script text. */
		const std::string cstr = "if which \xAD \"\" then go card (round(which))";
		fork.set(fourCC("CSTR"), 10842, "goPageCSTR", Bytes(cstr.begin(), cstr.end()));
		fork.set(fourCC("XFCN"), 830, "GetStr", Bytes{ 0 });
		std::string forkError;
		const Bytes libFork = fork.serialize(forkError);
		CHECK(forkError.empty());
		QFile rsrcFile(dir.path() + "/.rsrc/The Library");
		CHECK(rsrcFile.open(QIODevice::WriteOnly));
		rsrcFile.write(reinterpret_cast<const char *>(libFork.data()), qint64(libFork.size()));
		rsrcFile.close();

		StackOptions bookOptions;
		bookOptions.extraFirstCardParts.push_back(
			{ true, 5, 3, { 10, 10, 30, 60 }, 0, 0, 0, "Go Page",
				"on mouseUp\r  goPage 2\rend mouseUp" });
		bookOptions.stackScript =
			"on openStack\r"
			"  if not StackInUse(\"The Library\") then start using stack GetStackPath()&\"The Library\"\r"
			"  put the number of cards in bg \"Main\" into field 1\r"
			"end openStack\r"
			"function GetStackPath\r"
			"  get long name of this stack\r"
			"  delete word 1 of it\r"
			"  delete char 1 of it\r"
			"  delete last char of it\r"
			"  set itemdelimiter to \":\"\r"
			"  delete last item of it\r"
			"  set itemdelimiter to \",\"\r"
			"  return it&\":\"\r"
			"end GetStackPath\r"
			"function StackInUse sn\r"
			"  put the itemdelimiter into id\r"
			"  put the stacksinuse into siu\r"
			"  put false into b\r"
			"  set itemdelimiter to \":\"\r"
			"  repeat with x = 1 to the number of lines in siu\r"
			"    put (sn = last item of line x of siu) into b\r"
			"    if b then exit repeat\r"
			"  end repeat\r"
			"  set itemdelimiter to id\r"
			"  return b\r"
			"end StackInUse\r"
			"on testSort\r"
			"  put \"3,1,2\" into x\r"
			"  sort items of x numeric\r"
			"  put x into bg fld 1\r"
			"end testSort\r"
			"on testWindowVar\r"
			"  put \"window \" & quote & \"Message Watcher\" & quote into what\r"
			"  set visible of what to true\r"
			"end testWindowVar\r"
			"on testPushPop\r"
			"  push cd\r"
			"  go stack \"The Library\"\r"
			"  pop cd\r"
			"end testPushPop";
		const Bytes bookBytes = buildStack(bookOptions);
		const QString bookPath = dir.path() + "/Expanded Book";
		QFile bookFile(bookPath);
		CHECK(bookFile.open(QIODevice::WriteOnly));
		bookFile.write(reinterpret_cast<const char *>(bookBytes.data()), qint64(bookBytes.size()));
		bookFile.close();
		/* A home-directory stack can have a mount root like /home/me while
		 * its colon path starts at / ("...:me:Desktop:Book").  Make the
		 * volume root disagree with the filesystem root, as on the desktop. */
		const QByteArray oldVolumeRoot = qgetenv("ZACCARD_XCMD_VOLUME_ROOT");
		const QByteArray fakeVolumeRoot = QFile::encodeName(dir.path() + "/fake-volume-root");
		qputenv("ZACCARD_XCMD_VOLUME_ROOT", fakeVolumeRoot);
		ZacCardWindow *book = ZacCardWindow::open(bookPath);
		CHECK(book != nullptr);
		if (book) {
			const Part &field = book->background().parts[0];
			CHECK(book->text(book->partRef(field, true)) == "2");
			CHECK(book->runMessageBox("the short id of this card").value == "1000");
			CHECK(book->runMessageBox("the checkmark of menuitem \"Tool Palette\" of menu \"Missing\"").value
				== "false");
			CHECK(ZacCardWindow::active() == book);
			const Part *goPageButton = nullptr;
			for (const Part &part : book->card().parts) {
				if (part.name == "Go Page") goPageButton = &part;
			}
			CHECK(goPageButton != nullptr);
			if (!goPageButton) return 1;
			/* Click the button itself, as a reader using the book would. */
			CHECK(book->clickAt((goPageButton->rect.left + goPageButton->rect.right) / 2,
				(goPageButton->rect.top + goPageButton->rect.bottom) / 2));
			CHECK(book->currentCard() == 1);
			hypertalk::Result r = book->runMessageBox("goPage 1");
			CHECK(r.ok && r.error.empty());
			CHECK(book->currentCard() == 0);
			const hypertalk::ObjectRef stackRef{ hypertalk::ObjectRef::Kind::Stack, false, 0, 0 };
			r = book->sendMessage(stackRef, "testSort", {}, true);
			CHECK(r.ok && r.handled);
			CHECK(book->text(book->partRef(field, true)) == "1,2,3");
			r = book->sendMessage(stackRef, "testWindowVar", {}, true);
			CHECK(r.ok && r.handled);
			CHECK(book->runMessageBox("the visible of window \"Message Watcher\"").value == "true");
			/* The library's registration script pushes the book card, visits
			 * The Library, then pops back to the book window. */
			r = book->sendMessage(stackRef, "testPushPop", {}, true);
			CHECK(r.ok && r.handled);
			CHECK(ZacCardWindow::active() == book);
			CHECK(book->currentCard() == 0);
			bool libraryVisible = false;
			for (QWidget *top : QApplication::topLevelWidgets()) {
				if (top->windowTitle() == "The Library" && top->isVisible()) libraryVisible = true;
			}
			CHECK(!libraryVisible);
			CHECK(book->runMessageBox("create menu \"Books\"").ok);
			CHECK(book->runMessageBox(
				"put \"Tool Palette\" & return & \"-\" & return & \"Large Print\" into menu \"Books\"").ok);
			CHECK(book->runMessageBox("the number of menuitems in menu \"Books\"").value == "2");
			CHECK(book->runMessageBox(
				"put menu \"Books\" into bg fld 1").ok);
			CHECK(book->text(book->partRef(field, true)) == "Tool Palette\r-\rLarge Print");
			CHECK(book->runMessageBox(
				"set the checkmark of menuitem \"Tool Palette\" of menu \"Books\" to true").ok);
			CHECK(book->runMessageBox(
				"the checkmark of menuitem \"Tool Palette\" of menu \"Books\"").value == "true");
			CHECK(book->runMessageBox(
				"delete menuitem \"Large Print\" of menu \"Books\"").ok);
			CHECK(book->runMessageBox(
				"there is a menuitem \"Large Print\" of menu \"Books\"").value == "false");
			CHECK(book->runMessageBox("stop using stack \"The Library\"").ok);
			book->close();
			QApplication::processEvents();
		}
		if (oldVolumeRoot.isEmpty()) qunsetenv("ZACCARD_XCMD_VOLUME_ROOT");
		else qputenv("ZACCARD_XCMD_VOLUME_ROOT", oldVolumeRoot);
	}

	const Bytes bytes = buildStack();
	/* A stack on a read-only volume can be changed in memory by its scripts,
	 * but closing it must not try to save and trap the user on an alert. */
	{
		const QString readOnlyPath = dir.path() + "/ReadOnly.stack";
		QFile file(readOnlyPath);
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(reinterpret_cast<const char *>(bytes.data()), qint64(bytes.size()));
		file.close();
		CHECK(QFile::setPermissions(readOnlyPath, QFileDevice::ReadOwner
			| QFileDevice::ReadGroup | QFileDevice::ReadOther));
		ZacCardWindow *readOnly = ZacCardWindow::open(readOnlyPath);
		CHECK(readOnly != nullptr);
		if (readOnly) {
			readOnly->touch();
			CHECK(readOnly->modified());
			bool sawAlert = false;
			QTimer alertCloser;
			alertCloser.setSingleShot(true);
			QObject::connect(&alertCloser, &QTimer::timeout, [&sawAlert] {
				for (QWidget *top : QApplication::topLevelWidgets()) {
					if (auto *box = qobject_cast<QMessageBox *>(top)) {
						sawAlert = true;
						box->reject();
					}
				}
			});
			alertCloser.start(50);
			CHECK(readOnly->close());
			QApplication::processEvents();
			alertCloser.stop();
			CHECK(!sawAlert);
		}
		QFile untouched(readOnlyPath);
		CHECK(untouched.open(QIODevice::ReadOnly));
		CHECK(untouched.readAll() == QByteArray(reinterpret_cast<const char *>(bytes.data()),
			qsizetype(bytes.size())));
	}

	/* push card / pop card crosses stack windows: Help's Back button uses
	 * it to return from Help to Wonder's Main Menu card. */
	{
		const QString pathA = dir.path() + "/PushA.stack";
		const QString pathB = dir.path() + "/PushB.stack";
		for (const QString &path : { pathA, pathB }) {
			QFile file(path);
			CHECK(file.open(QIODevice::WriteOnly));
			file.write(reinterpret_cast<const char *>(bytes.data()), qint64(bytes.size()));
			file.close();
		}
		ZacCardWindow *a = ZacCardWindow::open(pathA);
		CHECK(a != nullptr);
		if (a) {
			a->goToCard(1);
			CHECK(a->currentCard() == 1);
			CHECK(a->runMessageBox("push card").ok);
			ZacCardWindow *b = ZacCardWindow::open(pathB);
			CHECK(b != nullptr);
			if (b) {
				CHECK(ZacCardWindow::active() == b);
				CHECK(b->runMessageBox("pop card").ok);
				CHECK(ZacCardWindow::active() == a);
				CHECK(a->currentCard() == 1);
				b->close();
				QApplication::processEvents();
			}
			a->close();
			QApplication::processEvents();
		}
	}

	/* Escape in browse mode sends HyperCard's `escape` message; Pyramids'
	 * Home stack uses it for the quit confirmation. */
	{
		StackOptions options;
		options.stackScript = "on openStack\r  beep\rend openStack\r"
			"on escape\r  put \"escaped\" into field 1\rend escape";
		const Bytes escapeBytes = buildStack(options);
		const QString escapePath = dir.path() + "/Escape.stack";
		QFile file(escapePath);
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(reinterpret_cast<const char *>(escapeBytes.data()), qint64(escapeBytes.size()));
		file.close();
		ZacCardWindow *esc = ZacCardWindow::open(escapePath);
		CHECK(esc != nullptr);
		if (esc) {
			key(esc->cardView(), Qt::Key_Escape);
			CHECK(esc->text(esc->partRef(esc->background().parts[0], true)) == "escaped");
			esc->close();
			QApplication::processEvents();
		}
	}

	/* keyDown reaches the current card with the typed character. */
	{
		StackOptions options;
		options.stackScript = "on keyDown whichKey\r  put whichKey into field 1\rend keyDown";
		const Bytes keyBytes = buildStack(options);
		const QString keyPath = dir.path() + "/KeyDown.stack";
		QFile file(keyPath);
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(reinterpret_cast<const char *>(keyBytes.data()), qint64(keyBytes.size()));
		file.close();
		ZacCardWindow *keys = ZacCardWindow::open(keyPath);
		CHECK(keys != nullptr);
		if (keys) {
			QKeyEvent press(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, QStringLiteral("a"));
			QApplication::sendEvent(keys->cardView(), &press);
			CHECK(keys->text(keys->partRef(keys->background().parts[0], true)) == "a");
			keys->close();
			QApplication::processEvents();
		}
	}

	/* `repeat until the mouseClick` waits for a real click, as People at
	 * Leisure's loading panel does, then carries on. */
	{
		StackOptions options;
		options.firstCardScript = "on closeCard\rend closeCard";
		options.stackScript =
			"on openStack\r"
			"  repeat until the mouseClick\r"
			"  end repeat\r"
			"  put \"clicked\" into field 1\r"
			"end openStack";
		const Bytes clickBytes = buildStack(options);
		const QString clickPath = dir.path() + "/ClickWait.stack";
		QFile file(clickPath);
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(reinterpret_cast<const char *>(clickBytes.data()), qint64(clickBytes.size()));
		file.close();
		QTimer::singleShot(100, [] {
			for (QWidget *top : QApplication::topLevelWidgets()) {
				auto *w = dynamic_cast<ZacCardWindow *>(top);
				if (w && w->windowTitle().startsWith("ClickWait")) {
					click(w->cardView(), QPoint(250, 150));
					return;
				}
			}
		});
		ZacCardWindow *waiter = ZacCardWindow::open(clickPath);
		CHECK(waiter != nullptr);
		if (waiter) {
			const Part &field = waiter->background().parts[0];
			CHECK(waiter->text(waiter->partRef(field, true)) == "clicked");
			waiter->close();
			QApplication::processEvents();
		}
	}

	/* The Picture command records its window so setting its rect and
	 * visibility (People at Leisure's openCard) succeeds without an error. */
	{
		StackOptions options;
		options.stackScript =
			"on openStack\r"
			"  picture \"CD:Thumbs:One.PICT\",file,rect,false,32\r"
			"  set the rect of window \"One.PICT\" to \"10,20,30,40\"\r"
			"  set the visible of window \"One.PICT\" to true\r"
			"  put the rect of window \"One.PICT\" into temp\r"
			"  put temp & \"/\" & the visible of window \"One.PICT\" into field 1\r"
			"end openStack";
		const Bytes pictureBytes = buildStack(options);
		const QString picturePath = dir.path() + "/PictureWindow.stack";
		QFile file(picturePath);
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(reinterpret_cast<const char *>(pictureBytes.data()), qint64(pictureBytes.size()));
		file.close();
		ZacCardWindow *pict = ZacCardWindow::open(picturePath);
		CHECK(pict != nullptr);
		if (pict) {
			const Part &field = pict->background().parts[0];
			CHECK(pict->text(pict->partRef(field, true)) == "10,20,30,40/true");
			pict->close();
			QApplication::processEvents();
		}
	}

	/* Picture-command windows decode and draw PICT files: `rect` style is
	 * a borderless overlay in card coordinates, while `zoom` opens a
	 * separate viewer window whose close sends closePicture. */
	{
		QTemporaryDir pictDir;
		const QString imagePath = pictDir.path() + "/Red.PICT";
		QFile imageFile(imagePath);
		CHECK(imageFile.open(QIODevice::WriteOnly));
		const QByteArray pict = makeRedPict();
		imageFile.write(pict);
		imageFile.close();
		StackOptions options;
		options.stackScript =
			"on openStack\r"
			"  picture \"" + imagePath.toStdString() + "\",file,rect,false,32\r"
			"  set the rect of window \"Red.PICT\" to \"10,20,14,24\"\r"
			"  set the visible of window \"Red.PICT\" to true\r"
			"end openStack\r"
			"on closePicture\r"
			"  put \"closed\" into field 1\r"
			"end closePicture";
		const Bytes pictureBytes = buildStack(options);
		const QString picturePath = dir.path() + "/PictureDraw.stack";
		QFile file(picturePath);
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(reinterpret_cast<const char *>(pictureBytes.data()), qint64(pictureBytes.size()));
		file.close();
		ZacCardWindow *pictWin = ZacCardWindow::open(picturePath);
		CHECK(pictWin != nullptr);
		if (pictWin) {
			CHECK(pictWin->pictureWindows().size() == 1);
			if (!pictWin->pictureWindows().empty()) {
				const ZacPictureWindow &pw = *pictWin->pictureWindows()[0];
				CHECK(pw.style == "rect");
				CHECK(pw.visible);
				CHECK(pw.image.width() == 2 && pw.image.height() == 2);
				CHECK(pw.image.pixelColor(0, 0) == QColor(255, 0, 0));
			}
			QApplication::processEvents();
			const QImage shown = pictWin->cardView()->grab().toImage().convertToFormat(QImage::Format_RGB32);
			CHECK(shown.pixel(11, 21) == qRgb(255, 0, 0));
			CHECK(shown.pixel(10, 20) == qRgb(0, 0, 0));
			pictWin->hideWindow("Red.PICT");
			CHECK(!pictWin->windowVisible("Red.PICT"));
			const QImage hidden = pictWin->cardView()->grab().toImage().convertToFormat(QImage::Format_RGB32);
			CHECK(hidden.pixel(11, 21) != qRgb(255, 0, 0));
			pictWin->showWindow("Red.PICT");
			CHECK(pictWin->windowVisible("Red.PICT"));
			/* Showing the same picture name in the same style reuses its
			 * window; a different style still opens a separate viewer. */
			CHECK(pictWin->showPicture(fromQString(imagePath), "file",
				"rect", true, 0, false).empty());
			CHECK(pictWin->pictureWindows().size() == 1);
			const std::string zoomError = pictWin->showPicture(fromQString(imagePath), "file",
				"zoom", true, 0, false);
			CHECK(zoomError.empty());
			CHECK(pictWin->pictureWindows().size() == 2);
			QWidget *viewer = nullptr;
			for (QWidget *top : QApplication::topLevelWidgets()) {
				if (top->windowTitle() == "Red.PICT" && top->isVisible()) viewer = top;
			}
			CHECK(viewer != nullptr);
			if (viewer) {
				viewer->close();
				QApplication::processEvents();
				QApplication::processEvents();
				CHECK(pictWin->text(pictWin->partRef(pictWin->background().parts[0], true)) == "closed");
			}
			pictWin->close();
			QApplication::processEvents();
		}
	}

	/* Going to another stack window's next card must not send closeCard to
	 * that window's old card: it was already closed when the window stopped
	 * being active.  Pyramids' Home caches `whichOne` this way. */
	{
		StackOptions options;
		options.secondCardName = "Two";
		options.stackScript =
			"on openStack\r  beep\rend openStack\r"
			"function crossValue\r  global crossFlag\r  return crossFlag\rend crossValue";
		options.firstCardScript =
			"on closeCard\r  global crossFlag\r  put \"CLOSED\" into crossFlag\rend closeCard";
		options.secondCardScript =
			"on openCard\r  global crossFlag\r  if crossFlag is empty then\r"
			"    put \"OPENED\" into crossFlag\r  else\r"
			"    put \"CLOSED\" into crossFlag\r  end if\rend openCard";
		const Bytes crossBytes = buildStack(options);
		const QString crossA = dir.path() + "/CrossA.stack";
		QFile fileA(crossA);
		CHECK(fileA.open(QIODevice::WriteOnly));
		fileA.write(reinterpret_cast<const char *>(crossBytes.data()), qint64(crossBytes.size()));
		fileA.close();
		const QString crossB = dir.path() + "/CrossB.stack";
		QFile fileB(crossB);
		CHECK(fileB.open(QIODevice::WriteOnly));
		StackOptions bOptions;
		bOptions.stackScript =
			"on closeStack\r  global crossStackDest\r  put the destination into crossStackDest\rend closeStack\r"
			"on suspendStack\r  global crossSuspendDest\r  put destination() into crossSuspendDest\rend suspendStack\r"
			"function crossStackDestValue\r  global crossStackDest\r  return crossStackDest\rend crossStackDestValue\r"
			"function crossSuspendDestValue\r  global crossSuspendDest\r  return crossSuspendDest\rend crossSuspendDestValue";
		bOptions.firstCardScript =
			"on closeCard\r  global crossDest\r  put the destination into crossDest\rend closeCard\r"
			"function crossCardDest\r  global crossDest\r  return crossDest\rend crossCardDest";
		const Bytes bBytes = buildStack(bOptions);
		fileB.write(reinterpret_cast<const char *>(bBytes.data()), qint64(bBytes.size()));
		fileB.close();
		ZacCardWindow *a = ZacCardWindow::open(crossA);
		CHECK(a != nullptr);
		if (a) {
			CHECK(a->currentCard() == 0);
			QString expectedA = crossA;
			expectedA.replace('/', ':');
			CHECK(a->runMessageBox("the destination").value == expectedA.toStdString());
			CHECK(a->runMessageBox("destination()").value == expectedA.toStdString());
			ZacCardWindow *b = ZacCardWindow::open(crossB);
			CHECK(b != nullptr);
			if (b) {
				QString expectedB = crossB;
				expectedB.replace('/', ':');
				CHECK(b->runMessageBox("go to card \"Two\" of stack \"CrossA\" in a new window").ok);
				CHECK(ZacCardWindow::active() == a);
				CHECK(a->currentCard() == 1);
				CHECK(a->runMessageBox("put crossValue() into msg").ok);
				CHECK(MessageBox::instance()->text() == "OPENED");
				CHECK(b->runMessageBox("crossCardDest()").value == expectedA.toStdString());
				CHECK(b->runMessageBox("crossStackDestValue()").value == expectedA.toStdString());
				CHECK(b->runMessageBox("crossSuspendDestValue()").value == expectedA.toStdString());
				CHECK(b->runMessageBox("the destination").value == expectedB.toStdString());
				b->close();
				QApplication::processEvents();
			}
			a->close();
			QApplication::processEvents();
		}
	}

	/* Object references reach fields in another open stack window. */
	{
		const QString objAPath = dir.path() + "/CrossObjA.stack";
		const QString objBPath = dir.path() + "/CrossObjB.stack";
		for (const QString &filePath : { objAPath, objBPath }) {
			const Bytes data = buildStack();
			QFile file(filePath);
			CHECK(file.open(QIODevice::WriteOnly));
			file.write(reinterpret_cast<const char *>(data.data()), qint64(data.size()));
			file.close();
		}
		ZacCardWindow *objA = ZacCardWindow::open(objAPath);
		ZacCardWindow *objB = objA ? ZacCardWindow::open(objBPath) : nullptr;
		CHECK(objA != nullptr && objB != nullptr);
		if (objA && objB) {
			CHECK(objB->runMessageBox("put bg fld \"Title\" of cd 1 of stack \"CrossObjA\" into msg").ok);
			CHECK(MessageBox::instance()->text() == "First card");
			CHECK(objB->runMessageBox("put \"From B\" into bg fld \"Title\" of cd 1 of stack \"CrossObjA\"").ok);
			CHECK(objA->runMessageBox("put bg fld \"Title\" into msg").ok);
			CHECK(MessageBox::instance()->text() == "From B");
			objB->close();
			QApplication::processEvents();
			objA->close();
			QApplication::processEvents();
		}
	}

	/* Going to another stack by name sends closeStack with the target's
	 * path in `the destination`, then restores the current stack path. */
	{
		StackOptions leave;
		leave.stackScript =
			"on closeStack\r  global leaveDest\r  put the destination into leaveDest\rend closeStack\r"
			"function leaveDestValue\r  global leaveDest\r  return leaveDest\rend leaveDestValue";
		const QString leavePath = dir.path() + "/LeaveA.stack";
		const QString targetPath = dir.path() + "/GoTarget.stack";
		for (const auto &[filePath, options] : {
				std::pair<QString, StackOptions>{ leavePath, leave },
				std::pair<QString, StackOptions>{ targetPath, StackOptions{} } }) {
			const Bytes data = buildStack(options);
			QFile file(filePath);
			CHECK(file.open(QIODevice::WriteOnly));
			file.write(reinterpret_cast<const char *>(data.data()), qint64(data.size()));
			file.close();
		}
		ZacCardWindow *leaving = ZacCardWindow::open(leavePath);
		CHECK(leaving != nullptr);
		if (leaving) {
			QString expectedTarget = targetPath;
			expectedTarget.replace('/', ':');
			CHECK(leaving->runMessageBox("go stack \"GoTarget\"").ok);
			CHECK(ZacCardWindow::active() != leaving);
			CHECK(leaving->runMessageBox("leaveDestValue()").value == expectedTarget.toStdString());
			ZacCardWindow *target = ZacCardWindow::active();
			if (target && target != leaving) target->close();
			QApplication::processEvents();
			leaving->close();
			QApplication::processEvents();
		}
	}

	const QString path = dir.path() + "/Navigation";
	QFile f(path);
	CHECK(f.open(QIODevice::WriteOnly));
	f.write(reinterpret_cast<const char *>(bytes.data()), qint64(bytes.size()));
	f.close();

	ZacCardWindow *w = ZacCardWindow::open(path);
	CHECK(w != nullptr);
	if (!w) return 1;
	CHECK(w->windowTitle() == "Navigation");
	CHECK(w->currentCard() == 0);
	auto *view = w->cardView();
	CHECK(view->size() == QSize(512, 342));

	/* A stack can build its own menu, as Apple's Home stack does. */
	CHECK(w->runMessageBox("create menu \"Test Menu\"").ok);
	CHECK(w->runMessageBox("put \"One,Two\" into menu \"Test Menu\" with \"first,second\"").ok);
	QMenu *stackMenu = nullptr;
	for (QAction *action : w->menuBar()->actions()) {
		if (action->menu() && action->menu()->title() == "Test Menu") stackMenu = action->menu();
	}
	CHECK(stackMenu != nullptr && stackMenu->actions().size() == 2);
	CHECK(w->runMessageBox("there is a menu \"Test Menu\"").value == "true");
	CHECK(w->runMessageBox("delete menu \"Test Menu\"").ok);
	CHECK(w->runMessageBox("there is a menu \"Test Menu\"").value == "false");
	/* menuMsgs is return-delimited as well as comma-delimited: History of
	 * Psychology's menu puts its script lines into a return-separated list. */
	CHECK(w->runMessageBox("create menu \"Line Menu\"").ok);
	CHECK(w->runMessageBox("put \"One,Two\" into menu \"Line Menu\" with "
		"(\"put 1,2 into field 1\" & return & \"put 3 into field 1\")").ok);
	QMenu *lineMenu = nullptr;
	for (QAction *action : w->menuBar()->actions()) {
		if (action->menu() && action->menu()->title() == "Line Menu") lineMenu = action->menu();
	}
	CHECK(lineMenu != nullptr && lineMenu->actions().size() == 2);
	if (lineMenu && lineMenu->actions().size() == 2) {
		CHECK(lineMenu->actions()[0]->property("hcMessage").toString()
			== "put 1,2 into field 1");
		CHECK(lineMenu->actions()[1]->property("hcMessage").toString()
			== "put 3 into field 1");
	}
	CHECK(w->runMessageBox("delete menu \"Line Menu\"").ok);

	/* `put item after menu` keeps earlier items, and menu names in
	 * MacRoman (People at Leisure's bullet before Display) decode. */
	const std::string bulletMenu = std::string(1, char(0xA5)) + "  Display";
	CHECK(w->runMessageBox("create menu \"" + bulletMenu + "\"").ok);
	CHECK(w->runMessageBox("put \"First\" after menu \"" + bulletMenu + "\"").ok);
	CHECK(w->runMessageBox("put \"Second\" after menu \"" + bulletMenu + "\"").ok);
	QMenu *built = nullptr;
	const QString bulletTitle = QString(QChar(0x2022)) + "  Display";
	for (QAction *action : w->menuBar()->actions()) {
		if (action->menu() && action->menu()->title() == bulletTitle) built = action->menu();
	}
	CHECK(built != nullptr && built->actions().size() == 2);
	if (built && built->actions().size() == 2) {
		CHECK(built->actions()[0]->text() == "First");
		CHECK(built->actions()[1]->text() == "Second");
	}
	std::string scriptError;
	hypertalk::ObjectRef stackRef{ hypertalk::ObjectRef::Kind::Stack };
	CHECK(w->setProperty(stackRef, "script",
		"on TriggerItem\r  put \"fired\" into msg\rend TriggerItem", scriptError));
	CHECK(w->runMessageBox("set the menumessage of menuitem \"Second\" of menu \"" + bulletMenu
		+ "\" to TriggerItem").ok);
	if (built && built->actions().size() == 2) {
		built->actions()[1]->trigger();
		CHECK(MessageBox::instance()->text() == "fired");
	}
	CHECK(w->runMessageBox("delete menu \"" + bulletMenu + "\"").ok);

	/* Object references chain across cards (handbook page 400): the
	 * background field's text on card 2, and this card's number. */
	w->runMessageBox("put bg fld \"Title\" of last card into msg");
	CHECK(MessageBox::instance()->text() == "Second");
	w->runMessageBox("put the number of this card into msg");
	CHECK(MessageBox::instance()->text() == "1");
	w->runMessageBox("put the number of this bg into msg");
	CHECK(MessageBox::instance()->text() == "1");
	w->runMessageBox("put the number of cds in this bg into msg");
	CHECK(MessageBox::instance()->text() == "2");

	/* The line under a field click; Stack Templates uses clickLine to
	 * choose a template. */
	const Part &titleField = w->background().parts[0];
	w->setClickLocation(w->partRef(titleField, true),
		QPoint(titleField.rect.left + 5, titleField.rect.top + 5));
	CHECK(w->runMessageBox("the clickLine").value == "line 1 of bkgnd field id 1");
	CHECK(w->runMessageBox("the clickText").value == "First card");
	CHECK(w->runMessageBox("the clickChunk").value
		== "char 1 to 10 of line 1 of bkgnd field id 1");

	/* Menu items by position, as Home and Stack Templates address the
	 * last item. */
	CHECK(w->runMessageBox("create menu \"Test Menu\"").ok);
	CHECK(w->runMessageBox("put \"One,Two\" into menu \"Test Menu\" with \"first,second\"").ok);
	CHECK(w->runMessageBox("set name of last menuItem of menu \"Test Menu\" to \"Last\"").ok);
	CHECK(w->runMessageBox("disable last menuItem of menu \"Test Menu\"").ok);
	stackMenu = nullptr;
	for (QAction *action : w->menuBar()->actions()) {
		if (action->menu() && action->menu()->title() == "Test Menu") stackMenu = action->menu();
	}
	CHECK(stackMenu != nullptr && stackMenu->actions().last()->text() == "Last");
	CHECK(stackMenu != nullptr && !stackMenu->actions().last()->isEnabled());
	CHECK(w->runMessageBox("delete menu \"Test Menu\"").ok);

	/* Native Super Grouper: select two background objects, duplicate and
	 * delete the copies, and check the outlines. */
	CHECK(w->runMessageBox("palette \"Super Grouper\"").ok);
	QWidget *grouper = nullptr;
	for (QWidget *top : QApplication::topLevelWidgets()) {
		if (top->windowTitle() == "Super Grouper") grouper = top;
	}
	CHECK(grouper != nullptr);
	if (grouper) {
		auto *groupButton = grouper->findChild<QPushButton *>("groupButton");
		CHECK(groupButton != nullptr);
		if (groupButton) groupButton->click();
		CHECK(w->groupSelecting());
		w->toggleGroupPart(w->partRef(w->background().parts[0], true));
		w->toggleGroupPart(w->partRef(w->background().parts[1], true));
		CHECK(w->groupOutlines().size() == 2);
		const size_t before = w->background().parts.size();
		auto *duplicate = grouper->findChild<QPushButton *>("duplicateGroup");
		auto *remove = grouper->findChild<QPushButton *>("deleteGroup");
		CHECK(duplicate && remove);
		if (duplicate && remove) {
			duplicate->click();
			CHECK(w->background().parts.size() == before + 2);
			remove->click();
			CHECK(w->background().parts.size() == before);
		}
		w->closeWindow("Super Grouper");
		QApplication::processEvents();
	}

	/* Other palette names and optional palette points are accepted. */
	CHECK(w->runMessageBox("palette \"Navigator\",\"50,100\"").ok);
	CHECK(w->runMessageBox("palette \"CustomPalette\"").ok);

	/* Native Window Manager. */
	CHECK(w->runMessageBox("palette \"Window Mgr.\"").ok);
	QWidget *windows = nullptr;
	for (QWidget *top : QApplication::topLevelWidgets()) {
		if (top->windowTitle() == "Window Mgr.") windows = top;
	}
	CHECK(windows != nullptr);
	w->closeWindow("Window Mgr.");
	QApplication::processEvents();

	/* `choose` changes the tool, as Home's New Link does after making a
	 * button. */
	ZacCardWindow::setTool(Tool::Button);
	CHECK(w->runMessageBox("choose browse tool").ok);
	CHECK(ZacCardWindow::tool() == Tool::Browse);
	CHECK(w->runMessageBox("go cd 2 of this bg").ok);
	CHECK(w->currentCard() == 1);
	CHECK(w->runMessageBox("go cd 1 of this bg").ok);
	CHECK(w->currentCard() == 0);

	/* Select records a text selection; selectedLine is the chunk
	 * expression ReadyMade Buttons evaluates with value() (handbook
	 * pages 740-752). */
	CHECK(w->runMessageBox("select char 1 to 5 of line 1 of bg fld \"Title\"").ok);
	CHECK(w->runMessageBox("the selectedLine").value == "line 1 of bkgnd field id 1");
	CHECK(w->runMessageBox("the selectedText").value == "First");
	CHECK(w->runMessageBox("the value of the selectedLine").value == "First card");
	CHECK(w->runMessageBox("select empty").ok);
	CHECK(w->runMessageBox("the selectedLine").value.empty());
	CHECK(w->runMessageBox("the selectedLine of bg field \"Title\"").value.empty());
	/* List field selection records explicit selectedLine/selectedText. */
	CHECK(w->runMessageBox("select line 1 of bg field \"Title\"").ok);
	CHECK(w->runMessageBox("the selectedLine of bg field \"Title\"").value
		== "line 1 of bkgnd field id 1");
	CHECK(w->runMessageBox("the selectedText of bg field \"Title\"").value == "First card");
	CHECK(w->runMessageBox("selectedText(bg field \"Title\")").value == "First card");
	/* select empty leaves a list field's highlighted line alone. */
	CHECK(w->runMessageBox("set the autoSelect of bg field \"Title\" to true").ok);
	CHECK(w->runMessageBox("the autoSelect of bg field \"Title\"").value == "true");
	CHECK(w->runMessageBox("select line 1 of bg field \"Title\"").ok);
	CHECK(w->runMessageBox("select empty").ok);
	CHECK(w->runMessageBox("the selectedLine of bg field \"Title\"").value
		== "line 1 of bkgnd field id 1");
	CHECK(w->runMessageBox("set the autoSelect of bg field \"Title\" to false").ok);
	CHECK(w->runMessageBox("the autoSelect of bg field \"Title\"").value == "false");
	CHECK(w->runMessageBox("select line 1 of bg field \"Title\"").ok);
	CHECK(w->runMessageBox("select empty").ok);
	CHECK(w->runMessageBox("the selectedLine of bg field \"Title\"").value.empty());
	/* Popup buttons select menu lines and report the chosen line. */
	{
		StackOptions pop;
		pop.stackScript = "on openStack\rend openStack";
		pop.firstCardScript = "on mouseUp\rend mouseUp";
		pop.extraFirstCardParts = {
			{ true, 5, 0, { 20, 20, 40, 160 }, 0, 0x26, 0, "Maps", "" },
		};
		const Bytes popBytes = buildStack(pop);
		const QString popPath = dir.path() + "/Popup.stack";
		QFile popFile(popPath);
		CHECK(popFile.open(QIODevice::WriteOnly));
		popFile.write(reinterpret_cast<const char *>(popBytes.data()), qint64(popBytes.size()));
		popFile.close();
		ZacCardWindow *pw = ZacCardWindow::open(popPath);
		CHECK(pw != nullptr);
		if (pw) {
			CHECK(pw->runMessageBox("set style of card button \"Maps\" to popup").ok);
			CHECK(pw->runMessageBox("set text of card button \"Maps\" to \"Alpha\" & return & \"Beta\" & return & \"Gamma\"").ok);
			CHECK(pw->runMessageBox("select line 2 of card button \"Maps\"").ok);
			const Part *maps = pw->card().part(5);
			CHECK(maps != nullptr && maps->style == PartStyle::Popup);
			CHECK(maps && maps->selectedLine == 2);
			CHECK(pw->runMessageBox("the selectedLine of card button \"Maps\"").value
				== "line 2 of card button id 5");
			CHECK(pw->runMessageBox("the selectedText of card button \"Maps\"").value == "Beta");
			/* delete removes parts (and their text) on the current layer. */
			CHECK(pw->runMessageBox("delete card button \"Maps\"").ok);
			CHECK(pw->card().part(5) == nullptr);
			CHECK(pw->runMessageBox("delete background field \"Title\"").ok);
			CHECK(pw->background().part(1) == nullptr);
			pw->close();
			QApplication::processEvents();
		}
	}
	/* "is within" is a point inside a rectangle. */
	CHECK(w->runMessageBox("put \"5,5\" is within \"0,0,10,10\" into msg").ok);
	CHECK(MessageBox::instance()->text() == "true");
	CHECK(w->runMessageBox("put \"15,5\" is within \"0,0,10,10\" into msg").ok);
	CHECK(MessageBox::instance()->text() == "false");

	/* The Home stack's bookkeeping: open stacks and menu titles. */
	w->runMessageBox("put the stacks into msg");
	CHECK(MessageBox::instance()->text().contains("Navigation"));
	w->runMessageBox("put the menus into msg");
	CHECK(MessageBox::instance()->text().contains("File"));
	w->runMessageBox("put the windows into msg");
	CHECK(MessageBox::instance()->text().contains("Navigation"));
	/* Sending to a window that has gone away is a silent no-op, as in
	 * HyperCard; Pyramids' showTextWin/hideTextWin rely on it. */
	{
		std::string value, error;
		CHECK(w->sendWindowMessage("NoSuchTextWindow", "VisibleOn", value, error));
		CHECK(error.empty());
	}

	/* Card renaming is a card property (handbook page 501). */
	CHECK(w->runMessageBox("set name of this cd to \"Renamed\"").ok);
	CHECK(w->card().name == "Renamed");
	w->runMessageBox("set name of this cd to \"One\"");
	CHECK(w->card().name == "One");

	/* the background button "Next" runs "go next" through HyperTalk */
	bool background = false;
	const Part *part = view->partAt(QPoint(440, 310), background);
	CHECK(part && part->name == "Next" && background);
	click(view, QPoint(440, 310));
	CHECK(w->currentCard() == 1);

	/* the Message Box runs a line against the current card */
	w->runMessageBox("go to card \"One\"");
	CHECK(w->currentCard() == 0);
	w->runMessageBox("put the number of cards into msg");
	CHECK(MessageBox::instance()->text() == "2");
	w->runMessageBox("put \"Hi\" into field 1");
	CHECK(w->text(w->partRef(w->background().parts[0], true)) == "Hi");

	/* Go to a stack by name: Home's buttons do this. A stack in the same
	 * folder opens in its own window, and Go > Home finds it again. */
	const QString homePath = dir.path() + "/Home.stack";
	QFile homeFile(homePath);
	CHECK(homeFile.open(QIODevice::WriteOnly));
	homeFile.write(reinterpret_cast<const char *>(bytes.data()), qint64(bytes.size()));
	homeFile.close();
	auto nav = w->runMessageBox("go to stack \"Home\" in a new window");
	CHECK(nav.ok);
	ZacCardWindow *home = ZacCardWindow::active();
	CHECK(home != nullptr && home != w);
	if (home) {
		CHECK(home->windowTitle() == "Home.stack");
		CHECK(w->runMessageBox("go home").ok);
		CHECK(ZacCardWindow::active() == home);
		home->close();
		QApplication::processEvents();
	}

	/* arrow keys page through the stack (and wrap); Back returns */
	key(view, Qt::Key_Right);
	CHECK(w->currentCard() == 1);
	key(view, Qt::Key_Right);
	CHECK(w->currentCard() == 0);
	w->goBack();
	CHECK(w->currentCard() == 1);

	/* the Button tool selects instead of clicking */
	w->goToCard(0);
	ZacCardWindow::setTool(Tool::Button);
	click(view, QPoint(60, 210));
	CHECK(w->renderState().selectedPart == 1);
	CHECK(w->currentCard() == 0);
	ZacCardWindow::setTool(Tool::Browse);

	/* the file on disk is untouched */
	QFile again(path);
	CHECK(again.open(QIODevice::ReadOnly));
	const QByteArray now = again.readAll();
	CHECK(now == QByteArray(reinterpret_cast<const char *>(bytes.data()), qsizetype(bytes.size())));

	/* A new blank stack: one white card, and it can be saved and opened. */
	ZacCardWindow *blank = ZacCardWindow::createBlank(320, 200);
	CHECK(blank != nullptr);
	if (blank) {
		CHECK(blank->windowTitle() == "Untitled");
		CHECK(ToolsPalette::instance()->isVisible());
		auto *grid = static_cast<ToolGrid *>(ToolsPalette::instance());
		CHECK(grid != nullptr);
		if (grid) {
			const QPoint local(2 * 30 + 15, 1 * 24 + 12); /* Pencil */
			const QPoint global = grid->mapToGlobal(local);
			QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton,
				Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(grid, &press);
			QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::LeftButton,
				Qt::NoButton, Qt::NoModifier);
			QApplication::sendEvent(grid, &release);
			CHECK(ZacCardWindow::tool() == Tool::Pencil);
		}
		ZacCardWindow::setTool(Tool::Browse);
		/* `the tool` names match the ones Power Tools' scripts compare. */
		CHECK(blank->runMessageBox("the tool").value == "Browse Tool");
		CHECK(blank->runMessageBox("choose select tool").ok);
		CHECK(blank->runMessageBox("the tool").value == "Select Tool");
		CHECK(blank->runMessageBox("doMenu \"Select\"").ok);
		CHECK(ZacCardWindow::tool() == Tool::Select); /* white picture is no artwork */
		CHECK(blank->runMessageBox("choose browse tool").ok);
		/* window N indexes the same list as `the windows`. */
		const std::string windowNames = blank->openWindows();
		const size_t firstBreak = windowNames.find('\r');
		const std::string firstWindow = windowNames.substr(0, firstBreak);
		const std::string windowCount = std::to_string(
			1 + std::count(windowNames.begin(), windowNames.end(), '\r'));
		CHECK(blank->runMessageBox("the number of windows").value == windowCount);
		CHECK(blank->runMessageBox("the name of window 1").value == firstWindow);
		CHECK(blank->stack().cards.size() == 1 && blank->stack().backgrounds.size() == 1);
		CHECK(blank->stack().width == 320 && blank->stack().height == 200);
		const QImage card = blank->renderer().render(0, blank->renderState());
		CHECK(card.pixel(10, 10) == qRgb(255, 255, 255));
		const QString savedPath = dir.path() + "/Blank";
		CHECK(blank->saveTo(savedPath));
		CHECK(QFile::exists(savedPath));
		MacFile info;
		std::string error;
		auto saved = openStackFile(QFile::encodeName(savedPath).toStdString(), info, error);
		CHECK(saved != nullptr);
		if (saved) {
			CHECK(saved->width == 320 && saved->height == 200);
			CHECK(saved->cards.size() == 1 && saved->backgrounds.size() == 1);
			MaskedBitmap white;
			CHECK(saved->bitmap(saved->backgrounds[0].bitmapId, white, error));
			CHECK(white.width == 320 && white.height == 200);
			CHECK(white.image[10 * 320 + 10] == 0 && white.mask[10 * 320 + 10] == 1);
		}

		/* Paint on the card picture with the pencil. */
		CardView *view2 = blank->cardView();
		ZacCardWindow::setTool(Tool::Pencil);
		drag(view2, QPoint(20, 20), QPoint(30, 20));
		const int cardBitmap = blank->stack().cards[0].bitmapId;
		CHECK(cardBitmap != 0);
		auto painted = blank->stack().bitmaps.find(cardBitmap);
		CHECK(painted != blank->stack().bitmaps.end());
		if (painted != blank->stack().bitmaps.end()) {
			CHECK(painted->second.image[20 * 320 + 20] == 1);
			CHECK(painted->second.image[20 * 320 + 21] == 1);
			CHECK(painted->second.image[20 * 320 + 40] == 0);
		}

		blank->undo();
		CHECK(blank->stack().cards[0].bitmapId == 0);
		blank->redo();
		CHECK(blank->stack().cards[0].bitmapId == cardBitmap);

		/* HyperTalk's drag command drives the current tool with real mouse events. */
		CHECK(blank->runMessageBox("choose pencil tool").ok);
		CHECK(blank->runMessageBox("drag from 20,40 to 80,40").ok);
		auto scripted = blank->stack().bitmaps.find(cardBitmap);
		CHECK(scripted != blank->stack().bitmaps.end());
		if (scripted != blank->stack().bitmaps.end()) {
			CHECK(scripted->second.image[40 * 320 + 20] == 1);
			CHECK(scripted->second.image[40 * 320 + 50] == 1);
			CHECK(scripted->second.image[40 * 320 + 80] == 1);
		}
		/* export paint writes a MacPaint document of the card. */
		const QString paintPath = dir.path() + "/Exported.paint";
		CHECK(blank->runMessageBox("export paint to file \"" + paintPath.toStdString() + "\"").ok);
		QFile exportedPaint(paintPath);
		CHECK(exportedPaint.open(QIODevice::ReadOnly));
		const QByteArray paintBytes = exportedPaint.readAll();
		CHECK(paintBytes.size() == 512 + 72 * 720);
		if (paintBytes.size() == 512 + 72 * 720) {
			CHECK((unsigned char)paintBytes[3] == 2);
			auto paintBit = [&](int x, int y) {
				return ((unsigned char)paintBytes[512 + y * 72 + x / 8]
					& (0x80 >> (x & 7))) != 0;
			};
			CHECK(paintBit(20, 20));
			CHECK(paintBit(50, 40));
			CHECK(!paintBit(100, 150));
		}
		/* HyperCard painting properties control patterns, thickness, fill,
		 * centering and regular polygons; reset paint restores defaults. */
		CHECK(blank->runMessageBox("set the pattern to 12").ok);
		CHECK(blank->runMessageBox("set the brush to 16").ok);
		CHECK(blank->runMessageBox("set the lineSize to 6").ok);
		CHECK(blank->runMessageBox("set the filled to true").ok);
		CHECK(blank->runMessageBox("set the centered to true").ok);
		CHECK(blank->runMessageBox("set the grid to true").ok);
		CHECK(blank->runMessageBox("set the multiple to true").ok);
		CHECK(blank->runMessageBox("set the multiSpace to 4").ok);
		CHECK(blank->runMessageBox("set the polySides to 6").ok);
		CHECK(blank->runMessageBox("set the dragSpeed to 100").ok);
		CHECK(blank->runMessageBox("the pattern").value == "12");
		CHECK(blank->runMessageBox("the brush").value == "16");
		CHECK(blank->runMessageBox("the lineSize").value == "6");
		CHECK(blank->runMessageBox("the filled").value == "true");
		CHECK(blank->runMessageBox("the centered").value == "true");
		CHECK(blank->runMessageBox("the grid").value == "true");
		CHECK(blank->runMessageBox("the multiple").value == "true");
		CHECK(blank->runMessageBox("the multiSpace").value == "4");
		CHECK(blank->runMessageBox("the polySides").value == "6");
		CHECK(blank->runMessageBox("the dragSpeed").value == "100");
		CHECK(blank->runMessageBox("reset paint").ok);
		CHECK(blank->runMessageBox("the pattern").value == "12");
		CHECK(blank->runMessageBox("the brush").value == "8");
		CHECK(blank->runMessageBox("the lineSize").value == "1");
		CHECK(blank->runMessageBox("the filled").value == "false");
		CHECK(blank->runMessageBox("the centered").value == "false");
		CHECK(blank->runMessageBox("the grid").value == "false");
		CHECK(blank->runMessageBox("the polySides").value == "4");
		CHECK(blank->runMessageBox("set the pattern to 12").ok);
		CHECK(blank->runMessageBox("set the filled to true").ok);
		CHECK(blank->runMessageBox("choose rectangle tool").ok);
		CHECK(blank->runMessageBox("drag from 10,70 to 40,90").ok);
		auto filledBitmap = blank->stack().bitmaps.find(cardBitmap);
		CHECK(filledBitmap != blank->stack().bitmaps.end());
		if (filledBitmap != blank->stack().bitmaps.end()) {
			CHECK(filledBitmap->second.image[80 * 320 + 20] == 1);
		}
		CHECK(blank->runMessageBox("set the pattern to 1").ok);
		CHECK(blank->runMessageBox("drag from 60,70 to 90,90").ok);
		filledBitmap = blank->stack().bitmaps.find(cardBitmap);
		if (filledBitmap != blank->stack().bitmaps.end()) {
			CHECK(filledBitmap->second.image[80 * 320 + 70] == 0);
			CHECK(filledBitmap->second.image[70 * 320 + 60] == 1);
		}
		CHECK(blank->runMessageBox("reset paint").ok);
		CHECK(blank->runMessageBox("set the lineSize to 6").ok);
		CHECK(blank->runMessageBox("choose line tool").ok);
		CHECK(blank->runMessageBox("drag from 120,100 to 180,100").ok);
		filledBitmap = blank->stack().bitmaps.find(cardBitmap);
		if (filledBitmap != blank->stack().bitmaps.end()) {
			CHECK(filledBitmap->second.image[103 * 320 + 150] == 1);
		}
		CHECK(blank->runMessageBox("reset paint").ok);
		CHECK(blank->runMessageBox("set the centered to true").ok);
		CHECK(blank->runMessageBox("choose rectangle tool").ok);
		CHECK(blank->runMessageBox("drag from 250,80 to 270,90").ok);
		filledBitmap = blank->stack().bitmaps.find(cardBitmap);
		if (filledBitmap != blank->stack().bitmaps.end()) {
			CHECK(filledBitmap->second.image[80 * 320 + 230] == 1);
			CHECK(filledBitmap->second.image[80 * 320 + 250] == 0);
		}
		CHECK(blank->runMessageBox("reset paint").ok);
		CHECK(blank->runMessageBox("set the centered to true").ok);
		CHECK(blank->runMessageBox("set the filled to true").ok);
		CHECK(blank->runMessageBox("set the polySides to 4").ok);
		CHECK(blank->runMessageBox("choose regular polygon tool").ok);
		CHECK(blank->runMessageBox("drag from 120,140 to 140,140").ok);
		filledBitmap = blank->stack().bitmaps.find(cardBitmap);
		if (filledBitmap != blank->stack().bitmaps.end()) {
			CHECK(filledBitmap->second.image[140 * 320 + 120] == 1);
			CHECK(filledBitmap->second.image[125 * 320 + 135] == 0);
		}
		CHECK(blank->runMessageBox("reset paint").ok);
		ZacCardWindow::setTool(Tool::Browse);

		/* Drag out a button, undo and redo it, move it, and delete it. */
		ZacCardWindow::setTool(Tool::Button);
		drag(view2, QPoint(50, 50), QPoint(150, 70));
		CHECK(blank->stack().cards[0].parts.size() == 1);
		blank->undo();
		CHECK(blank->stack().cards[0].parts.empty());
		blank->redo();
		CHECK(blank->stack().cards[0].parts.size() == 1);
		if (blank->stack().cards[0].parts.size() == 1) {
			const Part &part = blank->stack().cards[0].parts[0];
			const int top = part.rect.top, left = part.rect.left;
			CHECK(part.isButton && part.rect.width() >= 90 && part.rect.height() >= 15);
			drag(view2, QPoint(60, 60), QPoint(80, 80));
			CHECK(part.rect.top == top + 20 && part.rect.left == left + 20);
			key(view2, Qt::Key_Delete);
			CHECK(blank->stack().cards[0].parts.empty());
		}

		/* A field on the background, made with the Field tool in Background mode. */
		blank->renderState().editBackground = true;
		ZacCardWindow::setTool(Tool::Field);
		drag(view2, QPoint(20, 120), QPoint(120, 160));
		CHECK(blank->stack().backgrounds[0].parts.size() == 1);
		if (blank->stack().backgrounds[0].parts.size() == 1) {
			CHECK(!blank->stack().backgrounds[0].parts[0].isButton);
		}
		/* Copy and paste the card. */
		const int cardsBefore = int(blank->stack().cards.size());
		blank->copyCard(false);
		blank->pasteCard();
		CHECK(int(blank->stack().cards.size()) == cardsBefore + 1);
		CHECK(blank->currentCard() == cardsBefore);
		blank->deleteCard();
		CHECK(int(blank->stack().cards.size()) == cardsBefore);

		/* Select, copy, clear and paste the painted pixels, then Delete. */
		blank->renderState().editBackground = false;
		ZacCardWindow::setTool(Tool::Select);
		drag(view2, QPoint(15, 15), QPoint(40, 40));
		CHECK(view2->copySelection(false));
		view2->clearPixelSelection();
		CHECK(blank->stack().bitmaps[cardBitmap].image[20 * 320 + 20] == 0);
		view2->pasteSelection();
		CHECK(blank->stack().bitmaps[cardBitmap].image[20 * 320 + 20] == 1);
		CHECK(view2->copySelection(true));
		CHECK(blank->stack().bitmaps[cardBitmap].image[20 * 320 + 20] == 0);

		/* The pixel clipboard is shared across cards and stack windows. */
		key(view2, Qt::Key_Escape); /* drop the previous selection */
		blank->stack().bitmaps[cardBitmap].image[20 * 320 + 20] = 1;
		blank->stack().bitmaps[cardBitmap].mask[20 * 320 + 20] = 1;
		blank->renderer().invalidatePicture(cardBitmap);
		blank->refresh();
		ZacCardWindow::setTool(Tool::Select);
		drag(view2, QPoint(15, 15), QPoint(40, 40));
		CHECK(view2->copySelection(false));
		CHECK(view2->hasPixelClipboard());
		ZacCardWindow::setTool(Tool::Browse);
		blank->newCard();
		CHECK(!view2->hasPixelSelection());
		CHECK(view2->hasPixelClipboard());
		view2->pasteSelection();
		const int pastedCard = blank->card().bitmapId;
		CHECK(pastedCard != 0);
		auto pasted = blank->stack().bitmaps.find(pastedCard);
		CHECK(pasted != blank->stack().bitmaps.end());
		if (pasted != blank->stack().bitmaps.end()) {
			CHECK(pasted->second.image[20 * 320 + 20] == 1);
			CHECK(pasted->second.mask[20 * 320 + 20] == 1);
		}
		ZacCardWindow *other = ZacCardWindow::createBlank(320, 200);
		CHECK(other != nullptr);
		if (other) {
			other->cardView()->pasteSelection();
			const int otherBitmap = other->card().bitmapId;
			CHECK(otherBitmap != 0);
			auto copied = other->stack().bitmaps.find(otherBitmap);
			CHECK(copied != other->stack().bitmaps.end());
			if (copied != other->stack().bitmaps.end()) {
				CHECK(copied->second.image[20 * 320 + 20] == 1);
				CHECK(copied->second.mask[20 * 320 + 20] == 1);
			}
			CHECK(other->saveTo(dir.path() + "/Other"));
			other->close();
			QApplication::processEvents();
		}

		blank->goToCard(0);
		blank->renderState().editBackground = false;
		ZacCardWindow::setTool(Tool::Browse);

		/* Clicking the field edits it in place; Return commits. */
		click(view2, QPoint(30, 130));
		auto *editor = view2->findChild<QTextEdit *>();
		CHECK(editor != nullptr);
		if (editor) {
			editor->setPlainText("Hello");
			QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::ControlModifier);
			QApplication::sendEvent(editor, &enter);
			const Part &field = blank->stack().backgrounds[0].parts[0];
			const PartContent *content = partText(blank->stack(), blank->stack().cards[0], field, true);
			CHECK(content && content->text == "Hello");
		}
		/* click at an unlocked field opens its editor and type inserts there. */
		CHECK(blank->runMessageBox("choose browse tool").ok);
		CHECK(blank->runMessageBox("click at 30,130").ok);
		CHECK(view2->editingField());
		CHECK(blank->runMessageBox("type \" more\"").ok);
		QTextEdit *typedEditor = nullptr;
		for (QTextEdit *candidate : view2->findChildren<QTextEdit *>()) {
			if (candidate->isVisible()) typedEditor = candidate;
		}
		CHECK(typedEditor != nullptr);
		if (typedEditor) {
			QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::ControlModifier);
			QApplication::sendEvent(typedEditor, &enter);
			const Part &field = blank->stack().backgrounds[0].parts[0];
			const PartContent *content = partText(blank->stack(), blank->stack().cards[0], field, true);
			CHECK(content && content->text == "Hello more");
		}
		/* import paint loads a MacPaint document as the current selection. */
		const QString importPath = dir.path() + "/Imported.paint";
		QByteArray importBytes(512 + 72 * 720, '\0');
		importBytes[3] = 2;
		importBytes[512 + 10 * 72 + 10 / 8] = char(0x80 >> (10 & 7));
		QFile importFile(importPath);
		CHECK(importFile.open(QIODevice::WriteOnly));
		importFile.write(importBytes);
		importFile.close();
		CHECK(blank->runMessageBox("choose pencil tool").ok);
		CHECK(blank->runMessageBox("import paint from file \"" + importPath.toStdString() + "\"").ok);
		CHECK(blank->runMessageBox("the result").value.empty());
		CHECK(view2->hasPixelSelection());
		{
			const int importedBitmap = blank->card().bitmapId;
			auto imported = blank->stack().bitmaps.find(importedBitmap);
			CHECK(imported != blank->stack().bitmaps.end());
			if (imported != blank->stack().bitmaps.end()) {
				CHECK(imported->second.image[10 * 320 + 10] == 1);
				CHECK(imported->second.image[20 * 320 + 20] == 0);
			}
		}
		CHECK(blank->runMessageBox("choose browse tool").ok);
		CHECK(blank->runMessageBox("import paint from file \"" + importPath.toStdString() + "\"").ok);
		CHECK(blank->runMessageBox("the result").value == "Choose a paint tool before importing paint.");
		/* select before/after text opens the editor at the requested point. */
		CHECK(blank->runMessageBox("select after last char of bg fld 1").ok);
		CHECK(blank->runMessageBox("type \"!\"").ok);
		for (QTextEdit *candidate : view2->findChildren<QTextEdit *>()) {
			if (candidate->isVisible()) {
				QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::ControlModifier);
				QApplication::sendEvent(candidate, &enter);
			}
		}
		CHECK(blank->runMessageBox("select before text of bg fld 1").ok);
		CHECK(blank->runMessageBox("type \"Say \"").ok);
		for (QTextEdit *candidate : view2->findChildren<QTextEdit *>()) {
			if (candidate->isVisible()) {
				QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::ControlModifier);
				QApplication::sendEvent(candidate, &enter);
			}
		}
		{
			const Part &field = blank->stack().backgrounds[0].parts[0];
			const PartContent *content = partText(blank->stack(), blank->stack().cards[0], field, true);
			CHECK(content && content->text == "Say Hello more!");
		}
		CHECK(blank->saveTo(dir.path() + "/Edited"));
		delete blank;
		QApplication::processEvents();
	}

	/* Paint Text, bucket patterns, multiple shapes and brush stamps. */
	{
		ZacCardWindow *paint = ZacCardWindow::createBlank(320, 200);
		CHECK(paint != nullptr);
		if (paint) {
			CardView *pv = paint->cardView();
			CHECK(paint->runMessageBox("set the textFont to \"Geneva\"").ok);
			CHECK(paint->runMessageBox("set the textSize to 12").ok);
			CHECK(paint->runMessageBox("set the textStyle to bold,italic").ok);
			CHECK(paint->runMessageBox("set the textAlign to left").ok);
			CHECK(paint->runMessageBox("set the textHeight to 18").ok);
			CHECK(paint->runMessageBox("the textFont").value == "Geneva");
			CHECK(paint->runMessageBox("the textStyle").value == "bold,italic");
			CHECK(paint->runMessageBox("the textAlign").value == "left");
			CHECK(paint->runMessageBox("the textHeight").value == "18");
			CHECK(paint->runMessageBox("choose text tool").ok);
			CHECK(paint->runMessageBox("click at 20,20").ok);
			CHECK(pv->paintTextActive());
			CHECK(paint->runMessageBox("type \"Hi\"").ok);
			const int bitmapId = paint->stack().cards[0].bitmapId;
			auto findBitmap = [&]() -> MaskedBitmap * {
				auto it = paint->stack().bitmaps.find(bitmapId);
				return it == paint->stack().bitmaps.end() ? nullptr : &it->second;
			};
			MaskedBitmap *painted = findBitmap();
			CHECK(painted != nullptr);
			int textPixels = 0;
			if (painted) {
				for (int y = 15; y < 45; y++) for (int x = 15; x < 80; x++) {
					if (painted->image[size_t(y) * 320 + size_t(x)]) textPixels++;
				}
			}
			CHECK(textPixels > 5);
			CHECK(paint->runMessageBox("choose brush tool").ok);
			CHECK(!pv->paintTextActive());
			CHECK(paint->runMessageBox("reset paint").ok);
			CHECK(paint->runMessageBox("the textFont").value == "Geneva");
			CHECK(paint->runMessageBox("the textStyle").value == "plain");
			CHECK(paint->runMessageBox("the textHeight").value == "16");
			/* Bucket fill uses the current pattern inside a closed outline. */
			CHECK(paint->runMessageBox("choose rectangle tool").ok);
			CHECK(paint->runMessageBox("set the pattern to 12").ok);
			CHECK(paint->runMessageBox("drag from 200,20 to 280,100").ok);
			CHECK(paint->runMessageBox("choose bucket tool").ok);
			CHECK(paint->runMessageBox("set the pattern to 22").ok);
			CHECK(paint->runMessageBox("click at 240,60").ok);
			painted = findBitmap();
			if (painted) {
				CHECK(painted->image[size_t(60) * 320 + 240] == 0);
				CHECK(painted->image[size_t(60) * 320 + 241] == 1);
				CHECK(painted->image[size_t(61) * 320 + 240] == 1);
				CHECK(painted->image[size_t(105) * 320 + 240] == 0);
			}
			/* Draw Multiple leaves nested outlines multiSpace pixels apart. */
			CHECK(paint->runMessageBox("reset paint").ok);
			CHECK(paint->runMessageBox("set the multiple to true").ok);
			CHECK(paint->runMessageBox("set the multiSpace to 5").ok);
			CHECK(paint->runMessageBox("choose rectangle tool").ok);
			CHECK(paint->runMessageBox("drag from 10,110 to 40,140").ok);
			painted = findBitmap();
			if (painted) {
				int edges = 0;
				for (int x = 10; x <= 40; x++) {
					if (painted->image[size_t(125) * 320 + size_t(x)]) edges++;
				}
				CHECK(edges >= 5);
				CHECK(painted->image[size_t(125) * 320 + 15] == 1);
				CHECK(painted->image[size_t(125) * 320 + 20] == 1);
			}
			/* Brush IDs choose distinct HyperCard stamps: brush 1 is the
			 * 16x16 square and the default brush 8 is the 4x4 round dot. */
			CHECK(paint->runMessageBox("reset paint").ok);
			CHECK(paint->runMessageBox("choose brush tool").ok);
			CHECK(paint->runMessageBox("set the brush to 1").ok);
			CHECK(paint->runMessageBox("click at 100,150").ok);
			CHECK(paint->runMessageBox("set the brush to 8").ok);
			CHECK(paint->runMessageBox("click at 130,150").ok);
			painted = findBitmap();
			if (painted) {
				int one = 0, eight = 0;
				for (int y = 140; y < 165; y++) for (int x = 90; x < 145; x++) {
					if (!painted->image[size_t(y) * 320 + size_t(x)]) continue;
					if (x < 115) one++; else eight++;
				}
				CHECK(one == 256);
				CHECK(eight == 12);
			}
			delete paint;
			QApplication::processEvents();
		}
	}

	/* All 32 HyperCard brush sprites: exact pixel counts and geometry for
	 * squares, circles, diagonal/straight lines, dotted shapes and dots. */
	{
		ZacCardWindow *brushes = ZacCardWindow::createBlank(320, 200);
		CHECK(brushes != nullptr);
		if (brushes) {
			int bitmapId = 0;
			const int counts[32] = {
				256, 144, 64, 16, 208, 112, 52, 12,
				30, 20, 12, 6, 30, 20, 12, 6,
				32, 24, 8, 4, 32, 24, 8, 4,
				8, 5, 3, 1, 6, 6, 9, 4
			};
			CHECK(brushes->runMessageBox("reset paint").ok);
			CHECK(brushes->runMessageBox("choose brush tool").ok);
			std::array<QPoint, 32> centers{};
			for (int n = 1; n <= 32; n++) {
				const int column = (n - 1) / 4;
				const int row = (n - 1) % 4;
				const QPoint center(16 + column * 36, 16 + row * 36);
				centers[size_t(n - 1)] = center;
				CHECK(brushes->runMessageBox("set the brush to " + std::to_string(n)).ok);
				CHECK(brushes->runMessageBox("click at " + std::to_string(center.x())
					+ "," + std::to_string(center.y())).ok);
				if (!bitmapId) bitmapId = brushes->stack().cards[0].bitmapId;
				auto it = brushes->stack().bitmaps.find(bitmapId);
				CHECK(it != brushes->stack().bitmaps.end());
				int painted = 0;
				if (it != brushes->stack().bitmaps.end()) {
					for (int y = center.y() - 8; y < center.y() + 8; y++) {
						for (int x = center.x() - 8; x < center.x() + 8; x++) {
							if (it->second.image[size_t(y) * 320 + size_t(x)]) painted++;
						}
					}
				}
				CHECK(painted == counts[n - 1]);
			}
			auto pixel = [&](int brush, int dx, int dy) {
				auto it = brushes->stack().bitmaps.find(bitmapId);
				if (it == brushes->stack().bitmaps.end()) return false;
				const QPoint center = centers[size_t(brush - 1)];
				const int x = center.x() + dx, y = center.y() + dy;
				if (x < 0 || y < 0 || x >= 320 || y >= 200) return false;
				return it->second.image[size_t(y) * 320 + size_t(x)] != 0;
			};
			CHECK(pixel(1, -8, -8) && pixel(1, 7, 7));
			CHECK(!pixel(8, -2, -2) && pixel(8, -1, -2)
				&& pixel(8, -2, -1) && pixel(8, 1, 0));
			CHECK(pixel(9, 6, -7) && pixel(9, -8, 7)
				&& !pixel(9, -8, -7) && !pixel(9, 7, 7));
			CHECK(pixel(13, -8, -7) && pixel(13, 6, 7)
				&& !pixel(13, 7, -7) && !pixel(13, -8, 7));
			CHECK(pixel(17, -1, -8) && pixel(17, 0, 7)
				&& !pixel(17, -2, 0) && !pixel(17, 1, 0));
			CHECK(pixel(21, -8, 0) && pixel(21, 7, 1)
				&& !pixel(21, 0, -1) && !pixel(21, 0, 2));
			CHECK(pixel(25, 7, -7) && pixel(25, -7, 7)
				&& !pixel(25, 6, -6) && !pixel(25, -6, 6));
			CHECK(pixel(29, 0, -8) && pixel(29, 0, -5) && pixel(29, 0, 7)
				&& !pixel(29, 0, -7));
			CHECK(pixel(30, -8, 0) && pixel(30, -5, 0) && pixel(30, 7, 0)
				&& !pixel(30, -7, 0));
			CHECK(pixel(31, -1, -6) && pixel(31, 3, 5)
				&& !pixel(31, -6, -6) && !pixel(31, 2, 5));
			CHECK(pixel(32, -1, -1) && pixel(32, 0, 0)
				&& !pixel(32, -2, -1) && !pixel(32, 1, 0));
			delete brushes;
			QApplication::processEvents();
		}
	}

	/* Patterns palette and pattern editor: show/hide, choose a pattern,
	 * toggle cells in the 8x8 editor and write the result into the stack. */
	{
		StackOptions options;
		options.stackScript = "on openStack\rend openStack";
		const Bytes raw = buildStack(options);
		const QString stackPath = dir.path() + "/Patterns.stack";
		QFile stackFile(stackPath);
		CHECK(stackFile.open(QIODevice::WriteOnly));
		stackFile.write(reinterpret_cast<const char *>(raw.data()), qint64(raw.size()));
		stackFile.close();
		ZacCardWindow *pw = ZacCardWindow::open(stackPath);
		CHECK(pw != nullptr);
		if (pw) {
			CHECK(pw->hasWindow("Patterns"));
			CHECK(pw->runMessageBox("the visible of window \"Patterns\"").value == "false");
			CHECK(pw->runMessageBox("show window \"Patterns\"").ok);
			CHECK(pw->runMessageBox("the visible of window \"Patterns\"").value == "true");
			QWidget *palette = nullptr;
			for (QWidget *top : QApplication::topLevelWidgets()) {
				if (top->objectName() == "patternsPalette") palette = top;
			}
			CHECK(palette != nullptr && palette->isVisible());
			auto *swatch = palette ? palette->findChild<QPushButton *>("patternSwatch12") : nullptr;
			CHECK(swatch != nullptr);
			if (swatch) swatch->click();
			CHECK(pw->runMessageBox("the pattern").value == "12");

			bool editorSeen = false;
			QTimer::singleShot(0, [&] {
				QWidget *modal = QApplication::activeModalWidget();
				if (!modal) {
					for (QWidget *top : QApplication::topLevelWidgets()) {
						if (top->objectName() == "patternEditorDialog" && top->isVisible()) modal = top;
					}
				}
				editorSeen = modal != nullptr;
				if (modal) {
					if (auto *cell = modal->findChild<QPushButton *>("patternCell_0_0")) cell->click();
					if (auto *ok = modal->findChild<QPushButton *>("patternEditorOk")) ok->click();
				}
			});
			if (swatch) {
				QMouseEvent dbl(QEvent::MouseButtonDblClick, QPointF(5, 5),
					swatch->mapToGlobal(QPointF(5, 5)), Qt::LeftButton,
					Qt::LeftButton, Qt::NoModifier);
				QApplication::sendEvent(swatch, &dbl);
			}
			QApplication::processEvents();
			CHECK(editorSeen);
			CHECK(pw->stack().patterns[11][0] == 0x7F);
			CHECK(stackPatternRow(pw->stack(), 12, 0) == 0x7F);
			CHECK(pw->runMessageBox("hide window \"Patterns\"").ok);
			CHECK(pw->runMessageBox("the visible of window \"Patterns\"").value == "false");
			const QString saved = dir.path() + "/Patterns-saved";
			CHECK(pw->saveTo(saved));
			pw->close();
			QApplication::processEvents();
			ZacCardWindow *reopened = ZacCardWindow::open(saved);
			CHECK(reopened != nullptr);
			if (reopened) {
				CHECK(reopened->stack().patterns[11][0] == 0x7F);
				reopened->close();
				QApplication::processEvents();
			}
		}
	}

	/* AddColor PICT resources and files, temporary previews, hidden objects,
	 * layered/background drawing, sorting/compacting and install depth. */
	{
		StackOptions options;
		options.stackScript = "on openStack\rend openStack";
		const Bytes raw = buildStack(options);
		const QString stackPath = dir.path() + "/ColorExtra.stack";
		QFile stackFile(stackPath);
		CHECK(stackFile.open(QIODevice::WriteOnly));
		stackFile.write(reinterpret_cast<const char *>(raw.data()), qint64(raw.size()));
		stackFile.close();
		const QString pictFile = dir.path() + "/RedFile.pict";
		QFile pf(pictFile);
		CHECK(pf.open(QIODevice::WriteOnly));
		pf.write(makeRedPict());
		pf.close();
		ZacCardWindow *cw = ZacCardWindow::open(stackPath);
		CHECK(cw != nullptr);
		if (cw) {
			const QByteArray tiny = makeRedPict();
			cw->stack().resources.set(fourCC("PICT"), 501, "Tiny",
				Bytes(tiny.begin(), tiny.end()));
			CHECK(cw->runMessageBox("addColor depth").ok);
			CHECK(cw->runMessageBox("the result").value == "8");
			CHECK(cw->runMessageBox("addColor install,16").ok);
			CHECK(cw->runMessageBox("addColor depth").ok);
			CHECK(cw->runMessageBox("the result").value == "16");
			CHECK(cw->runMessageBox("addColor install").ok);
			CHECK(cw->runMessageBox("the result").value == "");

			/* PICT resource: point bounds use the image's own size. */
			CHECK(cw->runMessageBox("addColor addPict,cd,\"Tiny\",\"10,10\",t,-1").ok);
			CHECK(cw->runMessageBox("addColor colorCard").ok);
			QImage frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(10, 10) & 0xFFFFFF) == 0xFF0000);
			CHECK((frame.pixel(11, 11) & 0xFFFFFF) == 0xFF0000);
			CHECK(cw->runMessageBox("addColor getObjectType,cd,1").ok);
			CHECK(cw->runMessageBox("the result").value == "pictType");
			CHECK(cw->runMessageBox("addColor getPictName,cd,1").ok);
			CHECK(cw->runMessageBox("the result").value == "Tiny");
			CHECK(cw->runMessageBox("addColor getObjectColor,cd,1").ok);
			CHECK(cw->runMessageBox("the result").value == "0,0,0,t");
			CHECK(cw->runMessageBox("addColor getObjectClicked,cd,\"10,10\",\"pictType\"").ok);
			CHECK(cw->runMessageBox("the result").value == "1,4");
			CHECK(cw->runMessageBox("addColor getObjectClicked,cd,\"10,10\",\"rectType\"").ok);
			CHECK(cw->runMessageBox("the result").value == "-1,-1");

			/* PICT file: rect bounds scale the image. */
			CHECK(cw->runMessageBox("addColor addPictFile,cd,\"RedFile.pict\",\"40,10,50,20\",o,-1").ok);
			CHECK(cw->runMessageBox("addColor colorCard").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(45, 15) & 0xFFFFFF) == 0xFF0000);
			CHECK((frame.pixel(55, 15) & 0xFFFFFF) != 0xFF0000);
			CHECK(cw->runMessageBox("addColor getObjectType,cd,2").ok);
			CHECK(cw->runMessageBox("the result").value == "pictFileType");
			CHECK(cw->runMessageBox("addColor getObjectClicked,cd,\"45,15\",\"pictFileType\"").ok);
			CHECK(cw->runMessageBox("the result").value == "2,5");

			/* Temporary previews show immediately and vanish on colorCard. */
			CHECK(cw->runMessageBox("addColor colorRect,cd,\"100,20,120,40\",\"0,65535,0\",2").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(110, 30) & 0xFFFFFF) == 0x00FF00);
			CHECK(cw->runMessageBox("addColor colorCard").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(110, 30) & 0xFFFFFF) != 0x00FF00);
			CHECK(cw->runMessageBox("addColor colorField,bg,1,\"0,65535,0\",0").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(260, 90) & 0xFFFFFF) == 0x00FF00);
			CHECK(cw->runMessageBox("addColor colorCard").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(260, 90) & 0xFFFFFF) != 0x00FF00);
			CHECK(cw->runMessageBox("addColor colorPict,cd,\"Tiny\",\"150,30\",o").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(150, 30) & 0xFFFFFF) == 0xFF0000);
			CHECK(cw->runMessageBox("addColor colorPictFile,cd,\"RedFile.pict\",\"170,30,174,34\",o").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(171, 31) & 0xFFFFFF) == 0xFF0000);
			CHECK(cw->runMessageBox("addColor colorCard").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(150, 30) & 0xFFFFFF) != 0xFF0000);
			CHECK((frame.pixel(171, 31) & 0xFFFFFF) != 0xFF0000);

			/* disable ignores other AddColor commands until enable. */
			CHECK(cw->runMessageBox("addColor disable").ok);
			CHECK(cw->runMessageBox("addColor addRect,cd,\"350,10,360,20\",\"65535,0,0\",0,-1").ok);
			CHECK(cw->runMessageBox("addColor enable").ok);
			CHECK(cw->runMessageBox("addColor colorCard").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(355, 15) & 0xFFFFFF) != 0xFF0000);

			/* disableObject hides an overlay and getObjectClicked skips it. */
			CHECK(cw->runMessageBox("addColor addRect,cd,\"200,150,220,170\",\"65535,0,0\",0,-1").ok);
			CHECK(cw->runMessageBox("addColor colorCard").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(210, 160) & 0xFFFFFF) == 0xFF0000);
			CHECK(cw->runMessageBox("addColor disableObject,cd,3").ok);
			CHECK(cw->runMessageBox("addColor colorCard").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(210, 160) & 0xFFFFFF) != 0xFF0000);
			CHECK(cw->runMessageBox("addColor getObjectClicked,cd,\"210,160\"").ok);
			CHECK(cw->runMessageBox("the result").value == "-1,-1");
			CHECK(cw->runMessageBox("addColor enableObject,cd,3").ok);
			CHECK(cw->runMessageBox("addColor colorCard").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(210, 160) & 0xFFFFFF) == 0xFF0000);

			/* Layered ordering puts background parts over card surfaces;
			 * colorCard puts card objects over background objects. */
			CHECK(cw->runMessageBox("addColor addField,bg,1,\"0,65535,0\",0,-1").ok);
			CHECK(cw->runMessageBox("addColor addRect,cd,\"200,55,280,95\",\"65535,0,0\",0,-1").ok);
			CHECK(cw->runMessageBox("addColor colorCard").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(250, 90) & 0xFFFFFF) == 0xFF0000);
			CHECK(cw->runMessageBox("addColor colorCardLayered").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(250, 90) & 0xFFFFFF) == 0x00FF00);
			CHECK(cw->runMessageBox("addColor colorBackground").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
		}

		/* colorBackground hides card-only color; restore with colorCard. */
		if (cw) {
			CHECK(cw->runMessageBox("addColor addRect,cd,\"320,10,340,30\",\"65535,0,0\",0,-1").ok);
			CHECK(cw->runMessageBox("addColor colorCard").ok);
			QImage frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(330, 20) & 0xFFFFFF) == 0xFF0000);
			CHECK(cw->runMessageBox("addColor colorBackground").ok);
			frame = cw->renderer().render(cw->currentCard(), cw->renderState());
			CHECK((frame.pixel(330, 20) & 0xFFFFFF) != 0xFF0000);
			CHECK(cw->runMessageBox("addColor colorCard").ok);

			/* sort puts button/field overlays in front of rect/picture. */
			/* compact drops colors for a deleted field. */
			CHECK(cw->runMessageBox("addColor moveToFront,cd,1").ok);
			CHECK(cw->runMessageBox("the result").value == "5");
			CHECK(cw->runMessageBox("addColor getObjectClicked,cd,\"210,160\"").ok);
			// objects order now changed; just verify a valid index came back
			CHECK(cw->runMessageBox("the result").value != "-1,-1");
			CHECK(cw->runMessageBox("delete bg field \"Title\"").ok);
			CHECK(cw->runMessageBox("addColor compact,bg").ok);
			for (const ColorObject &object : cw->stack().colorBackgrounds[cw->background().id]) {
				CHECK(!(object.type == ColorObject::Type::Field && object.id == 1));
			}
			cw->close();
			QApplication::processEvents();
		}
	}

	/* Native Color Editor palette: modes 3/4 select overlays, swatches
	 * edit them, and palette actions create, delete, layer and place. */
	{
		StackOptions options;
		options.stackScript = "on openStack\rend openStack";
		const Bytes raw = buildStack(options);
		const QString stackPath = dir.path() + "/ColorEditor.stack";
		QFile stackFile(stackPath);
		CHECK(stackFile.open(QIODevice::WriteOnly));
		stackFile.write(reinterpret_cast<const char *>(raw.data()), qint64(raw.size()));
		stackFile.close();
		ZacCardWindow *iw = ZacCardWindow::open(stackPath);
		CHECK(iw != nullptr);
		if (iw) {
			const QByteArray tiny = makeRedPict();
			iw->stack().resources.set(fourCC("PICT"), 502, "Dot",
				Bytes(tiny.begin(), tiny.end()));
			iw->stack().resources.set(fourCC("PICT"), 503, "Dot2",
				Bytes(tiny.begin(), tiny.end()));
			CHECK(iw->runMessageBox("addColor addRect,cd,\"100,100,140,130\",\"0,0,65535\",0,-1").ok);
			CHECK(iw->runMessageBox("addColor addPict,cd,\"Dot\",\"200,100\",o,-1").ok);
			CHECK(iw->runMessageBox("addColor colorCard").ok);
			CHECK(iw->runMessageBox("addColor palette").ok);
			QWidget *palette = nullptr;
			for (QWidget *top : QApplication::topLevelWidgets()) {
				if (top->windowTitle() == "AddColor") palette = top;
			}
			CHECK(palette != nullptr);
			auto *status = palette ? palette->findChild<QLabel *>("addColorStatus") : nullptr;
			CHECK(status != nullptr);
			auto *rectMode = palette ? palette->findChild<QPushButton *>("addColorMode4") : nullptr;
			CHECK(rectMode != nullptr);
			if (rectMode) rectMode->click();
			QApplication::processEvents();
			CHECK(rectMode && rectMode->isChecked());
			click(iw->cardView(), QPoint(120, 115));
			CHECK(status && status->text().contains("rectangle", Qt::CaseInsensitive));
			CHECK(iw->addColorSelectionRect() == QRect(100, 100, 40, 30));

			/* A swatch edits the selected rectangle through the native database. */
			auto *redSwatch = palette
				? palette->findChild<QPushButton *>("addColorSwatch_ff0000") : nullptr;
			CHECK(redSwatch != nullptr);
			if (redSwatch) redSwatch->click();
			CHECK(iw->runMessageBox("addColor getObjectColor,cd,1").ok);
			CHECK(iw->runMessageBox("the result").value == "65535,0,0");
			QImage frame = iw->renderer().render(iw->currentCard(), iw->renderState());
			CHECK((frame.pixel(110, 110) & 0xFFFFFF) == 0xFF0000);

			/* New Rect creates an overlay in the current color; Delete removes it. */
			auto *newRect = palette ? palette->findChild<QPushButton *>("addColorNewRect") : nullptr;
			CHECK(newRect != nullptr);
			if (newRect) newRect->click();
			CHECK(iw->runMessageBox("addColor getObjectType,cd,3").ok);
			CHECK(iw->runMessageBox("the result").value == "rectType");
			CHECK(iw->runMessageBox("addColor getObjectColor,cd,3").ok);
			CHECK(iw->runMessageBox("the result").value == "65535,0,0");
			auto *remove = palette ? palette->findChild<QPushButton *>("addColorDelete") : nullptr;
			CHECK(remove != nullptr);
			if (remove) remove->click();
			CHECK(iw->runMessageBox("addColor getObjectType,cd,3").ok);
			CHECK(iw->runMessageBox("the result").value.empty());

			/* Front/Back move the selected overlay and keep the selection. */
			click(iw->cardView(), QPoint(120, 115));
			auto *front = palette ? palette->findChild<QPushButton *>("addColorFront") : nullptr;
			CHECK(front != nullptr);
			if (front) front->click();
			CHECK(iw->runMessageBox("addColor getObjectClicked,cd,\"120,115\",\"rectType\"").ok);
			CHECK(iw->runMessageBox("the result").value == "2,3");
			auto *back = palette ? palette->findChild<QPushButton *>("addColorBack") : nullptr;
			CHECK(back != nullptr);
			if (back) back->click();
			CHECK(iw->runMessageBox("addColor getObjectClicked,cd,\"120,115\",\"rectType\"").ok);
			CHECK(iw->runMessageBox("the result").value == "1,3");

			/* Mode 3 selects PICT overlays and shows their bounds. */
			auto *pictMode = palette ? palette->findChild<QPushButton *>("addColorMode3") : nullptr;
			CHECK(pictMode != nullptr);
			if (pictMode) pictMode->click();
			click(iw->cardView(), QPoint(200, 100));
			CHECK(status && status->text().contains("Picture", Qt::CaseInsensitive));
			CHECK(iw->addColorSelectionRect() == QRect(200, 100, 2, 2));

			/* Place Picture places a PICT resource from the stack. */
			bool dialogHandled = false;
			QTimer::singleShot(0, [&] {
				if (QWidget *modal = QApplication::activeModalWidget()) {
					if (auto *list = modal->findChild<QListWidget *>("addColorPictureList")) {
						for (int i = 0; i < list->count(); i++) {
							if (list->item(i)->text() == "Dot2") list->setCurrentRow(i);
						}
					}
					if (auto *place = modal->findChild<QPushButton *>("addColorPlaceButton")) {
						place->click();
					}
					dialogHandled = true;
				}
			});
			auto *placeButton = palette
				? palette->findChild<QPushButton *>("addColorPlacePicture") : nullptr;
			CHECK(placeButton != nullptr);
			if (placeButton) placeButton->click();
			CHECK(dialogHandled);
			CHECK(iw->runMessageBox("addColor getObjectType,cd,3").ok);
			CHECK(iw->runMessageBox("the result").value == "pictType");
			CHECK(iw->runMessageBox("addColor getPictName,cd,3").ok);
			CHECK(iw->runMessageBox("the result").value == "Dot2");

			/* Paint opens a new picture editor when no overlay is selected;
			 * painting and saving adds a PICT resource. */
			auto *paintButton = palette
				? palette->findChild<QPushButton *>("addColorPaint") : nullptr;
			CHECK(paintButton != nullptr);
			if (rectMode) rectMode->click();
			click(iw->cardView(), QPoint(400, 300));
			if (paintButton) paintButton->click();
			QWidget *editor = nullptr;
			for (QWidget *top : QApplication::topLevelWidgets()) {
				if (top->objectName() == "pictEditorWindow" && top->isVisible()) editor = top;
			}
			CHECK(editor != nullptr);
			if (editor) {
				auto *canvas = editor->findChild<QWidget *>("pictEditorCanvas");
				auto *red = editor->findChild<QPushButton *>("pictEditorColor_ff0000");
				auto *save = editor->findChild<QPushButton *>("pictEditorSave");
				CHECK(canvas != nullptr && red != nullptr && save != nullptr);
				if (red) red->click();
				if (canvas) click(canvas, QPoint(10, 10));
				if (save) save->click();
				const Resource *made = iw->stack().resources.findNamed(fourCC("PICT"), "Picture 1");
				CHECK(made != nullptr);
				if (made) {
					QString error;
					const QImage decoded = decodePict(QByteArray(
						reinterpret_cast<const char *>(made->data.data()),
						qsizetype(made->data.size())), &error);
					CHECK(decoded.size() == QSize(200, 150));
					if (decoded.size() == QSize(200, 150)) {
						CHECK((decoded.pixel(10, 10) & 0xFFFFFF) == 0xFF0000);
						CHECK((decoded.pixel(11, 10) & 0xFFFFFF) == 0xFFFFFF);
					}
				}
				/* Import/Export, scale, crop and marquee selection. */
				auto *pictWindow = static_cast<PictEditorWindow *>(editor);
				CHECK(editor->findChild<QPushButton *>("pictEditorImport") != nullptr);
				CHECK(editor->findChild<QPushButton *>("pictEditorExport") != nullptr);
				CHECK(editor->findChild<QPushButton *>("pictEditorResize") != nullptr);
				CHECK(editor->findChild<QPushButton *>("pictEditorCrop") != nullptr);
				const QString exportedPath = dir.path() + "/Exported.pict";
				QString transferError;
				CHECK(pictWindow->exportImage(exportedPath, &transferError));
				CHECK(isPictFile(exportedPath));
				{
					QFile exportedFile(exportedPath);
					CHECK(exportedFile.open(QIODevice::ReadOnly));
					QString decodeError;
					const QImage exportedImage = decodePict(exportedFile.readAll(), &decodeError);
					CHECK(exportedImage.size() == QSize(200, 150));
					if (exportedImage.size() == QSize(200, 150)) {
						CHECK((exportedImage.pixel(10, 10) & 0xFFFFFF) == 0xFF0000);
					}
				}
				pictWindow->scaleImage(100, 75);
				CHECK(pictWindow->image().size() == QSize(100, 75));
				CHECK((pictWindow->image().pixel(5, 5) & 0xFFFFFF) == 0xFF0000);
				CHECK(pictWindow->cropImage(QRect(0, 0, 10, 10)));
				CHECK(pictWindow->image().size() == QSize(10, 10));
				CHECK(pictWindow->importImage(exportedPath, &transferError));
				CHECK(pictWindow->image().size() == QSize(200, 150));
				CHECK((pictWindow->image().pixel(10, 10) & 0xFFFFFF) == 0xFF0000);

				/* The Resize dialog keeps proportions by default. */
				bool resizeDialogSeen = false;
				QTimer::singleShot(0, [&] {
					QWidget *modal = QApplication::activeModalWidget();
					if (!modal) {
						for (QWidget *top : QApplication::topLevelWidgets()) {
							if (top->objectName() == "pictResizeDialog" && top->isVisible()) modal = top;
						}
					}
					resizeDialogSeen = modal != nullptr;
					if (modal) {
						if (auto *width = modal->findChild<QSpinBox *>("pictResizeWidth")) {
							width->setValue(40);
						}
						if (auto *ok = modal->findChild<QPushButton *>("pictResizeOk")) ok->click();
					}
				});
				auto *resizeButton = editor->findChild<QPushButton *>("pictEditorResize");
				if (resizeButton) resizeButton->click();
				QApplication::processEvents();
				CHECK(resizeDialogSeen);
				CHECK(pictWindow->image().size() == QSize(40, 30));

				/* Marquee selection and Crop. */
				CHECK(pictWindow->importImage(exportedPath, &transferError));
				auto *selectTool = editor->findChild<QPushButton *>("pictEditorToolSelect");
				auto *selectCanvas = editor->findChild<QWidget *>("pictEditorCanvas");
				CHECK(selectTool != nullptr && selectCanvas != nullptr);
				if (selectTool && selectCanvas) {
					selectTool->click();
					drag(selectCanvas, QPoint(0, 0), QPoint(19, 19));
					CHECK(pictWindow->cropSelection());
					CHECK(pictWindow->image().size() == QSize(20, 20));
				}
				auto *closeEditor = editor->findChild<QPushButton *>("pictEditorClose");
				if (closeEditor) closeEditor->click();
				QApplication::processEvents();
			}

			/* Editing a selected PICT resource writes back to the same resource
			 * and updates the overlay on the card. */
			if (pictMode) pictMode->click();
			click(iw->cardView(), QPoint(200, 100));
			if (paintButton) paintButton->click();
			QWidget *resourceEditor = nullptr;
			for (QWidget *top : QApplication::topLevelWidgets()) {
				if (top->objectName() == "pictEditorWindow" && top->isVisible()
						&& top->windowTitle().contains("Dot")) resourceEditor = top;
			}
			CHECK(resourceEditor != nullptr);
			if (resourceEditor) {
				auto *canvas = resourceEditor->findChild<QWidget *>("pictEditorCanvas");
				auto *blue = resourceEditor->findChild<QPushButton *>("pictEditorColor_0000ff");
				auto *save = resourceEditor->findChild<QPushButton *>("pictEditorSave");
				CHECK(canvas != nullptr && blue != nullptr && save != nullptr);
				if (blue) blue->click();
				if (canvas) click(canvas, QPoint(0, 0));
				if (save) save->click();
				const Resource *res = iw->stack().resources.find(fourCC("PICT"), 502);
				CHECK(res != nullptr);
				if (res) {
					QString error;
					const QImage decoded = decodePict(QByteArray(
						reinterpret_cast<const char *>(res->data.data()),
						qsizetype(res->data.size())), &error);
					CHECK(decoded.size() == QSize(2, 2));
					if (decoded.size() == QSize(2, 2)) {
						CHECK((decoded.pixel(0, 0) & 0xFFFFFF) == 0x0000FF);
					}
				}
				frame = iw->renderer().render(iw->currentCard(), iw->renderState());
				CHECK((frame.pixel(200, 100) & 0xFFFFFF) == 0x0000FF);
				auto *closeEditor = resourceEditor->findChild<QPushButton *>("pictEditorClose");
				if (closeEditor) closeEditor->click();
				QApplication::processEvents();
			}

			/* Dragging the selected overlay moves it; dragging its corner resizes it. */
			if (rectMode) rectMode->click();
			click(iw->cardView(), QPoint(120, 115));
			CHECK(iw->addColorSelectionRect() == QRect(100, 100, 40, 30));
			drag(iw->cardView(), QPoint(120, 115), QPoint(140, 125));
			CHECK(iw->addColorSelectionRect() == QRect(120, 110, 40, 30));
			CHECK(iw->runMessageBox("addColor getObjectBounds,cd,1").ok);
			CHECK(iw->runMessageBox("the result").value == "120,110,160,140");
			drag(iw->cardView(), QPoint(158, 138), QPoint(178, 148));
			CHECK(iw->addColorSelectionRect() == QRect(120, 110, 60, 40));
			CHECK(iw->runMessageBox("addColor getObjectBounds,cd,1").ok);
			CHECK(iw->runMessageBox("the result").value == "120,110,180,150");

			CHECK(iw->runMessageBox("addColor close").ok);
			CHECK(!iw->addColorActive());
			iw->close();
			QApplication::processEvents();
		}
	}

	/* AddColor's database: a red rectangle, read back and rendered under
	 * the black-and-white card. */
	CHECK(w->runMessageBox("addColor addRect,\"cd\",\"300,200,340,230\",\"65535,0,0\",0,-1").ok);
	CHECK(w->runMessageBox("addColor colorCard").ok);
	CHECK(w->runMessageBox("addColor getObjectColor,cd,1").ok);
	CHECK(w->runMessageBox("the result").value == "65535,0,0");
	{
		const QImage colored = w->renderer().render(w->currentCard(), w->renderState());
		CHECK((colored.pixel(310, 210) & 0xFFFFFF) == 0xFF0000);
	}

	/* Sort cards by their names (handbook page 434). */
	CHECK(w->runMessageBox("set name of card 2 to \"Zulu\"").ok);
	CHECK(w->runMessageBox("sort cards descending").ok);
	CHECK(w->stack().cards[0].name == "Zulu");
	CHECK(w->runMessageBox("sort cards ascending").ok);
	CHECK(w->stack().cards[0].name == "One");

	/* edit script opens ZacCard's Info box for the object's script. */
	{
		auto inspectDialog = [&](const std::string &line) {
			QString title;
			QTimer::singleShot(0, [&] {
				if (QWidget *modal = QApplication::activeModalWidget()) {
					title = modal->windowTitle();
					modal->close();
				}
			});
			hypertalk::Result r = w->runMessageBox(line);
			if (!r.ok) return "ERROR: " + QString::fromStdString(r.error);
			return title;
		};
		CHECK(inspectDialog("edit script of this card") == "Card Info");
		CHECK(inspectDialog("edit script of this background") == "Background Info");
		CHECK(inspectDialog("edit script of this stack") == "Stack Info");
		CHECK(inspectDialog("edit script of bg fld \"Title\"") == "Title Info");
		CHECK(inspectDialog("edit script of bg btn \"Next\"") == "Next Info");
		CHECK(w->runMessageBox("flash 1").ok);
	}

	CHECK(w->modified());
	const QString navigationSaved = dir.path() + "/Navigation-saved";
	CHECK(w->saveTo(navigationSaved));
	CHECK(QFile::exists(navigationSaved + ".rsrc"));
	MacFile savedInfo;
	std::string savedError;
	auto reopened = openStackFile(QFile::encodeName(navigationSaved).toStdString(), savedInfo, savedError);
	CHECK(reopened != nullptr);
	if (reopened) {
		const Part &field = reopened->backgrounds[0].parts[0];
		const PartContent *content = partText(*reopened, reopened->cards[0], field, true);
		CHECK(content && content->text == "Hi");
		CHECK(!reopened->colorCards.empty());
		CardRenderer renderer(*reopened);
		const QImage colored = renderer.render(0, RenderState());
		CHECK((colored.pixel(310, 210) & 0xFFFFFF) == 0xFF0000);
	}
	/* A visual effect animates the card change triggered by go. */
	{
		StackOptions options;
		options.secondCardName = "Two";
		options.stackScript =
			"on GoVisual\r"
			"  visual effect checkerboard very fast to white\r"
			"  go to card 2\r"
			"end GoVisual";
		const Bytes visualBytes = buildStack(options);
		const QString visualPath = dir.path() + "/Visual.stack";
		QFile visualFile(visualPath);
		CHECK(visualFile.open(QIODevice::WriteOnly));
		visualFile.write(reinterpret_cast<const char *>(visualBytes.data()), qint64(visualBytes.size()));
		visualFile.close();
		ZacCardWindow *visualWindow = ZacCardWindow::open(visualPath);
		CHECK(visualWindow != nullptr);
		if (visualWindow) {
			CHECK(visualWindow->runMessageBox("GoVisual").ok);
			CHECK(visualWindow->currentCard() == 1);
			visualWindow->close();
			QApplication::processEvents();
		}
	}

	/* type with commandKey sends commandKeyDown before menu shortcuts. */
	{
		StackOptions options;
		options.stackScript = "on commandKeyDown whichKey\r  put whichKey into field 1\rend commandKeyDown";
		const Bytes keyBytes = buildStack(options);
		const QString keyPath = dir.path() + "/TypeKey.stack";
		QFile keyFile(keyPath);
		CHECK(keyFile.open(QIODevice::WriteOnly));
		keyFile.write(reinterpret_cast<const char *>(keyBytes.data()), qint64(keyBytes.size()));
		keyFile.close();
		ZacCardWindow *keyWindow = ZacCardWindow::open(keyPath);
		CHECK(keyWindow != nullptr);
		if (keyWindow) {
			CHECK(keyWindow->runMessageBox("type \"p\" with commandKey").ok);
			const Part &field = keyWindow->background().parts[0];
			CHECK(keyWindow->text(keyWindow->partRef(field, true)) == "p");
			keyWindow->close();
			QApplication::processEvents();
		}
	}

	/* HyperTalk text-file streams use the real window host: open, read with
	 * until/at/for, close, and open creates a missing file. */
	{
		const QString textPath = dir.path() + "/stream.txt";
		const QString createdPath = dir.path() + "/created.txt";
		QFile textFile(textPath);
		CHECK(textFile.open(QIODevice::WriteOnly));
		textFile.write("alpha\tbeta\rgamma");
		textFile.close();
		StackOptions options;
		const std::string streamPath = textPath.toStdString();
		const std::string newPath = createdPath.toStdString();
		options.stackScript =
			"on ReadStream\r"
			"  open file \"" + streamPath + "\"\r"
			"  read from file \"" + streamPath + "\" until tab\r"
			"  put it into a\r"
			"  read from file \"" + streamPath + "\" at 6 for 5\r"
			"  put it into b\r"
			"  read from file \"" + streamPath + "\" until eof\r"
			"  put a & \"|\" & b & \"|\" & it into msg\r"
			"  close file \"" + streamPath + "\"\r"
			"end ReadStream\r"
			"on CreateStream\r"
			"  open file \"" + newPath + "\"\r"
			"  put the result into r\r"
			"  write \"hello\" to file \"" + newPath + "\"\r"
			"  write \"!\" to file \"" + newPath + "\"\r"
			"  close file \"" + newPath + "\"\r"
			"  put r into msg\r"
			"end CreateStream";
		const Bytes bytes = buildStack(options);
		const QString stackPath = dir.path() + "/FileStreams.stack";
		QFile stackFile(stackPath);
		CHECK(stackFile.open(QIODevice::WriteOnly));
		stackFile.write(reinterpret_cast<const char *>(bytes.data()), qint64(bytes.size()));
		stackFile.close();
		ZacCardWindow *streamWindow = ZacCardWindow::open(stackPath);
		CHECK(streamWindow != nullptr);
		if (streamWindow) {
			CHECK(streamWindow->runMessageBox("ReadStream").ok);
			CHECK(MessageBox::instance()->text() == "alpha\t|beta |gamma");
			CHECK(streamWindow->runMessageBox("CreateStream").ok);
			CHECK(MessageBox::instance()->text().isEmpty());
			CHECK(QFile::exists(createdPath));
			QFile created(createdPath);
			CHECK(created.open(QIODevice::ReadOnly));
			CHECK(created.readAll() == "hello!");
			streamWindow->close();
			QApplication::processEvents();
		}
	}

	/* Printing properties, report templates, copy template and print jobs. */
	{
		w->stack().printSettings.id = 0x4F00;
		ReportTemplate labels;
		labels.id = 0x4000;
		labels.name = "Labels";
		labels.margins = Rect{ 40, 30, 30, 30 };
		labels.cellWidth = 500;
		labels.cellHeight = 150;
		labels.flags = 0x0100;
		labels.header = "Report \x04";
		ReportItem item;
		item.rect = Rect{ 5, 5, 60, 200 };
		item.flags = 0x3c03;
		item.textSize = 10;
		item.textHeight = 13;
		item.textStyle = 0;
		item.content = "field \"Title\"";
		item.font = "Geneva";
		labels.items.push_back(item);
		w->stack().reportTemplates[0x4000] = labels;
		w->stack().printSettings.templateRefs.push_back({ 0x4000, "Labels" });
		CHECK(w->runMessageBox("the reportTemplates of this stack").value == "Labels");
		CHECK(w->runMessageBox("set the printMargins to 10,20,30,40").ok);
		CHECK(w->runMessageBox("the printMargins").value == "10,20,30,40");
		CHECK(w->runMessageBox("set the printTextAlign to center").ok);
		CHECK(w->runMessageBox("the printTextAlign").value == "center");
		CHECK(w->runMessageBox("set the printTextFont to \"Times\"").ok);
		CHECK(w->runMessageBox("set the printTextSize to 14").ok);
		CHECK(w->runMessageBox("set the printTextHeight to 18").ok);
		CHECK(w->runMessageBox("set the printTextStyle to \"bold,italic\"").ok);
		CHECK(w->runMessageBox("the printTextFont").value == "Times");
		CHECK(w->runMessageBox("the printTextSize").value == "14");
		CHECK(w->runMessageBox("the printTextStyle").value == "bold,italic");
		CHECK(w->runMessageBox("reset printing").ok);
		CHECK(w->runMessageBox("the printMargins").value == "0,0,0,0");
		CHECK(w->runMessageBox("the printTextStyle").value == "plain");
		/* Copy a template into another open stack window. */
		StackOptions targetOptions;
		const Bytes targetBytes = buildStack(targetOptions);
		const QString targetPath = dir.path() + "/PrintTarget.stack";
		QFile targetFile(targetPath);
		CHECK(targetFile.open(QIODevice::WriteOnly));
		targetFile.write(reinterpret_cast<const char *>(targetBytes.data()), qint64(targetBytes.size()));
		targetFile.close();
		ZacCardWindow *targetWindow = ZacCardWindow::open(targetPath);
		CHECK(targetWindow != nullptr);
		if (targetWindow) {
			CHECK(w->runMessageBox("copy template \"Labels\" to stack \"PrintTarget\"").ok);
			CHECK(targetWindow->stack().reportTemplates.size() == 1);
			CHECK(targetWindow->stack().printSettings.templateRefs.size() == 1);
			CHECK(targetWindow->stack().printSettings.templateRefs[0].second == "Labels");
			CHECK(targetWindow->runMessageBox("the reportTemplates of this stack").value == "Labels");
			targetWindow->close();
			QApplication::processEvents();
		}
		/* Headless print jobs produce PDF pages when ZACCARD_PRINT_FILE is set. */
		const QString pdfPath = dir.path() + "/print.pdf";
		qputenv("ZACCARD_PRINT_FILE", pdfPath.toUtf8());
		CHECK(w->runMessageBox("open printing").ok);
		CHECK(w->runMessageBox("print card").ok);
		CHECK(w->runMessageBox("print \"hello\"").ok);
		CHECK(w->runMessageBox("close printing").ok);
		CHECK(QFileInfo(pdfPath).size() > 0);
		QFile::remove(pdfPath);
		CHECK(w->runMessageBox("open report printing with template \"Labels\"").ok);
		CHECK(w->runMessageBox("print card").ok);
		CHECK(w->runMessageBox("close printing").ok);
		CHECK(QFileInfo(pdfPath).size() > 0);
		QFile::remove(pdfPath);
		CHECK(w->runMessageBox("open report printing with template \"Nope\"").ok);
		CHECK(w->runMessageBox("put the result into msg").ok);
		CHECK(MessageBox::instance()->text() == "no such report template");
		qunsetenv("ZACCARD_PRINT_FILE");
	}

	/* Native Message Watcher and Variable Watcher windows. */
	{
		const std::string savedScript = w->stack().script;
		w->stack().script =
			"on WatcherPing x\r"
			"  put x into watchedLocal\r"
			"end WatcherPing";
		CHECK(w->runMessageBox("show Message Watcher").ok);
		CHECK(w->runMessageBox("the visible of window \"Message Watcher\"").value == "true");
		QWidget *messagePanel = nullptr;
		for (QWidget *top : QApplication::topLevelWidgets()) {
			if (top->windowTitle() == "Message Watcher") messagePanel = top;
		}
		CHECK(messagePanel != nullptr);
		auto *messageList = messagePanel ? messagePanel->findChild<QListWidget *>("messageWatcherList") : nullptr;
		CHECK(messageList != nullptr);
		CHECK(w->runMessageBox("set the hideIdle of window \"Message Watcher\" to true").ok);
		CHECK(w->runMessageBox("the hideIdle of window \"Message Watcher\"").value == "true");
		CHECK(w->runMessageBox("set the hideIdle of window \"Message Watcher\" to false").ok);
		w->sendMessage(w->thisCard(), "WatcherPing", { "7" });
		bool sawPing = false;
		if (messageList) {
			for (int i = 0; i < messageList->count(); i++) {
				if (messageList->item(i)->text().contains("watcherping 7", Qt::CaseInsensitive)) sawPing = true;
			}
		}
		CHECK(sawPing);
		CHECK(w->runMessageBox("hide window \"Message Watcher\"").ok);
		CHECK(w->runMessageBox("the visible of window \"Message Watcher\"").value == "false");

		CHECK(w->runMessageBox("set the rect of window \"Variable Watcher\" to \"10,20,210,320\"").ok);
		CHECK(w->runMessageBox("the rect of window \"Variable Watcher\"").value == "10,20,210,320");
		CHECK(w->runMessageBox("set the hBarLoc of window \"Variable Watcher\" to 40").ok);
		CHECK(w->runMessageBox("the hBarLoc of window \"Variable Watcher\"").value == "40");
		CHECK(w->runMessageBox("show Variable Watcher").ok);
		CHECK(w->runMessageBox("the visible of window \"Variable Watcher\"").value == "true");
		QWidget *variablePanel = nullptr;
		for (QWidget *top : QApplication::topLevelWidgets()) {
			if (top->windowTitle() == "Variable Watcher") variablePanel = top;
		}
		CHECK(variablePanel != nullptr);
		auto *variableList = variablePanel ? variablePanel->findChild<QListWidget *>("variableWatcherList") : nullptr;
		CHECK(variableList != nullptr);
		bool sawVariable = false;
		if (variableList) {
			for (int i = 0; i < variableList->count(); i++) {
				if (variableList->item(i)->text().contains("watchedlocal = 7", Qt::CaseInsensitive)) sawVariable = true;
			}
		}
		CHECK(sawVariable);
		CHECK(w->runMessageBox("hide Variable Watcher").ok);
		CHECK(w->runMessageBox("the visible of window \"Variable Watcher\"").value == "false");
		w->stack().script = savedScript;
	}

	/* Debugger checkpoint pauses in a nested event loop, displays the script
	 * line, and Step/Continue buttons advance execution. */
	{
		StackOptions options;
		options.stackScript = "on openStack\rend openStack";
		options.firstCardScript =
			"on runDebug\r"
			"  debug checkpoint\r"
			"  put \"one\" into msg\r"
			"  put \"two\" into msg\r"
			"end runDebug";
		const Bytes raw = buildStack(options);
		const QString path = dir.path() + "/Debugger.stack";
		QFile file(path);
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(reinterpret_cast<const char *>(raw.data()), qint64(raw.size()));
		file.close();
		ZacCardWindow *dw = ZacCardWindow::open(path);
		CHECK(dw != nullptr);
		if (dw) {
			std::vector<int> rows;
			QTimer driver;
			driver.setInterval(5);
			QObject::connect(&driver, &QTimer::timeout, [&] {
				QWidget *dbg = nullptr;
				for (QWidget *top : QApplication::topLevelWidgets()) {
					if (top->objectName() == "debuggerWindow" && top->isVisible()) dbg = top;
				}
				if (!dbg) return;
				auto *list = dbg->findChild<QListWidget *>("debuggerList");
				auto *step = dbg->findChild<QPushButton *>("debuggerStep");
				auto *cont = dbg->findChild<QPushButton *>("debuggerContinue");
				if (!list || !step || !cont) return;
				const int row = list->currentRow();
				if (rows.empty() || rows.back() != row) rows.push_back(row);
				if (row <= 2) step->click();
				else cont->click();
			});
			driver.start();
			const hypertalk::Result r = dw->sendMessage(dw->thisCard(), "runDebug", {}, true);
			driver.stop();
			CHECK(r.ok);
			CHECK(dw->messageBox() == "two");
			CHECK(rows.size() == 3);
			if (rows.size() == 3) {
				CHECK(rows[0] == 1 && rows[1] == 2 && rows[2] == 3);
			}
			QWidget *dbg = nullptr;
			for (QWidget *top : QApplication::topLevelWidgets()) {
				if (top->objectName() == "debuggerWindow") dbg = top;
			}
			CHECK(dbg == nullptr || !dbg->isVisible());
			dw->close();
			QApplication::processEvents();
		}
	}

	/* go back / go forth / go recent card move through recent cards. */
	{
		StackOptions options;
		options.stackScript = "on openStack\rend openStack";
		const Bytes raw = buildStack(options);
		const QString path = dir.path() + "/GoHistory.stack";
		QFile file(path);
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(reinterpret_cast<const char *>(raw.data()), qint64(raw.size()));
		file.close();
		ZacCardWindow *gh = ZacCardWindow::open(path);
		CHECK(gh != nullptr);
		if (gh) {
			gh->goToCard(1);
			CHECK(gh->currentCard() == 1);
			CHECK(gh->goBack());
			CHECK(gh->currentCard() == 0);
			CHECK(gh->runMessageBox("go recent card").ok);
			CHECK(gh->currentCard() == 1);
			CHECK(gh->runMessageBox("go back").ok);
			CHECK(gh->currentCard() == 0);
			CHECK(gh->runMessageBox("go forth").ok);
			CHECK(gh->currentCard() == 1);
			gh->close();
			QApplication::processEvents();
		}
	}

	/* open text documents in a native viewer; SimpleText/TeachText map to it. */
	{
		StackOptions options;
		options.stackScript = "on openStack\rend openStack";
		const Bytes raw = buildStack(options);
		const QString path = dir.path() + "/OpenDoc.stack";
		QFile file(path);
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(reinterpret_cast<const char *>(raw.data()), qint64(raw.size()));
		file.close();
		QFile textFile(dir.path() + "/Notes.txt");
		CHECK(textFile.open(QIODevice::WriteOnly));
		textFile.write("Hello\rWorld");
		textFile.close();
		ZacCardWindow *ow = ZacCardWindow::open(path);
		CHECK(ow != nullptr);
		if (ow) {
			CHECK(ow->runMessageBox("open \"Notes.txt\"").ok);
			CHECK(ow->runMessageBox("the result").value.empty());
			QWidget *doc = nullptr;
			for (QWidget *top : QApplication::topLevelWidgets()) {
				if (top->objectName() == "textDocumentWindow" && top->windowTitle() == "Notes.txt") doc = top;
			}
			CHECK(doc != nullptr && doc->isVisible());
			QPointer<QWidget> guard(doc);
			if (doc) {
				auto *edit = doc->findChild<QPlainTextEdit *>();
				CHECK(edit != nullptr);
				if (edit) {
					CHECK(edit->toPlainText().contains("Hello"));
					CHECK(edit->toPlainText().contains("World"));
				}
			}
			CHECK(ow->runMessageBox("open \"Notes.txt\" with \"SimpleText\"").ok);
			int count = 0;
			for (QWidget *top : QApplication::topLevelWidgets()) {
				if (top->objectName() == "textDocumentWindow" && top->windowTitle() == "Notes.txt") count++;
			}
			CHECK(count == 1);
			CHECK(ow->runMessageBox("close window \"Notes.txt\"").ok);
			QApplication::processEvents();
			CHECK(!guard || !guard->isVisible());
			ow->close();
			QApplication::processEvents();
		}
	}

	/* ask password shows a hidden-entry dialog and hashes the reply. */
	{
		StackOptions options;
		options.stackScript = "on openStack\rend openStack";
		options.firstCardScript =
			"on askIt\r"
			"  ask password \"Enter:\"\r"
			"  put it into msg\r"
			"end askIt";
		const Bytes raw = buildStack(options);
		const QString path = dir.path() + "/AskPassword.stack";
		QFile file(path);
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(reinterpret_cast<const char *>(raw.data()), qint64(raw.size()));
		file.close();
		ZacCardWindow *aw = ZacCardWindow::open(path);
		CHECK(aw != nullptr);
		if (aw) {
			bool dialogSeen = false;
			QTimer::singleShot(0, [&] {
				QWidget *modal = QApplication::activeModalWidget();
				dialogSeen = modal != nullptr;
				if (modal) {
					if (auto *edit = modal->findChild<QLineEdit *>()) edit->setText("Secret");
					if (auto *dialog = qobject_cast<QDialog *>(modal)) dialog->accept();
				}
			});
			const hypertalk::Result r = aw->sendMessage(aw->thisCard(), "askIt", {}, true);
			QApplication::processEvents();
			CHECK(r.ok);
			CHECK(dialogSeen);
			CHECK(aw->messageBox() == "1309466871");
			aw->close();
			QApplication::processEvents();
		}
	}

	/* Custom PLTE/PICT palettes: palette command opens the picture, its
	 * invisible buttons run their HyperTalk commands and window properties
	 * expose buttonCount, commands and hilitedButton. */
	{
		StackOptions options;
		options.stackScript =
			"on openStack\r"
			"end openStack\r"
			"on openPalette paletteName,paletteID\r"
			"  put \"open:\" & paletteName into msg\r"
			"end openPalette\r"
			"on closePalette paletteName,paletteID\r"
			"  put \"close:\" & paletteName into msg\r"
			"end closePalette";
		const Bytes raw = buildStack(options);
		const QString path = dir.path() + "/CustomPalette.stack";
		QFile file(path);
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(reinterpret_cast<const char *>(raw.data()), qint64(raw.size()));
		file.close();
		ZacCardWindow *pl = ZacCardWindow::open(path);
		CHECK(pl != nullptr);
		if (pl) {
			QImage paletteImage(80, 40, QImage::Format_RGB32);
			paletteImage.fill(qRgb(255, 255, 255));
			paletteImage.setPixel(12, 12, qRgb(255, 0, 0));
			const QByteArray pictBytes = encodePict(paletteImage, false);
			pl->stack().resources.set(fourCC("PICT"), 501, "MyPalette",
				Bytes(pictBytes.begin(), pictBytes.end()));
			QByteArray plte;
			putPict16(plte, 0);      /* version */
			putPict16(plte, 2054);   /* WDEF */
			putPict16(plte, 0);      /* persistent highlight */
			putPict16(plte, 0);      /* hilite mode */
			putPict16(plte, 501);    /* PICT ID */
			putPict16(plte, 0);      /* V offset */
			putPict16(plte, 0);      /* H offset */
			putPict32(plte, 0);      /* reserved */
			putPict32(plte, 0);      /* refCon */
			putPict16(plte, 2);      /* button count */
			auto addButton = [&](int top, int left, int bottom, int right,
					const char *message) {
				putPict16(plte, quint16(top));
				putPict16(plte, quint16(left));
				putPict16(plte, quint16(bottom));
				putPict16(plte, quint16(right));
				putPict16(plte, 0); /* reserved */
				const QByteArray text(message);
				plte.append(char(text.size()));
				plte.append(text);
				if ((8 + 2 + 1 + text.size()) % 2) plte.append(char(0));
			};
			addButton(10, 10, 30, 40, "  put \"one\" into msg");
			addButton(10, 40, 30, 70, "  put \"two\" into msg");
			pl->stack().resources.set(fourCC("PLTE"), 501, "MyPalette",
				Bytes(plte.begin(), plte.end()));

			CHECK(pl->runMessageBox("palette \"MyPalette\",\"20,30\"").ok);
			CHECK(pl->hasWindow("MyPalette"));
			CHECK(pl->windowVisible("MyPalette"));
			CHECK(pl->messageBox() == "open:MyPalette");
			QWidget *paletteWidget = nullptr;
			for (QWidget *top : QApplication::topLevelWidgets()) {
				if (top->objectName() == "customPaletteWindow"
						&& top->windowTitle() == "MyPalette") paletteWidget = top;
			}
			CHECK(paletteWidget != nullptr && paletteWidget->isVisible());
			if (paletteWidget) {
				CHECK(paletteWidget->size() == QSize(80, 40));
				CHECK(pl->runMessageBox("the buttonCount of window \"MyPalette\"").value == "2");
				CHECK(pl->runMessageBox("the commands of window \"MyPalette\"").value
					.find("one") != std::string::npos);
				CHECK(pl->runMessageBox("the hilitedButton of window \"MyPalette\"").value == "0");
				click(paletteWidget, QPoint(20, 20));
				CHECK(pl->messageBox() == "one");
				click(paletteWidget, QPoint(50, 20));
				CHECK(pl->messageBox() == "two");
				CHECK(pl->runMessageBox("the hilitedButton of window \"MyPalette\"").value == "2");
				CHECK(pl->runMessageBox("set the hilitedButton of window \"MyPalette\" to 1").ok);
				CHECK(pl->runMessageBox("the hilitedButton of window \"MyPalette\"").value == "1");
				CHECK(pl->runMessageBox("hide window \"MyPalette\"").ok);
				CHECK(!pl->windowVisible("MyPalette"));
				CHECK(pl->runMessageBox("show window \"MyPalette\"").ok);
				CHECK(pl->windowVisible("MyPalette"));
			}
			CHECK(pl->runMessageBox("close window \"MyPalette\"").ok);
			QApplication::processEvents();
			CHECK(pl->messageBox() == "close:MyPalette");
			CHECK(!pl->hasWindow("MyPalette"));
			CHECK(pl->runMessageBox("palette \"MyPalette\"").ok);
			CHECK(pl->hasWindow("MyPalette"));
			CHECK(pl->windowVisible("MyPalette"));
			CHECK(pl->runMessageBox("close window \"MyPalette\"").ok);
			QApplication::processEvents();
			pl->close();
			QApplication::processEvents();
		}
	}

	/* Protect Stack passwords and Private Access: the dialog sets a
	 * password, the saved stack is encrypted, and opening prompts for the
	 * password (or accepts it directly). */
	{
		StackOptions options;
		options.stackScript = "on openStack\rend openStack";
		const Bytes raw = buildStack(options);
		const QString path = dir.path() + "/Password.stack";
		QFile file(path);
		CHECK(file.open(QIODevice::WriteOnly));
		file.write(reinterpret_cast<const char *>(raw.data()), qint64(raw.size()));
		file.close();
		ZacCardWindow *sw = ZacCardWindow::open(path);
		CHECK(sw != nullptr);
		if (sw) {
			QAction *protect = nullptr;
			for (QAction *menuAction : sw->menuBar()->actions()) {
				QMenu *menu = menuAction->menu();
				if (!menu) continue;
				for (QAction *action : menu->actions()) {
					if (action->text() == QString::fromUtf8("Protect Stack…")) protect = action;
				}
			}
			CHECK(protect != nullptr);
			bool dialogSeen = false;
			QTimer::singleShot(0, [&] {
				QWidget *modal = QApplication::activeModalWidget();
				if (!modal) {
					for (QWidget *top : QApplication::topLevelWidgets()) {
						if (top->objectName() == "protectStackDialog" && top->isVisible()) modal = top;
					}
				}
				dialogSeen = modal != nullptr;
				if (modal) {
					if (auto *pw = modal->findChild<QLineEdit *>("protectPassword")) pw->setText("alpha");
					if (auto *confirm = modal->findChild<QLineEdit *>("protectConfirm")) confirm->setText("alpha");
					if (auto *priv = modal->findChild<QCheckBox *>("protectPrivate")) priv->setChecked(true);
					if (auto *dialog = qobject_cast<QDialog *>(modal)) dialog->accept();
				}
			});
			if (protect) protect->trigger();
			QApplication::processEvents();
			CHECK(dialogSeen);
			CHECK(sw->stack().hasPassword && sw->stack().privateAccess);
			const QString lockedPath = dir.path() + "/Password-locked";
			CHECK(sw->saveTo(lockedPath));
			sw->close();
			QApplication::processEvents();

			bool promptSeen = false;
			QTimer::singleShot(0, [&] {
				QWidget *modal = QApplication::activeModalWidget();
				promptSeen = modal != nullptr;
				if (modal) {
					if (auto *edit = modal->findChild<QLineEdit *>()) edit->setText("alpha");
					if (auto *dialog = qobject_cast<QDialog *>(modal)) dialog->accept();
				}
			});
			ZacCardWindow *reopened = ZacCardWindow::open(lockedPath);
			CHECK(promptSeen);
			CHECK(reopened != nullptr);
			if (reopened) {
				CHECK(reopened->stack().privateAccess && reopened->stack().hasPassword);
				reopened->close();
				QApplication::processEvents();
			}
			ZacCardWindow *direct = ZacCardWindow::open(lockedPath, true, false, "alpha");
			CHECK(direct != nullptr);
			if (direct) {
				direct->close();
				QApplication::processEvents();
			}
		}
	}

	w->close();
	QApplication::processEvents();
	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("zaccard window: all tests passed\n");
	return 0;
}
