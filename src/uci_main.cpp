#include "board.h"
#include "move_input.h"
#include "search.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

std::string moveToUci(const Move& move) {
    std::string text =
        move.from.toChessNotation() + move.to.toChessNotation();
    switch (move.promotion) {
    case PieceType::Queen: text += 'q'; break;
    case PieceType::Rook: text += 'r'; break;
    case PieceType::Bishop: text += 'b'; break;
    case PieceType::Knight: text += 'n'; break;
    case PieceType::Pawn:
    case PieceType::King:
    case PieceType::None:
        break;
    }
    return text;
}

std::vector<std::string> split(const std::string& line) {
    std::istringstream stream(line);
    std::vector<std::string> tokens;
    for (std::string token; stream >> token;) tokens.push_back(token);
    return tokens;
}

std::optional<long long> integerAfter(
    const std::vector<std::string>& tokens, const std::string& name) {
    const auto match = std::find(tokens.begin(), tokens.end(), name);
    if (match == tokens.end() || std::next(match) == tokens.end()) {
        return std::nullopt;
    }
    try {
        return std::stoll(*std::next(match));
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

class UciEngine {
public:
    ~UciEngine() { stopSearch(); }

    int run() {
        std::ios::sync_with_stdio(false);
        std::cin.tie(nullptr);

        for (std::string line; std::getline(std::cin, line);) {
            const std::vector<std::string> tokens = split(line);
            if (tokens.empty()) continue;
            const std::string& command = tokens.front();

            if (command == "uci") {
                send("id name Penguin Chess Engine");
                send("id author Aditya Arora");
                send("option name Threads type spin default 1 min 1 max 64");
                send("option name Move Overhead type spin default 50 min 0 max 5000");
                send("option name Default Depth type spin default 10 min 1 max 64");
                send("uciok");
            } else if (command == "isready") {
                send("readyok");
            } else if (command == "setoption") {
                setOption(tokens);
            } else if (command == "ucinewgame") {
                stopSearch();
                board_.setInitialPosition();
                Search::clearTranspositionTable();
            } else if (command == "position") {
                stopSearch();
                try {
                    setPosition(tokens);
                } catch (const std::exception& error) {
                    send(std::string("info string position error: ") + error.what());
                }
            } else if (command == "go") {
                startSearch(tokens);
            } else if (command == "stop") {
                stopSearch();
            } else if (command == "quit") {
                stopSearch();
                return 0;
            }
        }

        stopSearch();
        return 0;
    }

private:
    void send(const std::string& message) {
        std::lock_guard lock(outputMutex_);
        std::cout << message << std::endl;
    }

    void setOption(const std::vector<std::string>& tokens) {
        const auto nameMarker =
            std::find(tokens.begin(), tokens.end(), "name");
        const auto valueMarker =
            std::find(tokens.begin(), tokens.end(), "value");
        if (nameMarker == tokens.end() || valueMarker == tokens.end() ||
            std::next(valueMarker) == tokens.end() || nameMarker >= valueMarker) {
            return;
        }

        std::string name;
        for (auto iterator = std::next(nameMarker);
             iterator != valueMarker; ++iterator) {
            if (!name.empty()) name += ' ';
            name += *iterator;
        }

        try {
            const int value = std::stoi(*std::next(valueMarker));
            if (name == "Threads") {
                threads_ = std::clamp(value, 1, 64);
            } else if (name == "Move Overhead") {
                moveOverheadMs_ = std::clamp(value, 0, 5000);
            } else if (name == "Default Depth") {
                defaultDepth_ = std::clamp(value, 1, 64);
            }
        } catch (const std::exception&) {
            send("info string ignored invalid option value");
        }
    }

    void setPosition(const std::vector<std::string>& tokens) {
        if (tokens.size() < 2) {
            throw std::invalid_argument("missing startpos or fen");
        }

        Board candidate;
        std::size_t index = 1;
        if (tokens[index] == "startpos") {
            candidate.setInitialPosition();
            ++index;
        } else if (tokens[index] == "fen") {
            if (tokens.size() < index + 7) {
                throw std::invalid_argument("FEN requires six fields");
            }
            std::string fen;
            for (std::size_t field = 0; field < 6; ++field) {
                if (!fen.empty()) fen += ' ';
                fen += tokens[index + 1 + field];
            }
            candidate.loadFEN(fen);
            index += 7;
        } else {
            throw std::invalid_argument("expected startpos or fen");
        }

        if (index < tokens.size()) {
            if (tokens[index] != "moves") {
                throw std::invalid_argument("expected moves after position");
            }
            ++index;
            for (; index < tokens.size(); ++index) {
                const std::optional<Move> move =
                    MoveInput::parseLegal(candidate, tokens[index]);
                if (!move.has_value()) {
                    throw std::invalid_argument(
                        "illegal UCI move " + tokens[index]);
                }
                candidate.makeMove(*move);
            }
        }
        board_ = std::move(candidate);
    }

    std::chrono::milliseconds allocateTime(
        const std::vector<std::string>& tokens) const {
        if (const auto moveTime = integerAfter(tokens, "movetime")) {
            return std::chrono::milliseconds(
                std::max<long long>(1, *moveTime - moveOverheadMs_));
        }

        const bool white = board_.getSideToMove() == Color::White;
        const auto remaining = integerAfter(tokens, white ? "wtime" : "btime");
        if (!remaining.has_value()) return std::chrono::milliseconds{0};
        const long long increment =
            integerAfter(tokens, white ? "winc" : "binc").value_or(0);
        const long long movesToGo =
            std::max<long long>(1, integerAfter(tokens, "movestogo").value_or(30));
        const long long usable = std::max<long long>(1, *remaining - moveOverheadMs_);
        long long budget = usable / movesToGo + increment * 3 / 4;
        budget = std::clamp<long long>(budget, 1, std::max<long long>(1, usable / 3));
        return std::chrono::milliseconds{budget};
    }

    void startSearch(const std::vector<std::string>& tokens) {
        stopSearch();
        stopRequested_.store(false, std::memory_order_relaxed);

        const std::chrono::milliseconds moveTime = allocateTime(tokens);
        const bool infinite =
            std::find(tokens.begin(), tokens.end(), "infinite") != tokens.end();
        const std::optional<long long> requestedDepth = integerAfter(tokens, "depth");
        const int maximumDepth = requestedDepth.has_value() ?
            std::clamp<int>(static_cast<int>(*requestedDepth), 1, 64) :
            (moveTime.count() > 0 || infinite ? 64 : defaultDepth_);
        const int threadCount = threads_;

        Board searchBoard = board_;
        searchThread_ = std::thread(
            [this, searchBoard = std::move(searchBoard), maximumDepth,
             moveTime, infinite, threadCount]() mutable {
                try {
                    const auto searchStart = std::chrono::steady_clock::now();
                    Search::SearchLimits limits;
                    limits.maximumDepth = maximumDepth;
                    limits.threadCount = threadCount;
                    limits.moveTime = infinite ?
                        std::chrono::milliseconds{0} : moveTime;
                    limits.stopRequested = &stopRequested_;

                    const Search::SearchResult result =
                        Search::iterativeDeepening(searchBoard, limits);
                    const auto elapsed = std::max<std::int64_t>(
                        1, std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - searchStart)
                               .count());
                    const std::uint64_t nodes =
                        result.stats.nodes + result.stats.quiescenceNodes;
                    std::ostringstream information;
                    information << "info depth " << result.completedDepth;
                    if (std::abs(result.score) >= 890'000) {
                        const int distance =
                            (900'000 - std::abs(result.score) + 1) / 2;
                        information << " score mate "
                                    << (result.score < 0 ? -distance : distance);
                    } else {
                        information << " score cp " << result.score;
                    }
                    information << " nodes " << nodes
                                << " time " << elapsed
                                << " nps " << nodes * 1000 / elapsed;
                    if (!result.principalVariation.empty()) {
                        information << " pv";
                        for (const Move& move : result.principalVariation) {
                            information << ' ' << moveToUci(move);
                        }
                    }
                    send(information.str());
                    send(result.bestMove.has_value() ?
                        "bestmove " + moveToUci(*result.bestMove) :
                        "bestmove 0000");
                } catch (const std::exception& error) {
                    send(std::string("info string search error: ") + error.what());
                    send("bestmove 0000");
                }
            });
    }

    void stopSearch() {
        if (!searchThread_.joinable()) return;
        stopRequested_.store(true, std::memory_order_relaxed);
        searchThread_.join();
    }

    Board board_;
    std::atomic_bool stopRequested_{false};
    std::thread searchThread_;
    std::mutex outputMutex_;
    int threads_ = 1;
    int moveOverheadMs_ = 50;
    int defaultDepth_ = 10;
};

} // namespace

int main() {
    UciEngine engine;
    return engine.run();
}
