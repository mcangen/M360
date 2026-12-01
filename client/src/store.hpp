// Me gusta, recientes y ajustes en m360-data.json, junto al XEX. No guarda cuentas, tokens ni enlaces de audio.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>
#include <cstdio>
#include "local.hpp"
#include "queue.hpp"

struct Store {
  static constexpr size_t LIKES = 200, RECENTS = 40, MAX_BYTES = 512 * 1024;
  std::vector<music::Item> liked, recent;  // la más nueva primero
  bool shuffle = false;
  int repeat = Queue::OFF;
  float volume = 1;

  bool likes(const std::string& id) const { return contains(liked, id); }
  // Devuelve false solo si la lista está llena.
  bool toggleLike(const music::Item& song) {
    if (std::erase_if(liked, [&](const auto& i) { return i.id == song.id; })) return true;
    if (liked.size() >= LIKES) return false;
    liked.insert(liked.begin(), song);
    return true;
  }
  void played(const music::Item& song) {
    const music::Item copy = song;  // puede ser un elemento de esta misma lista
    std::erase_if(recent, [&](const auto& i) { return i.id == copy.id; });
    recent.insert(recent.begin(), copy);
    if (recent.size() > RECENTS) recent.resize(RECENTS);
  }

  std::string encode() const {
    auto list = [](const std::vector<music::Item>& items) {
      json::Array out;
      for (const auto& i : items) {
        json::Object o;
        o["id"] = json::Value(i.id);
        o["title"] = json::Value(i.title);
        o["artist"] = json::Value(i.artist);
        o["artistId"] = json::Value(i.artistId);
        o["art"] = json::Value(i.art);
        o["cover"] = json::Value(i.cover);
        if (i.local) {
          o["path"] = json::Value(i.path);
          o["album"] = json::Value(i.album);
        }
        o["seconds"] = json::Value(double(i.seconds));
        out.emplace_back(std::move(o));
      }
      return json::Value(std::move(out));
    };
    json::Object root;
    root["version"] = json::Value(1.0);
    root["shuffle"] = json::Value(shuffle);
    root["repeat"] = json::Value(double(repeat));
    root["volume"] = json::Value(double(volume));
    root["liked"] = list(liked);
    root["recent"] = list(recent);
    return json::Value(std::move(root)).serialize();
  }
  // Todo o nada: un archivo dañado no cambia lo que hay en memoria.
  bool decode(const std::string& raw) {
    json::Value root;
    if (!json::parse(raw, root) || json::num(root, "version") != 1) return false;
    Store next;
    auto read = [&](const char* key, std::vector<music::Item>& out, size_t limit) {
      if (!json::get(root, key).is<json::Array>()) return false;
      for (const auto& v : json::array(json::get(root, key))) {
        music::Item i;
        i.id = json::str(v, "id");
        i.title = json::str(v, "title");
        i.artist = json::str(v, "artist");
        i.artistId = json::str(v, "artistId");
        i.art = json::str(v, "art");
        i.cover = json::str(v, "cover");
        i.seconds = json::count(v, "seconds");
        if (!music::validId(i.id) || i.title.empty() || contains(out, i.id) || out.size() >= limit) return false;
        if (!music::validId(i.artistId)) i.artistId.clear();
        i.path = json::str(v, "path");
        i.album = json::str(v, "album");
        i.local = !i.path.empty();
        if (i.local && !local::validPath(i.path)) return false;
        auto usable = [&](const std::string& url) { return i.local ? local::validArt(url) : yt::publicUrl(url); };
        if (!usable(i.art)) i.art.clear();
        if (!usable(i.cover)) i.cover = i.art;
        out.push_back(std::move(i));
      }
      return true;
    };
    if (!read("liked", next.liked, LIKES) || !read("recent", next.recent, RECENTS)) return false;
    next.shuffle = json::flag(root, "shuffle");
    next.repeat = std::clamp(json::count(root, "repeat"), int(Queue::OFF), int(Queue::ONE));
    if (json::get(root, "volume").is<double>()) next.volume = std::clamp(float(json::num(root, "volume")), 0.f, 1.f);
    *this = std::move(next);
    return true;
  }

  // Si el archivo existe pero no se entiende, se aparta para no sobrescribir los datos.
  // Devuelve false si está dañado, o si no se pudo leer ni apartar.
  bool load(const std::string& path) {
    std::string raw;
    const auto result = files::read(path, MAX_BYTES, raw);
    if (result == files::MISSING || result == files::BLOCKED) return writable = result == files::MISSING;
    if (result == files::OK && decode(raw)) { writable = true; return true; }
    std::remove((path + ".bad").c_str());
    writable = std::rename(path.c_str(), (path + ".bad").c_str()) == 0;
    return false;
  }
  bool save(const std::string& path) const { return writable && files::write(path, encode()); }

 private:
  bool writable = true;
  static bool contains(const std::vector<music::Item>& list, const std::string& id) {
    return std::any_of(list.begin(), list.end(), [&](const auto& i) { return i.id == id; });
  }
};
