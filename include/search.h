#pragma once

#include "board.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace Search {

struct SearchStats {
    std::uint64_t nodes = 0;
    std::uint64_t quiescenceNodes = 0;
    std::uint64_t transpositionTableHits = 0;
    std::uint64_t betaCutoffs = 0;
    std::uint64_t checkExtensions = 0;
    std::uint64_t principalVariationResearches = 0;
    std::uint64_t nullMoveCutoffs = 0;
    std::uint64_t lateMoveReductions = 0;
    std::uint64_t deltaPrunes = 0;
};

struct SearchResult {
    std::optional<Move> bestMove;
    int score = 0;
    int completedDepth = 0;
    std::vector<Move> principalVariation;
    SearchStats stats;
};

int negamax(Board& board, int depth, int alpha, int beta);
std::optional<Move> findBestMove(Board& board, int depth);
SearchResult iterativeDeepening(Board& board, int maximumDepth);
void clearTranspositionTable();

} // namespace Search
