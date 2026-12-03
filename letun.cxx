//cxxdroid: -lSDL2 -lSDL2_ttf -pthread
// =====================================================================
//  САПЁР (C++ / SDL2 для Cxxdroid) — ПОЛНАЯ КАРТА КОДА
// =====================================================================
//  Разделы:
//   1. ИМПОРТЫ И КОНСТАНТЫ        — фундамент, настройки, структуры
//   2. УТИЛИТЫ И ТЕКСТ            — форматирование, кэш шрифтов SDL_ttf
//   3. ПРОСТЫЕ UI-ВИДЖЕТЫ         — оверлеи, кнопки, точка цвета, спиннер
//   4. СЛОЖНЫЕ ВИДЖЕТЫ            — ToggleSwitch (треугольный), AnimOverlay
//   5. TAS (ИИ-решатель)          — автопилот с перебором компонент
//   6. BOARDVIEW                  — отрисовка поля + мультитач (зум/пан)
//   7. MINESWEEPER                — главный контроллер, бенчмарк, генерация
// =====================================================================

// =====================================================================
// [РАЗДЕЛ 1] ИМПОРТЫ И КОНСТАНТЫ
// =====================================================================

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <iomanip>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

struct Cell {
    int r = 0;
    int c = 0;
    bool operator==(const Cell& o) const noexcept { return r == o.r && c == o.c; }
    bool operator!=(const Cell& o) const noexcept { return !(*this == o); }
    bool operator<(const Cell& o) const noexcept {
        return (r != o.r) ? (r < o.r) : (c < o.c);
    }
};

struct CellHash {
    size_t operator()(const Cell& p) const noexcept {
        uint64_t x = (static_cast<uint64_t>(static_cast<uint32_t>(p.r)) << 32) |
                     static_cast<uint32_t>(p.c);
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccdULL;
        x ^= x >> 33;
        x *= 0xc4ceb9fe1a85ec53ULL;
        x ^= x >> 33;
        return static_cast<size_t>(x);
    }
};

using CellSet = std::unordered_set<Cell, CellHash>;
template <typename V>
using CellMap = std::unordered_map<Cell, V, CellHash>;

struct ColorRGBA {
    Uint8 r = 255, g = 255, b = 255, a = 255;
    static ColorRGBA fromFloat(float rf, float gf, float bf, float af = 1.0f) {
        return ColorRGBA{
            static_cast<Uint8>(std::clamp(rf * 255.0f, 0.0f, 255.0f)),
            static_cast<Uint8>(std::clamp(gf * 255.0f, 0.0f, 255.0f)),
            static_cast<Uint8>(std::clamp(bf * 255.0f, 0.0f, 255.0f)),
            static_cast<Uint8>(std::clamp(af * 255.0f, 0.0f, 255.0f))
        };
    }
};

struct RectF {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }
    SDL_FRect toSDL() const { return SDL_FRect{x, y, w, h}; }
    SDL_Rect toSDLInt() const {
        return SDL_Rect{
            static_cast<int>(std::round(x)),
            static_cast<int>(std::round(y)),
            static_cast<int>(std::round(w)),
            static_cast<int>(std::round(h))
        };
    }
};

static float g_dpScale = 2.5f;
inline float dp(float v) { return v * g_dpScale; }

struct SizeOption {
    std::string label;
    int size;
};

static const std::vector<SizeOption> SIZES = {
    {"Микро 9x9", 9},
    {"Мини 12x12", 12},
    {"Малый 16x16", 16},
    {"Средний 20x20", 20},
    {"Большой 24x24", 24},
    {"Огромный 30x30", 30},
    {"Гигантский 36x36", 36},
};

struct DifficultyInfo {
    int max_n;
    std::map<int, double> density;
    double time_factor;
};

static const std::map<std::string, DifficultyInfo> DIFFICULTIES = {
    {"Очень легко", {3, {{9, 0.10}, {12, 0.10}, {16, 0.10}, {20, 0.10}, {24, 0.10}, {30, 0.10}, {36, 0.10}}, 0.25}},
    {"Легко",       {4, {{9, 0.12}, {12, 0.12}, {16, 0.12}, {20, 0.12}, {24, 0.12}, {30, 0.12}, {36, 0.12}}, 0.30}},
    {"Средне",      {6, {{9, 0.15}, {12, 0.15}, {16, 0.15}, {20, 0.15}, {24, 0.15}, {30, 0.15}, {36, 0.14}}, 0.35}},
    {"Сложно",      {7, {{9, 0.18}, {12, 0.18}, {16, 0.18}, {20, 0.18}, {24, 0.18}, {30, 0.17}, {36, 0.17}}, 0.45}},
    {"Эксперт",     {8, {{9, 0.22}, {12, 0.22}, {16, 0.22}, {20, 0.22}, {24, 0.21}, {30, 0.20}, {36, 0.20}}, 0.50}},
};

static const std::vector<std::string> ALL_MODES = {
    "Очень легко",
    "Легко",
    "Средне",
    "Сложно",
    "Эксперт",
    "Бесконечный (Блок)",
    "Бесконечный (Хардкор)",
    "Бесконечный (Брутальный)"
};

inline double density_for(const std::string& difficulty, int size) {
    auto itDiff = DIFFICULTIES.find(difficulty);
    if (itDiff == DIFFICULTIES.end()) return 0.15;
    const auto& table = itDiff->second.density;
    auto itExact = table.find(size);
    if (itExact != table.end()) return itExact->second;

    std::vector<int> keys;
    keys.reserve(table.size());
    for (const auto& kv : table) keys.push_back(kv.first);
    if (size <= keys.front()) return table.at(keys.front());
    if (size >= keys.back()) return table.at(keys.back());
    for (size_t i = 0; i + 1 < keys.size(); ++i) {
        int a = keys[i], b = keys[i + 1];
        if (a <= size && size <= b) {
            double t = static_cast<double>(size - a) / static_cast<double>(b - a);
            return table.at(a) * (1.0 - t) + table.at(b) * t;
        }
    }
    return table.at(keys.back());
}

static constexpr float CELL_BASE = 38.0f;
inline float cellGap() { return dp(2.0f); }

static constexpr double TAS_STEP_SECONDS = 0.1;
static constexpr int TAS_ENUM_LIMIT = 10000;
static constexpr int TAS_NODE_LIMIT = 300000;
static constexpr int TAS_MAX_COMPONENT = 32;
static constexpr int TAS_MAX_STEPS = 10000;
static constexpr int TAS_SUBSET_LIMIT = 150;
static constexpr int TAS_MAX_FLAGS_PER_STEP = 5;
static constexpr int TAS_MAX_OPENS_PER_STEP = 5;
static constexpr size_t TAS_HISTORY = 12;

static const std::vector<int> BENCH_SIZES = {9, 12, 16, 20, 24, 30, 36};
static const std::vector<int> BENCH_MAX_NS = {3, 4, 5, 6, 7, 8};
static constexpr int BENCH_PCT_FROM = 40;
static constexpr int BENCH_PCT_TO = 10;
static constexpr double BENCH_SECONDS_PER_PCT = 20.0;

static const std::array<Cell, 8> KNIGHT_MOVES = {{
    {-2, -1}, {-2, 1}, {-1, -2}, {-1, 2},
    {1, -2}, {1, 2}, {2, -1}, {2, 1}
}};
static const std::array<Cell, 8> ADJ8_MOVES = {{
    {-1, -1}, {-1, 0}, {-1, 1}, {0, -1},
    {0, 1}, {1, -1}, {1, 0}, {1, 1}
}};

static const std::map<int, ColorRGBA> NUMBER_COLORS = {
    {1, ColorRGBA::fromFloat(0.15f, 0.40f, 0.85f, 1.0f)},
    {2, ColorRGBA::fromFloat(0.12f, 0.55f, 0.22f, 1.0f)},
    {3, ColorRGBA::fromFloat(0.78f, 0.15f, 0.15f, 1.0f)},
    {4, ColorRGBA::fromFloat(0.42f, 0.15f, 0.68f, 1.0f)},
    {5, ColorRGBA::fromFloat(0.65f, 0.25f, 0.10f, 1.0f)},
    {6, ColorRGBA::fromFloat(0.10f, 0.55f, 0.58f, 1.0f)},
    {7, ColorRGBA::fromFloat(0.12f, 0.12f, 0.12f, 1.0f)},
    {8, ColorRGBA::fromFloat(0.40f, 0.40f, 0.40f, 1.0f)},
};

static const std::array<ColorRGBA, 5> QUESTION_COLORS = {{
    ColorRGBA::fromFloat(0.95f, 0.75f, 0.20f, 1.0f),
    ColorRGBA::fromFloat(0.90f, 0.20f, 0.20f, 1.0f),
    ColorRGBA::fromFloat(0.20f, 0.50f, 0.90f, 1.0f),
    ColorRGBA::fromFloat(0.20f, 0.80f, 0.30f, 1.0f),
    ColorRGBA::fromFloat(0.70f, 0.30f, 0.80f, 1.0f),
}};

static const ColorRGBA DARK_DEAD = ColorRGBA::fromFloat(0.04f, 0.04f, 0.06f, 1.0f);
static const ColorRGBA CLOSED_CELL = ColorRGBA::fromFloat(0.30f, 0.38f, 0.48f, 1.0f);

inline int popcount32(uint32_t x) {
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_popcount(x);
#else
    int c = 0;
    while (x) { x &= (x - 1); ++c; }
    return c;
#endif
}

inline int bitLength32(uint32_t x) {
    if (x == 0) return 0;
#if defined(__GNUC__) || defined(__clang__)
    return 32 - __builtin_clz(x);
#else
    int len = 0;
    while (x) { x >>= 1; ++len; }
    return len;
#endif
}

// =====================================================================
// [РАЗДЕЛ 2] УТИЛИТЫ И РЕНДЕРИНГ ПРИМИТИВОВ SDL2
// =====================================================================

inline double nowSeconds() {
    using clock = std::chrono::steady_clock;
    static const auto t0 = clock::now();
    return std::chrono::duration<double>(clock::now() - t0).count();
}

inline double unixSeconds() {
    using clock = std::chrono::system_clock;
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

inline int floorDiv10(int x) {
    return (x >= 0) ? (x / 10) : ((x - 9) / 10);
}

inline std::string format_time(double sec, bool ms = false) {
    if (sec < 0.0) sec = 0.0;
    int totalSec = static_cast<int>(sec);
    int m = totalSec / 60;
    int s = totalSec % 60;
    char buf[32];
    if (ms) {
        int cs = static_cast<int>((sec - totalSec) * 100.0);
        std::snprintf(buf, sizeof(buf), "%02d:%02d.%02d", m, s, cs);
    } else {
        std::snprintf(buf, sizeof(buf), "%02d:%02d", m, s);
    }
    return std::string(buf);
}

inline double combDouble(int n, int k) {
    if (k < 0 || k > n) return 0.0;
    if (k == 0 || k == n) return 1.0;
    if (k > n / 2) k = n - k;
    double res = 1.0;
    for (int i = 1; i <= k; ++i) {
        res = res * static_cast<double>(n - k + i) / static_cast<double>(i);
    }
    return res;
}

class FontCache {
public:
    struct CachedTex {
        SDL_Texture* tex = nullptr;
        int w = 0;
        int h = 0;
    };

    bool init(SDL_Renderer* renderer) {
        m_renderer = renderer;
        if (TTF_Init() != 0) return false;
        const char* paths[] = {
            "/system/fonts/Roboto-Regular.ttf",
            "/system/fonts/DroidSans.ttf",
            "/system/fonts/NotoSans-Regular.ttf",
            "DejaVuSans.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
        };
        for (const char* p : paths) {
            TTF_Font* test = TTF_OpenFont(p, 24);
            if (test) {
                TTF_CloseFont(test);
                m_fontPath = p;
                return true;
            }
        }
        return false;
    }

    void shutdown() {
        for (auto& kv : m_texCache) {
            if (kv.second.tex) SDL_DestroyTexture(kv.second.tex);
        }
        m_texCache.clear();
        for (auto& kv : m_fonts) {
            if (kv.second) TTF_CloseFont(kv.second);
        }
        m_fonts.clear();
        TTF_Quit();
    }

    TTF_Font* getFont(int px) {
        px = std::max(8, px);
        auto it = m_fonts.find(px);
        if (it != m_fonts.end()) return it->second;
        if (m_fontPath.empty()) return nullptr;
        TTF_Font* f = TTF_OpenFont(m_fontPath.c_str(), px);
        if (f) m_fonts[px] = f;
        return f;
    }

    CachedTex getText(const std::string& text, int px, ColorRGBA col) {
        if (text.empty() || !m_renderer) return {};
        char keyBuf[512];
        std::snprintf(keyBuf, sizeof(keyBuf), "%d_%u_%u_%u_%u_%s",
                      px, col.r, col.g, col.b, col.a, text.c_str());
        std::string key(keyBuf);
        auto it = m_texCache.find(key);
        if (it != m_texCache.end()) return it->second;

        TTF_Font* font = getFont(px);
        if (!font) return {};
        SDL_Color sc{col.r, col.g, col.b, col.a};
        SDL_Surface* surf = TTF_RenderUTF8_Blended(font, text.c_str(), sc);
        if (!surf) return {};
        SDL_Texture* tex = SDL_CreateTextureFromSurface(m_renderer, surf);
        CachedTex ct{tex, surf->w, surf->h};
        SDL_FreeSurface(surf);
        if (m_texCache.size() > 1500) {
            for (auto& kv : m_texCache) {
                if (kv.second.tex) SDL_DestroyTexture(kv.second.tex);
            }
            m_texCache.clear();
        }
        m_texCache[key] = ct;
        return ct;
    }

    void drawTextCentered(const std::string& text, const RectF& box, int px, ColorRGBA col) {
        if (text.empty()) return;
        std::vector<std::string> lines;
        std::stringstream ss(text);
        std::string item;
        while (std::getline(ss, item, '\n')) lines.push_back(item);
        if (lines.empty()) return;

        float lineH = px * 1.25f;
        float totalH = lineH * lines.size();
        float startY = box.y + (box.h - totalH) * 0.5f;

        for (size_t i = 0; i < lines.size(); ++i) {
            CachedTex ct = getText(lines[i], px, col);
            if (!ct.tex) continue;
            SDL_FRect dst{
                box.x + (box.w - ct.w) * 0.5f,
                startY + i * lineH + (lineH - ct.h) * 0.5f,
                static_cast<float>(ct.w),
                static_cast<float>(ct.h)
            };
            SDL_RenderCopyF(m_renderer, ct.tex, nullptr, &dst);
        }
    }

    void drawTextLeft(const std::string& text, const RectF& box, int px, ColorRGBA col) {
        if (text.empty()) return;
        CachedTex ct = getText(text, px, col);
        if (!ct.tex) return;
        SDL_FRect dst{
            box.x + dp(4.0f),
            box.y + (box.h - ct.h) * 0.5f,
            static_cast<float>(ct.w),
            static_cast<float>(ct.h)
        };
        SDL_RenderCopyF(m_renderer, ct.tex, nullptr, &dst);
    }

    void drawTextRight(const std::string& text, const RectF& box, int px, ColorRGBA col) {
        if (text.empty()) return;
        CachedTex ct = getText(text, px, col);
        if (!ct.tex) return;
        SDL_FRect dst{
            box.x + box.w - ct.w - dp(4.0f),
            box.y + (box.h - ct.h) * 0.5f,
            static_cast<float>(ct.w),
            static_cast<float>(ct.h)
        };
        SDL_RenderCopyF(m_renderer, ct.tex, nullptr, &dst);
    }

private:
    SDL_Renderer* m_renderer = nullptr;
    std::string m_fontPath;
    std::unordered_map<int, TTF_Font*> m_fonts;
    std::unordered_map<std::string, CachedTex> m_texCache;
};

static FontCache g_fonts;

inline void setRenderColor(SDL_Renderer* r, ColorRGBA c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

inline void fillRect(SDL_Renderer* r, const RectF& rect, ColorRGBA c) {
    setRenderColor(r, c);
    SDL_FRect fr = rect.toSDL();
    SDL_RenderFillRectF(r, &fr);
}

inline void drawRectOutline(SDL_Renderer* r, const RectF& rect, ColorRGBA c, float width = 1.0f) {
    setRenderColor(r, c);
    int w = std::max(1, static_cast<int>(std::round(width)));
    for (int i = 0; i < w; ++i) {
        SDL_FRect fr{rect.x + i, rect.y + i, rect.w - i * 2.0f, rect.h - i * 2.0f};
        SDL_RenderDrawRectF(r, &fr);
    }
}

inline void fillRoundedRect(SDL_Renderer* r, const RectF& rect, float radius, ColorRGBA c) {
    if (radius <= 1.0f || rect.w < radius * 2.0f || rect.h < radius * 2.0f) {
        fillRect(r, rect, c);
        return;
    }
    setRenderColor(r, c);
    SDL_FRect midH{rect.x + radius, rect.y, rect.w - 2.0f * radius, rect.h};
    SDL_FRect midV{rect.x, rect.y + radius, rect.w, rect.h - 2.0f * radius};
    SDL_RenderFillRectF(r, &midH);
    SDL_RenderFillRectF(r, &midV);

    int rad = static_cast<int>(std::round(radius));
    float cxL = rect.x + radius;
    float cxR = rect.x + rect.w - radius;
    float cyT = rect.y + radius;
    float cyB = rect.y + rect.h - radius;

    for (int dy = -rad; dy <= rad; ++dy) {
        float dx = std::sqrt(std::max(0.0f, radius * radius - dy * dy));
        if (dy < 0) {
            SDL_RenderDrawLineF(r, cxL - dx, cyT + dy, cxL, cyT + dy);
            SDL_RenderDrawLineF(r, cxR, cyT + dy, cxR + dx, cyT + dy);
        } else {
            SDL_RenderDrawLineF(r, cxL - dx, cyB + dy, cxL, cyB + dy);
            SDL_RenderDrawLineF(r, cxR, cyB + dy, cxR + dx, cyB + dy);
        }
    }
}

inline void fillCircle(SDL_Renderer* r, float cx, float cy, float radius, ColorRGBA c) {
    setRenderColor(r, c);
    int rad = static_cast<int>(std::ceil(radius));
    for (int dy = -rad; dy <= rad; ++dy) {
        float dx = std::sqrt(std::max(0.0f, radius * radius - dy * dy));
        SDL_RenderDrawLineF(r, cx - dx, cy + dy, cx + dx, cy + dy);
    }
}

inline void drawCircleOutline(SDL_Renderer* r, float cx, float cy, float radius, ColorRGBA c, float width = 1.5f) {
    setRenderColor(r, c);
    const int segs = 28;
    int layers = std::max(1, static_cast<int>(std::round(width)));
    for (int l = 0; l < layers; ++l) {
        float rad = radius - l * 0.6f;
        for (int i = 0; i < segs; ++i) {
            double a1 = i * (2.0 * M_PI / segs);
            double a2 = (i + 1) * (2.0 * M_PI / segs);
            SDL_RenderDrawLineF(
                r,
                cx + static_cast<float>(rad * std::cos(a1)),
                cy + static_cast<float>(rad * std::sin(a1)),
                cx + static_cast<float>(rad * std::cos(a2)),
                cy + static_cast<float>(rad * std::sin(a2))
            );
        }
    }
}

inline void fillTriangle(SDL_Renderer* r, float x1, float y1, float x2, float y2, float x3, float y3, ColorRGBA c) {
    SDL_Vertex verts[3];
    SDL_Color sc{c.r, c.g, c.b, c.a};
    verts[0] = SDL_Vertex{SDL_FPoint{x1, y1}, sc, SDL_FPoint{0, 0}};
    verts[1] = SDL_Vertex{SDL_FPoint{x2, y2}, sc, SDL_FPoint{0, 0}};
    verts[2] = SDL_Vertex{SDL_FPoint{x3, y3}, sc, SDL_FPoint{0, 0}};
    SDL_RenderGeometry(r, nullptr, verts, 3, nullptr, 0);
}

inline void drawThickLine(SDL_Renderer* r, float x1, float y1, float x2, float y2, float width, ColorRGBA c) {
    setRenderColor(r, c);
    if (width <= 1.2f) {
        SDL_RenderDrawLineF(r, x1, y1, x2, y2);
        return;
    }
    float dx = x2 - x1;
    float dy = y2 - y1;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.001f) return;
    float nx = -dy / len * (width * 0.5f);
    float ny = dx / len * (width * 0.5f);

    SDL_Vertex verts[4];
    SDL_Color sc{c.r, c.g, c.b, c.a};
    verts[0] = SDL_Vertex{SDL_FPoint{x1 + nx, y1 + ny}, sc, SDL_FPoint{0, 0}};
    verts[1] = SDL_Vertex{SDL_FPoint{x2 + nx, y2 + ny}, sc, SDL_FPoint{0, 0}};
    verts[2] = SDL_Vertex{SDL_FPoint{x2 - nx, y2 - ny}, sc, SDL_FPoint{0, 0}};
    verts[3] = SDL_Vertex{SDL_FPoint{x1 - nx, y1 - ny}, sc, SDL_FPoint{0, 0}};
    int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(r, nullptr, verts, 4, idx, 6);
}

// =====================================================================
// [РАЗДЕЛ 3] ПРОСТЫЕ UI-ВИДЖЕТЫ
// =====================================================================

class LoadingOverlay {
public:
    bool visible = false;
    float opacity = 0.0f;
    std::string baseText = "Генерация поля";
    int dots = 0;
    double dotTimer = 0.0;
    double spinAngle = 0.0;

    void show(const std::string& text = "Генерация поля...") {
        visible = true;
        baseText = text;
        while (!baseText.empty() && baseText.back() == '.') baseText.pop_back();
        dots = 0;
        dotTimer = 0.0;
    }

    void hide() {
        visible = false;
    }

    void update(double dt) {
        if (visible) {
            opacity = std::min(1.0f, opacity + static_cast<float>(dt / 0.30));
            dotTimer += dt;
            if (dotTimer >= 0.30) {
                dotTimer = 0.0;
                dots = (dots + 1) % 4;
            }
            spinAngle = std::fmod(spinAngle + dt * 7.0, 2.0 * M_PI);
        } else {
            opacity = std::max(0.0f, opacity - static_cast<float>(dt / 0.35));
        }
    }

    bool blocksInput() const { return visible || opacity > 0.05f; }

    void render(SDL_Renderer* r, float screenW, float screenH) {
        if (opacity <= 0.01f) return;

        fillRect(r, {0, 0, screenW, screenH}, ColorRGBA::fromFloat(0, 0, 0, 0.45f * opacity));

        float pw = std::min(dp(320.0f), screenW * 0.85f);
        float ph = dp(110.0f);
        float px = (screenW - pw) * 0.5f;
        float py = (screenH - ph) * 0.5f;

        fillRoundedRect(r, {px, py, pw, ph}, dp(16.0f),
                        ColorRGBA::fromFloat(0.15f, 0.18f, 0.22f, 0.97f * opacity));
        drawRectOutline(r, {px, py, pw, ph},
                        ColorRGBA::fromFloat(0.95f, 0.75f, 0.20f, 0.80f * opacity), dp(2.0f));

        std::string txt = baseText + std::string(dots, '.');
        g_fonts.drawTextCentered(
            txt,
            {px + dp(10.0f), py + dp(5.0f), pw - dp(20.0f), ph * 0.55f},
            static_cast<int>(dp(15.0f)),
            ColorRGBA::fromFloat(1, 1, 1, opacity)
        );

        float cx = px + pw * 0.5f;
        float cy = py + ph - dp(26.0f);
        float rad = dp(9.0f);
        ColorRGBA sc = ColorRGBA::fromFloat(0.95f, 0.75f, 0.20f, opacity);
        for (int i = 0; i < 8; ++i) {
            double a1 = spinAngle + i * (M_PI * 1.5 / 8.0);
            double a2 = spinAngle + (i + 1) * (M_PI * 1.5 / 8.0);
            drawThickLine(
                r,
                cx + static_cast<float>(rad * std::cos(a1)),
                cy + static_cast<float>(rad * std::sin(a1)),
                cx + static_cast<float>(rad * std::cos(a2)),
                cy + static_cast<float>(rad * std::sin(a2)),
                dp(3.0f), sc
            );
        }
    }
};

class BenchmarkOverlay {
public:
    bool visible = false;
    float opacity = 0.0f;
    double progress = 0.0;

    std::string subtitle;
    std::string percentText;
    std::string statsText;
    std::string timeText;

    RectF collapseBtnRect{};
    RectF stopBtnRect{};

    std::function<void()> onCollapse;
    std::function<void()> onStop;

    void show() { visible = true; }
    void hide() { visible = false; }

    void update(double dt) {
        if (visible) opacity = std::min(1.0f, opacity + static_cast<float>(dt / 0.25));
        else opacity = std::max(0.0f, opacity - static_cast<float>(dt / 0.25));
    }

    void updateState(int size, int maxN, int pct, int phaseIdx, int totalPhases,
                     int tested, int solvable, double remaining, double overall,
                     int activeCount = -1, int totalSizes = -1) {
        char buf[256];
        if (activeCount >= 0 && totalSizes >= 0) {
            std::snprintf(buf, sizeof(buf), "Активно: %d/%d размеров   |   %dx%d  max_n = %d",
                          activeCount, totalSizes, size, size, maxN);
        } else {
            std::snprintf(buf, sizeof(buf), "Поле: %dx%d   |   max_n = %d", size, size, maxN);
        }
        subtitle = buf;

        std::snprintf(buf, sizeof(buf), "%d%%  (%d / %d фаз)", pct, phaseIdx, totalPhases);
        percentText = buf;

        if (tested > 0) {
            double sr = 100.0 * static_cast<double>(solvable) / static_cast<double>(tested);
            std::snprintf(buf, sizeof(buf), "Тестов: %d  |  Решаемых: %d  (%.1f%%)",
                          tested, solvable, sr);
        } else {
            std::snprintf(buf, sizeof(buf), "Тестов: %d  |  Решаемых: %d", tested, solvable);
        }
        statsText = buf;

        int remSec = std::max(0, static_cast<int>(remaining));
        std::snprintf(buf, sizeof(buf), "До конца фазы: %02d:%02d", remSec / 60, remSec % 60);
        timeText = buf;

        progress = std::clamp(overall, 0.0, 1.0);
    }

    bool handleTouchUp(float x, float y) {
        if (!visible) return false;
        if (collapseBtnRect.contains(x, y)) {
            if (onCollapse) onCollapse();
            return true;
        }
        if (stopBtnRect.contains(x, y)) {
            if (onStop) onStop();
            return true;
        }
        return true;
    }

    void render(SDL_Renderer* r, float screenW, float screenH) {
        if (opacity <= 0.01f) return;

        fillRect(r, {0, 0, screenW, screenH}, ColorRGBA::fromFloat(0, 0, 0, 0.60f * opacity));

        float pw = std::min(dp(400.0f), screenW * 0.92f);
        float ph = dp(310.0f);
        float px = (screenW - pw) * 0.5f;
        float py = (screenH - ph) * 0.5f;

        fillRoundedRect(r, {px, py, pw, ph}, dp(16.0f),
                        ColorRGBA::fromFloat(0.15f, 0.18f, 0.22f, 0.98f * opacity));

        float pad = dp(14.0f);
        float y = py + dp(10.0f);
        float innerW = pw - pad * 2.0f;

        g_fonts.drawTextCentered("Бенчмарк (все размеры параллельно)",
                                 {px + pad, y, innerW, dp(24.0f)},
                                 static_cast<int>(dp(14.0f)),
                                 ColorRGBA::fromFloat(0.95f, 0.75f, 0.20f, opacity));
        y += dp(28.0f);

        g_fonts.drawTextCentered(subtitle, {px + pad, y, innerW, dp(18.0f)},
                                 static_cast<int>(dp(11.0f)),
                                 ColorRGBA::fromFloat(0.80f, 0.80f, 0.85f, opacity));
        y += dp(22.0f);

        g_fonts.drawTextCentered(percentText, {px + pad, y, innerW, dp(28.0f)},
                                 static_cast<int>(dp(18.0f)),
                                 ColorRGBA::fromFloat(1, 1, 1, opacity));
        y += dp(32.0f);

        g_fonts.drawTextCentered(statsText, {px + pad, y, innerW, dp(22.0f)},
                                 static_cast<int>(dp(11.0f)),
                                 ColorRGBA::fromFloat(0.85f, 0.85f, 0.90f, opacity));
        y += dp(26.0f);

        g_fonts.drawTextCentered(timeText, {px + pad, y, innerW, dp(20.0f)},
                                 static_cast<int>(dp(11.0f)),
                                 ColorRGBA::fromFloat(0.80f, 0.80f, 0.85f, opacity));
        y += dp(26.0f);

        float barH = dp(12.0f);
        fillRoundedRect(r, {px + pad, y, innerW, barH}, dp(6.0f),
                        ColorRGBA::fromFloat(0.25f, 0.30f, 0.38f, opacity));
        float fw = static_cast<float>(progress) * innerW;
        if (fw > 1.0f) {
            fillRoundedRect(r, {px + pad, y, fw, barH}, dp(6.0f),
                            ColorRGBA::fromFloat(0.95f, 0.75f, 0.20f, opacity));
        }

        float btnH = dp(38.0f);
        float btnY = py + ph - pad - btnH;
        float gap = dp(6.0f);
        float btnW = (innerW - gap) * 0.5f;

        collapseBtnRect = {px + pad, btnY, btnW, btnH};
        stopBtnRect = {px + pad + btnW + gap, btnY, btnW, btnH};

        fillRoundedRect(r, collapseBtnRect, dp(6.0f),
                        ColorRGBA::fromFloat(0.25f, 0.35f, 0.45f, opacity));
        g_fonts.drawTextCentered("Свернуть", collapseBtnRect, static_cast<int>(dp(12.0f)),
                                 ColorRGBA::fromFloat(1, 1, 1, opacity));

        fillRoundedRect(r, stopBtnRect, dp(6.0f),
                        ColorRGBA::fromFloat(0.60f, 0.15f, 0.18f, opacity));
        g_fonts.drawTextCentered("Стоп", stopBtnRect, static_cast<int>(dp(12.0f)),
                                 ColorRGBA::fromFloat(1, 1, 1, opacity));
    }
};

inline void drawHomeIconButton(SDL_Renderer* r, const RectF& rect) {
    fillRoundedRect(r, rect, dp(6.0f), ColorRGBA::fromFloat(0.28f, 0.35f, 0.44f, 1.0f));
    float w = dp(18.0f), h = dp(16.0f);
    float cx = rect.x + rect.w * 0.5f;
    float cy = rect.y + rect.h * 0.5f;
    float roofH = dp(8.0f);
    ColorRGBA ic = ColorRGBA::fromFloat(0.90f, 0.90f, 0.90f, 1.0f);

    float topY = cy - h * 0.5f - roofH;
    float baseRoofY = cy - h * 0.5f + dp(2.0f);
    drawThickLine(r, cx, topY, cx - w * 0.5f - dp(2.0f), baseRoofY, dp(2.0f), ic);
    drawThickLine(r, cx - w * 0.5f - dp(2.0f), baseRoofY, cx + w * 0.5f + dp(2.0f), baseRoofY, dp(2.0f), ic);
    drawThickLine(r, cx + w * 0.5f + dp(2.0f), baseRoofY, cx, topY, dp(2.0f), ic);

    float bodyW = w * 0.8f, bodyH = h * 0.8f;
    float bx = cx - bodyW * 0.5f;
    float by = cy + h * 0.5f - bodyH;
    drawRectOutline(r, {bx, by, bodyW, bodyH}, ic, dp(2.0f));

    float dw = bodyW * 0.35f, dh = bodyH * 0.5f;
    drawRectOutline(r, {cx - dw * 0.5f, by + bodyH - dh, dw, dh}, ic, dp(1.5f));
}

inline void drawTimerIconButton(SDL_Renderer* r, const RectF& rect, bool enabled) {
    ColorRGBA bg = enabled ? ColorRGBA::fromFloat(0.28f, 0.35f, 0.44f, 1.0f)
                           : ColorRGBA::fromFloat(0.50f, 0.20f, 0.20f, 1.0f);
    fillRoundedRect(r, rect, dp(6.0f), bg);

    float w = dp(14.0f), h = dp(20.0f);
    float cx = rect.x + rect.w * 0.5f;
    float cy = rect.y + rect.h * 0.5f;
    float t = cy - h * 0.5f;
    float b = cy + h * 0.5f;
    float l = cx - w * 0.5f;
    float rr = cx + w * 0.5f;

    ColorRGBA ic = ColorRGBA::fromFloat(0.90f, 0.90f, 0.90f, 1.0f);
    ColorRGBA sand = ColorRGBA::fromFloat(0.95f, 0.75f, 0.20f, 1.0f);

    drawThickLine(r, l - dp(2.0f), t, rr + dp(2.0f), t, dp(1.5f), ic);
    drawThickLine(r, l - dp(2.0f), b, rr + dp(2.0f), b, dp(1.5f), ic);
    drawThickLine(r, l, t, rr, b, dp(1.2f), ic);
    drawThickLine(r, rr, t, l, b, dp(1.2f), ic);

    fillTriangle(r, l + dp(1.5f), t + dp(1.5f), rr - dp(1.5f), t + dp(1.5f), cx, cy + dp(1.0f), sand);
    fillTriangle(r, cx, cy - dp(1.0f), rr - dp(1.5f), b - dp(1.5f), l + dp(1.5f), b - dp(1.5f), sand);
}

inline void drawKnightIconButton(SDL_Renderer* r, const RectF& rect, bool active) {
    ColorRGBA bg = active ? ColorRGBA::fromFloat(0.95f, 0.75f, 0.20f, 1.0f)
                          : ColorRGBA::fromFloat(0.28f, 0.35f, 0.44f, 1.0f);
    ColorRGBA fg = active ? ColorRGBA::fromFloat(0.10f, 0.10f, 0.10f, 1.0f)
                          : ColorRGBA::fromFloat(0.90f, 0.90f, 0.90f, 1.0f);
    fillRoundedRect(r, rect, dp(6.0f), bg);
    g_fonts.drawTextCentered("♞", rect, static_cast<int>(dp(26.0f)), fg);
}

class WarningToast {
public:
    float opacity = 0.0f;
    double timer = 0.0;
    bool showing = false;

    void show() {
        showing = true;
        timer = 1.5;
    }

    void update(double dt) {
        if (showing) {
            opacity = std::min(1.0f, opacity + static_cast<float>(dt / 0.15));
            timer -= dt;
            if (timer <= 0.0) showing = false;
        } else {
            opacity = std::max(0.0f, opacity - static_cast<float>(dt / 0.30));
        }
    }

    void render(SDL_Renderer* r, float screenW, float screenH) {
        if (opacity <= 0.01f) return;
        float w = dp(250.0f), h = dp(60.0f);
        float x = (screenW - w) * 0.5f;
        float y = screenH * 0.12f;
        fillRoundedRect(r, {x, y, w, h}, dp(12.0f),
                        ColorRGBA::fromFloat(0.60f, 0.05f, 0.20f, 0.95f * opacity));
        g_fonts.drawTextCentered("НЕЛЬЗЯ ОТКРЫТЬ!\nРядом должна быть открытая клетка",
                                 {x, y, w, h}, static_cast<int>(dp(12.0f)),
                                 ColorRGBA::fromFloat(1, 1, 1, opacity));
    }
};

class ColorDot {
public:
    RectF rect{};
    ColorRGBA color{};
    int index = 0;
    bool selected = false;

    void render(SDL_Renderer* r) const {
        float rad = std::min(rect.w, rect.h) * 0.5f - dp(2.0f);
        float cx = rect.x + rect.w * 0.5f;
        float cy = rect.y + rect.h * 0.5f;
        fillCircle(r, cx, cy, rad, color);
        if (selected) {
            drawCircleOutline(r, cx, cy, rad + dp(3.0f), ColorRGBA{255, 255, 255, 255}, dp(2.0f));
        }
    }
};

class StyledSpinner {
public:
    RectF rect{};
    std::string text;
    std::vector<std::string> values;
    bool disabled = false;
    bool open = false;
    int fontSizeDp = 9;
    std::function<void(const std::string&)> onSelect;

    std::vector<RectF> itemRects;

    void renderButton(SDL_Renderer* r) const {
        ColorRGBA bg = disabled ? ColorRGBA::fromFloat(0.20f, 0.20f, 0.22f, 1.0f)
                                : ColorRGBA::fromFloat(0.30f, 0.30f, 0.30f, 1.0f);
        ColorRGBA fg = disabled ? ColorRGBA::fromFloat(0.55f, 0.55f, 0.55f, 1.0f)
                                : ColorRGBA::fromFloat(1.0f, 1.0f, 1.0f, 1.0f);
        fillRoundedRect(r, rect, dp(4.0f), bg);
        g_fonts.drawTextCentered(text, rect, static_cast<int>(dp(static_cast<float>(fontSizeDp))), fg);
    }

    void renderDropdown(SDL_Renderer* r, float screenH) {
        if (!open || values.empty()) return;
        itemRects.clear();
        float itemH = dp(34.0f);
        float totalH = itemH * values.size();
        float startY = rect.y + rect.h + dp(2.0f);
        if (startY + totalH > screenH - dp(10.0f)) {
            startY = std::max(dp(10.0f), rect.y - totalH - dp(2.0f));
        }
        float dropW = std::max(rect.w, dp(115.0f));

        fillRoundedRect(r, {rect.x, startY, dropW, totalH}, dp(4.0f),
                        ColorRGBA::fromFloat(0.15f, 0.18f, 0.22f, 0.98f));
        drawRectOutline(r, {rect.x, startY, dropW, totalH},
                        ColorRGBA::fromFloat(0.35f, 0.42f, 0.52f, 1.0f), dp(1.0f));

        for (size_t i = 0; i < values.size(); ++i) {
            RectF ir{rect.x, startY + i * itemH, dropW, itemH};
            itemRects.push_back(ir);
            if (values[i] == text) {
                fillRect(r, ir, ColorRGBA::fromFloat(0.25f, 0.35f, 0.48f, 1.0f));
            }
            g_fonts.drawTextCentered(values[i], ir, static_cast<int>(dp(11.0f)),
                                     ColorRGBA{255, 255, 255, 255});
        }
    }

    bool handleTouchUp(float x, float y) {
        if (disabled) return false;
        if (open) {
            for (size_t i = 0; i < itemRects.size(); ++i) {
                if (itemRects[i].contains(x, y)) {
                    text = values[i];
                    open = false;
                    if (onSelect) onSelect(text);
                    return true;
                }
            }
            open = false;
            return true;
        }
        if (rect.contains(x, y)) {
            open = true;
            return true;
        }
        return false;
    }
};

// =====================================================================
// [РАЗДЕЛ 4] СЛОЖНЫЕ ВИДЖЕТЫ (ToggleSwitch и AnimOverlay)
// =====================================================================

class ToggleSwitch {
public:
    RectF rect{};
    int modeIndex = 0;
    float sliderX = 0.0f;
    float sliderY = 0.0f;
    bool initialized = false;
    std::function<void(int)> onModeChanged;

    void getVertices(SDL_FPoint& L, SDL_FPoint& R, SDL_FPoint& B) const {
        float m = dp(16.0f);
        L = {rect.x + m, rect.y + m};
        R = {rect.x + rect.w - m, rect.y + m};
        B = {rect.x + rect.w * 0.5f, rect.y + rect.h - m};
    }

    void getIconVertices(SDL_FPoint& Li, SDL_FPoint& Ri, SDL_FPoint& Bi) const {
        SDL_FPoint L, R, B;
        getVertices(L, R, B);
        float cx = rect.x + rect.w * 0.5f;
        float cy = rect.y + rect.h * 0.5f;
        float t = 0.25f;
        Li = {L.x * (1.0f - t) + cx * t, L.y * (1.0f - t) + cy * t};
        Ri = {R.x * (1.0f - t) + cx * t, R.y * (1.0f - t) + cy * t};
        Bi = {B.x * (1.0f - t) + cx * t, B.y * (1.0f - t) + cy * t};
    }

    void update(double dt) {
        SDL_FPoint Li, Ri, Bi;
        getIconVertices(Li, Ri, Bi);
        SDL_FPoint target = (modeIndex == 0) ? Li : ((modeIndex == 1) ? Ri : Bi);
        if (!initialized) {
            sliderX = target.x;
            sliderY = target.y;
            initialized = true;
            return;
        }
        float alpha = std::min(1.0f, static_cast<float>(dt * 14.0));
        sliderX += (target.x - sliderX) * alpha;
        sliderY += (target.y - sliderY) * alpha;
    }

    bool handleTouchDown(float x, float y) {
        if (!rect.contains(x, y)) return false;
        SDL_FPoint Li, Ri, Bi;
        getIconVertices(Li, Ri, Bi);
        auto dist = [](float x1, float y1, SDL_FPoint p) {
            float dx = x1 - p.x, dy = y1 - p.y;
            return std::sqrt(dx * dx + dy * dy);
        };
        float dL = dist(x, y, Li);
        float dR = dist(x, y, Ri);
        float dB = dist(x, y, Bi);
        float hit = dp(30.0f);

        int nextMode = modeIndex;
        if (dL <= hit && dL <= dR && dL <= dB) nextMode = 0;
        else if (dR <= hit && dR <= dL && dR <= dB) nextMode = 1;
        else if (dB <= hit && dB <= dL && dB <= dR) nextMode = 2;
        else nextMode = (modeIndex + 1) % 3;

        if (nextMode != modeIndex) {
            modeIndex = nextMode;
            if (onModeChanged) onModeChanged(modeIndex);
        }
        return true;
    }

    void render(SDL_Renderer* r) {
        if (!initialized) update(1.0);
        SDL_FPoint L, R, B;
        getVertices(L, R, B);

        ColorRGBA bgCol = ColorRGBA::fromFloat(0.65f, 0.70f, 0.75f, 1.0f);
        fillTriangle(r, L.x, L.y, R.x, R.y, B.x, B.y, bgCol);
        float lineW = dp(16.0f);
        drawThickLine(r, L.x, L.y, R.x, R.y, lineW, bgCol);
        drawThickLine(r, R.x, R.y, B.x, B.y, lineW, bgCol);
        drawThickLine(r, B.x, B.y, L.x, L.y, lineW, bgCol);
        fillCircle(r, L.x, L.y, lineW * 0.5f, bgCol);
        fillCircle(r, R.x, R.y, lineW * 0.5f, bgCol);
        fillCircle(r, B.x, B.y, lineW * 0.5f, bgCol);

        fillCircle(r, sliderX, sliderY, dp(18.0f), ColorRGBA::fromFloat(0.15f, 0.18f, 0.22f, 1.0f));

        SDL_FPoint Li, Ri, Bi;
        getIconVertices(Li, Ri, Bi);

        ColorRGBA white{255, 255, 255, 255};
        ColorRGBA black{0, 0, 0, 255};

        float fs = (modeIndex == 0) ? 1.2f : ((modeIndex == 1) ? 0.8f : 0.7f);
        ColorRGBA fCol = (modeIndex == 0) ? white : black;
        float bs = dp(12.0f) * fs;
        drawThickLine(r, Li.x, Li.y + bs * 0.9f, Li.x, Li.y - bs * 0.9f,
                      std::max(dp(2.0f), dp(2.5f) * fs), fCol);
        fillTriangle(r, Li.x, Li.y - bs * 0.9f, Li.x + bs * 1.1f, Li.y - bs * 0.45f,
                     Li.x, Li.y + bs * 0.1f, fCol);

        float ms = (modeIndex == 1) ? 1.2f : ((modeIndex == 0) ? 0.8f : 0.7f);
        ColorRGBA mCol = (modeIndex == 1) ? white : black;
        float mr = dp(7.5f) * ms;
        fillCircle(r, Ri.x, Ri.y, mr, mCol);
        float spike = mr * 1.6f;
        float lw = std::max(dp(1.0f), dp(2.0f) * ms);
        drawThickLine(r, Ri.x - spike, Ri.y, Ri.x + spike, Ri.y, lw, mCol);
        drawThickLine(r, Ri.x, Ri.y - spike, Ri.x, Ri.y + spike, lw, mCol);
        float d = spike * 0.65f;
        drawThickLine(r, Ri.x - d, Ri.y - d, Ri.x + d, Ri.y + d, lw, mCol);
        drawThickLine(r, Ri.x + d, Ri.y - d, Ri.x - d, Ri.y + d, lw, mCol);

        float qs = (modeIndex == 2) ? 1.0f : 0.7f;
        ColorRGBA qCol = (modeIndex == 2) ? white : black;
        float qBox = dp(26.0f) * qs;
        g_fonts.drawTextCentered("?", {Bi.x - qBox * 0.5f, Bi.y - qBox * 0.5f, qBox, qBox},
                                 static_cast<int>(dp(24.0f) * qs), qCol);
    }
};

class AnimOverlay {
public:
    std::vector<Cell> cells;
    ColorRGBA color = CLOSED_CELL;
    float alpha = 0.0f;
    double duration = 0.20;
    double elapsed = 0.0;

    void clear() {
        cells.clear();
        alpha = 0.0f;
        elapsed = 0.0;
    }

    void flashCells(const std::vector<Cell>& list, double dur = 0.20, ColorRGBA col = CLOSED_CELL) {
        clear();
        if (list.empty() || list.size() > 300) return;
        cells = list;
        duration = dur;
        color = col;
        alpha = 1.0f;
        elapsed = 0.0;
    }

    void update(double dt) {
        if (cells.empty() || alpha <= 0.0f) return;
        elapsed += dt;
        double t = std::clamp(elapsed / std::max(0.01, duration), 0.0, 1.0);
        alpha = static_cast<float>((1.0 - t) * (1.0 - t));
        if (alpha <= 0.005f) {
            cells.clear();
            alpha = 0.0f;
        }
    }
};

// =====================================================================
// [РАЗДЕЛ 5] TAS — ИИ-РЕШАТЕЛЬ
// =====================================================================

class IGameController {
public:
    virtual ~IGameController() = default;

    virtual int rows() const = 0;
    virtual int cols() const = 0;
    virtual int mineTotal() const = 0;
    virtual float zoom() const = 0;
    virtual void setZoom(float z) = 0;

    virtual bool firstClick() const = 0;
    virtual bool gameOver() const = 0;
    virtual bool won() const = 0;
    virtual bool tasUsed() const = 0;
    virtual void setTasUsed(bool v) = 0;

    virtual bool infiniteMode() const = 0;
    virtual bool hardcoreMode() const = 0;
    virtual bool brutalMode() const = 0;
    virtual bool knightMode() const = 0;

    virtual const CellSet& mines() const = 0;
    virtual const CellSet& revealed() const = 0;
    virtual const CellSet& flags() const = 0;
    virtual const CellMap<std::vector<int>>& questionMarks() const = 0;
    virtual const CellSet& generatedChunks() const = 0;
    virtual const CellMap<double>& blockedChunks() const = 0;

    virtual std::vector<Cell> neighbors(int r, int c) const = 0;
    virtual int mineCount(int r, int c) = 0;
    virtual bool isBlocked(int r, int c) const = 0;

    virtual void newGame() = 0;
    virtual void openCell(int r, int c, bool checkAdj = true) = 0;
    virtual void toggleFlag(int r, int c, bool checkAdj = true) = 0;
    virtual void tapCell(int r, int c) = 0;
    virtual void setStatusText(const std::string& txt) = 0;
    virtual void requestBoardRedraw() = 0;

    virtual const CellSet& tasPrimary() const = 0;
    virtual const CellSet& tasHighlight() const = 0;
};

class TAS {
public:
    explicit TAS(IGameController* app) : m_app(app) {}

    bool running = false;
    CellSet primary;
    CellSet highlight;
    CellSet prevTargets;
    int steps = 0;
    int maxMoves = -1;
    std::deque<std::pair<size_t, size_t>> history;

    struct Plan {
        std::vector<Cell> targets;
        std::vector<Cell> openList;
        std::vector<Cell> flagList;
        bool valid = false;
    };

    void start() {
        if (running) return;
        if (m_app->gameOver() || m_app->revealed().empty()) {
            m_app->newGame();
        }
        m_app->setTasUsed(true);
        primary.clear();
        highlight.clear();
        prevTargets.clear();
        steps = 0;
        history.clear();
        running = true;
        m_phase = Phase::StepNow;
        m_timer = 0.0;
    }

    void stop(const std::string& message = "") {
        bool was = running;
        running = false;
        m_phase = Phase::Idle;
        m_timer = 0.0;
        primary.clear();
        highlight.clear();
        prevTargets.clear();
        if (!message.empty()) {
            m_app->setStatusText(message);
        }
        if (was) {
            m_app->requestBoardRedraw();
        }
    }

    void update(double dt) {
        if (!running) return;
        if (m_phase == Phase::StepNow) {
            step();
            return;
        }
        m_timer -= dt;
        if (m_timer <= 0.0) {
            if (m_phase == Phase::WaitApply) {
                applyPendingPlan();
            } else if (m_phase == Phase::WaitNextStep) {
                step();
            }
        }
    }

private:
    enum class Phase { Idle, StepNow, WaitApply, WaitNextStep };

    IGameController* m_app = nullptr;
    Phase m_phase = Phase::Idle;
    double m_timer = 0.0;
    Plan m_pendingPlan{};
    std::mt19937 m_rng{std::random_device{}()};

    struct Constraint {
        std::vector<Cell> cells;
        int rem = 0;
    };

    static size_t hashCellSet(const CellSet& s) {
        size_t h = s.size() * 0x9e3779b97f4a7c15ULL;
        CellHash ch;
        for (const auto& c : s) {
            h ^= ch(c) + 0x9e3779b9 + (h << 6) + (h >> 2);
        }
        return h;
    }

    void step() {
        if (!running) return;
        if (m_app->gameOver()) {
            stop();
            return;
        }
        steps += 1;
        if (maxMoves >= 0 && steps > maxMoves) {
            stop("TAS: достигнут лимит ходов (" + std::to_string(maxMoves) + ").");
            return;
        }
        if (steps > TAS_MAX_STEPS) {
            stop("TAS: защитный лимит шагов (" + std::to_string(TAS_MAX_STEPS) + ").");
            return;
        }

        auto state = std::make_pair(hashCellSet(m_app->revealed()), hashCellSet(m_app->flags()));
        for (const auto& prev : history) {
            if (prev == state) {
                stop("TAS: зацикливание — остановлен.");
                return;
            }
        }
        if (history.size() >= TAS_HISTORY) history.pop_front();
        history.push_back(state);

        Plan plan;
        try {
            plan = makePlan();
        } catch (const std::exception& exc) {
            stop(std::string("TAS: ошибка — ") + exc.what());
            return;
        }

        if (!plan.valid || plan.targets.empty()) {
            stop();
            return;
        }

        primary.clear();
        for (const auto& c : plan.targets) primary.insert(c);

        highlight = prevTargets;
        for (const auto& c : primary) highlight.insert(c);

        m_app->requestBoardRedraw();
        m_pendingPlan = std::move(plan);
        m_phase = Phase::WaitApply;
        m_timer = TAS_STEP_SECONDS;
    }

    void applyPendingPlan() {
        if (!running) return;
        CellSet before = m_app->revealed();
        for (const auto& f : m_app->flags()) before.insert(f);

        for (const auto& c : m_pendingPlan.openList) {
            if (m_app->revealed().count(c) || m_app->flags().count(c)) continue;
            m_app->openCell(c.r, c.c, false);
            if (m_app->gameOver()) break;
        }

        if (!m_app->gameOver()) {
            for (const auto& c : m_pendingPlan.flagList) {
                if (m_app->revealed().count(c) || m_app->flags().count(c)) continue;
                if (static_cast<int>(m_app->flags().size()) >= m_app->mineTotal()) break;
                m_app->toggleFlag(c.r, c.c, false);
            }
        }

        std::vector<Cell> newly;
        for (const auto& c : m_app->revealed()) {
            if (!before.count(c)) newly.push_back(c);
        }
        for (const auto& c : m_app->flags()) {
            if (!before.count(c)) newly.push_back(c);
        }

        highlight = prevTargets;
        for (const auto& c : primary) highlight.insert(c);
        if (newly.size() <= 100) {
            for (const auto& c : newly) highlight.insert(c);
        }

        prevTargets.clear();
        for (const auto& c : m_pendingPlan.targets) prevTargets.insert(c);

        m_app->requestBoardRedraw();

        if (m_app->gameOver()) {
            stop();
            return;
        }

        m_phase = Phase::WaitNextStep;
        m_timer = TAS_STEP_SECONDS;
    }

    Plan makePlan() {
        Plan out;
        if (static_cast<int>(m_app->flags().size()) > m_app->mineTotal()) {
            throw std::runtime_error("флажков больше, чем мин");
        }

        if (m_app->firstClick()) {
            Cell start = m_app->infiniteMode()
                ? Cell{0, 0}
                : Cell{m_app->rows() / 2, m_app->cols() / 2};
            out.targets = {start};
            out.openList = {start};
            out.valid = true;
            return out;
        }

        auto constraints = buildConstraints();
        CellSet safe, mines;
        if (deduce(constraints, safe, mines)) {
            if (!safe.empty() || !mines.empty()) {
                for (const auto& c : safe) {
                    if (m_app->revealed().count(c) || m_app->flags().count(c) || m_app->isBlocked(c.r, c.c))
                        continue;
                    if (static_cast<int>(out.openList.size()) >= TAS_MAX_OPENS_PER_STEP) break;
                    out.openList.push_back(c);
                }
                for (const auto& c : mines) {
                    if (m_app->revealed().count(c) || m_app->flags().count(c) || m_app->isBlocked(c.r, c.c))
                        continue;
                    if (static_cast<int>(out.flagList.size()) >= TAS_MAX_FLAGS_PER_STEP) break;
                    if (static_cast<int>(m_app->flags().size() + out.flagList.size()) >= m_app->mineTotal())
                        break;
                    out.flagList.push_back(c);
                }
                CellSet tset;
                for (const auto& c : out.openList) tset.insert(c);
                for (const auto& c : out.flagList) tset.insert(c);
                if (!tset.empty()) {
                    out.targets.assign(tset.begin(), tset.end());
                    out.valid = true;
                    return out;
                }
            }
        }

        Cell guess{};
        if (!pickGuess(constraints, guess)) {
            return out;
        }
        if (m_app->revealed().count(guess) || m_app->flags().count(guess) || m_app->isBlocked(guess.r, guess.c)) {
            return out;
        }
        out.targets = {guess};
        out.openList = {guess};
        out.valid = true;
        return out;
    }

    std::vector<Constraint> buildConstraints() {
        const auto& revealed = m_app->revealed();
        const auto& flagsSet = m_app->flags();
        std::vector<Constraint> out;

        for (const auto& idx : revealed) {
            int nflags = 0;
            std::vector<Cell> unknown;
            for (const auto& n : m_app->neighbors(idx.r, idx.c)) {
                if (revealed.count(n)) continue;
                if (flagsSet.count(n)) nflags += 1;
                else unknown.push_back(n);
            }
            if (unknown.empty()) continue;
            int n = m_app->mineCount(idx.r, idx.c);
            if (n <= 0) continue;
            int rem = n - nflags;
            if (0 <= rem && rem <= static_cast<int>(unknown.size())) {
                std::sort(unknown.begin(), unknown.end());
                unknown.erase(std::unique(unknown.begin(), unknown.end()), unknown.end());
                out.push_back(Constraint{std::move(unknown), rem});
            }
        }
        return out;
    }

    static bool isSubsetSorted(const std::vector<Cell>& sub, const std::vector<Cell>& sup) {
        if (sub.size() >= sup.size()) return false;
        return std::includes(sup.begin(), sup.end(), sub.begin(), sub.end());
    }

    static std::vector<Cell> diffSorted(const std::vector<Cell>& sup, const std::vector<Cell>& sub) {
        std::vector<Cell> diff;
        diff.reserve(sup.size() - sub.size());
        std::set_difference(sup.begin(), sup.end(), sub.begin(), sub.end(), std::back_inserter(diff));
        return diff;
    }

    bool deduce(std::vector<Constraint> constraints, CellSet& safe, CellSet& mines) {
        safe.clear();
        mines.clear();

        while (true) {
            bool changed = false;
            std::map<std::vector<Cell>, int> reduced;

            for (const auto& con : constraints) {
                std::vector<Cell> newCells;
                int knownMines = 0;
                for (const auto& c : con.cells) {
                    if (mines.count(c)) {
                        knownMines += 1;
                    } else if (!safe.count(c)) {
                        newCells.push_back(c);
                    }
                }
                if (newCells.empty()) {
                    if (knownMines != con.rem) return false;
                    continue;
                }
                int newRem = con.rem - knownMines;
                if (newRem < 0 || newRem > static_cast<int>(newCells.size())) return false;

                auto it = reduced.find(newCells);
                if (it != reduced.end()) {
                    if (it->second != newRem) return false;
                } else {
                    reduced.emplace(std::move(newCells), newRem);
                }
            }

            std::vector<Constraint> items;
            items.reserve(reduced.size());
            for (auto& kv : reduced) {
                items.push_back(Constraint{kv.first, kv.second});
            }

            for (const auto& it : items) {
                if (it.rem == 0) {
                    for (const auto& c : it.cells) {
                        if (!safe.count(c) && !mines.count(c)) {
                            safe.insert(c);
                            changed = true;
                        }
                    }
                } else if (it.rem == static_cast<int>(it.cells.size())) {
                    for (const auto& c : it.cells) {
                        if (!mines.count(c) && !safe.count(c)) {
                            mines.insert(c);
                            changed = true;
                        }
                    }
                }
            }

            int n = static_cast<int>(items.size());
            if (n <= TAS_SUBSET_LIMIT) {
                for (int i = 0; i < n; ++i) {
                    const auto& ca = items[i].cells;
                    int ra = items[i].rem;
                    for (int j = 0; j < n; ++j) {
                        if (i == j) continue;
                        const auto& cb = items[j].cells;
                        int rb = items[j].rem;
                        if (!isSubsetSorted(ca, cb)) continue;
                        auto diff = diffSorted(cb, ca);
                        int d = rb - ra;
                        if (d == 0) {
                            for (const auto& c : diff) {
                                if (!safe.count(c) && !mines.count(c)) {
                                    safe.insert(c);
                                    changed = true;
                                }
                            }
                        } else if (d == static_cast<int>(diff.size())) {
                            for (const auto& c : diff) {
                                if (!mines.count(c) && !safe.count(c)) {
                                    mines.insert(c);
                                    changed = true;
                                }
                            }
                        }
                    }
                }
            }

            if (!changed) break;
            constraints = std::move(items);
        }
        return true;
    }

    struct CompSol {
        double ways = 0.0;
        CellMap<double> cellWays;
    };

    bool pickGuess(const std::vector<Constraint>& constraints, Cell& outTarget) {
        const auto& revealed = m_app->revealed();
        const auto& flags = m_app->flags();

        CellSet frontier;
        for (const auto& rc : revealed) {
            for (const auto& n : m_app->neighbors(rc.r, rc.c)) {
                if (!revealed.count(n) && !flags.count(n)) {
                    frontier.insert(n);
                }
            }
        }

        int offFrontier = 0;
        int minesLeft = 0;
        if (m_app->infiniteMode()) {
            offFrontier = 50;
            int totalGenCells = std::max(1, static_cast<int>(m_app->generatedChunks().size()) * 100);
            double density = static_cast<double>(m_app->mines().size()) / static_cast<double>(totalGenCells);
            minesLeft = std::max(1, static_cast<int>(offFrontier * density));
        } else {
            offFrontier = m_app->rows() * m_app->cols()
                        - static_cast<int>(revealed.size())
                        - static_cast<int>(flags.size())
                        - static_cast<int>(frontier.size());
            minesLeft = m_app->mineTotal() - static_cast<int>(flags.size());
        }

        if (minesLeft <= 0) return false;

        if (frontier.empty()) {
            if (m_app->infiniteMode()) {
                for (const auto& rc : revealed) {
                    for (const auto& n : m_app->neighbors(rc.r, rc.c)) {
                        if (!revealed.count(n) && !flags.count(n) && !m_app->isBlocked(n.r, n.c)) {
                            outTarget = n;
                            return true;
                        }
                    }
                }
                return false;
            } else {
                std::vector<Cell> cells;
                for (int r = 0; r < m_app->rows(); ++r) {
                    for (int c = 0; c < m_app->cols(); ++c) {
                        Cell cell{r, c};
                        if (!revealed.count(cell) && !flags.count(cell) && !m_app->isBlocked(r, c)) {
                            cells.push_back(cell);
                        }
                    }
                }
                if (cells.empty()) return false;
                std::uniform_int_distribution<size_t> dist(0, cells.size() - 1);
                outTarget = cells[dist(m_rng)];
                return true;
            }
        }

        std::vector<Cell> flist(frontier.begin(), frontier.end());
        CellMap<std::vector<Cell>> adj;
        for (const auto& c : flist) {
            auto& vec = adj[c];
            for (const auto& n : m_app->neighbors(c.r, c.c)) {
                if (frontier.count(n)) vec.push_back(n);
            }
        }

        CellSet seen;
        std::vector<std::vector<Cell>> components;
        for (const auto& c : flist) {
            if (seen.count(c)) continue;
            std::vector<Cell> stack = {c};
            std::vector<Cell> comp;
            seen.insert(c);
            while (!stack.empty()) {
                Cell cur = stack.back();
                stack.pop_back();
                comp.push_back(cur);
                for (const auto& nb : adj[cur]) {
                    if (!seen.count(nb)) {
                        seen.insert(nb);
                        stack.push_back(nb);
                    }
                }
            }
            components.push_back(std::move(comp));
        }

        CellMap<int> compOf;
        for (int i = 0; i < static_cast<int>(components.size()); ++i) {
            for (const auto& c : components[i]) compOf[c] = i;
        }

        std::vector<std::vector<Constraint>> compCons(components.size());
        for (const auto& con : constraints) {
            int cid = -1;
            bool mixed = false;
            for (const auto& c : con.cells) {
                auto it = compOf.find(c);
                if (it == compOf.end()) { mixed = true; break; }
                if (cid == -1) cid = it->second;
                else if (cid != it->second) { mixed = true; break; }
            }
            if (!mixed && cid >= 0) {
                compCons[cid].push_back(con);
            }
        }

        std::vector<std::map<int, CompSol>> compSols;
        compSols.reserve(components.size());
        for (size_t ci = 0; ci < components.size(); ++ci) {
            std::map<int, CompSol> sols;
            if (!enumerateComponent(components[ci], compCons[ci], sols) || sols.empty()) {
                return fallbackGuess(frontier, outTarget);
            }
            compSols.push_back(std::move(sols));
        }

        int maxNeed = (offFrontier > 0) ? std::min(minesLeft, offFrontier) : 0;
        std::vector<double> offWays(maxNeed + 1, 0.0);
        for (int n = 0; n <= maxNeed; ++n) {
            offWays[n] = (offFrontier > 0) ? combDouble(offFrontier, n) : (n == 0 ? 1.0 : 0.0);
        }
        auto waysOff = [&](int need) -> double {
            return (0 <= need && need <= maxNeed) ? offWays[need] : 0.0;
        };

        size_t nComp = compSols.size();
        std::vector<std::map<int, double>> prefix(nComp + 1);
        prefix[0][0] = 1.0;
        for (size_t ci = 0; ci < nComp; ++ci) {
            for (const auto& sw : prefix[ci]) {
                for (const auto& kv : compSols[ci]) {
                    prefix[ci + 1][sw.first + kv.first] += sw.second * kv.second.ways;
                }
            }
        }

        std::vector<std::map<int, double>> suffix(nComp + 1);
        suffix[nComp][0] = 1.0;
        for (int ci = static_cast<int>(nComp) - 1; ci >= 0; --ci) {
            for (const auto& sw : suffix[ci + 1]) {
                for (const auto& kv : compSols[ci]) {
                    suffix[ci][sw.first + kv.first] += sw.second * kv.second.ways;
                }
            }
        }

        Cell bestCell{};
        bool hasBest = false;
        double bestP = 2.0;

        for (size_t ci = 0; ci < nComp; ++ci) {
            const auto& perK = compSols[ci];
            std::map<int, double> cw;
            for (const auto& sw : prefix[ci]) {
                for (const auto& tv : suffix[ci + 1]) {
                    cw[sw.first + tv.first] += sw.second * tv.second;
                }
            }

            double denom = 0.0;
            CellMap<double> num;
            for (const auto& kv : perK) {
                int k = kv.first;
                const CompSol& cs = kv.second;
                int need = minesLeft - k;
                double rw = 0.0;
                for (const auto& sw : cw) {
                    double wo = waysOff(need - sw.first);
                    if (wo > 0.0) rw += sw.second * wo;
                }
                if (rw <= 0.0) continue;
                denom += cs.ways * rw;
                for (const auto& cc : cs.cellWays) {
                    num[cc.first] += cc.second * rw;
                }
            }
            if (denom <= 0.0) continue;

            for (const auto& c : components[ci]) {
                double p = num[c] / denom;
                if (p < bestP && !m_app->isBlocked(c.r, c.c)) {
                    bestP = p;
                    bestCell = c;
                    hasBest = true;
                }
            }
        }

        if (offFrontier > 0) {
            const auto& totalW = prefix[nComp];
            double numOff = 0.0, denOff = 0.0;
            for (const auto& sw : totalW) {
                int need = minesLeft - sw.first;
                double wo = waysOff(need);
                if (wo > 0.0) {
                    denOff += sw.second * wo;
                    numOff += sw.second * wo * (static_cast<double>(need) / static_cast<double>(offFrontier));
                }
            }
            double pOff = (denOff > 0.0) ? (numOff / denOff) : 1.0;
            if (pOff < bestP) {
                if (m_app->infiniteMode()) {
                    for (const auto& rc : revealed) {
                        for (const auto& n : m_app->neighbors(rc.r, rc.c)) {
                            if (!revealed.count(n) && !flags.count(n) && !m_app->isBlocked(n.r, n.c)) {
                                outTarget = n;
                                return true;
                            }
                        }
                    }
                } else {
                    for (int r = 0; r < m_app->rows(); ++r) {
                        for (int c = 0; c < m_app->cols(); ++c) {
                            Cell cell{r, c};
                            if (!revealed.count(cell) && !flags.count(cell) &&
                                !frontier.count(cell) && !m_app->isBlocked(r, c)) {
                                outTarget = cell;
                                return true;
                            }
                        }
                    }
                }
            }
        }

        if (!hasBest) {
            return fallbackGuess(frontier, outTarget);
        }
        outTarget = bestCell;
        return true;
    }

    bool fallbackGuess(const CellSet& frontier, Cell& outTarget) {
        std::vector<Cell> valid;
        for (const auto& c : frontier) {
            if (!m_app->isBlocked(c.r, c.c)) valid.push_back(c);
        }
        if (valid.empty()) return false;
        std::uniform_int_distribution<size_t> dist(0, valid.size() - 1);
        outTarget = valid[dist(m_rng)];
        return true;
    }

    bool enumerateComponent(const std::vector<Cell>& comp,
                            const std::vector<Constraint>& constraints,
                            std::map<int, CompSol>& outPerK) {
        int n = static_cast<int>(comp.size());
        if (n == 0) return true;
        if (n > TAS_MAX_COMPONENT) return false;

        CellSet compSet(comp.begin(), comp.end());
        CellMap<int> pos;
        for (int i = 0; i < n; ++i) pos[comp[i]] = i;

        std::vector<std::pair<uint32_t, int>> cons;
        for (const auto& con : constraints) {
            if (con.cells.empty()) continue;
            bool allIn = true;
            uint32_t mask = 0;
            for (const auto& c : con.cells) {
                auto it = pos.find(c);
                if (it == pos.end()) { allIn = false; break; }
                mask |= (1u << it->second);
            }
            if (allIn) cons.emplace_back(mask, con.rem);
        }

        if (cons.empty()) {
            for (int k = 0; k <= n; ++k) {
                CompSol cs;
                cs.ways = combDouble(n, k);
                if (k > 0) {
                    double cw = combDouble(n - 1, k - 1);
                    for (const auto& c : comp) cs.cellWays[c] = cw;
                }
                outPerK[k] = std::move(cs);
            }
            return true;
        }

        std::vector<uint32_t> fullBits(n + 1, 0);
        for (int idx = 0; idx <= n; ++idx) {
            fullBits[idx] = (idx == 32) ? 0xFFFFFFFFu : ((1u << idx) - 1u);
        }

        int totalSolutions = 0;
        int nodes = 0;
        bool limitHit = false;

        auto check = [&](uint32_t mask, int idx) -> bool {
            uint32_t full = fullBits[idx];
            for (const auto& cm : cons) {
                uint32_t cmask = cm.first;
                int rem = cm.second;
                int known = popcount32(cmask & full);
                int mines = popcount32(cmask & mask);
                int unknown = popcount32(cmask) - known;
                if (mines > rem || mines + unknown < rem) return false;
            }
            return true;
        };

        std::function<void(int, uint32_t)> bt = [&](int i, uint32_t mask) {
            nodes += 1;
            if (limitHit || nodes > TAS_NODE_LIMIT) {
                limitHit = true;
                return;
            }
            if (!check(mask, i)) return;
            if (i == n) {
                int k = popcount32(mask);
                auto& entry = outPerK[k];
                entry.ways += 1.0;
                totalSolutions += 1;
                uint32_t m = mask;
                while (m) {
                    uint32_t low = m & (~m + 1u);
                    int j = bitLength32(low) - 1;
                    entry.cellWays[comp[j]] += 1.0;
                    m ^= low;
                }
                if (totalSolutions > TAS_ENUM_LIMIT) {
                    limitHit = true;
                }
                return;
            }
            bt(i + 1, mask | (1u << i));
            if (!limitHit) bt(i + 1, mask);
        };

        bt(0, 0u);
        return !limitHit;
    }
};

// =====================================================================
// [РАЗДЕЛ 6] BOARDVIEW — ОТРИСОВКА ПОЛЯ И ВВОД
// =====================================================================

class BoardView {
public:
    explicit BoardView(IGameController* game) : m_game(game) {}

    RectF bounds{};
    AnimOverlay overlay;

    void resetForNewGame() {
        m_didFit = false;
        m_panX = 0.0f;
        m_panY = 0.0f;
        m_prevRevealed.clear();
        m_prevFlags.clear();
        m_cachedFog.clear();
        m_fogDirty = true;
        overlay.clear();
    }

    void requestRedraw() {
        const auto& rev = m_game->revealed();
        const auto& flg = m_game->flags();

        std::vector<Cell> newRevealed;
        for (const auto& c : rev) {
            if (!m_prevRevealed.count(c)) newRevealed.push_back(c);
        }
        std::vector<Cell> newFlags;
        for (const auto& c : flg) {
            if (!m_prevFlags.count(c)) newFlags.push_back(c);
        }
        m_prevRevealed = rev;
        m_prevFlags = flg;
        m_fogDirty = true;

        if (!newRevealed.empty() && !newFlags.empty()) {
            std::vector<Cell> both = newRevealed;
            both.insert(both.end(), newFlags.begin(), newFlags.end());
            overlay.flashCells(both, 0.22);
        } else if (!newRevealed.empty()) {
            double dur = (newRevealed.size() == 1) ? 0.20 : 0.25;
            overlay.flashCells(newRevealed, dur);
        } else if (!newFlags.empty()) {
            overlay.flashCells(newFlags, 0.20);
        }
    }

    void fitView() {
        if (bounds.w <= 0.0f || bounds.h <= 0.0f) return;
        float base = dp(CELL_BASE);
        float gap = cellGap();
        float step = base + gap;

        updateBoundsRange();
        if (m_baseBw <= 0.0f || m_baseBh <= 0.0f) return;

        float sx = (bounds.w - dp(20.0f)) / m_baseBw;
        float sy = (bounds.h - dp(20.0f)) / m_baseBh;
        float z = std::clamp(std::min(sx, sy), 0.3f, 2.5f);
        m_game->setZoom(z);

        if (m_game->infiniteMode() && (!m_game->revealed().empty() || !m_game->flags().empty())) {
            int minR = 1e9, maxR = -1e9, minC = 1e9, maxC = -1e9;
            for (const auto& c : m_game->revealed()) {
                minR = std::min(minR, c.r); maxR = std::max(maxR, c.r);
                minC = std::min(minC, c.c); maxC = std::max(maxC, c.c);
            }
            for (const auto& c : m_game->flags()) {
                minR = std::min(minR, c.r); maxR = std::max(maxR, c.r);
                minC = std::min(minC, c.c); maxC = std::max(maxC, c.c);
            }
            float cr = (minR + maxR) * 0.5f;
            float cc = (minC + maxC) * 0.5f;
            m_panX = -z * cc * step;
            m_panY = -z * cr * step;
        } else {
            m_panX = 0.0f;
            m_panY = 0.0f;
        }
        m_fogDirty = true;
    }

    void centerOnChunk(int chunkR = 0, int chunkC = 0) {
        if (!m_game->infiniteMode()) {
            m_panX = 0.0f;
            m_panY = 0.0f;
        } else {
            float step = dp(CELL_BASE) + cellGap();
            float cr = chunkR * 10.0f + 4.5f;
            float cc = chunkC * 10.0f + 4.5f;
            m_panX = -m_game->zoom() * cc * step;
            m_panY = -m_game->zoom() * cr * step;
        }
        m_lastPanMove = 0.0;
        m_fogDirty = true;
    }

    void update(double dt) {
        overlay.update(dt);
        if (!m_didFit && bounds.w > dp(200.0f) && bounds.h > dp(200.0f)) {
            m_didFit = true;
            fitView();
        }
        if (m_activeTouches.empty() && m_lastPanMove > 0.0) {
            if (nowSeconds() - m_lastPanMove > 0.05) {
                m_lastPanMove = 0.0;
                m_fogDirty = true;
            }
        }
        double now = nowSeconds();
        for (auto& kv : m_touchStart) {
            TouchState& st = kv.second;
            if (!st.cancelled && !st.longTriggered && st.hasCell && !st.rightButton) {
                if (now - st.downTime >= 0.25) {
                    st.longTriggered = true;
                    m_game->toggleFlag(st.cell.r, st.cell.c, true);
                }
            }
        }
    }

    void onTouchDown(int64_t uid, float x, float y, bool rightButton = false) {
        if (!bounds.contains(x, y)) return;
        m_activeTouches[uid] = SDL_FPoint{x, y};

        if (m_activeTouches.size() >= 2) {
            if (!m_inPinch) {
                m_inPinch = true;
                m_pinchBaseDist = pinchDist();
                m_pinchBaseZoom = m_game->zoom();
                for (auto& kv : m_touchStart) kv.second.cancelled = true;
                m_panRef.clear();
            }
            return;
        }

        Cell cell{};
        bool hasCell = cellAt(x, y, cell);
        TouchState st;
        st.startX = x;
        st.startY = y;
        st.cell = cell;
        st.hasCell = hasCell;
        st.rightButton = rightButton;
        st.downTime = nowSeconds();
        m_touchStart[uid] = st;
    }

    void onTouchMove(int64_t uid, float x, float y) {
        auto itAct = m_activeTouches.find(uid);
        if (itAct == m_activeTouches.end()) return;
        itAct->second = SDL_FPoint{x, y};

        if (m_inPinch && m_activeTouches.size() >= 2) {
            m_lastPanMove = nowSeconds();
            float d = pinchDist();
            if (m_pinchBaseDist <= 0.0f) return;
            float target = std::clamp(m_pinchBaseZoom * d / m_pinchBaseDist, 0.3f, 3.0f);
            float cur = m_game->zoom();
            if (target > cur * 1.4f) target = cur * 1.4f;
            else if (target < cur / 1.4f) target = cur / 1.4f;
            if (std::abs(target - cur) < 1e-3f) return;

            SDL_FPoint center = pinchCenter();
            float tx, ty, s;
            computeTransform(tx, ty, s);
            float wx = (center.x - tx) / cur;
            float wy = (center.y - ty) / cur;

            m_game->setZoom(target);
            float txNew = center.x - wx * target;
            float tyNew = center.y - wy * target;
            m_panX = txNew - (bounds.x + bounds.w * 0.5f) + m_originX * target;
            m_panY = tyNew - (bounds.y + bounds.h * 0.5f) + m_originY * target;
            m_fogDirty = true;
            return;
        }

        auto itSt = m_touchStart.find(uid);
        if (itSt == m_touchStart.end()) return;
        TouchState& st = itSt->second;
        float dx = x - st.startX;
        float dy = y - st.startY;
        float thresh = dp(20.0f);
        if (!st.cancelled && (dx * dx + dy * dy > thresh * thresh)) {
            st.cancelled = true;
            m_panRef[uid] = SDL_FPoint{x, y};
        }
        if (st.cancelled) {
            auto itRef = m_panRef.find(uid);
            if (itRef != m_panRef.end()) {
                m_lastPanMove = nowSeconds();
                m_panX += x - itRef->second.x;
                m_panY += y - itRef->second.y;
                itRef->second = SDL_FPoint{x, y};
                m_fogDirty = true;
            }
        }
    }

    void onTouchUp(int64_t uid, float x, float y) {
        m_activeTouches.erase(uid);
        m_panRef.erase(uid);

        if (m_activeTouches.empty() && m_lastPanMove > 0.0) {
            m_lastPanMove = nowSeconds();
        }
        if (m_inPinch) {
            if (m_activeTouches.size() < 2) m_inPinch = false;
            m_touchStart.erase(uid);
            return;
        }

        auto itSt = m_touchStart.find(uid);
        if (itSt == m_touchStart.end()) return;
        TouchState st = itSt->second;
        m_touchStart.erase(uid);

        if (st.cancelled || st.longTriggered) return;
        float dx = x - st.startX;
        float dy = y - st.startY;
        float thresh = dp(20.0f);
        if (dx * dx + dy * dy <= thresh * thresh && st.hasCell) {
            if (st.rightButton) {
                m_game->toggleFlag(st.cell.r, st.cell.c, true);
            } else {
                m_game->tapCell(st.cell.r, st.cell.c);
            }
        }
    }

    void render(SDL_Renderer* r) {
        if (bounds.w <= 0.0f || bounds.h <= 0.0f) return;

        SDL_Rect clip = bounds.toSDLInt();
        SDL_RenderSetClipRect(r, &clip);

        bool gameOverDark = m_game->infiniteMode() && m_game->gameOver() &&
                            !m_game->won() && m_game->hardcoreMode();
        fillRect(r, bounds, gameOverDark ? DARK_DEAD : ColorRGBA::fromFloat(0.11f, 0.14f, 0.20f, 1.0f));

        updateBoundsRange();
        float tx, ty, s;
        computeTransform(tx, ty, s);

        float base = dp(CELL_BASE);
        float gap = cellGap();
        float step = base + gap;

        if (m_game->infiniteMode()) {
            if (m_fogDirty) {
                computeFog();
                m_fogDirty = false;
            }
            drawInfinite(r, tx, ty, s, base, gap, step);
        } else {
            drawStandard(r, tx, ty, s, base, gap, step);
        }

        if (!overlay.cells.empty() && overlay.alpha > 0.01f) {
            float rad = std::max(dp(1.5f), std::min(dp(3.0f), base * 0.09f)) * s;
            ColorRGBA fc{overlay.color.r, overlay.color.g, overlay.color.b,
                         static_cast<Uint8>(overlay.alpha * 255.0f)};
            for (const auto& cell : overlay.cells) {
                float sx = tx + cell.c * step * s;
                float sy = ty + cell.r * step * s;
                float sw = base * s;
                fillRoundedRect(r, {sx, sy, sw, sw}, rad, fc);
            }
        }

        if (m_game->tasUsed()) {
            g_fonts.drawTextCentered("TAS", bounds, static_cast<int>(dp(110.0f)),
                                     ColorRGBA::fromFloat(1.0f, 0.0f, 0.0f, 0.35f));
        }

        SDL_RenderSetClipRect(r, nullptr);
    }

private:
    struct TouchState {
        float startX = 0, startY = 0;
        Cell cell{};
        bool hasCell = false;
        bool rightButton = false;
        bool longTriggered = false;
        bool cancelled = false;
        double downTime = 0.0;
    };

    IGameController* m_game = nullptr;
    float m_panX = 0.0f;
    float m_panY = 0.0f;
    float m_originX = 0.0f;
    float m_originY = 0.0f;
    float m_baseBw = 0.0f;
    float m_baseBh = 0.0f;
    int m_minR = 0, m_maxR = 0, m_minC = 0, m_maxC = 0;
    bool m_didFit = false;
    double m_lastPanMove = 0.0;

    std::unordered_map<int64_t, SDL_FPoint> m_activeTouches;
    std::unordered_map<int64_t, TouchState> m_touchStart;
    std::unordered_map<int64_t, SDL_FPoint> m_panRef;
    bool m_inPinch = false;
    float m_pinchBaseDist = 0.0f;
    float m_pinchBaseZoom = 1.0f;

    CellSet m_prevRevealed;
    CellSet m_prevFlags;
    CellMap<int> m_cachedFog;
    bool m_fogDirty = true;

    void computeTransform(float& tx, float& ty, float& s) const {
        s = std::max(m_game->zoom(), 0.01f);
        tx = bounds.x + bounds.w * 0.5f + m_panX - m_originX * s;
        ty = bounds.y + bounds.h * 0.5f + m_panY - m_originY * s;
    }

    void updateBoundsRange() {
        float base = dp(CELL_BASE);
        float gap = cellGap();
        float step = base + gap;

        if (m_game->infiniteMode()) {
            m_originX = 0.0f;
            m_originY = 0.0f;
            float tx, ty, s;
            computeTransform(tx, ty, s);
            int vminC = static_cast<int>(std::floor((bounds.x - tx - s * base) / (s * step)));
            int vmaxC = static_cast<int>(std::ceil((bounds.x + bounds.w - tx) / (s * step)));
            int vminR = static_cast<int>(std::floor((bounds.y - ty - s * base) / (s * step)));
            int vmaxR = static_cast<int>(std::ceil((bounds.y + bounds.h - ty) / (s * step)));

            if (vmaxR - vminR > 150) {
                int cr = (vminR + vmaxR) / 2;
                vminR = cr - 75; vmaxR = cr + 75;
            }
            if (vmaxC - vminC > 150) {
                int cc = (vminC + vmaxC) / 2;
                vminC = cc - 75; vmaxC = cc + 75;
            }
            m_minR = vminR - 2; m_maxR = vmaxR + 2;
            m_minC = vminC - 2; m_maxC = vmaxC + 2;
            m_baseBw = (m_maxC - m_minC + 1) * step;
            m_baseBh = (m_maxR - m_minR + 1) * step;
        } else {
            m_minR = 0; m_maxR = m_game->rows() - 1;
            m_minC = 0; m_maxC = m_game->cols() - 1;
            m_originX = (m_game->cols() - 1) * 0.5f * step;
            m_originY = (m_game->rows() - 1) * 0.5f * step;
            m_baseBw = m_game->cols() * base + (m_game->cols() - 1) * gap;
            m_baseBh = m_game->rows() * base + (m_game->rows() - 1) * gap;
        }
    }

    bool cellAt(float px, float py, Cell& out) const {
        float tx, ty, s;
        computeTransform(tx, ty, s);
        float step = dp(CELL_BASE) + cellGap();
        int row = static_cast<int>(std::floor((py - ty) / (s * step)));
        int col = static_cast<int>(std::floor((px - tx) / (s * step)));
        if (!m_game->infiniteMode()) {
            if (row < 0 || row >= m_game->rows() || col < 0 || col >= m_game->cols()) {
                return false;
            }
        }
        out = Cell{row, col};
        return true;
    }

    float pinchDist() const {
        if (m_activeTouches.size() < 2) return 1.0f;
        auto it = m_activeTouches.begin();
        SDL_FPoint p1 = it->second; ++it;
        SDL_FPoint p2 = it->second;
        float dx = p1.x - p2.x, dy = p1.y - p2.y;
        return std::max(1.0f, std::sqrt(dx * dx + dy * dy));
    }

    SDL_FPoint pinchCenter() const {
        if (m_activeTouches.size() < 2) return SDL_FPoint{0, 0};
        auto it = m_activeTouches.begin();
        SDL_FPoint p1 = it->second; ++it;
        SDL_FPoint p2 = it->second;
        return SDL_FPoint{(p1.x + p2.x) * 0.5f, (p1.y + p2.y) * 0.5f};
    }

    void computeFog() {
        m_cachedFog.clear();
        if (!m_game->infiniteMode() || m_game->revealed().empty()) return;

        int eminR = m_minR - 3, emaxR = m_maxR + 3;
        int eminC = m_minC - 3, emaxC = m_maxC + 3;

        struct Node { int r, c, d; };
        std::deque<Node> q;
        for (const auto& cell : m_game->revealed()) {
            if (eminR <= cell.r && cell.r <= emaxR && eminC <= cell.c && cell.c <= emaxC) {
                m_cachedFog[cell] = 0;
                q.push_back(Node{cell.r, cell.c, 0});
            }
        }
        while (!q.empty()) {
            Node cur = q.front();
            q.pop_front();
            if (cur.d >= 3) continue;
            for (const auto& n : m_game->neighbors(cur.r, cur.c)) {
                if (eminR <= n.r && n.r <= emaxR && eminC <= n.c && n.c <= emaxC) {
                    if (!m_cachedFog.count(n) && !m_game->revealed().count(n)) {
                        m_cachedFog[n] = cur.d + 1;
                        q.push_back(Node{n.r, n.c, cur.d + 1});
                    }
                }
            }
        }
    }

    void drawMine(SDL_Renderer* r, float x, float y, float sz) const {
        float mx = x + sz * 0.5f;
        float my = y + sz * 0.5f;
        float rad = sz * 0.20f;
        float spike = rad * 1.7f;
        float lw = std::max(1.0f, dp(1.5f));

        ColorRGBA spikeCol = ColorRGBA::fromFloat(0.16f, 0.16f, 0.20f, 1.0f);
        drawThickLine(r, mx - spike, my - spike, mx + spike, my + spike, lw, spikeCol);
        drawThickLine(r, mx + spike, my - spike, mx - spike, my + spike, lw, spikeCol);
        drawThickLine(r, mx - spike, my, mx + spike, my, lw, spikeCol);
        drawThickLine(r, mx, my - spike, mx, my + spike, lw, spikeCol);

        fillCircle(r, mx, my, rad, ColorRGBA::fromFloat(0.18f, 0.18f, 0.22f, 1.0f));
        fillCircle(r, mx - rad * 0.30f, my - rad * 0.30f, rad * 0.25f,
                   ColorRGBA::fromFloat(0.55f, 0.55f, 0.60f, 1.0f));
    }

    void drawFlag(SDL_Renderer* r, float x, float y, float sz) const {
        float poleX = x + sz * 0.40f;
        float topY = y + sz * 0.18f;
        float botY = y + sz * 0.84f;

        fillTriangle(r, poleX - sz * 0.10f, y + sz * 0.86f,
                     poleX + sz * 0.10f, y + sz * 0.86f,
                     poleX, y + sz * 0.78f,
                     ColorRGBA::fromFloat(0.20f, 0.18f, 0.15f, 1.0f));

        drawThickLine(r, poleX, botY, poleX, topY, std::max(1.0f, dp(1.8f)),
                      ColorRGBA::fromFloat(0.28f, 0.22f, 0.16f, 1.0f));

        fillTriangle(r, poleX, y + sz * 0.22f,
                     poleX + sz * 0.44f, y + sz * 0.36f,
                     poleX, y + sz * 0.50f,
                     ColorRGBA::fromFloat(0.88f, 0.18f, 0.28f, 1.0f));

        fillTriangle(r, poleX + sz * 0.02f, y + sz * 0.24f,
                     poleX + sz * 0.30f, y + sz * 0.34f,
                     poleX + sz * 0.02f, y + sz * 0.40f,
                     ColorRGBA::fromFloat(1.0f, 0.30f, 0.38f, 0.70f));
    }

    void drawQuestions(SDL_Renderer* r, float x, float y, float sz, const std::vector<int>& qList) const {
        int n = static_cast<int>(qList.size());
        if (n == 1) {
            int qIdx = qList[0];
            ColorRGBA qCol = QUESTION_COLORS[qIdx % 5];
            float rq = sz * 0.38f;
            float cx = x + sz * 0.5f;
            float cy = y + sz * 0.5f;
            fillCircle(r, cx, cy, rq, qCol);
            g_fonts.drawTextCentered("?", {x, y, sz, sz},
                                     std::max(10, static_cast<int>(sz * 0.48f)),
                                     ColorRGBA{25, 25, 25, 255});
        } else {
            float rq = sz * 0.22f;
            float offsetDist = sz * 0.18f;
            for (int i = 0; i < n; ++i) {
                double angle = i * (2.0 * M_PI / n) - M_PI * 0.5;
                float cx = x + sz * 0.5f + static_cast<float>(std::cos(angle)) * offsetDist;
                float cy = y + sz * 0.5f + static_cast<float>(std::sin(angle)) * offsetDist;
                ColorRGBA qCol = QUESTION_COLORS[qList[i] % 5];
                fillCircle(r, cx, cy, rq, qCol);
                g_fonts.drawTextCentered("?", {cx - rq, cy - rq, rq * 2.0f, rq * 2.0f},
                                         std::max(8, static_cast<int>(sz * 0.32f)),
                                         ColorRGBA{25, 25, 25, 255});
            }
        }
    }

    void drawCellNumber(SDL_Renderer* r, int n, float x, float y, float sz) const {
        if (n <= 0) return;
        auto it = NUMBER_COLORS.find(n);
        ColorRGBA col = (it != NUMBER_COLORS.end()) ? it->second : ColorRGBA{0, 0, 0, 255};
        g_fonts.drawTextCentered(std::to_string(n), {x, y, sz, sz},
                                 std::max(10, static_cast<int>(sz * 0.52f)), col);
    }

    void drawStandard(SDL_Renderer* r, float tx, float ty, float s, float base, float gap, float step) {
        bool panActive = (nowSeconds() - m_lastPanMove) < 0.2;
        float sw = base * s;
        float rad = std::max(dp(1.5f), std::min(dp(3.0f), base * 0.09f)) * s;

        const auto& revealed = m_game->revealed();
        const auto& flags = m_game->flags();
        const auto& questions = m_game->questionMarks();
        const auto& mines = m_game->mines();
        const auto& primary = m_game->tasPrimary();
        const auto& highlight = m_game->tasHighlight();
        bool gameOver = m_game->gameOver();
        bool won = m_game->won();

        for (int row = m_minR; row <= m_maxR; ++row) {
            float y = ty + row * step * s;
            if (y + sw < bounds.y || y > bounds.y + bounds.h) continue;
            for (int col = m_minC; col <= m_maxC; ++col) {
                float x = tx + col * step * s;
                if (x + sw < bounds.x || x > bounds.x + bounds.w) continue;

                Cell cell{row, col};
                if (revealed.count(cell)) {
                    ColorRGBA openBg = ColorRGBA::fromFloat(0.86f, 0.85f, 0.82f, 1.0f);
                    if (panActive) fillRect(r, {x, y, sw, sw}, openBg);
                    else fillRoundedRect(r, {x, y, sw, sw}, rad, openBg);

                    if (mines.count(cell)) {
                        drawMine(r, x, y, sw);
                    } else {
                        drawCellNumber(r, m_game->mineCount(row, col), x, y, sw);
                    }
                } else if (gameOver && !won) {
                    if (panActive) fillRect(r, {x, y, sw, sw}, DARK_DEAD);
                    else fillRoundedRect(r, {x, y, sw, sw}, rad, DARK_DEAD);

                    if (flags.count(cell)) {
                        drawFlag(r, x, y, sw);
                        ColorRGBA cross = ColorRGBA::fromFloat(0.95f, 0.15f, 0.15f, 0.90f);
                        drawThickLine(r, x + sw * 0.18f, y + sw * 0.18f, x + sw * 0.82f, y + sw * 0.82f, dp(2.0f), cross);
                        drawThickLine(r, x + sw * 0.82f, y + sw * 0.18f, x + sw * 0.18f, y + sw * 0.82f, dp(2.0f), cross);
                    } else if (mines.count(cell)) {
                        drawMine(r, x, y, sw);
                    } else {
                        drawCellNumber(r, m_game->mineCount(row, col), x, y, sw);
                    }
                } else {
                    ColorRGBA closedBg = ColorRGBA::fromFloat(0.30f, 0.38f, 0.48f, 1.0f);
                    if (panActive) {
                        fillRect(r, {x, y, sw, sw}, closedBg);
                    } else {
                        fillRoundedRect(r, {x, y, sw, sw}, rad, closedBg);
                        drawThickLine(r, x + sw * 0.20f, y + dp(1.2f), x + sw * 0.80f, y + dp(1.2f),
                                      dp(1.2f), ColorRGBA::fromFloat(0.46f, 0.55f, 0.68f, 0.65f));
                    }
                    if (flags.count(cell)) {
                        drawFlag(r, x, y, sw);
                    } else {
                        auto itQ = questions.find(cell);
                        if (itQ != questions.end()) {
                            drawQuestions(r, x, y, sw, itQ->second);
                        }
                    }
                }

                if (primary.count(cell)) {
                    fillRect(r, {x, y, sw, sw}, ColorRGBA::fromFloat(1.0f, 0.85f, 0.15f, 0.50f));
                } else if (highlight.count(cell)) {
                    fillRect(r, {x, y, sw, sw}, ColorRGBA::fromFloat(1.0f, 0.92f, 0.30f, 0.22f));
                }
            }
        }
    }

    void drawInfinite(SDL_Renderer* r, float tx, float ty, float s, float base, float gap, float step) {
        bool panActive = (nowSeconds() - m_lastPanMove) < 0.2;
        float sw = base * s;
        float rad = std::max(dp(1.5f), std::min(dp(3.0f), base * 0.09f)) * s;
        bool gameOverDark = m_game->gameOver() && !m_game->won() && m_game->hardcoreMode();

        const auto& revealed = m_game->revealed();
        const auto& flags = m_game->flags();
        const auto& questions = m_game->questionMarks();
        const auto& mines = m_game->mines();
        const auto& primary = m_game->tasPrimary();
        const auto& highlight = m_game->tasHighlight();

        if (!gameOverDark) {
            for (const auto& kv : m_cachedFog) {
                int dist = kv.second;
                if (dist <= 0 || dist > 3) continue;
                int row = kv.first.r, col = kv.first.c;
                if (row < m_minR || row > m_maxR || col < m_minC || col > m_maxC) continue;
                float x = tx + col * step * s;
                float y = ty + row * step * s;
                ColorRGBA fogCol = (dist == 1) ? ColorRGBA::fromFloat(0.24f, 0.30f, 0.39f, 1.0f)
                                 : (dist == 2) ? ColorRGBA::fromFloat(0.17f, 0.22f, 0.29f, 1.0f)
                                               : ColorRGBA::fromFloat(0.12f, 0.16f, 0.22f, 1.0f);
                if (panActive) fillRect(r, {x, y, sw, sw}, fogCol);
                else fillRoundedRect(r, {x, y, sw, sw}, rad, fogCol);
            }
        } else {
            for (const auto& m : mines) {
                if (m_minR <= m.r && m.r <= m_maxR && m_minC <= m.c && m.c <= m_maxC) {
                    drawMine(r, tx + m.c * step * s, ty + m.r * step * s, sw);
                }
            }
            for (const auto& f : flags) {
                if (m_minR <= f.r && f.r <= m_maxR && m_minC <= f.c && f.c <= m_maxC) {
                    float x = tx + f.c * step * s;
                    float y = ty + f.r * step * s;
                    drawFlag(r, x, y, sw);
                    ColorRGBA cross = ColorRGBA::fromFloat(0.95f, 0.15f, 0.15f, 0.90f);
                    drawThickLine(r, x + sw * 0.18f, y + sw * 0.18f, x + sw * 0.82f, y + sw * 0.82f, dp(2.0f), cross);
                    drawThickLine(r, x + sw * 0.82f, y + sw * 0.18f, x + sw * 0.18f, y + sw * 0.82f, dp(2.0f), cross);
                }
            }
            for (const auto& ch : m_game->generatedChunks()) {
                int bx = ch.c * 10, by = ch.r * 10;
                if (bx + 9 < m_minC || bx > m_maxC || by + 9 < m_minR || by > m_maxR) continue;
                for (int dr = 0; dr < 10; ++dr) {
                    int row = by + dr;
                    if (row < m_minR || row > m_maxR) continue;
                    for (int dc = 0; dc < 10; ++dc) {
                        int col = bx + dc;
                        if (col < m_minC || col > m_maxC) continue;
                        Cell cell{row, col};
                        if (!revealed.count(cell) && !flags.count(cell) && !mines.count(cell)) {
                            int n = 0;
                            for (const auto& nb : m_game->neighbors(row, col)) {
                                if (mines.count(nb)) ++n;
                            }
                            if (n > 0) {
                                drawCellNumber(r, n, tx + col * step * s, ty + row * step * s, sw);
                            }
                        }
                    }
                }
            }
        }

        for (const auto& cell : revealed) {
            if (cell.r < m_minR || cell.r > m_maxR || cell.c < m_minC || cell.c > m_maxC) continue;
            float x = tx + cell.c * step * s;
            float y = ty + cell.r * step * s;
            ColorRGBA openBg = ColorRGBA::fromFloat(0.86f, 0.85f, 0.82f, 1.0f);
            if (panActive) fillRect(r, {x, y, sw, sw}, openBg);
            else fillRoundedRect(r, {x, y, sw, sw}, rad, openBg);

            if (mines.count(cell)) drawMine(r, x, y, sw);
            else drawCellNumber(r, m_game->mineCount(cell.r, cell.c), x, y, sw);
        }

        if (!gameOverDark) {
            ColorRGBA closedBg = ColorRGBA::fromFloat(0.30f, 0.38f, 0.48f, 1.0f);
            for (const auto& cell : flags) {
                if (revealed.count(cell)) continue;
                if (cell.r < m_minR || cell.r > m_maxR || cell.c < m_minC || cell.c > m_maxC) continue;
                float x = tx + cell.c * step * s;
                float y = ty + cell.r * step * s;
                if (panActive) fillRect(r, {x, y, sw, sw}, closedBg);
                else fillRoundedRect(r, {x, y, sw, sw}, rad, closedBg);
                drawFlag(r, x, y, sw);
            }
            for (const auto& kv : questions) {
                const Cell& cell = kv.first;
                if (revealed.count(cell) || flags.count(cell)) continue;
                if (cell.r < m_minR || cell.r > m_maxR || cell.c < m_minC || cell.c > m_maxC) continue;
                float x = tx + cell.c * step * s;
                float y = ty + cell.r * step * s;
                if (panActive) fillRect(r, {x, y, sw, sw}, closedBg);
                else fillRoundedRect(r, {x, y, sw, sw}, rad, closedBg);
                drawQuestions(r, x, y, sw, kv.second);
            }
        }

        int minCr = floorDiv10(m_minR), maxCr = floorDiv10(m_maxR);
        int minCc = floorDiv10(m_minC), maxCc = floorDiv10(m_maxC);
        const auto& gen = m_game->generatedChunks();

        for (int cr = minCr; cr <= maxCr; ++cr) {
            for (int cc = minCc; cc <= maxCc; ++cc) {
                float bx = tx + cc * 10 * step * s;
                float by = ty + cr * 10 * step * s;
                float bw = (10 * step - gap) * s;
                float bh = (10 * step - gap) * s;

                if (!panActive && !gameOverDark) {
                    drawRectOutline(r, {bx, by, bw, bh},
                                    ColorRGBA::fromFloat(0.25f, 0.30f, 0.40f, 0.55f), dp(1.2f));
                }
                if (!gameOverDark && gen.count(Cell{cr, cc})) {
                    bool allResolved = true;
                    for (int dr = 0; dr < 10 && allResolved; ++dr) {
                        for (int dc = 0; dc < 10; ++dc) {
                            Cell cell{cr * 10 + dr, cc * 10 + dc};
                            if (!revealed.count(cell) && !flags.count(cell)) {
                                allResolved = false;
                                break;
                            }
                        }
                    }
                    if (allResolved) {
                        fillRect(r, {bx, by, bw, bh}, ColorRGBA::fromFloat(0.0f, 0.0f, 0.0f, 0.22f));
                    }
                }
            }
        }

        double now = unixSeconds();
        for (const auto& kv : m_game->blockedChunks()) {
            int rem = static_cast<int>(kv.second - now);
            if (rem > 0) {
                int cr = kv.first.r, cc = kv.first.c;
                float bx = tx + cc * 10 * step * s;
                float by = ty + cr * 10 * step * s;
                float bw = (10 * step - gap) * s;
                float bh = (10 * step - gap) * s;
                fillRect(r, {bx, by, bw, bh}, ColorRGBA::fromFloat(0.80f, 0.10f, 0.10f, 0.35f));
                if (!panActive) {
                    char tbuf[16];
                    std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d", rem / 60, rem % 60);
                    g_fonts.drawTextCentered(tbuf, {bx, by, bw, bh},
                                             std::max(14, static_cast<int>(dp(32.0f) * s)),
                                             ColorRGBA::fromFloat(1.0f, 1.0f, 1.0f, 0.85f));
                }
            }
        }

        for (const auto& cell : primary) {
            if (m_minR <= cell.r && cell.r <= m_maxR && m_minC <= cell.c && cell.c <= m_maxC) {
                fillRect(r, {tx + cell.c * step * s, ty + cell.r * step * s, sw, sw},
                         ColorRGBA::fromFloat(1.0f, 0.85f, 0.15f, 0.50f));
            }
        }
        for (const auto& cell : highlight) {
            if (primary.count(cell)) continue;
            if (m_minR <= cell.r && cell.r <= m_maxR && m_minC <= cell.c && cell.c <= m_maxC) {
                fillRect(r, {tx + cell.c * step * s, ty + cell.r * step * s, sw, sw},
                         ColorRGBA::fromFloat(1.0f, 0.92f, 0.30f, 0.22f));
            }
        }
    }
};

// =====================================================================
// [РАЗДЕЛ 7] MINESWEEPER (главный контроллер, бенчмарк, генерация, main)
// =====================================================================

class Minesweeper : public IGameController {
public:
    Minesweeper() : m_tas(this), m_board(this) {
        m_difficulty = "Средне";
        m_currentSize = 20;
        applySettings();

        m_sizeSpinner.text = "20x20";
        for (const auto& opt : SIZES) m_sizeSpinner.values.push_back(opt.label);
        m_sizeSpinner.onSelect = [this](const std::string& sel) { changeSize(sel); };

        m_levelSpinner.text = m_difficulty;
        m_levelSpinner.values = ALL_MODES;
        m_levelSpinner.onSelect = [this](const std::string& sel) { changeDifficulty(sel); };

        m_tasMovesSpinner.text = "∞";
        m_tasMovesSpinner.values = {"∞", "1", "3", "10", "50", "100", "500"};
        m_tasMovesSpinner.onSelect = [this](const std::string& sel) { changeTasMoves(sel); };

        m_toggleSwitch.modeIndex = 0;
        m_toggleSwitch.onModeChanged = [this](int idx) {
            if (idx == 0) m_toggleMode = "flag";
            else if (idx == 1) m_toggleMode = "open";
            else m_toggleMode = "question";
        };

        for (int i = 0; i < 5; ++i) {
            m_colorDots[i].color = QUESTION_COLORS[i];
            m_colorDots[i].index = i;
            m_colorDots[i].selected = (i == 0);
        }

        m_benchOverlay.onCollapse = [this]() { collapseBenchmark(); };
        m_benchOverlay.onStop = [this]() { stopBenchmark(); };

        m_customSize = 20;
        m_customMinePct = 20;
        m_customMaxN = 5;
        m_customPcts.fill(0);

        newGame();
    }

    ~Minesweeper() override {
        m_generationId.fetch_add(1);
        m_benchId.fetch_add(1);
        m_benchStopFlag.store(true);
    }

    int rows() const override { return m_rows; }
    int cols() const override { return m_cols; }
    int mineTotal() const override { return m_mineTotal; }
    float zoom() const override { return m_zoom; }
    void setZoom(float z) override { m_zoom = z; }

    bool firstClick() const override { return m_firstClick; }
    bool gameOver() const override { return m_gameOver; }
    bool won() const override { return m_won; }
    bool tasUsed() const override { return m_tasUsed; }
    void setTasUsed(bool v) override { m_tasUsed = v; }

    bool infiniteMode() const override { return m_infiniteMode; }
    bool hardcoreMode() const override { return m_hardcoreMode; }
    bool brutalMode() const override { return m_brutalMode; }
    bool knightMode() const override { return m_knightMode; }

    const CellSet& mines() const override { return m_mines; }
    const CellSet& revealed() const override { return m_revealed; }
    const CellSet& flags() const override { return m_flags; }
    const CellMap<std::vector<int>>& questionMarks() const override { return m_questionMarks; }
    const CellSet& generatedChunks() const override { return m_generatedChunks; }
    const CellMap<double>& blockedChunks() const override { return m_blockedChunks; }

    const CellSet& tasPrimary() const override { return m_tas.primary; }
    const CellSet& tasHighlight() const override { return m_tas.highlight; }

    void setStatusText(const std::string& txt) override { m_statusText = txt; }
    void requestBoardRedraw() override { m_board.requestRedraw(); }

    std::vector<Cell> neighbors(int row, int col) const override {
        if (m_hasNeighborTable) {
            auto it = m_neighborTable.find(Cell{row, col});
            if (it != m_neighborTable.end()) return it->second;
            return {};
        }
        const auto& moves = m_knightMode ? KNIGHT_MOVES : ADJ8_MOVES;
        std::vector<Cell> out;
        out.reserve(8);
        for (const auto& m : moves) out.push_back(Cell{row + m.r, col + m.c});
        return out;
    }

    int mineCount(int row, int col) override {
        Cell key{row, col};
        auto it = m_countCache.find(key);
        if (it != m_countCache.end()) return it->second;

        auto nbrs = neighbors(row, col);
        if (m_infiniteMode) {
            for (const auto& nb : nbrs) {
                ensureChunk(floorDiv10(nb.r), floorDiv10(nb.c));
            }
            ensureChunk(floorDiv10(row), floorDiv10(col));
        }
        int cnt = 0;
        for (const auto& n : nbrs) {
            if (m_mines.count(n)) ++cnt;
        }
        m_countCache[key] = cnt;
        return cnt;
    }

    bool isBlocked(int r, int c) const override {
        if (!m_infiniteMode) return false;
        auto it = m_blockedChunks.find(Cell{floorDiv10(r), floorDiv10(c)});
        if (it == m_blockedChunks.end()) return false;
        return unixSeconds() < it->second;
    }

    bool isAdjacentToRevealed(int r, int c) const {
        if (!m_infiniteMode || m_firstClick) return true;
        for (const auto& n : neighbors(r, c)) {
            if (m_revealed.count(n)) return true;
        }
        return false;
    }

    void tapCell(int row, int col) override {
        if (isBlocked(row, col)) return;
        Cell key{row, col};
        if (m_revealed.count(key) && mineCount(row, col) > 0) {
            chordOpen(row, col);
        } else if (m_toggleMode == "flag" && !m_firstClick) {
            toggleFlag(row, col, true);
        } else if (m_toggleMode == "question" && !m_firstClick) {
            toggleQuestion(row, col, true);
        } else {
            openCell(row, col, true);
        }
    }

    void toggleQuestion(int row, int col, bool checkAdj = true) {
        if (m_gameOver || m_firstClick || isBlocked(row, col)) return;
        Cell key{row, col};
        if (m_revealed.count(key) || m_flags.count(key)) return;
        if (checkAdj && !isAdjacentToRevealed(row, col)) {
            m_warningToast.show();
            return;
        }

        auto& vec = m_questionMarks[key];
        auto it = std::find(vec.begin(), vec.end(), m_currentQColor);
        if (it != vec.end()) {
            vec.erase(it);
            if (vec.empty()) m_questionMarks.erase(key);
        } else {
            vec.push_back(m_currentQColor);
        }
        m_board.requestRedraw();
    }

    void openCell(int row, int col, bool checkAdj = true) override {
        if (m_generating) return;
        if (m_gameOver || isBlocked(row, col)) return;
        Cell key{row, col};
        if (m_flags.count(key) || m_revealed.count(key)) return;
        if (checkAdj && !isAdjacentToRevealed(row, col)) {
            m_warningToast.show();
            return;
        }

        if (m_firstClick) {
            if (m_infiniteMode) {
                CellSet safeZone;
                for (int dr = -2; dr <= 2; ++dr) {
                    for (int dc = -2; dc <= 2; ++dc) {
                        safeZone.insert(Cell{row + dr, col + dc});
                    }
                }
                activateRegion(row, col, &safeZone);
                finalizeFirstClick();
            } else if (m_tas.running) {
                placeMinesSync(row, col);
                finalizeFirstClick();
            } else {
                startGenerationAsync(row, col);
                return;
            }
        } else if (m_infiniteMode) {
            mineCount(row, col);
        }

        if (m_mines.count(key)) {
            if (m_infiniteMode && !m_hardcoreMode) {
                m_blockedChunks[Cell{floorDiv10(row), floorDiv10(col)}] = unixSeconds() + 300.0;
                m_flags.insert(key);
                updateStatus();
                m_board.requestRedraw();
            } else {
                m_gameOver = true;
                m_won = false;
                m_timerRunning = false;
                updateStatus();
                m_board.requestRedraw();
            }
            return;
        }

        revealArea(row, col);
        checkWin();
        m_board.requestRedraw();
    }

    void revealArea(int row, int col) {
        std::vector<Cell> stack = {Cell{row, col}};
        while (!stack.empty()) {
            Cell idx = stack.back();
            stack.pop_back();
            if (m_revealed.count(idx) || m_flags.count(idx) || m_mines.count(idx) || isBlocked(idx.r, idx.c)) {
                continue;
            }
            if (m_infiniteMode) {
                mineCount(idx.r, idx.c);
                if (m_mines.count(idx)) continue;
            }
            m_revealed.insert(idx);
            m_questionMarks.erase(idx);
            if (mineCount(idx.r, idx.c) == 0) {
                for (const auto& n : neighbors(idx.r, idx.c)) {
                    if (!m_revealed.count(n) && !m_flags.count(n) && !isBlocked(n.r, n.c)) {
                        stack.push_back(n);
                    }
                }
            }
        }
    }

    void chordOpen(int row, int col) {
        if (m_gameOver || isBlocked(row, col)) return;
        auto adj = neighbors(row, col);
        int flagCnt = 0;
        for (const auto& n : adj) {
            if (m_flags.count(n)) ++flagCnt;
        }
        if (flagCnt != mineCount(row, col)) return;

        std::vector<Cell> targets;
        for (const auto& n : adj) {
            if (!m_flags.count(n) && !m_revealed.count(n) && !isBlocked(n.r, n.c)) {
                targets.push_back(n);
            }
        }

        if (m_infiniteMode && !m_hardcoreMode) {
            bool blockedAny = false;
            for (const auto& n : targets) {
                if (m_mines.count(n)) {
                    m_blockedChunks[Cell{floorDiv10(n.r), floorDiv10(n.c)}] = unixSeconds() + 300.0;
                    m_flags.insert(n);
                    blockedAny = true;
                }
            }
            if (blockedAny) {
                updateStatus();
                m_board.requestRedraw();
            }
        } else {
            for (const auto& n : targets) {
                if (m_mines.count(n)) {
                    m_gameOver = true;
                    m_won = false;
                    m_timerRunning = false;
                    updateStatus();
                    m_board.requestRedraw();
                    return;
                }
            }
        }

        for (const auto& n : targets) {
            if (m_flags.count(n) || m_revealed.count(n) || isBlocked(n.r, n.c)) continue;
            revealArea(n.r, n.c);
        }
        checkWin();
        m_board.requestRedraw();
    }

    void toggleFlag(int row, int col, bool checkAdj = true) override {
        if (m_gameOver || m_firstClick || isBlocked(row, col)) return;
        Cell key{row, col};
        if (m_revealed.count(key)) return;
        if (!m_flags.count(key)) {
            if (checkAdj && !isAdjacentToRevealed(row, col)) {
                m_warningToast.show();
                return;
            }
            m_flags.insert(key);
            m_questionMarks.erase(key);
        } else {
            m_flags.erase(key);
        }
        updateStatus();
        m_board.requestRedraw();
    }

    void checkWin() {
        if (m_infiniteMode) return;
        if (static_cast<int>(m_revealed.size()) == m_rows * m_cols - m_mineTotal) {
            m_gameOver = true;
            m_won = true;
            m_timerRunning = false;
        }
        updateStatus();
    }

    void newGame() override {
        m_generationId.fetch_add(1);
        m_generating = false;
        m_loadingOverlay.hide();

        m_mines.clear();
        m_revealed.clear();
        m_flags.clear();
        m_questionMarks.clear();
        m_gameOver = false;
        m_won = false;
        m_tasUsed = false;
        m_lastSolvable = -1;
        m_firstClick = true;
        m_blockedChunks.clear();
        m_countCache.clear();

        m_timeElapsed = 0.0;
        m_timerRunning = false;
        m_timeLimit = getTimeLimit();

        if (m_infiniteMode) {
            m_generatedChunks.clear();
            m_mineTotal = 999999;
            m_hasNeighborTable = false;
            m_neighborTable.clear();
        } else {
            if (!m_customMode) applySettings();
            m_neighborTable = buildNeighborTableForSize(m_rows, m_cols, m_knightMode);
            m_hasNeighborTable = true;
        }

        m_tas.primary.clear();
        m_tas.highlight.clear();
        m_tas.prevTargets.clear();
        m_tas.steps = 0;
        m_tas.history.clear();

        m_board.resetForNewGame();
        m_board.fitView();
        updateStatus();
    }

    void applySettings() {
        auto it = DIFFICULTIES.find(m_difficulty);
        int maxN = (it != DIFFICULTIES.end()) ? it->second.max_n : 6;
        m_rows = m_cols = m_currentSize;
        double density = density_for(m_difficulty, m_currentSize);
        m_mineTotal = std::max(1, static_cast<int>(m_rows * m_cols * density));
        m_maxN = maxN;
    }

    void changeDifficulty(const std::string& sel) {
        if (sel.rfind("Бесконечный", 0) == 0) {
            m_infiniteMode = true;
            m_customMode = false;
            m_hardcoreMode = (sel.find("Хардкор") != std::string::npos);
            m_brutalMode = (sel.find("Брутальный") != std::string::npos);
            m_difficulty = sel;
            m_sizeSpinner.disabled = true;
            newGame();
            return;
        }
        if (!DIFFICULTIES.count(sel)) return;
        m_infiniteMode = false;
        m_customMode = false;
        m_brutalMode = false;
        m_hardcoreMode = false;
        m_difficulty = sel;
        m_sizeSpinner.disabled = false;
        applySettings();
        newGame();
    }

    void changeSize(const std::string& sel) {
        for (const auto& opt : SIZES) {
            if (opt.label == sel) {
                if (opt.size == m_currentSize && !m_infiniteMode && !m_customMode) return;
                m_infiniteMode = false;
                m_customMode = false;
                m_brutalMode = false;
                m_currentSize = opt.size;
                applySettings();
                newGame();
                return;
            }
        }
    }

    void changeTasMoves(const std::string& sel) {
        if (sel == "∞") m_tas.maxMoves = -1;
        else m_tas.maxMoves = std::atoi(sel.c_str());
    }

    void toggleTas() {
        if (m_tas.running) m_tas.stop();
        else m_tas.start();
    }

    int getTimeLimit() const {
        if (!m_timerEnabled || m_infiniteMode) return 0;
        if (m_customMode) return std::max(30, static_cast<int>(m_rows * m_cols * 0.35));
        auto it = DIFFICULTIES.find(m_difficulty);
        double factor = (it != DIFFICULTIES.end()) ? it->second.time_factor : 0.35;
        return std::max(30, static_cast<int>(m_rows * m_cols * factor));
    }

    void toggleTimer() {
        m_timerEnabled = !m_timerEnabled;
        m_timeLimit = getTimeLimit();
        updateStatus();
    }

    void toggleKnightMode() {
        m_knightMode = !m_knightMode;
        newGame();
    }

    void teleportToSpawn() {
        m_board.centerOnChunk(0, 0);
    }

    void ensureChunk(int cr, int cc, const CellSet* safeCells = nullptr) {
        Cell chunkKey{cr, cc};
        if (m_generatedChunks.count(chunkKey)) return;
        m_generatedChunks.insert(chunkKey);

        std::vector<Cell> chunkCells;
        chunkCells.reserve(100);
        for (int dr = 0; dr < 10; ++dr) {
            for (int dc = 0; dc < 10; ++dc) {
                Cell cell{cr * 10 + dr, cc * 10 + dc};
                if (!safeCells || !safeCells->count(cell)) {
                    chunkCells.push_back(cell);
                }
            }
        }
        if (chunkCells.empty()) return;

        std::uniform_real_distribution<double> pctDist(0.15, 0.25);
        double basePct = pctDist(m_rng);
        double pct = basePct;
        if (m_brutalMode) {
            int dist = std::max(std::abs(cr), std::abs(cc));
            pct = std::min(basePct + dist * 0.0025, 0.60);
        }
        int numMines = std::min(
            std::max(1, static_cast<int>(std::round(chunkCells.size() * pct))),
            static_cast<int>(chunkCells.size()) - 1
        );
        if (numMines > 0) {
            std::shuffle(chunkCells.begin(), chunkCells.end(), m_rng);
            for (int i = 0; i < numMines; ++i) m_mines.insert(chunkCells[i]);
        }
    }

    void activateRegion(int r, int c, const CellSet* safeCells = nullptr) {
        int cr = floorDiv10(r), cc = floorDiv10(c);
        for (int dr = -1; dr <= 1; ++dr) {
            for (int dc = -1; dc <= 1; ++dc) {
                ensureChunk(cr + dr, cc + dc, safeCells);
            }
        }
    }

    static CellMap<std::vector<Cell>> buildNeighborTableForSize(int rows, int cols, bool knight) {
        const auto& moves = knight ? KNIGHT_MOVES : ADJ8_MOVES;
        CellMap<std::vector<Cell>> table;
        table.reserve(rows * cols);
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                std::vector<Cell> lst;
                lst.reserve(8);
                for (const auto& m : moves) {
                    int nr = r + m.r, nc = c + m.c;
                    if (0 <= nr && nr < rows && 0 <= nc && nc < cols) {
                        lst.push_back(Cell{nr, nc});
                    }
                }
                table.emplace(Cell{r, c}, std::move(lst));
            }
        }
        return table;
    }

    static bool checkSolvableStatic(const CellSet& mines, Cell start,
                                    const CellMap<std::vector<Cell>>& nbt,
                                    int rows, int cols) {
        if (nbt.empty()) return true;
        if (mines.count(start)) return false;

        CellSet revealed;
        CellSet flags;
        int totalSafe = rows * cols - static_cast<int>(mines.size());

        auto cascade = [&](int r0, int c0) {
            std::vector<Cell> stack = {Cell{r0, c0}};
            while (!stack.empty()) {
                Cell cell = stack.back();
                stack.pop_back();
                if (revealed.count(cell) || flags.count(cell) || mines.count(cell)) continue;
                revealed.insert(cell);
                auto it = nbt.find(cell);
                if (it == nbt.end()) continue;
                int cnt = 0;
                for (const auto& n : it->second) {
                    if (mines.count(n)) ++cnt;
                }
                if (cnt == 0) {
                    for (const auto& n : it->second) {
                        if (!revealed.count(n) && !mines.count(n) && !flags.count(n)) {
                            stack.push_back(n);
                        }
                    }
                }
            }
        };

        cascade(start.r, start.c);

        for (int iter = 0; iter < 150; ++iter) {
            if (static_cast<int>(revealed.size()) >= totalSafe) return true;

            std::map<std::vector<Cell>, int> constraints;
            for (const auto& cell : revealed) {
                auto it = nbt.find(cell);
                if (it == nbt.end()) continue;
                std::vector<Cell> unknown;
                int nflags = 0;
                int cnt = 0;
                for (const auto& n : it->second) {
                    if (mines.count(n)) ++cnt;
                    if (revealed.count(n)) continue;
                    if (flags.count(n)) ++nflags;
                    else unknown.push_back(n);
                }
                if (unknown.empty()) continue;
                int rem = cnt - nflags;
                if (rem < 0 || rem > static_cast<int>(unknown.size())) return false;
                std::sort(unknown.begin(), unknown.end());
                auto cit = constraints.find(unknown);
                if (cit != constraints.end()) {
                    if (cit->second != rem) return false;
                } else {
                    constraints.emplace(std::move(unknown), rem);
                }
            }

            CellSet newSafe;
            CellSet newMines;
            for (const auto& kv : constraints) {
                if (kv.second == 0) {
                    for (const auto& c : kv.first) newSafe.insert(c);
                } else if (kv.second == static_cast<int>(kv.first.size())) {
                    for (const auto& c : kv.first) newMines.insert(c);
                }
            }

            if (newSafe.empty() && newMines.empty() && constraints.size() <= 200) {
                std::vector<std::pair<std::vector<Cell>, int>> items(constraints.begin(), constraints.end());
                size_t n = items.size();
                for (size_t i = 0; i < n; ++i) {
                    const auto& ca = items[i].first;
                    int ra = items[i].second;
                    for (size_t j = i + 1; j < n; ++j) {
                        const auto& cb = items[j].first;
                        int rb = items[j].second;
                        if (ca.size() < cb.size() && std::includes(cb.begin(), cb.end(), ca.begin(), ca.end())) {
                            std::vector<Cell> diff;
                            std::set_difference(cb.begin(), cb.end(), ca.begin(), ca.end(), std::back_inserter(diff));
                            int d = rb - ra;
                            if (d == 0) for (const auto& c : diff) newSafe.insert(c);
                            else if (d == static_cast<int>(diff.size())) for (const auto& c : diff) newMines.insert(c);
                        } else if (cb.size() < ca.size() && std::includes(ca.begin(), ca.end(), cb.begin(), cb.end())) {
                            std::vector<Cell> diff;
                            std::set_difference(ca.begin(), ca.end(), cb.begin(), cb.end(), std::back_inserter(diff));
                            int d = ra - rb;
                            if (d == 0) for (const auto& c : diff) newSafe.insert(c);
                            else if (d == static_cast<int>(diff.size())) for (const auto& c : diff) newMines.insert(c);
                        }
                    }
                }
            }

            for (auto it = newSafe.begin(); it != newSafe.end();) {
                if (revealed.count(*it) || flags.count(*it)) it = newSafe.erase(it);
                else ++it;
            }
            for (auto it = newMines.begin(); it != newMines.end();) {
                if (flags.count(*it) || revealed.count(*it)) it = newMines.erase(it);
                else ++it;
            }

            if (newSafe.empty() && newMines.empty()) return false;
            for (const auto& c : newSafe) {
                if (mines.count(c)) return false;
            }
            for (const auto& c : newMines) {
                if (!mines.count(c)) return false;
            }

            for (const auto& c : newMines) flags.insert(c);
            for (const auto& c : newSafe) cascade(c.r, c.c);
        }
        return static_cast<int>(revealed.size()) >= totalSafe;
    }

    std::pair<double, double> genBudgets() const {
        if (m_infiniteMode || m_customMode) return {3.0, 5.0};
        double area = static_cast<double>(m_rows * m_cols);
        double scale = std::max(0.5, area / 400.0);
        double diffMult = 1.0;
        if (m_difficulty == "Средне") diffMult = 1.2;
        else if (m_difficulty == "Сложно") diffMult = 1.5;
        else if (m_difficulty == "Эксперт") diffMult = 2.0;
        double factor = scale * diffMult;
        return {std::min(1.5 * factor, 8.0), std::min(2.5 * factor, 20.0)};
    }

    std::pair<CellSet, int> computeMines(int sr, int sc, int genId) {
        int radius = m_knightMode ? 2 : 1;
        std::vector<Cell> cand;
        cand.reserve(m_rows * m_cols);
        for (int r = 0; r < m_rows; ++r) {
            for (int c = 0; c < m_cols; ++c) {
                if (std::abs(r - sr) <= radius && std::abs(c - sc) <= radius) continue;
                cand.push_back(Cell{r, c});
            }
        }
        int numMines = std::min(m_mineTotal, static_cast<int>(cand.size()));
        std::mt19937 rng(std::random_device{}());

        bool requireSolvable = (!m_customMode && !m_infiniteMode && numMines > 0 && m_hasNeighborTable);
        if (!requireSolvable) {
            std::shuffle(cand.begin(), cand.end(), rng);
            CellSet mines(cand.begin(), cand.begin() + numMines);
            return {std::move(mines), -1};
        }

        const auto& nbt = m_neighborTable;
        int rows = m_rows, cols = m_cols, maxN = m_maxN;

        auto isValid = [&](const CellSet& mset) -> bool {
            for (int r = 0; r < rows; ++r) {
                for (int c = 0; c < cols; ++c) {
                    Cell cell{r, c};
                    if (mset.count(cell)) continue;
                    auto it = nbt.find(cell);
                    if (it == nbt.end()) continue;
                    int cnt = 0;
                    for (const auto& n : it->second) {
                        if (mset.count(n)) {
                            ++cnt;
                            if (cnt > maxN) return false;
                        }
                    }
                }
            }
            return true;
        };

        CellSet fallbackMines;
        int fallbackCount = -1;
        auto consider = [&](const CellSet& mset) {
            if (static_cast<int>(mset.size()) > fallbackCount) {
                fallbackMines = mset;
                fallbackCount = static_cast<int>(mset.size());
            }
        };

        auto [p1Budget, p2Budget] = genBudgets();

        double solveDeadline = nowSeconds() + p1Budget;
        for (int attempt = 0; attempt < 100000; ++attempt) {
            if (m_generationId.load() != genId || nowSeconds() > solveDeadline) break;
            std::shuffle(cand.begin(), cand.end(), rng);
            CellSet mines(cand.begin(), cand.begin() + numMines);
            if (!isValid(mines)) continue;
            consider(mines);
            if (checkSolvableStatic(mines, Cell{sr, sc}, nbt, rows, cols)) {
                return {std::move(mines), 1};
            }
        }

        int currentMines = numMines;
        double forceDeadline = nowSeconds() + p2Budget;
        while (currentMines > 0) {
            for (int attempt = 0; attempt < 100000; ++attempt) {
                if (m_generationId.load() != genId || nowSeconds() > forceDeadline) {
                    if (fallbackCount >= 0) return {std::move(fallbackMines), 0};
                    std::shuffle(cand.begin(), cand.end(), rng);
                    return {CellSet(cand.begin(), cand.begin() + numMines), -1};
                }
                std::shuffle(cand.begin(), cand.end(), rng);
                CellSet mines(cand.begin(), cand.begin() + currentMines);
                if (!isValid(mines)) continue;
                consider(mines);
                if (checkSolvableStatic(mines, Cell{sr, sc}, nbt, rows, cols)) {
                    return {std::move(mines), 1};
                }
            }
            if (currentMines > static_cast<int>(cand.size() * 0.15)) {
                currentMines = static_cast<int>(cand.size() * 0.12);
            } else if (currentMines > static_cast<int>(cand.size() * 0.10)) {
                currentMines = static_cast<int>(cand.size() * 0.10);
            } else {
                currentMines = std::max(1, static_cast<int>(currentMines * 0.8));
            }
        }

        if (fallbackCount >= 0) return {std::move(fallbackMines), 0};
        std::shuffle(cand.begin(), cand.end(), rng);
        return {CellSet(cand.begin(), cand.begin() + numMines), -1};
    }

    void placeMinesSync(int sr, int sc) {
        int id = m_generationId.load();
        auto res = computeMines(sr, sc, id);
        m_mines = std::move(res.first);
        m_lastSolvable = res.second;
        m_countCache.clear();
    }

    void placeMinesFallback(int sr, int sc) {
        int radius = m_knightMode ? 2 : 1;
        std::vector<Cell> cand;
        for (int r = 0; r < m_rows; ++r) {
            for (int c = 0; c < m_cols; ++c) {
                if (std::abs(r - sr) <= radius && std::abs(c - sc) <= radius) continue;
                cand.push_back(Cell{r, c});
            }
        }
        int numMines = std::min(m_mineTotal, static_cast<int>(cand.size()));
        std::shuffle(cand.begin(), cand.end(), m_rng);
        m_mines = CellSet(cand.begin(), cand.begin() + numMines);
        m_lastSolvable = -1;
        m_countCache.clear();
    }

    void finalizeFirstClick() {
        m_firstClick = false;
        m_timerRunning = true;
        m_startTime = nowSeconds();
        m_timeElapsed = 0.0;
        if (m_timerEnabled && m_timeLimit > 0 && !m_tasUsed) {
            m_timeLimit = getTimeLimit();
        }
    }

    void startGenerationAsync(int row, int col) {
        int myId = m_generationId.fetch_add(1) + 1;
        m_generating = true;
        m_genStartTs = nowSeconds();
        m_genTarget = Cell{row, col};

        bool slow = false;
        if (!m_infiniteMode) {
            if (m_customMode) slow = (m_rows * m_cols >= 400);
            else slow = (m_difficulty == "Сложно" || m_difficulty == "Эксперт");
        }
        m_genOverlayShown = slow;
        if (slow) m_loadingOverlay.show("Генерация поля...");

        {
            std::lock_guard<std::mutex> lk(m_genMutex);
            m_genResult = GenResult{};
        }

        std::thread([this, myId, row, col]() {
            auto res = computeMines(row, col, myId);
            std::lock_guard<std::mutex> lk(m_genMutex);
            if (m_generationId.load() == myId) {
                m_genResult.mines = std::move(res.first);
                m_genResult.solvable = res.second;
                m_genResult.done = true;
            }
        }).detach();
    }

    void pollGeneration() {
        if (!m_generating) return;
        if (!m_genOverlayShown && (nowSeconds() - m_genStartTs > 0.4)) {
            m_loadingOverlay.show("Генерация поля...");
            m_genOverlayShown = true;
        }

        GenResult res;
        {
            std::lock_guard<std::mutex> lk(m_genMutex);
            if (!m_genResult.done) return;
            res = std::move(m_genResult);
        }

        m_generating = false;
        if (m_genOverlayShown) m_loadingOverlay.hide();

        if (res.mines.empty() && m_mineTotal > 0 && !m_infiniteMode) {
            placeMinesFallback(m_genTarget.r, m_genTarget.c);
        } else {
            m_mines = std::move(res.mines);
            m_lastSolvable = res.solvable;
            m_countCache.clear();
        }

        finalizeFirstClick();
        if (m_mines.count(m_genTarget)) {
            if (m_infiniteMode && !m_hardcoreMode) {
                m_blockedChunks[Cell{floorDiv10(m_genTarget.r), floorDiv10(m_genTarget.c)}] = unixSeconds() + 300.0;
                m_flags.insert(m_genTarget);
                updateStatus();
                m_board.requestRedraw();
            } else {
                m_gameOver = true;
                m_won = false;
                m_timerRunning = false;
                updateStatus();
                m_board.requestRedraw();
            }
            return;
        }

        revealArea(m_genTarget.r, m_genTarget.c);
        checkWin();
        m_board.requestRedraw();
    }

    static bool isBenchmarkSkippable(int size, int maxN, int pct) {
        if (maxN >= 8) return false;
        double p = pct / 100.0;
        double q = 1.0 - p;
        double probBad = 0.0;
        for (int k = maxN + 1; k <= 8; ++k) {
            probBad += combDouble(8, k) * std::pow(p, k) * std::pow(q, 8 - k);
        }
        return (size * size * probBad) > 15.0;
    }

    void toggleBenchmark() {
        if (m_benchRunning) {
            m_benchOverlay.show();
        } else if (m_hasBenchResults) {
            m_benchResultsOpen = true;
            m_benchScrollX = 0.0f;
            m_benchScrollY = 0.0f;
        } else {
            startBenchmark();
        }
    }

    void collapseBenchmark() {
        m_benchOverlay.hide();
    }

    void stopBenchmark() {
        if (!m_benchRunning) return;
        m_benchStopFlag.store(true);
        m_benchStopDeadline = nowSeconds() + 0.45;
        m_benchStopping = true;
    }

    void startBenchmark() {
        if (m_benchRunning) return;
        if (m_generating) {
            m_statusText = "Дождитесь генерации поля";
            return;
        }

        int myId = m_benchId.fetch_add(1) + 1;
        m_benchStopFlag.store(false);
        m_benchRunning = true;
        m_benchStopping = false;
        m_hasBenchResults = false;

        std::vector<int> pcts;
        for (int p = BENCH_PCT_FROM; p >= BENCH_PCT_TO; --p) pcts.push_back(p);
        int totalPhases = static_cast<int>(BENCH_SIZES.size() * BENCH_MAX_NS.size() * pcts.size());

        {
            std::lock_guard<std::mutex> lk(m_benchMutex);
            m_benchTotalPhases = totalPhases;
            m_benchActive.clear();
            m_benchDonePerSize.clear();
            m_benchFinishedSizes.clear();
            m_benchResults.clear();
            for (int s : BENCH_SIZES) m_benchDonePerSize[s] = 0;
        }

        m_benchOverlay.show();
        m_benchOverlay.updateState(
            BENCH_SIZES[0], BENCH_MAX_NS[0], pcts[0], 0, totalPhases,
            0, 0, BENCH_SECONDS_PER_PCT, 0.0,
            static_cast<int>(BENCH_SIZES.size()), static_cast<int>(BENCH_SIZES.size())
        );

        for (int s : BENCH_SIZES) {
            std::thread([this, myId, s, pcts]() {
                int rows = s, cols = s;
                auto nbt = buildNeighborTableForSize(rows, cols, false);
                std::vector<Cell> cells;
                cells.reserve(rows * cols);
                for (int r = 0; r < rows; ++r)
                    for (int c = 0; c < cols; ++c)
                        cells.push_back(Cell{r, c});

                std::mt19937 rng(std::random_device{}() ^ (s * 2654435761u));
                std::uniform_int_distribution<int> coordDist(0, rows - 1);

                for (int maxN : BENCH_MAX_NS) {
                    for (int pct : pcts) {
                        if (m_benchId.load() != myId || m_benchStopFlag.load()) {
                            std::lock_guard<std::mutex> lk(m_benchMutex);
                            m_benchActive.erase(s);
                            m_benchFinishedSizes.insert(s);
                            return;
                        }

                        BenchKey bkey{s, maxN, pct};
                        if (isBenchmarkSkippable(s, maxN, pct)) {
                            std::lock_guard<std::mutex> lk(m_benchMutex);
                            m_benchResults[bkey] = BenchStat{0, 0, true};
                            m_benchDonePerSize[s] += 1;
                            continue;
                        }

                        int mineTarget = (rows * cols * pct) / 100;
                        double deadline = nowSeconds() + BENCH_SECONDS_PER_PCT;

                        {
                            std::lock_guard<std::mutex> lk(m_benchMutex);
                            m_benchActive[s] = ActiveWorker{maxN, pct, deadline, 0, 0};
                        }

                        int tested = 0;
                        int solvable = 0;

                        while (nowSeconds() < deadline) {
                            if (m_benchId.load() != myId || m_benchStopFlag.load()) {
                                std::lock_guard<std::mutex> lk(m_benchMutex);
                                m_benchResults[bkey] = BenchStat{tested, solvable, false};
                                m_benchDonePerSize[s] += 1;
                                m_benchActive.erase(s);
                                m_benchFinishedSizes.insert(s);
                                return;
                            }

                            int sr = coordDist(rng);
                            int sc = coordDist(rng);

                            std::vector<Cell> cand;
                            cand.reserve(cells.size());
                            for (const auto& cell : cells) {
                                if (std::abs(cell.r - sr) <= 1 && std::abs(cell.c - sc) <= 1) continue;
                                cand.push_back(cell);
                            }
                            int mt = std::min(mineTarget, static_cast<int>(cand.size()));
                            if (mt <= 0) continue;

                            std::shuffle(cand.begin(), cand.end(), rng);
                            CellSet mines(cand.begin(), cand.begin() + mt);

                            bool bad = false;
                            for (const auto& cell : cells) {
                                if (mines.count(cell)) continue;
                                int cnt = 0;
                                for (const auto& n : nbt[cell]) {
                                    if (mines.count(n)) {
                                        ++cnt;
                                        if (cnt > maxN) { bad = true; break; }
                                    }
                                }
                                if (bad) break;
                            }
                            if (bad) continue;

                            tested += 1;
                            if (checkSolvableStatic(mines, Cell{sr, sc}, nbt, rows, cols)) {
                                solvable += 1;
                            }

                            if ((tested & 7) == 0) {
                                std::lock_guard<std::mutex> lk(m_benchMutex);
                                auto it = m_benchActive.find(s);
                                if (it != m_benchActive.end()) {
                                    it->second.tested = tested;
                                    it->second.solvable = solvable;
                                }
                            }
                        }

                        {
                            std::lock_guard<std::mutex> lk(m_benchMutex);
                            m_benchResults[bkey] = BenchStat{tested, solvable, false};
                            m_benchActive.erase(s);
                            m_benchDonePerSize[s] += 1;
                        }
                    }
                }

                std::lock_guard<std::mutex> lk(m_benchMutex);
                m_benchActive.erase(s);
                m_benchFinishedSizes.insert(s);
            }).detach();
        }
    }

    void pollBenchmark() {
        if (!m_benchRunning) return;

        if (m_benchStopping && nowSeconds() >= m_benchStopDeadline) {
            m_benchRunning = false;
            m_benchStopping = false;
            m_hasBenchResults = true;
            if (m_benchOverlay.visible) m_benchOverlay.hide();
            m_benchResultsOpen = true;
            m_benchScrollX = 0.0f;
            m_benchScrollY = 0.0f;
            updateStatus();
            return;
        }

        std::lock_guard<std::mutex> lk(m_benchMutex);
        if (m_benchFinishedSizes.size() >= BENCH_SIZES.size()) {
            m_benchRunning = false;
            m_benchStopping = false;
            m_hasBenchResults = true;
            if (m_benchOverlay.visible) {
                m_benchOverlay.hide();
                m_benchResultsOpen = true;
                m_benchScrollX = 0.0f;
                m_benchScrollY = 0.0f;
            } else {
                m_statusText = "✓ Бенчмарк готов. Нажмите 'Результаты'.";
            }
            return;
        }

        int done = 0;
        for (const auto& kv : m_benchDonePerSize) done += kv.second;

        double inner = 0.0;
        int totalTested = 0, totalSolvable = 0;
        double now = nowSeconds();
        for (const auto& kv : m_benchActive) {
            double rem = std::max(0.0, kv.second.deadline - now);
            inner += 1.0 - rem / BENCH_SECONDS_PER_PCT;
            totalTested += kv.second.tested;
            totalSolvable += kv.second.solvable;
        }

        double overall = std::clamp((done + inner) / std::max(1, m_benchTotalPhases), 0.0, 1.0);
        if (!m_benchActive.empty()) {
            const auto& first = m_benchActive.begin()->second;
            int firstSize = m_benchActive.begin()->first;
            double rem = std::max(0.0, first.deadline - now);
            m_benchOverlay.updateState(
                firstSize, first.maxN, first.pct, done, m_benchTotalPhases,
                totalTested, totalSolvable, rem, overall,
                static_cast<int>(m_benchActive.size()), static_cast<int>(BENCH_SIZES.size())
            );
        } else {
            m_benchOverlay.updateState(
                0, 0, 0, done, m_benchTotalPhases,
                totalTested, totalSolvable, 0.0, overall,
                0, static_cast<int>(BENCH_SIZES.size())
            );
        }

        if (!m_benchOverlay.visible) {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "⏳ Бенч: %zu/%zu разм. | %d/%d фаз",
                          m_benchActive.size(), BENCH_SIZES.size(), done, m_benchTotalPhases);
            m_statusText = buf;
        }
    }

    void copyBenchmarkLog() {
        std::lock_guard<std::mutex> lk(m_benchMutex);
        std::vector<int> pcts;
        for (int p = BENCH_PCT_FROM; p >= BENCH_PCT_TO; --p) pcts.push_back(p);

        int totalTested = 0, totalSolvable = 0;
        for (const auto& kv : m_benchResults) {
            totalTested += kv.second.tested;
            totalSolvable += kv.second.solvable;
        }
        double overallPct = (totalTested > 0) ? (100.0 * totalSolvable / totalTested) : 0.0;

        std::ostringstream oss;
        oss << "# Бенчмарк сапёра\n";
        oss << "# Всего тестов: " << totalTested << " | Решаемых: " << totalSolvable
            << " (" << std::fixed << std::setprecision(1) << overallPct << "%)\n";
        oss << "# Размеры: [9, 12, 16, 20, 24, 30, 36]\n";
        oss << "# max_n: [3, 4, 5, 6, 7, 8]\n";
        oss << "# Проценты мин: " << BENCH_PCT_FROM << ".." << BENCH_PCT_TO << "\n#\n";
        oss << "# Формат: <процент решаемых> [число тестов]. Прочерк = фаза пропущена/пусто.\n\n";

        oss << "Разм/MaxN";
        for (int p : pcts) oss << "\t" << p << "%";
        oss << "\n";

        for (int s : BENCH_SIZES) {
            oss << "\n# " << s << "x" << s << "\n";
            for (int maxN : BENCH_MAX_NS) {
                oss << "  max" << maxN;
                for (int pct : pcts) {
                    auto it = m_benchResults.find(BenchKey{s, maxN, pct});
                    if (it == m_benchResults.end() || it->second.skipped || it->second.tested == 0) {
                        oss << "\t-";
                    } else {
                        double sp = 100.0 * it->second.solvable / it->second.tested;
                        oss << "\t" << std::fixed << std::setprecision(1) << sp
                            << " [" << it->second.tested << "]";
                    }
                }
                oss << "\n";
            }
        }

        if (SDL_SetClipboardText(oss.str().c_str()) == 0) {
            m_statusText = "✓ Лог скопирован в буфер обмена";
        } else {
            m_statusText = "Не удалось скопировать лог";
        }
    }

    // -----------------------------------------------------------------
    // [7.5 & 7.8] ОБНОВЛЕНИЕ КАДРА, ТАЙМЕР И СТАТУС
    // -----------------------------------------------------------------
    void update(double dt) {
        m_loadingOverlay.update(dt);
        m_benchOverlay.update(dt);
        m_warningToast.update(dt);
        m_toggleSwitch.update(dt);
        m_tas.update(dt);
        m_board.update(dt);

        pollGeneration();
        pollBenchmark();

        if (m_timerRunning && !m_gameOver) {
            m_timeElapsed = nowSeconds() - m_startTime;
            if (m_timerEnabled && m_timeLimit > 0 && m_timeElapsed >= m_timeLimit && !m_tasUsed) {
                m_timeElapsed = m_timeLimit;
                m_gameOver = true;
                m_won = false;
                m_timerRunning = false;
                updateStatus();
                m_board.requestRedraw();
            }
        }

        if (m_infiniteMode && !m_hardcoreMode && !m_blockedChunks.empty()) {
            double now = unixSeconds();
            bool anyExpired = false;
            for (auto it = m_blockedChunks.begin(); it != m_blockedChunks.end();) {
                if (now > it->second) {
                    it = m_blockedChunks.erase(it);
                    anyExpired = true;
                } else {
                    ++it;
                }
            }
            if (anyExpired) {
                updateStatus();
                m_board.requestRedraw();
            }
        }
    }

    void updateStatus() {
        if (m_benchRunning && !m_benchOverlay.visible) return;
        if (m_gameOver) {
            if (m_won) { m_statusText = "Победа!"; return; }
            if (m_timerEnabled && m_timeLimit > 0 && m_timeElapsed >= m_timeLimit) {
                m_statusText = "Время вышло!";
                return;
            }
            m_statusText = "Мина!";
            return;
        }
        std::string kmark = m_knightMode ? " ♞" : "";
        char buf[256];
        if (m_infiniteMode) {
            const char* mode = m_hardcoreMode ? "Хардкор" : (m_brutalMode ? "Брутальный" : "Блок");
            std::snprintf(buf, sizeof(buf), "Бесконечный (%s)%s | Мин: %zu | Фл: %zu",
                          mode, kmark.c_str(), m_mines.size(), m_flags.size());
            m_statusText = buf;
        } else if (m_customMode) {
            std::snprintf(buf, sizeof(buf), "Кастом %dx%d%s | Мин: %d | Фл: %zu",
                          m_rows, m_cols, kmark.c_str(), m_mineTotal, m_flags.size());
            m_statusText = buf;
        } else {
            const char* solv = (m_lastSolvable == 1) ? "  ✓ логика"
                             : (m_lastSolvable == 0) ? "  ⚠ угадывание" : "";
            std::snprintf(buf, sizeof(buf), "%s %dx%d%s | Мин: %d | Фл: %zu%s",
                          m_difficulty.c_str(), m_rows, m_cols, kmark.c_str(),
                          m_mineTotal, m_flags.size(), solv);
            m_statusText = buf;
        }
    }

    // -----------------------------------------------------------------
    // ОТРИСОВКА ВСЕГО ИНТЕРФЕЙСА И ОБРАБОТКА КАСАНИЙ
    // -----------------------------------------------------------------
    void layout(float w, float h) {
        m_screenW = w;
        m_screenH = h;
        float pad = dp(5.0f);
        float y = pad;

        float statusH = dp(34.0f);
        float timerW = dp(145.0f);
        m_statusRect = {pad, y, w - pad * 2.0f - timerW, statusH};
        m_timerRect = {w - pad - timerW, y, timerW, statusH};
        y += statusH + dp(4.0f);

        float ctrlH = dp(44.0f);
        float gap = dp(2.0f);
        float availW = w - pad * 2.0f - gap * 5.0f;
        float x = pad;

        float wSize = availW * 0.22f;
        m_sizeSpinner.rect = {x, y, wSize, ctrlH};
        x += wSize + gap;

        float wDiff = availW * 0.18f;
        m_levelSpinner.rect = {x, y, wDiff, ctrlH};
        x += wDiff + gap;

        float wNew = availW * 0.10f;
        m_newBtnRect = {x, y, wNew, ctrlH};
        x += wNew + gap;

        float wCust = availW * 0.10f;
        m_customBtnRect = {x, y, wCust, ctrlH};
        x += wCust + gap;

        float wTas = availW * 0.20f;
        float halfH = (ctrlH - dp(2.0f)) * 0.5f;
        m_tasBtnRect = {x, y, wTas, halfH};
        m_tasMovesSpinner.rect = {x, y + halfH + dp(2.0f), wTas, halfH};
        x += wTas + gap;

        float wBench = availW * 0.20f;
        m_benchBtnRect = {x, y, wBench, ctrlH};
        y += ctrlH + dp(4.0f);

        float bottomBarH = dp(16.0f);
        float toggleBoxH = dp(100.0f);
        float boardH = std::max(dp(120.0f), h - y - toggleBoxH - bottomBarH - dp(4.0f));

        m_board.bounds = {pad, y, w - pad * 2.0f, boardH};
        y += boardH + dp(4.0f);

        float btnSz = dp(46.0f);
        float ty = y + (toggleBoxH - btnSz) * 0.5f;
        float tx = pad + dp(4.0f);
        m_homeBtnRect = {tx, ty, btnSz, btnSz}; tx += btnSz + dp(4.0f);
        m_timerBtnRect = {tx, ty, btnSz, btnSz}; tx += btnSz + dp(4.0f);
        m_knightBtnRect = {tx, ty, btnSz, btnSz};

        float swW = dp(110.0f), swH = dp(90.0f);
        m_toggleSwitch.rect = {(w - swW) * 0.5f, y + (toggleBoxH - swH) * 0.5f, swW, swH};

        float dotSz = dp(26.0f);
        float dotGap = dp(3.0f);
        float dotsStartX = m_toggleSwitch.rect.x + swW + dp(8.0f);
        float dotsStartY = y + (toggleBoxH - (dotSz * 2.0f + dotGap)) * 0.5f;
        for (int i = 0; i < 5; ++i) {
            int rIdx = i / 3;
            int cIdx = i % 3;
            m_colorDots[i].rect = {
                dotsStartX + cIdx * (dotSz + dotGap),
                dotsStartY + rIdx * (dotSz + dotGap),
                dotSz, dotSz
            };
        }
    }

    void handleEvent(const SDL_Event& ev) {
        if (ev.type == SDL_FINGERDOWN || ev.type == SDL_FINGERMOTION || ev.type == SDL_FINGERUP) {
            float x = ev.tfinger.x * m_screenW;
            float y = ev.tfinger.y * m_screenH;
            int64_t uid = static_cast<int64_t>(ev.tfinger.fingerId) + 1;
            if (ev.type == SDL_FINGERDOWN) onPointerDown(uid, x, y, false);
            else if (ev.type == SDL_FINGERMOTION) onPointerMove(uid, x, y);
            else onPointerUp(uid, x, y);
        } else if (ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEMOTION || ev.type == SDL_MOUSEBUTTONUP) {
            if (ev.button.which == SDL_TOUCH_MOUSEID) return;
            float x = static_cast<float>(ev.button.x);
            float y = static_cast<float>(ev.button.y);
            if (ev.type == SDL_MOUSEBUTTONDOWN) {
                onPointerDown(0, x, y, ev.button.button == SDL_BUTTON_RIGHT);
            } else if (ev.type == SDL_MOUSEMOTION && (ev.motion.state & SDL_BUTTON_LMASK)) {
                onPointerMove(0, static_cast<float>(ev.motion.x), static_cast<float>(ev.motion.y));
            } else if (ev.type == SDL_MOUSEBUTTONUP) {
                onPointerUp(0, x, y);
            }
        } else if (ev.type == SDL_MOUSEWHEEL) {
            float factor = (ev.wheel.y > 0) ? 1.15f : (1.0f / 1.15f);
            m_zoom = std::clamp(m_zoom * factor, 0.3f, 3.0f);
        }
    }

    void render(SDL_Renderer* r, float w, float h) {
        layout(w, h);
        fillRect(r, {0, 0, w, h}, ColorRGBA::fromFloat(0.11f, 0.14f, 0.20f, 1.0f));

        g_fonts.drawTextLeft(m_statusText, m_statusRect, static_cast<int>(dp(13.0f)),
                             ColorRGBA{255, 255, 255, 255});

        std::string tTxt = (m_timeLimit > 0 && m_timerEnabled)
            ? (format_time(m_timeElapsed, true) + " / " + format_time(m_timeLimit, false))
            : format_time(m_timeElapsed, true);
        bool danger = (m_timeLimit > 0 && m_timerEnabled && (m_timeLimit - m_timeElapsed) <= 10.0);
        ColorRGBA tCol = danger ? ColorRGBA::fromFloat(1.0f, 0.30f, 0.30f, 1.0f)
                                : ColorRGBA{255, 255, 255, 255};
        g_fonts.drawTextRight(tTxt, m_timerRect, static_cast<int>(dp(13.0f)), tCol);

        m_sizeSpinner.renderButton(r);
        m_levelSpinner.renderButton(r);

        fillRoundedRect(r, m_newBtnRect, dp(4.0f), ColorRGBA::fromFloat(0.30f, 0.30f, 0.30f, 1.0f));
        g_fonts.drawTextCentered("Новая", m_newBtnRect, static_cast<int>(dp(9.0f)), ColorRGBA{255, 255, 255, 255});

        fillRoundedRect(r, m_customBtnRect, dp(4.0f), ColorRGBA::fromFloat(0.30f, 0.30f, 0.30f, 1.0f));
        g_fonts.drawTextCentered("Кастом", m_customBtnRect, static_cast<int>(dp(9.0f)), ColorRGBA{255, 255, 255, 255});

        ColorRGBA tasBg = m_tas.running ? ColorRGBA::fromFloat(0.35f, 0.85f, 0.40f, 1.0f)
                                        : ColorRGBA::fromFloat(0.85f, 0.85f, 0.85f, 1.0f);
        fillRoundedRect(r, m_tasBtnRect, dp(4.0f), tasBg);
        g_fonts.drawTextCentered("TAS", m_tasBtnRect, static_cast<int>(dp(9.0f)), ColorRGBA{20, 20, 20, 255});
        m_tasMovesSpinner.renderButton(r);

        std::string benchTxt = m_benchRunning ? "⏳ Идёт" : (m_hasBenchResults ? "Результаты" : "Бенчмарк");
        ColorRGBA benchBg = m_benchRunning ? ColorRGBA::fromFloat(0.55f, 0.35f, 0.10f, 1.0f)
                                           : ColorRGBA::fromFloat(0.25f, 0.45f, 0.65f, 1.0f);
        fillRoundedRect(r, m_benchBtnRect, dp(4.0f), benchBg);
        g_fonts.drawTextCentered(benchTxt, m_benchBtnRect, static_cast<int>(dp(9.0f)), ColorRGBA{255, 255, 255, 255});

        m_board.render(r);

        drawHomeIconButton(r, m_homeBtnRect);
        drawTimerIconButton(r, m_timerBtnRect, m_timerEnabled);
        drawKnightIconButton(r, m_knightBtnRect, m_knightMode);

        m_toggleSwitch.render(r);
        for (const auto& dot : m_colorDots) dot.render(r);

        m_sizeSpinner.renderDropdown(r, h);
        m_levelSpinner.renderDropdown(r, h);
        m_tasMovesSpinner.renderDropdown(r, h);

        if (m_customDialogOpen) renderCustomDialog(r, w, h);
        if (m_benchResultsOpen) renderBenchmarkResultsPopup(r, w, h);

        m_warningToast.render(r, w, h);
        m_benchOverlay.render(r, w, h);
        m_loadingOverlay.render(r, w, h);
    }

private:
    struct GenResult {
        bool done = false;
        CellSet mines;
        int solvable = -1;
    };

    struct BenchKey {
        int size, maxN, pct;
        bool operator==(const BenchKey& o) const {
            return size == o.size && maxN == o.maxN && pct == o.pct;
        }
    };
    struct BenchKeyHash {
        size_t operator()(const BenchKey& k) const {
            return (static_cast<size_t>(k.size) << 16) ^ (static_cast<size_t>(k.maxN) << 8) ^ static_cast<size_t>(k.pct);
        }
    };
    struct BenchStat {
        int tested = 0;
        int solvable = 0;
        bool skipped = false;
    };
    struct ActiveWorker {
        int maxN = 0;
        int pct = 0;
        double deadline = 0.0;
        int tested = 0;
        int solvable = 0;
    };

    std::string m_difficulty = "Средне";
    int m_currentSize = 20;
    int m_rows = 20;
    int m_cols = 20;
    int m_mineTotal = 60;
    int m_maxN = 6;
    float m_zoom = 1.0f;

    std::string m_toggleMode = "flag";
    bool m_firstClick = true;
    bool m_gameOver = false;
    bool m_won = false;
    bool m_tasUsed = false;
    bool m_infiniteMode = false;
    bool m_hardcoreMode = false;
    bool m_customMode = false;
    bool m_brutalMode = false;
    bool m_knightMode = false;
    int m_lastSolvable = -1;
    int m_currentQColor = 0;

    CellSet m_mines;
    CellSet m_revealed;
    CellSet m_flags;
    CellMap<std::vector<int>> m_questionMarks;
    CellSet m_generatedChunks;
    CellMap<double> m_blockedChunks;
    CellMap<std::vector<Cell>> m_neighborTable;
    CellMap<int> m_countCache;
    bool m_hasNeighborTable = false;

    bool m_timerEnabled = true;
    bool m_timerRunning = false;
    double m_timeElapsed = 0.0;
    int m_timeLimit = 0;
    double m_startTime = 0.0;

    std::atomic<int> m_generationId{0};
    bool m_generating = false;
    bool m_genOverlayShown = false;
    double m_genStartTs = 0.0;
    Cell m_genTarget{};
    std::mutex m_genMutex;
    GenResult m_genResult{};

    std::atomic<int> m_benchId{0};
    std::atomic<bool> m_benchStopFlag{false};
    bool m_benchRunning = false;
    bool m_benchStopping = false;
    double m_benchStopDeadline = 0.0;
    bool m_hasBenchResults = false;
    bool m_benchResultsOpen = false;
    float m_benchScrollX = 0.0f;
    float m_benchScrollY = 0.0f;
    bool m_benchDragging = false;
    float m_benchDragLastX = 0.0f;
    float m_benchDragLastY = 0.0f;
    float m_benchDragStartX = 0.0f;
    float m_benchDragStartY = 0.0f;
    RectF m_benchCopyBtnRect{};
    RectF m_benchCloseBtnRect{};

    std::mutex m_benchMutex;
    int m_benchTotalPhases = 0;
    std::unordered_map<int, ActiveWorker> m_benchActive;
    std::unordered_map<int, int> m_benchDonePerSize;
    std::unordered_set<int> m_benchFinishedSizes;
    std::unordered_map<BenchKey, BenchStat, BenchKeyHash> m_benchResults;

    bool m_customDialogOpen = false;
    int m_customSize = 20;
    int m_customMinePct = 20;
    int m_customMaxN = 5;
    std::array<int, 9> m_customPcts{};
    RectF m_custSizeMinus{}, m_custSizePlus{};
    RectF m_custMineMinus{}, m_custMinePlus{};
    RectF m_custMaxNMinus{}, m_custMaxNPlus{};
    std::array<RectF, 9> m_custPctMinus{}, m_custPctPlus{};
    RectF m_custStartBtn{}, m_custCancelBtn{};

    TAS m_tas;
    BoardView m_board;
    LoadingOverlay m_loadingOverlay;
    BenchmarkOverlay m_benchOverlay;
    WarningToast m_warningToast;
    ToggleSwitch m_toggleSwitch;
    StyledSpinner m_sizeSpinner;
    StyledSpinner m_levelSpinner;
    StyledSpinner m_tasMovesSpinner;
    std::array<ColorDot, 5> m_colorDots;

    std::string m_statusText = "Сапёр";
    float m_screenW = 1080.0f;
    float m_screenH = 2400.0f;

    RectF m_statusRect{}, m_timerRect{};
    RectF m_newBtnRect{}, m_customBtnRect{}, m_tasBtnRect{}, m_benchBtnRect{};
    RectF m_homeBtnRect{}, m_timerBtnRect{}, m_knightBtnRect{};

    std::mt19937 m_rng{std::random_device{}()};

    void onPointerDown(int64_t uid, float x, float y, bool rightButton) {
        if (m_loadingOverlay.blocksInput()) return;
        if (m_benchOverlay.visible) return;
        if (m_benchResultsOpen) {
            m_benchDragging = true;
            m_benchDragLastX = m_benchDragStartX = x;
            m_benchDragLastY = m_benchDragStartY = y;
            return;
        }
        if (m_customDialogOpen) return;

        if (m_sizeSpinner.open || m_levelSpinner.open || m_tasMovesSpinner.open) return;

        if (m_toggleSwitch.handleTouchDown(x, y)) return;

        m_board.onTouchDown(uid, x, y, rightButton);
    }

    void onPointerMove(int64_t uid, float x, float y) {
        if (m_benchResultsOpen && m_benchDragging) {
            m_benchScrollX -= (x - m_benchDragLastX);
            m_benchScrollY -= (y - m_benchDragLastY);
            m_benchScrollX = std::max(0.0f, m_benchScrollX);
            m_benchScrollY = std::max(0.0f, m_benchScrollY);
            m_benchDragLastX = x;
            m_benchDragLastY = y;
            return;
        }
        m_board.onTouchMove(uid, x, y);
    }

    void onPointerUp(int64_t uid, float x, float y) {
        if (m_loadingOverlay.blocksInput()) return;
        if (m_benchOverlay.visible) {
            m_benchOverlay.handleTouchUp(x, y);
            return;
        }
        if (m_benchResultsOpen) {
            bool wasTap = (std::hypot(x - m_benchDragStartX, y - m_benchDragStartY) < dp(15.0f));
            m_benchDragging = false;
            if (wasTap) {
                if (m_benchCopyBtnRect.contains(x, y)) copyBenchmarkLog();
                else if (m_benchCloseBtnRect.contains(x, y)) m_benchResultsOpen = false;
            }
            return;
        }
        if (m_customDialogOpen) {
            handleCustomDialogTouch(x, y);
            return;
        }

        if (m_sizeSpinner.open) { m_sizeSpinner.handleTouchUp(x, y); return; }
        if (m_levelSpinner.open) { m_levelSpinner.handleTouchUp(x, y); return; }
        if (m_tasMovesSpinner.open) { m_tasMovesSpinner.handleTouchUp(x, y); return; }

        if (m_sizeSpinner.handleTouchUp(x, y)) return;
        if (m_levelSpinner.handleTouchUp(x, y)) return;
        if (m_tasMovesSpinner.handleTouchUp(x, y)) return;

        if (m_newBtnRect.contains(x, y)) { newGame(); return; }
        if (m_customBtnRect.contains(x, y)) { m_customDialogOpen = true; return; }
        if (m_tasBtnRect.contains(x, y)) { toggleTas(); return; }
        if (m_benchBtnRect.contains(x, y)) { toggleBenchmark(); return; }

        if (m_homeBtnRect.contains(x, y)) { teleportToSpawn(); return; }
        if (m_timerBtnRect.contains(x, y)) { toggleTimer(); return; }
        if (m_knightBtnRect.contains(x, y)) { toggleKnightMode(); return; }

        for (int i = 0; i < 5; ++i) {
            if (m_colorDots[i].rect.contains(x, y)) {
                m_currentQColor = i;
                for (int j = 0; j < 5; ++j) m_colorDots[j].selected = (j == i);
                return;
            }
        }

        m_board.onTouchUp(uid, x, y);
    }

    void renderCustomDialog(SDL_Renderer* r, float w, float h) {
        fillRect(r, {0, 0, w, h}, ColorRGBA::fromFloat(0, 0, 0, 0.65f));
        float pw = std::min(dp(380.0f), w * 0.95f);
        float ph = std::min(dp(500.0f), h * 0.85f);
        float px = (w - pw) * 0.5f;
        float py = (h - ph) * 0.5f;

        fillRoundedRect(r, {px, py, pw, ph}, dp(12.0f), ColorRGBA::fromFloat(0.15f, 0.18f, 0.22f, 1.0f));
        drawRectOutline(r, {px, py, pw, ph}, ColorRGBA::fromFloat(0.35f, 0.42f, 0.52f, 1.0f), dp(1.5f));

        float pad = dp(12.0f);
        float y = py + pad;
        float innerW = pw - pad * 2.0f;

        g_fonts.drawTextCentered("Кастомный режим", {px + pad, y, innerW, dp(26.0f)},
                                 static_cast<int>(dp(15.0f)), ColorRGBA{255, 255, 255, 255});
        y += dp(34.0f);

        auto drawStepperRow = [&](const char* label, int val, RectF& minusR, RectF& plusR) {
            float rowH = dp(34.0f);
            g_fonts.drawTextLeft(label, {px + pad, y, innerW * 0.50f, rowH},
                                 static_cast<int>(dp(13.0f)), ColorRGBA{230, 230, 235, 255});
            float btnW = dp(38.0f);
            float valW = dp(52.0f);
            float rightX = px + pw - pad;
            plusR = {rightX - btnW, y, btnW, rowH};
            RectF valR{plusR.x - valW - dp(4.0f), y, valW, rowH};
            minusR = {valR.x - btnW - dp(4.0f), y, btnW, rowH};

            fillRoundedRect(r, minusR, dp(6.0f), ColorRGBA::fromFloat(0.28f, 0.34f, 0.42f, 1.0f));
            g_fonts.drawTextCentered("-", minusR, static_cast<int>(dp(16.0f)), ColorRGBA{255, 255, 255, 255});

            g_fonts.drawTextCentered(std::to_string(val), valR, static_cast<int>(dp(14.0f)),
                                     ColorRGBA::fromFloat(0.95f, 0.75f, 0.20f, 1.0f));

            fillRoundedRect(r, plusR, dp(6.0f), ColorRGBA::fromFloat(0.28f, 0.34f, 0.42f, 1.0f));
            g_fonts.drawTextCentered("+", plusR, static_cast<int>(dp(16.0f)), ColorRGBA{255, 255, 255, 255});
            y += rowH + dp(6.0f);
        };

        drawStepperRow("Размер поля:", m_customSize, m_custSizeMinus, m_custSizePlus);
        drawStepperRow("Мин %:", m_customMinePct, m_custMineMinus, m_custMinePlus);
        drawStepperRow("Max вокруг:", m_customMaxN, m_custMaxNMinus, m_custMaxNPlus);

        g_fonts.drawTextCentered("% клеток с числом 0..8 (сумма ~100):",
                                 {px + pad, y, innerW, dp(20.0f)},
                                 static_cast<int>(dp(11.0f)), ColorRGBA{200, 200, 210, 255});
        y += dp(24.0f);

        float cellW = (innerW - dp(8.0f)) / 3.0f;
        float cellH = dp(48.0f);
        for (int i = 0; i < 9; ++i) {
            int rIdx = i / 3;
            int cIdx = i % 3;
            float cx = px + pad + cIdx * (cellW + dp(4.0f));
            float cy = y + rIdx * (cellH + dp(4.0f));

            fillRoundedRect(r, {cx, cy, cellW, cellH}, dp(6.0f), ColorRGBA::fromFloat(0.20f, 0.24f, 0.30f, 1.0f));
            g_fonts.drawTextCentered(std::to_string(i), {cx, cy + dp(2.0f), cellW, dp(16.0f)},
                                     static_cast<int>(dp(11.0f)), ColorRGBA{180, 200, 220, 255});

            float sbW = dp(24.0f);
            float sbH = dp(24.0f);
            float sy = cy + dp(20.0f);
            m_custPctMinus[i] = {cx + dp(3.0f), sy, sbW, sbH};
            m_custPctPlus[i] = {cx + cellW - sbW - dp(3.0f), sy, sbW, sbH};

            fillRoundedRect(r, m_custPctMinus[i], dp(4.0f), ColorRGBA::fromFloat(0.32f, 0.36f, 0.44f, 1.0f));
            g_fonts.drawTextCentered("-", m_custPctMinus[i], static_cast<int>(dp(13.0f)), ColorRGBA{255, 255, 255, 255});

            g_fonts.drawTextCentered(std::to_string(m_customPcts[i]),
                                     {cx + sbW + dp(3.0f), sy, cellW - sbW * 2.0f - dp(6.0f), sbH},
                                     static_cast<int>(dp(12.0f)), ColorRGBA{255, 255, 255, 255});

            fillRoundedRect(r, m_custPctPlus[i], dp(4.0f), ColorRGBA::fromFloat(0.32f, 0.36f, 0.44f, 1.0f));
            g_fonts.drawTextCentered("+", m_custPctPlus[i], static_cast<int>(dp(13.0f)), ColorRGBA{255, 255, 255, 255});
        }

        float btnH = dp(40.0f);
        float btnY = py + ph - pad - btnH;
        float btnW = (innerW - dp(10.0f)) * 0.5f;
        m_custStartBtn = {px + pad, btnY, btnW, btnH};
        m_custCancelBtn = {px + pad + btnW + dp(10.0f), btnY, btnW, btnH};

        fillRoundedRect(r, m_custStartBtn, dp(6.0f), ColorRGBA::fromFloat(0.22f, 0.55f, 0.30f, 1.0f));
        g_fonts.drawTextCentered("Старт", m_custStartBtn, static_cast<int>(dp(13.0f)), ColorRGBA{255, 255, 255, 255});

        fillRoundedRect(r, m_custCancelBtn, dp(6.0f), ColorRGBA::fromFloat(0.45f, 0.25f, 0.25f, 1.0f));
        g_fonts.drawTextCentered("Отмена", m_custCancelBtn, static_cast<int>(dp(13.0f)), ColorRGBA{255, 255, 255, 255});
    }

    void handleCustomDialogTouch(float x, float y) {
        if (m_custSizeMinus.contains(x, y)) m_customSize = std::max(6, m_customSize - 2);
        else if (m_custSizePlus.contains(x, y)) m_customSize = std::min(40, m_customSize + 2);
        else if (m_custMineMinus.contains(x, y)) m_customMinePct = std::max(5, m_customMinePct - 5);
        else if (m_custMinePlus.contains(x, y)) m_customMinePct = std::min(45, m_customMinePct + 5);
        else if (m_custMaxNMinus.contains(x, y)) m_customMaxN = std::max(3, m_customMaxN - 1);
        else if (m_custMaxNPlus.contains(x, y)) m_customMaxN = std::min(8, m_customMaxN + 1);
        else if (m_custCancelBtn.contains(x, y)) m_customDialogOpen = false;
        else if (m_custStartBtn.contains(x, y)) {
            m_customDialogOpen = false;
            m_infiniteMode = false;
            m_hardcoreMode = false;
            m_customMode = true;
            m_brutalMode = false;
            m_rows = m_cols = m_customSize;
            m_mineTotal = std::max(1, (m_customSize * m_customSize * m_customMinePct) / 100);
            m_maxN = m_customMaxN;
            newGame();
        } else {
            for (int i = 0; i < 9; ++i) {
                if (m_custPctMinus[i].contains(x, y)) {
                    m_customPcts[i] = std::max(0, m_customPcts[i] - 5);
                    break;
                }
                if (m_custPctPlus[i].contains(x, y)) {
                    m_customPcts[i] = std::min(100, m_customPcts[i] + 5);
                    break;
                }
            }
        }
    }

    void renderBenchmarkResultsPopup(SDL_Renderer* r, float w, float h) {
        std::lock_guard<std::mutex> lk(m_benchMutex);
        fillRect(r, {0, 0, w, h}, ColorRGBA::fromFloat(0, 0, 0, 0.72f));

        float pw = w * 0.98f;
        float ph = h * 0.94f;
        float px = (w - pw) * 0.5f;
        float py = (h - ph) * 0.5f;

        fillRoundedRect(r, {px, py, pw, ph}, dp(10.0f), ColorRGBA::fromFloat(0.15f, 0.18f, 0.22f, 1.0f));
        drawRectOutline(r, {px, py, pw, ph}, ColorRGBA::fromFloat(0.30f, 0.35f, 0.42f, 1.0f), dp(1.5f));

        float pad = dp(8.0f);
        float y = py + pad;
        float innerW = pw - pad * 2.0f;

        int totalTested = 0, totalSolvable = 0;
        for (const auto& kv : m_benchResults) {
            totalTested += kv.second.tested;
            totalSolvable += kv.second.solvable;
        }
        double overallPct = (totalTested > 0) ? (100.0 * totalSolvable / totalTested) : 0.0;

        char infoBuf[256];
        std::snprintf(infoBuf, sizeof(infoBuf), "Всего тестов: %d   |   Решаемых: %d (%.1f%%)",
                      totalTested, totalSolvable, overallPct);
        g_fonts.drawTextCentered(infoBuf, {px + pad, y, innerW, dp(22.0f)},
                                 static_cast<int>(dp(11.0f)), ColorRGBA::fromFloat(0.95f, 0.75f, 0.20f, 1.0f));
        y += dp(24.0f);

        g_fonts.drawTextCentered("В ячейке: % решаемых (сверху) и число тестов (снизу). Свайпайте таблицу.",
                                 {px + pad, y, innerW, dp(18.0f)},
                                 static_cast<int>(dp(9.0f)), ColorRGBA::fromFloat(0.75f, 0.75f, 0.80f, 1.0f));
        y += dp(22.0f);

        float btnH = dp(40.0f);
        float tableH = ph - (y - py) - btnH - pad * 2.0f;
        RectF tableArea{px + pad, y, innerW, tableH};

        std::vector<int> pcts;
        for (int p = BENCH_PCT_FROM; p >= BENCH_PCT_TO; --p) pcts.push_back(p);

        float colWLabel = dp(58.0f);
        float colWVal = dp(44.0f);
        float headerH = dp(28.0f);
        float rowH = dp(32.0f);
        float gap = dp(1.0f);

        float totalTableW = colWLabel + pcts.size() * (colWVal + gap);
        float totalTableH = headerH + BENCH_SIZES.size() * (dp(22.0f) + BENCH_MAX_NS.size() * (rowH + gap));

        m_benchScrollX = std::clamp(m_benchScrollX, 0.0f, std::max(0.0f, totalTableW - tableArea.w));
        m_benchScrollY = std::clamp(m_benchScrollY, 0.0f, std::max(0.0f, totalTableH - tableArea.h));

        SDL_Rect clip = tableArea.toSDLInt();
        SDL_RenderSetClipRect(r, &clip);

        auto cellBg = [](double sp) -> ColorRGBA {
            if (sp >= 70.0) return ColorRGBA::fromFloat(0.20f, 0.55f, 0.25f, 1.0f);
            if (sp >= 50.0) return ColorRGBA::fromFloat(0.35f, 0.55f, 0.20f, 1.0f);
            if (sp >= 30.0) return ColorRGBA::fromFloat(0.55f, 0.50f, 0.15f, 1.0f);
            if (sp >= 15.0) return ColorRGBA::fromFloat(0.62f, 0.36f, 0.15f, 1.0f);
            return ColorRGBA::fromFloat(0.58f, 0.16f, 0.16f, 1.0f);
        };

        float curY = tableArea.y - m_benchScrollY;
        float startX = tableArea.x - m_benchScrollX;

        ColorRGBA hdrBg = ColorRGBA::fromFloat(0.22f, 0.28f, 0.36f, 1.0f);
        fillRect(r, {startX, curY, colWLabel, headerH}, hdrBg);
        g_fonts.drawTextCentered("Разм/MaxN", {startX, curY, colWLabel, headerH},
                                 static_cast<int>(dp(9.0f)), ColorRGBA{255, 255, 255, 255});
        for (size_t i = 0; i < pcts.size(); ++i) {
            float cx = startX + colWLabel + gap + i * (colWVal + gap);
            fillRect(r, {cx, curY, colWVal, headerH}, hdrBg);
            g_fonts.drawTextCentered(std::to_string(pcts[i]) + "%", {cx, curY, colWVal, headerH},
                                     static_cast<int>(dp(8.0f)), ColorRGBA{255, 255, 255, 255});
        }
        curY += headerH + gap;

        for (int size : BENCH_SIZES) {
            float sepH = dp(20.0f);
            fillRect(r, {startX, curY, totalTableW, sepH}, ColorRGBA::fromFloat(0.13f, 0.16f, 0.20f, 1.0f));
            std::string sepTxt = "─────  " + std::to_string(size) + " × " + std::to_string(size) + "  ─────";
            g_fonts.drawTextCentered(sepTxt, {tableArea.x, curY, tableArea.w, sepH},
                                     static_cast<int>(dp(10.0f)), ColorRGBA::fromFloat(0.95f, 0.75f, 0.20f, 1.0f));
            curY += sepH + gap;

            for (size_t iN = 0; iN < BENCH_MAX_NS.size(); ++iN) {
                int maxN = BENCH_MAX_NS[iN];
                if (curY + rowH >= tableArea.y && curY <= tableArea.y + tableArea.h) {
                    ColorRGBA rBg = (iN % 2 == 0) ? ColorRGBA::fromFloat(0.17f, 0.20f, 0.25f, 1.0f)
                                                  : ColorRGBA::fromFloat(0.15f, 0.18f, 0.22f, 1.0f);
                    fillRect(r, {startX, curY, colWLabel, rowH}, rBg);
                    g_fonts.drawTextCentered("max " + std::to_string(maxN), {startX, curY, colWLabel, rowH},
                                             static_cast<int>(dp(9.0f)), ColorRGBA{230, 230, 240, 255});

                    for (size_t ip = 0; ip < pcts.size(); ++ip) {
                        float cx = startX + colWLabel + gap + ip * (colWVal + gap);
                        if (cx + colWVal < tableArea.x || cx > tableArea.x + tableArea.w) continue;
                        auto it = m_benchResults.find(BenchKey{size, maxN, pcts[ip]});
                        if (it == m_benchResults.end() || it->second.skipped || it->second.tested == 0) {
                            fillRect(r, {cx, curY, colWVal, rowH}, ColorRGBA::fromFloat(0.10f, 0.10f, 0.12f, 1.0f));
                            g_fonts.drawTextCentered("✖", {cx, curY, colWVal, rowH},
                                                     static_cast<int>(dp(9.0f)), ColorRGBA{130, 130, 140, 255});
                        } else {
                            double sp = 100.0 * it->second.solvable / it->second.tested;
                            char cellBuf[32];
                            std::snprintf(cellBuf, sizeof(cellBuf), "%.0f%%\n%d", sp, it->second.tested);
                            fillRect(r, {cx, curY, colWVal, rowH}, cellBg(sp));
                            g_fonts.drawTextCentered(cellBuf, {cx, curY, colWVal, rowH},
                                                     static_cast<int>(dp(8.0f)), ColorRGBA{255, 255, 255, 255});
                        }
                    }
                }
                curY += rowH + gap;
            }
        }

        SDL_RenderSetClipRect(r, nullptr);

        float btnY = py + ph - pad - btnH;
        float btnW = (innerW - dp(8.0f)) * 0.5f;
        m_benchCopyBtnRect = {px + pad, btnY, btnW, btnH};
        m_benchCloseBtnRect = {px + pad + btnW + dp(8.0f), btnY, btnW, btnH};

        fillRoundedRect(r, m_benchCopyBtnRect, dp(6.0f), ColorRGBA::fromFloat(0.25f, 0.45f, 0.65f, 1.0f));
        g_fonts.drawTextCentered("Копировать лог", m_benchCopyBtnRect,
                                 static_cast<int>(dp(12.0f)), ColorRGBA{255, 255, 255, 255});

        fillRoundedRect(r, m_benchCloseBtnRect, dp(6.0f), ColorRGBA::fromFloat(0.40f, 0.40f, 0.45f, 1.0f));
        g_fonts.drawTextCentered("Закрыть", m_benchCloseBtnRect,
                                 static_cast<int>(dp(12.0f)), ColorRGBA{255, 255, 255, 255});
    }
};

// =====================================================================
// ТОЧКА ВХОДА ПРИЛОЖЕНИЯ (SDL2 MAIN)
// =====================================================================

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        return 1;
    }

    SDL_DisplayMode dm;
    int winW = 1080, winH = 2200;
    if (SDL_GetCurrentDisplayMode(0, &dm) == 0 && dm.w > 0 && dm.h > 0) {
        winW = dm.w;
        winH = dm.h;
    }

    g_dpScale = std::clamp(static_cast<float>(std::min(winW, winH)) / 360.0f, 1.2f, 4.0f);

    SDL_Window* window = SDL_CreateWindow(
        "Сапёр",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        winW, winH,
        SDL_WINDOW_SHOWN | SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_RESIZABLE
    );
    if (!window) {
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(
        window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC
    );
    if (!renderer) {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    g_fonts.init(renderer);

    {
        Minesweeper app;
        bool running = true;
        double lastTime = nowSeconds();

        while (running) {
            SDL_Event ev;
            while (SDL_PollEvent(&ev)) {
                if (ev.type == SDL_QUIT) {
                    running = false;
                } else if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_AC_BACK) {
                    running = false;
                } else {
                    app.handleEvent(ev);
                }
            }

            double curTime = nowSeconds();
            double dt = std::min(0.1, std::max(0.0, curTime - lastTime));
            lastTime = curTime;

            int curW = winW, curH = winH;
            SDL_GetRendererOutputSize(renderer, &curW, &curH);
            g_dpScale = std::clamp(static_cast<float>(std::min(curW, curH)) / 360.0f, 1.2f, 4.0f);

            app.update(dt);
            app.render(renderer, static_cast<float>(curW), static_cast<float>(curH));

            SDL_RenderPresent(renderer);
            SDL_Delay(8);
        }
    }

    g_fonts.shutdown();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
    //член
}

