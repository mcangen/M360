// Cola de reproducción: orden, mezcla y repetición. Sin red ni sonido, para poder probarla.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <random>
#include "music.hpp"

struct Queue {
  enum Repeat { OFF, ALL, ONE };
  std::vector<music::Item> items;
  int index = -1;
  bool shuffled = false;
  int repeat = OFF;
  std::mt19937 random{std::random_device{}()};

  const music::Item* current() const { return index >= 0 && size_t(index) < items.size() ? &items[size_t(index)] : nullptr; }

  void set(std::vector<music::Item> list, int start) {
    items = std::move(list);
    index = items.empty() ? -1 : std::clamp(start, 0, int(items.size()) - 1);
    original = items;
    if (shuffled) mix();
  }
  // La canción que suena pasa al principio y el resto se mezcla. Al quitar la mezcla vuelve el orden original.
  void toggleShuffle() {
    shuffled = !shuffled;
    if (shuffled) { mix(); return; }
    const std::string id = current() ? current()->id : "";
    items = original;
    const auto at = std::find_if(items.begin(), items.end(), [&](const auto& i) { return i.id == id; });
    index = items.empty() ? -1 : at == items.end() ? 0 : int(at - items.begin());
  }
  // automatic: la canción terminó sola; solo entonces se repite una misma. Devuelve false si la cola acabó.
  bool next(bool automatic) {
    if (items.empty()) return false;
    if (automatic && repeat == ONE) return true;
    if (index + 1 < int(items.size())) { ++index; return true; }
    if (repeat != ALL) return false;
    index = 0;
    return true;
  }
  bool previous() {
    if (items.empty()) return false;
    if (index > 0) --index;
    else if (repeat == ALL) index = int(items.size()) - 1;
    return true;
  }

 private:
  std::vector<music::Item> original;
  void mix() {
    if (items.size() < 2) return;
    std::swap(items[0], items[size_t(index)]);
    std::shuffle(items.begin() + 1, items.end(), random);
    index = 0;
  }
};
