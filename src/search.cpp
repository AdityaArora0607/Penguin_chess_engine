#include "search.h"

#include "evaluation.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {

constexpr int SEARCH_INFINITY = 1'000'000;
constexpr int MATE_SCORE = 900'000;
constexpr int MATE_THRESHOLD = MATE_SCORE - 10'000;
constexpr int MAX_QUIESCENCE_PLY = 32;
constexpr int MAX_CHECK_EXTENSIONS = 1;
constexpr int MAX_SEARCH_PLY = 128;
constexpr int ASPIRATION_WINDOW = 50;
constexpr int DELTA_MARGIN = 150;
constexpr std::size_t TABLE_BUCKET_COUNT = 1U << 16;
constexpr std::size_t TABLE_CLUSTER_SIZE = 4;

struct SearchControl {
    std::chrono::steady_clock::time_point deadline{};
    bool hasDeadline = false;
    const std::atomic_bool* externalStop = nullptr;
    int threadCount = 0;
    std::atomic_bool aborted{false};
};

thread_local SearchControl* activeSearchControl = nullptr;

bool searchWasStopped() {
    return activeSearchControl != nullptr &&
           activeSearchControl->aborted.load(std::memory_order_relaxed);
}

bool shouldStopSearch(const Search::SearchStats& stats, bool force = false) {
    if (activeSearchControl == nullptr) return false;
    if (!force && ((stats.nodes + stats.quiescenceNodes) & 1023U) != 0) {
        return searchWasStopped();
    }

    const bool externallyStopped =
        activeSearchControl->externalStop != nullptr &&
        activeSearchControl->externalStop->load(std::memory_order_relaxed);
    const bool outOfTime =
        activeSearchControl->hasDeadline &&
        std::chrono::steady_clock::now() >= activeSearchControl->deadline;
    if (externallyStopped || outOfTime) {
        activeSearchControl->aborted.store(true, std::memory_order_relaxed);
    }
    return searchWasStopped();
}

enum class Bound { Exact, Lower, Upper };

struct TranspositionEntry {
    std::uint64_t key = 0;
    int depth = -1;
    int value = 0;
    Bound bound = Bound::Exact;
    std::optional<Move> bestMove;
    std::uint8_t generation = 0;
    bool valid = false;
};

struct TranspositionCluster {
    std::array<TranspositionEntry, TABLE_CLUSTER_SIZE> entries;
};

thread_local std::array<TranspositionCluster, TABLE_BUCKET_COUNT>
    transpositionTable{};
thread_local std::uint8_t transpositionGeneration = 0;
thread_local std::array<std::array<std::optional<Move>, 2>, MAX_SEARCH_PLY>
    killerMoves;
thread_local std::array<std::array<std::array<int, 64>, 64>, 2>
    historyScores{};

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

int squareIndex(Square square) {
    return square.row * 8 + square.column;
}

Color opposite(Color color) {
    return color == Color::White ? Color::Black : Color::White;
}

TranspositionEntry* lookup(std::uint64_t key) {
    TranspositionCluster& cluster =
        transpositionTable[key % TABLE_BUCKET_COUNT];
    for (TranspositionEntry& entry : cluster.entries) {
        if (entry.valid && entry.key == key) return &entry;
    }
    return nullptr;
}

void store(std::uint64_t key,
           int depth,
           int value,
           Bound bound,
           const std::optional<Move>& bestMove) {
    TranspositionCluster& cluster =
        transpositionTable[key % TABLE_BUCKET_COUNT];
    TranspositionEntry* replacement = &cluster.entries[0];
    int lowestQuality = std::numeric_limits<int>::max();

    for (TranspositionEntry& entry : cluster.entries) {
        if (entry.valid && entry.key == key) {
            if (depth + 2 >= entry.depth || bound == Bound::Exact) {
                entry = {
                    key, depth, value, bound, bestMove,
                    transpositionGeneration, true
                };
            }
            return;
        }
        if (!entry.valid) {
            replacement = &entry;
            break;
        }

        const int age =
            static_cast<std::uint8_t>(transpositionGeneration - entry.generation);
        const int quality = entry.depth - age * 4;
        if (quality < lowestQuality) {
            lowestQuality = quality;
            replacement = &entry;
        }
    }

    *replacement = {
        key, depth, value, bound, bestMove, transpositionGeneration, true
    };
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

bool isDraw(const Board& board, bool nullMoveSubtree = false) {
    if (nullMoveSubtree) return board.isInsufficientMaterial();
    return board.isThreefoldRepetition() ||
           board.isFiftyMoveDraw() ||
           board.isInsufficientMaterial();
}

int evaluationForSideToMove(const Board& board) {
    const int whiteScore = Evaluation::evaluate(board);
    return board.getSideToMove() == Color::White ? whiteScore : -whiteScore;
}

bool isCapture(const Board& board, const Move& move) {
    if (!board.isEmpty(move.to)) return true;
    const Piece& movingPiece = board.getPiece(move.from);
    return movingPiece.type == PieceType::Pawn &&
           move.from.column != move.to.column &&
           board.getEnPassantTarget().has_value() &&
           move.to == *board.getEnPassantTarget();
}

Piece capturedPiece(const Board& board, const Move& move) {
    Piece victim = board.getPiece(move.to);
    const Piece& attacker = board.getPiece(move.from);
    if (victim.type == PieceType::None &&
        attacker.type == PieceType::Pawn &&
        move.from.column != move.to.column &&
        board.getEnPassantTarget().has_value() &&
        move.to == *board.getEnPassantTarget()) {
        victim = {opposite(attacker.color), PieceType::Pawn};
    }
    return victim;
}

bool isTacticalMove(const Board& board, const Move& move) {
    return isCapture(board, move) || move.promotion != PieceType::None;
}

using Position = std::array<std::array<Piece, 8>, 8>;

bool attacksTarget(const Position& position, Square from, Square target) {
    const Piece piece = position[from.row][from.column];
    if (piece.type == PieceType::None) return false;

    const int rowDifference = target.row - from.row;
    const int columnDifference = target.column - from.column;
    const int absoluteRow = std::abs(rowDifference);
    const int absoluteColumn = std::abs(columnDifference);

    if (piece.type == PieceType::Pawn) {
        const int direction = piece.color == Color::White ? -1 : 1;
        return rowDifference == direction && absoluteColumn == 1;
    }
    if (piece.type == PieceType::Knight) {
        return (absoluteRow == 2 && absoluteColumn == 1) ||
               (absoluteRow == 1 && absoluteColumn == 2);
    }
    if (piece.type == PieceType::King) {
        return std::max(absoluteRow, absoluteColumn) == 1;
    }

    const bool diagonal = absoluteRow == absoluteColumn && absoluteRow != 0;
    const bool straight =
        (rowDifference == 0) != (columnDifference == 0);
    if (piece.type == PieceType::Bishop && !diagonal) return false;
    if (piece.type == PieceType::Rook && !straight) return false;
    if (piece.type == PieceType::Queen && !diagonal && !straight) return false;

    const int rowStep = (rowDifference > 0) - (rowDifference < 0);
    const int columnStep = (columnDifference > 0) - (columnDifference < 0);
    Square square{from.row + rowStep, from.column + columnStep};
    while (square != target) {
        if (position[square.row][square.column].type != PieceType::None) {
            return false;
        }
        square = {square.row + rowStep, square.column + columnStep};
    }
    return true;
}

std::optional<Square> leastValuableAttacker(
    const Position& position, Square target, Color color) {
    std::optional<Square> best;
    int bestValue = std::numeric_limits<int>::max();
    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            const Piece piece = position[row][column];
            if (piece.type == PieceType::None || piece.color != color) continue;
            const Square from{row, column};
            const int value = materialValue(piece.type);
            if (value < bestValue && attacksTarget(position, from, target)) {
                best = from;
                bestValue = value;
            }
        }
    }
    return best;
}

// Static exchange evaluation estimates the material result if both sides keep
// recapturing on the destination square with their least valuable attacker.
int staticExchangeEvaluation(const Board& board, const Move& move) {
    Position position{};
    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            position[row][column] = board.getPiece({row, column});
        }
    }

    Piece movingPiece = position[move.from.row][move.from.column];
    const Piece victim = capturedPiece(board, move);
    std::array<int, 32> gain{};
    gain[0] = materialValue(victim.type);
    if (move.promotion != PieceType::None) {
        gain[0] += materialValue(move.promotion) - materialValue(PieceType::Pawn);
        movingPiece.type = move.promotion;
    }

    position[move.from.row][move.from.column] = {};
    if (victim.type == PieceType::Pawn && board.isEmpty(move.to) &&
        move.from.column != move.to.column) {
        position[move.from.row][move.to.column] = {};
    }
    position[move.to.row][move.to.column] = movingPiece;

    Color side = opposite(movingPiece.color);
    Piece pieceOnTarget = movingPiece;
    int depth = 0;
    while (depth + 1 < static_cast<int>(gain.size())) {
        const std::optional<Square> attacker =
            leastValuableAttacker(position, move.to, side);
        if (!attacker.has_value()) break;

        ++depth;
        gain[depth] = materialValue(pieceOnTarget.type) - gain[depth - 1];
        pieceOnTarget = position[attacker->row][attacker->column];
        position[attacker->row][attacker->column] = {};
        position[move.to.row][move.to.column] = pieceOnTarget;
        side = opposite(side);
    }

    while (depth > 0) {
        gain[depth - 1] = -std::max(-gain[depth - 1], gain[depth]);
        --depth;
    }
    return gain[0];
}

bool matchesKiller(const Move& move, int ply, int slot) {
    return ply < MAX_SEARCH_PLY && killerMoves[ply][slot].has_value() &&
           move == *killerMoves[ply][slot];
}

int historyScore(Color color, const Move& move) {
    return historyScores[color == Color::White ? 0 : 1]
                        [squareIndex(move.from)][squareIndex(move.to)];
}

void recordQuietCutoff(Color color, const Move& move, int ply, int depth) {
    if (ply < MAX_SEARCH_PLY && !matchesKiller(move, ply, 0)) {
        killerMoves[ply][1] = killerMoves[ply][0];
        killerMoves[ply][0] = move;
    }

    int& score = historyScores[color == Color::White ? 0 : 1]
                              [squareIndex(move.from)][squareIndex(move.to)];
    score = std::min(1'000'000, score + depth * depth);
}

void resetOrderingHeuristics() {
    for (auto& pair : killerMoves) pair = {};
    historyScores = {};
}

void addStats(Search::SearchStats& destination,
              const Search::SearchStats& source) {
    destination.nodes += source.nodes;
    destination.quiescenceNodes += source.quiescenceNodes;
    destination.transpositionTableHits += source.transpositionTableHits;
    destination.betaCutoffs += source.betaCutoffs;
    destination.checkExtensions += source.checkExtensions;
    destination.principalVariationResearches +=
        source.principalVariationResearches;
    destination.nullMoveCutoffs += source.nullMoveCutoffs;
    destination.lateMoveReductions += source.lateMoveReductions;
    destination.deltaPrunes += source.deltaPrunes;
}

void orderMoves(const Board& board,
                MoveList& moves,
                const std::optional<Move>& tableMove,
                int ply) {
    struct ScoredMove {
        int score = 0;
        Move move{};
    };

    MoveList ordered;
    std::array<ScoredMove, MoveList::capacity> goodTactical{};
    std::array<ScoredMove, MoveList::capacity> killers{};
    std::array<ScoredMove, MoveList::capacity> quiet{};
    std::array<ScoredMove, MoveList::capacity> badTactical{};
    std::size_t goodCount = 0;
    std::size_t killerCount = 0;
    std::size_t quietCount = 0;
    std::size_t badCount = 0;

    const Color color = board.getSideToMove();
    for (const Move& move : moves) {
        if (tableMove.has_value() && move == *tableMove) {
            ordered.push_back(move);
        } else if (isTacticalMove(board, move)) {
            const int see = staticExchangeEvaluation(board, move);
            if (see >= 0 || move.promotion != PieceType::None) {
                goodTactical[goodCount++] = {see, move};
            } else {
                badTactical[badCount++] = {see, move};
            }
        } else if (matchesKiller(move, ply, 0) || matchesKiller(move, ply, 1)) {
            killers[killerCount++] = {
                matchesKiller(move, ply, 0) ? 1 : 0, move
            };
        } else {
            quiet[quietCount++] = {historyScore(color, move), move};
        }
    }

    const auto scoreComparator = [](const ScoredMove& left,
                                    const ScoredMove& right) {
        return left.score > right.score;
    };
    std::stable_sort(goodTactical.begin(),
                     goodTactical.begin() + goodCount, scoreComparator);
    std::stable_sort(killers.begin(),
                     killers.begin() + killerCount, scoreComparator);
    std::stable_sort(quiet.begin(),
                     quiet.begin() + quietCount, scoreComparator);
    std::stable_sort(badTactical.begin(),
                     badTactical.begin() + badCount, scoreComparator);

    const auto appendScored = [&](const auto& source, std::size_t count) {
        for (std::size_t index = 0; index < count; ++index) {
            ordered.push_back(source[index].move);
        }
    };
    appendScored(goodTactical, goodCount);
    appendScored(killers, killerCount);
    appendScored(quiet, quietCount);
    appendScored(badTactical, badCount);
    moves = ordered;
}

bool hasNonPawnMaterial(const Board& board, Color color) {
    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            const Piece& piece = board.getPiece({row, column});
            if (piece.color == color &&
                piece.type != PieceType::None &&
                piece.type != PieceType::Pawn &&
                piece.type != PieceType::King) {
                return true;
            }
        }
    }
    return false;
}

int negamaxImpl(Board& board,
                int depth,
                int alpha,
                int beta,
                int ply,
                int checkExtensionsRemaining,
                bool allowNullMove,
                bool nullMoveSubtree,
                Search::SearchStats& stats);

int quiescence(Board& board,
               int alpha,
               int beta,
               int ply,
               int quiescencePly,
               Search::SearchStats& stats) {
    ++stats.quiescenceNodes;
    if (shouldStopSearch(stats)) return 0;
    const Color currentColor = board.getSideToMove();
    const bool inCheck = board.isInCheck(currentColor);
    MoveList moves = inCheck ?
        board.generateLegalMovesInPlace(currentColor) :
        board.generateLegalTacticalMovesInPlace(currentColor);
    if (inCheck && moves.empty()) return -MATE_SCORE + ply;
    if (isDraw(board)) return 0;
    if (quiescencePly >= MAX_QUIESCENCE_PLY) {
        return evaluationForSideToMove(board);
    }

    int standPat = -SEARCH_INFINITY;
    if (!inCheck) {
        standPat = evaluationForSideToMove(board);
        if (standPat >= beta) {
            ++stats.betaCutoffs;
            return standPat;
        }
        alpha = std::max(alpha, standPat);
    }

    orderMoves(board, moves, std::nullopt, ply);
    for (const Move& move : moves) {
        const bool candidateForDeltaPruning =
            !inCheck && move.promotion == PieceType::None &&
            standPat < MATE_THRESHOLD &&
            standPat + materialValue(capturedPiece(board, move).type) +
                DELTA_MARGIN < alpha;

        const UndoState undoState = board.makeMove(move);
        if (candidateForDeltaPruning &&
            !board.isInCheck(board.getSideToMove())) {
            board.undoMove(undoState);
            ++stats.deltaPrunes;
            continue;
        }

        const int score = -quiescence(
            board, -beta, -alpha, ply + 1, quiescencePly + 1, stats);
        board.undoMove(undoState);
        if (searchWasStopped()) return 0;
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
                bool allowNullMove,
                bool nullMoveSubtree,
                Search::SearchStats& stats) {
    ++stats.nodes;
    if (shouldStopSearch(stats)) return 0;
    const Color currentColor = board.getSideToMove();
    if (isDraw(board, nullMoveSubtree)) return 0;

    const bool inCheck = board.isInCheck(currentColor);
    if (inCheck && checkExtensionsRemaining > 0) {
        ++depth;
        --checkExtensionsRemaining;
        ++stats.checkExtensions;
    }
    if (depth <= 0) return quiescence(board, alpha, beta, ply, 0, stats);

    const int alphaOriginal = alpha;
    const int betaOriginal = beta;
    const std::uint64_t key = board.positionKey();
    std::optional<Move> tableMove;
    if (TranspositionEntry* entry = lookup(key)) {
        tableMove = entry->bestMove;
        if (entry->depth >= depth) {
            ++stats.transpositionTableHits;
            const int tableValue = scoreFromTranspositionTable(entry->value, ply);
            if (entry->bound == Bound::Exact) return tableValue;
            if (entry->bound == Bound::Lower) alpha = std::max(alpha, tableValue);
            if (entry->bound == Bound::Upper) beta = std::min(beta, tableValue);
            if (alpha >= beta) return tableValue;
        }
    }

    if (allowNullMove && !inCheck && depth >= 3 &&
        beta < MATE_THRESHOLD && beta > -MATE_THRESHOLD &&
        hasNonPawnMaterial(board, currentColor) &&
        evaluationForSideToMove(board) >= beta) {
        const int reduction = 2 + depth / 4;
        const NullUndoState undoState = board.makeNullMove();
        const int value = -negamaxImpl(
            board,
            std::max(0, depth - 1 - reduction),
            -beta,
            -beta + 1,
            ply + 1,
            checkExtensionsRemaining,
            false,
            true,
            stats);
        board.undoNullMove(undoState);
        if (searchWasStopped()) return 0;
        if (value >= beta) {
            ++stats.nullMoveCutoffs;
            ++stats.betaCutoffs;
            store(key, depth, scoreToTranspositionTable(value, ply),
                  Bound::Lower, tableMove);
            return value;
        }
    }

    MoveList moves = board.generateLegalMovesInPlace(currentColor);
    if (moves.empty()) return inCheck ? -MATE_SCORE + ply : 0;
    orderMoves(board, moves, tableMove, ply);

    int bestValue = -SEARCH_INFINITY;
    std::optional<Move> bestMove;
    for (std::size_t moveIndex = 0; moveIndex < moves.size(); ++moveIndex) {
        const Move& move = moves[moveIndex];
        const bool quietMove = !isTacticalMove(board, move);
        const UndoState undoState = board.makeMove(move);
        const bool givesCheck = board.isInCheck(board.getSideToMove());
        int value;

        if (moveIndex == 0) {
            value = -negamaxImpl(board, depth - 1, -beta, -alpha, ply + 1,
                checkExtensionsRemaining, true, nullMoveSubtree, stats);
        } else {
            int searchedDepth = depth - 1;
            const bool reduce = depth >= 3 && moveIndex >= 4 && quietMove &&
                                !inCheck && !givesCheck;
            if (reduce) {
                const int reduction = 1 + (depth >= 6 && moveIndex >= 8 ? 1 : 0);
                searchedDepth = std::max(0, searchedDepth - reduction);
                ++stats.lateMoveReductions;
            }

            value = -negamaxImpl(board, searchedDepth, -alpha - 1, -alpha,
                ply + 1, checkExtensionsRemaining, true,
                nullMoveSubtree, stats);

            if (reduce && value > alpha) {
                value = -negamaxImpl(board, depth - 1, -alpha - 1, -alpha,
                    ply + 1, checkExtensionsRemaining, true,
                    nullMoveSubtree, stats);
                ++stats.principalVariationResearches;
            }
            if (value > alpha && value < beta) {
                value = -negamaxImpl(board, depth - 1, -beta, -alpha,
                    ply + 1, checkExtensionsRemaining, true,
                    nullMoveSubtree, stats);
                ++stats.principalVariationResearches;
            }
        }
        board.undoMove(undoState);
        if (searchWasStopped()) return 0;

        if (value > bestValue) {
            bestValue = value;
            bestMove = move;
        }
        alpha = std::max(alpha, value);
        if (alpha >= beta) {
            ++stats.betaCutoffs;
            if (quietMove) recordQuietCutoff(currentColor, move, ply, depth);
            break;
        }
    }

    Bound bound = Bound::Exact;
    if (bestValue <= alphaOriginal) bound = Bound::Upper;
    else if (bestValue >= betaOriginal) bound = Bound::Lower;
    store(key, depth, scoreToTranspositionTable(bestValue, ply), bound, bestMove);
    return bestValue;
}

std::vector<Move> extractPrincipalVariation(Board& board, int maximumLength) {
    std::vector<Move> variation;
    std::vector<UndoState> undoStates;
    for (int ply = 0; ply < maximumLength; ++ply) {
        const TranspositionEntry* entry = lookup(board.positionKey());
        if (entry == nullptr || !entry->bestMove.has_value()) break;
        const MoveList legalMoves =
            board.generateLegalMovesInPlace(board.getSideToMove());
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
                                int alpha,
                                int beta,
                                bool useParallelSearch,
                                Search::SearchStats& stats) {
    Search::SearchResult result;
    result.completedDepth = depth;
    const Color currentColor = board.getSideToMove();
    MoveList moves = board.generateLegalMovesInPlace(currentColor);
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

    const int alphaOriginal = alpha;
    const int betaOriginal = beta;
    const std::uint64_t key = board.positionKey();
    const TranspositionEntry* entry = lookup(key);
    const std::optional<Move> tableMove = entry ? entry->bestMove : std::nullopt;
    orderMoves(board, moves, tableMove, 0);

    int bestValue = -SEARCH_INFINITY;
    std::vector<Move> parallelPrincipalVariation;

    const Move& firstMove = moves[0];
    const UndoState firstUndo = board.makeMove(firstMove);
    const int firstValue = -negamaxImpl(
        board, rootDepth - 1, -beta, -alpha, 1,
        checkExtensionsRemaining, true, false, stats);
    board.undoMove(firstUndo);
    if (searchWasStopped()) return result;
    bestValue = firstValue;
    result.bestMove = firstMove;
    alpha = std::max(alpha, firstValue);

    const bool parallel =
        useParallelSearch && rootDepth >= 6 && moves.size() >= 4 &&
        alpha < beta &&
        (activeSearchControl == nullptr ||
         activeSearchControl->threadCount != 1);

    if (parallel) {
        SearchControl* const searchControl = activeSearchControl;
        std::atomic<std::size_t> nextMove{1};
        std::atomic<int> sharedAlpha{alpha};
        std::atomic<int> sharedBest{bestValue};
        std::atomic<bool> cutoff{false};
        std::mutex resultMutex;
        const unsigned availableThreads = activeSearchControl != nullptr &&
                activeSearchControl->threadCount > 0 ?
            static_cast<unsigned>(activeSearchControl->threadCount) :
            std::max(1U, std::thread::hardware_concurrency());
        const std::size_t workerCount = std::min<std::size_t>(
            {moves.size() - 1,
             static_cast<std::size_t>(std::max(1U, availableThreads - 1)),
             64U});
        std::vector<std::thread> workers;
        workers.reserve(workerCount);

        for (std::size_t worker = 0; worker < workerCount; ++worker) {
            workers.emplace_back([&] {
                activeSearchControl = searchControl;
                resetOrderingHeuristics();
                Search::SearchStats localStats;

                while (!cutoff.load(std::memory_order_relaxed)) {
                    const std::size_t moveIndex =
                        nextMove.fetch_add(1, std::memory_order_relaxed);
                    if (moveIndex >= moves.size()) break;

                    Board localBoard = board;
                    const Move move = moves[moveIndex];
                    const int localAlpha =
                        sharedAlpha.load(std::memory_order_relaxed);
                    const UndoState undoState = localBoard.makeMove(move);
                    int value = -negamaxImpl(
                        localBoard, rootDepth - 1,
                        -localAlpha - 1, -localAlpha, 1,
                        checkExtensionsRemaining, true, false, localStats);

                    if (searchWasStopped()) {
                        localBoard.undoMove(undoState);
                        break;
                    }

                    if (value > localAlpha && value < beta) {
                        value = -negamaxImpl(
                            localBoard, rootDepth - 1,
                            -beta, -localAlpha, 1,
                            checkExtensionsRemaining, true, false, localStats);
                        ++localStats.principalVariationResearches;
                    }

                    if (searchWasStopped()) {
                        localBoard.undoMove(undoState);
                        break;
                    }

                    std::vector<Move> candidateVariation;
                    if (value > localAlpha) {
                        candidateVariation.push_back(move);
                        std::vector<Move> childVariation =
                            extractPrincipalVariation(
                                localBoard,
                                rootDepth + MAX_CHECK_EXTENSIONS - 1);
                        candidateVariation.insert(
                            candidateVariation.end(),
                            childVariation.begin(), childVariation.end());
                    }
                    localBoard.undoMove(undoState);

                    int observed = sharedAlpha.load(std::memory_order_relaxed);
                    while (value > observed &&
                           !sharedAlpha.compare_exchange_weak(
                               observed, value,
                               std::memory_order_relaxed)) {
                    }

                    int previousBest =
                        sharedBest.load(std::memory_order_relaxed);
                    bool becameBest = false;
                    while (value > previousBest) {
                        if (sharedBest.compare_exchange_weak(
                                previousBest, value,
                                std::memory_order_relaxed)) {
                            becameBest = true;
                            break;
                        }
                    }
                    if (becameBest) {
                        std::lock_guard lock(resultMutex);
                        if (value >=
                            sharedBest.load(std::memory_order_relaxed)) {
                            result.bestMove = move;
                            parallelPrincipalVariation =
                                std::move(candidateVariation);
                        }
                    }
                    if (value >= beta) {
                        cutoff.store(true, std::memory_order_relaxed);
                    }
                }

                std::lock_guard lock(resultMutex);
                addStats(stats, localStats);
            });
        }
        for (std::thread& worker : workers) worker.join();
        bestValue = sharedBest.load(std::memory_order_relaxed);
        alpha = std::max(alpha, sharedAlpha.load(std::memory_order_relaxed));
    } else {
        for (std::size_t moveIndex = 1; moveIndex < moves.size(); ++moveIndex) {
        const Move& move = moves[moveIndex];
        const UndoState undoState = board.makeMove(move);
        int value = -negamaxImpl(
            board, rootDepth - 1, -alpha - 1, -alpha, 1,
            checkExtensionsRemaining, true, false, stats);
        if (searchWasStopped()) {
            board.undoMove(undoState);
            break;
        }
        if (value > alpha && value < beta) {
            value = -negamaxImpl(
                board, rootDepth - 1, -beta, -alpha, 1,
                checkExtensionsRemaining, true, false, stats);
            ++stats.principalVariationResearches;
        }
        board.undoMove(undoState);
        if (searchWasStopped()) break;

        if (value > bestValue) {
            bestValue = value;
            result.bestMove = move;
        }
        alpha = std::max(alpha, value);
        if (alpha >= beta) break;
        }
    }

    if (searchWasStopped()) return result;

    result.score = bestValue;
    Bound bound = Bound::Exact;
    if (bestValue <= alphaOriginal) bound = Bound::Upper;
    else if (bestValue >= betaOriginal) bound = Bound::Lower;
    store(key, rootDepth, scoreToTranspositionTable(bestValue, 0),
          bound, result.bestMove);
    result.principalVariation = parallelPrincipalVariation.empty() ?
        extractPrincipalVariation(board, rootDepth + MAX_CHECK_EXTENSIONS) :
        std::move(parallelPrincipalVariation);
    return result;
}

} // namespace

int Search::negamax(Board& board, int depth, int alpha, int beta) {
    if (depth < 0) throw std::invalid_argument("Search depth cannot be negative");
    SearchStats stats;
    resetOrderingHeuristics();
    return negamaxImpl(board, depth, alpha, beta, 0,
        MAX_CHECK_EXTENSIONS, true, false, stats);
}

std::optional<Move> Search::findBestMove(Board& board, int depth) {
    if (depth <= 0) {
        throw std::invalid_argument("Best-move search depth must be positive");
    }
    SearchStats stats;
    resetOrderingHeuristics();
    return searchRoot(board, depth, -SEARCH_INFINITY,
                      SEARCH_INFINITY, depth >= 6, stats).bestMove;
}

Search::SearchResult Search::iterativeDeepening(Board& board, int maximumDepth) {
    SearchLimits limits;
    limits.maximumDepth = maximumDepth;
    return iterativeDeepening(board, limits);
}

Search::SearchResult Search::iterativeDeepening(
    Board& board, const SearchLimits& limits) {
    if (limits.maximumDepth <= 0) {
        throw std::invalid_argument("Maximum search depth must be positive");
    }

    SearchControl control;
    control.externalStop = limits.stopRequested;
    control.threadCount = limits.threadCount;
    if (limits.moveTime.count() > 0) {
        control.hasDeadline = true;
        control.deadline =
            std::chrono::steady_clock::now() + limits.moveTime;
    }

    SearchControl* previousControl = activeSearchControl;
    activeSearchControl = &control;
    struct ControlRestorer {
        SearchControl*& slot;
        SearchControl* previous;
        ~ControlRestorer() { slot = previous; }
    } restorer{activeSearchControl, previousControl};

    clearTranspositionTable();
    resetOrderingHeuristics();
    SearchResult result;
    SearchStats cumulativeStats;
    int previousScore = 0;

    for (int depth = 1; depth <= limits.maximumDepth; ++depth) {
        if (shouldStopSearch(cumulativeStats, true)) break;
        int window = ASPIRATION_WINDOW;
        int alpha = depth == 1 ? -SEARCH_INFINITY : previousScore - window;
        int beta = depth == 1 ? SEARCH_INFINITY : previousScore + window;
        SearchResult iteration;

        while (true) {
            iteration = searchRoot(
                board, depth, alpha, beta,
                (limits.moveTime.count() > 0 ? depth >= 6 :
                 depth == limits.maximumDepth) && depth >= 6,
                cumulativeStats);
            if (searchWasStopped()) break;
            if (iteration.score <= alpha && alpha > -SEARCH_INFINITY) {
                window *= 2;
                alpha = std::max(-SEARCH_INFINITY, previousScore - window);
                continue;
            }
            if (iteration.score >= beta && beta < SEARCH_INFINITY) {
                window *= 2;
                beta = std::min(SEARCH_INFINITY, previousScore + window);
                continue;
            }
            break;
        }

        if (searchWasStopped()) break;

        result.bestMove = iteration.bestMove;
        result.score = iteration.score;
        result.completedDepth = depth;
        result.principalVariation = std::move(iteration.principalVariation);
        previousScore = result.score;
    }

    if (!result.bestMove.has_value()) {
        const MoveList legalMoves =
            board.generateLegalMovesInPlace(board.getSideToMove());
        if (!legalMoves.empty()) result.bestMove = legalMoves.front();
    }
    result.stats = cumulativeStats;
    return result;
}

void Search::clearTranspositionTable() {
    for (TranspositionCluster& cluster : transpositionTable) {
        for (TranspositionEntry& entry : cluster.entries) entry = {};
    }
    ++transpositionGeneration;
}
