#include <SFML/Graphics.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "chess_engine.hpp"
#include "chess_sound.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace sf;

namespace {

constexpr double PI = 3.14159265358979323846;

constexpr float BASE_BOARD_PX = 504.f;
constexpr float BASE_BORDER   = 28.f;
constexpr float BASE_SQ       = 56.f;

constexpr unsigned int INIT_W = 1040;
constexpr unsigned int INIT_H = 700;
constexpr int MIN_WIN_W = 780;
constexpr int MIN_WIN_H = 560;

// Exact opaque bounding boxes measured from images/figures.png (340x120).
// Row 0 = Black/Gold (y 0..55), Row 1 = White/Silver (y 57..112).
// Columns = R, N, B, Q, K, P (PieceType 1..6).
constexpr int SPRITE_RECTS[2][6][4] = {
    {
        {  8,  4, 40, 52}, { 62,  1, 44, 55}, {114,  3, 52, 53},
        {170,  1, 52, 55}, {227,  2, 50, 53}, {294,  6, 28, 50}
    },
    {
        {  8, 60, 40, 52}, { 62, 57, 44, 55}, {114, 59, 52, 53},
        {170, 57, 52, 55}, {227, 58, 50, 53}, {294, 62, 28, 50}
    }
};

#ifdef _WIN32
// Jitter-free OS-level minimum window size enforcement via WM_GETMINMAXINFO
WNDPROC g_origWndProc = nullptr;
LRESULT CALLBACK MinSizeWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_GETMINMAXINFO) {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        mmi->ptMinTrackSize.x = MIN_WIN_W;
        mmi->ptMinTrackSize.y = MIN_WIN_H;
        return 0;
    }
    return CallWindowProcW(g_origWndProc, hwnd, msg, wp, lp);
}

void installMinSizeHook(WindowHandle handle) {
    HWND hwnd = static_cast<HWND>(handle);
    if (!hwnd) return;
    g_origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(MinSizeWndProc)));
}

std::filesystem::path getExeDir() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return std::filesystem::path(buf).parent_path();
    }
    return std::filesystem::current_path();
}

bool copyTextToClipboard(HWND hwnd, const std::string& text) {
    if (!OpenClipboard(hwnd)) return false;
    EmptyClipboard();
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
    if (!hMem) { CloseClipboard(); return false; }
    void* ptr = GlobalLock(hMem);
    if (ptr) {
        memcpy(ptr, text.c_str(), text.size() + 1);
        GlobalUnlock(hMem);
        SetClipboardData(CF_TEXT, hMem);
    }
    CloseClipboard();
    return ptr != nullptr;
}

void showFatalError(const std::wstring& msg) {
    MessageBoxW(nullptr, msg.c_str(), L"Chess - Missing Assets", MB_ICONERROR | MB_OK);
}
#else
void installMinSizeHook(WindowHandle) {}
std::filesystem::path getExeDir() { return std::filesystem::current_path(); }
bool copyTextToClipboard(WindowHandle, const std::string&) { return false; }
void showFatalError(const std::wstring&) {}
#endif

std::string resolveAssetPath(const std::string& relPath) {
    std::filesystem::path p1 = getExeDir() / relPath;
    if (std::filesystem::exists(p1)) return p1.string();
    std::filesystem::path p2 = std::filesystem::path(relPath);
    if (std::filesystem::exists(p2)) return p2.string();
    return p1.string();
}

IntRect exactPieceRect(int piece) {
    int sideIdx = (piece > 0) ? 1 : 0;
    int typeIdx = std::clamp(chess::pieceType(piece) - 1, 0, 5);
    const auto& r = SPRITE_RECTS[sideIdx][typeIdx];
    return IntRect(r[0], r[1], r[2], r[3]);
}

void drawFittedPiece(RenderWindow& window, const Texture& tex, int piece,
                     Vector2f boxPos, float boxSize, float scaleMul = 1.f,
                     uint8_t alpha = 255, bool bottomAlign = true) {
    IntRect ir = exactPieceRect(piece);
    Sprite s(tex, ir);
    float target = boxSize * 0.84f * scaleMul;
    float fitScale = target / static_cast<float>(std::max(ir.width, ir.height));
    if (chess::pieceType(piece) == chess::PAWN) fitScale *= 0.86f;
    s.setScale(fitScale, fitScale);
    float drawW = ir.width * fitScale;
    float drawH = ir.height * fitScale;
    float x = boxPos.x + (boxSize - drawW) * 0.5f;
    float y = bottomAlign
        ? (boxPos.y + boxSize - drawH - boxSize * 0.08f)
        : (boxPos.y + (boxSize - drawH) * 0.5f);
    s.setPosition(x, y);
    s.setColor(Color(255, 255, 255, alpha));
    window.draw(s);
}

void drawRoundedRect(RenderWindow& window, FloatRect r, float radius,
                     Color fill, Color outline = Color::Transparent,
                     float outlineThick = 0.f) {
    if (r.width <= 0.f || r.height <= 0.f) return;
    radius = std::min(radius, std::min(r.width, r.height) * 0.5f);
    constexpr int segs = 6;
    ConvexShape shape;
    shape.setPointCount(segs * 4);

    float corners[4][2] = {
        {r.left + r.width - radius, r.top + radius},
        {r.left + r.width - radius, r.top + r.height - radius},
        {r.left + radius,           r.top + r.height - radius},
        {r.left + radius,           r.top + radius}
    };
    double startAngles[4] = {-PI * 0.5, 0.0, PI * 0.5, PI};

    int idx = 0;
    for (int c = 0; c < 4; ++c) {
        for (int i = 0; i < segs; ++i) {
            double a = startAngles[c] + (PI * 0.5) * (static_cast<double>(i) / (segs - 1));
            shape.setPoint(idx++, Vector2f(
                corners[c][0] + static_cast<float>(std::cos(a)) * radius,
                corners[c][1] + static_cast<float>(std::sin(a)) * radius
            ));
        }
    }
    shape.setFillColor(fill);
    if (outlineThick > 0.f) {
        shape.setOutlineThickness(outlineThick);
        shape.setOutlineColor(outline);
    }
    window.draw(shape);
}

void drawGradientBg(RenderWindow& window, float w, float h, Color top, Color bot) {
    VertexArray quad(Quads, 4);
    quad[0] = Vertex(Vector2f(0.f, 0.f), top);
    quad[1] = Vertex(Vector2f(w,   0.f), top);
    quad[2] = Vertex(Vector2f(w,   h  ), bot);
    quad[3] = Vertex(Vector2f(0.f, h  ), bot);
    window.draw(quad);
}

void drawCenteredText(RenderWindow& window, const Font& font, const std::string& str,
                      unsigned int charSize, Color color, FloatRect area) {
    Text t(str, font, charSize);
    t.setFillColor(color);
    FloatRect b = t.getLocalBounds();
    t.setPosition(
        std::round(area.left + (area.width  - b.width)  * 0.5f - b.left),
        std::round(area.top  + (area.height - b.height) * 0.5f - b.top)
    );
    window.draw(t);
}

void drawArrow(RenderWindow& window, Vector2f fromCenter, Vector2f toCenter,
               float sqPx, Color color) {
    Vector2f dir = toCenter - fromCenter;
    float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
    if (len < sqPx * 0.25f) return;
    Vector2f u(dir.x / len, dir.y / len);
    Vector2f n(-u.y, u.x);

    float shaftW = std::max(5.f, sqPx * 0.14f);
    float headLen = std::max(14.f, sqPx * 0.38f);
    float headW = std::max(14.f, sqPx * 0.36f);

    Vector2f pStart = fromCenter + u * (sqPx * 0.18f);
    Vector2f pTip   = toCenter   - u * (sqPx * 0.08f);
    Vector2f pBase  = pTip - u * headLen;

    if (len > headLen + sqPx * 0.2f) {
        ConvexShape shaft;
        shaft.setPointCount(4);
        shaft.setPoint(0, pStart + n * (shaftW * 0.5f));
        shaft.setPoint(1, pBase  + n * (shaftW * 0.5f));
        shaft.setPoint(2, pBase  - n * (shaftW * 0.5f));
        shaft.setPoint(3, pStart - n * (shaftW * 0.5f));
        shaft.setFillColor(color);
        window.draw(shaft);
    }

    ConvexShape head;
    head.setPointCount(3);
    head.setPoint(0, pTip);
    head.setPoint(1, pBase + n * (headW * 0.5f));
    head.setPoint(2, pBase - n * (headW * 0.5f));
    head.setFillColor(color);
    window.draw(head);
}

enum class ScreenMode { Menu, Playing };
enum class PlayMode { TwoPlayer, VsComputer };
enum class SideChoice { White, Black, Random };
enum class BoardTheme { Wood = 0, Walnut = 1, Green = 2, Slate = 3 };
enum class TimeControl { Untimed = 0, Blitz3p2 = 1, Blitz5 = 2, Rapid10 = 3 };

struct TimeControlSpec {
    const char* label;
    float baseSeconds;
    float incrementSeconds;
};

constexpr TimeControlSpec TIME_SPECS[4] = {
    {"Untimed", 0.f,   0.f},
    {"3+2",     180.f, 2.f},
    {"5+0",     300.f, 0.f},
    {"10+0",    600.f, 0.f}
};

std::string themeName(BoardTheme t) {
    switch (t) {
        case BoardTheme::Wood:   return "Wood";
        case BoardTheme::Walnut: return "Walnut";
        case BoardTheme::Green:  return "Green";
        case BoardTheme::Slate:  return "Slate";
    }
    return "Wood";
}

std::string formatClock(float seconds) {
    int total = std::max(0, static_cast<int>(std::ceil(seconds)));
    int mins = total / 60;
    int secs = total % 60;
    std::ostringstream oss;
    oss << std::setfill('0') << std::setw(2) << mins << ":"
        << std::setw(2) << secs;
    return oss.str();
}

std::string difficultyName(chess::Difficulty d) {
    switch (d) {
        case chess::Difficulty::Easy:   return "Easy";
        case chess::Difficulty::Medium: return "Medium";
        case chess::Difficulty::Hard:   return "Hard";
    }
    return "Medium";
}

std::string gameOverTitle(chess::GameStatus s) {
    switch (s) {
        case chess::GameStatus::WhiteWinsCheckmate:
        case chess::GameStatus::WhiteWinsTimeout:
        case chess::GameStatus::WhiteWinsResignation:
            return "White Wins!";
        case chess::GameStatus::BlackWinsCheckmate:
        case chess::GameStatus::BlackWinsTimeout:
        case chess::GameStatus::BlackWinsResignation:
            return "Black Wins!";
        default:
            return "Draw!";
    }
}

std::string gameOverReason(chess::GameStatus s) {
    switch (s) {
        case chess::GameStatus::WhiteWinsCheckmate:
        case chess::GameStatus::BlackWinsCheckmate:
            return "by Checkmate";
        case chess::GameStatus::WhiteWinsTimeout:
        case chess::GameStatus::BlackWinsTimeout:
            return "on Time";
        case chess::GameStatus::WhiteWinsResignation:
        case chess::GameStatus::BlackWinsResignation:
            return "by Resignation";
        case chess::GameStatus::DrawStalemate:
            return "by Stalemate";
        case chess::GameStatus::DrawFiftyMove:
            return "by 50-Move Rule";
        case chess::GameStatus::DrawThreefold:
            return "by Threefold Repetition";
        case chess::GameStatus::DrawInsufficientMaterial:
            return "by Insufficient Material";
        case chess::GameStatus::DrawTimeoutInsufficientMaterial:
            return "Timeout vs Insufficient Material";
        default:
            return "";
    }
}

struct UIButton {
    FloatRect rect;
    std::string label;
    bool selected = false;
    bool primary  = false;
    bool danger   = false;
    bool enabled  = true;
    float radius  = 7.f;

    bool contains(float x, float y) const {
        return enabled && rect.contains(x, y);
    }
};

void drawButton(RenderWindow& window, const Font& font, const UIButton& btn,
                Vector2f mousePos, unsigned int fontSize = 13) {
    bool hover = btn.contains(mousePos.x, mousePos.y);
    Color fill, outline, textCol;
    if (!btn.enabled) {
        fill    = Color(48, 38, 32, 220);
        outline = Color(74, 59, 49, 175);
        textCol = Color(118, 104, 94);
    } else if (btn.danger) {
        fill    = hover ? Color(176, 60, 52) : Color(142, 46, 40);
        outline = Color(236, 128, 118);
        textCol = Color(255, 240, 236);
    } else if (btn.primary) {
        fill    = hover ? Color(228, 174, 82) : Color(198, 142, 56);
        outline = hover ? Color(255, 226, 162) : Color(242, 200, 122);
        textCol = Color(28, 18, 10);
    } else if (btn.selected) {
        fill    = hover ? Color(148, 104, 54) : Color(122, 84, 42);
        outline = Color(230, 182, 98);
        textCol = Color(255, 246, 226);
    } else {
        fill    = hover ? Color(86, 67, 53) : Color(60, 46, 37);
        outline = hover ? Color(166, 132, 102) : Color(102, 80, 65);
        textCol = Color(242, 230, 214);
    }

    FloatRect r = btn.rect;
    if (hover && btn.enabled) {
        drawRoundedRect(window, FloatRect(r.left, r.top + 2.f, r.width, r.height),
                        btn.radius, Color(0, 0, 0, 70));
        r.top -= 1.f;
    }
    drawRoundedRect(window, r, btn.radius, fill, outline, 1.5f);
    drawCenteredText(window, font, btn.label, fontSize, textCol, r);
}

struct BoardCoord {
    int r = -1, c = -1;
    bool valid() const { return r >= 0 && r < 8 && c >= 0 && c < 8; }
    bool operator==(const BoardCoord& o) const { return r == o.r && c == o.c; }
};

struct UserArrow {
    int fr, fc, tr, tc;
    bool altColor = false;
    bool operator==(const UserArrow& o) const {
        return fr == o.fr && fc == o.fc && tr == o.tr && tc == o.tc;
    }
};

struct SlideAnim {
    int piece = 0;
    int toRow = -1, toCol = -1;
    int fromRow = -1, fromCol = -1;
    bool useScreenStart = false;
    Vector2f screenStartNorm;
    float elapsed = 0.f;
    float duration = 0.18f;

    float progress() const { return std::clamp(elapsed / std::max(duration, 0.001f), 0.f, 1.f); }
    bool done() const { return elapsed >= duration; }
};

struct CaptureFade {
    int piece = 0;
    int row = 0, col = 0;
    float elapsed = 0.f;
    float duration = 0.20f;
    bool done() const { return elapsed >= duration; }
};

float easeOutCubic(float t) {
    float inv = 1.f - t;
    return 1.f - inv * inv * inv;
}

struct GameLayout {
    float winW = INIT_W, winH = INIT_H;
    bool showEval = true;

    FloatRect evalRect;
    FloatRect boardRect;
    float boardScale = 1.f;
    float borderPx = 28.f;
    float sqPx = 56.f;

    FloatRect sideRect;
    FloatRect clockCard;
    FloatRect statusCard;
    FloatRect capCard;
    FloatRect movesCard;
    FloatRect controlsCard;
    FloatRect scrollTrack;
    FloatRect scrollThumb;
    FloatRect replayBanner;

    UIButton btnUndo, btnHint, btnFlip;
    UIButton btnTheme, btnEval, btnPGN;
    UIButton btnNew, btnResign, btnMenu;
    UIButton btnSound, btnShowSummary;

    FloatRect overCard;
    UIButton btnRematch, btnViewBoard, btnOverMenu;

    Vector2f squarePos(int r, int c, bool flipped) const {
        int sr = flipped ? (7 - r) : r;
        int sc = flipped ? (7 - c) : c;
        return Vector2f(boardRect.left + borderPx + sc * sqPx,
                        boardRect.top  + borderPx + sr * sqPx);
    }

    Vector2f squareCenter(int r, int c, bool flipped) const {
        Vector2f p = squarePos(r, c, flipped);
        return Vector2f(p.x + sqPx * 0.5f, p.y + sqPx * 0.5f);
    }

    BoardCoord screenToBoard(float x, float y, bool flipped) const {
        float lx = x - (boardRect.left + borderPx);
        float ly = y - (boardRect.top  + borderPx);
        int sc = static_cast<int>(std::floor(lx / sqPx));
        int sr = static_cast<int>(std::floor(ly / sqPx));
        if (sc < 0 || sc >= 8 || sr < 0 || sr >= 8) return {-1, -1};
        return {flipped ? (7 - sr) : sr, flipped ? (7 - sc) : sc};
    }

    Vector2f screenToNorm(float x, float y, bool flipped) const {
        float sc = (x - (boardRect.left + borderPx)) / sqPx;
        float sr = (y - (boardRect.top  + borderPx)) / sqPx;
        return Vector2f(flipped ? (7.f - sc) : sc, flipped ? (7.f - sr) : sr);
    }

    Vector2f normToScreen(Vector2f n, bool flipped) const {
        float sc = flipped ? (7.f - n.x) : n.x;
        float sr = flipped ? (7.f - n.y) : n.y;
        return Vector2f(boardRect.left + borderPx + sc * sqPx,
                        boardRect.top  + borderPx + sr * sqPx);
    }
};

GameLayout computeGameLayout(float w, float h, bool showEval, bool soundOn,
                             bool hasTimer, bool confirmResign) {
    GameLayout L;
    L.winW = w;
    L.winH = h;
    L.showEval = showEval;

    float pad = std::clamp(std::min(w, h) * 0.024f, 12.f, 24.f);
    float evalW = showEval ? 24.f : 0.f;
    float evalGap = showEval ? 10.f : 0.f;
    float sideW = std::clamp(w * 0.28f, 246.f, 332.f);

    float availW = std::max(240.f, w - sideW - evalW - evalGap - pad * 3.f);
    float availH = std::max(240.f, h - pad * 2.f);
    float boardSize = std::min(availW, availH);

    float groupW = evalW + evalGap + boardSize;
    float leftStart = pad + (availW + evalW + evalGap - groupW) * 0.5f;
    float by = (h - boardSize) * 0.5f;

    L.evalRect = FloatRect(leftStart, by + 6.f, evalW, boardSize - 12.f);
    float bx = leftStart + evalW + evalGap;
    L.boardRect = FloatRect(bx, by, boardSize, boardSize);
    L.boardScale = boardSize / BASE_BOARD_PX;
    L.borderPx = BASE_BORDER * L.boardScale;
    L.sqPx = BASE_SQ * L.boardScale;

    float sx = bx + boardSize + pad;
    float sy = std::max(pad, by);
    float sh = std::min(h - sy - pad, std::max(boardSize, 470.f));
    L.sideRect = FloatRect(sx, sy, w - sx - pad, sh);

    float gap = 8.f;
    float clockH    = hasTimer ? 44.f : 0.f;
    float clockGap  = hasTimer ? gap : 0.f;
    float statusH   = 66.f;
    float capH      = 72.f;
    float controlsH = 148.f;
    float movesH    = std::max(84.f, L.sideRect.height - clockH - clockGap - statusH - capH - controlsH - gap * 3.f);

    float cx = L.sideRect.left;
    float cw = L.sideRect.width;
    float cy = L.sideRect.top;

    if (hasTimer) {
        L.clockCard = FloatRect(cx, cy, cw, clockH);
        cy += clockH + gap;
    } else {
        L.clockCard = FloatRect(0, 0, 0, 0);
    }
    L.statusCard   = FloatRect(cx, cy, cw, statusH);   cy += statusH + gap;
    L.capCard      = FloatRect(cx, cy, cw, capH);      cy += capH + gap;
    L.movesCard    = FloatRect(cx, cy, cw, movesH);    cy += movesH + gap;
    L.controlsCard = FloatRect(cx, cy, cw, controlsH);

    // Controls: 3x3 + Sound bar
    float bPad = 8.f;
    float bGap = 6.f;
    float bw3 = (cw - bPad * 2.f - bGap * 2.f) / 3.f;
    float bh = 28.f;
    float y0 = L.controlsCard.top + 8.f;

    L.btnUndo   = { FloatRect(cx + bPad,                  y0,                   bw3, bh), "Undo" };
    L.btnHint   = { FloatRect(cx + bPad + (bw3 + bGap),   y0,                   bw3, bh), "Hint" };
    L.btnFlip   = { FloatRect(cx + bPad + (bw3 + bGap)*2, y0,                   bw3, bh), "Flip" };

    L.btnTheme  = { FloatRect(cx + bPad,                  y0 + (bh + bGap),     bw3, bh), "Theme" };
    L.btnEval   = { FloatRect(cx + bPad + (bw3 + bGap),   y0 + (bh + bGap),     bw3, bh), "Eval" };
    L.btnEval.selected = showEval;
    L.btnPGN    = { FloatRect(cx + bPad + (bw3 + bGap)*2, y0 + (bh + bGap),     bw3, bh), "PGN" };

    L.btnNew    = { FloatRect(cx + bPad,                  y0 + (bh + bGap)*2,   bw3, bh), "New" };
    L.btnResign = { FloatRect(cx + bPad + (bw3 + bGap),   y0 + (bh + bGap)*2,   bw3, bh),
                    confirmResign ? "Sure?" : "Resign" };
    L.btnResign.danger = confirmResign;
    L.btnMenu   = { FloatRect(cx + bPad + (bw3 + bGap)*2, y0 + (bh + bGap)*2,   bw3, bh), "Menu" };

    L.btnSound  = { FloatRect(cx + bPad, y0 + (bh + bGap)*3, cw - bPad * 2.f, 26.f),
                    soundOn ? "Sound: On (S)" : "Sound: Off (S)" };
    L.btnSound.selected = soundOn;

    L.btnShowSummary = {
        FloatRect(L.statusCard.left + cw - 86.f, L.statusCard.top + 36.f, 76.f, 22.f),
        "Summary", false, true, false, true, 5.f
    };

    L.replayBanner = FloatRect(L.boardRect.left + L.boardRect.width * 0.5f - 120.f,
                               L.boardRect.top + 4.f, 240.f, 24.f);

    float ow = std::clamp(boardSize * 0.62f, 256.f, 350.f);
    float oh = 236.f;
    L.overCard = FloatRect(
        L.boardRect.left + (L.boardRect.width - ow) * 0.5f,
        L.boardRect.top  + (L.boardRect.height - oh) * 0.5f,
        ow, oh
    );
    L.btnRematch   = { FloatRect(L.overCard.left + 24.f, L.overCard.top + 102.f, ow - 48.f, 38.f),
                       "Play Again", false, true, false, true, 8.f };
    L.btnViewBoard = { FloatRect(L.overCard.left + 24.f, L.overCard.top + 146.f, ow - 48.f, 34.f),
                       "View Board", false, false, false, true, 8.f };
    L.btnOverMenu  = { FloatRect(L.overCard.left + 24.f, L.overCard.top + 186.f, ow - 48.f, 32.f),
                       "Main Menu", false, false, false, true, 8.f };
    return L;
}

void drawBoardTheme(RenderWindow& window, const GameLayout& L, BoardTheme theme,
                    const Texture& tBoard, const Texture& tBoard0) {
    if (theme == BoardTheme::Wood) {
        Sprite sBoard(tBoard);
        sBoard.setPosition(L.boardRect.left, L.boardRect.top);
        sBoard.setScale(L.boardScale, L.boardScale);
        window.draw(sBoard);
        return;
    }

    // Draw outer frame for Walnut / Green / Slate
    Color frameCol = (theme == BoardTheme::Green) ? Color(48, 60, 38)
                   : (theme == BoardTheme::Slate) ? Color(44, 54, 68)
                                                  : Color(64, 42, 24);
    RectangleShape frame(Vector2f(L.boardRect.width, L.boardRect.height));
    frame.setPosition(L.boardRect.left, L.boardRect.top);
    frame.setFillColor(frameCol);
    window.draw(frame);

    float innerSize = L.sqPx * 8.f;
    float ix = L.boardRect.left + L.borderPx;
    float iy = L.boardRect.top + L.borderPx;

    if (theme == BoardTheme::Walnut) {
        Sprite s0(tBoard0);
        s0.setPosition(ix, iy);
        s0.setScale(innerSize / static_cast<float>(tBoard0.getSize().x),
                    innerSize / static_cast<float>(tBoard0.getSize().y));
        window.draw(s0);
        return;
    }

    Color light = (theme == BoardTheme::Green) ? Color(238, 238, 210) : Color(230, 236, 242);
    Color dark  = (theme == BoardTheme::Green) ? Color(118, 150, 86)  : Color(96, 123, 148);
    RectangleShape sq(Vector2f(L.sqPx, L.sqPx));
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            sq.setPosition(ix + c * L.sqPx, iy + r * L.sqPx);
            sq.setFillColor(((r + c) % 2 == 0) ? light : dark);
            window.draw(sq);
        }
    }
}

std::string savePGNToFile(const std::string& pgn) {
    try {
        std::filesystem::path dir = getExeDir() / "saved_games";
        std::filesystem::create_directories(dir);
        std::time_t now = std::time(nullptr);
        std::tm localTm{};
#ifdef _WIN32
        localtime_s(&localTm, &now);
#else
        localtime_r(&now, &localTm);
#endif
        std::ostringstream fname;
        fname << "chess_" << std::put_time(&localTm, "%Y%m%d_%H%M%S") << ".pgn";
        std::filesystem::path full = dir / fname.str();
        std::ofstream ofs(full, std::ios::trunc);
        if (ofs) {
            ofs << pgn;
            return "saved_games/" + fname.str();
        }
    } catch (...) {}
    return "";
}

} // namespace

int main() {
    ContextSettings settings;
    settings.antialiasingLevel = 4;

    RenderWindow window(VideoMode(INIT_W, INIT_H), "Chess (By Jagnoor Singh)",
                        Style::Default, settings);
    window.setFramerateLimit(60);
    installMinSizeHook(window.getSystemHandle());

    std::string figPath    = resolveAssetPath("images/figures.png");
    std::string boardPath  = resolveAssetPath("images/board.png");
    std::string board0Path = resolveAssetPath("images/board0.png");

    Texture tFigures, tBoard, tBoard0;
    if (!tFigures.loadFromFile(figPath) || !tBoard.loadFromFile(boardPath)) {
        showFatalError(L"Could not load chess image assets from:\n" +
                       std::wstring(figPath.begin(), figPath.end()));
        return 1;
    }
    bool hasBoard0 = tBoard0.loadFromFile(board0Path);
    tFigures.setSmooth(true);
    tBoard.setSmooth(true);
    if (hasBoard0) tBoard0.setSmooth(true);

    Font font, fontBold;
    bool hasFont = font.loadFromFile("C:/Windows/Fonts/segoeui.ttf") ||
                   font.loadFromFile("C:/Windows/Fonts/arial.ttf") ||
                   font.loadFromFile("C:/Windows/Fonts/tahoma.ttf");
    if (!fontBold.loadFromFile("C:/Windows/Fonts/segoeuib.ttf") &&
        !fontBold.loadFromFile("C:/Windows/Fonts/arialbd.ttf")) {
        fontBold = font;
    }

    chess_sound::SoundBank sounds;
    chess::Game game;

    ScreenMode screen = ScreenMode::Menu;
    PlayMode playMode = PlayMode::TwoPlayer;
    bool hasStartedGame = false;
    SideChoice sideChoice = SideChoice::White;
    bool humanPlaysWhite = true;
    chess::Difficulty aiDiff = chess::Difficulty::Medium;
    BoardTheme boardTheme = BoardTheme::Wood;
    TimeControl timeControl = TimeControl::Untimed;
    bool showEvalBar = true;
    bool boardFlipped = false;

    // Clocks
    float whiteTime = 0.f, blackTime = 0.f;
    bool clockActive = false;

    // Move replay state (-1 or == history.size()-1 means live!)
    int viewPly = 0;
    bool gameOverHidden = false;
    bool confirmResign = false;
    float confirmResignTimer = 0.f;

    // Live evaluation bar state
    int targetEvalCp = 0;
    float smoothEvalRatio = 0.5f; // 0 = Black winning, 1 = White winning

    // Toast notification
    std::string toastMsg;
    float toastTimer = 0.f;
    auto showToast = [&](const std::string& msg, float dur = 2.1f) {
        toastMsg = msg;
        toastTimer = dur;
    };

    std::mt19937 rng(static_cast<uint32_t>(
        std::chrono::steady_clock::now().time_since_epoch().count()));

    // Selection & drag state
    bool hasSelection = false;
    int selRow = -1, selCol = -1;
    std::vector<chess::Move> selMoves;
    bool isDragging = false;
    Vector2f dragOffset(0.f, 0.f);
    Vector2f dragPos(0.f, 0.f);

    // Right-click annotations & Hint arrow
    std::vector<std::pair<BoardCoord, bool>> markedSquares;
    std::vector<UserArrow> userArrows;
    bool rightDragging = false;
    BoardCoord rightDragStart;
    chess::Move hintMove;

    // Promotion picker state
    bool promoActive = false;
    std::vector<chess::Move> promoCandidates;
    int promoTargetRow = -1, promoTargetCol = -1;
    bool promoWhite = true;

    // Animations
    std::vector<SlideAnim> slideAnims;
    std::vector<CaptureFade> capFades;
    float gameOverFade = 0.f;
    float gameOverDelay = 0.f;

    // Move list scroll & scrollbar drag
    int moveScrollRow = 0;
    bool draggingScrollbar = false;

    // Async AI & Hint state (strictly one search thread touches sharedTT at a time)
    std::atomic<bool> searchCancel{false};
    std::future<chess::ai::SearchResult> aiFuture;
    bool aiThinking = false;
    bool hintThinking = false;
    Clock aiClock;
    Clock lastSoundClock;
    int lastSoundDurationMs = 0;
    Clock animClock;
    Clock frameClock;

    auto cancelSearch = [&]() {
        if (aiThinking || hintThinking) {
            searchCancel.store(true, std::memory_order_relaxed);
            if (aiFuture.valid()) {
                aiFuture.wait();
                (void)aiFuture.get();
            }
            aiThinking = false;
            hintThinking = false;
            searchCancel.store(false, std::memory_order_relaxed);
        }
    };

    auto clearSelection = [&]() {
        hasSelection = false;
        selRow = -1; selCol = -1;
        selMoves.clear();
        isDragging = false;
        promoActive = false;
        promoCandidates.clear();
    };

    auto isLiveView = [&]() -> bool {
        return viewPly >= static_cast<int>(game.history.size()) - 1;
    };

    auto isHumanTurn = [&]() -> bool {
        if (screen != ScreenMode::Playing || game.isGameOver() || !isLiveView()) return false;
        if (playMode == PlayMode::TwoPlayer) return true;
        return (game.pos.whiteToMove == humanPlaysWhite);
    };

    auto updateWindowTitle = [&]() {
        if (screen == ScreenMode::Menu) {
            window.setTitle("Chess (By Jagnoor Singh)");
        } else if (playMode == PlayMode::TwoPlayer) {
            window.setTitle("Chess - 2 Player Mode");
        } else {
            window.setTitle("Chess - vs Computer (" + difficultyName(aiDiff) + ")");
        }
    };

    auto scrollMovesToBottom = [&]() {
        int plies = static_cast<int>(game.history.size()) - 1;
        int totalRows = (plies + 1) / 2;
        moveScrollRow = std::max(0, totalRows - 1);
    };

    auto playSoundForMove = [&](const chess::Move& m) {
        chess_sound::Effect fx = chess_sound::Effect::Move;
        if (game.isGameOver())     fx = chess_sound::Effect::GameOver;
        else if (game.isInCheck()) fx = chess_sound::Effect::Check;
        else if (m.promotion != 0) fx = chess_sound::Effect::Promote;
        else if (m.isCastle())     fx = chess_sound::Effect::Castle;
        else if (m.isCapture())    fx = chess_sound::Effect::Capture;
        sounds.play(fx);
        lastSoundDurationMs = chess_sound::SoundBank::durationMs(fx);
        lastSoundClock.restart();
    };

    auto commitMoveWithAnim = [&](const chess::Move& move, bool fromDrag, Vector2f dropNorm) {
        int movingPiece = game.pos.board[move.fromRow][move.fromCol];
        bool wasWhite = game.pos.whiteToMove;
        int capturedPiece = 0;
        int capRow = move.toRow, capCol = move.toCol;
        if (move.isEnPassant()) {
            capRow = wasWhite ? (move.toRow + 1) : (move.toRow - 1);
            capturedPiece = game.pos.board[capRow][capCol];
        } else if (move.isCapture()) {
            capturedPiece = game.pos.board[move.toRow][move.toCol];
        }

        if (!game.makeMove(move)) return false;

        // Add time increment to the side that just moved
        if (clockActive && !game.isGameOver()) {
            float inc = TIME_SPECS[static_cast<int>(timeControl)].incrementSeconds;
            if (wasWhite) whiteTime += inc;
            else          blackTime += inc;
        }

        int landingPiece = (move.promotion != 0)
            ? ((wasWhite ? 1 : -1) * move.promotion)
            : movingPiece;

        SlideAnim sa;
        sa.piece = landingPiece;
        sa.fromRow = move.fromRow; sa.fromCol = move.fromCol;
        sa.toRow = move.toRow;     sa.toCol = move.toCol;
        if (fromDrag) {
            sa.useScreenStart = true;
            sa.screenStartNorm = dropNorm;
            sa.duration = 0.08f;
        } else {
            sa.duration = move.isCastle() ? 0.24f : 0.19f;
        }
        slideAnims.push_back(sa);

        if (move.isCastle()) {
            SlideAnim ra;
            ra.piece = wasWhite ? chess::ROOK : -chess::ROOK;
            ra.fromRow = move.toRow; ra.toRow = move.toRow;
            if (move.toCol == 6) { ra.fromCol = 7; ra.toCol = 5; }
            else                 { ra.fromCol = 0; ra.toCol = 3; }
            ra.duration = 0.24f;
            slideAnims.push_back(ra);
        }

        if (capturedPiece != 0) {
            capFades.push_back({capturedPiece, capRow, capCol, 0.f, 0.20f});
        }

        if (game.isGameOver()) {
            gameOverDelay = 0.34f;
            gameOverFade = 0.f;
            gameOverHidden = false;
        }

        viewPly = static_cast<int>(game.history.size()) - 1;
        targetEvalCp = chess::ai::evaluateWhitePerspective(game.pos);
        hintMove = chess::Move{};
        markedSquares.clear();
        userArrows.clear();
        confirmResign = false;
        scrollMovesToBottom();
        playSoundForMove(move);
        clearSelection();
        return true;
    };

    auto startGame = [&](PlayMode mode) {
        cancelSearch();
        clearSelection();
        slideAnims.clear();
        capFades.clear();
        markedSquares.clear();
        userArrows.clear();
        hintMove = chess::Move{};
        gameOverFade = 0.f;
        gameOverDelay = 0.f;
        gameOverHidden = false;
        confirmResign = false;
        moveScrollRow = 0;
        viewPly = 0;
        targetEvalCp = 0;
        smoothEvalRatio = 0.5f;

        playMode = mode;
        if (playMode == PlayMode::VsComputer) {
            if (sideChoice == SideChoice::White) humanPlaysWhite = true;
            else if (sideChoice == SideChoice::Black) humanPlaysWhite = false;
            else humanPlaysWhite = (std::uniform_int_distribution<int>(0, 1)(rng) == 1);
            boardFlipped = !humanPlaysWhite;
        } else {
            humanPlaysWhite = true;
            boardFlipped = false;
        }

        const auto& tc = TIME_SPECS[static_cast<int>(timeControl)];
        clockActive = (timeControl != TimeControl::Untimed);
        whiteTime = tc.baseSeconds;
        blackTime = tc.baseSeconds;

        game.reset();
        screen = ScreenMode::Playing;
        hasStartedGame = true;
        updateWindowTitle();
    };

    auto doUndo = [&]() {
        if (!game.canUndo()) return;
        bool wasThinking = aiThinking;
        cancelSearch();
        clearSelection();
        capFades.clear();
        hintMove = chess::Move{};
        confirmResign = false;
        gameOverFade = 0.f;
        gameOverDelay = 0.f;
        gameOverHidden = false;

        int plies = 1;
        if (playMode == PlayMode::VsComputer && !wasThinking &&
            game.pos.whiteToMove == humanPlaysWhite && game.history.size() >= 3) {
            plies = 2;
        }

        slideAnims.clear();
        if (plies == 1 && game.lastMove.isValid()) {
            const chess::Move& lm = game.lastMove;
            int moved = game.pos.board[lm.toRow][lm.toCol];
            if (moved != 0) {
                SlideAnim rev;
                rev.piece = (lm.promotion != 0)
                    ? ((moved > 0 ? 1 : -1) * chess::PAWN)
                    : moved;
                rev.fromRow = lm.toRow; rev.fromCol = lm.toCol;
                rev.toRow = lm.fromRow; rev.toCol = lm.fromCol;
                rev.duration = 0.14f;
                slideAnims.push_back(rev);
            }
        }

        game.undo(plies);
        viewPly = static_cast<int>(game.history.size()) - 1;
        targetEvalCp = chess::ai::evaluateWhitePerspective(game.pos);
        scrollMovesToBottom();
        sounds.play(chess_sound::Effect::Move);
    };

    auto requestHint = [&]() {
        if (!isHumanTurn() || hintThinking || aiThinking) return;
        hintThinking = true;
        searchCancel.store(false, std::memory_order_relaxed);
        chess::Game snap = game;
        aiFuture = std::async(std::launch::async, [snap, &searchCancel]() {
            return chess::ai::findBestMoveWithScore(snap, chess::Difficulty::Medium, &searchCancel);
        });
        showToast("Finding hint...", 1.2f);
    };

    auto cycleTheme = [&]() {
        int next = (static_cast<int>(boardTheme) + 1) % 4;
        if (next == 1 && !hasBoard0) next = 2;
        boardTheme = static_cast<BoardTheme>(next);
        showToast("Theme: " + themeName(boardTheme), 1.4f);
    };

    auto doCopyPGN = [&]() {
        std::string wName = (playMode == PlayMode::TwoPlayer) ? "White"
                          : (humanPlaysWhite ? "Player" : "Computer");
        std::string bName = (playMode == PlayMode::TwoPlayer) ? "Black"
                          : (humanPlaysWhite ? "Computer" : "Player");
        std::string pgn = game.exportPGN(wName, bName);
#ifdef _WIN32
        if (copyTextToClipboard(static_cast<HWND>(window.getSystemHandle()), pgn)) {
            showToast("PGN copied to clipboard!", 2.0f);
        } else {
            showToast("Could not access clipboard", 2.0f);
        }
#else
        (void)pgn;
#endif
    };

    auto doSavePGN = [&]() {
        std::string wName = (playMode == PlayMode::TwoPlayer) ? "White"
                          : (humanPlaysWhite ? "Player" : "Computer");
        std::string bName = (playMode == PlayMode::TwoPlayer) ? "Black"
                          : (humanPlaysWhite ? "Computer" : "Player");
        std::string saved = savePGNToFile(game.exportPGN(wName, bName));
        if (!saved.empty()) showToast("Saved " + saved, 2.4f);
        else showToast("Failed to save PGN", 2.0f);
    };

    auto attemptMove = [&](int fr, int fc, int tr, int tc, bool fromDrag, Vector2f dropNorm) -> bool {
        auto matches = game.getLegalMovesBetween(fr, fc, tr, tc);
        if (matches.empty()) return false;
        if (matches.size() > 1) {
            promoActive = true;
            promoCandidates = matches;
            promoTargetRow = tr;
            promoTargetCol = tc;
            promoWhite = game.pos.whiteToMove;
            isDragging = false;
            return true;
        }
        return commitMoveWithAnim(matches[0], fromDrag, dropNorm);
    };

    auto getPromoRect = [&](const GameLayout& L) -> FloatRect {
        Vector2f anchor = L.squarePos(promoTargetRow, promoTargetCol, boardFlipped);
        float pw = L.sqPx * 4.f + 12.f;
        float ph = L.sqPx + 12.f;
        float x = anchor.x - L.sqPx * 1.5f - 6.f;
        float y = anchor.y;
        if (y + ph > L.boardRect.top + L.boardRect.height - 6.f)
            y = anchor.y + L.sqPx - ph;
        x = std::clamp(x, L.boardRect.left + 6.f, L.boardRect.left + L.boardRect.width - pw - 6.f);
        y = std::clamp(y, L.boardRect.top + 6.f,  L.boardRect.top + L.boardRect.height - ph - 6.f);
        return FloatRect(x, y, pw, ph);
    };

    const int promoOrder[4] = { chess::QUEEN, chess::ROOK, chess::BISHOP, chess::KNIGHT };

    while (window.isOpen()) {
        float dt = std::min(frameClock.restart().asSeconds(), 0.05f);
        float winW = static_cast<float>(window.getSize().x);
        float winH = static_cast<float>(window.getSize().y);
        window.setView(View(FloatRect(0.f, 0.f, winW, winH)));

        Vector2i mouseI = Mouse::getPosition(window);
        Vector2f mousePos(static_cast<float>(mouseI.x), static_cast<float>(mouseI.y));

        GameLayout L = computeGameLayout(winW, winH, showEvalBar, sounds.enabled, clockActive, confirmResign);
        L.btnUndo.enabled   = game.canUndo();
        L.btnHint.enabled   = isHumanTurn() && !hintThinking;
        L.btnResign.enabled = !game.isGameOver();
        L.btnPGN.enabled    = game.history.size() > 1;

        // Compute scrollbar geometry for MOVES card
        int totalPlies = static_cast<int>(game.history.size()) - 1;
        int totalRows = (totalPlies + 1) / 2;
        float rowH = 21.f;
        float listTop = L.movesCard.top + 28.f;
        float listH = L.movesCard.height - 34.f;
        int visRows = std::max(1, static_cast<int>(listH / rowH));
        int maxScroll = std::max(0, totalRows - visRows);
        moveScrollRow = std::clamp(moveScrollRow, 0, maxScroll);

        bool needScroll = (totalRows > visRows);
        if (needScroll) {
            L.scrollTrack = FloatRect(L.movesCard.left + L.movesCard.width - 10.f, listTop, 6.f, listH);
            float thumbH = std::max(22.f, listH * (static_cast<float>(visRows) / totalRows));
            float thumbY = listTop + (listH - thumbH) * (static_cast<float>(moveScrollRow) / maxScroll);
            L.scrollThumb = FloatRect(L.scrollTrack.left, thumbY, 6.f, thumbH);
        }

        // Menu screen responsive layout
        bool narrowMenu = (winW < 680.f);
        float cardGap = 20.f;
        float cardW = narrowMenu ? std::clamp(winW - 60.f, 280.f, 440.f)
                                 : std::clamp((winW - 120.f - cardGap) * 0.5f, 270.f, 350.f);
        float cardH = 252.f;
        float totalMenuW = narrowMenu ? cardW : (cardW * 2.f + cardGap);
        float optBarH = 54.f;
        float heroTop = std::max(22.f, (winH - (118.f + cardH + optBarH + 86.f)) * 0.42f);
        float cardsY = heroTop + 114.f;
        float cardsX = (winW - totalMenuW) * 0.5f;

        FloatRect card2P(cardsX, cardsY, cardW, cardH);
        FloatRect cardAI(narrowMenu ? cardsX : (cardsX + cardW + cardGap),
                         narrowMenu ? (cardsY + cardH + 14.f) : cardsY,
                         cardW, cardH);

        UIButton mBtn2P{
            FloatRect(card2P.left + 24.f, card2P.top + card2P.height - 58.f, card2P.width - 48.f, 42.f),
            "Play 2 Player", false, true, false, true, 9.f
        };
        float pillW3 = (cardAI.width - 48.f - 12.f) / 3.f;
        float r1Y = cardAI.top + 82.f;
        float r2Y = r1Y + 40.f;
        UIButton mBtnWhite { FloatRect(cardAI.left + 24.f, r1Y, pillW3, 30.f), "White", sideChoice == SideChoice::White };
        UIButton mBtnBlack { FloatRect(cardAI.left + 24.f + (pillW3 + 6.f), r1Y, pillW3, 30.f), "Black", sideChoice == SideChoice::Black };
        UIButton mBtnRand  { FloatRect(cardAI.left + 24.f + (pillW3 + 6.f)*2, r1Y, pillW3, 30.f), "Random", sideChoice == SideChoice::Random };
        UIButton mBtnEasy  { FloatRect(cardAI.left + 24.f, r2Y, pillW3, 30.f), "Easy", aiDiff == chess::Difficulty::Easy };
        UIButton mBtnMed   { FloatRect(cardAI.left + 24.f + (pillW3 + 6.f), r2Y, pillW3, 30.f), "Medium", aiDiff == chess::Difficulty::Medium };
        UIButton mBtnHard  { FloatRect(cardAI.left + 24.f + (pillW3 + 6.f)*2, r2Y, pillW3, 30.f), "Hard", aiDiff == chess::Difficulty::Hard };
        UIButton mBtnStartAI{
            FloatRect(cardAI.left + 24.f, cardAI.top + cardAI.height - 58.f, cardAI.width - 48.f, 42.f),
            "Play vs Computer", false, true, false, true, 9.f
        };

        float optY = cardAI.top + cardAI.height + 18.f;
        FloatRect optBar(cardsX, optY, totalMenuW, optBarH);
        float obx = optBar.left + 52.f;
        float oby = optBar.top + 12.f;
        UIButton mTimeBtns[4];
        for (int i = 0; i < 4; ++i) {
            mTimeBtns[i] = { FloatRect(obx + i * 58.f, oby, 53.f, 30.f), TIME_SPECS[i].label,
                             static_cast<int>(timeControl) == i };
        }
        float thx = optBar.left + totalMenuW - 242.f;
        UIButton mThemeBtns[4];
        for (int i = 0; i < 4; ++i) {
            mThemeBtns[i] = { FloatRect(thx + i * 58.f, oby, 53.f, 30.f),
                              themeName(static_cast<BoardTheme>(i)),
                              static_cast<int>(boardTheme) == i };
            if (i == 1 && !hasBoard0) mThemeBtns[i].enabled = false;
        }
        UIButton mBtnResume{
            FloatRect((winW - 220.f) * 0.5f, optBar.top + optBar.height + 18.f, 220.f, 34.f),
            "Resume Current Game", false, false, false, hasStartedGame, 17.f
        };

        // ---- Events ----
        Event e;
        while (window.pollEvent(e)) {
            if (e.type == Event::Closed) {
                cancelSearch();
                window.close();
                break;
            }

            if (e.type == Event::MouseWheelScrolled && screen == ScreenMode::Playing) {
                if (L.movesCard.contains(mousePos)) {
                    moveScrollRow = std::clamp(
                        moveScrollRow - static_cast<int>(e.mouseWheelScroll.delta),
                        0, maxScroll);
                }
            }

            if (e.type == Event::KeyPressed) {
                bool ctrl = e.key.control;
                if (e.key.code == Keyboard::Escape) {
                    if (promoActive) { promoActive = false; promoCandidates.clear(); }
                    else if (screen == ScreenMode::Playing) { screen = ScreenMode::Menu; updateWindowTitle(); }
                    else if (hasStartedGame) { screen = ScreenMode::Playing; updateWindowTitle(); }
                } else if (screen == ScreenMode::Playing) {
                    if (ctrl && e.key.code == Keyboard::S) doSavePGN();
                    else if (e.key.code == Keyboard::BackSpace || e.key.code == Keyboard::Z) doUndo();
                    else if (e.key.code == Keyboard::R) startGame(playMode);
                    else if (e.key.code == Keyboard::F) { boardFlipped = !boardFlipped; sounds.play(chess_sound::Effect::Move); }
                    else if (e.key.code == Keyboard::T) cycleTheme();
                    else if (e.key.code == Keyboard::E) showEvalBar = !showEvalBar;
                    else if (e.key.code == Keyboard::H) requestHint();
                    else if (e.key.code == Keyboard::P) doCopyPGN();
                    else if (e.key.code == Keyboard::M) { screen = ScreenMode::Menu; updateWindowTitle(); }
                    else if (e.key.code == Keyboard::S) { sounds.enabled = !sounds.enabled; }
                    else if (e.key.code == Keyboard::Left && viewPly > 0) {
                        --viewPly; clearSelection();
                    } else if (e.key.code == Keyboard::Right && viewPly < totalPlies) {
                        ++viewPly; clearSelection();
                    } else if (e.key.code == Keyboard::Home) {
                        viewPly = 0; clearSelection();
                    } else if (e.key.code == Keyboard::End) {
                        viewPly = totalPlies; clearSelection();
                    }
                }
            }

            // Right-click annotations
            if (e.type == Event::MouseButtonPressed && e.mouseButton.button == Mouse::Right &&
                screen == ScreenMode::Playing) {
                BoardCoord sq = L.screenToBoard(static_cast<float>(e.mouseButton.x),
                                                static_cast<float>(e.mouseButton.y), boardFlipped);
                if (sq.valid()) {
                    rightDragging = true;
                    rightDragStart = sq;
                }
            }
            if (e.type == Event::MouseButtonReleased && e.mouseButton.button == Mouse::Right) {
                if (rightDragging && screen == ScreenMode::Playing) {
                    rightDragging = false;
                    BoardCoord endSq = L.screenToBoard(static_cast<float>(e.mouseButton.x),
                                                       static_cast<float>(e.mouseButton.y), boardFlipped);
                    bool alt = Keyboard::isKeyPressed(Keyboard::LShift) ||
                               Keyboard::isKeyPressed(Keyboard::RShift);
                    if (endSq.valid()) {
                        if (endSq == rightDragStart) {
                            auto it = std::find_if(markedSquares.begin(), markedSquares.end(),
                                [&](const auto& p) { return p.first == endSq; });
                            if (it != markedSquares.end()) markedSquares.erase(it);
                            else markedSquares.push_back({endSq, alt});
                        } else {
                            UserArrow arr{rightDragStart.r, rightDragStart.c, endSq.r, endSq.c, alt};
                            auto it = std::find(userArrows.begin(), userArrows.end(), arr);
                            if (it != userArrows.end()) userArrows.erase(it);
                            else userArrows.push_back(arr);
                        }
                    }
                }
            }

            if (e.type == Event::MouseButtonPressed && e.mouseButton.button == Mouse::Left) {
                float mx = static_cast<float>(e.mouseButton.x);
                float my = static_cast<float>(e.mouseButton.y);

                if (screen == ScreenMode::Menu) {
                    if (mBtn2P.contains(mx, my))           startGame(PlayMode::TwoPlayer);
                    else if (mBtnWhite.contains(mx, my))   sideChoice = SideChoice::White;
                    else if (mBtnBlack.contains(mx, my))   sideChoice = SideChoice::Black;
                    else if (mBtnRand.contains(mx, my))    sideChoice = SideChoice::Random;
                    else if (mBtnEasy.contains(mx, my))    aiDiff = chess::Difficulty::Easy;
                    else if (mBtnMed.contains(mx, my))     aiDiff = chess::Difficulty::Medium;
                    else if (mBtnHard.contains(mx, my))    aiDiff = chess::Difficulty::Hard;
                    else if (mBtnStartAI.contains(mx, my)) startGame(PlayMode::VsComputer);
                    else if (mBtnResume.contains(mx, my))  { screen = ScreenMode::Playing; updateWindowTitle(); }
                    else {
                        for (int i = 0; i < 4; ++i) {
                            if (mTimeBtns[i].contains(mx, my)) timeControl = static_cast<TimeControl>(i);
                            if (mThemeBtns[i].contains(mx, my)) boardTheme = static_cast<BoardTheme>(i);
                        }
                    }
                    continue;
                }

                // Scrollbar click/drag
                if (needScroll && L.scrollTrack.contains(mx, my)) {
                    draggingScrollbar = true;
                    float frac = std::clamp((my - L.scrollTrack.top) / L.scrollTrack.height, 0.f, 1.f);
                    moveScrollRow = static_cast<int>(std::round(frac * maxScroll));
                    continue;
                }

                // Clickable replay banner -> jump back to live
                if (!isLiveView() && L.replayBanner.contains(mx, my)) {
                    viewPly = totalPlies;
                    continue;
                }

                // Clickable move list entries (move replay)
                if (L.movesCard.contains(mx, my) && my >= listTop && my <= listTop + listH) {
                    int clickedRow = moveScrollRow + static_cast<int>((my - listTop) / rowH);
                    if (clickedRow >= 0 && clickedRow < totalRows) {
                        float colSplit = L.movesCard.left + 44.f + (L.movesCard.width - 66.f) * 0.5f;
                        int targetPly = (mx < colSplit) ? (clickedRow * 2 + 1) : (clickedRow * 2 + 2);
                        if (targetPly >= 1 && targetPly <= totalPlies) {
                            viewPly = targetPly;
                            clearSelection();
                        }
                    }
                    continue;
                }

                // Side panel buttons
                if (L.btnUndo.contains(mx, my))   { doUndo(); continue; }
                if (L.btnHint.contains(mx, my))   { requestHint(); continue; }
                if (L.btnFlip.contains(mx, my))   { boardFlipped = !boardFlipped; sounds.play(chess_sound::Effect::Move); continue; }
                if (L.btnTheme.contains(mx, my))  { cycleTheme(); continue; }
                if (L.btnEval.contains(mx, my))   { showEvalBar = !showEvalBar; continue; }
                if (L.btnPGN.contains(mx, my))    { doCopyPGN(); continue; }
                if (L.btnNew.contains(mx, my))    { startGame(playMode); continue; }
                if (L.btnMenu.contains(mx, my))   { screen = ScreenMode::Menu; updateWindowTitle(); continue; }
                if (L.btnSound.contains(mx, my))  { sounds.enabled = !sounds.enabled; if (sounds.enabled) sounds.play(chess_sound::Effect::Move); continue; }
                if (L.btnResign.contains(mx, my)) {
                    if (!confirmResign) { confirmResign = true; confirmResignTimer = 3.0f; }
                    else {
                        cancelSearch();
                        confirmResign = false;
                        bool whiteResigned = (playMode == PlayMode::VsComputer) ? humanPlaysWhite : game.pos.whiteToMove;
                        game.resign(whiteResigned);
                        gameOverDelay = 0.05f;
                        gameOverFade = 0.f;
                        gameOverHidden = false;
                        sounds.play(chess_sound::Effect::GameOver);
                    }
                    continue;
                }
                if (game.isGameOver() && gameOverHidden && L.btnShowSummary.contains(mx, my)) {
                    gameOverHidden = false;
                    continue;
                }

                // Game Over overlay buttons
                if (game.isGameOver() && !gameOverHidden && gameOverFade > 0.35f) {
                    if (L.btnRematch.contains(mx, my))   { startGame(playMode); continue; }
                    if (L.btnViewBoard.contains(mx, my)) { gameOverHidden = true; continue; }
                    if (L.btnOverMenu.contains(mx, my))  { screen = ScreenMode::Menu; updateWindowTitle(); continue; }
                    continue;
                }

                // Promotion picker click
                if (promoActive) {
                    FloatRect pr = getPromoRect(L);
                    if (pr.contains(mx, my)) {
                        int idx = static_cast<int>((mx - pr.left - 6.f) / L.sqPx);
                        if (idx >= 0 && idx < 4) {
                            int chosenType = promoOrder[idx];
                            for (const chess::Move& m : promoCandidates) {
                                if (m.promotion == chosenType) {
                                    commitMoveWithAnim(m, false, Vector2f());
                                    break;
                                }
                            }
                        }
                    }
                    promoActive = false;
                    promoCandidates.clear();
                    clearSelection();
                    continue;
                }

                // Board click / drag start
                markedSquares.clear();
                userArrows.clear();
                confirmResign = false;

                if (isHumanTurn()) {
                    BoardCoord sq = L.screenToBoard(mx, my, boardFlipped);
                    if (!sq.valid()) { clearSelection(); continue; }

                    int clicked = game.pos.board[sq.r][sq.c];
                    bool isOwn = (clicked != 0) &&
                        ((game.pos.whiteToMove && clicked > 0) ||
                         (!game.pos.whiteToMove && clicked < 0));

                    if (hasSelection && (sq.r != selRow || sq.c != selCol)) {
                        if (attemptMove(selRow, selCol, sq.r, sq.c, false, Vector2f())) {
                            continue;
                        }
                    }

                    if (isOwn) {
                        slideAnims.erase(std::remove_if(slideAnims.begin(), slideAnims.end(),
                            [&](const SlideAnim& a) { return a.toRow == sq.r && a.toCol == sq.c; }),
                            slideAnims.end());
                        selRow = sq.r; selCol = sq.c;
                        hasSelection = true;
                        selMoves = game.getLegalMovesFrom(sq.r, sq.c);
                        isDragging = true;
                        Vector2f topLeft = L.squarePos(sq.r, sq.c, boardFlipped);
                        dragOffset = Vector2f(mx - topLeft.x, my - topLeft.y);
                        dragPos = Vector2f(mx - dragOffset.x, my - dragOffset.y);
                    } else {
                        clearSelection();
                    }
                }
            }

            if (e.type == Event::MouseMoved) {
                if (draggingScrollbar && needScroll) {
                    float frac = std::clamp((static_cast<float>(e.mouseMove.y) - L.scrollTrack.top) / L.scrollTrack.height, 0.f, 1.f);
                    moveScrollRow = static_cast<int>(std::round(frac * maxScroll));
                }
                if (isDragging) {
                    dragPos = Vector2f(static_cast<float>(e.mouseMove.x) - dragOffset.x,
                                       static_cast<float>(e.mouseMove.y) - dragOffset.y);
                }
            }

            if (e.type == Event::MouseButtonReleased && e.mouseButton.button == Mouse::Left) {
                draggingScrollbar = false;
                if (isDragging) {
                    isDragging = false;
                    float mx = static_cast<float>(e.mouseButton.x);
                    float my = static_cast<float>(e.mouseButton.y);
                    BoardCoord drop = L.screenToBoard(mx, my, boardFlipped);
                    Vector2f dropNorm = L.screenToNorm(dragPos.x, dragPos.y, boardFlipped);
                    if (drop.valid() && (drop.r != selRow || drop.c != selCol)) {
                        if (!attemptMove(selRow, selCol, drop.r, drop.c, true, dropNorm)) {
                            SlideAnim snapBack;
                            snapBack.piece = game.pos.board[selRow][selCol];
                            snapBack.fromRow = selRow; snapBack.fromCol = selCol;
                            snapBack.toRow = selRow;   snapBack.toCol = selCol;
                            snapBack.useScreenStart = true;
                            snapBack.screenStartNorm = dropNorm;
                            snapBack.duration = 0.14f;
                            slideAnims.push_back(snapBack);
                        }
                    }
                }
            }
        }

        // ---- Update Timers & Animations ----
        if (toastTimer > 0.f) toastTimer = std::max(0.f, toastTimer - dt);
        if (confirmResign) {
            confirmResignTimer -= dt;
            if (confirmResignTimer <= 0.f) confirmResign = false;
        }

        // Live chess clocks (run once at least 1 move has been made or AI starts)
        if (screen == ScreenMode::Playing && clockActive && !game.isGameOver() &&
            (game.history.size() > 1 || (playMode == PlayMode::VsComputer && !humanPlaysWhite))) {
            if (game.pos.whiteToMove) {
                whiteTime -= dt;
                if (whiteTime <= 0.f) {
                    whiteTime = 0.f;
                    cancelSearch();
                    game.flagTimeout(true);
                    gameOverDelay = 0.05f;
                    gameOverFade = 0.f;
                    gameOverHidden = false;
                    sounds.play(chess_sound::Effect::GameOver);
                }
            } else {
                blackTime -= dt;
                if (blackTime <= 0.f) {
                    blackTime = 0.f;
                    cancelSearch();
                    game.flagTimeout(false);
                    gameOverDelay = 0.05f;
                    gameOverFade = 0.f;
                    gameOverHidden = false;
                    sounds.play(chess_sound::Effect::GameOver);
                }
            }
        }

        for (auto& a : slideAnims) a.elapsed += dt;
        slideAnims.erase(std::remove_if(slideAnims.begin(), slideAnims.end(),
            [](const SlideAnim& a) { return a.done(); }), slideAnims.end());

        for (auto& f : capFades) f.elapsed += dt;
        capFades.erase(std::remove_if(capFades.begin(), capFades.end(),
            [](const CaptureFade& f) { return f.done(); }), capFades.end());

        if (game.isGameOver()) {
            if (gameOverDelay > 0.f) gameOverDelay -= dt;
            else gameOverFade = std::min(1.f, gameOverFade + dt * 3.5f);
        } else {
            gameOverFade = 0.f;
            gameOverDelay = 0.f;
        }

        // Smooth eval bar interpolation
        float desiredRatio = 0.5f;
        if (game.status == chess::GameStatus::WhiteWinsCheckmate ||
            game.status == chess::GameStatus::WhiteWinsTimeout ||
            game.status == chess::GameStatus::WhiteWinsResignation) {
            desiredRatio = 1.f;
        } else if (game.status == chess::GameStatus::BlackWinsCheckmate ||
                   game.status == chess::GameStatus::BlackWinsTimeout ||
                   game.status == chess::GameStatus::BlackWinsResignation) {
            desiredRatio = 0.f;
        } else if (game.isGameOver()) {
            desiredRatio = 0.5f;
        } else {
            desiredRatio = 0.5f + 0.5f * static_cast<float>(std::tanh(targetEvalCp / 380.0));
        }
        smoothEvalRatio += (desiredRatio - smoothEvalRatio) * std::min(1.f, dt * 6.5f);

        // ---- Update Async Hint ----
        if (hintThinking && aiFuture.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
            auto sr = aiFuture.get();
            hintThinking = false;
            if (sr.move.isValid() && isLiveView()) {
                hintMove = sr.move;
                targetEvalCp = sr.whiteEvalCp;
                showToast("Hint: " + sr.move.toUCI(), 2.2f);
            }
        }

        // ---- Update Async AI (only when live & no hint running) ----
        if (screen == ScreenMode::Playing && playMode == PlayMode::VsComputer &&
            !game.isGameOver() && game.pos.whiteToMove != humanPlaysWhite && !hintThinking) {
            if (!aiThinking) {
                aiThinking = true;
                searchCancel.store(false, std::memory_order_relaxed);
                aiClock.restart();
                chess::Game snapshot = game;
                chess::Difficulty diff = aiDiff;
                aiFuture = std::async(std::launch::async, [snapshot, diff, &searchCancel]() {
                    return chess::ai::findBestMoveWithScore(snapshot, diff, &searchCancel);
                });
            } else if (aiFuture.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready &&
                       slideAnims.empty() && capFades.empty() &&
                       aiClock.getElapsedTime().asMilliseconds() >= 550 &&
                       lastSoundClock.getElapsedTime().asMilliseconds() >= lastSoundDurationMs + 180) {
                auto sr = aiFuture.get();
                aiThinking = false;
                if (sr.move.isValid()) {
                    commitMoveWithAnim(sr.move, false, Vector2f());
                    targetEvalCp = sr.whiteEvalCp;
                }
            }
        }

        // ==================== RENDER ====================
        drawGradientBg(window, winW, winH, Color(34, 25, 19), Color(20, 14, 10));

        if (screen == ScreenMode::Menu) {
            float tile = 68.f;
            for (int r = 0; r * tile < winH + tile; ++r)
                for (int c = 0; c * tile < winW + tile; ++c)
                    if ((r + c) % 2 == 0) {
                        RectangleShape sq(Vector2f(tile, tile));
                        sq.setPosition(c * tile, r * tile);
                        sq.setFillColor(Color(255, 224, 180, 6));
                        window.draw(sq);
                    }

            RectangleShape topBar(Vector2f(winW, 3.f));
            topBar.setFillColor(Color(214, 168, 86, 175));
            window.draw(topBar);

            drawFittedPiece(window, tFigures, chess::KING,
                            Vector2f(winW * 0.5f - 152.f, heroTop + 10.f), 58.f, 1.f, 235, false);
            drawFittedPiece(window, tFigures, -chess::QUEEN,
                            Vector2f(winW * 0.5f + 94.f, heroTop + 10.f), 58.f, 1.f, 235, false);

            if (hasFont) {
                drawCenteredText(window, fontBold, "CHESS", 54, Color(252, 214, 130),
                                 FloatRect(0.f, heroTop + 4.f, winW, 60.f));
                drawCenteredText(window, font, "Classic Strategy  |  By Jagnoor Singh", 14,
                                 Color(198, 178, 154), FloatRect(0.f, heroTop + 66.f, winW, 22.f));

                // 2P card
                drawRoundedRect(window, FloatRect(card2P.left, card2P.top + 5.f, card2P.width, card2P.height), 14.f, Color(0, 0, 0, 90));
                drawRoundedRect(window, card2P, 14.f, Color(44, 33, 25, 240), Color(128, 98, 70, 200), 1.5f);
                drawCenteredText(window, fontBold, "2 PLAYER MODE", 18, Color(248, 224, 176),
                                 FloatRect(card2P.left + 16.f, card2P.top + 20.f, card2P.width - 32.f, 26.f));
                drawCenteredText(window, font, "Pass & play on the same screen", 13, Color(196, 178, 158),
                                 FloatRect(card2P.left + 16.f, card2P.top + 52.f, card2P.width - 32.f, 20.f));
                drawCenteredText(window, font, "Includes castling, en passant,\npromotion, clocks, and PGN export.", 12,
                                 Color(156, 138, 120),
                                 FloatRect(card2P.left + 20.f, card2P.top + 96.f, card2P.width - 40.f, 52.f));
                drawButton(window, fontBold, mBtn2P, mousePos, 15);

                // AI card
                drawRoundedRect(window, FloatRect(cardAI.left, cardAI.top + 5.f, cardAI.width, cardAI.height), 14.f, Color(0, 0, 0, 90));
                drawRoundedRect(window, cardAI, 14.f, Color(44, 33, 25, 240), Color(128, 98, 70, 200), 1.5f);
                drawCenteredText(window, fontBold, "VS COMPUTER", 18, Color(248, 224, 176),
                                 FloatRect(cardAI.left + 16.f, cardAI.top + 20.f, cardAI.width - 32.f, 26.f));
                drawCenteredText(window, font, "Opening book + transposition AI", 13, Color(196, 178, 158),
                                 FloatRect(cardAI.left + 16.f, cardAI.top + 50.f, cardAI.width - 32.f, 20.f));

                drawButton(window, fontBold, mBtnWhite,   mousePos, 12);
                drawButton(window, fontBold, mBtnBlack,   mousePos, 12);
                drawButton(window, fontBold, mBtnRand,    mousePos, 12);
                drawButton(window, fontBold, mBtnEasy,    mousePos, 12);
                drawButton(window, fontBold, mBtnMed,     mousePos, 12);
                drawButton(window, fontBold, mBtnHard,    mousePos, 12);
                drawButton(window, fontBold, mBtnStartAI, mousePos, 15);

                // Options bar (Time Control & Board Theme)
                drawRoundedRect(window, optBar, 12.f, Color(40, 30, 23, 238), Color(102, 78, 56, 190), 1.5f);
                Text tTimeLbl("TIME", fontBold, 11);
                tTimeLbl.setFillColor(Color(186, 164, 140));
                tTimeLbl.setPosition(optBar.left + 16.f, optBar.top + 20.f);
                window.draw(tTimeLbl);
                for (int i = 0; i < 4; ++i) drawButton(window, fontBold, mTimeBtns[i], mousePos, 11);

                Text tThmLbl("BOARD", fontBold, 11);
                tThmLbl.setFillColor(Color(186, 164, 140));
                tThmLbl.setPosition(thx - 46.f, optBar.top + 20.f);
                window.draw(tThmLbl);
                for (int i = 0; i < 4; ++i) drawButton(window, fontBold, mThemeBtns[i], mousePos, 11);

                if (hasStartedGame) drawButton(window, fontBold, mBtnResume, mousePos, 13);

                drawCenteredText(window, font,
                                 "Right-click/drag to annotate   |   Arrow keys to replay   |   Ctrl+S save PGN",
                                 12, Color(148, 128, 110),
                                 FloatRect(0.f, winH - 32.f, winW, 22.f));
            }

            window.display();
            continue;
        }

        // ==================== PLAYING SCREEN ====================
        const int shownPly = std::clamp(viewPly, 0, totalPlies);
        const chess::Position& shownPos = game.history[shownPly].pos;
        const chess::Move& shownLastMove = game.history[shownPly].lastMove;
        bool live = isLiveView();

        // 1. Live Eval Bar
        if (showEvalBar) {
            drawRoundedRect(window, L.evalRect, 6.f, Color(34, 30, 28), Color(102, 80, 62), 1.5f);
            float whiteFrac = smoothEvalRatio;
            float whiteH = L.evalRect.height * whiteFrac;
            if (!boardFlipped) {
                RectangleShape wf(Vector2f(L.evalRect.width - 2.f, std::max(0.f, whiteH - 1.f)));
                wf.setPosition(L.evalRect.left + 1.f, L.evalRect.top + L.evalRect.height - whiteH);
                wf.setFillColor(Color(238, 234, 224));
                window.draw(wf);
            } else {
                RectangleShape wf(Vector2f(L.evalRect.width - 2.f, std::max(0.f, whiteH - 1.f)));
                wf.setPosition(L.evalRect.left + 1.f, L.evalRect.top + 1.f);
                wf.setFillColor(Color(238, 234, 224));
                window.draw(wf);
            }
            if (hasFont) {
                std::string evStr;
                if (std::abs(targetEvalCp) >= chess::ai::MATE - 100) {
                    int m = (chess::ai::MATE - std::abs(targetEvalCp) + 1) / 2;
                    evStr = "M" + std::to_string(std::max(1, m));
                } else {
                    std::ostringstream oss;
                    oss << std::fixed << std::setprecision(1) << (targetEvalCp / 100.f);
                    evStr = oss.str();
                }
                bool whiteOnBottom = !boardFlipped;
                FloatRect evArea = (targetEvalCp >= 0) == whiteOnBottom
                    ? FloatRect(L.evalRect.left - 3.f, L.evalRect.top + L.evalRect.height - 22.f, L.evalRect.width + 6.f, 18.f)
                    : FloatRect(L.evalRect.left - 3.f, L.evalRect.top + 4.f, L.evalRect.width + 6.f, 18.f);
                Color evCol = (targetEvalCp >= 0) ? Color(28, 22, 18) : Color(242, 232, 214);
                drawCenteredText(window, fontBold, evStr, 9, evCol, evArea);
            }
        }

        // 2. Board shadow, theme, frame
        drawRoundedRect(window, FloatRect(L.boardRect.left - 3.f, L.boardRect.top + 5.f,
                                          L.boardRect.width + 6.f, L.boardRect.height + 6.f),
                        8.f, Color(0, 0, 0, 110));
        drawBoardTheme(window, L, boardTheme, tBoard, tBoard0);
        RectangleShape boardFrame(Vector2f(L.boardRect.width, L.boardRect.height));
        boardFrame.setPosition(L.boardRect.left, L.boardRect.top);
        boardFrame.setFillColor(Color::Transparent);
        boardFrame.setOutlineThickness(2.f);
        boardFrame.setOutlineColor(Color(82, 56, 32));
        window.draw(boardFrame);

        // 3. Coordinates
        if (hasFont) {
            unsigned int lblSize = static_cast<unsigned int>(std::clamp(11.f * L.boardScale, 9.f, 16.f));
            Color lblCol = (boardTheme == BoardTheme::Wood) ? Color(62, 36, 16, 210)
                                                            : Color(230, 216, 198, 210);
            for (int i = 0; i < 8; ++i) {
                char fChar = static_cast<char>(boardFlipped ? ('h' - i) : ('a' + i));
                char rChar = static_cast<char>(boardFlipped ? ('1' + i) : ('8' - i));
                drawCenteredText(window, fontBold, std::string(1, fChar), lblSize, lblCol,
                                 FloatRect(L.boardRect.left + L.borderPx + i * L.sqPx,
                                           L.boardRect.top + L.borderPx + 8.f * L.sqPx,
                                           L.sqPx, L.borderPx));
                drawCenteredText(window, fontBold, std::string(1, rChar), lblSize, lblCol,
                                 FloatRect(L.boardRect.left,
                                           L.boardRect.top + L.borderPx + i * L.sqPx,
                                           L.borderPx, L.sqPx));
            }
        }

        // 4. Last move highlight
        if (shownLastMove.isValid()) {
            RectangleShape hi(Vector2f(L.sqPx, L.sqPx));
            hi.setFillColor(Color(220, 198, 66, 98));
            hi.setPosition(L.squarePos(shownLastMove.fromRow, shownLastMove.fromCol, boardFlipped));
            window.draw(hi);
            hi.setPosition(L.squarePos(shownLastMove.toRow, shownLastMove.toCol, boardFlipped));
            window.draw(hi);
        }

        // 5. Right-click square highlights
        for (const auto& [sq, alt] : markedSquares) {
            RectangleShape mk(Vector2f(L.sqPx, L.sqPx));
            mk.setPosition(L.squarePos(sq.r, sq.c, boardFlipped));
            mk.setFillColor(alt ? Color(224, 62, 54, 120) : Color(64, 186, 102, 110));
            window.draw(mk);
        }

        // 6. King in check highlight
        if (shownPos.isInCheck(shownPos.whiteToMove)) {
            int kr = -1, kc = -1;
            if (shownPos.findKing(shownPos.whiteToMove, kr, kc)) {
                Vector2f kp = L.squarePos(kr, kc, boardFlipped);
                RectangleShape chk(Vector2f(L.sqPx, L.sqPx));
                chk.setPosition(kp);
                chk.setFillColor(Color(220, 42, 42, 130));
                window.draw(chk);
                CircleShape glow(L.sqPx * 0.42f);
                glow.setPosition(kp.x + L.sqPx * 0.08f, kp.y + L.sqPx * 0.08f);
                glow.setFillColor(Color(255, 65, 65, 95));
                window.draw(glow);
            }
        }

        // 7. Selected square highlight
        if (live && hasSelection && !game.isGameOver()) {
            RectangleShape sel(Vector2f(L.sqPx, L.sqPx));
            sel.setPosition(L.squarePos(selRow, selCol, boardFlipped));
            sel.setFillColor(Color(246, 198, 66, 128));
            window.draw(sel);
        }

        // 8. Hovered legal target square outline
        BoardCoord hoverSq = L.screenToBoard(mousePos.x, mousePos.y, boardFlipped);
        if (live && isDragging && hoverSq.valid()) {
            for (const chess::Move& m : selMoves) {
                if (m.toRow == hoverSq.r && m.toCol == hoverSq.c) {
                    Vector2f hp = L.squarePos(hoverSq.r, hoverSq.c, boardFlipped);
                    RectangleShape hov(Vector2f(L.sqPx - 4.f, L.sqPx - 4.f));
                    hov.setPosition(hp.x + 2.f, hp.y + 2.f);
                    hov.setFillColor(Color(255, 255, 255, 38));
                    hov.setOutlineThickness(3.f);
                    hov.setOutlineColor(Color(255, 244, 190, 220));
                    window.draw(hov);
                    break;
                }
            }
        }

        // 9. Captured fade animations (live only)
        if (live) {
            for (const auto& cf : capFades) {
                float p = std::clamp(cf.elapsed / cf.duration, 0.f, 1.f);
                drawFittedPiece(window, tFigures, cf.piece,
                                L.squarePos(cf.row, cf.col, boardFlipped), L.sqPx,
                                1.f - 0.35f * p, static_cast<uint8_t>(220.f * (1.f - p)));
            }
        }

        // 10. Static pieces
        for (int r = 0; r < 8; ++r) {
            for (int c = 0; c < 8; ++c) {
                int piece = shownPos.board[r][c];
                if (piece == 0) continue;
                if (live && isDragging && r == selRow && c == selCol) continue;
                bool hiddenByAnim = false;
                if (live) {
                    for (const auto& a : slideAnims) {
                        if (a.toRow == r && a.toCol == c) { hiddenByAnim = true; break; }
                    }
                }
                if (hiddenByAnim) continue;
                drawFittedPiece(window, tFigures, piece, L.squarePos(r, c, boardFlipped), L.sqPx);
            }
        }

        // 11. Legal move dots / rings
        if (live && hasSelection && !game.isGameOver() && !promoActive) {
            bool drawn[8][8]{};
            for (const chess::Move& m : selMoves) {
                if (drawn[m.toRow][m.toCol]) continue;
                drawn[m.toRow][m.toCol] = true;
                Vector2f pos = L.squarePos(m.toRow, m.toCol, boardFlipped);
                if (m.isCapture()) {
                    float rad = L.sqPx * 0.42f;
                    CircleShape ring(rad);
                    ring.setPosition(pos.x + L.sqPx * 0.5f - rad, pos.y + L.sqPx * 0.5f - rad);
                    ring.setFillColor(Color::Transparent);
                    ring.setOutlineThickness(std::max(3.f, L.sqPx * 0.072f));
                    ring.setOutlineColor(Color(18, 18, 18, 125));
                    window.draw(ring);
                } else {
                    float rad = L.sqPx * 0.155f;
                    CircleShape dot(rad);
                    dot.setPosition(pos.x + L.sqPx * 0.5f - rad, pos.y + L.sqPx * 0.5f - rad);
                    dot.setFillColor(Color(18, 18, 18, 118));
                    window.draw(dot);
                }
            }
        }

        // 12. Hint arrow & user annotations arrows
        if (live && hintMove.isValid()) {
            drawArrow(window,
                      L.squareCenter(hintMove.fromRow, hintMove.fromCol, boardFlipped),
                      L.squareCenter(hintMove.toRow, hintMove.toCol, boardFlipped),
                      L.sqPx, Color(32, 200, 178, 205));
        }
        for (const auto& arr : userArrows) {
            drawArrow(window,
                      L.squareCenter(arr.fr, arr.fc, boardFlipped),
                      L.squareCenter(arr.tr, arr.tc, boardFlipped),
                      L.sqPx, arr.altColor ? Color(224, 62, 54, 195) : Color(238, 168, 42, 195));
        }

        // 13. Sliding animations & dragged piece
        if (live) {
            for (const auto& a : slideAnims) {
                float t = easeOutCubic(a.progress());
                Vector2f fromNorm = a.useScreenStart
                    ? a.screenStartNorm
                    : Vector2f(static_cast<float>(a.fromCol), static_cast<float>(a.fromRow));
                Vector2f toNorm(static_cast<float>(a.toCol), static_cast<float>(a.toRow));
                Vector2f curScreen = L.normToScreen(fromNorm + (toNorm - fromNorm) * t, boardFlipped);
                float lift = std::sin(a.progress() * static_cast<float>(PI));
                CircleShape sh(L.sqPx * 0.30f);
                sh.setScale(1.f, 0.55f);
                sh.setPosition(curScreen.x + L.sqPx * 0.20f, curScreen.y + L.sqPx * 0.72f + lift * 4.f);
                sh.setFillColor(Color(0, 0, 0, static_cast<uint8_t>(65.f * lift)));
                window.draw(sh);
                drawFittedPiece(window, tFigures, a.piece, curScreen, L.sqPx, 1.f + 0.11f * lift);
            }
            if (isDragging && hasSelection) {
                int piece = game.pos.board[selRow][selCol];
                if (piece != 0) {
                    CircleShape sh(L.sqPx * 0.30f);
                    sh.setScale(1.f, 0.55f);
                    sh.setPosition(dragPos.x + L.sqPx * 0.20f, dragPos.y + L.sqPx * 0.78f);
                    sh.setFillColor(Color(0, 0, 0, 72));
                    window.draw(sh);
                    drawFittedPiece(window, tFigures, piece, dragPos, L.sqPx, 1.12f);
                }
            }
        }

        // 14. Replay banner pill
        if (!live && hasFont) {
            drawRoundedRect(window, L.replayBanner, 12.f, Color(34, 24, 18, 240), Color(224, 174, 82), 1.5f);
            drawCenteredText(window, fontBold,
                             "Move " + std::to_string(shownPly) + "/" + std::to_string(totalPlies) + "  -  Click for Live",
                             11, Color(252, 224, 152), L.replayBanner);
        }

        // 15. Promotion picker
        if (promoActive) {
            RectangleShape dim(Vector2f(L.boardRect.width, L.boardRect.height));
            dim.setPosition(L.boardRect.left, L.boardRect.top);
            dim.setFillColor(Color(0, 0, 0, 95));
            window.draw(dim);
            FloatRect pr = getPromoRect(L);
            drawRoundedRect(window, pr, 10.f, Color(42, 31, 23, 250), Color(224, 178, 96), 2.f);
            for (int i = 0; i < 4; ++i) {
                FloatRect cell(pr.left + 6.f + i * L.sqPx, pr.top + 6.f, L.sqPx, L.sqPx);
                if (cell.contains(mousePos)) drawRoundedRect(window, cell, 6.f, Color(214, 162, 72, 115));
                drawFittedPiece(window, tFigures, (promoWhite ? 1 : -1) * promoOrder[i],
                                Vector2f(cell.left, cell.top), L.sqPx);
            }
        }

        // 16. Right Side Panel
        // Clocks card
        if (clockActive && hasFont) {
            drawRoundedRect(window, L.clockCard, 10.f, Color(44, 33, 25, 240), Color(96, 74, 56, 200), 1.5f);
            float halfW = (L.clockCard.width - 20.f) * 0.5f;
            auto drawClk = [&](float x, const char* lbl, float sec, bool active) {
                bool low = (sec < 15.f);
                Color bg = active ? (low ? Color(148, 42, 36) : Color(118, 82, 42)) : Color(34, 25, 19);
                Color bd = active ? (low ? Color(255, 118, 108) : Color(230, 182, 98)) : Color(76, 58, 44);
                FloatRect r(x, L.clockCard.top + 6.f, halfW, L.clockCard.height - 12.f);
                drawRoundedRect(window, r, 6.f, bg, bd, 1.5f);
                Text tl(lbl, fontBold, 10);
                tl.setFillColor(Color(214, 196, 174));
                tl.setPosition(r.left + 8.f, r.top + 9.f);
                window.draw(tl);
                Text tv(formatClock(sec), fontBold, 15);
                tv.setFillColor(low && active ? Color(255, 224, 220) : Color(252, 242, 224));
                FloatRect tb = tv.getLocalBounds();
                tv.setPosition(r.left + r.width - tb.width - 10.f, r.top + 6.f);
                window.draw(tv);
            };
            drawClk(L.clockCard.left + 6.f, "W", whiteTime, !game.isGameOver() && game.pos.whiteToMove);
            drawClk(L.clockCard.left + 14.f + halfW, "B", blackTime, !game.isGameOver() && !game.pos.whiteToMove);
        }

        // Status card
        drawRoundedRect(window, L.statusCard, 10.f, Color(44, 33, 25, 240), Color(96, 74, 56, 200), 1.5f);
        {
            float pulse = aiThinking ? (0.5f + 0.5f * std::sin(animClock.getElapsedTime().asSeconds() * 6.f)) : 1.f;
            CircleShape dot(9.f);
            dot.setPosition(L.statusCard.left + 14.f, L.statusCard.top + 14.f);
            if (game.isGameOver()) {
                dot.setFillColor(Color(224, 168, 72));
                dot.setOutlineColor(Color(255, 226, 158));
            } else if (game.pos.whiteToMove) {
                dot.setFillColor(Color(242, 240, 236, static_cast<uint8_t>(165 + 90 * pulse)));
                dot.setOutlineColor(Color(115, 100, 88));
            } else {
                dot.setFillColor(Color(208, 152, 58, static_cast<uint8_t>(165 + 90 * pulse)));
                dot.setOutlineColor(Color(92, 62, 22));
            }
            dot.setOutlineThickness(1.5f);
            window.draw(dot);

            if (hasFont) {
                std::string mainText;
                Color mainCol(246, 236, 220);
                if (game.isGameOver()) {
                    mainText = gameOverTitle(game.status);
                    mainCol = Color(252, 212, 128);
                } else if (aiThinking) {
                    int dots = 1 + (static_cast<int>(animClock.getElapsedTime().asSeconds() * 3.f) % 3);
                    mainText = "Thinking" + std::string(dots, '.');
                    mainCol = Color(230, 202, 142);
                } else {
                    mainText = game.pos.whiteToMove ? "White to move" : "Black to move";
                    if (game.isInCheck()) { mainText += " - CHECK!"; mainCol = Color(255, 118, 108); }
                }
                Text tM(mainText, fontBold, 15);
                tM.setFillColor(mainCol);
                tM.setPosition(L.statusCard.left + 35.f, L.statusCard.top + 11.f);
                window.draw(tM);

                std::string sub = (playMode == PlayMode::TwoPlayer)
                    ? ("2P  |  Move " + std::to_string(game.pos.fullmoveNumber))
                    : ("AI (" + difficultyName(aiDiff) + ")  |  " + (humanPlaysWhite ? "White" : "Black"));
                Text tS(sub, font, 11);
                tS.setFillColor(Color(186, 166, 146));
                tS.setPosition(L.statusCard.left + 14.f, L.statusCard.top + 40.f);
                window.draw(tS);

                if (game.isGameOver() && gameOverHidden) {
                    drawButton(window, fontBold, L.btnShowSummary, mousePos, 11);
                }
            }
        }

        // Captured pieces card
        drawRoundedRect(window, L.capCard, 10.f, Color(44, 33, 25, 240), Color(96, 74, 56, 200), 1.5f);
        if (hasFont) {
            chess::MaterialSummary mat = chess::computeMaterial(shownPos);
            auto drawCapRow = [&](float y, const char* lbl, const std::vector<int>& pieces, int adv) {
                Text tl(lbl, fontBold, 11);
                tl.setFillColor(Color(178, 158, 138));
                tl.setPosition(L.capCard.left + 12.f, y + 4.f);
                window.draw(tl);
                float px = L.capCard.left + 54.f;
                float maxW = L.capCard.width - 96.f;
                float step = pieces.empty() ? 18.f
                    : std::min(14.f, maxW / static_cast<float>(std::max<size_t>(1, pieces.size())));
                for (size_t i = 0; i < pieces.size(); ++i)
                    drawFittedPiece(window, tFigures, pieces[i], Vector2f(px + i * step, y), 19.f, 1.f, 235, false);
                if (adv > 0) {
                    FloatRect badge(L.capCard.left + L.capCard.width - 38.f, y + 1.f, 28.f, 17.f);
                    drawRoundedRect(window, badge, 5.f, Color(98, 72, 42));
                    drawCenteredText(window, fontBold, "+" + std::to_string(adv), 10, Color(252, 224, 154), badge);
                }
            };
            drawCapRow(L.capCard.top + 8.f,  "White:", mat.capturedByWhite, mat.materialDiff > 0 ? mat.materialDiff : 0);
            RectangleShape sep(Vector2f(L.capCard.width - 24.f, 1.f));
            sep.setPosition(L.capCard.left + 12.f, L.capCard.top + 36.f);
            sep.setFillColor(Color(76, 58, 44));
            window.draw(sep);
            drawCapRow(L.capCard.top + 43.f, "Black:", mat.capturedByBlack, mat.materialDiff < 0 ? -mat.materialDiff : 0);
        }

        // Move history card with visible scrollbar
        drawRoundedRect(window, L.movesCard, 10.f, Color(44, 33, 25, 240), Color(96, 74, 56, 200), 1.5f);
        if (hasFont) {
            Text hdr("MOVES  (click to replay)", fontBold, 10);
            hdr.setFillColor(Color(186, 164, 140));
            hdr.setPosition(L.movesCard.left + 12.f, L.movesCard.top + 7.f);
            window.draw(hdr);

            if (totalPlies == 0) {
                drawCenteredText(window, font, "No moves yet", 12, Color(138, 120, 104),
                                 FloatRect(L.movesCard.left, listTop, L.movesCard.width, listH));
            } else {
                float rightPad = needScroll ? 18.f : 10.f;
                float colW = (L.movesCard.width - 44.f - rightPad) * 0.5f;
                for (int vi = 0; vi < visRows; ++vi) {
                    int rowIdx = moveScrollRow + vi;
                    if (rowIdx >= totalRows) break;
                    float ry = listTop + vi * rowH;
                    if (rowIdx % 2 == 0) {
                        RectangleShape stripe(Vector2f(L.movesCard.width - 14.f - (needScroll ? 8.f : 0.f), rowH));
                        stripe.setPosition(L.movesCard.left + 7.f, ry);
                        stripe.setFillColor(Color(255, 232, 198, 12));
                        window.draw(stripe);
                    }
                    Text num(std::to_string(rowIdx + 1) + ".", font, 11);
                    num.setFillColor(Color(164, 144, 124));
                    num.setPosition(L.movesCard.left + 12.f, ry + 3.f);
                    window.draw(num);

                    auto drawSanCell = [&](int ply, float x) {
                        if (ply > totalPlies) return;
                        bool isCur = (ply == shownPly);
                        if (isCur) {
                            drawRoundedRect(window, FloatRect(x, ry + 1.f, colW - 2.f, rowH - 2.f),
                                            4.f, Color(196, 142, 56, 95));
                        }
                        Text ts(game.history[ply].san, isCur ? fontBold : font, 12);
                        ts.setFillColor(isCur ? Color(255, 240, 200) : Color(236, 224, 208));
                        ts.setPosition(x + 4.f, ry + 2.f);
                        window.draw(ts);
                    };
                    drawSanCell(rowIdx * 2 + 1, L.movesCard.left + 42.f);
                    drawSanCell(rowIdx * 2 + 2, L.movesCard.left + 44.f + colW);
                }

                if (needScroll) {
                    drawRoundedRect(window, L.scrollTrack, 3.f, Color(28, 20, 15, 200));
                    drawRoundedRect(window, L.scrollThumb, 3.f, Color(168, 132, 92, 220));
                }
            }
        }

        // Controls card
        drawRoundedRect(window, L.controlsCard, 10.f, Color(44, 33, 25, 240), Color(96, 74, 56, 200), 1.5f);
        if (hasFont) {
            drawButton(window, fontBold, L.btnUndo,   mousePos, 12);
            drawButton(window, fontBold, L.btnHint,   mousePos, 12);
            drawButton(window, fontBold, L.btnFlip,   mousePos, 12);
            drawButton(window, fontBold, L.btnTheme,  mousePos, 12);
            drawButton(window, fontBold, L.btnEval,   mousePos, 12);
            drawButton(window, fontBold, L.btnPGN,    mousePos, 12);
            drawButton(window, fontBold, L.btnNew,    mousePos, 12);
            drawButton(window, fontBold, L.btnResign, mousePos, 12);
            drawButton(window, fontBold, L.btnMenu,   mousePos, 12);
            drawButton(window, fontBold, L.btnSound,  mousePos, 11);
        }

        // Toast notification
        if (toastTimer > 0.f && hasFont) {
            uint8_t a = static_cast<uint8_t>(240.f * std::min(1.f, toastTimer * 2.f));
            FloatRect tr(L.boardRect.left + L.boardRect.width * 0.5f - 125.f,
                         L.boardRect.top + L.boardRect.height - 38.f, 250.f, 28.f);
            drawRoundedRect(window, tr, 14.f, Color(28, 20, 14, a), Color(224, 174, 82, a), 1.5f);
            drawCenteredText(window, fontBold, toastMsg, 12, Color(252, 232, 186, a), tr);
        }

        // Game Over overlay
        if (game.isGameOver() && !gameOverHidden && gameOverFade > 0.01f) {
            uint8_t aDim = static_cast<uint8_t>(145.f * gameOverFade);
            uint8_t aCard = static_cast<uint8_t>(248.f * gameOverFade);
            RectangleShape dim(Vector2f(L.boardRect.width, L.boardRect.height));
            dim.setPosition(L.boardRect.left, L.boardRect.top);
            dim.setFillColor(Color(10, 6, 4, aDim));
            window.draw(dim);
            drawRoundedRect(window, FloatRect(L.overCard.left, L.overCard.top + 5.f, L.overCard.width, L.overCard.height),
                            14.f, Color(0, 0, 0, static_cast<uint8_t>(100.f * gameOverFade)));
            drawRoundedRect(window, L.overCard, 14.f, Color(40, 30, 22, aCard),
                            Color(220, 174, 92, aCard), 2.f);
            if (hasFont && gameOverFade > 0.25f) {
                uint8_t aTxt = static_cast<uint8_t>(255.f * std::min(1.f, (gameOverFade - 0.2f) / 0.8f));
                drawCenteredText(window, fontBold, gameOverTitle(game.status), 28,
                                 Color(252, 214, 130, aTxt),
                                 FloatRect(L.overCard.left, L.overCard.top + 20.f, L.overCard.width, 38.f));
                drawCenteredText(window, font, gameOverReason(game.status), 15,
                                 Color(226, 210, 190, aTxt),
                                 FloatRect(L.overCard.left, L.overCard.top + 60.f, L.overCard.width, 26.f));
                drawButton(window, fontBold, L.btnRematch,   mousePos, 15);
                drawButton(window, fontBold, L.btnViewBoard, mousePos, 14);
                drawButton(window, fontBold, L.btnOverMenu,  mousePos, 13);
            }
        }

        window.display();
    }

    return 0;
}
