/* End-to-end XCMD helper test, enabled when a built helper and a real stack
 * are supplied through the environment:
 *
 *   ZACCARD_XCMD_HELPER=.../zacos9-zaccard-xcmd
 *   ZACCARD_XCMD_TEST_STACK=/path/to/Home
 *   ZACCARD_XCMD_VOLUME_ROOT=/path/to/mounted/volume
 *   ZACCARD_XCMD_VOLUME_NAME=Pyramids
 *
 * Opens the stack, runs ColorizeHC through Host::external and checks that the
 * helper's colour overlay reached the rendered card. */

#include "cardview.h"
#include "zaccardwindow.h"

#include <QApplication>
#include <QImage>
#include <QSet>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace zaccard;

static int failures = 0;
#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++; \
		} \
	} while (0)

int main(int argc, char **argv) {
	QApplication app(argc, argv);
	const char *stackPath = std::getenv("ZACCARD_XCMD_TEST_STACK");
	const char *helperPath = std::getenv("ZACCARD_XCMD_HELPER");
	if (!stackPath || !*stackPath || !helperPath || !*helperPath) {
		printf("xcmd host: skipped (set ZACCARD_XCMD_HELPER and ZACCARD_XCMD_TEST_STACK)\n");
		return 0;
	}
	ZacCardWindow::scriptsEnabled = false;
	ZacCardWindow *w = ZacCardWindow::open(QString::fromLocal8Bit(stackPath));
	CHECK(w != nullptr);
	if (!w) return 1;

	std::string value, error;
	const bool handled = w->external("ColorizeHC", { "Add", "Pyramids:Egypt data:World Map", "0,0" },
		false, value, error);
	CHECK(handled);
	CHECK(error.empty());
	if (!error.empty()) fprintf(stderr, "error: %s\n", error.c_str());
	const QImage rendered = w->renderer().render(w->currentCard(), w->renderState());
	QSet<QRgb> colors;
	for (int y = 0; y < rendered.height(); y++) {
		const QRgb *line = reinterpret_cast<const QRgb *>(rendered.constScanLine(y));
		for (int x = 0; x < rendered.width(); x++) colors.insert(line[x] & 0xFFFFFF);
	}
	CHECK(colors.size() > 50);
	CHECK(colors.contains(0x000000));
	CHECK(colors.contains(0xFFFFFF));
	/* The World Map PICT fills the 512x384 card with many colours, not just
	 * the black-and-white card underneath. */
	CHECK(colors.size() > 100);

	value.clear();
	error.clear();
	CHECK(w->external("ColorizeHC", { "Erase" }, false, value, error));
	CHECK(error.empty());
	if (!error.empty()) fprintf(stderr, "erase error: %s\n", error.c_str());
	const QImage erased = w->renderer().render(w->currentCard(), w->renderState());
	QSet<QRgb> erasedColors;
	for (int y = 0; y < erased.height(); y++) {
		const QRgb *line = reinterpret_cast<const QRgb *>(erased.constScanLine(y));
		for (int x = 0; x < erased.width(); x++) erasedColors.insert(line[x] & 0xFFFFFF);
	}
	CHECK(erasedColors.size() <= 2);

	/* Direct-drawing XCMDs still land on the helper screen even while a
	 * CopyBits patch is installed. */
	value.clear();
	error.clear();
	CHECK(w->external("DrawPictRes", { "", "ANormal", "475", "345" }, false, value, error));
	CHECK(error.empty());
	if (!error.empty()) fprintf(stderr, "DrawPictRes error: %s\n", error.c_str());
	const QImage drawn = w->renderer().render(w->currentCard(), w->renderState());
	CHECK(drawn != erased);

	/* QuickTime movie external: open a real Cinepak movie, show its XCMD
	 * window, set a window property, play it and check that decoded frames
	 * reach the colour overlay. */
	if (w->hasExternal("movie", false)) {
		value.clear();
		error.clear();
		CHECK(w->external("movie", { "Pyramids:Egypt data:Egypt:V001", "borderless",
			"0,0", "invisible", "nonfloating" }, false, value, error));
		CHECK(error.empty());
		if (!error.empty()) fprintf(stderr, "movie error: %s\n", error.c_str());
		CHECK(w->hasWindow("V001"));
		CHECK(!w->windowVisible("V001"));
		std::string propError;
		CHECK(w->setWindowProperty("V001", "controllerVisible", "true", propError));
		CHECK(propError.empty());
		if (!propError.empty()) fprintf(stderr, "prop error: %s\n", propError.c_str());
		w->showWindow("V001");
		CHECK(w->windowVisible("V001"));
		value.clear();
		error.clear();
		CHECK(w->sendWindowMessage("V001", "Play", value, error));
		CHECK(error.empty());
		if (!error.empty()) fprintf(stderr, "play error: %s\n", error.c_str());
		/* Let the 33 ms helper poll timer advance the movie past its black
		 * opening second and decode real frames. */
		for (int i = 0; i < 80; i++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
			QApplication::processEvents(QEventLoop::AllEvents, 5);
		}
		const QImage movieFrame = w->renderer().render(w->currentCard(), w->renderState());
		QSet<QRgb> movieColors;
		for (int y = 0; y < std::min(180, movieFrame.height()); y++) {
			const QRgb *line = reinterpret_cast<const QRgb *>(movieFrame.constScanLine(y));
			for (int x = 0; x < std::min(240, movieFrame.width()); x++) {
				movieColors.insert(line[x] & 0xFFFFFF);
			}
		}
		CHECK(movieColors.size() > 8);
		w->closeWindow("V001");
		CHECK(!w->hasWindow("V001"));
		CHECK(w->windowVisible("V001") == false);
	}

	/* MacroMind Player/PlayMovie: the Opening VideoWorks/Director movie lives
	 * in Pyramids' resource fork and runs through the helper's Segment
	 * Loader/Resource Manager/UnpackBits path. */
	if (w->hasExternal("PlayMovie", false)) {
		value.clear();
		error.clear();
		CHECK(w->external("PlayMovie", { "Pyramids:Egypt data:Opening" }, false, value, error));
		CHECK(error.empty());
		if (!error.empty()) fprintf(stderr, "PlayMovie error: %s\n", error.c_str());
		CHECK(value.empty());
	}

	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("xcmd host: all tests passed (%d colors)\n", int(colors.size()));
	return 0;
}
