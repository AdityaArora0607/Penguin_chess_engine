#pragma once

#include "board.h"

#include <optional>
#include <string>

namespace MoveInput {

// Converts coordinate notation such as "e2e4" or "e7e8q" into a Move.
// This checks the text format only; it does not check legality on a board.
std::optional<Move> parse(const std::string& input);

// Returns the parsed move only when it is legal in the current position.
std::optional<Move> parseLegal(const Board& board, const std::string& input);

} // namespace MoveInput
