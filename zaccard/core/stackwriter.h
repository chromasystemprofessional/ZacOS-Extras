#pragma once

/*
 * Writing HyperCard 2.x stacks. The reader in stack.h is the authority for
 * the block layout; this writes the same blocks back, with parts, text,
 * scripts, pictures and the style/font tables.
 */

#include "stack.h"

#include <memory>
#include <string>

namespace zaccard {

/* A blank stack: one background with a white picture, and one card with no
 * card picture, so the background shows through. */
std::unique_ptr<Stack> newStack(int width = 512, int height = 342);

/* The stack's data fork as HyperCard 2.x writes it. `stack` is not
 * modified; edited bitmaps, parts, text and scripts are included. */
Bytes writeStack(Stack &stack, std::string &error);

} // namespace zaccard
