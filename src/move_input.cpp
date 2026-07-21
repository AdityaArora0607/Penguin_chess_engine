#include "move_input.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace {

std::string trim(const std::string& input) {
    const auto first = std::find_if_not(
        input.begin(), input.end(),
        [](unsigned char character) { return std::isspace(character); });

    const auto last = std::find_if_not(
        input.rbegin(), input.rend(),
        [](unsigned char character) { return std::isspace(character); }).base();

    if (first >= last) return {};
    return {first, last};
}

bool isSquareText(const std::string& text, std::size_t offset) {
    return text[offset] >= 'a' && text[offset] <= 'h' &&
           text[offset + 1] >= '1' && text[offset + 1] <= '8';
}

std::optional<PieceType> parsePromotion(char character) {
    switch (static_cast<char>(std::tolower(static_cast<unsigned char>(character)))) {
    case 'q': return PieceType::Queen;
    case 'r': return PieceType::Rook;
    case 'b': return PieceType::Bishop;
    case 'n': return PieceType::Knight;
    default: return std::nullopt;
    }
}

} // namespace

std::optional<Move> MoveInput::parse(const std::string& input) {
    const std::string text = trim(input);

    if ((text.size() != 4 && text.size() != 5) ||
        !isSquareText(text, 0) || !isSquareText(text, 2)) {
        return std::nullopt;
    }

    PieceType promotion = PieceType::None;
    if (text.size() == 5) {
        const std::optional<PieceType> parsedPromotion = parsePromotion(text[4]);
        if (!parsedPromotion.has_value()) return std::nullopt;
        promotion = *parsedPromotion;
    }

    const Move move{
        Square::fromChessNotation(text.substr(0, 2)),
        Square::fromChessNotation(text.substr(2, 2)),
        promotion,
    };

    return move.isValid() ? std::optional<Move>{move} : std::nullopt;
}

std::optional<Move> MoveInput::parseLegal(const Board& board,
                                          const std::string& input) {
    const std::optional<Move> move = parse(input);
    if (!move.has_value()) return std::nullopt;

    const std::vector<Move> legalMoves =
        board.generateLegalMoves(board.getSideToMove());
    const auto matchingMove = std::find(legalMoves.begin(), legalMoves.end(), *move);

    return matchingMove != legalMoves.end() ?
        std::optional<Move>{*matchingMove} : std::nullopt;
}
