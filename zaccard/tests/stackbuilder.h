#pragma once

/* Synthetic HyperCard 2.x stacks for the tests, built byte by byte from the
 * format description: a stack header, master block, card list, one
 * background with a field and a button, two cards, a picture, and the
 * style and font tables. */

#include "stack.h"

#include <cstring>
#include <string>

namespace zaccard::test {

struct W {
	Bytes b;
	size_t size() const { return b.size(); }
	void u8(uint32_t v) { b.push_back(uint8_t(v)); }
	void u16(uint32_t v) { u8(v >> 8); u8(v); }
	void u32(uint32_t v) { u16(v >> 16); u16(v); }
	void str(const std::string &s) { b.insert(b.end(), s.begin(), s.end()); u8(0); }
	void raw(const Bytes &x) { b.insert(b.end(), x.begin(), x.end()); }
	void pad(size_t n) { b.resize(b.size() + n, 0); }
	void alignTo(size_t n) { while (b.size() % n) u8(0); }
	void put32(size_t at, uint32_t v) { for (int i = 0; i < 4; i++) b[at + size_t(i)] = uint8_t(v >> (24 - 8 * i)); }
	void put16(size_t at, uint32_t v) { b[at] = uint8_t(v >> 8); b[at + 1] = uint8_t(v); }
};

struct PartSpec {
	bool button = true;
	int id = 1;
	int style = 0;
	Rect rect{ 10, 10, 30, 110 };
	uint16_t flags = 0;
	uint8_t flags2 = 0;
	int icon = 0;
	std::string name, script;
};

inline Bytes part(const PartSpec &p) {
	W w;
	w.u16(0);
	w.u16(uint32_t(p.id));
	w.u16(uint32_t(p.flags | (p.button ? 0x100 : 0)));
	w.u16(uint32_t(p.rect.top)); w.u16(uint32_t(p.rect.left));
	w.u16(uint32_t(p.rect.bottom)); w.u16(uint32_t(p.rect.right));
	w.u8(p.flags2);
	w.u8(uint32_t(p.style));
	w.u16(0);
	w.u16(uint32_t(p.icon));
	w.u16(0);          /* align */
	w.u16(3);          /* Geneva */
	w.u16(12);
	w.u8(0); w.u8(0);
	w.u16(16);
	w.str(p.name);
	if (!p.script.empty()) {
		w.u8(0);
		w.str(p.script);
	}
	w.alignTo(2);
	w.put16(0, uint32_t(w.size()));
	return w.b;
}

struct ContentSpec {
	int id; /* negative: card part */
	std::string text;
	std::vector<std::pair<int, int>> runs;
};

inline Bytes content(const ContentSpec &c) {
	W data;
	if (c.runs.empty()) {
		data.u8(0);
	} else {
		data.u16(uint32_t(0x8000 | (2 + 4 * c.runs.size())));
		for (auto [offset, style] : c.runs) {
			data.u16(uint32_t(offset));
			data.u16(uint32_t(style));
		}
	}
	data.b.insert(data.b.end(), c.text.begin(), c.text.end());
	W w;
	w.u16(uint32_t(uint16_t(int16_t(c.id))));
	w.u16(uint32_t(data.size()));
	w.raw(data.b);
	w.alignTo(2);
	return w.b;
}

struct LayerSpec {
	bool card = true;
	int id = 0, bitmap = 0, background = 0;
	uint16_t flags = 0;
	std::vector<PartSpec> parts;
	std::vector<ContentSpec> contents;
	std::string name, script;
};

inline void header(W &w, const char *type, int id) {
	w.u32(0);
	w.u32(fourCC(*reinterpret_cast<const char (*)[5]>(type)));
	w.u32(uint32_t(id));
	w.u32(0);
}

inline void finish(W &file, const W &block) {
	W b = block;
	b.alignTo(32);
	b.put32(0, uint32_t(b.size()));
	file.raw(b.b);
}

inline Bytes layer(const LayerSpec &l) {
	W w;
	header(w, l.card ? "CARD" : "BKGD", l.id);
	w.u32(uint32_t(l.bitmap));
	w.u16(l.flags);
	w.u16(0);
	if (l.card) {
		w.pad(8);
		w.u32(200);                    /* page */
		w.u32(uint32_t(l.background));
	} else {
		w.u32(2);                      /* cards */
		w.u32(uint32_t(l.id));
		w.u32(uint32_t(l.id));
	}
	W parts, contents;
	for (const PartSpec &p : l.parts) parts.raw(part(p));
	for (const ContentSpec &c : l.contents) contents.raw(content(c));
	w.u16(uint32_t(l.parts.size()));
	w.u16(10);
	w.u32(uint32_t(parts.size()));
	w.u16(uint32_t(l.contents.size()));
	w.u32(uint32_t(contents.size()));
	w.raw(parts.b);
	w.raw(contents.b);
	w.str(l.name);
	w.str(l.script);
	return w.b;
}

struct StackOptions {
	bool privateAccess = false;
	bool includeList = true;
	bool duplicateCard = false;
	bool orphanCard = false;
	std::string stackScript = "on openStack\r  beep\rend openStack";
	/* Optional overrides for cross-window navigation tests. */
	std::string firstCardScript{};
	std::string secondCardScript{};
	std::string secondCardName{};
	std::vector<PartSpec> extraBackgroundParts{};
	std::vector<PartSpec> extraFirstCardParts{};
};

inline Bytes buildStack(const StackOptions &o = {}) {
	W file;
	/* STAK */
	W stak;
	header(stak, "STAK", -1);
	stak.pad(0x600 - 16);
	stak.str(o.stackScript);
	stak.put32(0x10, 10);
	stak.put32(0x24, 1);
	stak.put32(0x28, 500);
	stak.put32(0x2C, 2);
	stak.put32(0x30, 1000);
	stak.put32(0x34, 100);
	stak.put16(0x48, 0);
	stak.put16(0x4C, o.privateAccess ? 0x2000 : 0);
	stak.put32(0x60, 0x02418000);
	stak.put32(0x6C, 0x02418000);
	stak.put32(0x1B0, 700);
	stak.put32(0x1B4, 600);
	stak.put16(0x1B8, 342);
	stak.put16(0x1BA, 512);
	for (int i = 0; i < 8; i++) stak.b[0x2C0 + size_t(i)] = i % 2 ? 0x55 : 0xAA;
	stak.alignTo(32);
	stak.put32(0, uint32_t(stak.size()));
	stak.put32(0x18, uint32_t(stak.size())); /* master block offset */
	file.raw(stak.b);

	W mast;
	header(mast, "MAST", -1);
	mast.pad(0x200 - 16);
	finish(file, mast);

	if (o.includeList) {
		W list;
		header(list, "LIST", 100);
		list.u32(1); list.u32(0x800); list.u32(2); list.u16(8); list.u16(2); list.u16(1); list.u16(0);
		list.u32(0); list.u32(2); list.u32(0);
		list.u32(200); list.u16(o.duplicateCard ? 3 : 2);
		finish(file, list);
		W page;
		header(page, "PAGE", 200);
		page.u32(100); page.u32(0);
		page.u32(1000); page.u8(0); page.pad(3);
		page.u32(1001); page.u8(0x10); page.pad(3);
		if (o.duplicateCard) { page.u32(1000); page.u8(0); page.pad(3); }
		finish(file, page);
	}

	LayerSpec bg;
	bg.card = false;
	bg.id = 500;
	bg.name = "Main";
	bg.parts.push_back({ false, 1, 2, { 50, 20, 100, 300 }, 0x0001, 0, 0, "Title", "" });
	bg.parts.push_back({ true, 2, 3, { 300, 400, 320, 480 }, 0, 0xA0, 0, "Next", "on mouseUp\r  go next\rend mouseUp" });
	for (const PartSpec &p : o.extraBackgroundParts) bg.parts.push_back(p);
	bg.script = "on openCard\rend openCard";
	W bgBlock;
	bgBlock.raw(layer(bg));
	finish(file, bgBlock);

	LayerSpec c1;
	c1.id = 1000;
	c1.bitmap = 3000;
	c1.background = 500;
	c1.name = "One";
	c1.script = o.firstCardScript.empty()
		? std::string("on mouseUp\r  answer \"Hello from ZacCard!\"\rend mouseUp")
		: o.firstCardScript;
	c1.parts.push_back({ true, 1, 3, { 200, 20, 220, 120 }, 0, 0x80, 0, "Hello", "" });
	for (const PartSpec &p : o.extraFirstCardParts) c1.parts.push_back(p);
	c1.contents.push_back({ 1, "First card", {} });
	W c1Block;
	c1Block.raw(layer(c1));
	finish(file, c1Block);

	LayerSpec c2;
	c2.id = 1001;
	c2.background = 500;
	c2.flags = 0x2000;
	if (!o.secondCardName.empty()) c2.name = o.secondCardName;
	if (!o.secondCardScript.empty()) c2.script = o.secondCardScript;
	c2.parts.push_back({ false, 1, 7, { 120, 20, 200, 300 }, 0, 0, 0, "", "" });
	c2.contents.push_back({ 1, "Second", {} });
	c2.contents.push_back({ -1, "plain bold", { { 0, 2 }, { 6, 1 } } });
	W c2Block;
	c2Block.raw(layer(c2));
	finish(file, c2Block);

	if (o.orphanCard) {
		LayerSpec c3;
		c3.id = 1002;
		c3.background = 999;
		W c3Block;
		c3Block.raw(layer(c3));
		finish(file, c3Block);
	}

	/* A picture: rows 10-19, x 32-63. Row 10 black, 11-18 white, 19 F0 F0 F0 F0. */
	W bmap;
	header(bmap, "BMAP", 3000);
	bmap.u32(0); bmap.u32(0x10000);
	bmap.u16(0); bmap.u16(0); bmap.u16(342); bmap.u16(512);
	bmap.u16(0); bmap.u16(0); bmap.u16(0); bmap.u16(0);
	bmap.u16(10); bmap.u16(32); bmap.u16(20); bmap.u16(64);
	bmap.u32(0); bmap.u32(0);
	const Bytes image = { 0x82, 0xA8, 0x81, 0x83, 0xF0 };
	bmap.u32(0);
	bmap.u32(uint32_t(image.size()));
	bmap.raw(image);
	finish(file, bmap);

	W stbl;
	header(stbl, "STBL", 600);
	stbl.u32(2); stbl.u32(3);
	auto style = [&](int id, int font, int bits, int size) {
		stbl.u32(uint32_t(id)); stbl.u32(1); stbl.u16(0); stbl.u16(0);
		stbl.u16(uint32_t(uint16_t(int16_t(font)))); stbl.u16(uint32_t(uint16_t(int16_t(bits))));
		stbl.u16(uint32_t(uint16_t(int16_t(size)))); stbl.u16(0); stbl.u16(0); stbl.u16(0);
	};
	style(1, -1, 0x0100, -1);
	style(2, 22, -1, 18);
	finish(file, stbl);

	W ftbl;
	header(ftbl, "FTBL", 700);
	ftbl.u32(2); ftbl.u32(0);
	ftbl.u16(3); ftbl.str("Geneva"); ftbl.alignTo(2);
	ftbl.u16(22); ftbl.str("Courier"); ftbl.alignTo(2);
	finish(file, ftbl);

	W tail;
	header(tail, "TAIL", -1);
	tail.u8(14);
	const std::string end = "That's all folks...";
	tail.b.insert(tail.b.end(), end.begin(), end.begin() + 14);
	finish(file, tail);
	file.put32(0x14, uint32_t(file.size()));
	/* the header's 32-bit words sum to zero */
	uint32_t sum = 0;
	for (size_t i = 0; i < 0x600; i += 4) {
		sum += (uint32_t(file.b[i]) << 24) | (uint32_t(file.b[i + 1]) << 16) | (uint32_t(file.b[i + 2]) << 8) | file.b[i + 3];
	}
	file.put32(0x70, uint32_t(0) - sum);
	return file.b;
}

} // namespace zaccard::test
