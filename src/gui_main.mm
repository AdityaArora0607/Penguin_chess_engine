#import <Cocoa/Cocoa.h>

#include "board.h"
#include "search.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr int ENGINE_DEPTH = 10;
constexpr CGFloat DASHBOARD_WIDTH = 340.0;

using Clock = std::chrono::steady_clock;

struct MoveStatistic {
    int moveNumber;
    Color color;
    std::string notation;
    double seconds;
    std::uint64_t regularNodes;
    std::uint64_t quiescenceNodes;
    double nodesPerSecond;
    bool engineMove;
};

Color opposite(Color color) {
    return color == Color::White ? Color::Black : Color::White;
}

NSString* pieceSymbol(const Piece& piece) {
    if (piece.type == PieceType::None) return @"";

    if (piece.color == Color::White) {
        switch (piece.type) {
        case PieceType::Pawn: return @"♙";
        case PieceType::Knight: return @"♘";
        case PieceType::Bishop: return @"♗";
        case PieceType::Rook: return @"♖";
        case PieceType::Queen: return @"♕";
        case PieceType::King: return @"♔";
        case PieceType::None: return @"";
        }
    }

    switch (piece.type) {
    case PieceType::Pawn: return @"♟";
    case PieceType::Knight: return @"♞";
    case PieceType::Bishop: return @"♝";
    case PieceType::Rook: return @"♜";
    case PieceType::Queen: return @"♛";
    case PieceType::King: return @"♚";
    case PieceType::None: return @"";
    }
    return @"";
}

NSString* colorName(Color color) {
    return color == Color::White ? @"White" : @"Black";
}

std::string addThousandsSeparators(std::uint64_t value) {
    std::string digits = std::to_string(value);
    for (std::ptrdiff_t position = static_cast<std::ptrdiff_t>(digits.size()) - 3;
         position > 0;
         position -= 3) {
        digits.insert(static_cast<std::size_t>(position), ",");
    }
    return digits;
}

NSString* roundedNodeText(std::uint64_t nodes) {
    constexpr std::uint64_t interval = 10'000;
    const std::uint64_t rounded = ((nodes + interval / 2) / interval) * interval;
    return [NSString stringWithUTF8String:addThousandsSeparators(rounded).c_str()];
}

NSString* integerText(std::uint64_t value) {
    return [NSString stringWithUTF8String:addThousandsSeparators(value).c_str()];
}

NSString* secondsText(double seconds) {
    return [NSString stringWithFormat:@"%.2f s", seconds];
}

} // namespace

@interface ChessBoardView : NSView {
@private
    Board _board;
    Color _playerColor;
    std::optional<Square> _draggedFrom;
    NSPoint _dragLocation;
    bool _dragging;
    bool _engineThinking;
    bool _gameOver;
    NSString* _status;
    NSTimer* _stopwatchTimer;
    Clock::time_point _engineThinkStartedAt;
    Clock::time_point _turnStartedAt;
    double _engineStopwatchSeconds;
    std::uint64_t _lastRegularNodes;
    std::uint64_t _lastQuiescenceNodes;
    int _lastCompletedDepth;
    double _lastNodesPerSecond;
    std::vector<MoveStatistic> _moveStatistics;
}

- (instancetype)initWithFrame:(NSRect)frame playerColor:(Color)playerColor;
- (void)startGameAsColor:(Color)playerColor;
- (void)resignGame;

@end

@implementation ChessBoardView

- (instancetype)initWithFrame:(NSRect)frame playerColor:(Color)playerColor {
    self = [super initWithFrame:frame];
    if (self) {
        _playerColor = playerColor;
        _dragging = false;
        _engineThinking = false;
        _gameOver = false;
        _status = @"Game ready";
        _engineStopwatchSeconds = 0.0;
        _lastRegularNodes = 0;
        _lastQuiescenceNodes = 0;
        _lastCompletedDepth = 0;
        _lastNodesPerSecond = 0.0;
        _turnStartedAt = Clock::now();
        [self setWantsLayer:YES];
    }
    return self;
}

- (BOOL)isFlipped {
    return NO;
}

- (NSRect)boardRect {
    const bool hasDashboard = self.bounds.size.width >= 900.0;
    const CGFloat availableWidth = hasDashboard ?
        self.bounds.size.width - DASHBOARD_WIDTH - 84.0 :
        self.bounds.size.width - 40.0;
    const CGFloat availableHeight = self.bounds.size.height - 110.0;
    const CGFloat size = std::max<CGFloat>(80.0, std::min(availableWidth, availableHeight));
    const CGFloat x = hasDashboard ? 20.0 : (self.bounds.size.width - size) / 2.0;
    return NSMakeRect(x, 60.0, size, size);
}

- (NSRect)dashboardRect {
    const NSRect board = [self boardRect];
    const CGFloat x = NSMaxX(board) + 24.0;
    return NSMakeRect(x,
                      board.origin.y,
                      std::max<CGFloat>(0.0, self.bounds.size.width - x - 20.0),
                      board.size.height);
}

- (NSPoint)originForSquare:(Square)square squareSize:(CGFloat)squareSize {
    const NSRect board = [self boardRect];
    const int displayColumn = _playerColor == Color::White ?
        square.column : 7 - square.column;
    const int displayRowFromBottom = _playerColor == Color::White ?
        7 - square.row : square.row;
    return NSMakePoint(board.origin.x + displayColumn * squareSize,
                       board.origin.y + displayRowFromBottom * squareSize);
}

- (std::optional<Square>)squareAtPoint:(NSPoint)point {
    const NSRect board = [self boardRect];
    if (!NSPointInRect(point, board)) return std::nullopt;

    const CGFloat squareSize = board.size.width / 8.0;
    const int displayColumn = std::clamp(
        static_cast<int>((point.x - board.origin.x) / squareSize), 0, 7);
    const int displayRow = std::clamp(
        static_cast<int>((point.y - board.origin.y) / squareSize), 0, 7);

    if (_playerColor == Color::White) {
        return Square{7 - displayRow, displayColumn};
    }
    return Square{displayRow, 7 - displayColumn};
}

- (void)drawPiece:(Piece)piece
          atPoint:(NSPoint)origin
       squareSize:(CGFloat)squareSize
            alpha:(CGFloat)alpha {
    if (piece.type == PieceType::None) return;

    NSFont* font = [NSFont fontWithName:@"Arial Unicode MS"
                                  size:squareSize * 0.72];
    if (font == nil) {
        font = [NSFont systemFontOfSize:squareSize * 0.72];
    }

    NSColor* color = piece.color == Color::White ?
        [NSColor colorWithWhite:0.97 alpha:alpha] :
        [NSColor colorWithWhite:0.08 alpha:alpha];
    NSShadow* shadow = [[NSShadow alloc] init];
    shadow.shadowColor = [NSColor colorWithWhite:0 alpha:0.35 * alpha];
    shadow.shadowOffset = NSMakeSize(0, -1);
    shadow.shadowBlurRadius = 1.5;

    NSDictionary* attributes = @{
        NSFontAttributeName: font,
        NSForegroundColorAttributeName: color,
        NSShadowAttributeName: shadow,
    };
    NSString* symbol = pieceSymbol(piece);
    const NSSize textSize = [symbol sizeWithAttributes:attributes];
    const NSPoint textPoint = NSMakePoint(
        origin.x + (squareSize - textSize.width) / 2.0,
        origin.y + (squareSize - textSize.height) / 2.0 - squareSize * 0.03);
    [symbol drawAtPoint:textPoint withAttributes:attributes];
}

- (void)drawMetricWithTitle:(NSString*)title
                      value:(NSString*)value
                       rect:(NSRect)rect {
    NSBezierPath* card = [NSBezierPath bezierPathWithRoundedRect:rect
                                                        xRadius:8
                                                        yRadius:8];
    [[NSColor colorWithRed:0.16 green:0.18 blue:0.21 alpha:1.0] setFill];
    [card fill];

    NSDictionary* titleAttributes = @{
        NSFontAttributeName: [NSFont systemFontOfSize:11 weight:NSFontWeightMedium],
        NSForegroundColorAttributeName: [NSColor colorWithWhite:0.62 alpha:1.0],
    };
    NSDictionary* valueAttributes = @{
        NSFontAttributeName: [NSFont monospacedDigitSystemFontOfSize:18
                                                             weight:NSFontWeightSemibold],
        NSForegroundColorAttributeName: [NSColor colorWithWhite:0.96 alpha:1.0],
    };
    [title drawAtPoint:NSMakePoint(rect.origin.x + 12, NSMaxY(rect) - 23)
        withAttributes:titleAttributes];
    [value drawAtPoint:NSMakePoint(rect.origin.x + 12, rect.origin.y + 10)
        withAttributes:valueAttributes];
}

- (void)drawStatisticsDashboard {
    const NSRect panel = [self dashboardRect];
    if (panel.size.width < 260.0) return;

    NSBezierPath* background = [NSBezierPath bezierPathWithRoundedRect:panel
                                                               xRadius:12
                                                               yRadius:12];
    [[NSColor colorWithRed:0.12 green:0.13 blue:0.15 alpha:1.0] setFill];
    [background fill];

    NSDictionary* headingAttributes = @{
        NSFontAttributeName: [NSFont systemFontOfSize:20 weight:NSFontWeightBold],
        NSForegroundColorAttributeName: [NSColor colorWithWhite:0.96 alpha:1.0],
    };
    [@"Engine Statistics"
        drawAtPoint:NSMakePoint(panel.origin.x + 16, NSMaxY(panel) - 36)
      withAttributes:headingAttributes];

    const CGFloat gap = 10.0;
    const CGFloat cardWidth = (panel.size.width - 42.0) / 2.0;
    const CGFloat cardHeight = 66.0;
    const CGFloat firstRowY = NSMaxY(panel) - 118.0;
    const NSRect stopwatchRect = NSMakeRect(panel.origin.x + 16,
                                            firstRowY,
                                            cardWidth,
                                            cardHeight);
    const NSRect npsRect = NSMakeRect(NSMaxX(stopwatchRect) + gap,
                                      firstRowY,
                                      cardWidth,
                                      cardHeight);
    const NSRect totalRect = NSMakeRect(panel.origin.x + 16,
                                        firstRowY - cardHeight - gap,
                                        cardWidth,
                                        cardHeight);
    const NSRect depthRect = NSMakeRect(NSMaxX(totalRect) + gap,
                                        firstRowY - cardHeight - gap,
                                        cardWidth,
                                        cardHeight);
    const NSRect regularRect = NSMakeRect(panel.origin.x + 16,
                                          NSMinY(totalRect) - cardHeight - gap,
                                          cardWidth,
                                          cardHeight);
    const NSRect quiescenceRect = NSMakeRect(NSMaxX(regularRect) + gap,
                                             NSMinY(totalRect) - cardHeight - gap,
                                             cardWidth,
                                             cardHeight);

    [self drawMetricWithTitle:@"ENGINE STOPWATCH"
                        value:secondsText(_engineStopwatchSeconds)
                         rect:stopwatchRect];
    NSString* nps = _lastNodesPerSecond > 0.0 ?
        integerText(static_cast<std::uint64_t>(std::llround(_lastNodesPerSecond))) : @"—";
    [self drawMetricWithTitle:@"NODES / SECOND" value:nps rect:npsRect];
    const std::uint64_t totalNodes = _lastRegularNodes + _lastQuiescenceNodes;
    [self drawMetricWithTitle:@"TOTAL NODES"
                        value:roundedNodeText(totalNodes)
                         rect:totalRect];
    NSString* depth = _lastCompletedDepth > 0 ?
        [NSString stringWithFormat:@"%d", _lastCompletedDepth] : @"—";
    [self drawMetricWithTitle:@"COMPLETED DEPTH" value:depth rect:depthRect];
    [self drawMetricWithTitle:@"REGULAR NODES"
                        value:roundedNodeText(_lastRegularNodes)
                         rect:regularRect];
    [self drawMetricWithTitle:@"QUIESCENCE NODES"
                        value:roundedNodeText(_lastQuiescenceNodes)
                         rect:quiescenceRect];

    const CGFloat tableTop = NSMinY(regularRect) - 34.0;
    NSDictionary* sectionAttributes = @{
        NSFontAttributeName: [NSFont systemFontOfSize:15 weight:NSFontWeightSemibold],
        NSForegroundColorAttributeName: [NSColor colorWithWhite:0.90 alpha:1.0],
    };
    [@"Move history"
        drawAtPoint:NSMakePoint(panel.origin.x + 16, tableTop)
      withAttributes:sectionAttributes];

    const CGFloat left = panel.origin.x + 16;
    const CGFloat tableWidth = panel.size.width - 32;
    const CGFloat headerY = tableTop - 27.0;
    NSRect headerRect = NSMakeRect(left, headerY, tableWidth, 25);
    [[NSColor colorWithRed:0.19 green:0.21 blue:0.24 alpha:1.0] setFill];
    NSRectFill(headerRect);

    NSDictionary* headerAttributes = @{
        NSFontAttributeName: [NSFont systemFontOfSize:11 weight:NSFontWeightSemibold],
        NSForegroundColorAttributeName: [NSColor colorWithWhite:0.70 alpha:1.0],
    };
    [@"#" drawAtPoint:NSMakePoint(left + 7, headerY + 6)
         withAttributes:headerAttributes];
    [@"MOVE" drawAtPoint:NSMakePoint(left + 48, headerY + 6)
            withAttributes:headerAttributes];
    [@"TIME" drawAtPoint:NSMakePoint(left + 132, headerY + 6)
            withAttributes:headerAttributes];
    [@"NPS" drawAtPoint:NSMakePoint(left + 202, headerY + 6)
           withAttributes:headerAttributes];

    constexpr CGFloat rowHeight = 27.0;
    const int maximumRows = std::max(
        0, static_cast<int>((headerY - panel.origin.y - 12.0) / rowHeight));
    const int firstRecord = std::max(
        0, static_cast<int>(_moveStatistics.size()) - maximumRows);

    NSDictionary* rowAttributes = @{
        NSFontAttributeName: [NSFont monospacedSystemFontOfSize:11
                                                       weight:NSFontWeightRegular],
        NSForegroundColorAttributeName: [NSColor colorWithWhite:0.88 alpha:1.0],
    };

    for (int index = firstRecord;
         index < static_cast<int>(_moveStatistics.size()); ++index) {
        const int visibleIndex = index - firstRecord;
        const CGFloat rowY = headerY - (visibleIndex + 1) * rowHeight;
        const MoveStatistic& record = _moveStatistics[index];

        if (visibleIndex % 2 == 1) {
            [[NSColor colorWithWhite:1.0 alpha:0.025] setFill];
            NSRectFill(NSMakeRect(left, rowY, tableWidth, rowHeight));
        }

        NSString* number = [NSString stringWithFormat:@"%d%@",
            record.moveNumber,
            record.color == Color::White ? @"." : @"…"];
        NSString* notation = [NSString stringWithUTF8String:record.notation.c_str()];
        NSString* time = secondsText(record.seconds);
        NSString* rowNps = record.engineMove ?
            integerText(static_cast<std::uint64_t>(std::llround(record.nodesPerSecond))) : @"—";

        [number drawAtPoint:NSMakePoint(left + 7, rowY + 7)
             withAttributes:rowAttributes];
        [notation drawAtPoint:NSMakePoint(left + 48, rowY + 7)
               withAttributes:rowAttributes];
        [time drawAtPoint:NSMakePoint(left + 132, rowY + 7)
           withAttributes:rowAttributes];
        [rowNps drawAtPoint:NSMakePoint(left + 202, rowY + 7)
             withAttributes:rowAttributes];
    }
}

- (void)drawRect:(NSRect)dirtyRect {
    [super drawRect:dirtyRect];
    [[NSColor colorWithRed:0.10 green:0.11 blue:0.13 alpha:1.0] setFill];
    NSRectFill(self.bounds);

    const NSRect board = [self boardRect];
    const CGFloat squareSize = board.size.width / 8.0;
    const NSColor* lightSquare =
        [NSColor colorWithRed:0.93 green:0.82 blue:0.64 alpha:1.0];
    const NSColor* darkSquare =
        [NSColor colorWithRed:0.55 green:0.36 blue:0.22 alpha:1.0];
    const NSColor* selectedSquare =
        [NSColor colorWithRed:0.95 green:0.78 blue:0.20 alpha:0.75];

    MoveList legalMoves;
    if (_draggedFrom.has_value()) {
        const MoveList allMoves =
            _board.generateLegalMoves(_board.getSideToMove());
        std::copy_if(allMoves.begin(), allMoves.end(),
                     std::back_inserter(legalMoves),
                     [&](const Move& move) { return move.from == *_draggedFrom; });
    }

    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            const Square square{row, column};
            const NSPoint origin = [self originForSquare:square squareSize:squareSize];
            const NSRect squareRect = NSMakeRect(
                origin.x, origin.y, squareSize, squareSize);

            [((row + column) % 2 == 0 ? lightSquare : darkSquare) setFill];
            NSRectFill(squareRect);

            if (_draggedFrom.has_value() && square == *_draggedFrom) {
                [selectedSquare setFill];
                NSRectFillUsingOperation(squareRect, NSCompositingOperationSourceOver);
            }

            const bool isDestination = std::any_of(
                legalMoves.begin(), legalMoves.end(),
                [&](const Move& move) { return move.to == square; });
            if (isDestination) {
                const CGFloat markerSize = squareSize *
                    (_board.isEmpty(square) ? 0.20 : 0.82);
                NSBezierPath* marker = [NSBezierPath bezierPathWithOvalInRect:
                    NSMakeRect(origin.x + (squareSize - markerSize) / 2.0,
                               origin.y + (squareSize - markerSize) / 2.0,
                               markerSize,
                               markerSize)];
                [[NSColor colorWithWhite:0.12 alpha:
                    (_board.isEmpty(square) ? 0.34 : 0.22)] setFill];
                [marker fill];
            }

            if (!(_dragging && _draggedFrom.has_value() && square == *_draggedFrom)) {
                [self drawPiece:_board.getPiece(square)
                        atPoint:origin
                     squareSize:squareSize
                          alpha:1.0];
            }
        }
    }

    NSDictionary* labelAttributes = @{
        NSFontAttributeName: [NSFont monospacedSystemFontOfSize:12 weight:NSFontWeightMedium],
        NSForegroundColorAttributeName: [NSColor colorWithWhite:0.88 alpha:1.0],
    };
    for (int displayColumn = 0; displayColumn < 8; ++displayColumn) {
        const char file = _playerColor == Color::White ?
            static_cast<char>('a' + displayColumn) :
            static_cast<char>('h' - displayColumn);
        NSString* text = [NSString stringWithFormat:@"%c", file];
        [text drawAtPoint:NSMakePoint(board.origin.x + displayColumn * squareSize + 4,
                                     board.origin.y - 18)
           withAttributes:labelAttributes];
    }

    NSDictionary* statusAttributes = @{
        NSFontAttributeName: [NSFont systemFontOfSize:16 weight:NSFontWeightSemibold],
        NSForegroundColorAttributeName: [NSColor colorWithWhite:0.94 alpha:1.0],
    };
    [_status drawAtPoint:NSMakePoint(board.origin.x,
                                    NSMaxY(board) + 20)
          withAttributes:statusAttributes];

    [self drawStatisticsDashboard];

    if (_dragging && _draggedFrom.has_value()) {
        const Piece piece = _board.getPiece(*_draggedFrom);
        [self drawPiece:piece
                atPoint:NSMakePoint(_dragLocation.x - squareSize / 2.0,
                                    _dragLocation.y - squareSize / 2.0)
             squareSize:squareSize
                  alpha:0.90];
    }
}

- (void)showMessage:(NSString*)title information:(NSString*)information {
    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = title;
    alert.informativeText = information;
    [alert addButtonWithTitle:@"OK"];
    [alert beginSheetModalForWindow:self.window completionHandler:nil];
}

- (void)finishGameIfNecessary {
    const Color side = _board.getSideToMove();
    NSString* result = nil;

    if (_board.isCheckmate(side)) {
        result = [NSString stringWithFormat:@"%@ wins by checkmate.",
                  colorName(opposite(side))];
    } else if (_board.isStalemate(side)) {
        result = @"Draw by stalemate.";
    } else if (_board.isThreefoldRepetition()) {
        result = @"Draw by threefold repetition.";
    } else if (_board.isFiftyMoveDraw()) {
        result = @"Draw by the fifty-move rule.";
    } else if (_board.isInsufficientMaterial()) {
        result = @"Draw by insufficient material.";
    }

    if (result != nil) {
        _gameOver = true;
        _engineThinking = false;
        [_stopwatchTimer invalidate];
        _stopwatchTimer = nil;
        _status = result;
        [self setNeedsDisplay:YES];
        [self showMessage:@"Game Over" information:result];
    }
}

- (void)updateEngineStopwatch:(NSTimer*)timer {
    (void)timer;
    if (!_engineThinking) return;
    _engineStopwatchSeconds =
        std::chrono::duration<double>(Clock::now() - _engineThinkStartedAt).count();
    [self setNeedsDisplay:YES];
}

- (void)stopEngineStopwatchAt:(double)elapsedSeconds {
    [_stopwatchTimer invalidate];
    _stopwatchTimer = nil;
    _engineStopwatchSeconds = elapsedSeconds;
}

- (PieceType)choosePromotionFromMoves:(const MoveList&)moves {
    if (moves.size() <= 1 || moves.front().promotion == PieceType::None) {
        return moves.front().promotion;
    }

    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = @"Choose promotion piece";
    [alert addButtonWithTitle:@"Queen"];
    [alert addButtonWithTitle:@"Rook"];
    [alert addButtonWithTitle:@"Bishop"];
    [alert addButtonWithTitle:@"Knight"];
    const NSModalResponse response = [alert runModal];

    switch (response - NSAlertFirstButtonReturn) {
    case 1: return PieceType::Rook;
    case 2: return PieceType::Bishop;
    case 3: return PieceType::Knight;
    default: return PieceType::Queen;
    }
}

- (void)beginEngineMove {
    if (_gameOver || _engineThinking || _board.getSideToMove() == _playerColor) return;

    _engineThinking = true;
    _status = @"Engine is thinking…";
    _engineThinkStartedAt = Clock::now();
    _engineStopwatchSeconds = 0.0;
    [_stopwatchTimer invalidate];
    _stopwatchTimer = [NSTimer scheduledTimerWithTimeInterval:0.1
                                                       target:self
                                                     selector:@selector(updateEngineStopwatch:)
                                                     userInfo:nil
                                                      repeats:YES];
    [self setNeedsDisplay:YES];

    const Board snapshot = _board;
    const std::uint64_t expectedKey = snapshot.positionKey();
    const Clock::time_point searchStartedAt = _engineThinkStartedAt;
    __weak ChessBoardView* weakSelf = self;

    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        Board searchBoard = snapshot;
        const Search::SearchResult result =
            Search::iterativeDeepening(searchBoard, ENGINE_DEPTH);
        const double elapsedSeconds = std::chrono::duration<double>(
            Clock::now() - searchStartedAt).count();

        dispatch_async(dispatch_get_main_queue(), ^{
            ChessBoardView* strongSelf = weakSelf;
            if (strongSelf == nil || strongSelf->_gameOver) return;
            if (strongSelf->_board.positionKey() != expectedKey ||
                strongSelf->_board.getSideToMove() == strongSelf->_playerColor) {
                strongSelf->_engineThinking = false;
                [strongSelf stopEngineStopwatchAt:elapsedSeconds];
                return;
            }

            strongSelf->_engineThinking = false;
            [strongSelf stopEngineStopwatchAt:elapsedSeconds];
            strongSelf->_lastRegularNodes = result.stats.nodes;
            strongSelf->_lastQuiescenceNodes = result.stats.quiescenceNodes;
            strongSelf->_lastCompletedDepth = result.completedDepth;
            const std::uint64_t totalNodes =
                result.stats.nodes + result.stats.quiescenceNodes;
            strongSelf->_lastNodesPerSecond = elapsedSeconds > 0.0 ?
                static_cast<double>(totalNodes) / elapsedSeconds : 0.0;
            if (!result.bestMove.has_value()) {
                [strongSelf setNeedsDisplay:YES];
                [strongSelf finishGameIfNecessary];
                return;
            }

            const Color movingColor = strongSelf->_board.getSideToMove();
            const int moveNumber =
                static_cast<int>(strongSelf->_board.getFullmoveNumber());
            const std::string notationText =
                strongSelf->_board.moveToChessNotation(*result.bestMove);
            NSString* notation = [NSString stringWithUTF8String:notationText.c_str()];
            strongSelf->_moveStatistics.push_back({
                moveNumber,
                movingColor,
                notationText,
                elapsedSeconds,
                result.stats.nodes,
                result.stats.quiescenceNodes,
                strongSelf->_lastNodesPerSecond,
                true,
            });
            strongSelf->_board.makeMove(*result.bestMove);
            strongSelf->_turnStartedAt = Clock::now();
            strongSelf->_status = [NSString stringWithFormat:@"Engine played %@ — your turn",
                                   notation];
            [strongSelf setNeedsDisplay:YES];
            [strongSelf finishGameIfNecessary];
        });
    });
}

- (void)startGameAsColor:(Color)playerColor {
    _playerColor = playerColor;
    _turnStartedAt = Clock::now();
    _status = _playerColor == Color::White ?
        @"You are White — your turn" : @"You are Black — engine is thinking…";
    [self setNeedsDisplay:YES];
    if (_playerColor == Color::Black) [self beginEngineMove];
}

- (void)resignGame {
    if (_gameOver) return;
    _gameOver = true;
    [_stopwatchTimer invalidate];
    _stopwatchTimer = nil;
    _status = [NSString stringWithFormat:@"%@ wins — you resigned",
               colorName(opposite(_playerColor))];
    [self setNeedsDisplay:YES];
    [self showMessage:@"You resigned" information:_status];
}

- (void)mouseDown:(NSEvent*)event {
    if (_gameOver || _engineThinking || _board.getSideToMove() != _playerColor) return;

    const NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];
    const std::optional<Square> square = [self squareAtPoint:point];
    if (!square.has_value()) return;

    const Piece& piece = _board.getPiece(*square);
    if (piece.type == PieceType::None || piece.color != _playerColor) return;

    _draggedFrom = square;
    _dragLocation = point;
    _dragging = true;
    [self setNeedsDisplay:YES];
}

- (void)mouseDragged:(NSEvent*)event {
    if (!_dragging) return;
    _dragLocation = [self convertPoint:event.locationInWindow fromView:nil];
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent*)event {
    if (!_dragging || !_draggedFrom.has_value()) return;

    const Square from = *_draggedFrom;
    const NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];
    const std::optional<Square> destination = [self squareAtPoint:point];
    _dragging = false;
    _draggedFrom.reset();

    if (!destination.has_value()) {
        [self setNeedsDisplay:YES];
        return;
    }

    const MoveList legalMoves =
        _board.generateLegalMoves(_board.getSideToMove());
    MoveList candidates;
    std::copy_if(legalMoves.begin(), legalMoves.end(),
                 std::back_inserter(candidates),
                 [&](const Move& move) {
                     return move.from == from && move.to == *destination;
                 });

    if (candidates.empty()) {
        _status = @"That move is not legal";
        [self setNeedsDisplay:YES];
        return;
    }

    const PieceType promotion = [self choosePromotionFromMoves:candidates];
    const auto chosen = std::find_if(
        candidates.begin(), candidates.end(),
        [&](const Move& move) { return move.promotion == promotion; });
    if (chosen == candidates.end()) return;

    const Color movingColor = _board.getSideToMove();
    const int moveNumber = static_cast<int>(_board.getFullmoveNumber());
    const std::string notationText = _board.moveToChessNotation(*chosen);
    const double elapsedSeconds = std::chrono::duration<double>(
        Clock::now() - _turnStartedAt).count();
    _moveStatistics.push_back({
        moveNumber,
        movingColor,
        notationText,
        elapsedSeconds,
        0,
        0,
        0.0,
        false,
    });
    _board.makeMove(*chosen);
    _status = @"Engine is thinking…";
    [self setNeedsDisplay:YES];
    [self finishGameIfNecessary];
    [self beginEngineMove];
}

@end

@interface AppDelegate : NSObject <NSApplicationDelegate>
@property(strong) NSWindow* window;
@property(strong) ChessBoardView* boardView;
@end

@implementation AppDelegate

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    (void)notification;
    if (self.window != nil) return;

    const NSRect frame = NSMakeRect(0, 0, 1120, 790);
    self.window = [[NSWindow alloc]
        initWithContentRect:frame
                  styleMask:(NSWindowStyleMaskTitled |
                             NSWindowStyleMaskClosable |
                             NSWindowStyleMaskMiniaturizable |
                             NSWindowStyleMaskResizable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    self.window.title = @"Chess Engine";
    self.window.minSize = NSMakeSize(940, 650);
    self.window.collectionBehavior = NSWindowCollectionBehaviorMoveToActiveSpace;
    [self.window center];

    NSView* content = self.window.contentView;
    self.boardView = [[ChessBoardView alloc] initWithFrame:content.bounds
                                               playerColor:Color::White];
    self.boardView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [content addSubview:self.boardView];

    NSButton* resignButton = [NSButton buttonWithTitle:@"Resign"
                                                target:self
                                                action:@selector(resign:)];
    resignButton.frame = NSMakeRect(20, 16, 100, 32);
    resignButton.bezelStyle = NSBezelStyleRounded;
    resignButton.autoresizingMask = NSViewMaxXMargin | NSViewMaxYMargin;
    [content addSubview:resignButton];

    [self.window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];

    NSAlert* sideAlert = [[NSAlert alloc] init];
    sideAlert.messageText = @"Choose your side";
    sideAlert.informativeText = @"White moves first. The board will face your side.";
    [sideAlert addButtonWithTitle:@"Play as White"];
    [sideAlert addButtonWithTitle:@"Play as Black"];
    [sideAlert beginSheetModalForWindow:self.window
                      completionHandler:^(NSModalResponse response) {
        const Color playerColor = response == NSAlertFirstButtonReturn ?
            Color::White : Color::Black;
        [self.boardView startGameAsColor:playerColor];
    }];
}

- (void)resign:(id)sender {
    (void)sender;
    [self.boardView resignGame];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
    (void)sender;
    return YES;
}

@end

int runChessGui() {
    @autoreleasepool {
        NSApplication* application = [NSApplication sharedApplication];
        [application setActivationPolicy:NSApplicationActivationPolicyRegular];
        __attribute__((objc_precise_lifetime)) AppDelegate* delegate =
            [[AppDelegate alloc] init];
        application.delegate = delegate;
        [application finishLaunching];
        [application activateIgnoringOtherApps:YES];
        NSNotification* launchNotification = [NSNotification
            notificationWithName:NSApplicationDidFinishLaunchingNotification
                          object:application];
        [delegate applicationDidFinishLaunching:launchNotification];
        [application run];
    }
    return 0;
}
