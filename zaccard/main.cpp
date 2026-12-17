/*
 * ZacCard: HyperCard stacks on ZacOS 9. Opens the stacks given on the
 * command line (Sniffer passes them on a double-click), or asks for one.
 *
 *   zacos9-zaccard [--no-scripts] STACK...
 *   zacos9-zaccard --info STACK               what the stack holds, as text
 *   zacos9-zaccard --render OUT.png [--card N] STACK
 */

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <cstdio>

#include "cardrenderer.h"
#include "macfile.h"
#include "stack.h"
#include "xcmd.h"
#include "zaccardwindow.h"

using namespace zaccard;

/* The Mouse panel's double-click time, from the same setting the Finder
 * reads; Mac OS's default is 533 ms. */
static int doubleClickMs() {
	QFile file(QDir::homePath() + "/.config/zacos9/desktop.conf");
	if (file.open(QIODevice::ReadOnly)) {
		const QByteArray key = "double-click=";
		for (const QByteArray &line : file.readAll().split('\n')) {
			if (line.startsWith(key)) {
				bool ok = false;
				const int ms = line.mid(key.size()).trimmed().toInt(&ok);
				if (ok && ms >= 150 && ms <= 2000) {
					return ms;
				}
			}
		}
	}
	return 533;
}

static int printInfo(const QString &path) {
	MacFile info;
	std::string error;
	auto stack = openStackFile(QFile::encodeName(path).toStdString(), info, error);
	if (!stack) {
		fprintf(stderr, "%s: %s\n", qPrintable(path), error.c_str());
		return 1;
	}
	printf("format: %d (HyperCard %s), from its %s\n", stack->formatVersion, stack->isV2() ? "2.x" : "1.x",
		info.container.c_str());
	printf("created: %s\nmodified: %s\n", versionString(stack->createdVersion).c_str(),
		versionString(stack->modifiedVersion).c_str());
	printf("size: %dx%d\ncards: %zu\nbackgrounds: %zu\nresources: %zu\n", stack->width, stack->height,
		stack->cards.size(), stack->backgrounds.size(), stack->resources.all().size());
	const auto externals = externalResources(*stack);
	if (!externals.empty()) {
		printf("externals: %zu", externals.size());
		for (const ExternalResource &external : externals) {
			const std::string name = external.name.empty()
				? "id " + std::to_string(external.id) : macRomanToUtf8(external.name);
			printf(" %s:%s", externalKind(external).c_str(), name.c_str());
		}
		printf("\n");
	}
	for (size_t i = 0; i < stack->cards.size(); i++) {
		const Card &c = stack->cards[i];
		printf("card %zu: id %d, bkgnd %d, %zu parts, name \"%s\"\n", i + 1, c.id, c.backgroundId,
			c.parts.size(), macRomanToUtf8(c.name).c_str());
	}
	for (const std::string &w : stack->warnings) {
		printf("warning: %s\n", w.c_str());
	}
	return 0;
}

static int render(const QString &path, const QString &out, int cardNumber) {
	MacFile info;
	std::string error;
	auto stack = openStackFile(QFile::encodeName(path).toStdString(), info, error);
	if (!stack) {
		fprintf(stderr, "%s: %s\n", qPrintable(path), error.c_str());
		return 1;
	}
	if (cardNumber < 1 || cardNumber > int(stack->cards.size())) {
		fprintf(stderr, "%s: there is no card %d\n", qPrintable(path), cardNumber);
		return 1;
	}
	CardRenderer renderer(*stack);
	const QImage image = renderer.render(cardNumber - 1, RenderState());
	for (const std::string &e : renderer.pictureErrors()) {
		fprintf(stderr, "warning: %s\n", e.c_str());
	}
	if (!image.convertToFormat(QImage::Format_Mono).save(out, "PNG")) {
		fprintf(stderr, "%s: couldn't be written\n", qPrintable(out));
		return 1;
	}
	return 0;
}

int main(int argc, char **argv) {
	qputenv("QT_WAYLAND_DISABLE_WINDOWDECORATION", "1");
	QApplication app(argc, argv);
	QApplication::setApplicationName("ZacCard");
	QApplication::setDoubleClickInterval(doubleClickMs());
	QGuiApplication::setDesktopFileName("zaccard");
	QApplication::setWindowIcon(QIcon::fromTheme("zacos9-zaccard"));

	QCommandLineParser parser;
	parser.setApplicationDescription("Opens HyperCard stacks, read-only.");
	parser.addHelpOption();
	QCommandLineOption noScripts("no-scripts", "Open stacks without running their scripts.");
	QCommandLineOption infoOption("info", "Describe the stack and exit.");
	QCommandLineOption renderOption("render", "Draw a card into a PNG file and exit.", "file");
	QCommandLineOption cardOption("card", "The card to draw (1 is the first).", "number", "1");
	parser.addOptions({ noScripts, infoOption, renderOption, cardOption });
	parser.addPositionalArgument("stack", "HyperCard stacks to open.", "[stack...]");
	parser.process(app);
	const QStringList stacks = parser.positionalArguments();

	if (parser.isSet(infoOption) || parser.isSet(renderOption)) {
		if (stacks.size() != 1) {
			parser.showHelp(2);
		}
		if (parser.isSet(infoOption)) {
			return printInfo(stacks[0]);
		}
		return render(stacks[0], parser.value(renderOption), parser.value(cardOption).toInt());
	}

	ZacCardWindow::scriptsEnabled = !parser.isSet(noScripts);
	/* HyperCard loads its Home stack behind the stack being opened;
	 * when both are named on the command line, keep Home as the
	 * script/resource library and open it first so the other stack's
	 * openStack/openCard handlers can call Home's handlers. */
	auto isLibraryHome = [&](const QString &path) {
		return stacks.size() > 1
			&& QFileInfo(path).fileName().compare("Home", Qt::CaseInsensitive) == 0;
	};
	for (int pass = 0; pass < 2; pass++) {
		for (const QString &path : stacks) {
			if (isLibraryHome(path) == (pass == 0)) {
				ZacCardWindow::open(path, !isLibraryHome(path));
			}
		}
	}
	if (stacks.isEmpty()) {
		ZacCardWindow::createBlank();
	}
	if (!ZacCardWindow::active()) {
		return 0;
	}
	return app.exec();
}
