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
    int row;
    int column;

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
    Color getSideToMove() const;
    std::optional<Square> getEnPassantTarget() const;
    std::uint32_t getHalfmoveClock() const;
    std::uint32_t getFullmoveNumber() const;
    bool hasKingSideCastlingRight(Color color) const;
    bool hasQueenSideCastlingRight(Color color) const;
    std::uint64_t positionKey() const;
    const std::vector<std::uint64_t>& getPositionHistory() const;
    bool isThreefoldRepetition() const;
    bool isFiftyMoveDraw() const;
    bool isInsufficientMaterial() const;

    bool isSquareAttacked(Square square, Color attackingColor) const;
    bool isInCheck(Color color) const;
    std::vector<Move> generateLegalMoves(Color color) const;
    bool isCheckmate(Color color) const;
    bool isStalemate(Color color) const;
    std::uint64_t perft(int depth);

    void printBoard() const;
    bool isEmpty(Square square) const; 
    std::string moveToChessNotation(const Move& move) const;




    std::vector<Move> generateKnightMoves(Square from) const; 
    std::vector<Move> generateKingMoves(Square from) const; 
    std::vector<Move> generateBishopMoves(Square from) const;
    std::vector<Move> generateQueenMoves(Square from) const;
    std::vector<Move> generateRookMoves(Square from) const;
    std::vector<Move> generatePawnMoves(Square from) const;

    std::vector<Move> generateWhiteMoves() const;
    std::vector<Move> generateBlackMoves() const;

private:
    std::vector<Move> generateMoves(Color color) const;
    bool isPathClear(Square from, Square to) const;
    bool canCastleKingSide(Color color) const;
    bool canCastleQueenSide(Color color) const;
    void updateCastlingRights(const Move& move, Piece movingPiece, Piece capturedPiece);
    void setPieceUnchecked(Square square, Piece piece);

    std::array<std::array<Piece, 8>, 8> board_state;
    Color sideToMove = Color::White;
    std::optional<Square> enPassantTarget;
    bool whiteCanCastleKingSide = true;
    bool whiteCanCastleQueenSide = true;
    bool blackCanCastleKingSide = true;
    bool blackCanCastleQueenSide = true;
    std::uint32_t halfmoveClock = 0;
    std::uint32_t fullmoveNumber = 1;
    std::vector<std::uint64_t> positionHistory;
};
