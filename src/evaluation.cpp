#include "evaluation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace {

constexpr int MAX_PHASE = 24;

struct Score {
    int middle = 0;
    int end = 0;

    Score& operator+=(Score other) {
        middle += other.middle;
        end += other.end;
        return *this;
    }
};

struct SideData {
    std::array<int, 8> pawnsByFile{};
    std::vector<Square> pawns;
    std::vector<Square> rooks;
    Square king{0, 0};
    int bishops = 0;
    int knights = 0;
    int nonPawnMaterial = 0;
};

constexpr Color opposite(Color color) {
    return color == Color::White ? Color::Black : Color::White;
}

constexpr int sign(Color color) {
    return color == Color::White ? 1 : -1;
}

constexpr int relativeRank(Color color, int row) {
    return color == Color::White ? 7 - row : row;
}

constexpr int centerDistance(Square square) {
    return std::abs(2 * square.row - 7) + std::abs(2 * square.column - 7);
}

constexpr int middleValue(PieceType type) {
    switch (type) {
    case PieceType::Pawn: return 100;
    case PieceType::Knight: return 325;
    case PieceType::Bishop: return 335;
    case PieceType::Rook: return 500;
    case PieceType::Queen: return 975;
    case PieceType::King:
    case PieceType::None: return 0;
    }
    return 0;
}

constexpr int endValue(PieceType type) {
    switch (type) {
    case PieceType::Pawn: return 120;
    case PieceType::Knight: return 305;
    case PieceType::Bishop: return 345;
    case PieceType::Rook: return 525;
    case PieceType::Queen: return 950;
    case PieceType::King:
    case PieceType::None: return 0;
    }
    return 0;
}

constexpr int phaseValue(PieceType type) {
    switch (type) {
    case PieceType::Knight:
    case PieceType::Bishop: return 1;
    case PieceType::Rook: return 2;
    case PieceType::Queen: return 4;
    default: return 0;
    }
}

Score pieceSquare(PieceType type, Color color, Square square) {
    const int rank = relativeRank(color, square.row);
    const int centrality = 14 - centerDistance(square);

    switch (type) {
    case PieceType::Pawn:
        return {rank * 5 + centrality, rank * rank * 2 + centrality / 2};
    case PieceType::Knight:
        return {centrality * 4 - (rank == 0 ? 20 : 0), centrality * 3};
    case PieceType::Bishop:
        return {centrality * 2 + rank * 2, centrality * 2};
    case PieceType::Rook:
        return {(rank == 6 ? 20 : 0) + rank, (rank == 6 ? 30 : 0) + rank * 2};
    case PieceType::Queen:
        return {centrality - (rank > 2 ? 5 : 0), centrality * 2};
    case PieceType::King:
        return {-centrality * 3, centrality * 5};
    case PieceType::None:
        return {};
    }
    return {};
}

std::vector<Move> movesForPiece(const Board& board, Square square, PieceType type) {
    switch (type) {
    case PieceType::Pawn: return board.generatePawnMoves(square);
    case PieceType::Knight: return board.generateKnightMoves(square);
    case PieceType::Bishop: return board.generateBishopMoves(square);
    case PieceType::Rook: return board.generateRookMoves(square);
    case PieceType::Queen: return board.generateQueenMoves(square);
    case PieceType::King: return board.generateKingMoves(square);
    case PieceType::None: return {};
    }
    return {};
}

int mobilityWeight(PieceType type) {
    switch (type) {
    case PieceType::Knight: return 4;
    case PieceType::Bishop: return 4;
    case PieceType::Rook: return 2;
    case PieceType::Queen: return 1;
    default: return 0;
    }
}

bool pawnAt(const Board& board, Square square, Color color) {
    if (!square.isValid()) return false;
    const Piece& piece = board.getPiece(square);
    return piece.type == PieceType::Pawn && piece.color == color;
}

bool isPassedPawn(const Board& board, Square pawn, Color color) {
    const int direction = color == Color::White ? -1 : 1;
    for (int row = pawn.row + direction; row >= 0 && row < 8; row += direction) {
        for (int file = std::max(0, pawn.column - 1);
             file <= std::min(7, pawn.column + 1); ++file) {
            if (pawnAt(board, {row, file}, opposite(color))) return false;
        }
    }
    return true;
}

bool isProtectedByPawn(const Board& board, Square square, Color color) {
    const int sourceRow = square.row + (color == Color::White ? 1 : -1);
    return pawnAt(board, {sourceRow, square.column - 1}, color) ||
           pawnAt(board, {sourceRow, square.column + 1}, color);
}

bool enemyPawnCanAttackSquare(const Board& board, Square square, Color color) {
    return isProtectedByPawn(board, square, opposite(color));
}

Score evaluatePawns(const Board& board,
                    Color color,
                    const SideData& us,
                    const SideData& them) {
    Score score;
    int islands = 0;
    bool previousOccupied = false;

    for (int file = 0; file < 8; ++file) {
        const int count = us.pawnsByFile[file];
        if (count > 1) score += {-14 * (count - 1), -20 * (count - 1)};
        if (count > 0 && !previousOccupied) ++islands;
        previousOccupied = count > 0;
    }
    score += {-7 * std::max(0, islands - 1), -5 * std::max(0, islands - 1)};

    for (const Square pawn : us.pawns) {
        const int rank = relativeRank(color, pawn.row);
        const bool leftFile = pawn.column > 0 && us.pawnsByFile[pawn.column - 1] > 0;
        const bool rightFile = pawn.column < 7 && us.pawnsByFile[pawn.column + 1] > 0;
        const bool isolated = !leftFile && !rightFile;
        const bool protectedPawn = isProtectedByPawn(board, pawn, color);
        const bool passed = isPassedPawn(board, pawn, color);

        if (isolated) score += {-13, -18};
        if (protectedPawn) score += {7, 10};

        const bool adjacentPawn =
            (pawn.column > 0 && pawnAt(board, {pawn.row, pawn.column - 1}, color)) ||
            (pawn.column < 7 && pawnAt(board, {pawn.row, pawn.column + 1}, color));
        if (adjacentPawn) score += {5, 8};

        if (passed) {
            static constexpr std::array<int, 8> middleBonus{0, 5, 10, 20, 35, 60, 100, 0};
            static constexpr std::array<int, 8> endBonus{0, 10, 20, 40, 70, 120, 200, 0};
            score += {middleBonus[rank], endBonus[rank]};
            if (protectedPawn) score += {rank * 3, rank * 7};
            if (adjacentPawn) score += {rank * 2, rank * 5};

            const int promotionRow = color == Color::White ? 0 : 7;
            const Square promotionSquare{promotionRow, pawn.column};
            const int enemyKingDistance =
                std::abs(them.king.row - promotionSquare.row) +
                std::abs(them.king.column - promotionSquare.column);
            score.end += enemyKingDistance * rank * 2;

            for (const Square rook : us.rooks) {
                const bool behind = rook.column == pawn.column &&
                    relativeRank(color, rook.row) < rank;
                if (behind) score += {8, 18};
            }
        }

        const int direction = color == Color::White ? -1 : 1;
        const Square advance{pawn.row + direction, pawn.column};
        const bool blocked = advance.isValid() && !board.isEmpty(advance);
        const bool backward = !isolated && !protectedPawn && blocked &&
                              enemyPawnCanAttackSquare(board, advance, color);
        if (backward) score += {-10, -14};

        if ((color == Color::White && pawn.row <= 4) ||
            (color == Color::Black && pawn.row >= 3)) {
            score.middle += 2 * rank;
        }
    }
    return score;
}

Score evaluateKingSafety(const Board& board,
                         Color color,
                         const SideData& us,
                         const SideData& them) {
    Score score;
    const Square king = us.king;
    const int forward = color == Color::White ? -1 : 1;
    int shield = 0;
    int enemyAttacks = 0;

    for (int rowOffset = -1; rowOffset <= 1; ++rowOffset) {
        for (int fileOffset = -1; fileOffset <= 1; ++fileOffset) {
            const Square zone{king.row + rowOffset, king.column + fileOffset};
            if (!zone.isValid()) continue;
            if (board.isSquareAttacked(zone, opposite(color))) ++enemyAttacks;
        }
    }

    for (int fileOffset = -1; fileOffset <= 1; ++fileOffset) {
        if (pawnAt(board, {king.row + forward, king.column + fileOffset}, color)) {
            ++shield;
        }
    }

    score.middle += shield * 12 - enemyAttacks * 10;

    for (int file = std::max(0, king.column - 1);
         file <= std::min(7, king.column + 1); ++file) {
        if (us.pawnsByFile[file] == 0) score.middle -= 12;
        if (us.pawnsByFile[file] == 0 && them.pawnsByFile[file] == 0) score.middle -= 8;
    }

    if (board.hasKingSideCastlingRight(color)) score.middle += 8;
    if (board.hasQueenSideCastlingRight(color)) score.middle += 6;
    if (king.column == 6 || king.column == 2) score.middle += 18;

    score.end += (14 - centerDistance(king)) * 5;
    return score;
}

Score evaluatePieces(const Board& board,
                     Color color,
                     const SideData& us,
                     const SideData& them) {
    Score score;

    if (us.bishops >= 2) score += {35, 50};

    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            const Square square{row, column};
            const Piece& piece = board.getPiece(square);
            if (piece.type == PieceType::None || piece.color != color) continue;

            score += pieceSquare(piece.type, color, square);

            const int weight = mobilityWeight(piece.type);
            if (weight > 0) {
                const int mobility = static_cast<int>(movesForPiece(board, square, piece.type).size());
                score += {mobility * weight, mobility * std::max(1, weight - 1)};
            }

            if ((piece.type == PieceType::Knight || piece.type == PieceType::Bishop) &&
                relativeRank(color, row) >= 3 &&
                !enemyPawnCanAttackSquare(board, square, color) &&
                isProtectedByPawn(board, square, color)) {
                score += {22, 15};
            }

            if (piece.type == PieceType::Rook) {
                const bool ownPawn = us.pawnsByFile[column] > 0;
                const bool enemyPawn = them.pawnsByFile[column] > 0;
                if (!ownPawn) score += {enemyPawn ? 12 : 24, enemyPawn ? 8 : 16};
                if (relativeRank(color, row) == 6) score += {22, 32};
            }

            if (piece.type == PieceType::Bishop) {
                int sameColorPawns = 0;
                for (const Square pawn : us.pawns) {
                    if ((pawn.row + pawn.column) % 2 == (row + column) % 2) ++sameColorPawns;
                }
                score += {-3 * sameColorPawns, -sameColorPawns};
            }

            if (piece.type != PieceType::King && piece.type != PieceType::Pawn) {
                const int kingDistance = std::abs(row - them.king.row) +
                                         std::abs(column - them.king.column);
                score.middle += std::max(0, 7 - kingDistance) *
                    (piece.type == PieceType::Queen ? 3 : 2);
            }

            if (piece.type != PieceType::King &&
                board.isSquareAttacked(square, opposite(color)) &&
                !board.isSquareAttacked(square, color)) {
                score += {-middleValue(piece.type) / 12, -endValue(piece.type) / 10};
            }
        }
    }
    return score;
}

SideData collectSide(const Board& board, Color color) {
    SideData data;
    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            const Piece& piece = board.getPiece({row, column});
            if (piece.type == PieceType::None || piece.color != color) continue;
            switch (piece.type) {
            case PieceType::Pawn:
                ++data.pawnsByFile[column];
                data.pawns.push_back({row, column});
                break;
            case PieceType::Knight:
                ++data.knights;
                data.nonPawnMaterial += middleValue(piece.type);
                break;
            case PieceType::Bishop:
                ++data.bishops;
                data.nonPawnMaterial += middleValue(piece.type);
                break;
            case PieceType::Rook:
                data.rooks.push_back({row, column});
                data.nonPawnMaterial += middleValue(piece.type);
                break;
            case PieceType::Queen:
                data.nonPawnMaterial += middleValue(piece.type);
                break;
            case PieceType::King:
                data.king = {row, column};
                break;
            case PieceType::None:
                break;
            }
        }
    }
    return data;
}

} // namespace

int Evaluation::evaluate(const Board& board) {
    const SideData white = collectSide(board, Color::White);
    const SideData black = collectSide(board, Color::Black);

    if (board.isInsufficientMaterial()) return 0;

    Score total;
    int phase = 0;

    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            const Piece& piece = board.getPiece({row, column});
            if (piece.type == PieceType::None) continue;
            const int pieceSign = sign(piece.color);
            total.middle += pieceSign * middleValue(piece.type);
            total.end += pieceSign * endValue(piece.type);
            phase += phaseValue(piece.type);
        }
    }

    const Score whitePawns = evaluatePawns(board, Color::White, white, black);
    const Score blackPawns = evaluatePawns(board, Color::Black, black, white);
    const Score whitePieces = evaluatePieces(board, Color::White, white, black);
    const Score blackPieces = evaluatePieces(board, Color::Black, black, white);
    const Score whiteKing = evaluateKingSafety(board, Color::White, white, black);
    const Score blackKing = evaluateKingSafety(board, Color::Black, black, white);

    total.middle += whitePawns.middle + whitePieces.middle + whiteKing.middle;
    total.end += whitePawns.end + whitePieces.end + whiteKing.end;
    total.middle -= blackPawns.middle + blackPieces.middle + blackKing.middle;
    total.end -= blackPawns.end + blackPieces.end + blackKing.end;

    const int tempo = board.getSideToMove() == Color::White ? 10 : -10;
    total.middle += tempo;
    total.end += tempo / 2;

    phase = std::clamp(phase, 0, MAX_PHASE);
    return (total.middle * phase + total.end * (MAX_PHASE - phase)) / MAX_PHASE;
}
