#include "search.h"

#include "evaluation.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace {

constexpr int SEARCH_INFINITY = 1'000'000;
constexpr int MATE_SCORE = 900'000;
constexpr int MATE_THRESHOLD = MATE_SCORE - 10'000;
constexpr int MAX_QUIESCENCE_PLY = 32;
constexpr int MAX_CHECK_EXTENSIONS = 1;
constexpr std::size_t TABLE_SIZE = 1U << 18;

enum class Bound {
    Exact,
    Lower,
    Upper
};

struct TranspositionEntry {
    std::uint64_t key = 0;
    int depth = -1;
    int value = 0;
    Bound bound = Bound::Exact;
    std::optional<Move> bestMove;
    bool valid = false;
};

std::array<TranspositionEntry, TABLE_SIZE> transpositionTable;

int materialValue(PieceType type) {
    switch (type) {
    case PieceType::Pawn: return 100;
    case PieceType::Knight: return 320;
    case PieceType::Bishop: return 330;
    case PieceType::Rook: return 500;
    case PieceType::Queen: return 900;
    case PieceType::King: return 20'000;
    case PieceType::None: return 0;
    }
    return 0;
}

TranspositionEntry* lookup(std::uint64_t key) {
    TranspositionEntry& entry = transpositionTable[key % TABLE_SIZE];
    return entry.valid && entry.key == key ? &entry : nullptr;
}

void store(std::uint64_t key,
           int depth,
           int value,
           Bound bound,
           const std::optional<Move>& bestMove) {
    TranspositionEntry& entry = transpositionTable[key % TABLE_SIZE];

    if (!entry.valid || entry.key == key || depth >= entry.depth) {
        entry = {key, depth, value, bound, bestMove, true};
    }
}

int scoreToTranspositionTable(int score, int ply) {
    if (score >= MATE_THRESHOLD) return score + ply;
    if (score <= -MATE_THRESHOLD) return score - ply;
    return score;
}

int scoreFromTranspositionTable(int score, int ply) {
    if (score >= MATE_THRESHOLD) return score - ply;
    if (score <= -MATE_THRESHOLD) return score + ply;
    return score;
}

bool isDraw(const Board& board) {
    return board.isThreefoldRepetition() ||
           board.isFiftyMoveDraw() ||
           board.isInsufficientMaterial();
}

int moveOrderingScore(const Board& board,
                      const Move& move,
                      const std::optional<Move>& tableMove) {
    if (tableMove.has_value() && move == *tableMove) {
        return 1'000'000;
    }

    int score = 0;
    const Piece& attacker = board.getPiece(move.from);
    Piece victim = board.getPiece(move.to);

    if (attacker.type == PieceType::Pawn &&
        move.from.column != move.to.column &&
        victim.type == PieceType::None &&
        board.getEnPassantTarget().has_value() &&
        move.to == *board.getEnPassantTarget()) {
        victim = {attacker.color == Color::White ? Color::Black : Color::White,
                  PieceType::Pawn};
    }

    if (victim.type != PieceType::None) {
        score += 100'000 +
                 10 * materialValue(victim.type) -
                 materialValue(attacker.type);
    }

    if (move.promotion != PieceType::None) {
        score += 200'000 + materialValue(move.promotion);
    }

    if (attacker.type == PieceType::King &&
        (move.to.column - move.from.column == 2 ||
         move.to.column - move.from.column == -2)) {
        score += 1'000;
    }

    return score;
}

void orderMoves(const Board& board,
                std::vector<Move>& moves,
                const std::optional<Move>& tableMove) {
    std::stable_sort(moves.begin(), moves.end(),
        [&](const Move& left, const Move& right) {
            return moveOrderingScore(board, left, tableMove) >
                   moveOrderingScore(board, right, tableMove);
        });
}

int evaluationForSideToMove(const Board& board) {
    const int whiteScore = Evaluation::evaluate(board);
    return board.getSideToMove() == Color::White ? whiteScore : -whiteScore;
}

bool isCapture(const Board& board, const Move& move) {
    if (!board.isEmpty(move.to)) {
        return true;
    }

    const Piece& movingPiece = board.getPiece(move.from);
    return movingPiece.type == PieceType::Pawn &&
           move.from.column != move.to.column &&
           board.getEnPassantTarget().has_value() &&
           move.to == *board.getEnPassantTarget();
}

bool isTacticalMove(const Board& board, const Move& move) {
    return isCapture(board, move) || move.promotion != PieceType::None;
}

int negamaxImpl(Board& board,
                int depth,
                int alpha,
                int beta,
                int ply,
                int checkExtensionsRemaining,
                Search::SearchStats& stats);

int quiescence(Board& board,
               int alpha,
               int beta,
               int ply,
               int quiescencePly,
               Search::SearchStats& stats) {
    ++stats.quiescenceNodes;
    const Color currentColor = board.getSideToMove();
    std::vector<Move> moves = board.generateLegalMoves(currentColor);

    if (moves.empty()) {
        return board.isInCheck(currentColor) ? -MATE_SCORE + ply : 0;
    }

    if (isDraw(board)) return 0;

    const bool inCheck = board.isInCheck(currentColor);

    if (quiescencePly >= MAX_QUIESCENCE_PLY) {
        return evaluationForSideToMove(board);
    }

    if (!inCheck) {
        const int standPat = evaluationForSideToMove(board);

        if (standPat >= beta) {
            ++stats.betaCutoffs;
            return standPat;
        }

        alpha = std::max(alpha, standPat);

        moves.erase(
            std::remove_if(moves.begin(), moves.end(),
                [&](const Move& move) {
                    return !isTacticalMove(board, move);
                }),
            moves.end());
    }

    orderMoves(board, moves, std::nullopt);

    for (const Move& move : moves) {
        const UndoState undoState = board.makeMove(move);
        const int score = -quiescence(
            board, -beta, -alpha, ply + 1, quiescencePly + 1, stats);
        board.undoMove(undoState);

        if (score >= beta) {
            ++stats.betaCutoffs;
            return score;
        }

        alpha = std::max(alpha, score);
    }

    return alpha;
}

int negamaxImpl(Board& board,
                int depth,
                int alpha,
                int beta,
                int ply,
                int checkExtensionsRemaining,
                Search::SearchStats& stats) {
    ++stats.nodes;
    const Color currentColor = board.getSideToMove();
    std::vector<Move> moves = board.generateLegalMoves(currentColor);

    if (moves.empty()) {
        return board.isInCheck(currentColor) ? -MATE_SCORE + ply : 0;
    }

    if (isDraw(board)) return 0;

    const bool inCheck = board.isInCheck(currentColor);
    if (inCheck && checkExtensionsRemaining > 0) {
        ++depth;
        --checkExtensionsRemaining;
        ++stats.checkExtensions;
    }

    if (depth == 0) {
        return quiescence(board, alpha, beta, ply, 0, stats);
    }

    const int alphaOriginal = alpha;
    const int betaOriginal = beta;
    const std::uint64_t key = board.positionKey();
    std::optional<Move> tableMove;

    if (TranspositionEntry* entry = lookup(key)) {
        tableMove = entry->bestMove;

        if (entry->depth >= depth) {
            ++stats.transpositionTableHits;
            const int tableValue = scoreFromTranspositionTable(entry->value, ply);
            if (entry->bound == Bound::Exact) {
                return tableValue;
            }
            if (entry->bound == Bound::Lower) {
                alpha = std::max(alpha, tableValue);
            } else if (entry->bound == Bound::Upper) {
                beta = std::min(beta, tableValue);
            }
            if (alpha >= beta) {
                return tableValue;
            }
        }
    }

    orderMoves(board, moves, tableMove);

    int bestValue = -SEARCH_INFINITY;
    std::optional<Move> bestMove;

    for (const Move& move : moves) {
        const UndoState undoState = board.makeMove(move);
        const int value = -negamaxImpl(
            board,
            depth - 1,
            -beta,
            -alpha,
            ply + 1,
            checkExtensionsRemaining,
            stats);
        board.undoMove(undoState);

        if (value > bestValue) {
            bestValue = value;
            bestMove = move;
        }

        alpha = std::max(alpha, value);
        if (alpha >= beta) {
            ++stats.betaCutoffs;
            break;
        }
    }

    Bound bound = Bound::Exact;
    if (bestValue <= alphaOriginal) {
        bound = Bound::Upper;
    } else if (bestValue >= betaOriginal) {
        bound = Bound::Lower;
    }

    store(key,
          depth,
          scoreToTranspositionTable(bestValue, ply),
          bound,
          bestMove);
    return bestValue;
}

std::vector<Move> extractPrincipalVariation(Board& board, int maximumLength) {
    std::vector<Move> variation;
    std::vector<UndoState> undoStates;

    for (int ply = 0; ply < maximumLength; ++ply) {
        const TranspositionEntry* entry = lookup(board.positionKey());
        if (entry == nullptr || !entry->bestMove.has_value()) break;

        const std::vector<Move> legalMoves =
            board.generateLegalMoves(board.getSideToMove());
        const auto match = std::find(
            legalMoves.begin(), legalMoves.end(), *entry->bestMove);
        if (match == legalMoves.end()) break;

        variation.push_back(*match);
        undoStates.push_back(board.makeMove(*match));
        if (isDraw(board)) break;
    }

    while (!undoStates.empty()) {
        board.undoMove(undoStates.back());
        undoStates.pop_back();
    }
    return variation;
}

Search::SearchResult searchRoot(Board& board,
                                int depth,
                                Search::SearchStats& stats) {
    Search::SearchResult result;
    result.completedDepth = depth;

    const Color currentColor = board.getSideToMove();
    std::vector<Move> moves = board.generateLegalMoves(currentColor);
    if (moves.empty()) {
        result.score = board.isInCheck(currentColor) ? -MATE_SCORE : 0;
        return result;
    }
    if (isDraw(board)) return result;

    int rootDepth = depth;
    int checkExtensionsRemaining = MAX_CHECK_EXTENSIONS;
    if (board.isInCheck(currentColor) && checkExtensionsRemaining > 0) {
        ++rootDepth;
        --checkExtensionsRemaining;
        ++stats.checkExtensions;
    }

    const std::uint64_t key = board.positionKey();
    const TranspositionEntry* entry = lookup(key);
    const std::optional<Move> tableMove = entry ? entry->bestMove : std::nullopt;
    orderMoves(board, moves, tableMove);

    int alpha = -SEARCH_INFINITY;
    constexpr int beta = SEARCH_INFINITY;
    int bestValue = -SEARCH_INFINITY;

    for (const Move& move : moves) {
        const UndoState undoState = board.makeMove(move);
        const int value = -negamaxImpl(
            board,
            rootDepth - 1,
            -beta,
            -alpha,
            1,
            checkExtensionsRemaining,
            stats);
        board.undoMove(undoState);

        if (value > bestValue) {
            bestValue = value;
            result.bestMove = move;
        }

        alpha = std::max(alpha, value);
    }

    result.score = bestValue;
    store(key,
          rootDepth,
          scoreToTranspositionTable(bestValue, 0),
          Bound::Exact,
          result.bestMove);
    result.principalVariation =
        extractPrincipalVariation(board, rootDepth + MAX_CHECK_EXTENSIONS);
    return result;
}

} // namespace

int Search::negamax(Board& board, int depth, int alpha, int beta) {
    if (depth < 0) {
        throw std::invalid_argument("Search depth cannot be negative");
    }

    SearchStats stats;
    return negamaxImpl(
        board, depth, alpha, beta, 0, MAX_CHECK_EXTENSIONS, stats);
}

std::optional<Move> Search::findBestMove(Board& board, int depth) {
    if (depth <= 0) {
        throw std::invalid_argument("Best-move search depth must be positive");
    }

    SearchStats stats;
    return searchRoot(board, depth, stats).bestMove;
}

Search::SearchResult Search::iterativeDeepening(Board& board, int maximumDepth) {
    if (maximumDepth <= 0) {
        throw std::invalid_argument("Maximum search depth must be positive");
    }

    clearTranspositionTable();

    SearchResult result;
    SearchStats cumulativeStats;

    for (int depth = 1; depth <= maximumDepth; ++depth) {
        SearchResult iteration = searchRoot(board, depth, cumulativeStats);
        result.bestMove = iteration.bestMove;
        result.score = iteration.score;
        result.completedDepth = depth;
        result.principalVariation = std::move(iteration.principalVariation);
    }

    result.stats = cumulativeStats;
    return result;
}

void Search::clearTranspositionTable() {
    for (TranspositionEntry& entry : transpositionTable) {
        entry = {};
    }
}
