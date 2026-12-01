// Colores, iconos, mando y teclado. Los colores y las medidas salen del tema de ytm-rs (src/theme.rs, GPL-3.0).
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gfx.hpp"

namespace ui {
using gfx::Color;
enum { F_BODY, F_SEMI, F_SMALL, F_EYEBROW, F_TITLE, F_HERO, F_LYRIC, F_ICON, F_ICON_BIG };
const Color BG = gfx::rgb(0x0c0a0e), TEXT = gfx::rgb(0xf2f0f5), DIM = gfx::rgb(0xb2acba), FAINT = gfx::rgb(0x827c8c),
            MENU = gfx::rgb(0x262229), BAR = gfx::rgb(0x0a090b), DARK = gfx::rgb(0x0f0f0f), DEFAULT_ACCENT = gfx::rgb(0xf2a33c);
inline Color glass(float a) { return {1, 1, 1, a}; }
inline Color shade(float a) { return {0, 0, 0, a}; }
inline Color fade(Color c, float a) { c.a *= a; return c; }

// Códigos de Lucide.
enum Icon {
  HOUSE = 0xe0f5, COMPASS = 0xe09b, LIBRARY = 0xe100, SEARCH = 0xe151, LEFT = 0xe06e, RIGHT = 0xe06f, UP = 0xe070, DOWN = 0xe06d,
  PREVIOUS = 0xe15f, NEXT = 0xe160, SHUFFLE = 0xe15e, REPEAT = 0xe146, REPEAT_ONE = 0xe1fd, VOLUME = 0xe1ab, MUTED = 0xe1ac,
  HEART = 0xe0f2, QUEUE = 0xe2e0, MIC = 0xe349, USER = 0xe19f, EXIT = 0xe10e, MUSIC = 0xe122, PLAY = 0xe13c
};
inline const std::vector<int> ICONS = {HOUSE, COMPASS, LIBRARY, SEARCH, LEFT, RIGHT, UP, DOWN, PREVIOUS, NEXT, SHUFFLE, REPEAT,
                                       REPEAT_ONE, VOLUME, MUTED, HEART, QUEUE, MIC, USER, EXIT, MUSIC, PLAY};

// Centra el dibujo del icono, no su caja de texto.
inline void icon(gfx::Gfx& g, Icon code, float cx, float cy, Color c, int font = F_ICON) {
  const gfx::Glyph* gl = gfx::glyph(g.fonts[size_t(font)], code);
  if (!gl) return;
  const float w = gl->x1 - gl->x0, h = gl->y1 - gl->y0, p[4] = {1, 0, 0, 0};
  gfx::quad(g, gfx::TEXT, g.atlas.set, p, std::round(cx - w / 2), std::round(cy - h / 2), w, h, c, gl->u0, gl->v0, gl->u1, gl->v1);
}
// Texto en una línea, recortado a `width` y centrado en vertical sobre cy. align: 0 izquierda, 1 centro, 2 derecha.
inline float label(gfx::Gfx& g, int font, const std::string& s, float x, float cy, float width, Color c, int align = 0) {
  const std::string fit = gfx::ellipsize(g, font, s, width);
  return gfx::text(g, font, fit, x, cy - g.fonts[size_t(font)].lineH / 2, c, align);
}
inline float lineH(gfx::Gfx& g, int font) { return g.fonts[size_t(font)].lineH; }
inline void circle(gfx::Gfx& g, float cx, float cy, float radius, Color c) {
  gfx::rect(g, cx - radius, cy - radius, 2 * radius, 2 * radius, c, radius);
}
inline void playGlyph(gfx::Gfx& g, float cx, float cy, float r, Color c, bool playing) {
  if (playing) {
    gfx::rect(g, cx - r * 0.7f, cy - r * 0.85f, r * 0.5f, r * 1.7f, c, 1.5f);
    gfx::rect(g, cx + r * 0.2f, cy - r * 0.85f, r * 0.5f, r * 1.7f, c, 1.5f);
  } else gfx::triangle(g, cx - r * 0.6f, cy - r, cx - r * 0.6f, cy + r, cx + r * 1.05f, cy, c);
}
// Puntos que giran según el reloj, no según los cuadros por segundo.
inline void spinner(gfx::Gfx& g, float cx, float cy, float radius, uint64_t now, Color accent, float alpha = 1) {
  constexpr int DOTS = 10;
  const float head = float(now % 1000) * DOTS / 1000, size = radius * 0.36f;
  for (int i = 0; i < DOTS; ++i) {
    const float angle = float(i) * 6.2831853f / DOTS, behind = std::fmod(head - float(i) + DOTS, float(DOTS));
    gfx::rect(g, cx + std::sin(angle) * radius - size / 2, cy - std::cos(angle) * radius - size / 2, size, size,
              fade(accent, alpha * (1 - 0.85f * behind / DOTS)), size / 2);
  }
}
struct Hint { const char* button; const char* text; };
// Dibuja las ayudas que quepan, en orden de importancia.
inline void hints(gfx::Gfx& g, float x, float cy, float right, std::initializer_list<Hint> list) {
  const float h = lineH(g, F_SMALL) + 8;
  for (const auto& i : list) {
    const float w = std::max(h, gfx::textWidth(g, F_SMALL, i.button) + 16), text = gfx::textWidth(g, F_SMALL, i.text);
    if (x + w + 8 + text > right) return;
    gfx::rect(g, x, cy - h / 2, w, h, glass(0.12f), h / 2);
    label(g, F_SMALL, i.button, x + w / 2, cy, w, TEXT, 1);
    label(g, F_SMALL, i.text, x + w + 8, cy, text + 1, DIM);
    x += w + 8 + text + 18;
  }
}
}  // namespace ui

struct Input {
  enum { UP, DOWN, LEFT, RIGHT, A, B, X, Y, BACK, LB, RB, START, LT, RT, N };
  bool held[N] = {}, pad[N] = {}, fired[N] = {};
  uint64_t since[N] = {}, repeated[N] = {};
  void set(int b, bool down, uint64_t now) {
    if (down && !held[b]) { fired[b] = true; since[b] = repeated[b] = now; }
    held[b] = down;
  }
  // El mando se consulta en cada cuadro: solo sus cambios cuentan, así no borra las teclas del escritorio.
  void setPad(int b, bool down, uint64_t now) { if (down != pad[b]) { pad[b] = down; set(b, down, now); } }
  void repeat(uint64_t now) {
    for (int b : {UP, DOWN, LEFT, RIGHT, LT, RT})
      if (held[b] && now - since[b] > 380 && now - repeated[b] > 110) { fired[b] = true; repeated[b] = now; }
  }
  bool hit(int b) { const bool f = fired[b]; fired[b] = false; return f; }
};

struct Keyboard {
  static constexpr size_t MAX = 40, MIN = 2;
  const std::vector<std::vector<std::string>> rows = {
      {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"},
      {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p"},
      {"a", "s", "d", "f", "g", "h", "j", "k", "l", "ñ"},
      {"z", "x", "c", "v", "b", "n", "m", "'", "-", "."}};
  int row = 1, col = 0;
  std::string text;
  static bool tail(char c) { return (static_cast<unsigned char>(c) & 0xc0) == 0x80; }  // byte interior de un carácter UTF-8
  static size_t length(const std::string& s) { return size_t(std::count_if(s.begin(), s.end(), [](char c) { return !tail(c); })); }
  void move(int dx, int dy) {
    row = std::clamp(row + dy, 0, int(rows.size()) - 1);
    const int n = int(rows[size_t(row)].size());
    col = (col + dx + n) % n;
  }
  void type(const std::string& key) { if (length(text) < MAX) text += key; }
  void erase() {
    while (!text.empty() && tail(text.back())) text.pop_back();
    if (!text.empty()) text.pop_back();
  }
  std::string query() const {
    const auto first = text.find_first_not_of(' ');
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(' ') - first + 1);
  }
};
