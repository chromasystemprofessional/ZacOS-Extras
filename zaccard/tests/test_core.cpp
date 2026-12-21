/* The stack reader against synthetic stacks built byte by byte here:
 * headers, card order, card/background relationships, text, styles,
 * WOBA pictures, Macintosh containers, and damaged files. */

#include "bytes.h"
#include "macfile.h"
#include "hfsvolume.h"
#include "resources.h"
#include "snd.h"
#include "stack.h"
#include "stackwriter.h"
#include "stackbuilder.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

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

static std::unique_ptr<Stack> parse(const Bytes &b, std::string &error) {
	return parseStack(std::make_shared<const Bytes>(b), error);
}

/* ---- tests ---- */

static void testReader() {
	const Bytes b = { 0x12, 0x34, 0xFF, 0xFE, 'a', 'b', 0, 'c' };
	Reader r(b);
	CHECK(r.u16(0) == 0x1234);
	CHECK(r.s16(2) == -2);
	CHECK(r.u32(0) == 0x1234FFFEu);
	CHECK(r.ok());
	CHECK(r.u32(6) == 0);
	CHECK(!r.ok());
	size_t next = 0;
	Reader r2(b);
	CHECK(r2.cString(4, &next) == "ab" && next == 7);
	CHECK(r2.cString(7, &next) == "c" && next == 8);
	CHECK(r2.sub(6, 100).size() == 2);
	CHECK(fourCC("STAK") == 0x5354414Bu);
	CHECK(macRomanToUtf8("caf\x8E") == "caf\xC3\xA9");
	CHECK(utf8ToMacRoman("caf\xC3\xA9") == "caf\x8E");
	CHECK(versionString(0x02418000) == "2.4.1");
	CHECK(versionString(0x02206044) == "2.2b44");
	CHECK(versionString(0) == "");
}

static void testStack() {
	std::string error;
	auto s = parse(buildStack(), error);
	CHECK(s != nullptr);
	if (!s) {
		fprintf(stderr, "  %s\n", error.c_str());
		return;
	}
	for (const std::string &w : s->warnings) fprintf(stderr, "  warning: %s\n", w.c_str());
	CHECK(s->warnings.empty());
	CHECK(s->formatVersion == 10 && s->isV2());
	CHECK(s->width == 512 && s->height == 342);
	CHECK(versionString(s->createdVersion) == "2.4.1");
	CHECK(s->script.find("on openStack") == 0);
	CHECK(s->patterns[0][0] == 0xAA && s->patterns[0][1] == 0x55);
	CHECK(s->tailString == "That's all fol");
	CHECK(s->cards.size() == 2);
	CHECK(s->backgrounds.size() == 1);
	CHECK(s->fonts.at(3) == "Geneva" && s->fonts.at(22) == "Courier");
	CHECK(s->styles.at(1).style == StyleBold && s->styles.at(1).fontId == -1);
	CHECK(s->styles.at(2).fontId == 22 && s->styles.at(2).size == 18);

	const Card &one = s->cards[0], &two = s->cards[1];
	CHECK(one.id == 1000 && two.id == 1001);
	CHECK(!one.marked && two.marked);
	CHECK(one.name == "One");
	CHECK(one.script.find("answer \"Hello from ZacCard!\"") != std::string::npos);
	CHECK(one.backgroundId == 500 && two.backgroundId == 500);
	CHECK(one.showPict && !two.showPict);
	CHECK(s->cardIndexById(1001) == 1);

	const Background *bg = s->background(500);
	CHECK(bg && bg->name == "Main" && bg->parts.size() == 2);
	if (bg && bg->parts.size() == 2) {
		const Part &title = bg->parts[0], &next = bg->parts[1];
		CHECK(!title.isButton && title.lockText && title.style == PartStyle::Rectangle);
		CHECK(title.rect == (Rect{ 50, 20, 100, 300 }));
		CHECK(next.isButton && next.name == "Next" && next.style == PartStyle::RoundRect);
		CHECK(next.showName && next.autoHilite && !next.hilite);
		CHECK(next.script == "on mouseUp\r  go next\rend mouseUp");
		CHECK(next.fontId == 3 && next.textSize == 12 && next.lineHeight == 16);
		/* the background field's text is per card */
		const PartContent *t1 = partText(*s, one, title, true);
		const PartContent *t2 = partText(*s, two, title, true);
		CHECK(t1 && t1->text == "First card");
		CHECK(t2 && t2->text == "Second");
	}
	CHECK(one.parts.size() == 1 && one.parts[0].name == "Hello" && one.parts[0].showName);
	CHECK(two.parts.size() == 1 && two.parts[0].style == PartStyle::Scrolling);
	if (!two.parts.empty()) {
		const PartContent *styled = partText(*s, two, two.parts[0], false);
		CHECK(styled && styled->text == "plain bold");
		CHECK(styled && styled->runs.size() == 2 && styled->runs[1].offset == 6 && styled->runs[1].styleId == 1);
	}

	MaskedBitmap pict;
	CHECK(s->bitmap(3000, pict, error));
	CHECK(pict.width == 512 && pict.height == 342);
	auto px = [&](int x, int y) { return pict.image[size_t(y) * 512 + size_t(x)]; };
	CHECK(px(32, 10) && px(63, 10) && !px(31, 10) && !px(64, 10));
	CHECK(!px(40, 11) && !px(40, 18));
	CHECK(px(32, 19) && px(35, 19) && !px(36, 19) && px(40, 19));
	CHECK(!pict.mask[size_t(15) * 512 + 40]);
	CHECK(!s->bitmap(4242, pict, error));
}

static void testEditing() {
	std::string error;
	auto s = parse(buildStack(), error);
	if (!s) return;
	Card &one = s->cards[0];
	Background *bg = s->background(500);
	setPartText(*s, one, bg->parts[0], true, "Changed");
	CHECK(partText(*s, one, bg->parts[0], true)->text == "Changed");
	CHECK(partText(*s, s->cards[1], bg->parts[0], true)->text == "Second");
	bg->parts[1].sharedHilite = false;
	setPartHilite(one, bg->parts[1], true, true);
	CHECK(partHilite(one, bg->parts[1], true));
	CHECK(!partHilite(s->cards[1], bg->parts[1], true));
}

static void testWoba() {
	std::vector<uint8_t> rows;
	/* dh = 1: each bit is XORed with the one to its left: 1000 0000 → 1111 1111 */
	CHECK(decodeWobaLayer(Reader(Bytes{ 0x8C, 0x10, 0x80 }), 1, 1, rows) && rows[0] == 0xFF);
	/* dv = 1: each row XORs the row above */
	CHECK(decodeWobaLayer(Reader(Bytes{ 0x8A, 0x10, 0xF0, 0x10, 0x0F }), 1, 2, rows));
	CHECK(rows[0] == 0xF0 && rows[1] == 0xFF);
	/* repeat a black row three times, then a repeated byte */
	CHECK(decodeWobaLayer(Reader(Bytes{ 0xA3, 0x82, 0x83, 0x3C }), 2, 4, rows));
	CHECK(rows[0] == 0xFF && rows[5] == 0xFF && rows[6] == 0x3C && rows[7] == 0x3C);
	/* zeros then data in one opcode: z=1, d=1 */
	CHECK(decodeWobaLayer(Reader(Bytes{ 0x11, 0xAB }), 2, 1, rows) && rows[0] == 0 && rows[1] == 0xAB);
	/* 0x84 uses the pattern rows: AA55... by default */
	CHECK(decodeWobaLayer(Reader(Bytes{ 0x84, 0x84 }), 1, 2, rows) && rows[0] == 0xAA && rows[1] == 0x55);
	/* copy the previous row; 16 zero bytes; 8 data bytes */
	CHECK(decodeWobaLayer(Reader(Bytes{ 0x10, 0x81, 0x85 }), 1, 2, rows) && rows[1] == 0x81);
	Bytes c1 = { 0xE1, 0xC1, 1, 2, 3, 4, 5, 6, 7, 8 };
	CHECK(decodeWobaLayer(Reader(c1), 24, 1, rows) && rows[15] == 0 && rows[16] == 1 && rows[23] == 8);
	/* truncated data and runaway lengths stay inside the buffer */
	CHECK(!decodeWobaLayer(Reader(Bytes{ 0x80, 1 }), 4, 3, rows));
	CHECK(decodeWobaLayer(Reader(Bytes{ 0xBF, 0x7F, 1, 2, 3, 4, 5, 6, 7 }), 2, 1, rows) || true);
	CHECK(rows.size() == 2);
}

static Bytes buildResourceFork() {
	/* one ICON (id 128, "Box"): a square outline from (4,4) to (27,27) */
	Bytes icon(128, 0);
	for (int y = 4; y <= 27; y++) {
		for (int x = 4; x <= 27; x++) {
			if (y == 4 || y == 27 || x == 4 || x == 27) icon[size_t(y * 4 + x / 8)] |= uint8_t(0x80 >> (x % 8));
		}
	}
	W data;
	data.u32(uint32_t(icon.size()));
	data.raw(icon);
	W map;
	map.pad(16 + 4 + 2 + 2);
	map.u16(28);        /* type list */
	map.u16(28 + 2 + 8 + 12); /* name list */
	map.u16(0);         /* one type */
	map.u32(fourCC("ICON")); map.u16(0); map.u16(2 + 8);
	map.u16(128); map.u16(0); map.u8(0); map.u8(0); map.u16(0); map.u32(0);
	map.u8(3); map.b.push_back('B'); map.b.push_back('o'); map.b.push_back('x');
	W fork;
	fork.u32(256);
	fork.u32(uint32_t(256 + data.size()));
	fork.u32(uint32_t(data.size()));
	fork.u32(uint32_t(map.size()));
	fork.pad(256 - 16);
	fork.raw(data.b);
	fork.raw(map.b);
	return fork.b;
}

static void testResources() {
	ResourceFork fork;
	std::string error;
	CHECK(fork.parse(buildResourceFork(), error));
	const Resource *icon = fork.find(fourCC("ICON"), 128);
	CHECK(icon && icon->name == "Box" && icon->data.size() == 128);
	CHECK(fork.findNamed(fourCC("ICON"), "box") == icon);
	CHECK(!fork.find(fourCC("ICON"), 129));
	Bitmap image, mask;
	CHECK(icon && decodeIcon(icon->data, image, mask));
	CHECK(image.at(4, 4) && !image.at(10, 10));
	CHECK(mask.at(10, 10) && mask.at(4, 4) && !mask.at(1, 1)); /* inside the outline is opaque */
	ResourceFork bad;
	CHECK(!bad.parse(Bytes(10, 0), error));
	Bytes truncated = buildResourceFork();
	truncated.resize(truncated.size() - 20);
	CHECK(!bad.parse(truncated, error));
	/* A fork with the four-byte "\x01src" marker inserted after every
	 * 64K of the original stream still yields intact resources. */
	{
		Bytes big(70000);
		for (size_t i = 0; i < big.size(); i++) big[i] = uint8_t(i * 7 + 3);
		W data;
		data.u32(uint32_t(big.size()));
		data.raw(big);
		W map;
		map.pad(16 + 4 + 2 + 2);
		map.u16(28);
		map.u16(28 + 2 + 8 + 12);
		map.u16(0);
		map.u32(fourCC("DATA")); map.u16(0); map.u16(2 + 8);
		map.u16(77); map.u16(0xFFFF); map.u8(0); map.u8(0); map.u16(0); map.u32(0);
		W fork;
		fork.u32(256);
		fork.u32(uint32_t(256 + data.size()));
		fork.u32(uint32_t(data.size()));
		fork.u32(uint32_t(map.size()));
		fork.pad(256 - 16);
		fork.raw(data.b);
		fork.raw(map.b);
		Bytes damaged(fork.b.begin(), fork.b.begin() + 0x10000);
		const char marker[] = { '\x01', 's', 'r', 'c' };
		damaged.insert(damaged.end(), marker, marker + 4);
		damaged.insert(damaged.end(), fork.b.begin() + 0x10000, fork.b.end());
		ResourceFork marked;
		CHECK(marked.parse(damaged, error));
		const Resource *res = marked.find(fourCC("DATA"), 77);
		CHECK(res && res->data == big);
	}

	/* A shifted map (eight extra data bytes without updated header
	 * lengths) is recovered by its header copy. */
	{
		const Bytes base = buildResourceFork();
		const size_t declaredMap = 256 + 132;
		Bytes map(base.begin() + ptrdiff_t(declaredMap), base.end());
		for (size_t i = 0; i < 16; i++) map[i] = base[i];
		W data;
		data.raw(Bytes(base.begin() + 256, base.begin() + ptrdiff_t(declaredMap)));
		for (char c : std::string("2.4.1")) data.u8(uint8_t(c));
		data.u8('\r'); data.u8('\n');
		Bytes shifted;
		for (size_t i = 0; i < 16; i++) shifted.push_back(base[i]);
		shifted.resize(256, 0);
		shifted.insert(shifted.end(), data.b.begin(), data.b.end());
		shifted.insert(shifted.end(), map.begin(), map.end());
		ResourceFork recovered;
		CHECK(recovered.parse(shifted, error));
		const Resource *again = recovered.find(fourCC("ICON"), 128);
		CHECK(again && again->name == "Box" && again->data.size() == 128);
	}
}

static uint16_t crc16(const uint8_t *data, size_t length) {
	uint16_t crc = 0;
	for (size_t i = 0; i < length; i++) {
		crc ^= uint16_t(data[i] << 8);
		for (int bit = 0; bit < 8; bit++) crc = (crc & 0x8000) ? uint16_t((crc << 1) ^ 0x1021) : uint16_t(crc << 1);
	}
	return crc;
}

static void testInsertedMarkers() {
	/* Classic Mac transfer markers can be injected into data forks too;
	 * cleanInsertedMarkers restores the original stream. */
	Bytes clean(0x10010);
	for (size_t i = 0; i < clean.size(); i++) clean[i] = uint8_t(i * 13 + 7);
	Bytes marked = clean;
	const char marker[] = { '\x01', 's', 'r', 'c' };
	marked.insert(marked.begin() + 0x10000, marker, marker + 4);
	CHECK(cleanInsertedMarkers(marked));
	CHECK(marked == clean);
	CHECK(!cleanInsertedMarkers(clean));

	/* A stack data fork with a marker inside its copied bytes opens as if
	 * the marker had never been there. */
	StackOptions options;
	options.stackScript = std::string(70000, 'a');
	const Bytes stack = buildStack(options);
	CHECK(stack.size() > 0x10004);
	Bytes damaged(stack.begin(), stack.begin() + 0x10000);
	damaged.insert(damaged.end(), marker, marker + 4);
	damaged.insert(damaged.end(), stack.begin() + 0x10000, stack.end());
	char dir[] = "/tmp/zaccard-marker-XXXXXX";
	if (!mkdtemp(dir)) return;
	const std::string path = std::string(dir) + "/Big Stack";
	FILE *f = fopen(path.c_str(), "wb");
	CHECK(f != nullptr);
	if (f) {
		fwrite(damaged.data(), 1, damaged.size(), f);
		fclose(f);
	}
	MacFile info;
	std::string error;
	auto opened = openStackFile(path, info, error);
	CHECK(opened != nullptr);
	if (opened) {
		CHECK(opened->warnings.empty());
		CHECK(opened->script.size() == 70000);
	}
	unlink(path.c_str());
	rmdir(dir);
}

static void testStalePartSize() {
	/* Power Tools' Menu Maker background has one part whose stored length
	 * is four bytes short; recovery resyncs the next part and appends the
	 * clipped script bytes so the part and its contents stay intact. */
	StackOptions options;
	PartSpec extra;
	extra.button = false;
	extra.id = 8;
	extra.style = 0;
	extra.name = "Extra";
	options.extraBackgroundParts.push_back(extra);
	Bytes bytes = buildStack(options);
	size_t typeAt = bytes.size();
	for (size_t i = 0; i + 4 <= bytes.size(); i++) {
		if (memcmp(bytes.data() + i, "BKGD", 4) == 0) { typeAt = i; break; }
	}
	CHECK(typeAt != bytes.size());
	if (typeAt == bytes.size()) return;
	const size_t part1 = typeAt - 4 + 0x32;
	const uint16_t size1 = uint16_t((bytes[part1] << 8) | bytes[part1 + 1]);
	const size_t part2 = part1 + size1;
	const uint16_t original = uint16_t((bytes[part2] << 8) | bytes[part2 + 1]);
	CHECK(original > 4);
	const uint16_t shortened = uint16_t(original - 4);
	bytes[part2] = uint8_t(shortened >> 8);
	bytes[part2 + 1] = uint8_t(shortened);
	std::string error;
	auto stack = parse(bytes, error);
	CHECK(stack != nullptr);
	if (!stack) {
		fprintf(stderr, "  %s\n", error.c_str());
		return;
	}
	for (const std::string &w : stack->warnings) fprintf(stderr, "  warning: %s\n", w.c_str());
	CHECK(stack->warnings.empty());
	const Background *bg = stack->background(500);
	CHECK(bg && bg->parts.size() == 3);
	if (bg && bg->parts.size() == 3) {
		CHECK(bg->parts[1].id == 2);
		CHECK(bg->parts[1].script == "on mouseUp\r  go next\rend mouseUp");
		CHECK(bg->parts[2].id == 8 && bg->parts[2].name == "Extra");
	}
	CHECK(stack->cards.size() == 2);
	if (bg && bg->parts.size() == 3 && stack->cards.size() == 2) {
		const PartContent *one = partText(*stack, stack->cards[0], bg->parts[0], true);
		const PartContent *two = partText(*stack, stack->cards[1], bg->parts[0], true);
		CHECK(one && one->text == "First card");
		CHECK(two && two->text == "Second");
	}
}

static void testContainers() {
	const Bytes stack = buildStack();
	const Bytes rsrc = buildResourceFork();
	/* MacBinary II */
	W mb;
	mb.pad(128);
	const std::string name = "My Stack";
	mb.b[1] = uint8_t(name.size());
	memcpy(&mb.b[2], name.data(), name.size());
	mb.put32(65, fourCC("STAK"));
	mb.put32(69, fourCC("WILD"));
	mb.put32(83, uint32_t(stack.size()));
	mb.put32(87, uint32_t(rsrc.size()));
	mb.b[122] = 129;
	mb.b[123] = 129;
	mb.put16(124, crc16(mb.b.data(), 124));
	mb.raw(stack);
	mb.alignTo(128);
	mb.raw(rsrc);
	mb.alignTo(128);
	MacFile out;
	std::string error;
	CHECK(unwrapMacFile(mb.b, out, error));
	CHECK(out.container == "MacBinary" && out.type == fourCC("STAK") && out.creator == fourCC("WILD"));
	CHECK(out.dataFork == stack && out.resourceFork == rsrc);

	/* AppleSingle */
	W as;
	as.u32(0x00051600); as.u32(0x00020000); as.pad(16); as.u16(3);
	const uint32_t base = 26 + 3 * 12;
	as.u32(9); as.u32(base); as.u32(32);
	as.u32(1); as.u32(base + 32); as.u32(uint32_t(stack.size()));
	as.u32(2); as.u32(base + 32 + uint32_t(stack.size())); as.u32(uint32_t(rsrc.size()));
	as.u32(fourCC("STAK")); as.u32(fourCC("WILD")); as.pad(24);
	as.raw(stack);
	as.raw(rsrc);
	MacFile single;
	CHECK(unwrapMacFile(as.b, single, error));
	CHECK(single.container == "AppleSingle" && single.dataFork == stack && single.resourceFork == rsrc);
	CHECK(single.type == fourCC("STAK"));

	/* a raw data fork is left alone */
	MacFile raw;
	CHECK(unwrapMacFile(stack, raw, error) && raw.container == "data fork" && raw.dataFork == stack);

	/* AppleDouble beside a raw stack, as Netatalk and macOS copies leave it */
	char dir[] = "/tmp/zaccard-test-XXXXXX";
	if (mkdtemp(dir)) {
		const std::string path = std::string(dir) + "/Test Stack";
		const std::string sidecar = std::string(dir) + "/._Test Stack";
		FILE *f = fopen(path.c_str(), "wb");
		fwrite(stack.data(), 1, stack.size(), f);
		fclose(f);
		W ad;
		ad.u32(0x00051607); ad.u32(0x00020000); ad.pad(16); ad.u16(1);
		ad.u32(2); ad.u32(26 + 12); ad.u32(uint32_t(rsrc.size()));
		ad.raw(rsrc);
		f = fopen(sidecar.c_str(), "wb");
		fwrite(ad.b.data(), 1, ad.size(), f);
		fclose(f);
		MacFile info;
		auto s = openStackFile(path, info, error);
		CHECK(s != nullptr);
		CHECK(s && s->resources.find(fourCC("ICON"), 128) != nullptr);
		CHECK(info.resourceForkSource == sidecar);
		/* the originals are untouched */
		Bytes again;
		CHECK(readFileLimited(path, kMaxStackFileSize, again, error) && again == stack);
		unlink(path.c_str());
		unlink(sidecar.c_str());
		MacFile missing;
		CHECK(!openStackFile(path, missing, error));
		rmdir(dir);
	}
}

static void testRsrcFolder() {
	/* SheepShaver's shared folders keep the fork in .rsrc/<name>; the
	 * extractor built from the same layout writes it there too. */
	const Bytes stack = buildStack();
	const Bytes rsrc = buildResourceFork();
	char dir[] = "/tmp/zaccard-rsrc-XXXXXX";
	if (!mkdtemp(dir)) {
		return;
	}
	const std::string dataPath = std::string(dir) + "/Test Stack";
	const std::string rsrcDir = std::string(dir) + "/.rsrc";
	const std::string rsrcPath = rsrcDir + "/Test Stack";
	CHECK(mkdir(rsrcDir.c_str(), 0700) == 0);
	FILE *f = fopen(dataPath.c_str(), "wb");
	CHECK(f != nullptr);
	if (f) {
		fwrite(stack.data(), 1, stack.size(), f);
		fclose(f);
	}
	f = fopen(rsrcPath.c_str(), "wb");
	CHECK(f != nullptr);
	if (f) {
		fwrite(rsrc.data(), 1, rsrc.size(), f);
		fclose(f);
	}
	MacFile info;
	std::string error;
	auto s = openStackFile(dataPath, info, error);
	CHECK(s != nullptr);
	CHECK(s && s->resources.find(fourCC("ICON"), 128) != nullptr);
	CHECK(info.resourceForkSource == rsrcPath);
	unlink(dataPath.c_str());
	unlink(rsrcPath.c_str());
	rmdir(rsrcDir.c_str());
	rmdir(dir);
}

static void testDamage() {
	std::string error;
	/* not a stack */
	CHECK(!parse(Bytes(4096, 0), error));
	CHECK(!looksLikeStack(Bytes(100, 0)));
	CHECK(!parse(Bytes(), error));
	/* Private Access needs a password and is never guessed at. */
	CHECK(!parse(buildStack({ true }), error) && error.find("Private Access") != std::string::npos);
	{
		auto stack = parseStack(std::make_shared<const Bytes>(buildStack()), error);
		CHECK(stack != nullptr);
		if (stack) {
			setStackPassword(*stack, "Secret", true);
			CHECK(stack->hasPassword && stack->privateAccess);
			const Bytes locked = writeStack(*stack, error);
			CHECK(!locked.empty());
			CHECK(stackNeedsPassword(locked));
			auto noPassword = parseStack(std::make_shared<const Bytes>(locked), error);
			CHECK(!noPassword && error.find("password") != std::string::npos);
			const std::string wrong = "wrong";
			auto badPassword = parseStack(std::make_shared<const Bytes>(locked), error, &wrong);
			CHECK(!badPassword && error.find("password") != std::string::npos);
			const std::string right = "secret"; /* passwords ignore case */
			auto opened = parseStack(std::make_shared<const Bytes>(locked), error, &right);
			CHECK(opened != nullptr && opened->privateAccess && opened->hasPassword);
			if (opened) {
				CHECK(opened->cards.size() == stack->cards.size());
				CHECK(opened->cards[0].name == stack->cards[0].name);
			}
			setStackPassword(*stack, "Secret", false);
			const Bytes passwordOnly = writeStack(*stack, error);
			CHECK(stackNeedsPassword(passwordOnly));
			auto noPassword2 = parseStack(std::make_shared<const Bytes>(passwordOnly), error);
			CHECK(!noPassword2 && error.find("password") != std::string::npos);
			auto opened2 = parseStack(std::make_shared<const Bytes>(passwordOnly), error, &right);
			CHECK(opened2 != nullptr && opened2->hasPassword && !opened2->privateAccess);
			setStackPassword(*stack, "", false);
			const Bytes open = writeStack(*stack, error);
			CHECK(!stackNeedsPassword(open));
			CHECK(parseStack(std::make_shared<const Bytes>(open), error) != nullptr);
		}
	}

	/* every truncation either fails cleanly or yields a usable stack */
	const Bytes good = buildStack();
	int opened = 0;
	for (size_t length = 0; length < good.size(); length += 13) {
		Bytes cut(good.begin(), good.begin() + long(length));
		auto s = parse(cut, error);
		if (s) {
			opened++;
			CHECK(!s->cards.empty());
			for (const Card &c : s->cards) CHECK(s->background(c.backgroundId) != nullptr);
		}
	}
	CHECK(opened > 0);

	/* random corruption never crashes, never yields a card without a background */
	uint32_t seed = 12345;
	auto rnd = [&] { seed = seed * 1103515245 + 12345; return seed >> 8; };
	for (int round = 0; round < 400; round++) {
		Bytes bad = good;
		const int flips = 1 + int(rnd() % 8);
		for (int i = 0; i < flips; i++) {
			bad[0x600 + rnd() % (bad.size() - 0x600)] = uint8_t(rnd());
		}
		auto s = parse(bad, error);
		if (s) {
			for (const Card &c : s->cards) {
				CHECK(s->background(c.backgroundId) != nullptr);
				MaskedBitmap m;
				if (c.bitmapId) s->bitmap(c.bitmapId, m, error);
			}
		}
	}

	/* recoverable damage is reported, not hidden */
	StackOptions noList;
	noList.includeList = false;
	auto s = parse(buildStack(noList), error);
	CHECK(s && s->cards.size() == 2 && !s->warnings.empty());
	StackOptions dup;
	dup.duplicateCard = true;
	s = parse(buildStack(dup), error);
	CHECK(s && s->cards.size() == 2);
	bool reported = false;
	for (const std::string &w : s ? s->warnings : std::vector<std::string>()) {
		reported |= w.find("listed twice") != std::string::npos;
	}
	CHECK(reported);
}

/* HyperCard stores master-block offsets in 32-byte units.  A block whose
 * real start is a few bytes after that rounded value must still be found:
 * Art Bits' later cards are all four bytes past the rounded offset. */
static void testMasterBlockRound() {
	Bytes data(0x240, 0);
	auto put32 = [&](size_t at, uint32_t value) {
		data[at] = uint8_t(value >> 24); data[at + 1] = uint8_t(value >> 16);
		data[at + 2] = uint8_t(value >> 8); data[at + 3] = uint8_t(value);
	};
	const size_t master = 0x100, base = 0x200, actual = 0x204;
	put32(master, 0x140);              /* master block size */
	put32(master + 4, fourCC("MAST"));
	put32(master + 8, 0xFFFFFFFFu);    /* id -1 */
	const int id = 0x1234;
	const size_t slot = size_t((uint32_t(id) >> 15) * 0x200
		+ ((uint32_t(id) >> 8) & 0x7F) * 4);
	put32(master + slot, (uint32_t(base / 0x20) << 8) | (uint32_t(id) & 0xFF));
	put32(actual, 0x20);               /* the real CARD block, four bytes late */
	put32(actual + 4, fourCC("CARD"));
	put32(actual + 8, uint32_t(id));

	Stack stack;
	stack.data = std::make_shared<const Bytes>(data);
	stack.masterOffset = master;
	Stack::BlockRef ref;
	CHECK(stack.findBlock(fourCC("CARD"), id, ref));
	CHECK(ref.offset == actual && ref.size == 0x20);
}

/* Env-gated check against a real stack on a Linux-mounted HFS volume. */
static void testMountedHfs() {
	const char *path = std::getenv("ZACCARD_TEST_HFS_STACK");
	if (!path || !*path) return;
	Bytes fork;
	uint32_t type = 0, creator = 0;
	std::string source;
	CHECK(mountedHfsResourceFork(path, fork, type, creator, source));
	CHECK(!fork.empty());
	CHECK(type == fourCC("STAK"));
	CHECK(creator == fourCC("WILD"));
	CHECK(!source.empty());
}

static void putBE16(Bytes &b, int value) {
	b.push_back(uint8_t((value >> 8) & 0xFF));
	b.push_back(uint8_t(value & 0xFF));
}

static void putBE32(Bytes &b, uint32_t value) {
	b.push_back(uint8_t(value >> 24));
	b.push_back(uint8_t((value >> 16) & 0xFF));
	b.push_back(uint8_t((value >> 8) & 0xFF));
	b.push_back(uint8_t(value & 0xFF));
}

/* A format-2 snd resource with a CmpSoundHeader and MACE packets. */
static Bytes makeMaceSnd(bool sixToOne, const Bytes &packets, bool fixedFormat = false) {
	Bytes b;
	putBE16(b, 2);    /* format 2 */
	putBE16(b, 0);    /* reference count */
	putBE16(b, 1);    /* one command */
	putBE16(b, 0x8050);
	putBE16(b, 0);
	putBE32(b, 14);   /* header offset */
	putBE32(b, 0);    /* samplePtr */
	putBE32(b, 1);    /* channels */
	putBE32(b, 0x56EE8BA3); /* 22254.5 Hz */
	putBE32(b, 0);    /* loopStart */
	putBE32(b, 0);    /* loopEnd */
	b.push_back(0xFE); /* cmpSH */
	b.push_back(0x3C);
	const size_t packetBytes = sixToOne ? 1 : 2;
	putBE32(b, uint32_t(packets.size() / packetBytes));
	for (int i = 0; i < 10; i++) b.push_back(0); /* AIFFSampleRate */
	putBE32(b, 0);    /* markerChunk */
	putBE32(b, fixedFormat ? fourCC(sixToOne ? "MAC6" : "MAC3") : 0);
	putBE32(b, 0);    /* futureUse2 */
	putBE32(b, 0);    /* stateVars */
	putBE32(b, 0);    /* leftOverSamples */
	putBE16(b, fixedFormat ? 0xFFFF : (sixToOne ? 4 : 3));
	putBE16(b, sixToOne ? 8 : 16);
	putBE16(b, sixToOne ? 13 : 11);
	putBE16(b, 8);
	b.insert(b.end(), packets.begin(), packets.end());
	return b;
}

static void testSnd() {
	/* MACE 3:1 packet expansion (two input packets -> 12 samples). */
	DecodedSndResource out;
	const Bytes mace3 = { 0x2F, 0x85, 0x81, 0x32 };
	CHECK(decodeSndResource(makeMaceSnd(false, mace3), out));
	CHECK(out.rateHz == 22254);
	const Bytes expect3 = { 127, 128, 129, 127, 128, 126, 127, 128, 124, 129, 124, 128 };
	CHECK(out.samples == expect3);

	/* MACE 6:1 packet expansion (six input packets -> 36 samples). */
	const Bytes mace6 = { 0xE0, 0x1F, 0xAA, 0x55, 0x00, 0x07 };
	CHECK(decodeSndResource(makeMaceSnd(true, mace6), out));
	CHECK(out.samples.size() == 36);
	const Bytes expect6 = { 127, 127, 127, 128, 128, 128, 128, 128, 128, 127, 127, 127,
		127, 127, 127, 127, 128, 128, 129, 129, 129, 128, 127, 126, 125, 126, 127, 128,
		128, 128, 128, 128, 128, 128, 128, 128 };
	CHECK(out.samples == expect6);

	/* fixedCompression uses the format OSType ('MAC6'). */
	CHECK(decodeSndResource(makeMaceSnd(true, mace6, true), out));
	CHECK(out.samples.size() == 36);

	/* Farallon SoundEdit 4:1 (compressionID 512) expands each byte into four
	 * 8-bit samples through its state table. */
	Bytes edit4 = makeMaceSnd(true, Bytes{ 128, 138, 143, 255, 117, 189, 25, 146 });
	edit4[14 + 56] = 0x02;
	edit4[14 + 57] = 0x00;
	edit4[14 + 58] = 0x00;
	edit4[14 + 59] = 0x08;
	edit4[14 + 60] = 0;
	edit4[14 + 61] = 0;
	CHECK(decodeSndResource(edit4, out));
	const Bytes expectEdit4 = { 128, 128, 128, 128, 128, 128, 128, 128,
		128, 128, 127, 126, 124, 121, 116, 107, 114, 112, 109, 121,
		148, 167, 177, 178, 181, 176, 163, 153, 144, 135, 125, 117 };
	CHECK(out.samples == expectEdit4);

	/* SoundEdit 8:1 (compressionID 513) is a one-bit CVSD stream. */
	Bytes edit8 = makeMaceSnd(true, Bytes{ 192, 120, 43, 94 });
	edit8[14 + 56] = 0x02;
	edit8[14 + 57] = 0x01;
	edit8[14 + 58] = 0x00;
	edit8[14 + 59] = 0x08;
	edit8[14 + 60] = 0;
	edit8[14 + 61] = 0;
	CHECK(decodeSndResource(edit8, out));
	const Bytes expectEdit8 = { 128, 127, 127, 126, 126, 127, 128, 129,
		130, 132, 133, 133, 133, 132, 132, 132, 133, 134, 134, 135,
		135, 136, 136, 136, 135, 135, 135, 135, 134, 133, 131, 130 };
	CHECK(out.samples == expectEdit8);

	/* An uncompressed format-2 standard sound header. */
	Bytes std;
	putBE16(std, 2);
	putBE16(std, 0);
	putBE16(std, 1);
	putBE16(std, 0x8050);
	putBE16(std, 0);
	putBE32(std, 14);
	putBE32(std, 0);
	putBE32(std, 4);
	putBE32(std, 0x56EE8BA3);
	putBE32(std, 0);
	putBE32(std, 0);
	std.push_back(0x00);
	std.push_back(0x3C);
	const Bytes pcm = { 0x80, 0x90, 0xA0, 0xB0 };
	std.insert(std.end(), pcm.begin(), pcm.end());
	CHECK(decodeSndResource(std, out));
	CHECK(out.rateHz == 22254);
	CHECK(out.samples == pcm);
}

int main() {
	testReader();
	testMasterBlockRound();
	testMountedHfs();
	testStack();
	testEditing();
	testWoba();
	testResources();
	testInsertedMarkers();
	testStalePartSize();
	testContainers();
	testRsrcFolder();
	testDamage();
	testSnd();
	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("zaccard core: all tests passed\n");
	return 0;
}
