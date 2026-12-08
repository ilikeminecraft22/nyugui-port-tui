#pragma once

// nyuGUI-tui: a terminal port of nyuGUI.
// Header-only, ANSI truecolor, SGR mouse, no external dependencies.

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <poll.h>
#include <string>
#include <string_view>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------
// Basics
// ---------------------------------------------------------------------------

using Uint8 = std::uint8_t;
using Uint64 = std::uint64_t;

struct HexColor {
    Uint8 r = 0;
    Uint8 g = 0;
    Uint8 b = 0;
    Uint8 a = 255;
};

inline bool sameColor(const HexColor& a, const HexColor& b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

inline HexColor fromHexRGB(std::uint32_t rgb, Uint8 alpha = 255) {
    return {
        static_cast<Uint8>((rgb >> 16) & 0xFF),
        static_cast<Uint8>((rgb >> 8) & 0xFF),
        static_cast<Uint8>(rgb & 0xFF),
        alpha
    };
}

inline HexColor fromHexRGBA(std::uint32_t rgba) {
    return {
        static_cast<Uint8>((rgba >> 24) & 0xFF),
        static_cast<Uint8>((rgba >> 16) & 0xFF),
        static_cast<Uint8>((rgba >> 8) & 0xFF),
        static_cast<Uint8>(rgba & 0xFF)
    };
}

inline HexColor hexToColor(std::uint32_t rgb, Uint8 alpha = 255) {
    return fromHexRGB(rgb, alpha);
}

inline HexColor blendColor(const HexColor& dst, const HexColor& src) {
    if (src.a == 255) return src;
    if (src.a == 0) return dst;

    const unsigned a = src.a;
    const unsigned inv = 255u - a;
    auto mix = [&](Uint8 d, Uint8 s) -> Uint8 {
        return static_cast<Uint8>((static_cast<unsigned>(s) * a +
                                   static_cast<unsigned>(d) * inv) / 255u);
    };
    return {mix(dst.r, src.r), mix(dst.g, src.g), mix(dst.b, src.b), 255};
}

struct Dim {
    float scale = 0.0f;
    int offset = 0;
};

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    bool empty() const { return w <= 0 || h <= 0; }
    bool contains(int px, int py) const {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
};

inline Rect intersectRect(const Rect& a, const Rect& b) {
    const int x = std::max(a.x, b.x);
    const int y = std::max(a.y, b.y);
    const int r = std::min(a.x + a.w, b.x + b.w);
    const int btm = std::min(a.y + a.h, b.y + b.h);
    return {x, y, std::max(0, r - x), std::max(0, btm - y)};
}

inline bool nyuPointInRect(const Rect& r, int px, int py) {
    return r.contains(px, py);
}

// A small UTF-8 decoder. Returns len == 0 when the sequence is incomplete.
struct RuneInfo {
    char32_t cp = 0;
    std::size_t len = 0;
    bool valid = false;
};

inline RuneInfo decodeUtf8(std::string_view text, std::size_t pos) {
    if (pos >= text.size()) return {};

    const auto c0 = static_cast<unsigned char>(text[pos]);
    if (c0 < 0x80) return {static_cast<char32_t>(c0), 1, true};

    int need = 0;
    char32_t cp = 0;
    char32_t minimum = 0;

    if ((c0 & 0xE0) == 0xC0) {
        need = 1;
        cp = c0 & 0x1F;
        minimum = 0x80;
    } else if ((c0 & 0xF0) == 0xE0) {
        need = 2;
        cp = c0 & 0x0F;
        minimum = 0x800;
    } else if ((c0 & 0xF8) == 0xF0) {
        need = 3;
        cp = c0 & 0x07;
        minimum = 0x10000;
    } else {
        return {U'\uFFFD', 1, false};
    }

    if (pos + static_cast<std::size_t>(need) >= text.size()) return {};

    for (int i = 1; i <= need; ++i) {
        const auto c = static_cast<unsigned char>(text[pos + static_cast<std::size_t>(i)]);
        if ((c & 0xC0) != 0x80) return {U'\uFFFD', 1, false};
        cp = (cp << 6) | (c & 0x3F);
    }

    if (cp < minimum || cp > 0x10FFFF ||
        (cp >= 0xD800 && cp <= 0xDFFF)) {
        return {U'\uFFFD', 1, false};
    }

    return {cp, static_cast<std::size_t>(need + 1), true};
}

inline std::string encodeUtf8(char32_t cp) {
    std::string out;
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    return out;
}

inline int runeColumns(char32_t cp) {
    if (cp == 0) return 0;
    if (cp < 0x20 || cp == 0x7F) return -1;

    const auto in = [&](char32_t lo, char32_t hi) {
        return cp >= lo && cp <= hi;
    };

    // Combining marks and zero-width controls.
    if (in(0x0300, 0x036F) || in(0x0483, 0x0489) || in(0x0591, 0x05BD) ||
        in(0x0610, 0x061A) || in(0x064B, 0x065F) || in(0x0670, 0x0670) ||
        in(0x06D6, 0x06DC) || in(0x0E31, 0x0E31) || in(0x0E34, 0x0E3A) ||
        in(0x0E47, 0x0E4E) || in(0x1AB0, 0x1AFF) || in(0x1DC0, 0x1DFF) ||
        in(0x20D0, 0x20FF) || in(0xFE20, 0xFE2F) || cp == 0x200B ||
        cp == 0x200C || cp == 0x200D || cp == 0xFEFF) {
        return 0;
    }

    // East Asian wide / emoji blocks.
    if (in(0x1100, 0x115F) || in(0x2329, 0x232A) ||
        (in(0x2E80, 0xA4CF) && cp != 0x303F) ||
        in(0xAC00, 0xD7A3) || in(0xF900, 0xFAFF) ||
        in(0xFE10, 0xFE19) || in(0xFE30, 0xFE6F) ||
        in(0xFF00, 0xFF60) || in(0xFFE0, 0xFFE6) ||
        in(0x1F300, 0x1F64F) || in(0x1F900, 0x1F9FF) ||
        in(0x1FA70, 0x1FAFF) || in(0x20000, 0x3FFFD)) {
        return 2;
    }

    return 1;
}

inline int textColumns(std::string_view text) {
    int columns = 0;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const RuneInfo r = decodeUtf8(text, pos);
        if (r.len == 0) break;
        const int w = runeColumns(r.cp);
        if (w > 0) columns += w;
        pos += r.len;
    }
    return columns;
}

inline std::uint64_t nyuTicksMs() {
    using namespace std::chrono;
    return static_cast<std::uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count()
    );
}

// ---------------------------------------------------------------------------
// Terminal
// ---------------------------------------------------------------------------

inline bool nyuWriteAll(int fd, const std::string& data) {
    std::size_t done = 0;
    while (done < data.size()) {
        const ssize_t n = ::write(fd, data.data() + done, data.size() - done);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        done += static_cast<std::size_t>(n);
    }
    return true;
}

class Terminal {
public:
    Terminal() = default;
    ~Terminal() { stop(); }

    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;

    bool start(const std::string& title) {
        if (active_) return true;
        if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) return false;

        if (tcgetattr(STDIN_FILENO, &original_) != 0) return false;

        termios raw = original_;
        raw.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR |
                         IGNCR | ICRNL | IXON);
        raw.c_oflag &= ~OPOST;
        raw.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
        raw.c_cflag &= ~(CSIZE | PARENB);
        raw.c_cflag |= CS8;
        raw.c_cc[VMIN] = 0;
        raw.c_cc[VTIME] = 0;

        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) return false;

        originalValid_ = true;
        active_ = true;

        writeRaw(
            "\x1b[?1049h"   // alternate screen
            "\x1b[?25l"     // hide cursor
            "\x1b[?7l"      // disable autowrap
            "\x1b[?1003h"   // any-event mouse tracking (hover + drag)
            "\x1b[?1006h"   // SGR mouse encoding
            "\x1b[?2004h"   // bracketed paste
        );
        setTitle(title);
        return true;
    }

    void stop() {
        if (!active_) return;

        writeRaw(
            "\x1b[?2004l"
            "\x1b[?1006l"
            "\x1b[?1002l"
            "\x1b[?1000l"
            "\x1b[?1003l"
            "\x1b[?7h"
            "\x1b[0m"
            "\x1b[?25h"
            "\x1b[?1049l"
        );

        if (originalValid_) {
            tcsetattr(STDIN_FILENO, TCSAFLUSH, &original_);
            originalValid_ = false;
        }
        active_ = false;
    }

    bool active() const { return active_; }

    void setTitle(const std::string& value) {
        if (!active_) return;

        std::string clean;
        clean.reserve(value.size());
        for (unsigned char c : value) {
            if (c < 0x20 || c == 0x7F) clean.push_back(' ');
            else clean.push_back(static_cast<char>(c));
        }
        writeRaw("\x1b]0;" + clean + "\x07");
    }

    std::pair<int, int> size() const {
        winsize ws{};
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 &&
            ws.ws_col > 0 && ws.ws_row > 0) {
            return {static_cast<int>(ws.ws_col), static_cast<int>(ws.ws_row)};
        }

        int w = 80;
        int h = 24;
        if (const char* cols = std::getenv("COLUMNS")) {
            if (const int v = std::atoi(cols); v > 0) w = v;
        }
        if (const char* lines = std::getenv("LINES")) {
            if (const int v = std::atoi(lines); v > 0) h = v;
        }
        return {w, h};
    }

    void writeRaw(const std::string& data) const {
        if (!data.empty()) nyuWriteAll(STDOUT_FILENO, data);
    }

private:
    bool active_ = false;
    bool originalValid_ = false;
    termios original_{};
};

// ---------------------------------------------------------------------------
// Screen buffer
// ---------------------------------------------------------------------------

class Screen {
public:
    struct Cell {
        char32_t ch = U' ';
        HexColor fg = fromHexRGB(0xFFFFFF);
        HexColor bg = fromHexRGB(0x000000);
        bool continuation = false;

        bool operator==(const Cell& other) const {
            return ch == other.ch && continuation == other.continuation &&
                   sameColor(fg, other.fg) && sameColor(bg, other.bg);
        }
    };

    class ClipScope {
    public:
        ClipScope(Screen& screen, const Rect& rect)
            : screen_(screen), previous_(screen.clip_) {
            screen_.clip_ = intersectRect(previous_, rect);
        }

        ~ClipScope() { screen_.clip_ = previous_; }

        ClipScope(const ClipScope&) = delete;
        ClipScope& operator=(const ClipScope&) = delete;

    private:
        Screen& screen_;
        Rect previous_;
    };

    Screen() = default;

    void resize(int width, int height) {
        width = std::max(0, width);
        height = std::max(0, height);
        if (width == width_ && height == height_) return;

        width_ = width;
        height_ = height;
        cells_.assign(static_cast<std::size_t>(width_) * height_, Cell{});
        prev_.clear();
        clip_ = {0, 0, width_, height_};
    }

    int width() const { return width_; }
    int height() const { return height_; }

    void clear(const HexColor& color) {
        Cell fill;
        fill.bg = color.a == 255 ? color : blendColor(fill.bg, color);
        cells_.assign(static_cast<std::size_t>(width_) * height_, fill);
        clip_ = {0, 0, width_, height_};
    }

    void fillRect(int x, int y, int w, int h, const HexColor& color) {
        if (color.a == 0) return;

        const Rect r = intersectRect(clip_, Rect{x, y, w, h});
        for (int py = r.y; py < r.y + r.h; ++py) {
            for (int px = r.x; px < r.x + r.w; ++px) {
                Cell& c = cells_[index(px, py)];
                c.bg = color.a == 255 ? color : blendColor(c.bg, color);
                c.ch = U' ';
                c.continuation = false;
            }
        }
    }

    void putGlyph(int x, int y, char32_t ch, const HexColor& fg) {
        int width = runeColumns(ch);
        if (width < 0) {
            ch = U'?';
            width = 1;
        }
        if (width == 0) return;
        if (!inClip(x, y) || x + width > clip_.x + clip_.w) return;

        clearWideNeighbours(x, y);
        Cell& c = cells_[index(x, y)];
        c.ch = ch;
        c.continuation = false;
        c.fg = blendColor(c.bg, fg);

        if (width == 2) {
            Cell& next = cells_[index(x + 1, y)];
            next.ch = 0;
            next.continuation = true;
            next.fg = c.fg;
            next.bg = c.bg;
        }
    }

    void putCell(int x, int y, char32_t ch, const HexColor& fg,
                 const HexColor& bg) {
        int width = runeColumns(ch);
        if (width < 0) {
            ch = U'?';
            width = 1;
        }
        if (width == 0) width = 1;
        if (!inClip(x, y) || x + width > clip_.x + clip_.w) return;

        clearWideNeighbours(x, y);
        Cell& c = cells_[index(x, y)];
        c.bg = bg.a == 255 ? bg : blendColor(c.bg, bg);
        c.ch = ch;
        c.continuation = false;
        c.fg = blendColor(c.bg, fg);

        if (width == 2) {
            Cell& next = cells_[index(x + 1, y)];
            next.ch = 0;
            next.continuation = true;
            next.fg = c.fg;
            next.bg = c.bg;
        }
    }

    void drawText(int x, int y, std::string_view text, const HexColor& fg) {
        int pen = x;
        std::size_t pos = 0;
        while (pos < text.size()) {
            const RuneInfo r = decodeUtf8(text, pos);
            if (r.len == 0) break;
            const int width = runeColumns(r.cp);
            if (width > 0) {
                putGlyph(pen, y, r.cp, fg);
                pen += width;
            }
            pos += r.len;
        }
    }

    int columns(std::string_view text) const { return textColumns(text); }

    static int textColumns(std::string_view text) { return ::textColumns(text); }

    void flush() {
        std::string out;
        out.reserve(static_cast<std::size_t>(width_ * height_ * 4 + 64));

        if (prev_.size() != cells_.size()) {
            prev_.assign(cells_.size(), Cell{0, {}, {}, false});
            out += "\x1b[2J";
        }

        HexColor currentFg{};
        HexColor currentBg{};
        bool haveFg = false;
        bool haveBg = false;
        int lastX = -1;
        int lastY = -1;
        bool wrote = false;

        for (int y = 0; y < height_; ++y) {
            for (int x = 0; x < width_; ++x) {
                const std::size_t idx = index(x, y);
                const Cell& cell = cells_[idx];
                if (cell.continuation) continue;
                if (cell == prev_[idx]) continue;

                if (lastX != x || lastY != y) {
                    out += "\x1b[";
                    out += std::to_string(y + 1);
                    out.push_back(';');
                    out += std::to_string(x + 1);
                    out.push_back('H');
                    lastX = x;
                    lastY = y;
                }

                if (!haveFg || !sameColor(currentFg, cell.fg)) {
                    out += "\x1b[38;2;";
                    out += std::to_string(cell.fg.r);
                    out.push_back(';');
                    out += std::to_string(cell.fg.g);
                    out.push_back(';');
                    out += std::to_string(cell.fg.b);
                    out.push_back('m');
                    currentFg = cell.fg;
                    haveFg = true;
                }

                if (!haveBg || !sameColor(currentBg, cell.bg)) {
                    out += "\x1b[48;2;";
                    out += std::to_string(cell.bg.r);
                    out.push_back(';');
                    out += std::to_string(cell.bg.g);
                    out.push_back(';');
                    out += std::to_string(cell.bg.b);
                    out.push_back('m');
                    currentBg = cell.bg;
                    haveBg = true;
                }

                out += encodeUtf8(cell.ch);
                const int cw = std::max(1, runeColumns(cell.ch));
                lastX = x + cw;
                lastY = y;
                wrote = true;
            }
        }

        if (wrote) out += "\x1b[0m";
        if (!out.empty()) nyuWriteAll(STDOUT_FILENO, out);
        prev_ = cells_;
    }

private:
    std::size_t index(int x, int y) const {
        return static_cast<std::size_t>(y) * width_ + x;
    }

    bool inClip(int x, int y) const {
        return x >= clip_.x && x < clip_.x + clip_.w &&
               y >= clip_.y && y < clip_.y + clip_.h;
    }

    void clearWideNeighbours(int x, int y) {
        Cell& c = cells_[index(x, y)];
        if (c.continuation && x > 0) {
            Cell& left = cells_[index(x - 1, y)];
            left.ch = U' ';
            left.continuation = false;
        }
        if (x + 1 < width_) {
            Cell& right = cells_[index(x + 1, y)];
            if (right.continuation) {
                right.ch = U' ';
                right.continuation = false;
            }
        }
    }

    int width_ = 0;
    int height_ = 0;
    Rect clip_{};
    std::vector<Cell> cells_;
    std::vector<Cell> prev_;
};

// ---------------------------------------------------------------------------
// Input events
// ---------------------------------------------------------------------------

enum class KeyCode {
    Unknown,
    Char,
    Escape,
    Enter,
    Tab,
    Backspace,
    Delete,
    Insert,
    Home,
    End,
    PageUp,
    PageDown,
    Left,
    Right,
    Up,
    Down,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12
};

struct KeyEvent {
    KeyCode key = KeyCode::Unknown;
    std::string text;
    char32_t codepoint = 0;
    bool ctrl = false;
    bool alt = false;
    bool shift = false;
};

enum class MouseButton {
    None,
    Left,
    Middle,
    Right,
    WheelUp,
    WheelDown,
    WheelLeft,
    WheelRight
};

enum class MouseAction {
    Move,
    Press,
    Release,
    Wheel
};

struct MouseEvent {
    int x = 0;
    int y = 0;
    MouseButton button = MouseButton::None;
    MouseAction action = MouseAction::Move;
    bool ctrl = false;
    bool alt = false;
    bool shift = false;
};

// ---------------------------------------------------------------------------
// Widgets
// ---------------------------------------------------------------------------

struct TTF_Font;  // Kept as an opaque compatibility type; TUI text is cell-based.

#define NYU_WIDGET_CHAIN(Self, Base)                                              \
    Self& setParent(Widget* v) { Base::setParent(v); return *this; }              \
    Self& setX(Dim v) { Base::setX(v); return *this; }                            \
    Self& setY(Dim v) { Base::setY(v); return *this; }                            \
    Self& setWidth(Dim v) { Base::setWidth(v); return *this; }                    \
    Self& setHeight(Dim v) { Base::setHeight(v); return *this; }                  \
    Self& setPosition(Dim nx, Dim ny) { Base::setPosition(nx, ny); return *this; }\
    Self& setSize(Dim nw, Dim nh) { Base::setSize(nw, nh); return *this; }        \
    Self& setBackgroundColor(HexColor c) { Base::setBackgroundColor(c); return *this; } \
    Self& setBackgroundColor(uint32_t rgb, Uint8 a = 255) {                       \
        Base::setBackgroundColor(rgb, a); return *this; }                         \
    Self& setZIndex(int v) { Base::setZIndex(v); return *this; }                  \
    Self& setVisible(bool v) { Base::setVisible(v); return *this; }               \
    Self& bringToFront() { Base::bringToFront(); return *this; }                  \
    Self& sendToBack() { Base::sendToBack(); return *this; }

#define NYU_WIDGET_CHAIN_NO_BG(Self, Base)                                       \
    Self& setParent(Widget* v) { Base::setParent(v); return *this; }              \
    Self& setX(Dim v) { Base::setX(v); return *this; }                            \
    Self& setY(Dim v) { Base::setY(v); return *this; }                            \
    Self& setWidth(Dim v) { Base::setWidth(v); return *this; }                    \
    Self& setHeight(Dim v) { Base::setHeight(v); return *this; }                  \
    Self& setPosition(Dim nx, Dim ny) { Base::setPosition(nx, ny); return *this; }\
    Self& setSize(Dim nw, Dim nh) { Base::setSize(nw, nh); return *this; }        \
    Self& setZIndex(int v) { Base::setZIndex(v); return *this; }                  \
    Self& setVisible(bool v) { Base::setVisible(v); return *this; }               \
    Self& bringToFront() { Base::bringToFront(); return *this; }                  \
    Self& sendToBack() { Base::sendToBack(); return *this; }

class Widget;

struct WidgetConfig {
    Widget* parent = nullptr;
    Dim x{};
    Dim y{};
    Dim width{};
    Dim height{};
    HexColor bgColor{};
    int zIndex = 0;
    bool visible = true;
};

class Widget {
public:
    Dim x{};
    Dim y{};
    Dim width{};
    Dim height{};
    HexColor bgColor{};
    int zIndex = 0;
    bool visible = true;

    Widget* parent = nullptr;
    mutable std::vector<Widget*> children;

    explicit Widget(const WidgetConfig& opts = {})
        : x(opts.x),
          y(opts.y),
          width(opts.width),
          height(opts.height),
          bgColor(opts.bgColor),
          zIndex(opts.zIndex),
          visible(opts.visible) {
        if (opts.parent) setParent(opts.parent);
    }

    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;
    Widget(Widget&&) = delete;
    Widget& operator=(Widget&&) = delete;

    virtual ~Widget() {
        if (parent) {
            auto& siblings = parent->children;
            siblings.erase(
                std::remove(siblings.begin(), siblings.end(), this),
                siblings.end()
            );
        }

        for (Widget* child : children) {
            if (child && child->parent == this) child->parent = nullptr;
        }
        children.clear();
    }

    virtual std::array<int, 4> get_real_size() const {
        std::array<int, 4> p{0, 0, 0, 0};
        if (parent) p = parent->get_real_size();

        const int px = p[0];
        const int py = p[1];
        const int pw = p[2];
        const int ph = p[3];

        const int rx = px + static_cast<int>(pw * x.scale) + x.offset;
        const int ry = py + static_cast<int>(ph * y.scale) + y.offset;
        const int rw = static_cast<int>(pw * width.scale) + width.offset;
        const int rh = static_cast<int>(ph * height.scale) + height.offset;

        return {rx, ry, rw, rh};
    }

    Widget& setParent(Widget* newParent) {
        if (newParent == this || newParent == parent) return *this;

        for (Widget* ancestor = newParent; ancestor; ancestor = ancestor->parent) {
            if (ancestor == this) {
                std::cerr << "nyuGUI-tui: refusing to create a widget parent cycle\n";
                return *this;
            }
        }

        if (parent) {
            auto& siblings = parent->children;
            siblings.erase(
                std::remove(siblings.begin(), siblings.end(), this),
                siblings.end()
            );
        }

        parent = newParent;
        if (parent) parent->children.push_back(this);
        return *this;
    }

    Widget& setX(Dim value) { x = value; return *this; }
    Widget& setY(Dim value) { y = value; return *this; }
    Widget& setWidth(Dim value) { width = value; return *this; }
    Widget& setHeight(Dim value) { height = value; return *this; }
    Widget& setPosition(Dim newX, Dim newY) { x = newX; y = newY; return *this; }
    Widget& setSize(Dim newWidth, Dim newHeight) {
        width = newWidth;
        height = newHeight;
        return *this;
    }

    Widget& setBackgroundColor(HexColor color) { bgColor = color; return *this; }

    Widget& setBackgroundColor(uint32_t rgb, Uint8 alpha = 255) {
        bgColor = fromHexRGB(rgb, alpha);
        return *this;
    }

    Widget& setZIndex(int value) { zIndex = value; return *this; }
    Widget& setVisible(bool value) { visible = value; return *this; }

    Widget& bringToFront() {
        if (!parent) return *this;

        int maxZ = zIndex;
        bool needsRaise = false;
        for (const Widget* sibling : parent->children) {
            if (!sibling || sibling == this) continue;
            maxZ = std::max(maxZ, sibling->zIndex);
            if (sibling->zIndex >= zIndex) needsRaise = true;
        }
        if (needsRaise) zIndex = maxZ + 1;
        return *this;
    }

    Widget& sendToBack() {
        if (!parent) return *this;

        int minZ = zIndex;
        bool needsLower = false;
        for (const Widget* sibling : parent->children) {
            if (!sibling || sibling == this) continue;
            minZ = std::min(minZ, sibling->zIndex);
            if (sibling->zIndex <= zIndex) needsLower = true;
        }
        if (needsLower) zIndex = minZ - 1;
        return *this;
    }

    const std::vector<Widget*>& orderedChildren() const {
        bool sorted = true;
        for (std::size_t i = 1; i < children.size(); ++i) {
            if (children[i - 1]->zIndex > children[i]->zIndex) {
                sorted = false;
                break;
            }
        }

        if (!sorted) {
            std::stable_sort(
                children.begin(),
                children.end(),
                [](const Widget* a, const Widget* b) {
                    return a->zIndex < b->zIndex;
                }
            );
        }
        return children;
    }

    std::vector<Widget*> sortedChildren() const { return orderedChildren(); }

    virtual bool containsPoint(int px, int py) const {
        if (!visible) return false;
        const auto r = get_real_size();
        return px >= r[0] && px < r[0] + r[2] &&
               py >= r[1] && py < r[1] + r[3];
    }

    virtual Widget* hitTest(int px, int py) {
        if (!visible) return nullptr;

        const auto& ordered = orderedChildren();
        for (auto it = ordered.rbegin(); it != ordered.rend(); ++it) {
            if (Widget* hit = (*it)->hitTest(px, py)) return hit;
        }
        return containsPoint(px, py) ? this : nullptr;
    }

    virtual void draw(Screen& screen) const {
        if (!visible) return;

        const auto real = get_real_size();
        screen.fillRect(real[0], real[1], real[2], real[3], bgColor);

        for (const Widget* child : orderedChildren()) child->draw(screen);
    }
};

// ---------------------------------------------------------------------------
// TextLabel
// ---------------------------------------------------------------------------

struct TextLabelConfig {
    Widget* parent = nullptr;
    Dim x{};
    Dim y{};
    Dim width{};
    Dim height{};
    HexColor bgColor{};
    int zIndex = 0;
    int fontSize = 16;
    bool visible = true;
    std::string text;
    std::string align = "center";
    TTF_Font* font = nullptr;
    HexColor textcolor = fromHexRGB(0xFFFFFF);
};

class TextLabel : public Widget {
protected:
    std::string fontPath_;
    bool externalFont_ = false;

    virtual HexColor getDrawBackgroundColor() const { return bgColor; }
    virtual HexColor getDrawTextColor() const { return textcolor; }
    virtual std::string getDrawText() const { return text; }

public:
    std::string text;
    std::string align = "center";
    TTF_Font* font = nullptr;
    HexColor textcolor = fromHexRGB(0xFFFFFF);
    int fontSize = 16;

    explicit TextLabel(const TextLabelConfig& opts = {})
        : Widget(WidgetConfig{
              .parent = opts.parent,
              .x = opts.x,
              .y = opts.y,
              .width = opts.width,
              .height = opts.height,
              .bgColor = opts.bgColor,
              .zIndex = opts.zIndex,
              .visible = opts.visible
          }),
          text(opts.text),
          align(opts.align),
          font(opts.font),
          textcolor(opts.textcolor),
          fontSize(opts.fontSize) {
        if (font) externalFont_ = true;
        if (align != "left" && align != "center" && align != "right") align = "center";
    }

    ~TextLabel() override = default;

    TextLabel& setText(std::string value) { text = std::move(value); return *this; }

    TextLabel& setAlign(std::string value) {
        if (value == "left" || value == "center" || value == "right") {
            align = std::move(value);
        } else {
            std::cerr << "nyuGUI-tui: align must be left, center, or right\n";
        }
        return *this;
    }

    TextLabel& setTextColor(HexColor color) { textcolor = color; return *this; }

    TextLabel& setTextColor(uint32_t rgb, Uint8 alpha = 255) {
        textcolor = fromHexRGB(rgb, alpha);
        return *this;
    }

    TextLabel& setFontSize(int value) {
        if (value <= 0) {
            std::cerr << "nyuGUI-tui: font size must be greater than zero\n";
            return *this;
        }
        fontSize = value;
        return *this;
    }

    TextLabel& setFontFile(std::string path) {
        if (path.empty()) {
            std::cerr << "nyuGUI-tui: font path cannot be empty\n";
            return *this;
        }
        fontPath_ = std::move(path);
        externalFont_ = false;
        font = nullptr;
        return *this;
    }

    TextLabel& setFont(TTF_Font* value) {
        font = value;
        externalFont_ = value != nullptr;
        fontPath_.clear();
        return *this;
    }

    NYU_WIDGET_CHAIN(TextLabel, Widget)

    void draw(Screen& screen) const override {
        if (!visible) return;

        const auto real = get_real_size();
        const int x = real[0];
        const int y = real[1];
        const int w = real[2];
        const int h = real[3];
        if (w <= 0 || h <= 0) return;

        screen.fillRect(x, y, w, h, getDrawBackgroundColor());

        const std::string value = getDrawText();
        if (!value.empty()) {
            const int columns = Screen::textColumns(value);
            int textX = x;
            if (align == "center") textX = x + (w - columns) / 2;
            else if (align == "right") textX = x + w - columns;

            const int textY = y + std::max(0, (h - 1) / 2);
            screen.drawText(textX, textY, value, getDrawTextColor());
        }

        for (const Widget* child : orderedChildren()) child->draw(screen);
    }
};

// ---------------------------------------------------------------------------
// TextButton
// ---------------------------------------------------------------------------

class TextButton : public TextLabel {
protected:
    HexColor getDrawBackgroundColor() const override {
        if (pressed_) return pressedColor_;
        if (hovered_) return hoverColor_;
        return normalColor_;
    }

public:
    HexColor normalColor_ = fromHexRGB(0x000000);
    HexColor hoverColor_ = fromHexRGB(0x666666);
    HexColor pressedColor_ = fromHexRGB(0xFFFFFF);

    bool hovered_ = false;
    bool pressed_ = false;

    std::function<void()> onClick_;

    TextButton() { TextLabel::setBackgroundColor(normalColor_); }

    TextButton& setOnClick(std::function<void()> callback) {
        onClick_ = std::move(callback);
        return *this;
    }

    void click() {
        if (onClick_) onClick_();
    }

    TextButton& setBackgroundColor(HexColor color) {
        normalColor_ = color;
        TextLabel::setBackgroundColor(color);
        return *this;
    }

    TextButton& setBackgroundColor(uint32_t rgb, Uint8 alpha = 255) {
        return setBackgroundColor(fromHexRGB(rgb, alpha));
    }

    TextButton& setHoverColor(HexColor color) { hoverColor_ = color; return *this; }

    TextButton& setHoverColor(uint32_t rgb, Uint8 alpha = 255) {
        hoverColor_ = fromHexRGB(rgb, alpha);
        return *this;
    }

    TextButton& setPressedColor(HexColor color) {
        pressedColor_ = color;
        return *this;
    }

    TextButton& setPressedColor(uint32_t rgb, Uint8 alpha = 255) {
        pressedColor_ = fromHexRGB(rgb, alpha);
        return *this;
    }

    TextButton& setHovered(bool value) { hovered_ = value; return *this; }
    TextButton& setPressed(bool value) { pressed_ = value; return *this; }

    TextButton& setText(std::string value) {
        TextLabel::setText(std::move(value));
        return *this;
    }

    TextButton& setAlign(std::string value) {
        TextLabel::setAlign(std::move(value));
        return *this;
    }

    TextButton& setTextColor(HexColor color) {
        TextLabel::setTextColor(color);
        return *this;
    }

    TextButton& setTextColor(uint32_t rgb, Uint8 alpha = 255) {
        TextLabel::setTextColor(rgb, alpha);
        return *this;
    }

    TextButton& setFontSize(int value) {
        TextLabel::setFontSize(value);
        return *this;
    }

    TextButton& setFontFile(std::string path) {
        TextLabel::setFontFile(std::move(path));
        return *this;
    }

    TextButton& setFont(TTF_Font* value) {
        TextLabel::setFont(value);
        return *this;
    }

    NYU_WIDGET_CHAIN_NO_BG(TextButton, TextLabel)
};

// ---------------------------------------------------------------------------
// TextInput
// ---------------------------------------------------------------------------

struct TextInputConfig {
    Widget* parent = nullptr;
    Dim x{};
    Dim y{};
    Dim width{};
    Dim height{};
    HexColor bgColor{};
    int zIndex = 0;
    int fontSize = 16;
    bool visible = true;
    std::string text;
    TTF_Font* font = nullptr;
    HexColor textcolor = fromHexRGB(0xFFFFFF);

    std::string placeholder;
    HexColor placeholderColor = fromHexRGB(0x888888);

    HexColor focusedBgColor = fromHexRGB(0x252525);
    HexColor hoverBgColor = fromHexRGB(0x202020);

    HexColor borderColor = fromHexRGB(0x555555);
    HexColor focusedBorderColor = fromHexRGB(0x0078D7);
    HexColor cursorColor = fromHexRGB(0xFFFFFF);

    int padding = 1;  // cells, not pixels
    std::size_t maxLength = 0;
    bool password = false;

    std::function<void(const std::string&)> onTextChanged;
    std::function<void(const std::string&)> onSubmit;
};

class TextInput : public TextLabel {
public:
    std::string placeholder_;
    HexColor placeholderColor_;

    HexColor focusedBgColor_;
    HexColor hoverBgColor_;
    HexColor borderColor_;
    HexColor focusedBorderColor_;
    HexColor cursorColor_;

    int padding_;
    std::size_t maxLength_;
    bool password_;

    bool focused_ = false;
    bool hovered_ = false;

    std::size_t cursorPosition_ = 0;

    mutable int scrollX_ = 0;
    mutable Uint64 lastCursorBlink_ = 0;
    mutable bool cursorVisible_ = true;

    std::function<void(const std::string&)> onTextChanged_;
    std::function<void(const std::string&)> onSubmit_;

    static std::size_t nextCharacter(const std::string& value, std::size_t position) {
        if (position >= value.size()) return value.size();
        ++position;
        while (position < value.size() &&
               (static_cast<unsigned char>(value[position]) & 0xC0) == 0x80) {
            ++position;
        }
        return position;
    }

    static std::size_t previousCharacter(const std::string& value, std::size_t position) {
        if (position == 0) return 0;
        --position;
        while (position > 0 &&
               (static_cast<unsigned char>(value[position]) & 0xC0) == 0x80) {
            --position;
        }
        return position;
    }

    static std::size_t countCharacters(const std::string& value, std::size_t byteLimit) {
        std::size_t count = 0;
        const std::size_t end = std::min(byteLimit, value.size());
        for (std::size_t i = 0; i < end; ++i) {
            if ((static_cast<unsigned char>(value[i]) & 0xC0) != 0x80) ++count;
        }
        return count;
    }

    static std::size_t countCharacters(const std::string& value) {
        return countCharacters(value, value.size());
    }

    void notifyChanged() {
        if (onTextChanged_) onTextChanged_(text);
    }

    void resetCursorBlink() {
        cursorVisible_ = true;
        lastCursorBlink_ = nyuTicksMs();
    }

    int measureBytes(const char* data, std::size_t length) const {
        if (!data) return 0;
        return textColumns(std::string_view(data, length));
    }

    int prefixColumns(std::size_t bytePos) const {
        bytePos = std::min(bytePos, text.size());
        if (!password_) return textColumns(std::string_view(text).substr(0, bytePos));
        return static_cast<int>(countCharacters(text, bytePos));
    }

    void insertText(std::string input) {
        input.erase(
            std::remove_if(input.begin(), input.end(),
                [](unsigned char c) { return c < 0x20 || c == 0x7F; }),
            input.end()
        );
        if (input.empty()) return;

        if (maxLength_ > 0) {
            const std::size_t current = countCharacters(text);
            if (current >= maxLength_) return;

            const std::size_t allowed = maxLength_ - current;
            std::size_t bytePos = 0;
            std::size_t chars = 0;
            while (bytePos < input.size() && chars < allowed) {
                bytePos = nextCharacter(input, bytePos);
                ++chars;
            }
            input.resize(bytePos);
        }

        text.insert(cursorPosition_, input);
        cursorPosition_ += input.size();
        resetCursorBlink();
        notifyChanged();
    }

    bool handleKey(const KeyEvent& event) {
        if (!focused_) return false;

        if (!event.text.empty() && !event.ctrl && !event.alt) {
            insertText(event.text);
            return true;
        }

        if (event.ctrl && event.key == KeyCode::Char) {
            if (event.codepoint == U'a') {
                cursorPosition_ = 0;
                resetCursorBlink();
                return true;
            }
            if (event.codepoint == U'e') {
                cursorPosition_ = text.size();
                resetCursorBlink();
                return true;
            }
            if (event.codepoint == U'u') {
                text.clear();
                cursorPosition_ = 0;
                scrollX_ = 0;
                resetCursorBlink();
                notifyChanged();
                return true;
            }
        }

        switch (event.key) {
            case KeyCode::Enter:
                if (onSubmit_) onSubmit_(text);
                return true;

            case KeyCode::Left:
                cursorPosition_ = previousCharacter(text, cursorPosition_);
                resetCursorBlink();
                return true;

            case KeyCode::Right:
                cursorPosition_ = nextCharacter(text, cursorPosition_);
                resetCursorBlink();
                return true;

            case KeyCode::Home:
                cursorPosition_ = 0;
                resetCursorBlink();
                return true;

            case KeyCode::End:
                cursorPosition_ = text.size();
                resetCursorBlink();
                return true;

            case KeyCode::Backspace:
                if (cursorPosition_ > 0) {
                    const std::size_t previous = previousCharacter(text, cursorPosition_);
                    text.erase(previous, cursorPosition_ - previous);
                    cursorPosition_ = previous;
                    resetCursorBlink();
                    notifyChanged();
                }
                return true;

            case KeyCode::Delete:
                if (cursorPosition_ < text.size()) {
                    const std::size_t next = nextCharacter(text, cursorPosition_);
                    text.erase(cursorPosition_, next - cursorPosition_);
                    resetCursorBlink();
                    notifyChanged();
                }
                return true;

            default:
                break;
        }

        return false;
    }

protected:
    HexColor getDrawBackgroundColor() const override {
        if (focused_) return focusedBgColor_;
        if (hovered_) return hoverBgColor_;
        return bgColor;
    }

public:
    explicit TextInput(const TextInputConfig& opts = {})
        : TextLabel(TextLabelConfig{
              .parent = opts.parent,
              .x = opts.x,
              .y = opts.y,
              .width = opts.width,
              .height = opts.height,
              .bgColor = opts.bgColor,
              .zIndex = opts.zIndex,
              .fontSize = opts.fontSize,
              .visible = opts.visible,
              .text = opts.text,
              .align = "left",
              .font = opts.font,
              .textcolor = opts.textcolor
          }),
          placeholder_(opts.placeholder),
          placeholderColor_(opts.placeholderColor),
          focusedBgColor_(opts.focusedBgColor),
          hoverBgColor_(opts.hoverBgColor),
          borderColor_(opts.borderColor),
          focusedBorderColor_(opts.focusedBorderColor),
          cursorColor_(opts.cursorColor),
          padding_(std::max(0, opts.padding)),
          maxLength_(opts.maxLength),
          password_(opts.password),
          onTextChanged_(opts.onTextChanged),
          onSubmit_(opts.onSubmit) {
        cursorPosition_ = text.size();
        align = "left";
    }

    TextInput& setText(std::string value) {
        text = std::move(value);
        cursorPosition_ = text.size();
        scrollX_ = 0;
        resetCursorBlink();
        notifyChanged();
        return *this;
    }

    const std::string& getText() const { return text; }

    TextInput& setPlaceholder(std::string value) {
        placeholder_ = std::move(value);
        return *this;
    }

    TextInput& setPlaceholderColor(HexColor c) { placeholderColor_ = c; return *this; }
    TextInput& setFocusedBackgroundColor(HexColor c) { focusedBgColor_ = c; return *this; }
    TextInput& setHoverBackgroundColor(HexColor c) { hoverBgColor_ = c; return *this; }
    TextInput& setBorderColor(HexColor c) { borderColor_ = c; return *this; }
    TextInput& setFocusedBorderColor(HexColor c) { focusedBorderColor_ = c; return *this; }
    TextInput& setCursorColor(HexColor c) { cursorColor_ = c; return *this; }
    TextInput& setPadding(int value) { padding_ = std::max(0, value); return *this; }
    TextInput& setPassword(bool value) { password_ = value; return *this; }

    TextInput& setMaxLength(std::size_t value) {
        maxLength_ = value;
        return *this;
    }

    TextInput& setOnTextChanged(std::function<void(const std::string&)> cb) {
        onTextChanged_ = std::move(cb);
        return *this;
    }

    TextInput& setOnSubmit(std::function<void(const std::string&)> cb) {
        onSubmit_ = std::move(cb);
        return *this;
    }

    TextInput& setFocused(bool value) {
        if (focused_ == value) return *this;
        focused_ = value;
        resetCursorBlink();
        return *this;
    }

    TextInput& setHovered(bool value) { hovered_ = value; return *this; }

    bool isFocused() const { return focused_; }

    TextInput& setFontSize(int v) { TextLabel::setFontSize(v); return *this; }
    TextInput& setFontFile(std::string p) { TextLabel::setFontFile(std::move(p)); return *this; }
    TextInput& setFont(TTF_Font* f) { TextLabel::setFont(f); return *this; }
    TextInput& setTextColor(HexColor c) { TextLabel::setTextColor(c); return *this; }
    TextInput& setTextColor(uint32_t rgb, Uint8 a = 255) {
        TextLabel::setTextColor(rgb, a);
        return *this;
    }

    NYU_WIDGET_CHAIN(TextInput, TextLabel)

    void handleMouseDown(float mouseX) {
        const auto real = get_real_size();
        const int w = real[2];
        const int h = real[3];
        const bool bordered = w >= 2 && h >= 3;
        const int border = bordered ? 1 : 0;
        const int innerX = real[0] + border + padding_;
        const int local = static_cast<int>(mouseX) - innerX + scrollX_;

        std::size_t best = 0;
        int bestDistance = std::abs(local);

        std::size_t pos = 0;
        while (pos < text.size()) {
            pos = nextCharacter(text, pos);
            const int cols = prefixColumns(pos);
            const int distance = std::abs(local - cols);
            if (distance < bestDistance) {
                bestDistance = distance;
                best = pos;
            }
        }

        cursorPosition_ = best;
        resetCursorBlink();
    }

    void draw(Screen& screen) const override {
        if (!visible) return;

        const auto real = get_real_size();
        const int x = real[0];
        const int y = real[1];
        const int w = real[2];
        const int h = real[3];
        if (w <= 0 || h <= 0) return;

        screen.fillRect(x, y, w, h, getDrawBackgroundColor());

        const bool bordered = w >= 2 && h >= 3;
        const int border = bordered ? 1 : 0;
        const int innerX = x + border + padding_;
        const int innerY = y + border;
        const int innerW = std::max(0, w - 2 * border - 2 * padding_);
        const int innerH = std::max(0, h - 2 * border);

        if (bordered) {
            const HexColor bc = focused_ ? focusedBorderColor_ : borderColor_;
            screen.putGlyph(x, y, U'\u250C', bc);
            screen.putGlyph(x + w - 1, y, U'\u2510', bc);
            for (int i = 1; i < w - 1; ++i) {
                screen.putGlyph(x + i, y, U'\u2500', bc);
                screen.putGlyph(x + i, y + h - 1, U'\u2500', bc);
            }
            screen.putGlyph(x, y + h - 1, U'\u2514', bc);
            screen.putGlyph(x + w - 1, y + h - 1, U'\u2518', bc);
            for (int j = 1; j < h - 1; ++j) {
                screen.putGlyph(x, y + j, U'\u2502', bc);
                screen.putGlyph(x + w - 1, y + j, U'\u2502', bc);
            }
        }

        if (innerW <= 0 || innerH <= 0) {
            for (const Widget* child : orderedChildren()) child->draw(screen);
            return;
        }

        const bool showPlaceholder =
            text.empty() && !focused_ && !placeholder_.empty();

        std::string masked;
        const std::string* shown = &text;
        if (showPlaceholder) {
            shown = &placeholder_;
        } else if (password_) {
            masked.assign(countCharacters(text), '*');
            shown = &masked;
        }

        const int fullWidth = textColumns(*shown);
        const int cursorColumn = prefixColumns(cursorPosition_);

        if (showPlaceholder) {
            scrollX_ = 0;
        } else {
            const int maxScroll = std::max(0, fullWidth - innerW);
            scrollX_ = std::clamp(scrollX_, 0, maxScroll);

            if (cursorColumn - scrollX_ >= innerW) scrollX_ = cursorColumn - innerW + 1;
            if (cursorColumn - scrollX_ < 0) scrollX_ = cursorColumn;
            scrollX_ = std::clamp(scrollX_, 0, maxScroll);
        }

        const int textY = innerY + std::max(0, (innerH - 1) / 2);

        {
            Screen::ClipScope clip(screen, Rect{innerX, innerY, innerW, innerH});
            const HexColor textColor = showPlaceholder ? placeholderColor_ : textcolor;
            screen.drawText(innerX - scrollX_, textY, *shown, textColor);

            if (focused_) {
                const Uint64 now = nyuTicksMs();
                if (now - lastCursorBlink_ >= 500) {
                    cursorVisible_ = !cursorVisible_;
                    lastCursorBlink_ = now;
                }

                if (cursorVisible_) {
                    const int cursorX = innerX + cursorColumn - scrollX_;
                    if (cursorX >= innerX && cursorX < innerX + innerW) {
                        screen.putCell(cursorX, textY, U' ', cursorColor_, cursorColor_);
                    }
                }
            }
        }

        for (const Widget* child : orderedChildren()) child->draw(screen);
    }
};

// ---------------------------------------------------------------------------
// Slider
// ---------------------------------------------------------------------------

enum class SliderAxis {
    Horizontal,
    Vertical
};

struct SliderConfig {
    Widget* parent = nullptr;
    Dim x{};
    Dim y{};
    Dim width{};
    Dim height{};
    HexColor bgColor{0, 0, 0, 0};
    int zIndex = 0;
    bool visible = true;

    float minVal = 0.0f;
    float maxVal = 100.0f;
    float initialVal = 0.0f;
    float step = 0.0f;
    SliderAxis axis = SliderAxis::Horizontal;

    int trackHeight = 1;   // cells
    int thumbRadius = 1;   // cells

    HexColor trackColor = fromHexRGB(0x3C3C3C);
    HexColor fillColor = fromHexRGB(0x0078D7);
    HexColor thumbColor = fromHexRGB(0xC8C8C8);
    HexColor thumbHoverColor = fromHexRGB(0xE6E6E6);
    HexColor thumbActiveColor = fromHexRGB(0xFFFFFF);

    std::function<void(float)> onChange;
};

class Slider : public Widget {
private:
    float minVal_;
    float maxVal_;
    float value_;
    float step_;
    SliderAxis axis_;

    int trackHeight_;
    int thumbRadius_;

    HexColor trackColor_;
    HexColor fillColor_;
    HexColor thumbColor_;
    HexColor thumbHoverColor_;
    HexColor thumbActiveColor_;

    bool hovered_ = false;
    bool dragging_ = false;
    float dragOffset_ = 0.0f;

    std::function<void(float)> onChange_;

    struct Geometry {
        float start;
        float end;
        float cross;
    };

    float normalized() const {
        const float range = maxVal_ - minVal_;
        if (range <= 0.0f) return 0.0f;
        return std::clamp((value_ - minVal_) / range, 0.0f, 1.0f);
    }

    int effectiveRadius() const {
        const auto r = get_real_size();
        const int limit = std::max(1, std::min(r[2], r[3]) / 2);
        return std::max(1, std::min(thumbRadius_, limit));
    }

    Geometry geometry() const {
        const auto r = get_real_size();
        const float radius = static_cast<float>(effectiveRadius());

        if (axis_ == SliderAxis::Horizontal) {
            return {
                static_cast<float>(r[0]) + radius,
                static_cast<float>(r[0] + r[2]) - radius,
                static_cast<float>(r[1] + r[3] / 2)
            };
        }

        return {
            static_cast<float>(r[1] + r[3]) - radius,
            static_cast<float>(r[1]) + radius,
            static_cast<float>(r[0] + r[2] / 2)
        };
    }

    struct ThumbRect {
        int x;
        int y;
        int w;
        int h;
    };

    ThumbRect thumbRect() const {
        const auto real = get_real_size();
        const Geometry g = geometry();
        const float along = thumbAxisPosition(g);
        const int radius = effectiveRadius();
        const int side = radius * 2 + 1;

        const int cx = static_cast<int>(std::round(
            axis_ == SliderAxis::Horizontal ? along : g.cross));
        const int cy = static_cast<int>(std::round(
            axis_ == SliderAxis::Horizontal ? g.cross : along));

        int x = cx - radius;
        int y = cy - radius;
        x = real[2] >= side ? std::clamp(x, real[0], real[0] + real[2] - side)
                            : real[0];
        y = real[3] >= side ? std::clamp(y, real[1], real[1] + real[3] - side)
                            : real[1];
        return {x, y, side, side};
    }

    float thumbAxisPosition(const Geometry& g) const {
        return g.start + (g.end - g.start) * normalized();
    }

    float axisCoordinate(float px, float py) const {
        return axis_ == SliderAxis::Horizontal ? px : py;
    }

    bool overThumb(float px, float py) const {
        const ThumbRect t = thumbRect();
        return px >= t.x && px < t.x + t.w &&
               py >= t.y && py < t.y + t.h;
    }

    float snap(float v) const {
        v = std::clamp(v, minVal_, maxVal_);
        if (step_ > 0.0f) {
            v = minVal_ + std::round((v - minVal_) / step_) * step_;
            v = std::clamp(v, minVal_, maxVal_);
        }
        return v;
    }

    void applyValue(float v) {
        v = snap(v);
        if (v == value_) return;
        value_ = v;
        if (onChange_) onChange_(value_);
    }

    void applyFromAxisPosition(float axisPos) {
        const Geometry g = geometry();
        const float length = g.end - g.start;
        float t = 0.0f;
        if (length != 0.0f) {
            t = std::clamp((axisPos - g.start) / length, 0.0f, 1.0f);
        }
        applyValue(minVal_ + t * (maxVal_ - minVal_));
    }

public:
    explicit Slider(const SliderConfig& opts = {})
        : Widget(WidgetConfig{
              .parent = opts.parent,
              .x = opts.x,
              .y = opts.y,
              .width = opts.width,
              .height = opts.height,
              .bgColor = opts.bgColor,
              .zIndex = opts.zIndex,
              .visible = opts.visible
          }),
          minVal_(opts.minVal),
          maxVal_(opts.maxVal),
          value_(opts.initialVal),
          step_(std::max(0.0f, opts.step)),
          axis_(opts.axis),
          trackHeight_(std::max(1, opts.trackHeight)),
          thumbRadius_(std::max(1, opts.thumbRadius)),
          trackColor_(opts.trackColor),
          fillColor_(opts.fillColor),
          thumbColor_(opts.thumbColor),
          thumbHoverColor_(opts.thumbHoverColor),
          thumbActiveColor_(opts.thumbActiveColor),
          onChange_(opts.onChange) {
        if (maxVal_ < minVal_) std::swap(minVal_, maxVal_);
        value_ = snap(value_);
    }

    ~Slider() override = default;

    float getValue() const { return value_; }
    float getMin() const { return minVal_; }
    float getMax() const { return maxVal_; }

    Slider& setValue(float v) { applyValue(v); return *this; }

    Slider& setRange(float minValue, float maxValue) {
        if (maxValue < minValue) std::swap(minValue, maxValue);
        minVal_ = minValue;
        maxVal_ = maxValue;
        applyValue(value_);
        return *this;
    }

    Slider& setStep(float value) {
        step_ = std::max(0.0f, value);
        applyValue(value_);
        return *this;
    }

    Slider& setOnChange(std::function<void(float)> cb) {
        onChange_ = std::move(cb);
        return *this;
    }

    Slider& setAxis(SliderAxis axis) { axis_ = axis; return *this; }

    Slider& setAxis(const std::string& axis) {
        if (axis == "horizontal") axis_ = SliderAxis::Horizontal;
        else if (axis == "vertical") axis_ = SliderAxis::Vertical;
        else std::cerr << "nyuGUI-tui: axis must be horizontal or vertical\n";
        return *this;
    }

    Slider& setTrackHeight(int v) { trackHeight_ = std::max(1, v); return *this; }
    Slider& setThumbRadius(int v) { thumbRadius_ = std::max(1, v); return *this; }
    Slider& setTrackColor(HexColor c) { trackColor_ = c; return *this; }
    Slider& setFillColor(HexColor c) { fillColor_ = c; return *this; }
    Slider& setThumbColor(HexColor c) { thumbColor_ = c; return *this; }
    Slider& setThumbHoverColor(HexColor c) { thumbHoverColor_ = c; return *this; }
    Slider& setThumbActiveColor(HexColor c) { thumbActiveColor_ = c; return *this; }

    NYU_WIDGET_CHAIN(Slider, Widget)

    bool isDragging() const { return dragging_; }

    Slider& setHovered(bool value) { hovered_ = value; return *this; }
    void updateHover(float px, float py) { hovered_ = overThumb(px, py); }

    bool handleMouseDown(float px, float py) {
        if (!visible) return false;

        const Geometry g = geometry();
        const float pos = axisCoordinate(px, py);

        if (overThumb(px, py)) dragOffset_ = thumbAxisPosition(g) - pos;
        else dragOffset_ = 0.0f;

        dragging_ = true;
        applyFromAxisPosition(pos + dragOffset_);
        return true;
    }

    void handleMouseDrag(float px, float py) {
        if (!dragging_) return;
        applyFromAxisPosition(axisCoordinate(px, py) + dragOffset_);
    }

    void handleMouseUp() {
        dragging_ = false;
        dragOffset_ = 0.0f;
    }

    void draw(Screen& screen) const override {
        if (!visible) return;

        const auto real = get_real_size();
        if (real[2] <= 0 || real[3] <= 0) return;

        screen.fillRect(real[0], real[1], real[2], real[3], bgColor);

        const Geometry g = geometry();
        const float along = thumbAxisPosition(g);
        const int th = trackHeight_;

        if (axis_ == SliderAxis::Horizontal) {
            const int trackY = static_cast<int>(std::round(g.cross)) - th / 2;
            screen.fillRect(static_cast<int>(std::round(g.start)), trackY,
                            static_cast<int>(std::round(g.end - g.start)), th,
                            trackColor_);
            screen.fillRect(static_cast<int>(std::round(g.start)), trackY,
                            static_cast<int>(std::round(along - g.start)), th,
                            fillColor_);
        } else {
            const int trackX = static_cast<int>(std::round(g.cross)) - th / 2;
            screen.fillRect(trackX, static_cast<int>(std::round(g.end)), th,
                            static_cast<int>(std::round(g.start - g.end)),
                            trackColor_);
            screen.fillRect(trackX, static_cast<int>(std::round(along)), th,
                            static_cast<int>(std::round(g.start - along)),
                            fillColor_);
        }

        const HexColor& thumb = dragging_ ? thumbActiveColor_
                                : hovered_ ? thumbHoverColor_
                                           : thumbColor_;
        const ThumbRect t = thumbRect();
        screen.fillRect(t.x, t.y, t.w, t.h, thumb);

        for (const Widget* child : orderedChildren()) child->draw(screen);
    }
};

// ---------------------------------------------------------------------------
// ScrollingFrame
// ---------------------------------------------------------------------------

struct ScrollingFrameConfig {
    Widget* parent = nullptr;
    Dim x{};
    Dim y{};
    Dim width{};
    Dim height{};
    HexColor bgColor{};
    int zIndex = 0;
    bool visible = true;

    std::optional<Dim> canvasWidth;
    std::optional<Dim> canvasHeight;

    int scrollSpeed = 2;  // cells per wheel notch
    bool showVerticalScrollbar = true;
    bool showHorizontalScrollbar = false;
    int scrollbarThickness = 1;  // cells

    HexColor scrollbarTrackColor = fromHexRGB(0x141414);
    HexColor scrollbarThumbColor = fromHexRGB(0x505050);
    HexColor scrollbarHoverColor = fromHexRGB(0x787878);
    HexColor scrollbarActiveColor = fromHexRGB(0x0078D7);
};

class ScrollingFrame : public Widget {
private:
    enum class Part { None, VThumb, HThumb };

    std::optional<Dim> canvasWidth_;
    std::optional<Dim> canvasHeight_;

    int scrollSpeed_;
    bool showV_;
    bool showH_;
    int thickness_;

    HexColor trackColor_;
    HexColor thumbColor_;
    HexColor hoverColor_;
    HexColor activeColor_;

    mutable int scrollX_ = 0;
    mutable int scrollY_ = 0;

    Part hoverPart_ = Part::None;
    Part dragPart_ = Part::None;
    int dragGrab_ = 0;

    struct Layout {
        Rect vp;
        int cw = 0;
        int ch = 0;
        int maxX = 0;
        int maxY = 0;
    };

    struct Bars {
        bool v = false;
        bool h = false;
        Rect vTrack{}, vThumb{}, hTrack{}, hThumb{};
    };

    Layout layout() const {
        Layout L{};
        const auto vp = Widget::get_real_size();
        L.vp = {vp[0], vp[1], vp[2], vp[3]};

        L.cw = canvasWidth_
            ? static_cast<int>(L.vp.w * canvasWidth_->scale) + canvasWidth_->offset
            : L.vp.w;
        L.ch = canvasHeight_
            ? static_cast<int>(L.vp.h * canvasHeight_->scale) + canvasHeight_->offset
            : L.vp.h;

        L.cw = std::max(L.cw, 0);
        L.ch = std::max(L.ch, 0);
        L.maxX = std::max(0, L.cw - L.vp.w);
        L.maxY = std::max(0, L.ch - L.vp.h);

        scrollX_ = std::clamp(scrollX_, 0, L.maxX);
        scrollY_ = std::clamp(scrollY_, 0, L.maxY);
        return L;
    }

    Bars bars(const Layout& L) const {
        Bars b;
        const int t = thickness_;

        b.v = showV_ && L.maxY > 0 && t > 0;
        b.h = showH_ && L.maxX > 0 && t > 0;

        if (b.v) {
            const int len = std::max(0, L.vp.h - (b.h ? t : 0));
            b.vTrack = {L.vp.x + L.vp.w - t, L.vp.y, t, len};
            const int minThumb = std::min(3, len);
            const int thumbLen = std::clamp(
                len * L.vp.h / std::max(1, L.ch), std::min(minThumb, len), len);
            const int travel = len - thumbLen;
            const int pos = travel * scrollY_ / std::max(1, L.maxY);
            b.vThumb = {b.vTrack.x, b.vTrack.y + pos, t, thumbLen};
        }

        if (b.h) {
            const int len = std::max(0, L.vp.w - (b.v ? t : 0));
            b.hTrack = {L.vp.x, L.vp.y + L.vp.h - t, len, t};
            const int minThumb = std::min(3, len);
            const int thumbLen = std::clamp(
                len * L.vp.w / std::max(1, L.cw), std::min(minThumb, len), len);
            const int travel = len - thumbLen;
            const int pos = travel * scrollX_ / std::max(1, L.maxX);
            b.hThumb = {b.hTrack.x + pos, b.hTrack.y, thumbLen, t};
        }

        return b;
    }

    void dragTo(const Layout& L, const Bars& b, int px, int py) {
        if (dragPart_ == Part::VThumb && b.v) {
            const int travel = b.vTrack.h - b.vThumb.h;
            if (travel > 0) {
                const int pos = py - b.vTrack.y - dragGrab_;
                scrollY_ = static_cast<int>(std::round(
                    std::clamp(static_cast<float>(pos) / travel, 0.0f, 1.0f) *
                    static_cast<float>(L.maxY)));
            }
        } else if (dragPart_ == Part::HThumb && b.h) {
            const int travel = b.hTrack.w - b.hThumb.w;
            if (travel > 0) {
                const int pos = px - b.hTrack.x - dragGrab_;
                scrollX_ = static_cast<int>(std::round(
                    std::clamp(static_cast<float>(pos) / travel, 0.0f, 1.0f) *
                    static_cast<float>(L.maxX)));
            }
        }
    }

    void drawBar(Screen& screen, const Rect& track, const Rect& thumb,
                 Part part) const {
        screen.fillRect(track.x, track.y, track.w, track.h, trackColor_);
        const HexColor& c = dragPart_ == part ? activeColor_
                          : hoverPart_ == part ? hoverColor_
                                               : thumbColor_;
        screen.fillRect(thumb.x, thumb.y, thumb.w, thumb.h, c);
    }

public:
    explicit ScrollingFrame(const ScrollingFrameConfig& opts = {})
        : Widget(WidgetConfig{
              .parent = opts.parent,
              .x = opts.x,
              .y = opts.y,
              .width = opts.width,
              .height = opts.height,
              .bgColor = opts.bgColor,
              .zIndex = opts.zIndex,
              .visible = opts.visible
          }),
          canvasWidth_(opts.canvasWidth),
          canvasHeight_(opts.canvasHeight),
          scrollSpeed_(std::max(1, opts.scrollSpeed)),
          showV_(opts.showVerticalScrollbar),
          showH_(opts.showHorizontalScrollbar),
          thickness_(std::max(0, opts.scrollbarThickness)),
          trackColor_(opts.scrollbarTrackColor),
          thumbColor_(opts.scrollbarThumbColor),
          hoverColor_(opts.scrollbarHoverColor),
          activeColor_(opts.scrollbarActiveColor) {}

    ~ScrollingFrame() override = default;

    std::array<int, 4> get_real_size() const override {
        const Layout L = layout();
        return {L.vp.x - scrollX_, L.vp.y - scrollY_, L.cw, L.ch};
    }

    std::array<int, 4> viewportRect() const {
        const auto vp = Widget::get_real_size();
        return vp;
    }

    int getScrollX() const { layout(); return scrollX_; }
    int getScrollY() const { layout(); return scrollY_; }

    ScrollingFrame& setScroll(int sx, int sy) {
        scrollX_ = sx;
        scrollY_ = sy;
        layout();
        return *this;
    }

    ScrollingFrame& scrollBy(int dx, int dy) {
        return setScroll(scrollX_ + dx, scrollY_ + dy);
    }

    ScrollingFrame& scrollToTop() { return setScroll(scrollX_, 0); }
    ScrollingFrame& scrollToBottom() {
        return setScroll(scrollX_, std::numeric_limits<int>::max());
    }

    ScrollingFrame& setCanvasWidth(Dim v) { canvasWidth_ = v; return *this; }
    ScrollingFrame& setCanvasHeight(Dim v) { canvasHeight_ = v; return *this; }
    ScrollingFrame& setCanvasSize(Dim w, Dim h) {
        canvasWidth_ = w;
        canvasHeight_ = h;
        return *this;
    }
    ScrollingFrame& setScrollSpeed(int v) { scrollSpeed_ = std::max(1, v); return *this; }
    ScrollingFrame& setShowVerticalScrollbar(bool v) { showV_ = v; return *this; }
    ScrollingFrame& setShowHorizontalScrollbar(bool v) { showH_ = v; return *this; }
    ScrollingFrame& setScrollbarThickness(int v) {
        thickness_ = std::max(0, v);
        return *this;
    }
    ScrollingFrame& setScrollbarTrackColor(HexColor c) { trackColor_ = c; return *this; }
    ScrollingFrame& setScrollbarThumbColor(HexColor c) { thumbColor_ = c; return *this; }
    ScrollingFrame& setScrollbarHoverColor(HexColor c) { hoverColor_ = c; return *this; }
    ScrollingFrame& setScrollbarActiveColor(HexColor c) { activeColor_ = c; return *this; }

    NYU_WIDGET_CHAIN(ScrollingFrame, Widget)

    bool containsPoint(int px, int py) const override {
        if (!visible) return false;
        const auto vp = viewportRect();
        return px >= vp[0] && px < vp[0] + vp[2] &&
               py >= vp[1] && py < vp[1] + vp[3];
    }

    Widget* hitTest(int px, int py) override {
        if (!containsPoint(px, py)) return nullptr;

        const Layout L = layout();
        const Bars b = bars(L);
        if ((b.v && b.vTrack.contains(px, py)) ||
            (b.h && b.hTrack.contains(px, py))) {
            return this;
        }

        const auto& ordered = orderedChildren();
        for (auto it = ordered.rbegin(); it != ordered.rend(); ++it) {
            if (Widget* hit = (*it)->hitTest(px, py)) return hit;
        }
        return this;
    }

    bool isDraggingScrollbar() const { return dragPart_ != Part::None; }
    void clearHover() { hoverPart_ = Part::None; }

    void updateHover(float px, float py) {
        const int x = static_cast<int>(px);
        const int y = static_cast<int>(py);
        const Layout L = layout();
        const Bars b = bars(L);
        if (b.v && b.vThumb.contains(x, y)) hoverPart_ = Part::VThumb;
        else if (b.h && b.hThumb.contains(x, y)) hoverPart_ = Part::HThumb;
        else hoverPart_ = Part::None;
    }

    bool handleMouseDown(float px, float py) {
        if (!visible) return false;

        const int x = static_cast<int>(px);
        const int y = static_cast<int>(py);
        const Layout L = layout();
        const Bars b = bars(L);

        if (b.v && b.vThumb.contains(x, y)) {
            dragPart_ = Part::VThumb;
            dragGrab_ = y - b.vThumb.y;
            return true;
        }
        if (b.v && b.vTrack.contains(x, y)) {
            dragPart_ = Part::VThumb;
            dragGrab_ = b.vThumb.h / 2;
            dragTo(L, b, x, y);
            return true;
        }
        if (b.h && b.hThumb.contains(x, y)) {
            dragPart_ = Part::HThumb;
            dragGrab_ = x - b.hThumb.x;
            return true;
        }
        if (b.h && b.hTrack.contains(x, y)) {
            dragPart_ = Part::HThumb;
            dragGrab_ = b.hThumb.w / 2;
            dragTo(L, b, x, y);
            return true;
        }
        return false;
    }

    void handleMouseDrag(float px, float py) {
        if (dragPart_ == Part::None) return;
        const Layout L = layout();
        const Bars b = bars(L);
        dragTo(L, b, static_cast<int>(px), static_cast<int>(py));
    }

    void handleMouseUp() { dragPart_ = Part::None; }

    bool handleWheel(float dx, float dy, bool shift = false) {
        if (!visible) return false;
        if (shift && dx == 0.0f) {
            dx = -dy;
            dy = 0.0f;
        }

        const Layout L = layout();
        const int oldX = scrollX_;
        const int oldY = scrollY_;

        scrollY_ = std::clamp(
            scrollY_ - static_cast<int>(std::round(dy * scrollSpeed_)), 0, L.maxY);
        scrollX_ = std::clamp(
            scrollX_ + static_cast<int>(std::round(dx * scrollSpeed_)), 0, L.maxX);

        return scrollX_ != oldX || scrollY_ != oldY;
    }

    void draw(Screen& screen) const override {
        if (!visible) return;

        const Layout L = layout();
        const Rect box = L.vp;

        screen.fillRect(box.x, box.y, box.w, box.h, bgColor);

        {
            Screen::ClipScope clip(screen, box);
            for (const Widget* child : orderedChildren()) child->draw(screen);
        }

        const Bars b = bars(L);
        if (b.v) drawBar(screen, b.vTrack, b.vThumb, Part::VThumb);
        if (b.h) drawBar(screen, b.hTrack, b.hThumb, Part::HThumb);
    }
};

// ---------------------------------------------------------------------------
// ImageLabel
// ---------------------------------------------------------------------------

struct ImageData {
    int width = 0;
    int height = 0;
    std::vector<HexColor> pixels;
};

namespace nyu_image_detail {

inline bool isSpaceByte(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

inline bool readToken(const std::vector<unsigned char>& data, std::size_t& pos,
                      std::string& out) {
    out.clear();
    for (;;) {
        while (pos < data.size() && isSpaceByte(data[pos])) ++pos;
        if (pos < data.size() && data[pos] == '#') {
            while (pos < data.size() && data[pos] != '\n') ++pos;
        } else {
            break;
        }
    }
    if (pos >= data.size()) return false;

    while (pos < data.size() && !isSpaceByte(data[pos])) {
        out.push_back(static_cast<char>(data[pos++]));
    }
    return !out.empty();
}

inline std::shared_ptr<ImageData> loadPpm(const std::vector<unsigned char>& data) {
    std::size_t pos = 0;
    std::string magic, sw, sh, smax;
    if (!readToken(data, pos, magic) ||
        (magic != "P2" && magic != "P3" && magic != "P5" && magic != "P6") ||
        !readToken(data, pos, sw) || !readToken(data, pos, sh) ||
        !readToken(data, pos, smax)) {
        return nullptr;
    }

    int width = 0;
    int height = 0;
    int maxval = 0;
    try {
        width = std::stoi(sw);
        height = std::stoi(sh);
        maxval = std::stoi(smax);
    } catch (...) {
        return nullptr;
    }

    if (width <= 0 || height <= 0 || maxval <= 0 || maxval > 65535) return nullptr;
    if (width > 20000 || height > 20000) return nullptr;

    auto image = std::make_shared<ImageData>();
    image->width = width;
    image->height = height;
    image->pixels.resize(static_cast<std::size_t>(width) * height);

    const bool ascii = magic == "P2" || magic == "P3";
    const bool color = magic == "P3" || magic == "P6";

    auto scaleValue = [&](int value) -> Uint8 {
        const int v = std::clamp(value, 0, maxval);
        return static_cast<Uint8>((v * 255 + maxval / 2) / maxval);
    };

    if (ascii) {
        for (std::size_t i = 0; i < image->pixels.size(); ++i) {
            std::string token;
            int r = 0;
            int g = 0;
            int b = 0;
            if (!readToken(data, pos, token)) return nullptr;

            try {
                r = std::stoi(token);
                if (color) {
                    if (!readToken(data, pos, token)) return nullptr;
                    g = std::stoi(token);
                    if (!readToken(data, pos, token)) return nullptr;
                    b = std::stoi(token);
                } else {
                    g = r;
                    b = r;
                }
            } catch (...) {
                return nullptr;
            }

            image->pixels[i] = {scaleValue(r), scaleValue(g), scaleValue(b), 255};
        }
        return image;
    }

    if (pos < data.size() && isSpaceByte(data[pos])) {
        const unsigned char c = data[pos++];
        if (c == '\r' && pos < data.size() && data[pos] == '\n') ++pos;
    } else {
        return nullptr;
    }

    const int channels = color ? 3 : 1;
    const int bytesPerSample = maxval > 255 ? 2 : 1;
    const std::size_t needed =
        static_cast<std::size_t>(width) * height * channels * bytesPerSample;
    if (pos + needed > data.size()) return nullptr;

    auto readSample = [&]() -> int {
        if (bytesPerSample == 1) return data[pos++];
        const int value = (static_cast<int>(data[pos]) << 8) | data[pos + 1];
        pos += 2;
        return value;
    };

    for (std::size_t i = 0; i < image->pixels.size(); ++i) {
        const int r = readSample();
        if (color) {
            const int g = readSample();
            const int b = readSample();
            image->pixels[i] = {scaleValue(r), scaleValue(g), scaleValue(b), 255};
        } else {
            image->pixels[i] = {
                scaleValue(r), scaleValue(r), scaleValue(r), 255
            };
        }
    }

    return image;
}

inline std::uint16_t le16(const std::vector<unsigned char>& data, std::size_t pos) {
    if (pos + 2 > data.size()) return 0;
    return static_cast<std::uint16_t>(
        data[pos] | (static_cast<std::uint16_t>(data[pos + 1]) << 8));
}

inline std::uint32_t le32(const std::vector<unsigned char>& data, std::size_t pos) {
    if (pos + 4 > data.size()) return 0;
    return static_cast<std::uint32_t>(data[pos]) |
           (static_cast<std::uint32_t>(data[pos + 1]) << 8) |
           (static_cast<std::uint32_t>(data[pos + 2]) << 16) |
           (static_cast<std::uint32_t>(data[pos + 3]) << 24);
}

inline std::shared_ptr<ImageData> loadBmp(const std::vector<unsigned char>& data) {
    if (data.size() < 54 || data[0] != 'B' || data[1] != 'M') return nullptr;

    const std::uint32_t offset = le32(data, 10);
    const std::uint32_t dibSize = le32(data, 14);
    if (dibSize < 40) return nullptr;

    const std::int32_t width = static_cast<std::int32_t>(le32(data, 18));
    const std::int32_t signedHeight = static_cast<std::int32_t>(le32(data, 22));
    const std::uint16_t planes = le16(data, 26);
    const std::uint16_t bpp = le16(data, 28);
    const std::uint32_t compression = le32(data, 30);

    if (planes != 1 || width <= 0 || signedHeight == 0) return nullptr;
    if (compression != 0 || (bpp != 24 && bpp != 32)) return nullptr;

    const bool topDown = signedHeight < 0;
    const int height = std::abs(signedHeight);
    if (width > 20000 || height > 20000) return nullptr;

    const int bytesPerPixel = bpp / 8;
    const std::size_t stride =
        (static_cast<std::size_t>(width) * bytesPerPixel + 3) & ~std::size_t(3);

    if (offset >= data.size()) return nullptr;
    if (offset + stride * static_cast<std::size_t>(height) > data.size()) return nullptr;

    auto image = std::make_shared<ImageData>();
    image->width = width;
    image->height = height;
    image->pixels.resize(static_cast<std::size_t>(width) * height);

    for (int y = 0; y < height; ++y) {
        const int sourceY = topDown ? y : height - 1 - y;
        const std::size_t row = offset + static_cast<std::size_t>(sourceY) * stride;
        for (int x = 0; x < width; ++x) {
            const std::size_t p = row + static_cast<std::size_t>(x) * bytesPerPixel;
            image->pixels[static_cast<std::size_t>(y) * width + x] = {
                data[p + 2], data[p + 1], data[p], 255
            };
        }
    }

    return image;
}

inline std::shared_ptr<ImageData> loadFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return nullptr;

    std::vector<unsigned char> data(
        (std::istreambuf_iterator<char>(file)),
        std::istreambuf_iterator<char>()
    );
    if (data.size() < 2) return nullptr;

    if (data[0] == 'P' && data[1] >= '1' && data[1] <= '6') {
        return loadPpm(data);
    }
    if (data[0] == 'B' && data[1] == 'M') {
        return loadBmp(data);
    }
    return nullptr;
}

}  // namespace nyu_image_detail

class ImageCache {
    static std::map<std::string, std::weak_ptr<ImageData>>& entries() {
        static std::map<std::string, std::weak_ptr<ImageData>> value;
        return value;
    }

public:
    static std::shared_ptr<ImageData> get(const std::string& path) {
        if (path.empty()) return nullptr;

        auto& map = entries();
        auto it = map.find(path);
        if (it != map.end()) {
            if (auto existing = it->second.lock()) return existing;
            map.erase(it);
        }

        auto image = nyu_image_detail::loadFile(path);
        if (!image) return nullptr;

        for (auto e = map.begin(); e != map.end();) {
            if (e->second.expired()) e = map.erase(e);
            else ++e;
        }

        map[path] = image;
        return image;
    }
};

enum class ScaleMode {
    Fit,
    Stretch,
    Crop
};

struct ImageLabelConfig {
    Widget* parent = nullptr;
    Dim x{};
    Dim y{};
    Dim width{};
    Dim height{};
    HexColor bgColor{};
    int zIndex = 0;
    bool visible = true;
    std::string image;
    ScaleMode scaleMode = ScaleMode::Fit;
};

class ImageLabel : public Widget {
private:
    mutable std::shared_ptr<ImageData> image_;
    mutable bool loadFailed_ = false;
    std::string imagePath_;

    bool loadImage() const {
        if (image_) return true;
        if (loadFailed_ || imagePath_.empty()) return false;

        image_ = ImageCache::get(imagePath_);
        if (!image_) loadFailed_ = true;
        return image_ != nullptr;
    }

public:
    ScaleMode scaleMode = ScaleMode::Fit;

    explicit ImageLabel(const ImageLabelConfig& opts = {})
        : Widget(WidgetConfig{
              .parent = opts.parent,
              .x = opts.x,
              .y = opts.y,
              .width = opts.width,
              .height = opts.height,
              .bgColor = opts.bgColor,
              .zIndex = opts.zIndex,
              .visible = opts.visible
          }),
          imagePath_(opts.image),
          scaleMode(opts.scaleMode) {}

    ~ImageLabel() override = default;

    ImageLabel& setImage(std::string path) {
        image_.reset();
        loadFailed_ = false;
        imagePath_ = std::move(path);
        return *this;
    }

    ImageLabel& setScaleMode(ScaleMode mode) {
        scaleMode = mode;
        return *this;
    }

    ImageLabel& setScaleMode(const std::string& mode) {
        if (mode == "fit") scaleMode = ScaleMode::Fit;
        else if (mode == "stretch") scaleMode = ScaleMode::Stretch;
        else if (mode == "crop") scaleMode = ScaleMode::Crop;
        else std::cerr << "nyuGUI-tui: scale mode must be fit, stretch, or crop\n";
        return *this;
    }

    NYU_WIDGET_CHAIN(ImageLabel, Widget)

    void draw(Screen& screen) const override {
        if (!visible) return;

        const auto real = get_real_size();
        const int x = real[0];
        const int y = real[1];
        const int w = real[2];
        const int h = real[3];
        if (w <= 0 || h <= 0) return;

        screen.fillRect(x, y, w, h, bgColor);

        if (!loadImage()) {
            const std::string label = imagePath_.empty() ? "[image]" : "[image]";
            const int tx = x + std::max(0, (w - textColumns(label)) / 2);
            const int ty = y + std::max(0, (h - 1) / 2);
            screen.drawText(tx, ty, label, fromHexRGB(0x777777));
            for (const Widget* child : orderedChildren()) child->draw(screen);
            return;
        }

        const int pixelHeight = h * 2;
        const int imageW = image_->width;
        const int imageH = image_->height;
        if (imageW <= 0 || imageH <= 0) return;

        double srcX = 0.0;
        double srcY = 0.0;
        double srcW = imageW;
        double srcH = imageH;

        int drawW = w;
        int drawH = pixelHeight;
        int offsetX = 0;
        int offsetY = 0;

        if (scaleMode == ScaleMode::Fit) {
            const double scale = std::min(
                static_cast<double>(w) / imageW,
                static_cast<double>(pixelHeight) / imageH
            );
            drawW = std::max(1, static_cast<int>(std::round(imageW * scale)));
            drawH = std::max(1, static_cast<int>(std::round(imageH * scale)));
            offsetX = (w - drawW) / 2;
            offsetY = (pixelHeight - drawH) / 2;
        } else if (scaleMode == ScaleMode::Crop) {
            const double targetAspect =
                static_cast<double>(w) / std::max(1, pixelHeight);
            const double imageAspect =
                static_cast<double>(imageW) / std::max(1, imageH);

            if (imageAspect > targetAspect) {
                srcW = imageH * targetAspect;
                srcX = (imageW - srcW) / 2.0;
            } else {
                srcH = imageW / targetAspect;
                srcY = (imageH - srcH) / 2.0;
            }
        }

        auto sample = [&](int tx, int ty) -> HexColor {
            const double u = (static_cast<double>(tx) + 0.5) / std::max(1, drawW);
            const double v = (static_cast<double>(ty) + 0.5) / std::max(1, drawH);
            const int sx = std::clamp(
                static_cast<int>(srcX + u * srcW), 0, imageW - 1);
            const int sy = std::clamp(
                static_cast<int>(srcY + v * srcH), 0, imageH - 1);
            return image_->pixels[static_cast<std::size_t>(sy) * imageW + sx];
        };

        for (int cy = 0; cy < h; ++cy) {
            for (int cx = 0; cx < w; ++cx) {
                const int tx = cx - offsetX;
                const int topY = 2 * cy - offsetY;
                const int bottomY = topY + 1;

                const bool topInside = tx >= 0 && tx < drawW &&
                                       topY >= 0 && topY < drawH;
                const bool bottomInside = tx >= 0 && tx < drawW &&
                                          bottomY >= 0 && bottomY < drawH;
                if (!topInside && !bottomInside) continue;

                const HexColor top = topInside ? sample(tx, topY) : bgColor;
                const HexColor bottom = bottomInside ? sample(tx, bottomY) : bgColor;
                screen.putCell(x + cx, y + cy, U'\u2580', top, bottom);
            }
        }

        for (const Widget* child : orderedChildren()) child->draw(screen);
    }
};

// ---------------------------------------------------------------------------
// Root
// ---------------------------------------------------------------------------

struct RootConfig {
    std::string title = "My nyuGUI App";
    int width = 80;   // used when stdout is not a TTY
    int height = 24;
    bool resizable = true;
    HexColor bgColor = fromHexRGB(0x000000);
};

class Root : public Widget {
private:
    Terminal terminal_;
    Screen screen_;

    bool initialized_ = false;
    bool running_ = false;
    bool exitRequested_ = false;

    TextInput* focusedInput_ = nullptr;
    TextInput* hoveredInput_ = nullptr;
    TextButton* hoveredButton_ = nullptr;
    TextButton* pressedButton_ = nullptr;
    Slider* hoveredSlider_ = nullptr;
    Slider* draggedSlider_ = nullptr;
    ScrollingFrame* hoveredFrame_ = nullptr;
    ScrollingFrame* draggedFrame_ = nullptr;

    std::function<void()> onBeforeRender_;
    std::function<void()> onAfterRender_;
    std::function<void()> onUpdate_;
    std::function<void()> onClose_;

    std::function<void(int, int)> onResize_;
    std::function<void(float, float)> onMouseMove_;
    std::function<void(const KeyEvent&)> onKeyPress_;

    std::string inputBuffer_;
    Uint64 lastInputMs_ = 0;

    template <typename T>
    static T* findAncestor(Widget* widget) {
        while (widget) {
            if (auto* found = dynamic_cast<T*>(widget)) return found;
            widget = widget->parent;
        }
        return nullptr;
    }

    TextInput* findInput(Widget* widget) const {
        while (widget) {
            if (auto* input = dynamic_cast<TextInput*>(widget)) return input;
            widget = widget->parent;
        }
        return nullptr;
    }

    TextButton* findButton(Widget* widget) const {
        while (widget) {
            if (auto* button = dynamic_cast<TextButton*>(widget)) return button;
            widget = widget->parent;
        }
        return nullptr;
    }

    void setFocus(TextInput* input) {
        if (focusedInput_ == input) return;
        if (focusedInput_) focusedInput_->setFocused(false);
        focusedInput_ = input;
        if (focusedInput_) focusedInput_->setFocused(true);
    }

    static void collectInputs(Widget* widget, std::vector<TextInput*>& out) {
        if (!widget || !widget->visible) return;
        if (auto* input = dynamic_cast<TextInput*>(widget)) out.push_back(input);
        for (Widget* child : widget->orderedChildren()) collectInputs(child, out);
    }

    void cycleFocus(bool reverse) {
        std::vector<TextInput*> inputs;
        collectInputs(this, inputs);
        if (inputs.empty()) return;

        auto it = std::find(inputs.begin(), inputs.end(), focusedInput_);
        int index = it == inputs.end()
            ? (reverse ? static_cast<int>(inputs.size()) - 1 : 0)
            : static_cast<int>(it - inputs.begin());

        if (reverse) {
            index = (index - 1 + static_cast<int>(inputs.size())) %
                    static_cast<int>(inputs.size());
        } else {
            index = (index + 1) % static_cast<int>(inputs.size());
        }

        setFocus(inputs[static_cast<std::size_t>(index)]);
    }

    void dispatchKey(const KeyEvent& event);
    void dispatchPaste(const std::string& text);
    void dispatchMouse(const MouseEvent& event);
    void handleMouseMove(const MouseEvent& event);
    void handleMouseDown(const MouseEvent& event);
    void handleMouseUp(const MouseEvent& event);
    void handleMouseWheel(const MouseEvent& event);

    void pollInput(int timeoutMs);
    void processInput();
    bool parseEscape(std::size_t pos, std::size_t& consumed, bool allowWait);
    void emitKey(KeyEvent event);
    void emitCsi(std::string_view params, char final, bool allowWait,
                 std::size_t pos);
    void emitMouse(int buttonCode, int x, int y, bool release);
    void updateTerminalSize();

    void cleanupInteraction() {
        setFocus(nullptr);

        if (hoveredInput_) {
            hoveredInput_->setHovered(false);
            hoveredInput_ = nullptr;
        }
        if (hoveredButton_) {
            hoveredButton_->setHovered(false);
            hoveredButton_ = nullptr;
        }
        if (pressedButton_) {
            pressedButton_->setPressed(false);
            pressedButton_ = nullptr;
        }
        if (draggedSlider_) {
            draggedSlider_->handleMouseUp();
            draggedSlider_ = nullptr;
        }
        if (draggedFrame_) {
            draggedFrame_->handleMouseUp();
            draggedFrame_ = nullptr;
        }
        if (hoveredSlider_) {
            hoveredSlider_->setHovered(false);
            hoveredSlider_ = nullptr;
        }
        if (hoveredFrame_) {
            hoveredFrame_->clearHover();
            hoveredFrame_ = nullptr;
        }
    }

public:
    std::string title;
    int width;
    int height;
    bool resizable;

    explicit Root(const RootConfig& opts = {})
        : Widget(WidgetConfig{.bgColor = opts.bgColor}),
          title(opts.title),
          width(opts.width),
          height(opts.height),
          resizable(opts.resizable) {
        if (!terminal_.start(title)) {
            std::cerr << "nyuGUI-tui: a TTY is required (stdin and stdout)\n";
            return;
        }

        const auto size = terminal_.size();
        width = size.first;
        height = size.second;
        screen_.resize(width, height);
        initialized_ = true;
    }

    Root(const Root&) = delete;
    Root& operator=(const Root&) = delete;
    Root(Root&&) = delete;
    Root& operator=(Root&&) = delete;

    ~Root() override {
        terminal_.stop();
    }

    Root& setOnBeforeRender(std::function<void()> callback) {
        onBeforeRender_ = std::move(callback);
        return *this;
    }

    Root& setOnAfterRender(std::function<void()> callback) {
        onAfterRender_ = std::move(callback);
        return *this;
    }

    Root& setOnUpdate(std::function<void()> callback) {
        onUpdate_ = std::move(callback);
        return *this;
    }

    Root& setOnClose(std::function<void()> callback) {
        onClose_ = std::move(callback);
        return *this;
    }

    Root& setOnResize(std::function<void(int, int)> callback) {
        onResize_ = std::move(callback);
        return *this;
    }

    Root& setOnMouseMove(std::function<void(float, float)> callback) {
        onMouseMove_ = std::move(callback);
        return *this;
    }

    Root& setOnKeyPress(std::function<void(const KeyEvent&)> callback) {
        onKeyPress_ = std::move(callback);
        return *this;
    }

    std::array<int, 4> get_real_size() const override {
        return {0, 0, width, height};
    }

    Root& setTitle(std::string value) {
        title = std::move(value);
        terminal_.setTitle(title);
        return *this;
    }

    Root& setSize(int newWidth, int newHeight) {
        if (newWidth <= 0 || newHeight <= 0) {
            std::cerr << "nyuGUI-tui: terminal dimensions must be positive\n";
            return *this;
        }
        width = newWidth;
        height = newHeight;
        if (!initialized_) screen_.resize(width, height);
        return *this;
    }

    Root& setResizable(bool enabled) {
        resizable = enabled;
        return *this;
    }

    Root& setBackgroundColor(HexColor color) {
        Widget::setBackgroundColor(color);
        return *this;
    }

    Root& setBackgroundColor(uint32_t rgb, Uint8 alpha = 255) {
        Widget::setBackgroundColor(rgb, alpha);
        return *this;
    }

    Root& setVisible(bool value) {
        Widget::setVisible(value);
        return *this;
    }

    void stop() { exitRequested_ = true; }

    void run() {
        if (!initialized_) {
            std::cerr << "nyuGUI-tui: cannot run because the terminal was not initialized\n";
            return;
        }

        running_ = true;
        exitRequested_ = false;
        updateTerminalSize();

        while (running_ && !exitRequested_) {
            pollInput(16);
            if (exitRequested_) break;

            if (onUpdate_) onUpdate_();
            if (exitRequested_) break;

            updateTerminalSize();
            screen_.resize(width, height);
            screen_.clear(bgColor);

            if (onBeforeRender_) onBeforeRender_();
            draw(screen_);
            if (onAfterRender_) onAfterRender_();

            screen_.flush();
        }

        running_ = false;
        cleanupInteraction();
        if (onClose_) onClose_();
    }
};

// ---------------------------------------------------------------------------
// Root event handling
// ---------------------------------------------------------------------------

inline void Root::updateTerminalSize() {
    const auto size = terminal_.size();
    if (size.first == width && size.second == height) return;

    width = size.first;
    height = size.second;
    screen_.resize(width, height);
    if (onResize_) onResize_(width, height);
}

inline void Root::dispatchKey(const KeyEvent& event) {
    if (onKeyPress_) onKeyPress_(event);

    if (event.ctrl && event.key == KeyCode::Char &&
        (event.codepoint == U'c' || event.codepoint == U'q')) {
        exitRequested_ = true;
        return;
    }

    if (event.key == KeyCode::Tab) {
        cycleFocus(event.shift);
        return;
    }

    if (event.key == KeyCode::Escape) {
        setFocus(nullptr);
        return;
    }

    if (focusedInput_ && focusedInput_->handleKey(event)) return;

    if (hoveredFrame_) {
        if (event.key == KeyCode::PageUp) hoveredFrame_->handleWheel(0.0f, -5.0f);
        else if (event.key == KeyCode::PageDown) hoveredFrame_->handleWheel(0.0f, 5.0f);
        else if (event.key == KeyCode::Up) hoveredFrame_->handleWheel(0.0f, 1.0f);
        else if (event.key == KeyCode::Down) hoveredFrame_->handleWheel(0.0f, -1.0f);
    }
}

inline void Root::dispatchPaste(const std::string& text) {
    if (focusedInput_) focusedInput_->insertText(text);
}

inline void Root::dispatchMouse(const MouseEvent& event) {
    switch (event.action) {
        case MouseAction::Move:
            handleMouseMove(event);
            break;
        case MouseAction::Press:
            if (event.button == MouseButton::Left) handleMouseDown(event);
            break;
        case MouseAction::Release:
            if (event.button == MouseButton::Left) handleMouseUp(event);
            break;
        case MouseAction::Wheel:
            handleMouseWheel(event);
            break;
    }
}

inline void Root::handleMouseMove(const MouseEvent& event) {
    const float mx = static_cast<float>(event.x);
    const float my = static_cast<float>(event.y);

    if (onMouseMove_) onMouseMove_(mx, my);

    Widget* hit = hitTest(event.x, event.y);
    TextButton* button = findButton(hit);
    TextInput* input = findInput(hit);

    if (hoveredInput_ != input) {
        if (hoveredInput_) hoveredInput_->setHovered(false);
        hoveredInput_ = input;
        if (hoveredInput_) hoveredInput_->setHovered(true);
    }

    if (hoveredButton_ != button) {
        if (hoveredButton_) hoveredButton_->setHovered(false);
        hoveredButton_ = button;
        if (hoveredButton_) hoveredButton_->setHovered(true);
    }

    if (draggedSlider_) draggedSlider_->handleMouseDrag(mx, my);
    if (draggedFrame_) draggedFrame_->handleMouseDrag(mx, my);

    Slider* slider = findAncestor<Slider>(hit);
    if (hoveredSlider_ && hoveredSlider_ != slider) {
        hoveredSlider_->setHovered(false);
    }
    hoveredSlider_ = slider;
    if (hoveredSlider_) hoveredSlider_->updateHover(mx, my);

    ScrollingFrame* frame = findAncestor<ScrollingFrame>(hit);
    if (hoveredFrame_ && hoveredFrame_ != frame) {
        hoveredFrame_->clearHover();
    }
    hoveredFrame_ = frame;
    if (hoveredFrame_) hoveredFrame_->updateHover(mx, my);
}

inline void Root::handleMouseDown(const MouseEvent& event) {
    Widget* hit = hitTest(event.x, event.y);

    TextInput* clickedInput = findInput(hit);
    setFocus(clickedInput);
    if (clickedInput) clickedInput->handleMouseDown(static_cast<float>(event.x));

    pressedButton_ = findButton(hit);
    if (pressedButton_) pressedButton_->setPressed(true);

    if (Slider* slider = findAncestor<Slider>(hit)) {
        if (slider->handleMouseDown(
                static_cast<float>(event.x), static_cast<float>(event.y))) {
            draggedSlider_ = slider;
        }
    }

    if (ScrollingFrame* frame = findAncestor<ScrollingFrame>(hit)) {
        if (frame->handleMouseDown(
                static_cast<float>(event.x), static_cast<float>(event.y))) {
            draggedFrame_ = frame;
        }
    }
}

inline void Root::handleMouseUp(const MouseEvent& event) {
    Widget* hit = hitTest(event.x, event.y);
    TextButton* releasedButton = findButton(hit);

    if (pressedButton_) {
        TextButton* originallyPressed = pressedButton_;
        pressedButton_ = nullptr;
        originallyPressed->setPressed(false);

        if (originallyPressed == releasedButton) originallyPressed->click();
    }

    if (draggedSlider_) {
        draggedSlider_->handleMouseUp();
        draggedSlider_ = nullptr;
    }

    if (draggedFrame_) {
        draggedFrame_->handleMouseUp();
        draggedFrame_ = nullptr;
    }
}

inline void Root::handleMouseWheel(const MouseEvent& event) {
    float dx = 0.0f;
    float dy = 0.0f;

    switch (event.button) {
        case MouseButton::WheelUp: dy = 1.0f; break;
        case MouseButton::WheelDown: dy = -1.0f; break;
        case MouseButton::WheelLeft: dx = -1.0f; break;
        case MouseButton::WheelRight: dx = 1.0f; break;
        default: return;
    }

    Widget* hit = hitTest(event.x, event.y);
    const bool shift = event.shift;
    for (Widget* w = hit; w; w = w->parent) {
        if (auto* frame = dynamic_cast<ScrollingFrame*>(w)) {
            if (frame->handleWheel(dx, dy, shift)) break;
        }
    }
}

inline void Root::pollInput(int timeoutMs) {
    pollfd pfd{};
    pfd.fd = STDIN_FILENO;
    pfd.events = POLLIN;

    int ready = 0;
    do {
        ready = poll(&pfd, 1, timeoutMs);
    } while (ready < 0 && errno == EINTR);

    if (ready > 0 && (pfd.revents & (POLLIN | POLLHUP))) {
        char buffer[4096];
        ssize_t n = 0;
        do {
            n = read(STDIN_FILENO, buffer, sizeof(buffer));
        } while (n < 0 && errno == EINTR);

        if (n > 0) {
            inputBuffer_.append(buffer, static_cast<std::size_t>(n));
            lastInputMs_ = nyuTicksMs();
            if (inputBuffer_.size() > 1024 * 1024) {
                inputBuffer_.erase(0, inputBuffer_.size() - 1024 * 1024);
            }
        } else if (n == 0 && (pfd.revents & POLLHUP)) {
            exitRequested_ = true;
        }
    }

    processInput();
}

inline void Root::processInput() {
    std::size_t pos = 0;

    while (pos < inputBuffer_.size()) {
        const unsigned char c = static_cast<unsigned char>(inputBuffer_[pos]);

        if (c == 0x1B) {
            std::size_t consumed = 0;
            if (!parseEscape(pos, consumed, true)) break;
            pos += consumed;
            continue;
        }

        if (c < 0x20 || c == 0x7F) {
            KeyEvent event;

            if (c == 0x09) {
                event.key = KeyCode::Tab;
            } else if (c == 0x0A || c == 0x0D) {
                event.key = KeyCode::Enter;
            } else if (c == 0x08 || c == 0x7F) {
                event.key = KeyCode::Backspace;
            } else if (c >= 0x01 && c <= 0x1A) {
                event.key = KeyCode::Char;
                event.ctrl = true;
                event.codepoint = static_cast<char32_t>(U'a' + (c - 1));
            } else {
                event.key = KeyCode::Unknown;
            }

            ++pos;
            emitKey(std::move(event));
            continue;
        }

        if (c < 0x80) {
            KeyEvent event;
            event.key = KeyCode::Char;
            event.codepoint = static_cast<char32_t>(c);
            event.text.assign(1, static_cast<char>(c));
            ++pos;
            emitKey(std::move(event));
            continue;
        }

        const RuneInfo rune = decodeUtf8(inputBuffer_, pos);
        if (rune.len == 0) break;

        KeyEvent event;
        event.key = KeyCode::Char;
        event.codepoint = rune.valid ? rune.cp : U'\uFFFD';
        event.text = inputBuffer_.substr(pos, rune.len);
        if (!rune.valid) event.text = encodeUtf8(U'\uFFFD');
        pos += rune.len;
        emitKey(std::move(event));
    }

    if (pos > 0) inputBuffer_.erase(0, pos);
}

inline void Root::emitKey(KeyEvent event) {
    dispatchKey(event);
}

inline bool Root::parseEscape(std::size_t pos, std::size_t& consumed,
                              bool allowWait) {
    consumed = 0;
    const std::size_t size = inputBuffer_.size();
    const bool timedOut = nyuTicksMs() - lastInputMs_ >= 35;

    if (pos + 1 >= size) {
        if (allowWait && !timedOut) return false;
        KeyEvent event;
        event.key = KeyCode::Escape;
        consumed = 1;
        emitKey(std::move(event));
        return true;
    }

    const unsigned char next = static_cast<unsigned char>(inputBuffer_[pos + 1]);

    if (next == '[') {
        if (pos + 2 >= size) {
            if (allowWait && !timedOut) return false;
            consumed = 1;
            KeyEvent event;
            event.key = KeyCode::Escape;
            emitKey(std::move(event));
            return true;
        }

        const unsigned char kind = static_cast<unsigned char>(inputBuffer_[pos + 2]);

        if (kind == '<') {
            const std::size_t end = inputBuffer_.find_first_of("Mm", pos + 3);
            if (end == std::string::npos) {
                if (!timedOut) return false;
                consumed = size - pos;
                return true;
            }

            const std::string params = inputBuffer_.substr(pos + 3, end - (pos + 3));
            int button = 0;
            int x = 0;
            int y = 0;
            if (std::sscanf(params.c_str(), "%d;%d;%d", &button, &x, &y) == 3) {
                emitMouse(button, std::max(0, x - 1), std::max(0, y - 1),
                          inputBuffer_[end] == 'm');
            }

            consumed = end - pos + 1;
            return true;
        }

        if (kind == 'M') {
            if (pos + 5 >= size) {
                if (!timedOut) return false;
                consumed = size - pos;
                return true;
            }

            const int button = static_cast<unsigned char>(inputBuffer_[pos + 3]) - 32;
            const int x = static_cast<unsigned char>(inputBuffer_[pos + 4]) - 32;
            const int y = static_cast<unsigned char>(inputBuffer_[pos + 5]) - 32;
            const bool legacyRelease = (button & 0x03) == 3;
            const int normalized = legacyRelease ? (button & ~0x03) : button;
            emitMouse(normalized, std::max(0, x - 1), std::max(0, y - 1),
                      legacyRelease);
            consumed = 6;
            return true;
        }

        std::size_t end = pos + 2;
        while (end < size) {
            const unsigned char value = static_cast<unsigned char>(inputBuffer_[end]);
            if (value >= 0x40 && value <= 0x7E) break;
            ++end;
        }

        if (end >= size) {
            if (!timedOut) return false;
            consumed = size - pos;
            return true;
        }

        const char final = inputBuffer_[end];
        const std::string params = inputBuffer_.substr(pos + 2, end - (pos + 2));

        if (final == '~' && params == "200") {
            const std::size_t endPaste = inputBuffer_.find("\x1b[201~", end + 1);
            if (endPaste == std::string::npos) return false;
            const std::string pasted =
                inputBuffer_.substr(end + 1, endPaste - (end + 1));
            dispatchPaste(pasted);
            consumed = endPaste + 6 - pos;
            return true;
        }

        emitCsi(params, final, allowWait, pos);
        consumed = end - pos + 1;
        return true;
    }

    if (next == 'O') {
        if (pos + 2 >= size) {
            if (allowWait && !timedOut) return false;
            consumed = 1;
            KeyEvent event;
            event.key = KeyCode::Escape;
            emitKey(std::move(event));
            return true;
        }

        const char final = inputBuffer_[pos + 2];
        KeyEvent event;
        switch (final) {
            case 'A': event.key = KeyCode::Up; break;
            case 'B': event.key = KeyCode::Down; break;
            case 'C': event.key = KeyCode::Right; break;
            case 'D': event.key = KeyCode::Left; break;
            case 'H': event.key = KeyCode::Home; break;
            case 'F': event.key = KeyCode::End; break;
            case 'P': event.key = KeyCode::F1; break;
            case 'Q': event.key = KeyCode::F2; break;
            case 'R': event.key = KeyCode::F3; break;
            case 'S': event.key = KeyCode::F4; break;
            default: event.key = KeyCode::Unknown; break;
        }
        consumed = 3;
        emitKey(std::move(event));
        return true;
    }

    if (next == ']') {
        std::size_t end = pos + 2;
        while (end < size) {
            if (inputBuffer_[end] == '\a') {
                consumed = end - pos + 1;
                return true;
            }
            if (inputBuffer_[end] == 0x1B &&
                end + 1 < size && inputBuffer_[end + 1] == '\\') {
                consumed = end - pos + 2;
                return true;
            }
            ++end;
        }
        if (!timedOut) return false;
        consumed = size - pos;
        return true;
    }

    if (next == 0x1B) {
        KeyEvent event;
        event.key = KeyCode::Escape;
        consumed = 1;
        emitKey(std::move(event));
        return true;
    }

    const RuneInfo rune = decodeUtf8(inputBuffer_, pos + 1);
    if (rune.len == 0) {
        if (allowWait && !timedOut) return false;
        consumed = 1;
        KeyEvent event;
        event.key = KeyCode::Escape;
        emitKey(std::move(event));
        return true;
    }

    KeyEvent event;
    event.key = KeyCode::Char;
    event.codepoint = rune.valid ? rune.cp : U'\uFFFD';
    event.text = inputBuffer_.substr(pos + 1, rune.len);
    event.alt = true;
    consumed = 1 + rune.len;
    emitKey(std::move(event));
    return true;
}

inline void Root::emitCsi(std::string_view params, char final, bool allowWait,
                          std::size_t pos) {
    (void)allowWait;
    (void)pos;

    std::vector<int> values;
    std::size_t start = 0;
    while (start <= params.size()) {
        const std::size_t end = params.find(';', start);
        const std::string_view part = params.substr(
            start, end == std::string_view::npos ? params.size() - start
                                                 : end - start);
        if (!part.empty()) {
            try {
                values.push_back(std::stoi(std::string(part)));
            } catch (...) {
                values.push_back(0);
            }
        } else {
            values.push_back(0);
        }
        if (end == std::string_view::npos) break;
        start = end + 1;
    }

    int modifier = 0;
    if (values.size() >= 2) modifier = values[1];

    KeyEvent event;
    const int modBits = std::max(0, modifier - 1);
    event.shift = (modBits & 1) != 0;
    event.alt = (modBits & 2) != 0;
    event.ctrl = (modBits & 4) != 0;

    switch (final) {
        case 'A': event.key = KeyCode::Up; break;
        case 'B': event.key = KeyCode::Down; break;
        case 'C': event.key = KeyCode::Right; break;
        case 'D': event.key = KeyCode::Left; break;
        case 'H': event.key = KeyCode::Home; break;
        case 'F': event.key = KeyCode::End; break;
        case 'Z': event.key = KeyCode::Tab; event.shift = true; break;
        case '~': {
            const int code = values.empty() ? 0 : values[0];
            switch (code) {
                case 1: case 7: event.key = KeyCode::Home; break;
                case 2: event.key = KeyCode::Insert; break;
                case 3: event.key = KeyCode::Delete; break;
                case 4: case 8: event.key = KeyCode::End; break;
                case 5: event.key = KeyCode::PageUp; break;
                case 6: event.key = KeyCode::PageDown; break;
                case 11: event.key = KeyCode::F1; break;
                case 12: event.key = KeyCode::F2; break;
                case 13: event.key = KeyCode::F3; break;
                case 14: event.key = KeyCode::F4; break;
                case 15: event.key = KeyCode::F5; break;
                case 17: event.key = KeyCode::F6; break;
                case 18: event.key = KeyCode::F7; break;
                case 19: event.key = KeyCode::F8; break;
                case 20: event.key = KeyCode::F9; break;
                case 21: event.key = KeyCode::F10; break;
                case 23: event.key = KeyCode::F11; break;
                case 24: event.key = KeyCode::F12; break;
                default: event.key = KeyCode::Unknown; break;
            }
            break;
        }
        default:
            event.key = KeyCode::Unknown;
            break;
    }

    if (event.key != KeyCode::Unknown) emitKey(std::move(event));
}

inline void Root::emitMouse(int buttonCode, int x, int y, bool release) {
    MouseEvent event;
    event.x = x;
    event.y = y;
    event.ctrl = (buttonCode & 16) != 0;
    event.alt = (buttonCode & 8) != 0;
    event.shift = (buttonCode & 4) != 0;

    const bool motion = (buttonCode & 32) != 0;
    const int low = buttonCode & 0x03;

    if ((buttonCode & 64) != 0) {
        event.action = MouseAction::Wheel;
        switch (low) {
            case 0: event.button = MouseButton::WheelUp; break;
            case 1: event.button = MouseButton::WheelDown; break;
            case 2: event.button = MouseButton::WheelLeft; break;
            case 3: event.button = MouseButton::WheelRight; break;
            default: return;
        }
    } else {
        if (low == 0) event.button = MouseButton::Left;
        else if (low == 1) event.button = MouseButton::Middle;
        else if (low == 2) event.button = MouseButton::Right;
        else event.button = MouseButton::None;

        if (release) event.action = MouseAction::Release;
        else if (motion) event.action = MouseAction::Move;
        else event.action = MouseAction::Press;
    }

    dispatchMouse(event);
}






