#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

enum class Color {
    White,
    Black
};

enum class PieceType {
    None,
    Pawn,
    Knight,
    Bishop,
    Rook,
    Queen,
    King
};

struct Piece {
    Color color = Color::White;
    PieceType type = PieceType::None;
};

struct Square {
    int row = 0;
    int column = 0;

    constexpr Square() = default;
    constexpr Square(int row, int column) : row(row), column(column) {}
    explicit Square(const std::string& notation);

    bool isValid() const;
    bool operator==(const Square&) const = default;
    std::string toChessNotation() const;
    static Square fromChessNotation(const std::string& notation);
};

struct Move {
    Square from;
    Square to;
    PieceType promotion = PieceType::None;

    bool isValid() const; 
    bool operator==(const Move&) const; 
};

class MoveList {
public:
    static constexpr std::size_t capacity = 256;
    using value_type = Move;
    using iterator = std::array<Move, capacity>::iterator;
    using const_iterator = std::array<Move, capacity>::const_iterator;

    [[nodiscard]] bool empty() const { return size_ == 0; }
    [[nodiscard]] std::size_t size() const { return size_; }

    Move& operator[](std::size_t index) { return moves_[index]; }
    const Move& operator[](std::size_t index) const { return moves_[index]; }
    Move& front() { return moves_[0]; }
    const Move& front() const { return moves_[0]; }
    Move& back() { return moves_[size_ - 1]; }
    const Move& back() const { return moves_[size_ - 1]; }

    iterator begin() { return moves_.begin(); }
    iterator end() { return moves_.begin() + static_cast<std::ptrdiff_t>(size_); }
    const_iterator begin() const { return moves_.begin(); }
    const_iterator end() const {
        return moves_.begin() + static_cast<std::ptrdiff_t>(size_);
    }

    void push_back(const Move& move);
    void clear() { size_ = 0; }

    template <typename Iterator>
    void append(Iterator first, Iterator last) {
        while (first != last) {
            push_back(*first);
            ++first;
        }
    }

private:
    std::array<Move, capacity> moves_{};
    std::size_t size_ = 0;
};

struct UndoState {
    Move move;
    Piece movingPiece;
    Piece capturedPiece;
    Square capturedSquare;
    Color previousSideToMove;
    std::optional<Square> previousEnPassantTarget;
    bool previousWhiteCanCastleKingSide;
    bool previousWhiteCanCastleQueenSide;
    bool previousBlackCanCastleKingSide;
    bool previousBlackCanCastleQueenSide;
    std::uint32_t previousHalfmoveClock;
    std::uint32_t previousFullmoveNumber;
    std::size_t previousPositionHistorySize;
    std::uint64_t previousPositionKey;
};

struct NullUndoState {
    Color previousSideToMove;
    std::optional<Square> previousEnPassantTarget;
    std::uint32_t previousHalfmoveClock;
    std::uint32_t previousFullmoveNumber;
    std::uint64_t previousPositionKey;
};

class Board {
public:
    Board();

    void setInitialPosition();
    void loadFEN(const std::string& fen);

    const Piece& getPiece(Square square) const;
    void setPiece(Square square, Piece piece);
    UndoState makeMove(const Move& move);
    void undoMove(const UndoState& undoState);
    NullUndoState makeNullMove();
    void undoNullMove(const NullUndoState& undoState);
    Color getSideToMove() const;
    std::optional<Square> getEnPassantTarget() const;
    std::uint32_t getHalfmoveClock() const;
    std::uint32_t getFullmoveNumber() const;
    bool hasKingSideCastlingRight(Color color) const;
    bool hasQueenSideCastlingRight(Color color) const;
    std::uint64_t positionKey() const;
    std::uint64_t pawnStructureKey() const;
    int incrementalMiddleEvaluation() const;
    int incrementalEndEvaluation() const;
    int gamePhase() const;
    const std::vector<std::uint64_t>& getPositionHistory() const;
    bool isThreefoldRepetition() const;
    bool isFiftyMoveDraw() const;
    bool isInsufficientMaterial() const;

    bool isSquareAttacked(Square square, Color attackingColor) const;
    bool isInCheck(Color color) const;
    MoveList generateLegalMoves(Color color) const;
    MoveList generateLegalMovesInPlace(Color color);
    MoveList generateLegalTacticalMovesInPlace(Color color);
    bool isCheckmate(Color color) const;
    bool isStalemate(Color color) const;
    std::uint64_t perft(int depth);

    void printBoard() const;
    bool isEmpty(Square square) const; 
    std::string moveToChessNotation(const Move& move) const;




    MoveList generateKnightMoves(Square from) const;
    MoveList generateKingMoves(Square from) const;
    MoveList generateBishopMoves(Square from) const;
    MoveList generateQueenMoves(Square from) const;
    MoveList generateRookMoves(Square from) const;
    MoveList generatePawnMoves(Square from) const;

    MoveList generateWhiteMoves() const;
    MoveList generateBlackMoves() const;

private:
    MoveList generateMoves(Color color, bool tacticalOnly = false) const;
    bool isPathClear(Square from, Square to) const;
    bool canCastleKingSide(Color color) const;
    bool canCastleQueenSide(Color color) const;
    void updateCastlingRights(const Move& move, Piece movingPiece, Piece capturedPiece);
    void setPieceUnchecked(Square square, Piece piece);
    std::uint64_t calculatePositionKey() const;
    std::uint64_t positionStateKey() const;
    void rebuildDerivedState();

    std::array<std::array<Piece, 8>, 8> board_state;
    Color sideToMove = Color::White;
    std::optional<Square> enPassantTarget;
    bool whiteCanCastleKingSide = true;
    bool whiteCanCastleQueenSide = true;
    bool blackCanCastleKingSide = true;
    bool blackCanCastleQueenSide = true;
    std::uint32_t halfmoveClock = 0;
    std::uint32_t fullmoveNumber = 1;
    std::uint64_t positionHash = 0;
    std::uint64_t pawnStructureHash = 0;
    std::array<std::uint64_t, 12> pieceBitboards{};
    std::array<std::uint64_t, 2> colorOccupancy{};
    std::uint64_t allOccupancy = 0;
    int incrementalMiddleScore = 0;
    int incrementalEndScore = 0;
    int incrementalPhase = 0;
    std::vector<std::uint64_t> positionHistory;
};
