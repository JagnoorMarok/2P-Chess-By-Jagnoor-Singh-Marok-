#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace chess {

// Piece encoding matches figures.png sprite sheet order:
//   0 = empty
//  +1 = White Rook,   +2 = White Knight, +3 = White Bishop
//  +4 = White Queen,  +5 = White King,   +6 = White Pawn
//  -1 = Black Rook,   -2 = Black Knight, -3 = Black Bishop
//  -4 = Black Queen,  -5 = Black King,   -6 = Black Pawn
enum PieceType : int {
    EMPTY  = 0,
    ROOK   = 1,
    KNIGHT = 2,
    BISHOP = 3,
    QUEEN  = 4,
    KING   = 5,
    PAWN   = 6
};

enum CastleRights : uint8_t {
    CASTLE_NONE = 0,
    CASTLE_WK   = 1 << 0, // White kingside  (e1->g1)
    CASTLE_WQ   = 1 << 1, // White queenside (e1->c1)
    CASTLE_BK   = 1 << 2, // Black kingside  (e8->g8)
    CASTLE_BQ   = 1 << 3  // Black queenside (e8->c8)
};

enum class GameStatus {
    Playing,
    WhiteWinsCheckmate,
    BlackWinsCheckmate,
    WhiteWinsTimeout,
    BlackWinsTimeout,
    WhiteWinsResignation,
    BlackWinsResignation,
    DrawStalemate,
    DrawFiftyMove,
    DrawThreefold,
    DrawInsufficientMaterial,
    DrawTimeoutInsufficientMaterial
};

enum class Difficulty {
    Easy = 0,
    Medium = 1,
    Hard = 2
};

enum MoveFlags : uint8_t {
    FLAG_NONE      = 0,
    FLAG_CAPTURE   = 1 << 0,
    FLAG_ENPASSANT = 1 << 1,
    FLAG_CASTLE    = 1 << 2,
    FLAG_DOUBLE    = 1 << 3
};

struct Move {
    int fromRow = -1;
    int fromCol = -1;
    int toRow   = -1;
    int toCol   = -1;
    int promotion = 0; // positive PieceType (QUEEN, ROOK, BISHOP, KNIGHT) or 0
    uint8_t flags = FLAG_NONE;

    bool isValid() const { return fromRow >= 0 && toRow >= 0; }
    bool isCapture() const { return (flags & FLAG_CAPTURE) != 0; }
    bool isEnPassant() const { return (flags & FLAG_ENPASSANT) != 0; }
    bool isCastle() const { return (flags & FLAG_CASTLE) != 0; }

    bool operator==(const Move& o) const {
        return fromRow == o.fromRow && fromCol == o.fromCol &&
               toRow == o.toRow && toCol == o.toCol &&
               promotion == o.promotion;
    }

    std::string toUCI() const {
        if (!isValid()) return "";
        std::string s;
        s += static_cast<char>('a' + fromCol);
        s += static_cast<char>('8' - fromRow);
        s += static_cast<char>('a' + toCol);
        s += static_cast<char>('8' - toRow);
        if (promotion != 0) {
            switch (promotion) {
                case QUEEN:  s += 'q'; break;
                case ROOK:   s += 'r'; break;
                case BISHOP: s += 'b'; break;
                case KNIGHT: s += 'n'; break;
                default: break;
            }
        }
        return s;
    }
};

inline bool inBounds(int r, int c) {
    return r >= 0 && r < 8 && c >= 0 && c < 8;
}

inline int pieceSign(int p) {
    return (p > 0) ? 1 : (p < 0 ? -1 : 0);
}

inline int pieceType(int p) {
    return p < 0 ? -p : p;
}

inline bool isWhitePiece(int p) { return p > 0; }
inline bool isBlackPiece(int p) { return p < 0; }

struct Zobrist {
    uint64_t piece[12][64]{};
    uint64_t sideToMove = 0;
    uint64_t castling[16]{};
    uint64_t epFile[8]{};

    static uint64_t splitmix64(uint64_t& x) {
        uint64_t z = (x += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }

    Zobrist() {
        uint64_t seed = 0x20261227C4E55001ULL;
        for (int p = 0; p < 12; ++p)
            for (int sq = 0; sq < 64; ++sq)
                piece[p][sq] = splitmix64(seed);
        sideToMove = splitmix64(seed);
        for (int i = 0; i < 16; ++i)
            castling[i] = splitmix64(seed);
        for (int f = 0; f < 8; ++f)
            epFile[f] = splitmix64(seed);
    }

    static int pieceIndex(int p) {
        // 0..5 for White R,N,B,Q,K,P; 6..11 for Black R,N,B,Q,K,P
        int t = pieceType(p) - 1;
        return p > 0 ? t : (t + 6);
    }
};

inline const Zobrist& zobristTable() {
    static const Zobrist z;
    return z;
}

struct Position {
    int board[8][8]{};
    bool whiteToMove = true;
    uint8_t castling = CASTLE_NONE;
    int epRow = -1;
    int epCol = -1;
    int halfmoveClock = 0;
    int fullmoveNumber = 1;

    void setStartPosition() {
        const int init[8][8] = {
            {-1, -2, -3, -4, -5, -3, -2, -1},
            {-6, -6, -6, -6, -6, -6, -6, -6},
            { 0,  0,  0,  0,  0,  0,  0,  0},
            { 0,  0,  0,  0,  0,  0,  0,  0},
            { 0,  0,  0,  0,  0,  0,  0,  0},
            { 0,  0,  0,  0,  0,  0,  0,  0},
            { 6,  6,  6,  6,  6,  6,  6,  6},
            { 1,  2,  3,  4,  5,  3,  2,  1}
        };
        for (int r = 0; r < 8; ++r)
            for (int c = 0; c < 8; ++c)
                board[r][c] = init[r][c];
        whiteToMove = true;
        castling = CASTLE_WK | CASTLE_WQ | CASTLE_BK | CASTLE_BQ;
        epRow = -1;
        epCol = -1;
        halfmoveClock = 0;
        fullmoveNumber = 1;
    }

    bool loadFEN(const std::string& fen) {
        std::istringstream iss(fen);
        std::string placement, active, castleStr, epStr;
        if (!(iss >> placement >> active >> castleStr >> epStr)) return false;

        for (int r = 0; r < 8; ++r)
            for (int c = 0; c < 8; ++c)
                board[r][c] = 0;

        int r = 0, c = 0;
        for (char ch : placement) {
            if (ch == '/') {
                if (c != 8 || r >= 7) return false;
                ++r;
                c = 0;
            } else if (ch >= '1' && ch <= '8') {
                c += (ch - '0');
                if (c > 8) return false;
            } else {
                int p = 0;
                switch (ch) {
                    case 'R': p =  ROOK; break;
                    case 'N': p =  KNIGHT; break;
                    case 'B': p =  BISHOP; break;
                    case 'Q': p =  QUEEN; break;
                    case 'K': p =  KING; break;
                    case 'P': p =  PAWN; break;
                    case 'r': p = -ROOK; break;
                    case 'n': p = -KNIGHT; break;
                    case 'b': p = -BISHOP; break;
                    case 'q': p = -QUEEN; break;
                    case 'k': p = -KING; break;
                    case 'p': p = -PAWN; break;
                    default: return false;
                }
                if (c >= 8) return false;
                board[r][c++] = p;
            }
        }
        if (r != 7 || c != 8) return false;

        whiteToMove = (active == "w");
        castling = CASTLE_NONE;
        if (castleStr != "-") {
            for (char ch : castleStr) {
                if (ch == 'K') castling |= CASTLE_WK;
                else if (ch == 'Q') castling |= CASTLE_WQ;
                else if (ch == 'k') castling |= CASTLE_BK;
                else if (ch == 'q') castling |= CASTLE_BQ;
            }
        }

        epRow = -1;
        epCol = -1;
        if (epStr != "-" && epStr.size() == 2) {
            epCol = epStr[0] - 'a';
            epRow = '8' - epStr[1];
            if (!inBounds(epRow, epCol)) { epRow = -1; epCol = -1; }
        }

        halfmoveClock = 0;
        fullmoveNumber = 1;
        iss >> halfmoveClock >> fullmoveNumber;
        return true;
    }

    bool findKing(bool white, int& kr, int& kc) const {
        int target = white ? KING : -KING;
        for (int r = 0; r < 8; ++r) {
            for (int c = 0; c < 8; ++c) {
                if (board[r][c] == target) {
                    kr = r;
                    kc = c;
                    return true;
                }
            }
        }
        return false;
    }

    bool isSquareAttacked(int r, int c, bool byWhite) const {
        int sign = byWhite ? 1 : -1;

        // Pawn attacks
        int pawnRow = byWhite ? (r + 1) : (r - 1);
        if (inBounds(pawnRow, c - 1) && board[pawnRow][c - 1] == sign * PAWN) return true;
        if (inBounds(pawnRow, c + 1) && board[pawnRow][c + 1] == sign * PAWN) return true;

        // Knight attacks
        static const int knDr[8] = {-2,-2,-1,-1, 1, 1, 2, 2};
        static const int knDc[8] = {-1, 1,-2, 2,-2, 2,-1, 1};
        for (int i = 0; i < 8; ++i) {
            int nr = r + knDr[i], nc = c + knDc[i];
            if (inBounds(nr, nc) && board[nr][nc] == sign * KNIGHT) return true;
        }

        // King attacks
        for (int dr = -1; dr <= 1; ++dr) {
            for (int dc = -1; dc <= 1; ++dc) {
                if (dr == 0 && dc == 0) continue;
                int nr = r + dr, nc = c + dc;
                if (inBounds(nr, nc) && board[nr][nc] == sign * KING) return true;
            }
        }

        // Orthogonal rays (Rook / Queen)
        static const int orthDr[4] = {-1, 1, 0, 0};
        static const int orthDc[4] = { 0, 0,-1, 1};
        for (int d = 0; d < 4; ++d) {
            int nr = r + orthDr[d], nc = c + orthDc[d];
            while (inBounds(nr, nc)) {
                int p = board[nr][nc];
                if (p != 0) {
                    if (p == sign * ROOK || p == sign * QUEEN) return true;
                    break;
                }
                nr += orthDr[d];
                nc += orthDc[d];
            }
        }

        // Diagonal rays (Bishop / Queen)
        static const int diagDr[4] = {-1,-1, 1, 1};
        static const int diagDc[4] = {-1, 1,-1, 1};
        for (int d = 0; d < 4; ++d) {
            int nr = r + diagDr[d], nc = c + diagDc[d];
            while (inBounds(nr, nc)) {
                int p = board[nr][nc];
                if (p != 0) {
                    if (p == sign * BISHOP || p == sign * QUEEN) return true;
                    break;
                }
                nr += diagDr[d];
                nc += diagDc[d];
            }
        }

        return false;
    }

    bool isInCheck(bool white) const {
        int kr = -1, kc = -1;
        if (!findKing(white, kr, kc)) return false;
        return isSquareAttacked(kr, kc, !white);
    }

    // Apply move assuming it is legal (or when testing legality).
    void applyMoveUnchecked(const Move& m) {
        int moving = board[m.fromRow][m.fromCol];
        int captured = board[m.toRow][m.toCol];
        bool isPawn = (pieceType(moving) == PAWN);
        bool isCap = (captured != 0) || m.isEnPassant();

        // Clear source
        board[m.fromRow][m.fromCol] = 0;

        // En passant capture removes pawn behind target square
        if (m.isEnPassant()) {
            int capRow = whiteToMove ? (m.toRow + 1) : (m.toRow - 1);
            board[capRow][m.toCol] = 0;
        }

        // Place piece (or promoted piece)
        if (m.promotion != 0) {
            board[m.toRow][m.toCol] = (whiteToMove ? 1 : -1) * m.promotion;
        } else {
            board[m.toRow][m.toCol] = moving;
        }

        // Castling rook move
        if (m.isCastle()) {
            if (m.toCol == 6) { // Kingside
                board[m.toRow][5] = board[m.toRow][7];
                board[m.toRow][7] = 0;
            } else if (m.toCol == 2) { // Queenside
                board[m.toRow][3] = board[m.toRow][0];
                board[m.toRow][0] = 0;
            }
        }

        // Update castling rights when king/rook moves or a corner rook is captured
        if (moving == KING)  castling &= ~(CASTLE_WK | CASTLE_WQ);
        if (moving == -KING) castling &= ~(CASTLE_BK | CASTLE_BQ);
        if ((m.fromRow == 7 && m.fromCol == 0) || (m.toRow == 7 && m.toCol == 0)) castling &= ~CASTLE_WQ;
        if ((m.fromRow == 7 && m.fromCol == 7) || (m.toRow == 7 && m.toCol == 7)) castling &= ~CASTLE_WK;
        if ((m.fromRow == 0 && m.fromCol == 0) || (m.toRow == 0 && m.toCol == 0)) castling &= ~CASTLE_BQ;
        if ((m.fromRow == 0 && m.fromCol == 7) || (m.toRow == 0 && m.toCol == 7)) castling &= ~CASTLE_BK;

        // Update en passant target
        if (m.flags & FLAG_DOUBLE) {
            epRow = (m.fromRow + m.toRow) / 2;
            epCol = m.fromCol;
        } else {
            epRow = -1;
            epCol = -1;
        }

        // Update halfmove clock & fullmove number
        if (isPawn || isCap) halfmoveClock = 0;
        else ++halfmoveClock;

        if (!whiteToMove) ++fullmoveNumber;
        whiteToMove = !whiteToMove;
    }

    void generatePseudoLegalMoves(std::vector<Move>& out, bool capturesOnly = false) const {
        out.clear();
        int side = whiteToMove ? 1 : -1;
        int enemy = -side;

        for (int r = 0; r < 8; ++r) {
            for (int c = 0; c < 8; ++c) {
                int p = board[r][c];
                if (p == 0 || pieceSign(p) != side) continue;
                int t = pieceType(p);

                if (t == PAWN) {
                    int dr = whiteToMove ? -1 : 1;
                    int startRow = whiteToMove ? 6 : 1;
                    int promoRow = whiteToMove ? 0 : 7;
                    int nr = r + dr;

                    // Forward pushes
                    if (inBounds(nr, c) && board[nr][c] == 0) {
                        if (nr == promoRow) {
                            for (int pr : {QUEEN, ROOK, BISHOP, KNIGHT}) {
                                out.push_back({r, c, nr, c, pr, FLAG_NONE});
                            }
                        } else if (!capturesOnly) {
                            out.push_back({r, c, nr, c, 0, FLAG_NONE});
                            int nr2 = r + 2 * dr;
                            if (r == startRow && board[nr2][c] == 0) {
                                out.push_back({r, c, nr2, c, 0, FLAG_DOUBLE});
                            }
                        }
                    }

                    // Captures & en passant
                    for (int dc : {-1, 1}) {
                        int nc = c + dc;
                        if (!inBounds(nr, nc)) continue;
                        int target = board[nr][nc];
                        if (target != 0 && pieceSign(target) == enemy) {
                            if (nr == promoRow) {
                                for (int pr : {QUEEN, ROOK, BISHOP, KNIGHT}) {
                                    out.push_back({r, c, nr, nc, pr, FLAG_CAPTURE});
                                }
                            } else {
                                out.push_back({r, c, nr, nc, 0, FLAG_CAPTURE});
                            }
                        } else if (nr == epRow && nc == epCol) {
                            out.push_back({r, c, nr, nc, 0, static_cast<uint8_t>(FLAG_CAPTURE | FLAG_ENPASSANT)});
                        }
                    }
                } else if (t == KNIGHT) {
                    static const int drs[8] = {-2,-2,-1,-1, 1, 1, 2, 2};
                    static const int dcs[8] = {-1, 1,-2, 2,-2, 2,-1, 1};
                    for (int i = 0; i < 8; ++i) {
                        int nr = r + drs[i], nc = c + dcs[i];
                        if (!inBounds(nr, nc)) continue;
                        int target = board[nr][nc];
                        if (target == 0) {
                            if (!capturesOnly) out.push_back({r, c, nr, nc, 0, FLAG_NONE});
                        } else if (pieceSign(target) == enemy) {
                            out.push_back({r, c, nr, nc, 0, FLAG_CAPTURE});
                        }
                    }
                } else if (t == BISHOP || t == ROOK || t == QUEEN) {
                    static const int drs[8] = {-1,-1, 1, 1,-1, 1, 0, 0};
                    static const int dcs[8] = {-1, 1,-1, 1, 0, 0,-1, 1};
                    int dStart = (t == ROOK) ? 4 : 0;
                    int dEnd   = (t == BISHOP) ? 4 : 8;
                    for (int d = dStart; d < dEnd; ++d) {
                        int nr = r + drs[d], nc = c + dcs[d];
                        while (inBounds(nr, nc)) {
                            int target = board[nr][nc];
                            if (target == 0) {
                                if (!capturesOnly) out.push_back({r, c, nr, nc, 0, FLAG_NONE});
                            } else {
                                if (pieceSign(target) == enemy) {
                                    out.push_back({r, c, nr, nc, 0, FLAG_CAPTURE});
                                }
                                break;
                            }
                            nr += drs[d];
                            nc += dcs[d];
                        }
                    }
                } else if (t == KING) {
                    for (int dr = -1; dr <= 1; ++dr) {
                        for (int dc = -1; dc <= 1; ++dc) {
                            if (dr == 0 && dc == 0) continue;
                            int nr = r + dr, nc = c + dc;
                            if (!inBounds(nr, nc)) continue;
                            int target = board[nr][nc];
                            if (target == 0) {
                                if (!capturesOnly) out.push_back({r, c, nr, nc, 0, FLAG_NONE});
                            } else if (pieceSign(target) == enemy) {
                                out.push_back({r, c, nr, nc, 0, FLAG_CAPTURE});
                            }
                        }
                    }

                    // Castling (only when not capturesOnly)
                    if (!capturesOnly) {
                        if (whiteToMove && r == 7 && c == 4 && !isSquareAttacked(7, 4, false)) {
                            if ((castling & CASTLE_WK) &&
                                board[7][5] == 0 && board[7][6] == 0 &&
                                board[7][7] == ROOK &&
                                !isSquareAttacked(7, 5, false) &&
                                !isSquareAttacked(7, 6, false)) {
                                out.push_back({7, 4, 7, 6, 0, FLAG_CASTLE});
                            }
                            if ((castling & CASTLE_WQ) &&
                                board[7][3] == 0 && board[7][2] == 0 && board[7][1] == 0 &&
                                board[7][0] == ROOK &&
                                !isSquareAttacked(7, 3, false) &&
                                !isSquareAttacked(7, 2, false)) {
                                out.push_back({7, 4, 7, 2, 0, FLAG_CASTLE});
                            }
                        } else if (!whiteToMove && r == 0 && c == 4 && !isSquareAttacked(0, 4, true)) {
                            if ((castling & CASTLE_BK) &&
                                board[0][5] == 0 && board[0][6] == 0 &&
                                board[0][7] == -ROOK &&
                                !isSquareAttacked(0, 5, true) &&
                                !isSquareAttacked(0, 6, true)) {
                                out.push_back({0, 4, 0, 6, 0, FLAG_CASTLE});
                            }
                            if ((castling & CASTLE_BQ) &&
                                board[0][3] == 0 && board[0][2] == 0 && board[0][1] == 0 &&
                                board[0][0] == -ROOK &&
                                !isSquareAttacked(0, 3, true) &&
                                !isSquareAttacked(0, 2, true)) {
                                out.push_back({0, 4, 0, 2, 0, FLAG_CASTLE});
                            }
                        }
                    }
                }
            }
        }
    }

    void generateLegalMoves(std::vector<Move>& out, bool capturesOnly = false) const {
        std::vector<Move> pseudo;
        pseudo.reserve(64);
        generatePseudoLegalMoves(pseudo, capturesOnly);
        out.clear();
        out.reserve(pseudo.size());
        bool moverIsWhite = whiteToMove;
        for (const Move& m : pseudo) {
            Position next = *this;
            next.applyMoveUnchecked(m);
            if (!next.isInCheck(moverIsWhite)) {
                out.push_back(m);
            }
        }
    }

    // Check if an en passant capture is actually legal in this position (for exact FIDE Zobrist key).
    bool hasLegalEnPassant() const {
        if (epRow < 0 || epCol < 0) return false;
        int pawnRow = whiteToMove ? (epRow + 1) : (epRow - 1);
        int myPawn = whiteToMove ? PAWN : -PAWN;
        for (int dc : {-1, 1}) {
            int pc = epCol + dc;
            if (!inBounds(pawnRow, pc)) continue;
            if (board[pawnRow][pc] != myPawn) continue;
            Move m{pawnRow, pc, epRow, epCol, 0, static_cast<uint8_t>(FLAG_CAPTURE | FLAG_ENPASSANT)};
            Position next = *this;
            next.applyMoveUnchecked(m);
            if (!next.isInCheck(whiteToMove)) return true;
        }
        return false;
    }

    uint64_t computeHash() const {
        const Zobrist& z = zobristTable();
        uint64_t h = 0;
        for (int r = 0; r < 8; ++r) {
            for (int c = 0; c < 8; ++c) {
                int p = board[r][c];
                if (p != 0) {
                    h ^= z.piece[Zobrist::pieceIndex(p)][r * 8 + c];
                }
            }
        }
        if (!whiteToMove) h ^= z.sideToMove;
        h ^= z.castling[castling & 0x0F];
        if (hasLegalEnPassant()) {
            h ^= z.epFile[epCol];
        }
        return h;
    }

    bool isInsufficientMaterial() const {
        int whiteBishops = 0, blackBishops = 0;
        int whiteKnights = 0, blackKnights = 0;
        int whiteBishopColor = -1, blackBishopColor = -1;

        for (int r = 0; r < 8; ++r) {
            for (int c = 0; c < 8; ++c) {
                int p = board[r][c];
                if (p == 0) continue;
                int t = pieceType(p);
                if (t == PAWN || t == ROOK || t == QUEEN) return false;
                if (t == BISHOP) {
                    if (p > 0) { ++whiteBishops; whiteBishopColor = (r + c) % 2; }
                    else       { ++blackBishops; blackBishopColor = (r + c) % 2; }
                } else if (t == KNIGHT) {
                    if (p > 0) ++whiteKnights;
                    else       ++blackKnights;
                }
            }
        }

        int whiteMinor = whiteBishops + whiteKnights;
        int blackMinor = blackBishops + blackKnights;
        if (whiteMinor == 0 && blackMinor == 0) return true; // K vs K
        if ((whiteMinor == 1 && blackMinor == 0) || (whiteMinor == 0 && blackMinor == 1)) return true; // K+B/N vs K
        if (whiteBishops == 1 && blackBishops == 1 && whiteKnights == 0 && blackKnights == 0 &&
            whiteBishopColor == blackBishopColor) return true; // K+B vs K+B same color
        return false;
    }

    // FIDE timeout rule: does `white` have enough material to theoretically deliver checkmate?
    bool hasSufficientMatingMaterial(bool white) const {
        int bishops = 0, knights = 0;
        for (int r = 0; r < 8; ++r) {
            for (int c = 0; c < 8; ++c) {
                int p = board[r][c];
                if (p == 0 || (p > 0) != white) continue;
                int t = pieceType(p);
                if (t == PAWN || t == ROOK || t == QUEEN) return true;
                if (t == BISHOP) ++bishops;
                else if (t == KNIGHT) ++knights;
            }
        }
        return (bishops >= 2) || (bishops >= 1 && knights >= 1) || (knights >= 2);
    }
};

struct HistoryEntry {
    Position pos;
    uint64_t hash = 0;
    Move lastMove;
    std::string san;
};

inline std::string formatMoveSAN(const Position& prevPos, const std::vector<Move>& prevLegal,
                                 const Move& move, const Position& nextPos,
                                 bool nextHasLegalMoves) {
    auto pieceLetter = [](int t) -> char {
        switch (t) {
            case ROOK:   return 'R';
            case KNIGHT: return 'N';
            case BISHOP: return 'B';
            case QUEEN:  return 'Q';
            case KING:   return 'K';
            default:     return '\0';
        }
    };

    std::string s;
    if (move.isCastle()) {
        s = (move.toCol == 6) ? "O-O" : "O-O-O";
    } else {
        int moving = prevPos.board[move.fromRow][move.fromCol];
        int t = pieceType(moving);
        if (t == PAWN) {
            if (move.isCapture()) {
                s += static_cast<char>('a' + move.fromCol);
                s += 'x';
            }
        } else {
            s += pieceLetter(t);
            // Disambiguation among legal moves of the same piece type to the same target
            bool sameFile = false, sameRank = false, ambig = false;
            for (const Move& other : prevLegal) {
                if (other.fromRow == move.fromRow && other.fromCol == move.fromCol) continue;
                if (other.toRow != move.toRow || other.toCol != move.toCol) continue;
                if (prevPos.board[other.fromRow][other.fromCol] != moving) continue;
                ambig = true;
                if (other.fromCol == move.fromCol) sameFile = true;
                if (other.fromRow == move.fromRow) sameRank = true;
            }
            if (ambig) {
                if (!sameFile) {
                    s += static_cast<char>('a' + move.fromCol);
                } else if (!sameRank) {
                    s += static_cast<char>('8' - move.fromRow);
                } else {
                    s += static_cast<char>('a' + move.fromCol);
                    s += static_cast<char>('8' - move.fromRow);
                }
            }
            if (move.isCapture()) s += 'x';
        }
        s += static_cast<char>('a' + move.toCol);
        s += static_cast<char>('8' - move.toRow);
        if (move.promotion != 0) {
            s += '=';
            s += pieceLetter(move.promotion);
        }
    }

    if (nextPos.isInCheck(nextPos.whiteToMove)) {
        s += nextHasLegalMoves ? '+' : '#';
    }
    return s;
}

class Game {
public:
    Position pos;
    std::vector<Move> legalMoves;
    std::vector<HistoryEntry> history;
    GameStatus status = GameStatus::Playing;
    Move lastMove;

    Game() { reset(); }

    void reset() {
        pos.setStartPosition();
        history.clear();
        lastMove = Move{};
        uint64_t h = pos.computeHash();
        history.push_back({pos, h, Move{}, ""});
        recomputeState();
    }

    void loadFEN(const std::string& fen) {
        pos.loadFEN(fen);
        history.clear();
        lastMove = Move{};
        uint64_t h = pos.computeHash();
        history.push_back({pos, h, Move{}, ""});
        recomputeState();
    }

    void recomputeState() {
        pos.generateLegalMoves(legalMoves);
        recomputeStateFromLegal();
    }

    bool isThreefoldRepetition() const {
        if (history.empty()) return false;
        uint64_t current = history.back().hash;
        int count = 0;
        for (const auto& h : history) {
            if (h.hash == current) ++count;
        }
        return count >= 3;
    }

    std::vector<Move> getLegalMovesFrom(int r, int c) const {
        std::vector<Move> result;
        if (status != GameStatus::Playing) return result;
        for (const Move& m : legalMoves) {
            if (m.fromRow == r && m.fromCol == c) result.push_back(m);
        }
        return result;
    }

    std::vector<Move> getLegalMovesBetween(int fr, int fc, int tr, int tc) const {
        std::vector<Move> result;
        if (status != GameStatus::Playing) return result;
        for (const Move& m : legalMoves) {
            if (m.fromRow == fr && m.fromCol == fc && m.toRow == tr && m.toCol == tc)
                result.push_back(m);
        }
        return result;
    }

    bool makeMove(const Move& candidate) {
        if (status != GameStatus::Playing) return false;
        for (const Move& m : legalMoves) {
            if (m == candidate) {
                Move executed = m; // Copy before legalMoves is regenerated/reallocated
                Position prevPos = pos;
                std::vector<Move> prevLegal = legalMoves;
                pos.applyMoveUnchecked(executed);
                lastMove = executed;
                uint64_t h = pos.computeHash();
                pos.generateLegalMoves(legalMoves);
                std::string san = formatMoveSAN(prevPos, prevLegal, executed, pos, !legalMoves.empty());
                history.push_back({pos, h, executed, san});
                recomputeStateFromLegal();
                return true;
            }
        }
        return false;
    }

    void recomputeStateFromLegal() {
        if (legalMoves.empty()) {
            if (pos.isInCheck(pos.whiteToMove)) {
                status = pos.whiteToMove ? GameStatus::BlackWinsCheckmate
                                         : GameStatus::WhiteWinsCheckmate;
            } else {
                status = GameStatus::DrawStalemate;
            }
            return;
        }
        if (pos.halfmoveClock >= 100) {
            status = GameStatus::DrawFiftyMove;
            return;
        }
        if (isThreefoldRepetition()) {
            status = GameStatus::DrawThreefold;
            return;
        }
        if (pos.isInsufficientMaterial()) {
            status = GameStatus::DrawInsufficientMaterial;
            return;
        }
        status = GameStatus::Playing;
    }

    bool canUndo() const {
        return history.size() > 1;
    }

    bool undo(int plies = 1) {
        bool did = false;
        while (plies > 0 && history.size() > 1) {
            history.pop_back();
            --plies;
            did = true;
        }
        if (did) {
            pos = history.back().pos;
            lastMove = history.back().lastMove;
            recomputeState();
        }
        return did;
    }

    bool isInCheck() const {
        return pos.isInCheck(pos.whiteToMove);
    }

    bool isGameOver() const {
        return status != GameStatus::Playing;
    }

    void flagTimeout(bool whiteTimedOut) {
        if (status != GameStatus::Playing) return;
        bool opponent = !whiteTimedOut;
        if (!pos.hasSufficientMatingMaterial(opponent)) {
            status = GameStatus::DrawTimeoutInsufficientMaterial;
        } else {
            status = whiteTimedOut ? GameStatus::BlackWinsTimeout : GameStatus::WhiteWinsTimeout;
        }
    }

    void resign(bool whiteResigned) {
        if (status != GameStatus::Playing) return;
        status = whiteResigned ? GameStatus::BlackWinsResignation : GameStatus::WhiteWinsResignation;
    }

    std::string pgnResult() const {
        switch (status) {
            case GameStatus::WhiteWinsCheckmate:
            case GameStatus::WhiteWinsTimeout:
            case GameStatus::WhiteWinsResignation:
                return "1-0";
            case GameStatus::BlackWinsCheckmate:
            case GameStatus::BlackWinsTimeout:
            case GameStatus::BlackWinsResignation:
                return "0-1";
            case GameStatus::DrawStalemate:
            case GameStatus::DrawFiftyMove:
            case GameStatus::DrawThreefold:
            case GameStatus::DrawInsufficientMaterial:
            case GameStatus::DrawTimeoutInsufficientMaterial:
                return "1/2-1/2";
            default:
                return "*";
        }
    }

    std::string exportPGN(const std::string& whiteName = "White",
                          const std::string& blackName = "Black") const {
        std::time_t now = std::time(nullptr);
        std::tm localTm{};
#ifdef _WIN32
        localtime_s(&localTm, &now);
#else
        localtime_r(&now, &localTm);
#endif
        std::ostringstream dateBuf;
        dateBuf << std::put_time(&localTm, "%Y.%m.%d");

        std::string res = pgnResult();
        std::ostringstream out;
        out << "[Event \"Casual Game\"]\n"
            << "[Site \"Desktop Chess\"]\n"
            << "[Date \"" << dateBuf.str() << "\"]\n"
            << "[White \"" << whiteName << "\"]\n"
            << "[Black \"" << blackName << "\"]\n"
            << "[Result \"" << res << "\"]\n\n";

        int plies = static_cast<int>(history.size()) - 1;
        int col = 0;
        for (int i = 1; i <= plies; ++i) {
            std::string token;
            if (i % 2 == 1) token = std::to_string((i + 1) / 2) + ". " + history[i].san;
            else            token = history[i].san;
            if (col > 0 && col + static_cast<int>(token.size()) + 1 > 78) {
                out << "\n";
                col = 0;
            } else if (col > 0) {
                out << " ";
                ++col;
            }
            out << token;
            col += static_cast<int>(token.size());
        }
        if (col > 0) out << " ";
        out << res << "\n";
        return out.str();
    }
};

struct MaterialSummary {
    // Piece types captured BY white (black pieces missing), sorted Q,R,B,N,P
    std::vector<int> capturedByWhite;
    // Piece types captured BY black (white pieces missing), sorted Q,R,B,N,P
    std::vector<int> capturedByBlack;
    int materialDiff = 0; // positive = white ahead, negative = black ahead
};

inline MaterialSummary computeMaterial(const Position& pos) {
    // Standard material values for UI display
    constexpr int VAL[7] = {0, 5, 3, 3, 9, 0, 1};
    // Initial piece counts per side (indexed by PieceType: 0, R, N, B, Q, K, P)
    constexpr int START_CNT[7] = {0, 2, 2, 2, 1, 1, 8};
    int wCnt[7]{}, bCnt[7]{};
    int wMat = 0, bMat = 0;

    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            int p = pos.board[r][c];
            if (p == 0) continue;
            int t = pieceType(p);
            if (p > 0) { ++wCnt[t]; wMat += VAL[t]; }
            else       { ++bCnt[t]; bMat += VAL[t]; }
        }
    }

    MaterialSummary out;
    out.materialDiff = wMat - bMat;
    const int order[5] = {QUEEN, ROOK, BISHOP, KNIGHT, PAWN};
    for (int t : order) {
        for (int i = bCnt[t]; i < START_CNT[t]; ++i) out.capturedByWhite.push_back(-t);
        for (int i = wCnt[t]; i < START_CNT[t]; ++i) out.capturedByBlack.push_back(t);
    }
    return out;
}

// -------------------- Chess AI (Alpha-Beta + Quiescence + PeSTO-style eval) --------------------
namespace ai {

constexpr int INF = 30000;
constexpr int MATE = 29000;

// Piece values (indexed by PieceType: 0, R, N, B, Q, K, P)
constexpr int MG_VAL[7] = {0, 477, 337, 365, 1025, 0, 82};
constexpr int EG_VAL[7] = {0, 512, 281, 297,  936, 0, 94};
constexpr int PHASE_W[7] = {0, 2, 1, 1, 4, 0, 0};

// Piece-square tables from White's perspective (row 0 = rank 8, row 7 = rank 1)
constexpr int PST_PAWN_MG[64] = {
      0,   0,   0,   0,   0,   0,   0,   0,
     98, 134,  61,  95,  68, 126,  34, -11,
     -6,   7,  26,  31,  65,  56,  25, -20,
    -14,  13,   6,  21,  23,  12,  17, -23,
    -27,  -2,  -5,  12,  17,   6,  10, -25,
    -26,  -4,  -4, -10,   3,   3,  33, -12,
    -35,  -1, -20, -23, -15,  24,  38, -22,
      0,   0,   0,   0,   0,   0,   0,   0
};

constexpr int PST_PAWN_EG[64] = {
      0,   0,   0,   0,   0,   0,   0,   0,
    178, 173, 158, 134, 147, 132, 165, 187,
     94, 100,  85,  67,  56,  53,  82,  84,
     32,  24,  13,   5,  -2,   4,  17,  17,
     13,   9,  -3,  -7,  -7,  -8,   3,  -1,
      4,   7,  -6,   1,   0,  -5,  -1,  -8,
     13,   8,   8,  10,  13,   0,   2,  -7,
      0,   0,   0,   0,   0,   0,   0,   0
};

constexpr int PST_KNIGHT_MG[64] = {
   -167, -89, -34, -49,  61, -97, -15,-107,
    -73, -41,  72,  36,  23,  62,   7, -17,
    -47,  60,  37,  65,  84, 129,  73,  44,
     -9,  17,  19,  53,  37,  69,  18,  22,
    -13,   4,  16,  13,  28,  19,  21,  -8,
    -23,  -9,  12,  10,  19,  17,  25, -16,
    -29, -53, -12,  -3,  -1,  18, -14, -19,
   -105, -21, -58, -33, -17, -28, -19, -23
};

constexpr int PST_KNIGHT_EG[64] = {
    -58, -38, -13, -28, -31, -27, -63, -99,
    -25,  -8, -25,  -2,  -9, -25, -24, -52,
    -24, -20,  10,   9,  -1,  -9, -19, -41,
    -17,   3,  22,  22,  22,  11,   8, -18,
    -18,  -6,  16,  25,  16,  17,   4, -18,
    -23,  -3,  -1,  15,  10,  -3, -20, -22,
    -42, -20, -10,  -5,  -2, -20, -23, -44,
    -29, -51, -23, -15, -22, -18, -50, -64
};

constexpr int PST_BISHOP_MG[64] = {
    -29,   4, -82, -37, -25, -42,   7,  -8,
    -26,  16, -18, -13,  30,  59,  18, -47,
    -16,  37,  43,  40,  35,  50,  37,  -2,
     -4,   5,  19,  50,  37,  37,   7,  -2,
     -6,  13,  13,  26,  34,  12,  10,   4,
      0,  15,  15,  15,  14,  27,  18,  10,
      4,  15,  16,   0,   7,  21,  33,   1,
    -33,  -3, -14, -21, -13, -12, -39, -21
};

constexpr int PST_BISHOP_EG[64] = {
    -14, -21, -11,  -8,  -7,  -9, -17, -24,
     -8,  -4,   7, -12,  -3, -13,  -4, -14,
      2,  -8,   0,  -1,  -2,   6,   0,   4,
     -3,   9,  12,   9,  14,  10,   3,   2,
     -6,   3,  13,  19,   7,  10,  -3,  -9,
    -12,  -3,   8,  10,  13,   3,  -7, -15,
    -14, -18,  -7,  -1,   4,  -9, -15, -27,
    -23,  -9, -23,  -5,  -9, -16,  -5, -17
};

constexpr int PST_ROOK_MG[64] = {
     32,  42,  32,  51,  63,   9,  31,  43,
     27,  32,  58,  62,  80,  67,  26,  44,
     -5,  19,  26,  36,  17,  45,  61,  16,
    -24, -11,   7,  26,  24,  35,  -8, -20,
    -36, -26, -12,  -1,   9,  -7,   6, -23,
    -45, -25, -16, -17,   3,   0,  -5, -33,
    -44, -16, -20,  -9,  -1,  11,  -6, -71,
    -19, -13,   1,  17,  16,   7, -37, -26
};

constexpr int PST_ROOK_EG[64] = {
     13,  10,  18,  15,  12,  12,   8,   5,
     11,  13,  13,  11,  -3,   3,   8,   3,
      7,   7,   7,   5,   4,  -3,  -5,  -3,
      4,   3,  13,   1,   2,   1,  -1,   2,
      3,   5,   8,   4,  -5,  -6,  -8, -11,
     -4,   0,  -5,  -1,  -7, -12,  -8, -16,
     -6,  -6,   0,   2,  -9,  -9, -11,  -3,
     -9,   2,   3,  -1,  -5, -13,   4, -20
};

constexpr int PST_QUEEN_MG[64] = {
    -28,   0,  29,  12,  59,  44,  43,  45,
    -24, -39,  -5,   1, -16,  57,  28,  54,
    -13, -17,   7,   8,  29,  56,  47,  57,
    -27, -27, -16, -16,  -1,  17,  -2,   1,
     -9, -26,  -9, -10,  -2,  -4,   3,  -3,
    -14,   2, -11,  -2,  -5,   2,  14,   5,
    -35,  -8,  11,   2,   8,  15,  -3,   1,
     -1, -18,  -9,  10, -15, -25, -31, -50
};

constexpr int PST_QUEEN_EG[64] = {
     -9,  22,  22,  27,  27,  19,  10,  20,
    -17,  20,  32,  41,  58,  25,  30,   0,
    -20,   6,   9,  49,  47,  35,  19,   9,
      3,  22,  24,  45,  57,  40,  57,  36,
    -18,  28,  19,  47,  31,  34,  39,  23,
    -16, -27,  15,   6,   9,  17,  10,   5,
    -22, -23, -30, -16, -16, -23, -36, -32,
    -33, -28, -22, -43,  -5, -32, -20, -41
};

constexpr int PST_KING_MG[64] = {
    -65,  23,  16, -15, -56, -34,   2,  13,
     29,  -1, -20,  -7,  -8,  -4, -38, -29,
     -9,  24,   2, -16, -20,   6,  22, -22,
    -17, -20, -12, -27, -30, -25, -14, -36,
    -49,  -1, -27, -39, -46, -44, -33, -51,
    -14, -14, -22, -46, -44, -30, -15, -27,
      1,   7,  -8, -64, -43, -16,   9,   8,
    -15,  36,  12, -54,   8, -28,  24,  14
};

constexpr int PST_KING_EG[64] = {
    -74, -35, -18, -18, -11,  15,   4, -17,
    -12,  17,  14,  17,  17,  38,  23,  11,
     10,  17,  23,  15,  20,  45,  44,  13,
     -8,  22,  24,  27,  26,  33,  26,   3,
    -18,  -4,  21,  24,  27,  23,   9, -11,
    -19,  -3,  11,  21,  23,  16,   7,  -9,
    -27, -11,   4,  13,  14,   4,  -5, -17,
    -53, -34, -21, -11, -28, -14, -24, -43
};

inline int evaluate(const Position& pos) {
    int mgWhite = 0, egWhite = 0;
    int mgBlack = 0, egBlack = 0;
    int phase = 0;
    int whiteBishops = 0, blackBishops = 0;

    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            int p = pos.board[r][c];
            if (p == 0) continue;
            bool w = p > 0;
            int t = pieceType(p);
            int sq = w ? (r * 8 + c) : ((7 - r) * 8 + c);

            int mg = MG_VAL[t], eg = EG_VAL[t];
            switch (t) {
                case PAWN:   mg += PST_PAWN_MG[sq];   eg += PST_PAWN_EG[sq];   break;
                case KNIGHT: mg += PST_KNIGHT_MG[sq]; eg += PST_KNIGHT_EG[sq]; break;
                case BISHOP:
                    mg += PST_BISHOP_MG[sq]; eg += PST_BISHOP_EG[sq];
                    if (w) ++whiteBishops; else ++blackBishops;
                    break;
                case ROOK:   mg += PST_ROOK_MG[sq];   eg += PST_ROOK_EG[sq];   break;
                case QUEEN:  mg += PST_QUEEN_MG[sq];  eg += PST_QUEEN_EG[sq];  break;
                case KING:   mg += PST_KING_MG[sq];   eg += PST_KING_EG[sq];   break;
                default: break;
            }
            phase += PHASE_W[t];
            if (w) { mgWhite += mg; egWhite += eg; }
            else   { mgBlack += mg; egBlack += eg; }
        }
    }

    if (whiteBishops >= 2) { mgWhite += 30; egWhite += 45; }
    if (blackBishops >= 2) { mgBlack += 30; egBlack += 45; }

    int mgPhase = std::min(phase, 24);
    int egPhase = 24 - mgPhase;
    int mgScore = mgWhite - mgBlack;
    int egScore = egWhite - egBlack;
    int score = (mgScore * mgPhase + egScore * egPhase) / 24;
    return pos.whiteToMove ? score : -score;
}

inline int scoreMove(const Position& pos, const Move& m, const Move& pvMove) {
    if (m == pvMove) return 100000;
    int score = 0;
    if (m.isCapture()) {
        int victim = m.isEnPassant() ? PAWN : pieceType(pos.board[m.toRow][m.toCol]);
        int attacker = pieceType(pos.board[m.fromRow][m.fromCol]);
        score += 10000 + MG_VAL[victim] * 10 - MG_VAL[attacker];
    }
    if (m.promotion != 0) {
        score += 9000 + MG_VAL[m.promotion];
    }
    if (m.isCastle()) score += 500;
    return score;
}

inline int evaluateWhitePerspective(const Position& pos) {
    int s = evaluate(pos);
    return pos.whiteToMove ? s : -s;
}

// Compact 16-bit move packing for transposition table
inline uint16_t packMove(const Move& m) {
    if (!m.isValid()) return 0;
    return static_cast<uint16_t>(
        ((m.fromRow & 7) << 0)  |
        ((m.fromCol & 7) << 3)  |
        ((m.toRow   & 7) << 6)  |
        ((m.toCol   & 7) << 9)  |
        ((m.promotion & 7) << 12) |
        (1u << 15)
    );
}

inline bool matchesPackedMove(const Move& m, uint16_t packed) {
    if ((packed & (1u << 15)) == 0) return false;
    return m.fromRow == ((packed >> 0) & 7) &&
           m.fromCol == ((packed >> 3) & 7) &&
           m.toRow   == ((packed >> 6) & 7) &&
           m.toCol   == ((packed >> 9) & 7) &&
           m.promotion == ((packed >> 12) & 7);
}

enum TTFlag : uint8_t {
    TT_EMPTY = 0,
    TT_EXACT = 1,
    TT_LOWER = 2,
    TT_UPPER = 3
};

struct TTEntry {
    uint64_t key = 0;
    int16_t score = 0;
    int8_t depth = -1;
    uint8_t flag = TT_EMPTY;
    uint16_t bestMove = 0;
};

class TranspositionTable {
public:
    static constexpr size_t SIZE = 1u << 19; // 524,288 entries (~8 MB)
    static constexpr size_t MASK = SIZE - 1;
    std::vector<TTEntry> table;

    TranspositionTable() : table(SIZE) {}

    void clear() {
        std::fill(table.begin(), table.end(), TTEntry{});
    }

    const TTEntry* probe(uint64_t key) const {
        const TTEntry& e = table[key & MASK];
        if (e.flag != TT_EMPTY && e.key == key) return &e;
        return nullptr;
    }

    void store(uint64_t key, int depth, int score, TTFlag flag, uint16_t bestMove, int ply) {
        TTEntry& e = table[key & MASK];
        if (e.flag == TT_EMPTY || e.key != key || depth >= e.depth) {
            int adjScore = score;
            if (adjScore > MATE - 100) adjScore += ply;
            else if (adjScore < -MATE + 100) adjScore -= ply;
            e.key = key;
            e.depth = static_cast<int8_t>(std::clamp(depth, -1, 120));
            e.score = static_cast<int16_t>(std::clamp(adjScore, -INF, INF));
            e.flag = flag;
            if (bestMove != 0) e.bestMove = bestMove;
        }
    }

    static int adjustProbedScore(int score, int ply) {
        if (score > MATE - 100) return score - ply;
        if (score < -MATE + 100) return score + ply;
        return score;
    }
};

inline TranspositionTable& sharedTT() {
    static TranspositionTable tt;
    return tt;
}

struct SearchContext {
    std::atomic<bool>* stop = nullptr;
    std::chrono::steady_clock::time_point deadline;
    TranspositionTable* tt = nullptr;
    uint64_t nodes = 0;
    bool timedOut = false;

    bool shouldStop() {
        if (stop && stop->load(std::memory_order_relaxed)) {
            timedOut = true;
            return true;
        }
        if ((nodes & 2047) == 0 && std::chrono::steady_clock::now() >= deadline) {
            timedOut = true;
            return true;
        }
        return false;
    }
};

inline int quiesce(const Position& pos, int alpha, int beta, SearchContext& ctx, int qDepth) {
    ++ctx.nodes;
    if (ctx.shouldStop()) return 0;

    bool inCheck = pos.isInCheck(pos.whiteToMove);
    if (!inCheck) {
        int standPat = evaluate(pos);
        if (standPat >= beta) return beta;
        if (standPat > alpha) alpha = standPat;
        if (qDepth >= 4) return standPat;
    } else if (qDepth >= 6) {
        return evaluate(pos);
    }

    std::vector<Move> moves;
    pos.generateLegalMoves(moves, !inCheck);
    if (moves.empty()) {
        if (inCheck) return -MATE + qDepth;
        return alpha;
    }

    Move emptyPv;
    std::sort(moves.begin(), moves.end(), [&](const Move& a, const Move& b) {
        return scoreMove(pos, a, emptyPv) > scoreMove(pos, b, emptyPv);
    });

    for (const Move& m : moves) {
        Position next = pos;
        next.applyMoveUnchecked(m);
        int score = -quiesce(next, -beta, -alpha, ctx, qDepth + 1);
        if (ctx.timedOut) return 0;
        if (score >= beta) return beta;
        if (score > alpha) alpha = score;
    }
    return alpha;
}

inline int negamax(const Position& pos, int depth, int alpha, int beta, int ply,
                   SearchContext& ctx, std::vector<uint64_t>& pathHashes, Move& bestOut) {
    ++ctx.nodes;
    if (ctx.shouldStop()) return 0;

    uint64_t hash = pos.computeHash();
    if (ply > 0) {
        if (pos.halfmoveClock >= 100 || pos.isInsufficientMaterial()) return 0;
        int reps = 0;
        for (uint64_t h : pathHashes) {
            if (h == hash) ++reps;
        }
        if (reps >= 2) return 0; // Repetition draw in search
    }

    int origAlpha = alpha;
    uint16_t ttMovePacked = 0;
    if (ctx.tt) {
        if (const TTEntry* e = ctx.tt->probe(hash)) {
            ttMovePacked = e->bestMove;
            if (ply > 0 && e->depth >= depth) {
                int s = TranspositionTable::adjustProbedScore(e->score, ply);
                if (e->flag == TT_EXACT) return s;
                if (e->flag == TT_LOWER) alpha = std::max(alpha, s);
                else if (e->flag == TT_UPPER) beta = std::min(beta, s);
                if (alpha >= beta) return s;
            }
        }
    }

    bool inCheck = pos.isInCheck(pos.whiteToMove);
    if (inCheck && ply < 12) depth += 1; // Check extension

    if (depth <= 0) {
        return quiesce(pos, alpha, beta, ctx, 0);
    }

    std::vector<Move> moves;
    pos.generateLegalMoves(moves);
    if (moves.empty()) {
        if (inCheck) return -MATE + ply;
        return 0; // Stalemate
    }

    Move pvHint = bestOut;
    if (!pvHint.isValid() && ttMovePacked != 0) {
        for (const Move& m : moves) {
            if (matchesPackedMove(m, ttMovePacked)) {
                pvHint = m;
                break;
            }
        }
    }
    std::sort(moves.begin(), moves.end(), [&](const Move& a, const Move& b) {
        return scoreMove(pos, a, pvHint) > scoreMove(pos, b, pvHint);
    });

    pathHashes.push_back(hash);

    int bestScore = -INF;
    Move localBest = moves[0];

    for (const Move& m : moves) {
        Position next = pos;
        next.applyMoveUnchecked(m);
        Move childBest;
        int score = -negamax(next, depth - 1, -beta, -alpha, ply + 1, ctx, pathHashes, childBest);
        if (ctx.timedOut) {
            pathHashes.pop_back();
            return 0;
        }

        if (score > bestScore) {
            bestScore = score;
            localBest = m;
        }
        if (score > alpha) alpha = score;
        if (alpha >= beta) break;
    }

    pathHashes.pop_back();

    if (ctx.tt) {
        TTFlag flag = TT_EXACT;
        if (bestScore <= origAlpha) flag = TT_UPPER;
        else if (bestScore >= beta) flag = TT_LOWER;
        ctx.tt->store(hash, depth, bestScore, flag, packMove(localBest), ply);
    }

    bestOut = localBest;
    return bestScore;
}

inline Move lookupOpeningBook(const Game& game, std::mt19937& rng) {
    struct BookEntry {
        const char* line;
        std::initializer_list<const char*> replies;
    };
    static const BookEntry BOOK[] = {
        {"", {"e2e4", "d2d4", "c2c4", "g1f3"}},
        // Responses to 1. e4
        {"e2e4", {"e7e5", "c7c5", "e7e6", "c7c6"}},
        {"e2e4 e7e5", {"g1f3", "f1c4", "b1c3"}},
        {"e2e4 e7e5 g1f3", {"b8c6", "g8f6"}},
        {"e2e4 e7e5 g1f3 b8c6", {"f1b5", "f1c4", "d2d4"}},
        {"e2e4 e7e5 g1f3 b8c6 f1b5", {"a7a6", "g8f6"}},
        {"e2e4 e7e5 g1f3 b8c6 f1c4", {"f8c5", "g8f6"}},
        {"e2e4 e7e5 g1f3 b8c6 f1c4 f8c5", {"c2c3", "d2d3", "e1g1"}},
        {"e2e4 e7e5 g1f3 g8f6", {"f3e5", "d2d3", "b1c3"}},
        // Sicilian
        {"e2e4 c7c5", {"g1f3", "b1c3", "c2c3"}},
        {"e2e4 c7c5 g1f3", {"d7d6", "b8c6", "e7e6"}},
        {"e2e4 c7c5 g1f3 d7d6", {"d2d4", "f1b5"}},
        {"e2e4 c7c5 g1f3 b8c6", {"d2d4", "f1b5"}},
        // French & Caro-Kann
        {"e2e4 e7e6", {"d2d4"}},
        {"e2e4 e7e6 d2d4", {"d7d5"}},
        {"e2e4 c7c6", {"d2d4"}},
        {"e2e4 c7c6 d2d4", {"d7d5"}},
        // Responses to 1. d4
        {"d2d4", {"d7d5", "g8f6", "e7e6"}},
        {"d2d4 d7d5", {"c2c4", "g1f3", "c1f4"}},
        {"d2d4 d7d5 c2c4", {"e7e6", "c7c6", "d5c4"}},
        {"d2d4 d7d5 c2c4 e7e6", {"b1c3", "g1f3"}},
        {"d2d4 d7d5 c2c4 c7c6", {"g1f3", "b1c3"}},
        {"d2d4 g8f6", {"c2c4", "g1f3", "c1f4"}},
        {"d2d4 g8f6 c2c4", {"e7e6", "g7g6", "e7e5"}},
        {"d2d4 g8f6 c2c4 g7g6", {"b1c3", "g1f3"}},
        {"d2d4 g8f6 c2c4 e7e6", {"b1c3", "g1f3", "g2g3"}},
        // English & Reti
        {"c2c4", {"e7e5", "g8f6", "c7c5"}},
        {"g1f3", {"d7d5", "g8f6", "c7c5"}},
        {"g1f3 d7d5", {"d2d4", "c2c4", "g2g3"}}
    };

    int plies = static_cast<int>(game.history.size()) - 1;
    if (plies > 6) return Move{};

    std::string key;
    for (int i = 1; i <= plies; ++i) {
        if (i > 1) key += ' ';
        key += game.history[i].lastMove.toUCI();
    }

    for (const auto& entry : BOOK) {
        if (key == entry.line) {
            std::vector<Move> candidates;
            for (const char* uci : entry.replies) {
                for (const Move& m : game.legalMoves) {
                    if (m.toUCI() == uci) {
                        candidates.push_back(m);
                        break;
                    }
                }
            }
            if (!candidates.empty()) {
                std::uniform_int_distribution<size_t> d(0, candidates.size() - 1);
                return candidates[d(rng)];
            }
        }
    }
    return Move{};
}

struct SearchResult {
    Move move;
    int whiteEvalCp = 0; // Positive = White better
};

inline SearchResult findBestMoveWithScore(const Game& game, Difficulty diff,
                                          std::atomic<bool>* stopFlag = nullptr) {
    SearchResult res;
    res.whiteEvalCp = evaluateWhitePerspective(game.pos);
    if (game.legalMoves.empty()) return res;
    if (game.legalMoves.size() == 1) {
        res.move = game.legalMoves[0];
        return res;
    }

    static thread_local std::mt19937 rng(
        static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()));

    // Use opening book on Medium/Hard for varied, natural openings
    if (diff != Difficulty::Easy) {
        Move book = lookupOpeningBook(game, rng);
        if (book.isValid()) {
            res.move = book;
            return res;
        }
    }

    int maxDepth = 2;
    int timeMs = 300;
    int jitter = 0;

    switch (diff) {
        case Difficulty::Easy:   maxDepth = 1; timeMs = 200;  jitter = 140; break;
        case Difficulty::Medium: maxDepth = 3; timeMs = 700;  jitter = 20;  break;
        case Difficulty::Hard:   maxDepth = 5; timeMs = 1500; jitter = 0;   break;
    }

    std::vector<uint64_t> historyHashes;
    historyHashes.reserve(game.history.size() + 16);
    for (size_t i = 0; i + 1 < game.history.size(); ++i) {
        historyHashes.push_back(game.history[i].hash);
    }

    SearchContext ctx;
    ctx.stop = stopFlag;
    ctx.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeMs);
    ctx.tt = &sharedTT();

    Move bestOverall = game.legalMoves[0];
    int bestScore = 0;

    if (jitter > 0) {
        std::vector<std::pair<int, Move>> scored;
        scored.reserve(game.legalMoves.size());
        std::uniform_int_distribution<int> noise(-jitter, jitter);
        std::vector<uint64_t> nextHashes = historyHashes;
        nextHashes.push_back(game.history.back().hash);

        for (const Move& m : game.legalMoves) {
            if (ctx.shouldStop()) break;
            Position next = game.pos;
            next.applyMoveUnchecked(m);
            Move dummy;
            int s = -negamax(next, maxDepth - 1, -INF, INF, 1, ctx, nextHashes, dummy);
            if (ctx.timedOut) break;
            scored.push_back({s + noise(rng), m});
        }
        if (!scored.empty()) {
            std::sort(scored.begin(), scored.end(),
                      [](const auto& a, const auto& b) { return a.first > b.first; });
            res.move = scored[0].second;
            int raw = scored[0].first;
            res.whiteEvalCp = game.pos.whiteToMove ? raw : -raw;
            return res;
        }
        res.move = bestOverall;
        return res;
    }

    // Hard: iterative deepening alpha-beta with transposition table
    for (int d = 1; d <= maxDepth; ++d) {
        Move iterBest = bestOverall;
        int score = negamax(game.pos, d, -INF, INF, 0, ctx, historyHashes, iterBest);
        if (ctx.timedOut) break;
        bestOverall = iterBest;
        bestScore = score;
        if (score >= MATE - 20) break; // Found forced mate
    }
    res.move = bestOverall;
    res.whiteEvalCp = game.pos.whiteToMove ? bestScore : -bestScore;
    return res;
}

inline Move findBestMove(const Game& game, Difficulty diff, std::atomic<bool>* stopFlag = nullptr) {
    return findBestMoveWithScore(game, diff, stopFlag).move;
}

} // namespace ai
} // namespace chess
