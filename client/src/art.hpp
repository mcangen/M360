// Colores y fondo a partir de la portada. Adaptado de ytm-rs (src/art.rs y src/shader.rs, GPL-3.0), que parte de Kawarp
// (MIT, Better Lyrics). ytm-rs calcula el ruido en cada píxel; aquí se calcula en los vértices de una malla pequeña y la
// GPU interpola entre ellos la portada, ya desenfocada.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace art {
constexpr int SIZE = 64;
constexpr float TINT = 0.45f, TINT_LUMA = 110, ACCENT_LUMA = 90, VIVID_SCORE = 0.05f, VIVID_SHARE = 0.015f, GREYSCALE = 0.05f;
constexpr int HUE_BINS = 12;

struct Rgb { float r = 0, g = 0, b = 0; };  // 0..255
struct Art { std::vector<uint8_t> rgba; Rgb accent{200, 200, 205}; };

inline float luma(Rgb c) { return 0.299f * c.r + 0.587f * c.g + 0.114f * c.b; }

// rgba: imagen cuadrada o no, w x h. Devuelve la versión de 64 x 64 desenfocada y el color de acento.
inline Art process(const uint8_t* rgba, int w, int h) {
  std::vector<Rgb> px(size_t(SIZE) * SIZE);
  for (int y = 0; y < SIZE; ++y)
    for (int x = 0; x < SIZE; ++x) {
      const uint8_t* p = rgba + 4 * (size_t(y * h / SIZE) * size_t(w) + size_t(x * w / SIZE));
      px[size_t(y) * SIZE + size_t(x)] = {float(p[0]), float(p[1]), float(p[2])};
    }

  // Un color solo cuenta donde se ve: en lo casi negro la saturación es ruido.
  struct Bin { float score = 0, r = 0, g = 0, b = 0; int n = 0; } bins[HUE_BINS];
  int vivid = 0;
  float colour = 0;
  for (const Rgb& c : px) {
    const float hi = std::max({c.r, c.g, c.b}), lo = std::min({c.r, c.g, c.b}), chroma = (hi - lo) / 255;
    colour += chroma;
    const float score = chroma * (hi / 255);
    if (score < VIVID_SCORE) continue;
    ++vivid;
    float hue = hi == c.r ? (c.g - c.b) / (hi - lo) : hi == c.g ? 2 + (c.b - c.r) / (hi - lo) : 4 + (c.r - c.g) / (hi - lo);
    if (hue < 0) hue += 6;
    Bin& bin = bins[std::min(HUE_BINS - 1, int(hue / 6 * HUE_BINS))];
    bin.score += score; bin.r += c.r * score; bin.g += c.g * score; bin.b += c.b * score; ++bin.n;
  }
  Art out;
  const bool grey = colour / float(px.size()) < GREYSCALE || float(vivid) < VIVID_SHARE * float(px.size());
  if (!grey) {
    const Bin& best = *std::max_element(std::begin(bins), std::end(bins), [](const Bin& a, const Bin& b) { return a.score < b.score; });
    Rgb c{best.r / best.score, best.g / best.score, best.b / best.score};
    // Tiene que leerse sobre fondo oscuro: primero se aclara sin cambiar el tono y, si no basta, se acerca al blanco.
    const float hi = std::max({c.r, c.g, c.b}), scale = std::min(255 / std::max(hi, 1.f), std::max(1.f, ACCENT_LUMA / std::max(luma(c), 1.f)));
    c = {c.r * scale, c.g * scale, c.b * scale};
    if (const float l = luma(c); l < ACCENT_LUMA) {
      const float t = (ACCENT_LUMA - l) / (255 - l);
      c = {c.r + (255 - c.r) * t, c.g + (255 - c.g) * t, c.b + (255 - c.b) * t};
    }
    out.accent = c;
    // Lo oscuro se tiñe un poco con el acento, apagado para que no brille más que la portada.
    const float dim = std::min(1.f, TINT_LUMA / std::max(luma(c), 1.f));
    for (Rgb& p : px) {
      const float t = TINT * (1 - std::min(1.f, luma(p) / 128));
      p = {p.r + (c.r * dim - p.r) * t, p.g + (c.g * dim - p.g) * t, p.b + (c.b * dim - p.b) * t};
    }
  }

  // Seis pasadas de caja se parecen mucho a un desenfoque gaussiano amplio.
  std::vector<Rgb> tmp(px.size());
  constexpr int RADIUS = 4;
  for (int pass = 0; pass < 6; ++pass)
    for (int axis = 0; axis < 2; ++axis) {
      for (int y = 0; y < SIZE; ++y)
        for (int x = 0; x < SIZE; ++x) {
          Rgb sum;
          for (int d = -RADIUS; d <= RADIUS; ++d) {
            const int sx = axis ? x : std::clamp(x + d, 0, SIZE - 1), sy = axis ? std::clamp(y + d, 0, SIZE - 1) : y;
            const Rgb& p = px[size_t(sy) * SIZE + size_t(sx)];
            sum.r += p.r; sum.g += p.g; sum.b += p.b;
          }
          constexpr float N = 2 * RADIUS + 1;
          tmp[size_t(y) * SIZE + size_t(x)] = {sum.r / N, sum.g / N, sum.b / N};
        }
      px.swap(tmp);
    }
  out.rgba.resize(px.size() * 4);
  for (size_t i = 0; i < px.size(); ++i) {
    // La saturación del tema ytm-rs se aplica aquí, una sola vez, en lugar de en cada cuadro.
    const float l = luma(px[i]);
    auto channel = [&](float v) { return uint8_t(std::clamp(l + (v - l) * (grey ? 1.f : 1.5f), 0.f, 255.f)); };
    out.rgba[4 * i] = channel(px[i].r);
    out.rgba[4 * i + 1] = channel(px[i].g);
    out.rgba[4 * i + 2] = channel(px[i].b);
    out.rgba[4 * i + 3] = 255;
  }
  return out;
}

// Ruido simplex 2D, el mismo del shader original.
inline float snoise(float vx, float vy) {
  auto mod289 = [](float x) { return x - std::floor(x / 289) * 289; };
  auto permute = [&](float x) { return mod289((x * 34 + 1) * x); };
  constexpr float C0 = 0.211324865405187f, C1 = 0.366025403784439f, C2 = -0.577350269189626f, C3 = 0.024390243902439f;
  const float s = (vx + vy) * C1;
  float ix = std::floor(vx + s), iy = std::floor(vy + s);
  const float t = (ix + iy) * C0, x0 = vx - ix + t, y0 = vy - iy + t;
  const float i1x = x0 > y0 ? 1.f : 0.f, i1y = 1 - i1x;
  const float px[3] = {x0, x0 + C0 - i1x, x0 + C2}, py[3] = {y0, y0 + C0 - i1y, y0 + C2};
  const float ox[3] = {0, i1x, 1}, oy[3] = {0, i1y, 1};
  ix = mod289(ix);
  iy = mod289(iy);
  float total = 0;
  for (int k = 0; k < 3; ++k) {
    const float p = permute(permute(iy + oy[k]) + ix + ox[k]);
    float m = std::max(0.5f - px[k] * px[k] - py[k] * py[k], 0.f);
    m *= m;
    m *= m;
    const float f = p * C3, x = 2 * (f - std::floor(f)) - 1, h = std::fabs(x) - 0.5f, a0 = x - std::floor(x + 0.5f);
    m *= 1.79284291400159f - 0.85373472095314f * (a0 * a0 + h * h);
    total += m * (a0 * px[k] + h * py[k]);
  }
  return 130 * total;
}

// Punto de la portada que corresponde a (u, v) de la pantalla en ese instante, siempre entre 0 y 1.
inline void warp(float u, float v, float seconds, float intensity, float scale, float& outU, float& outV) {
  u = (u - 0.5f) / scale + 0.5f;
  v = (v - 0.5f) / scale + 0.5f;
  const float t = seconds * 0.05f, d = std::sqrt((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f));
  const float k = std::clamp(d / 0.7f, 0.f, 1.f), centre = 1 - k * k * (3 - 2 * k);
  const float n1 = snoise(u * 0.35f + t, v * 0.35f + t * 0.7f), n2 = snoise(u * 0.35f - t * 0.8f + 50, v * 0.35f + t * 0.5f + 50);
  const float n3 = snoise(u * 0.9f + t * 1.2f + 100, v * 0.9f - t), n4 = snoise(u * 0.9f - t, v * 0.9f + t * 1.1f + 100);
  outU = std::clamp(u + (n1 * 0.65f + n3 * 0.35f) * centre * intensity, 0.01f, 0.99f);
  outV = std::clamp(v + (n2 * 0.65f + n4 * 0.35f) * centre * intensity, 0.01f, 0.99f);
}
}  // namespace art
