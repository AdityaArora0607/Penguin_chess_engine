#include "board.h"

#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>

Square::Square(const std::string& notation)
    : Square(fromChessNotation(notation)) {}

bool Square::isValid() const {
    return row >= 0 && row < 8 && column >= 0 && column < 8;
}

bool Board::isEmpty(Square square) const{
    return getPiece(square).type == PieceType::None; 
}

std::string Board::moveToChessNotation(const Move& move) const {
    const Piece& piece = getPiece(move.from);

    if (piece.type == PieceType::None) {
        throw std::invalid_argument("A move must start on an occupied square");
    }

    const auto pieceLetter = [](PieceType type) -> char {
        switch (type) {
        case PieceType::Knight: return 'N';
        case PieceType::Bishop: return 'B';
        case PieceType::Rook: return 'R';
        case PieceType::Queen: return 'Q';
        case PieceType::King: return 'K';
        case PieceType::Pawn:
        case PieceType::None:
            return '\0';
        }
        return '\0';
    };

    const bool isCastling =
        piece.type == PieceType::King &&
        move.from.row == move.to.row &&
        (move.to.column - move.from.column == 2 ||
         move.to.column - move.from.column == -2);
    const bool isEnPassantCapture =
        piece.type == PieceType::Pawn &&
        move.from.column != move.to.column &&
        isEmpty(move.to) &&
        enPassantTarget.has_value() &&
        move.to == *enPassantTarget;
    const bool isCapture = !isEmpty(move.to) || isEnPassantCapture;

    std::string notation;

    if (isCastling) {
        notation = move.to.column > move.from.column ? "O-O" : "O-O-O";
    } else {
        const char letter = pieceLetter(piece.type);

        if (letter != '\0') {
            notation += letter;
        } else if (isCapture) {
            notation += static_cast<char>('a' + move.from.column);
        }

        if (isCapture) {
            notation += 'x';
        }

        notation += move.to.toChessNotation();

        if (move.promotion != PieceType::None) {
            notation += '=';
            notation += pieceLetter(move.promotion);
        }
    }

    Board simulatedBoard = *this;
    simulatedBoard.sideToMove = piece.color;
    simulatedBoard.makeMove(move);

    const Color opponent = piece.color == Color::White ? Color::Black : Color::White;
    if (simulatedBoard.isCheckmate(opponent)) {
        notation += '#';
    } else if (simulatedBoard.isInCheck(opponent)) {
        notation += '+';
    }

    return notation;
}

std::string Square::toChessNotation() const {
    if (!isValid()) {
        throw std::out_of_range("Square is outside the board");
    }

    return {static_cast<char>('a' + column), static_cast<char>('8' - row)};
}

Square Square::fromChessNotation(const std::string& notation) {
    if (notation.size() != 2 ||
        notation[0] < 'a' || notation[0] > 'h' ||
        notation[1] < '1' || notation[1] > '8') {
        throw std::invalid_argument("Invalid chess square notation");
    }

    return {
        '8' - notation[1],
        notation[0] - 'a',
    };
}

namespace {

char pieceToCharacter(const Piece& piece) {
    if (piece.type == PieceType::None) {
        return '.';
    }

    char character = '?';

    switch (piece.type) {
    case PieceType::Pawn:
        character = 'P';
        break;
    case PieceType::Knight:
        character = 'N';
        break;
    case PieceType::Bishop:
        character = 'B';
        break;
    case PieceType::Rook:
        character = 'R';
        break;
    case PieceType::Queen:
        character = 'Q';
        break;
    case PieceType::King:
        character = 'K';
        break;
    case PieceType::None:
        break;
    }

    if (piece.color == Color::Black) {
        character += 'a' - 'A';
    }

    return character;
}

bool canMoveTo(const Piece& movingPiece, const Piece& destinationPiece) {
    return destinationPiece.type == PieceType::None ||
           (destinationPiece.color != movingPiece.color &&
            destinationPiece.type != PieceType::King);
}

std::uint64_t mixedKey(std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

} // namespace

Board::Board() {
    setInitialPosition();
}

void Board::setInitialPosition() {
    for (auto& row : board_state) {
        for (auto& piece : row) {
            piece = {};
        }
    }

    for (int column = 0; column < 8; ++column) {
        board_state[1][column] = {Color::Black, PieceType::Pawn};
    }

    for (int column = 0; column < 8; ++column) {
        board_state[6][column] = {Color::White, PieceType::Pawn};
    }

    const std::array<PieceType, 8> back_rank = {
        PieceType::Rook,
        PieceType::Knight,
        PieceType::Bishop,
        PieceType::Queen,
        PieceType::King,
        PieceType::Bishop,
        PieceType::Knight,
        PieceType::Rook,
    };

    for (int column = 0; column < 8; ++column) {
        board_state[0][column] = {Color::Black, back_rank[column]};
    }

    for (int column = 0; column < 8; ++column) {
        board_state[7][column] = {Color::White, back_rank[column]};
    }

    sideToMove = Color::White;
    whiteCanCastleKingSide = true;
    whiteCanCastleQueenSide = true;
    blackCanCastleKingSide = true;
    blackCanCastleQueenSide = true;
    enPassantTarget.reset();
    halfmoveClock = 0;
    fullmoveNumber = 1;
    positionHistory = {positionKey()};
}

void Board::loadFEN(const std::string& fen) {
    std::istringstream fenStream(fen);
    std::string placementField;
    std::string activeColorField;
    std::string castlingField;
    std::string enPassantField;
    std::string halfmoveField;
    std::string fullmoveField;
    std::string extraField;

    if (!(fenStream >> placementField >> activeColorField >> castlingField >>
          enPassantField >> halfmoveField >> fullmoveField) ||
        (fenStream >> extraField)) {
        throw std::invalid_argument("FEN must contain exactly six fields");
    }

    Board parsedBoard;
    for (auto& row : parsedBoard.board_state) {
        for (auto& piece : row) {
            piece = {};
        }
    }

    int row = 0;
    int column = 0;
    int whiteKingCount = 0;
    int blackKingCount = 0;

    for (const char character : placementField) {
        if (character == '/') {
            if (column != 8 || row >= 7) {
                throw std::invalid_argument("Invalid FEN rank width");
            }
            ++row;
            column = 0;
            continue;
        }

        if (character >= '1' && character <= '8') {
            column += character - '0';
            if (column > 8) {
                throw std::invalid_argument("FEN rank contains too many squares");
            }
            continue;
        }

        if (column >= 8) {
            throw std::invalid_argument("FEN rank contains too many pieces");
        }

        const Color color = character >= 'A' && character <= 'Z' ?
            Color::White : Color::Black;
        PieceType type = PieceType::None;

        switch (character) {
        case 'P': case 'p': type = PieceType::Pawn; break;
        case 'N': case 'n': type = PieceType::Knight; break;
        case 'B': case 'b': type = PieceType::Bishop; break;
        case 'R': case 'r': type = PieceType::Rook; break;
        case 'Q': case 'q': type = PieceType::Queen; break;
        case 'K': case 'k': type = PieceType::King; break;
        default:
            throw std::invalid_argument("Invalid piece character in FEN");
        }

        parsedBoard.board_state[row][column] = {color, type};
        ++column;

        if (type == PieceType::King) {
            if (color == Color::White) {
                ++whiteKingCount;
            } else {
                ++blackKingCount;
            }
        }
    }

    if (row != 7 || column != 8) {
        throw std::invalid_argument("FEN must describe exactly eight ranks");
    }

    if (whiteKingCount != 1 || blackKingCount != 1) {
        throw std::invalid_argument("FEN must contain exactly one king of each color");
    }

    if (activeColorField == "w") {
        parsedBoard.sideToMove = Color::White;
    } else if (activeColorField == "b") {
        parsedBoard.sideToMove = Color::Black;
    } else {
        throw std::invalid_argument("Invalid active color in FEN");
    }

    parsedBoard.whiteCanCastleKingSide = false;
    parsedBoard.whiteCanCastleQueenSide = false;
    parsedBoard.blackCanCastleKingSide = false;
    parsedBoard.blackCanCastleQueenSide = false;

    if (castlingField != "-") {
        for (const char right : castlingField) {
            bool* flag = nullptr;
            switch (right) {
            case 'K': flag = &parsedBoard.whiteCanCastleKingSide; break;
            case 'Q': flag = &parsedBoard.whiteCanCastleQueenSide; break;
            case 'k': flag = &parsedBoard.blackCanCastleKingSide; break;
            case 'q': flag = &parsedBoard.blackCanCastleQueenSide; break;
            default:
                throw std::invalid_argument("Invalid castling rights in FEN");
            }

            if (*flag) {
                throw std::invalid_argument("Duplicate castling right in FEN");
            }
            *flag = true;
        }
    }

    if (enPassantField == "-") {
        parsedBoard.enPassantTarget.reset();
    } else {
        const Square target{enPassantField};
        const bool validRank =
            enPassantField[1] == '3' || enPassantField[1] == '6';
        const bool matchesSideToMove =
            (parsedBoard.sideToMove == Color::White && enPassantField[1] == '6') ||
            (parsedBoard.sideToMove == Color::Black && enPassantField[1] == '3');

        if (!validRank || !matchesSideToMove) {
            throw std::invalid_argument("Invalid en-passant target in FEN");
        }
        parsedBoard.enPassantTarget = target;
    }

    const auto parseCounter = [](const std::string& field,
                                 std::uint32_t minimum,
                                 const char* name) {
        std::istringstream counterStream(field);
        unsigned long long value = 0;
        char trailingCharacter = '\0';

        if (!(counterStream >> value) ||
            (counterStream >> trailingCharacter) ||
            value < minimum ||
            value > std::numeric_limits<std::uint32_t>::max()) {
            throw std::invalid_argument(std::string("Invalid ") + name + " in FEN");
        }

        return static_cast<std::uint32_t>(value);
    };

    parsedBoard.halfmoveClock = parseCounter(halfmoveField, 0, "half-move clock");
    parsedBoard.fullmoveNumber = parseCounter(fullmoveField, 1, "full-move number");
    parsedBoard.positionHistory = {parsedBoard.positionKey()};

    *this = parsedBoard;
}

void Board::printBoard() const {
    for (int row = 0; row < 8; ++row) {
        std::cout << 8 - row << "  ";

        for (int column = 0; column < 8; ++column) {
            std::cout << pieceToCharacter(board_state[row][column]) << ' ';
        }

        std::cout << '\n';
    }

    std::cout << "\n   a b c d e f g h\n";
}



const Piece& Board::getPiece(Square square) const {
    if (!square.isValid()) {
        throw std::out_of_range("Square is outside the board");
    }

    return board_state[square.row][square.column];
}

void Board::setPiece(Square square, Piece piece) {
    setPieceUnchecked(square, piece);
    positionHistory = {positionKey()};
}

void Board::setPieceUnchecked(Square square, Piece piece) {
    if (!square.isValid()) {
        throw std::out_of_range("Square is outside the board");
    }

    board_state[square.row][square.column] = piece;
}

bool Board::isPathClear(Square from, Square to) const {
    const int rowStep = (to.row > from.row) - (to.row < from.row);
    const int columnStep = (to.column > from.column) - (to.column < from.column);

    Square square{from.row + rowStep, from.column + columnStep};

    while (square != to) {
        if (!isEmpty(square)) {
            return false;
        }

        square = {square.row + rowStep, square.column + columnStep};
    }

    return true;
}

bool Board::isSquareAttacked(Square square, Color attackingColor) const {
    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            const Square from{row, column};
            const Piece& piece = getPiece(from);

            if (piece.type == PieceType::None || piece.color != attackingColor) {
                continue;
            }

            const int rowDifference = square.row - from.row;
            const int columnDifference = square.column - from.column;
            const int absoluteRowDifference = rowDifference < 0 ? -rowDifference : rowDifference;
            const int absoluteColumnDifference = columnDifference < 0 ? -columnDifference : columnDifference;

            switch (piece.type) {
            case PieceType::Pawn: {
                const int direction = piece.color == Color::White ? -1 : 1;
                if (rowDifference == direction && absoluteColumnDifference == 1) {
                    return true;
                }
                break;
            }
            case PieceType::Knight:
                if ((absoluteRowDifference == 2 && absoluteColumnDifference == 1) ||
                    (absoluteRowDifference == 1 && absoluteColumnDifference == 2)) {
                    return true;
                }
                break;
            case PieceType::Bishop:
                if (absoluteRowDifference == absoluteColumnDifference &&
                    isPathClear(from, square)) {
                    return true;
                }
                break;
            case PieceType::Rook:
                if ((rowDifference == 0 || columnDifference == 0) &&
                    (rowDifference != 0 || columnDifference != 0) &&
                    isPathClear(from, square)) {
                    return true;
                }
                break;
            case PieceType::Queen:
                if (((absoluteRowDifference == absoluteColumnDifference) ||
                     rowDifference == 0 || columnDifference == 0) &&
                    (rowDifference != 0 || columnDifference != 0) &&
                    isPathClear(from, square)) {
                    return true;
                }
                break;
            case PieceType::King:
                if (absoluteRowDifference <= 1 && absoluteColumnDifference <= 1 &&
                    (absoluteRowDifference != 0 || absoluteColumnDifference != 0)) {
                    return true;
                }
                break;
            case PieceType::None:
                break;
            }
        }
    }

    return false;
}

bool Board::isInCheck(Color color) const {
    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            const Square square{row, column};
            const Piece& piece = getPiece(square);

            if (piece.type == PieceType::King && piece.color == color) {
                const Color opponent = color == Color::White ? Color::Black : Color::White;
                return isSquareAttacked(square, opponent);
            }
        }
    }

    throw std::logic_error("Board does not contain a king");
}

bool Board::canCastleKingSide(Color color) const {
    const int row = color == Color::White ? 7 : 0;
    const bool rightsAvailable = color == Color::White ?
        whiteCanCastleKingSide : blackCanCastleKingSide;
    const Color opponent = color == Color::White ? Color::Black : Color::White;

    return rightsAvailable &&
           getPiece({row, 4}).type == PieceType::King &&
           getPiece({row, 4}).color == color &&
           getPiece({row, 7}).type == PieceType::Rook &&
           getPiece({row, 7}).color == color &&
           isEmpty({row, 5}) &&
           isEmpty({row, 6}) &&
           !isSquareAttacked({row, 4}, opponent) &&
           !isSquareAttacked({row, 5}, opponent) &&
           !isSquareAttacked({row, 6}, opponent);
}

bool Board::canCastleQueenSide(Color color) const {
    const int row = color == Color::White ? 7 : 0;
    const bool rightsAvailable = color == Color::White ?
        whiteCanCastleQueenSide : blackCanCastleQueenSide;
    const Color opponent = color == Color::White ? Color::Black : Color::White;

    return rightsAvailable &&
           getPiece({row, 4}).type == PieceType::King &&
           getPiece({row, 4}).color == color &&
           getPiece({row, 0}).type == PieceType::Rook &&
           getPiece({row, 0}).color == color &&
           isEmpty({row, 1}) &&
           isEmpty({row, 2}) &&
           isEmpty({row, 3}) &&
           !isSquareAttacked({row, 4}, opponent) &&
           !isSquareAttacked({row, 3}, opponent) &&
           !isSquareAttacked({row, 2}, opponent);
}

void Board::updateCastlingRights(const Move& move, Piece movingPiece, Piece capturedPiece) {
    if (movingPiece.type == PieceType::King) {
        if (movingPiece.color == Color::White) {
            whiteCanCastleKingSide = false;
            whiteCanCastleQueenSide = false;
        } else {
            blackCanCastleKingSide = false;
            blackCanCastleQueenSide = false;
        }
    }

    if (movingPiece.type == PieceType::Rook) {
        if (move.from == Square{7, 0}) whiteCanCastleQueenSide = false;
        if (move.from == Square{7, 7}) whiteCanCastleKingSide = false;
        if (move.from == Square{0, 0}) blackCanCastleQueenSide = false;
        if (move.from == Square{0, 7}) blackCanCastleKingSide = false;
    }

    if (capturedPiece.type == PieceType::Rook) {
        if (move.to == Square{7, 0}) whiteCanCastleQueenSide = false;
        if (move.to == Square{7, 7}) whiteCanCastleKingSide = false;
        if (move.to == Square{0, 0}) blackCanCastleQueenSide = false;
        if (move.to == Square{0, 7}) blackCanCastleKingSide = false;
    }
}

UndoState Board::makeMove(const Move& move) {
    if (!move.isValid()) {
        throw std::invalid_argument("Move has invalid squares");
    }

    const Piece movingPiece = getPiece(move.from);

    if (movingPiece.type == PieceType::None) {
        throw std::invalid_argument("Move must start on an occupied square");
    }

    if (movingPiece.color != sideToMove) {
        throw std::invalid_argument("It is not that color's turn");
    }

    const Piece destinationPiece = getPiece(move.to);

    if (destinationPiece.type != PieceType::None &&
        destinationPiece.color == movingPiece.color) {
        throw std::invalid_argument("Cannot move onto a friendly piece");
    }

    if (destinationPiece.type == PieceType::King) {
        throw std::invalid_argument("Kings cannot be captured");
    }

    const bool validPromotionPiece =
        move.promotion == PieceType::Queen ||
        move.promotion == PieceType::Rook ||
        move.promotion == PieceType::Bishop ||
        move.promotion == PieceType::Knight;
    const bool reachesPromotionRank =
        movingPiece.type == PieceType::Pawn &&
        (move.to.row == 0 || move.to.row == 7);

    if (reachesPromotionRank && !validPromotionPiece) {
        throw std::invalid_argument("Pawn promotion piece is required");
    }

    if (!reachesPromotionRank && move.promotion != PieceType::None) {
        throw std::invalid_argument("Only a pawn on its final rank can promote");
    }

    const bool isEnPassantCapture =
        movingPiece.type == PieceType::Pawn &&
        move.from.column != move.to.column &&
        destinationPiece.type == PieceType::None &&
        enPassantTarget.has_value() &&
        move.to == *enPassantTarget;

    if (movingPiece.type == PieceType::Pawn &&
        move.from.column != move.to.column &&
        destinationPiece.type == PieceType::None &&
        !isEnPassantCapture) {
        throw std::invalid_argument("Pawn diagonal move requires a capture");
    }

    const Square capturedSquare = isEnPassantCapture ?
        Square{move.from.row, move.to.column} : move.to;
    const Piece capturedPiece = getPiece(capturedSquare);

    const UndoState undoState{
        move,
        movingPiece,
        capturedPiece,
        capturedSquare,
        sideToMove,
        enPassantTarget,
        whiteCanCastleKingSide,
        whiteCanCastleQueenSide,
        blackCanCastleKingSide,
        blackCanCastleQueenSide,
        halfmoveClock,
        fullmoveNumber,
        positionHistory.size(),
    };

    std::optional<Square> nextEnPassantTarget;
    const int pawnRowDifference = move.to.row - move.from.row;

    if (movingPiece.type == PieceType::Pawn &&
        (pawnRowDifference == 2 || pawnRowDifference == -2)) {
        nextEnPassantTarget = Square{
            (move.from.row + move.to.row) / 2,
            move.from.column
        };
    }

    updateCastlingRights(move, movingPiece, capturedPiece);

    if (isEnPassantCapture) {
        setPieceUnchecked({move.from.row, move.to.column}, {});
    }

    if (reachesPromotionRank) {
        setPieceUnchecked(move.to, {movingPiece.color, move.promotion});
    } else {
        setPieceUnchecked(move.to, movingPiece);
    }
    setPieceUnchecked(move.from, {});

    if (movingPiece.type == PieceType::King &&
        move.from.row == move.to.row &&
        (move.to.column - move.from.column == 2 ||
         move.to.column - move.from.column == -2)) {
        if (move.to.column > move.from.column) {
            setPieceUnchecked({move.from.row, 5}, getPiece({move.from.row, 7}));
            setPieceUnchecked({move.from.row, 7}, {});
        } else {
            setPieceUnchecked({move.from.row, 3}, getPiece({move.from.row, 0}));
            setPieceUnchecked({move.from.row, 0}, {});
        }
    }

    enPassantTarget = nextEnPassantTarget;

    if (movingPiece.type == PieceType::Pawn ||
        capturedPiece.type != PieceType::None) {
        halfmoveClock = 0;
    } else {
        ++halfmoveClock;
    }

    if (sideToMove == Color::Black) {
        ++fullmoveNumber;
    }

    sideToMove = sideToMove == Color::White ? Color::Black : Color::White;
    positionHistory.push_back(positionKey());

    return undoState;
}

void Board::undoMove(const UndoState& undoState) {
    const Move& move = undoState.move;

    if (undoState.movingPiece.type == PieceType::King &&
        move.from.row == move.to.row &&
        (move.to.column - move.from.column == 2 ||
         move.to.column - move.from.column == -2)) {
        if (move.to.column > move.from.column) {
            setPieceUnchecked({move.from.row, 7}, getPiece({move.from.row, 5}));
            setPieceUnchecked({move.from.row, 5}, {});
        } else {
            setPieceUnchecked({move.from.row, 0}, getPiece({move.from.row, 3}));
            setPieceUnchecked({move.from.row, 3}, {});
        }
    }

    setPieceUnchecked(move.from, undoState.movingPiece);
    setPieceUnchecked(move.to, {});
    setPieceUnchecked(undoState.capturedSquare, undoState.capturedPiece);

    sideToMove = undoState.previousSideToMove;
    enPassantTarget = undoState.previousEnPassantTarget;
    whiteCanCastleKingSide = undoState.previousWhiteCanCastleKingSide;
    whiteCanCastleQueenSide = undoState.previousWhiteCanCastleQueenSide;
    blackCanCastleKingSide = undoState.previousBlackCanCastleKingSide;
    blackCanCastleQueenSide = undoState.previousBlackCanCastleQueenSide;
    halfmoveClock = undoState.previousHalfmoveClock;
    fullmoveNumber = undoState.previousFullmoveNumber;
    positionHistory.resize(undoState.previousPositionHistorySize);
}

Color Board::getSideToMove() const {
    return sideToMove;
}

std::optional<Square> Board::getEnPassantTarget() const {
    return enPassantTarget;
}

std::uint32_t Board::getHalfmoveClock() const {
    return halfmoveClock;
}

std::uint32_t Board::getFullmoveNumber() const {
    return fullmoveNumber;
}

bool Board::hasKingSideCastlingRight(Color color) const {
    return color == Color::White ?
        whiteCanCastleKingSide : blackCanCastleKingSide;
}

bool Board::hasQueenSideCastlingRight(Color color) const {
    return color == Color::White ?
        whiteCanCastleQueenSide : blackCanCastleQueenSide;
}

std::uint64_t Board::positionKey() const {
    std::uint64_t key = 0;

    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            const Piece& piece = board_state[row][column];
            if (piece.type == PieceType::None) {
                continue;
            }

            const std::uint64_t squareIndex = row * 8 + column;
            const std::uint64_t pieceIndex =
                static_cast<std::uint64_t>(piece.type) - 1 +
                (piece.color == Color::Black ? 6 : 0);
            key ^= mixedKey(1 + pieceIndex * 64 + squareIndex);
        }
    }

    if (sideToMove == Color::Black) key ^= mixedKey(1'000);
    if (whiteCanCastleKingSide) key ^= mixedKey(1'001);
    if (whiteCanCastleQueenSide) key ^= mixedKey(1'002);
    if (blackCanCastleKingSide) key ^= mixedKey(1'003);
    if (blackCanCastleQueenSide) key ^= mixedKey(1'004);

    bool enPassantCapturePossible = false;
    if (enPassantTarget.has_value()) {
        const int pawnRow = enPassantTarget->row +
            (sideToMove == Color::White ? 1 : -1);
        for (const int offset : {-1, 1}) {
            const Square pawnSquare{pawnRow, enPassantTarget->column + offset};
            if (!pawnSquare.isValid()) continue;
            const Piece& piece = board_state[pawnSquare.row][pawnSquare.column];
            if (piece.type == PieceType::Pawn && piece.color == sideToMove) {
                enPassantCapturePossible = true;
            }
        }
    }

    if (enPassantTarget.has_value() && enPassantCapturePossible) {
        key ^= mixedKey(1'100 + enPassantTarget->row * 8 +
                        enPassantTarget->column);
    }

    return key;
}

const std::vector<std::uint64_t>& Board::getPositionHistory() const {
    return positionHistory;
}

bool Board::isThreefoldRepetition() const {
    const std::uint64_t currentKey = positionKey();
    int occurrences = 0;

    for (auto iterator = positionHistory.rbegin();
         iterator != positionHistory.rend(); ++iterator) {
        if (*iterator == currentKey && ++occurrences >= 3) {
            return true;
        }
    }
    return false;
}

bool Board::isFiftyMoveDraw() const {
    return halfmoveClock >= 100;
}

bool Board::isInsufficientMaterial() const {
    int whiteKnights = 0;
    int blackKnights = 0;
    std::vector<Square> whiteBishops;
    std::vector<Square> blackBishops;

    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            const Piece& piece = board_state[row][column];
            switch (piece.type) {
            case PieceType::Pawn:
            case PieceType::Rook:
            case PieceType::Queen:
                return false;
            case PieceType::Knight:
                piece.color == Color::White ? ++whiteKnights : ++blackKnights;
                break;
            case PieceType::Bishop:
                (piece.color == Color::White ? whiteBishops : blackBishops)
                    .push_back({row, column});
                break;
            case PieceType::King:
            case PieceType::None:
                break;
            }
        }
    }

    const int whiteMinors = whiteKnights + static_cast<int>(whiteBishops.size());
    const int blackMinors = blackKnights + static_cast<int>(blackBishops.size());

    if (whiteMinors == 0 && blackMinors == 0) return true;
    if (whiteMinors == 1 && blackMinors == 0) return true;
    if (whiteMinors == 0 && blackMinors == 1) return true;

    if (whiteKnights == 0 && blackKnights == 0 &&
        whiteBishops.size() == 1 && blackBishops.size() == 1) {
        const Square whiteBishop = whiteBishops.front();
        const Square blackBishop = blackBishops.front();
        return (whiteBishop.row + whiteBishop.column) % 2 ==
               (blackBishop.row + blackBishop.column) % 2;
    }

    return false;
}



bool Move::isValid() const {
    const bool promotionIsValid =
        promotion == PieceType::None ||
        promotion == PieceType::Queen ||
        promotion == PieceType::Rook ||
        promotion == PieceType::Bishop ||
        promotion == PieceType::Knight;

    return to.isValid() && from.isValid() && to != from && promotionIsValid;
}

bool Move::operator==(const Move& other) const {
    return from == other.from &&
           to == other.to &&
           promotion == other.promotion;
}


std::vector<Move> Board::generateKnightMoves(Square from) const {
    const Piece& knight = getPiece(from); 
    std::vector<Move> moves; 

    if (knight.type != PieceType::Knight){
        return moves; 
    }
    
    const std::array<Square, 8> offsets = {
        {{-2, 1}, {2, -1}, 
        {2, 1}, {1, 2},
        {1, -2}, {-1, 2},
        {-1, -2}, {-2, -1}
    } 
};

for(const Square& offset : offsets){
    Square to{
        from.row + offset.row, from.column + offset.column
    }; 
    if(!to.isValid()){
        continue; 
    }
    const Piece& destination = getPiece(to);
    if(!canMoveTo(knight, destination)){
        continue; 
    }
    moves.push_back({from, to}); 
}
return moves; 
}


std::vector<Move> Board::generateKingMoves(Square from) const{
    const Piece& king = getPiece(from); 
    std::vector<Move> moves; 
    if(king.type != PieceType::King){
        return moves; 
    }

    const std::array<Square, 8> offsets = {{
        {1, 0}, {-1, 0}, 
        {0, 1}, {0, -1}, 
        {1, 1}, {-1, -1}, 
        {-1, 1}, {1, -1}
    }}; 

    for(const Square& offset : offsets){
    Square to{
        from.row + offset.row, from.column + offset.column
    }; 
    if(!to.isValid()){
        continue; 
    }
    const Piece& destination = getPiece(to);
    if(!canMoveTo(king, destination)){
        continue; 
    }
    moves.push_back({from, to}); 
}

    if (canCastleKingSide(king.color)) {
        moves.push_back({from, {from.row, 6}});
    }

    if (canCastleQueenSide(king.color)) {
        moves.push_back({from, {from.row, 2}});
    }

return moves; 
}

std::vector<Move> Board::generateBishopMoves(Square from) const {
    std::vector<Move> moves; 
    const Piece& bishop = getPiece(from); 
    if(bishop.type != PieceType::Bishop){
        return moves; 
    }

    const std::array<Square, 4> offsets = {{
        {1, 1}, {-1, 1}, 
        {1, -1}, {-1, -1}
    }}; 

    for (const Square& offset : offsets){
        for(int i =1; i <8; i++){
            Square to = {from.row + i*offset.row, from.column + i*offset.column}; 
            if(!to.isValid()){
                break; 
            }
            const Piece& destination = getPiece(to);
            if (destination.type != PieceType::None) {
                if (destination.color != bishop.color &&
                    destination.type != PieceType::King) {
                    moves.push_back({from, to});
                }
                break;
            }
            moves.push_back({from, to});
        }
        
    }
    return moves; 
}

std::vector<Move> Board::generateQueenMoves(Square from) const {
    std::vector<Move> moves; 
    const Piece& queen = getPiece(from); 
    if(queen.type != PieceType::Queen){
        return moves; 
    }

    const std::array<Square, 8> offsets = {{
        {1, 1}, {-1, 1}, 
        {1, -1}, {-1, -1}, 
        {0, 1}, {0, -1}, 
        {1, 0}, {-1, 0}
    }}; 

    for (const Square& offset : offsets){
        for(int i =1; i <8; i++){
            Square to = {from.row + i*offset.row, from.column + i*offset.column}; 
            if(!to.isValid()){
                break; 
            }
            const Piece& destination = getPiece(to);
            if (destination.type != PieceType::None) {
                if (destination.color != queen.color &&
                    destination.type != PieceType::King) {
                    moves.push_back({from, to});
                }
                break;
            }
            moves.push_back({from, to});
        }
        
    }
    return moves; 
}


std::vector<Move> Board::generateRookMoves(Square from) const {
    std::vector<Move> moves; 
    const Piece& rook = getPiece(from); 
    if(rook.type != PieceType::Rook){
        return moves; 
    }

    const std::array<Square, 4> offsets = {{
        {0, 1}, {0, -1}, 
        {1, 0}, {-1, 0}
    }}; 

    for (const Square& offset : offsets){
        for(int i =1; i <8; i++){
            Square to = {from.row + i*offset.row, from.column + i*offset.column}; 
            if(!to.isValid()){
                break; 
            }
            const Piece& destination = getPiece(to);
            if (destination.type != PieceType::None) {
                if (destination.color != rook.color &&
                    destination.type != PieceType::King) {
                    moves.push_back({from, to});
                }
                break;
            }
            moves.push_back({from, to});
        }
        
    }
    return moves; 
}

std::vector<Move> Board::generatePawnMoves(Square from) const {
    std::vector<Move> moves;
    const Piece& pawn = getPiece(from);

    if (pawn.type != PieceType::Pawn) {
        return moves;
    }

    const int direction = pawn.color == Color::White ? -1 : 1;
    const int startingRow = pawn.color == Color::White ? 6 : 1;

    const auto addPawnMove = [&](Square to) {
        if (to.row == 0 || to.row == 7) {
            for (const PieceType promotion : {
                     PieceType::Queen,
                     PieceType::Rook,
                     PieceType::Bishop,
                     PieceType::Knight}) {
                moves.push_back({from, to, promotion});
            }
        } else {
            moves.push_back({from, to});
        }
    };

    Square oneForward{
        from.row + direction,
        from.column
    };

    if (oneForward.isValid() && isEmpty(oneForward)) {
        addPawnMove(oneForward);

        Square twoForward{
            from.row + 2 * direction,
            from.column
        };

        if (from.row == startingRow &&
            twoForward.isValid() &&
            isEmpty(twoForward)) {
            addPawnMove(twoForward);
        }
    }

    for (const int columnOffset : {-1, 1}) {
        Square captureSquare{
            from.row + direction,
            from.column + columnOffset
        };

        if (!captureSquare.isValid()) {
            continue;
        }

        const Piece& destination = getPiece(captureSquare);

        const bool capturesEnemy =
            destination.type != PieceType::None &&
            destination.color != pawn.color &&
            destination.type != PieceType::King;
        const bool capturesEnPassant =
            destination.type == PieceType::None &&
            enPassantTarget.has_value() &&
            captureSquare == *enPassantTarget;

        if (capturesEnemy || capturesEnPassant) {
            addPawnMove(captureSquare);
        }
    }

    return moves;
}

std::vector<Move> Board::generateWhiteMoves() const {
    return generateMoves(Color::White);
}

std::vector<Move> Board::generateBlackMoves() const {
    return generateMoves(Color::Black);
}

std::vector<Move> Board::generateMoves(Color color) const {
    std::vector<Move> moves;

    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            const Square from{row, column};
            const Piece& piece = getPiece(from);

            if (piece.type == PieceType::None || piece.color != color) {
                continue;
            }

            std::vector<Move> pieceMoves;

            switch (piece.type) {
            case PieceType::Pawn:
                pieceMoves = generatePawnMoves(from);
                break;
            case PieceType::Knight:
                pieceMoves = generateKnightMoves(from);
                break;
            case PieceType::Bishop:
                pieceMoves = generateBishopMoves(from);
                break;
            case PieceType::Rook:
                pieceMoves = generateRookMoves(from);
                break;
            case PieceType::Queen:
                pieceMoves = generateQueenMoves(from);
                break;
            case PieceType::King:
                pieceMoves = generateKingMoves(from);
                break;
            case PieceType::None:
                break;
            }

            moves.insert(moves.end(), pieceMoves.begin(), pieceMoves.end());
        }
    }

    return moves;
}

std::vector<Move> Board::generateLegalMoves(Color color) const {
    std::vector<Move> legalMoves;

    for (const Move& move : generateMoves(color)) {
        Board simulatedBoard = *this;
        simulatedBoard.sideToMove = color;
        simulatedBoard.makeMove(move);

        if (!simulatedBoard.isInCheck(color)) {
            legalMoves.push_back(move);
        }
    }

    return legalMoves;
}

bool Board::isCheckmate(Color color) const {
    return isInCheck(color) && generateLegalMoves(color).empty();
}

bool Board::isStalemate(Color color) const {
    return !isInCheck(color) && generateLegalMoves(color).empty();
}

std::uint64_t Board::perft(int depth) {
    if (depth < 0) {
        throw std::invalid_argument("Perft depth cannot be negative");
    }

    if (depth == 0) {
        return 1;
    }

    const std::vector<Move> moves = generateLegalMoves(sideToMove);
    std::uint64_t nodes = 0;

    for (const Move& move : moves) {
        const UndoState undoState = makeMove(move);
        nodes += perft(depth - 1);
        undoMove(undoState);
    }

    return nodes;
}
