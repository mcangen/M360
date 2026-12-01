// Trabajo en segundo plano (listas, letras, imágenes y música propia) y caché de portadas en la GPU.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <deque>
#include <functional>
#include <set>
#include "art.hpp"
#include "gfx.hpp"
#include "local.hpp"
#include "lyrics.hpp"
#include "stb_image.h"

namespace loader {
constexpr int THUMB = 160, COVER = 480;

struct Job {
  enum Type { LIST, THUMBNAIL, COVER_ART, LYRICS, SCAN } type = LIST;
  uint64_t stamp = 0;  // a qué pantalla o canción pertenece
  size_t slot = 0;     // sección de la pantalla
  std::function<music::Page(yt::Transport&)> fetch;
  std::string url, fallback;
  std::vector<std::string> mirrors;
  music::Item song;
};
struct Result { Job job; music::Page page; std::vector<uint8_t> rgba; art::Art art; lyrics::Lines lines; std::shared_ptr<local::Library> library; };

// Recorta la imagen a un cuadrado centrado y la lleva a size x size. Devuelve vacío si no es JPEG o PNG válido.
inline std::vector<uint8_t> decodeSquare(const std::string& body, int size) {
  auto* bytes = reinterpret_cast<const stbi_uc*>(body.data());
  int w = 0, h = 0, n = 0;
  // No se decodifican tamaños arbitrarios que llegan por la red.
  if (!stbi_info_from_memory(bytes, int(body.size()), &w, &h, &n) || w < 1 || h < 1 || w > 2048 || h > 2048) return {};
  stbi_uc* px = stbi_load_from_memory(bytes, int(body.size()), &w, &h, &n, 4);
  if (!px) return {};
  std::vector<uint8_t> out(size_t(size) * size_t(size) * 4);
  const int side = std::min(w, h), left = (w - side) / 2, top = (h - side) / 2;
  const float step = float(side) / float(size);
  for (int y = 0; y < size; ++y) {
    const float sy = std::clamp((float(y) + 0.5f) * step - 0.5f, 0.f, float(side - 1));
    const int y0 = int(sy), y1 = std::min(y0 + 1, side - 1);
    const float fy = sy - float(y0);
    for (int x = 0; x < size; ++x) {
      const float sx = std::clamp((float(x) + 0.5f) * step - 0.5f, 0.f, float(side - 1));
      const int x0 = int(sx), x1 = std::min(x0 + 1, side - 1);
      const float fx = sx - float(x0);
      auto at = [&](int px_, int py_) { return px + 4 * (size_t(top + py_) * size_t(w) + size_t(left + px_)); };
      const stbi_uc *a = at(x0, y0), *b = at(x1, y0), *c = at(x0, y1), *d = at(x1, y1);
      uint8_t* to = &out[4 * (size_t(y) * size_t(size) + size_t(x))];
      for (int k = 0; k < 4; ++k)
        to[k] = uint8_t((a[k] * (1 - fx) + b[k] * fx) * (1 - fy) + (c[k] * (1 - fx) + d[k] * fx) * fy + 0.5f);
    }
  }
  stbi_image_free(px);
  return out;
}
// Algunos servidores de portadas no contestan: plazo corto y después las copias que indica Audius.
inline std::vector<uint8_t> picture(yt::Transport& net, const std::string& url, const std::vector<std::string>& mirrors, int size) {
  if (url.starts_with(local::ART)) return decodeSquare(local::picture(url), size);
  const auto path = url.find('/', 8);  // tras "https://"
  for (size_t i = 0; path != std::string::npos && i <= mirrors.size(); ++i) {
    const std::string from = i ? mirrors[i - 1] + url.substr(path) : url;
    if ((i && from == url) || !yt::publicUrl(from)) continue;
    const auto r = music::fetch(net, from, 2 * 1024 * 1024, 5000, false);
    auto out = yt::failureOf(r) == yt::Failure::NONE ? decodeSquare(r.body, size) : std::vector<uint8_t>{};
    if (!out.empty() || net.cancelled()) return out;
    LOG("m360: imagen no disponible, estado %ld, %u bytes, %s: %.160s", r.status, unsigned(r.body.size()), r.error.c_str(), from.c_str());
  }
  return {};
}

// Varios hilos que comparten una cola de trabajos.
class Worker {
 public:
  bool start(const char* name, int count) {
    for (int i = 0; i < count; ++i) {
      SDL_Thread* t = yt::worker([](void* p) { static_cast<Worker*>(p)->loop(); return 0; }, name, this);
      if (!t) return false;
      threads.push_back(t);
    }
    return mu && cv;
  }
  ~Worker() {
    quit = true;
    SDL_LockMutex(mu);
    SDL_BroadcastCondition(cv);
    SDL_UnlockMutex(mu);
    for (SDL_Thread* t : threads) SDL_WaitThread(t, nullptr);
    SDL_DestroyCondition(cv);
    SDL_DestroyMutex(mu);
  }
  void add(Job job, bool first = false) {
    SDL_LockMutex(mu);
    if (first) jobs.push_front(std::move(job)); else jobs.push_back(std::move(job));
    SDL_SignalCondition(cv);
    SDL_UnlockMutex(mu);
  }
  template <class Test> void drop(Test test) {
    SDL_LockMutex(mu);
    std::erase_if(jobs, test);
    SDL_UnlockMutex(mu);
  }
  bool pop(Result& r) {
    SDL_LockMutex(mu);
    const bool ok = !results.empty();
    if (ok) { r = std::move(results.front()); results.pop_front(); }
    SDL_UnlockMutex(mu);
    return ok;
  }

 private:
  SDL_Mutex* mu = SDL_CreateMutex();
  SDL_Condition* cv = SDL_CreateCondition();
  std::deque<Job> jobs;
  std::deque<Result> results;
  std::vector<SDL_Thread*> threads;
  std::atomic_bool quit{false};

  void loop() {
    auto net = yt::https(&quit);
    for (;;) {
      SDL_LockMutex(mu);
      while (jobs.empty() && !quit) SDL_WaitCondition(cv, mu);
      if (quit) { SDL_UnlockMutex(mu); return; }
      Result r;
      r.job = std::move(jobs.front());
      jobs.pop_front();
      SDL_UnlockMutex(mu);
      const Job& j = r.job;
      switch (j.type) {
        case Job::LIST:
          r.page = j.fetch(*net);
          LOG("m360: sección %u, %u elementos, estado %s", unsigned(j.slot), unsigned(r.page.items.size()), yt::failureName(r.page.failure));
          break;
        case Job::THUMBNAIL: r.rgba = picture(*net, j.url, j.mirrors, THUMB); break;
        case Job::COVER_ART:
          r.rgba = picture(*net, j.url, j.mirrors, COVER);
          if (r.rgba.empty() && j.fallback != j.url) r.rgba = picture(*net, j.fallback, j.mirrors, COVER);
          if (!r.rgba.empty()) r.art = art::process(r.rgba.data(), COVER, COVER);
          break;
        case Job::SCAN: r.library = local::scan(quit); break;
        case Job::LYRICS:
          r.lines = lyrics::fetch(*net, j.song);
          LOG("m360: letra con %u líneas", unsigned(r.lines.size()));
          break;
      }
      SDL_LockMutex(mu);
      results.push_back(std::move(r));
      SDL_UnlockMutex(mu);
    }
  }
};

// Portadas por URL: un número fijo de texturas para todas las pantallas (unos 7 MB).
class Thumbs {
 public:
  const gfx::Tex* get(Worker& worker, const music::Item& item, uint64_t frame) {
    const std::string& url = item.art;
    if (url.empty()) return nullptr;
    for (auto& s : slots) if (s.url == url) { s.used = frame; return &s.tex; }
    if (!failed.count(url) && pending.insert(url).second) {
      Job j;
      j.type = Job::THUMBNAIL;
      j.url = url;
      j.mirrors = item.mirrors;
      worker.add(std::move(j), true);  // lo último que se ve en pantalla va primero
    }
    return nullptr;
  }
  void arrived(gfx::Gfx& g, const std::string& url, const std::vector<uint8_t>& rgba, uint64_t frame) {
    pending.erase(url);
    if (rgba.empty()) { failed.insert(url); return; }
    Slot* slot = nullptr;
    for (auto& s : slots) if (s.url == url) slot = &s;
    if (!slot && slots.size() < SLOTS) {
      slots.emplace_back();
      slot = &slots.back();
      slot->tex = gfx::makeImage(g, THUMB, THUMB, VK_FORMAT_R8G8B8A8_UNORM, true);
    } else {
      if (!slot) slot = &*std::min_element(slots.begin(), slots.end(), [](const Slot& a, const Slot& b) { return a.used < b.used; });
      vkDeviceWaitIdle(g.dev);
    }
    gfx::upload(g, slot->tex, rgba.data(), rgba.size());
    slot->url = url;
    slot->used = frame;
  }
  // Al cambiar de pantalla: olvida lo que seguía en cola y permite reintentar lo que falló.
  void cancel(Worker& worker) {
    worker.drop([&](const Job& j) { return j.type == Job::THUMBNAIL && pending.erase(j.url); });
    failed.clear();
  }

 private:
  struct Slot { gfx::Tex tex; std::string url; uint64_t used = 0; };
  static constexpr size_t SLOTS = 72;
  std::vector<Slot> slots;
  std::set<std::string> pending, failed;
};
}  // namespace loader
