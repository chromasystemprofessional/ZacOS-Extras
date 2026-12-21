#include "stackwriter.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>

namespace zaccard {

namespace {

constexpr uint32_t kSTAK = fourCC("STAK"), kMAST = fourCC("MAST"), kLIST = fourCC("LIST"),
	kPAGE = fourCC("PAGE"), kCARD = fourCC("CARD"), kBKGD = fourCC("BKGD"),
	kBMAP = fourCC("BMAP"), kSTBL = fourCC("STBL"), kFTBL = fourCC("FTBL"),
	kPRNT = fourCC("PRNT"), kPRFT = fourCC("PRFT"), kPRST = fourCC("PRST"),
	kTAIL = fourCC("TAIL");

constexpr int kListId = 100, kPageId = 200, kStyleTableId = 600, kFontTableId = 700;

struct W {
	Bytes b;
	size_t size() const { return b.size(); }
	void u8(uint32_t v) { b.push_back(uint8_t(v)); }
	void u16(uint32_t v) { u8(v >> 8); u8(v); }
	void u32(uint32_t v) { u16(v >> 16); u16(v); }
	void bytes(const Bytes &x) { b.insert(b.end(), x.begin(), x.end()); }
	void str(const std::string &s) { b.insert(b.end(), s.begin(), s.end()); u8(0); }
	void pad(size_t n) { b.resize(b.size() + n, 0); }
	void alignTo(size_t n) { while (b.size() % n) u8(0); }
	void put16(size_t at, uint32_t v) { b[at] = uint8_t(v >> 8); b[at + 1] = uint8_t(v); }
	void put32(size_t at, uint32_t v) {
		for (int i = 0; i < 4; i++) b[at + size_t(i)] = uint8_t(v >> (24 - 8 * i));
	}
};

void header(W &w, uint32_t type, int id) {
	w.u32(0);
	w.u32(type);
	w.u32(uint32_t(id));
	w.u32(0);
}

struct Block {
	uint32_t type = 0;
	int id = 0;
	Bytes data;
};

Bytes finish(const W &w) {
	W b = w;
	b.alignTo(32);
	b.put32(0, uint32_t(b.size()));
	return b.b;
}

Bytes finishBytes(Bytes bytes) {
	W b;
	b.b = std::move(bytes);
	b.alignTo(32);
	b.put32(0, uint32_t(b.size()));
	return b.b;
}

Bytes partBytes(const Part &part) {
	W w;
	w.u16(0); /* size */
	w.u16(uint32_t(part.id));
	uint32_t flags = part.isButton ? 0x0100 : 0;
	if (!part.visible) flags |= 0x0080;
	if (part.dontWrap) flags |= 0x0020;
	if (part.dontSearch) flags |= 0x0010;
	if (part.sharedText) flags |= 0x0008;
	if (!part.fixedLineHeight) flags |= 0x0004;
	if (part.autoTab) flags |= 0x0002;
	if (part.isButton ? !part.enabled : part.lockText) flags |= 0x0001;
	w.u16(flags);
	w.u16(uint32_t(uint16_t(int16_t(part.rect.top))));
	w.u16(uint32_t(uint16_t(int16_t(part.rect.left))));
	w.u16(uint32_t(uint16_t(int16_t(part.rect.bottom))));
	w.u16(uint32_t(uint16_t(int16_t(part.rect.right))));
	uint32_t flags2 = part.family & 0xF;
	if (part.isButton ? part.showName : part.autoSelect) flags2 |= 0x80;
	if (part.isButton ? part.hilite : part.showLines) flags2 |= 0x40;
	if (part.isButton ? part.autoHilite : part.wideMargins) flags2 |= 0x20;
	if (part.isButton ? !part.sharedHilite : part.multipleLines) flags2 |= 0x10;
	w.u8(flags2);
	w.u8(uint32_t(part.style));
	w.u16(uint32_t(part.titleWidth));
	w.u16(uint32_t(uint16_t(int16_t(part.isButton ? part.iconId : part.selectedLine))));
	w.u16(part.textAlign == Align::Center ? 1 : part.textAlign == Align::Right ? 0xFFFF : 0);
	w.u16(uint32_t(std::max(0, part.fontId)));
	w.u16(uint32_t(part.textSize));
	w.u8(part.textStyle);
	w.u8(0);
	w.u16(uint32_t(part.lineHeight));
	w.str(part.name);
	if (!part.script.empty()) {
		w.u8(0);
		w.str(part.script);
	}
	w.alignTo(2);
	w.put16(0, uint32_t(w.size()));
	return w.b;
}

Bytes contentBytes(const PartContent &content) {
	W data;
	if (content.runs.empty()) {
		data.u8(0);
	} else {
		data.u16(uint32_t(0x8000 | (2 + 4 * content.runs.size())));
		for (const StyleRun &run : content.runs) {
			data.u16(uint32_t(run.offset));
			data.u16(uint32_t(run.styleId));
		}
	}
	data.bytes(Bytes(content.text.begin(), content.text.end()));
	W w;
	w.u16(uint32_t(uint16_t(int16_t(content.cardPart ? -content.partId : content.partId))));
	w.u16(uint32_t(data.size()));
	w.bytes(data.b);
	w.alignTo(2);
	return w.b;
}

Bytes layerBytes(const Layer &layer, bool card, int backgroundId, int cardCount,
		int nextBackground = 0, int previousBackground = 0) {
	W w;
	header(w, card ? kCARD : kBKGD, layer.id);
	w.u32(uint32_t(layer.bitmapId));
	uint32_t flags = 0;
	if (layer.cantDelete) flags |= 0x4000;
	if (!layer.showPict) flags |= 0x2000;
	if (layer.dontSearch) flags |= 0x0800;
	w.u16(flags);
	w.u16(0);
	if (card) {
		w.pad(8);
		w.u32(uint32_t(kPageId));
		w.u32(uint32_t(backgroundId));
	} else {
		w.u32(uint32_t(cardCount));
		w.u32(uint32_t(nextBackground));
		w.u32(uint32_t(previousBackground));
	}
	W parts, contents;
	int nextPart = layer.nextPartId;
	for (const Part &part : layer.parts) {
		parts.bytes(partBytes(part));
		nextPart = std::max(nextPart, part.id + 1);
	}
	for (const PartContent &content : layer.contents) {
		contents.bytes(contentBytes(content));
	}
	w.u16(uint32_t(layer.parts.size()));
	w.u16(uint32_t(nextPart));
	w.u32(uint32_t(parts.size()));
	w.u16(uint32_t(layer.contents.size()));
	w.u32(uint32_t(contents.size()));
	w.bytes(parts.b);
	w.bytes(contents.b);
	w.str(layer.name);
	w.str(layer.script);
	return w.b;
}

Bytes bitmapBytes(int id, const MaskedBitmap &bitmap, std::string &error) {
	const int width = bitmap.width, height = bitmap.height;
	if (width <= 0 || height <= 0 || width > 8192 || height > 8192) {
		error = "A picture has a bad size.";
		return {};
	}
	const int rowBytes = ((width + 31) / 32) * 4;
	auto plane = [&](const std::vector<uint8_t> &pixels) {
		W data;
		std::vector<uint8_t> previous, beforePrevious;
		for (int y = 0; y < height; y++) {
			std::vector<uint8_t> row(size_t(rowBytes), 0);
			for (int x = 0; x < rowBytes; x++) {
				uint8_t byte = 0;
				for (int bit = 0; bit < 8; bit++) {
					const int px = x * 8 + bit;
					bool on = false;
					if (px < width && size_t(y) * size_t(width) + size_t(px) < pixels.size()) {
						on = pixels[size_t(y) * size_t(width) + size_t(px)] != 0;
					}
					if (on) byte |= uint8_t(0x80 >> bit);
				}
				row[size_t(x)] = byte;
			}
			const bool allZero = std::all_of(row.begin(), row.end(),
				[](uint8_t v) { return v == 0; });
			const bool allOnes = std::all_of(row.begin(), row.end(),
				[](uint8_t v) { return v == 0xFF; });
			const bool sameByte = std::all_of(row.begin(), row.end(),
				[&](uint8_t v) { return v == row[0]; });
			if (allZero) {
				data.u8(0x81); /* white row */
			} else if (allOnes) {
				data.u8(0x82); /* black row */
			} else if (sameByte) {
				data.u8(0x83); /* repeated byte */
				data.u8(row[0]);
			} else if (y >= 1 && row == previous) {
				data.u8(0x85); /* copy previous row */
			} else if (y >= 2 && row == beforePrevious) {
				data.u8(0x86); /* copy row before previous */
			} else {
				data.u8(0x80); /* raw row */
				data.bytes(row);
			}
			beforePrevious = std::move(previous);
			previous = std::move(row);
		}
		return data.b;
	};
	std::vector<uint8_t> mask = bitmap.mask;
	std::vector<uint8_t> image = bitmap.image;
	if (mask.size() != size_t(width) * size_t(height)) {
		mask.assign(size_t(width) * size_t(height), 1);
	}
	if (image.size() != size_t(width) * size_t(height)) {
		image.assign(size_t(width) * size_t(height), 0);
	}
	const Bytes maskData = plane(mask);
	const Bytes imageData = plane(image);
	W w;
	header(w, kBMAP, id);
	w.u32(0);
	w.u32(0x10000);
	w.u16(0); w.u16(0); w.u16(uint32_t(height)); w.u16(uint32_t(width));
	w.u16(0); w.u16(0); w.u16(uint32_t(height)); w.u16(uint32_t(width));
	w.u16(0); w.u16(0); w.u16(uint32_t(height)); w.u16(uint32_t(width));
	w.u32(0);
	w.u32(0);
	w.u32(uint32_t(maskData.size()));
	w.u32(uint32_t(imageData.size()));
	w.bytes(maskData);
	w.bytes(imageData);
	return finish(w);
}

Bytes styleTable(const Stack &stack) {
	W w;
	header(w, kSTBL, kStyleTableId);
	w.u32(uint32_t(stack.styles.size()));
	w.u32(0);
	for (const auto &[id, style] : stack.styles) {
		w.u32(uint32_t(id));
		w.u32(1);
		w.u16(0);
		w.u16(0);
		w.u16(uint32_t(uint16_t(int16_t(style.fontId))));
		w.u16(uint32_t(uint16_t(int16_t(style.style))));
		w.u16(uint32_t(uint16_t(int16_t(style.size))));
		w.u16(0);
		w.u16(0);
		w.u16(0);
	}
	return finish(w);
}

Bytes fontTable(const Stack &stack) {
	W w;
	header(w, kFTBL, kFontTableId);
	w.u32(uint32_t(stack.fonts.size()));
	w.u32(0);
	for (const auto &[id, name] : stack.fonts) {
		w.u16(uint32_t(uint16_t(int16_t(id))));
		w.str(name);
		w.alignTo(2);
	}
	return finish(w);
}

Bytes printSettingsBlock(const Stack &stack, int id) {
	W w;
	header(w, kPRNT, id);
	w.pad(0x20); /* 0x10..0x30 unknown */
	w.u16(uint32_t(stack.printSettings.pageSetupId));
	w.pad(0x102); /* 0x32..0x134 unknown */
	w.u16(uint32_t(stack.printSettings.templateRefs.size()));
	for (const auto &[templateId, name] : stack.printSettings.templateRefs) {
		const size_t start = w.size();
		w.u32(uint32_t(templateId));
		w.u8(uint32_t(std::min<size_t>(name.size(), 31)));
		const size_t length = std::min<size_t>(name.size(), 31);
		w.b.insert(w.b.end(), name.begin(), name.begin() + ptrdiff_t(length));
		while (w.size() < start + 36) w.u8(0);
	}
	return finish(w);
}

Bytes reportTemplateBlock(const ReportTemplate &tmpl) {
	W w;
	header(w, kPRFT, tmpl.id);
	w.u8(uint32_t(tmpl.unit));
	w.u8(uint32_t(tmpl.unknown));
	auto putRect = [&](W &dst, const Rect &r) {
		dst.u16(uint32_t(uint16_t(int16_t(r.top))));
		dst.u16(uint32_t(uint16_t(int16_t(r.left))));
		dst.u16(uint32_t(uint16_t(int16_t(r.bottom))));
		dst.u16(uint32_t(uint16_t(int16_t(r.right))));
	};
	putRect(w, tmpl.margins);
	w.u16(uint32_t(tmpl.spacingHeight));
	w.u16(uint32_t(tmpl.spacingWidth));
	w.u16(uint32_t(tmpl.cellHeight));
	w.u16(uint32_t(tmpl.cellWidth));
	w.u16(uint32_t(tmpl.flags));
	const size_t headerLength = std::min<size_t>(tmpl.header.size(), 255);
	w.u8(uint32_t(headerLength));
	w.b.insert(w.b.end(), tmpl.header.begin(), tmpl.header.begin() + ptrdiff_t(headerLength));
	while (w.size() < 0x124) w.u8(0);
	w.u16(uint32_t(tmpl.items.size()));
	for (const ReportItem &item : tmpl.items) {
		W it;
		it.u16(0); /* size patched below */
		putRect(it, item.rect);
		it.u16(uint32_t(item.columns));
		it.u16(uint32_t(item.flags));
		it.u16(uint32_t(item.textSize));
		it.u16(uint32_t(item.textHeight));
		it.u16(uint32_t(item.textStyle));
		it.u16(item.textAlign == Align::Center ? 1 : item.textAlign == Align::Right ? 0xFFFF : 0);
		it.str(item.content);
		it.str(item.font);
		while (it.size() % 2) it.u8(0);
		it.put16(0, uint32_t(it.size()));
		w.bytes(it.b);
	}
	return finish(w);
}

Bytes tailBlock(const Stack &stack) {
	W w;
	header(w, kTAIL, -1);
	const std::string tail = stack.tailString.empty() ? "That's all folks..." : stack.tailString;
	w.u8(uint32_t(tail.size() > 255 ? 255 : tail.size()));
	const size_t length = std::min<size_t>(tail.size(), 255);
	w.b.insert(w.b.end(), tail.begin(), tail.begin() + ptrdiff_t(length));
	return finish(w);
}

} // namespace

std::unique_ptr<Stack> newStack(int width, int height) {
	auto stack = std::make_unique<Stack>();
	stack->formatVersion = 10;
	stack->createdVersion = stack->compactedVersion = stack->modifiedSinceCompactVersion =
		stack->modifiedVersion = 0x02418000; /* HyperCard 2.4.1 */
	stack->width = std::clamp(width, 64, 8192);
	stack->height = std::clamp(height, 64, 8192);
	stack->userLevel = 5;
	stack->tailString = "That's all folks...";
	stack->fonts = { { 0, "Chicago" }, { 1, "Geneva" }, { 3, "Geneva" }, { 4, "Monaco" },
		{ 22, "Courier" } };

	Background background;
	background.id = 500;
	background.bitmapId = 3000;
	background.name = "Background";
	background.nextPartId = 1;
	background.cardCount = 1;
	stack->backgrounds.push_back(std::move(background));

	Card card;
	card.id = 1000;
	card.backgroundId = 500;
	card.bitmapId = 0;
	card.name = "Card 1";
	card.nextPartId = 1;
	stack->cards.push_back(std::move(card));

	MaskedBitmap white;
	white.width = stack->width;
	white.height = stack->height;
	white.mask.assign(size_t(stack->width) * size_t(stack->height), 1);
	white.image.assign(white.mask.size(), 0);
	stack->bitmaps[3000] = std::move(white);
	return stack;
}

Bytes writeStack(Stack &stack, std::string &error) {
	error.clear();
	if (stack.cards.empty() || stack.backgrounds.empty()) {
		error = "A stack needs at least one background and one card.";
		return {};
	}

	std::vector<Block> blocks;

	/* STAK: the placeholders for size, master offset and checksum are
	 * filled in after the blocks are laid out. */
	W stak;
	header(stak, kSTAK, -1);
	stak.pad(0x600 - 16);
	stak.str(stack.script);
	stak.put32(0x10, 10);
	stak.put32(0x24, uint32_t(stack.backgrounds.size()));
	stak.put32(0x2C, uint32_t(stack.cards.size()));
	stak.put32(0x34, uint32_t(kListId));
	stak.put16(0x48, uint32_t(std::clamp(stack.userLevel, 0, 5)));
	uint32_t protection = 0;
	if (stack.cantPeek) protection |= 0x0400;
	if (stack.cantAbort) protection |= 0x0800;
	if (stack.privateAccess) protection |= 0x2000;
	if (stack.cantDelete) protection |= 0x4000;
	if (stack.cantModify) protection |= 0x8000;
	stak.put16(0x4C, protection);
	stak.put32(0x44, stack.hasPassword ? stack.passwordHash : 0);
	stak.put32(0x60, stack.createdVersion ? stack.createdVersion : 0x02418000);
	stak.put32(0x64, stack.compactedVersion ? stack.compactedVersion : 0x02418000);
	stak.put32(0x68, stack.modifiedSinceCompactVersion);
	stak.put32(0x6C, stack.modifiedVersion ? stack.modifiedVersion : 0x02418000);
	stak.put32(0x1B0, uint32_t(kFontTableId));
	stak.put32(0x1B4, uint32_t(kStyleTableId));
	stak.put16(0x1B8, uint32_t(stack.height));
	stak.put16(0x1BA, uint32_t(stack.width));
	for (int p = 0; p < 40; p++) {
		for (int row = 0; row < 8; row++) {
			stak.b[0x2C0 + size_t(p) * 8 + size_t(row)] = stack.patterns[size_t(p)][size_t(row)];
		}
	}
	blocks.push_back({ kSTAK, -1, finish(stak) });

	/* MAST: the map is filled once every block's offset is known. */
	W mast;
	header(mast, kMAST, -1);
	mast.pad(0x200 - 16);
	blocks.push_back({ kMAST, -1, finish(mast) });

	/* LIST and its one page of cards, in stack order. */
	W list;
	header(list, kLIST, kListId);
	list.u32(1);      /* pages */
	list.u32(0x800);
	list.u32(uint32_t(stack.cards.size()));
	list.u16(8);      /* card reference size */
	list.u16(2);
	list.u16(1);
	list.u16(0);
	list.u32(0);
	list.u32(uint32_t(stack.cards.size()));
	list.u32(0);
	list.u32(uint32_t(kPageId));
	list.u16(uint32_t(stack.cards.size()));
	blocks.push_back({ kLIST, kListId, finish(list) });

	W page;
	header(page, kPAGE, kPageId);
	page.u32(uint32_t(kListId));
	page.u32(0);
	for (const Card &card : stack.cards) {
		page.u32(uint32_t(card.id));
		page.u8(card.marked ? 0x10 : 0);
		page.pad(3);
	}
	blocks.push_back({ kPAGE, kPageId, finish(page) });

	std::map<int, int> backgroundCards;
	for (const Card &card : stack.cards) {
		backgroundCards[card.backgroundId]++;
	}
	const size_t backgroundCount = stack.backgrounds.size();
	for (size_t i = 0; i < backgroundCount; i++) {
		const Background &background = stack.backgrounds[i];
		const int next = stack.backgrounds[(i + 1) % backgroundCount].id;
		const int previous = stack.backgrounds[(i + backgroundCount - 1) % backgroundCount].id;
		blocks.push_back({ kBKGD, background.id,
			finishBytes(layerBytes(background, false, 0, backgroundCards[background.id],
				next, previous)) });
	}
	for (const Card &card : stack.cards) {
		blocks.push_back({ kCARD, card.id,
			finishBytes(layerBytes(card, true, card.backgroundId, 0)) });
	}

	/* Pictures: every layer's, plus any edited or added one. */
	std::set<int> bitmapIds;
	for (const Card &card : stack.cards) {
		if (card.bitmapId) bitmapIds.insert(card.bitmapId);
	}
	for (const Background &background : stack.backgrounds) {
		if (background.bitmapId) bitmapIds.insert(background.bitmapId);
	}
	for (const auto &[id, bitmap] : stack.bitmaps) {
		(void)bitmap;
		bitmapIds.insert(id);
	}
	for (int id : bitmapIds) {
		MaskedBitmap bitmap;
		if (!stack.bitmap(id, bitmap, error)) {
			error.clear();
			continue; /* a missing picture is left out rather than blocking the save */
		}
		Bytes data = bitmapBytes(id, bitmap, error);
		if (!error.empty()) {
			return {};
		}
		blocks.push_back({ kBMAP, id, std::move(data) });
	}

	blocks.push_back({ kSTBL, kStyleTableId, styleTable(stack) });
	blocks.push_back({ kFTBL, kFontTableId, fontTable(stack) });
	/* Print settings and report templates (PRNT/PRFT/PRST). */
	auto allocatePrintId = [&](uint32_t type) {
		for (int candidate = 0x4000; candidate < 0x7F00; candidate++) {
			if (stack.blocks.count({ type, candidate })) continue;
			if (stack.printSettings.id == candidate) continue;
			if (stack.reportTemplates.count(candidate)) continue;
			if (stack.pageSetupBlocks.count(candidate)) continue;
			bool used = false;
			for (const auto &[id, tmpl] : stack.reportTemplates) {
				(void)tmpl;
				if (id == candidate) used = true;
			}
			if (!used) return candidate;
		}
		return 0x4F00;
	};
	int printId = stack.printSettings.id;
	if (!printId && (!stack.reportTemplates.empty()
			|| !stack.printSettings.templateRefs.empty())) {
		printId = allocatePrintId(kPRNT);
		stack.printSettings.id = printId;
	}
	if (printId) {
		blocks.push_back({ kPRNT, printId, printSettingsBlock(stack, printId) });
	}
	for (const auto &[id, raw] : stack.pageSetupBlocks) {
		blocks.push_back({ kPRST, id, raw });
	}
	for (const auto &[id, tmpl] : stack.reportTemplates) {
		ReportTemplate copy = tmpl;
		copy.id = id;
		blocks.push_back({ kPRFT, id, reportTemplateBlock(copy) });
	}
	blocks.push_back({ kTAIL, -1, tailBlock(stack) });

	/* Lay the blocks out, then fill the master map and the STAK fields. */
	std::vector<size_t> blockOffsets(blocks.size(), 0);
	size_t offset = 0;
	for (size_t i = 0; i < blocks.size(); i++) {
		offset = (offset + 31) & ~size_t(31);
		blockOffsets[i] = offset;
		offset += blocks[i].data.size();
	}
	const size_t total = offset;

	Bytes master = blocks[1].data;
	for (size_t i = 2; i < blocks.size(); i++) {
		const Block &block = blocks[i];
		if (block.id < 0) {
			continue;
		}
		const uint32_t u = uint32_t(block.id);
		const size_t slot = size_t(u >> 15) * 0x200 + size_t((u >> 8) & 0x7F) * 4;
		const size_t at = blockOffsets[i];
		if (slot < 0x20 || slot + 4 > master.size() || at / 32 > 0xFFFFFF) {
			continue;
		}
		const uint32_t entry = uint32_t((at / 32) << 8) | (u & 0xFF);
		master[slot] = uint8_t(entry >> 24);
		master[slot + 1] = uint8_t(entry >> 16);
		master[slot + 2] = uint8_t(entry >> 8);
		master[slot + 3] = uint8_t(entry);
	}
	blocks[1].data = std::move(master);

	/* STAK is the first block; patch its total size, master offset and
	 * checksum. Its own block size was set by finish(). */
	Block &stakBlock = blocks[0];
	auto put32 = [](Bytes &b, size_t at, uint32_t v) {
		for (int i = 0; i < 4; i++) b[at + size_t(i)] = uint8_t(v >> (24 - 8 * i));
	};
	put32(stakBlock.data, 0x18, uint32_t(blockOffsets[1]));
	put32(stakBlock.data, 0x14, uint32_t(total));
	if (printId) put32(stakBlock.data, 0x40, uint32_t(printId));
	/* The header's 32-bit words sum to zero. */
	uint32_t sum = 0;
	for (size_t i = 0; i < 0x600; i += 4) {
		sum += (uint32_t(stakBlock.data[i]) << 24) | (uint32_t(stakBlock.data[i + 1]) << 16)
			| (uint32_t(stakBlock.data[i + 2]) << 8) | stakBlock.data[i + 3];
	}
	put32(stakBlock.data, 0x70, uint32_t(0) - sum);

	/* Private Access encrypts 0x18..0x49 after the checksum is computed
	 * (HyperCard checks the checksum after decrypting). */
	if (stack.privateAccess) {
		if (stack.privateAccessKey == 0) {
			error = "A Private Access stack needs its password to be saved.";
			return {};
		}
		cryptStackHeader(stakBlock.data, stack.privateAccessKey);
	}

	/* The final file, with the same 32-byte alignment between blocks. */
	Bytes out;
	for (const Block &block : blocks) {
		while (out.size() % 32) {
			out.push_back(0);
		}
		out.insert(out.end(), block.data.begin(), block.data.end());
	}
	stack.fileSize = out.size();
	return out;
}

} // namespace zaccard
