// Fuente de música: API pública de Audius. La interfaz solo conoce Item, Page y streamUrl(): para añadir otra fuente
// basta con entregar lo mismo. Solo se ofrecen las canciones que Audius permite reproducir sin cuenta ni pago.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include "json.hpp"
#include "net.hpp"
#include "yt/media.hpp"

namespace music {
using std::string;

struct Item {
  enum Kind { TRACK, PLAYLIST, ARTIST } kind = TRACK;
  string id, title, artist, artistId;
  string art, cover;  // miniatura (150 px) y portada (480 px)
  std::vector<string> mirrors;  // otros servidores con las mismas imágenes: "https://nombre"
  string path, album;  // solo en la música propia (local.hpp); los grupos, como un álbum, no tienen ruta
  bool local = false;
  int seconds = 0, count = 0;  // count: reproducciones, canciones o seguidores
};
struct Page { std::vector<Item> items; yt::Failure failure = yt::Failure::NONE; };

inline constexpr const char* API = "https://api.audius.co/v1";
inline constexpr const char* APP = "app_name=M360";

// El id va dentro de las URL.
inline bool validId(const string& s) {
  return !s.empty() && s.size() <= 32 &&
      s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789") == string::npos;
}
inline string streamUrl(const string& id) { return string(API) + "/tracks/" + id + "/stream?" + APP; }

inline void pictures(const json::Value& v, const char* key, Item& item) {
  const auto& art = json::get(v, key);
  item.art = json::str(art, "150x150");
  item.cover = json::str(art, "480x480");
  if (!yt::publicUrl(item.art)) item.art.clear();
  if (!yt::publicUrl(item.cover)) item.cover = item.art;
  for (const auto& m : json::array(json::get(art, "mirrors")))
    if (item.mirrors.size() < 2 && m.is<string>() && yt::publicUrl(m.get<string>() + "/")) item.mirrors.push_back(m.get<string>());
}
// Devuelve false si no se puede ofrecer: incompleta, borrada, de pago o exclusiva.
inline bool track(const json::Value& v, Item& item) {
  item.kind = Item::TRACK;
  item.id = json::str(v, "id");
  item.title = json::str(v, "title");
  const auto& user = json::get(v, "user");
  item.artist = json::str(user, "name");
  item.artistId = json::str(user, "id");
  if (!validId(item.artistId)) item.artistId.clear();
  item.seconds = json::count(v, "duration");
  item.count = json::count(v, "play_count");
  pictures(v, "artwork", item);
  const auto& access = json::get(v, "access");
  return validId(item.id) && !item.title.empty() && json::flag(v, "is_streamable") && !json::flag(v, "is_stream_gated") &&
      !json::flag(v, "is_delete") && !(access.is<json::Object>() && !json::flag(access, "stream"));
}
inline bool playlist(const json::Value& v, Item& item) {
  item.kind = Item::PLAYLIST;
  item.id = json::str(v, "id");
  item.title = json::str(v, "playlist_name");
  item.artist = json::str(json::get(v, "user"), "name");
  item.count = json::count(v, "track_count");
  pictures(v, "artwork", item);
  return validId(item.id) && !item.title.empty() && !json::flag(v, "is_private") && !json::flag(v, "is_delete") &&
      !json::flag(v, "is_stream_gated");
}
inline bool artist(const json::Value& v, Item& item) {
  item.kind = Item::ARTIST;
  item.id = json::str(v, "id");
  item.title = json::str(v, "name");
  item.count = json::count(v, "follower_count");
  pictures(v, "profile_picture", item);
  return validId(item.id) && !item.title.empty() && !json::flag(v, "is_deactivated");
}
inline bool parse(const string& body, bool (*read)(const json::Value&, Item&), Page& page) {
  json::Value root;
  if (!json::parse(body, root) || !json::get(root, "data").is<json::Array>()) return false;
  for (const auto& v : json::array(json::get(root, "data"))) {
    Item item;
    if (read(v, item)) page.items.push_back(std::move(item));
  }
  return true;
}

// GET con redirecciones comprobadas una a una y, si se pide, un reintento cuando el fallo es pasajero.
inline yt::Response fetch(yt::Transport& net, const string& url, size_t maxBytes, long timeoutMs = 15000, bool retry = true) {
  yt::Request request;
  request.url = url;
  request.maxBytes = maxBytes;
  request.timeoutMs = timeoutMs;
  request.connectTimeoutMs = std::min(timeoutMs, 8000L);
  for (int hop = 0;;) {
    auto r = net.send(request);
    if (r.error.empty() && r.status >= 300 && r.status < 400 && hop < 3) {
      ++hop;
      if (!yt::publicUrl(r.location)) return {0, {}, "invalid_redirect"};
      request.url = r.location;
      continue;
    }
    if (!retry || !yt::retryable(r) || !net.backoff(400)) return r;
    retry = false;
    request.freshConnection = true;
  }
}
inline Page load(yt::Transport& net, const string& path, bool (*read)(const json::Value&, Item&)) {
  Page page;
  auto r = fetch(net, API + path + (path.find('?') == string::npos ? "?" : "&") + APP, 3 * 1024 * 1024);
  page.failure = yt::failureOf(r);
  if (page.failure == yt::Failure::NONE && !parse(r.body, read, page)) page = {{}, yt::Failure::JSON};
  return page;
}

// genre vacío: todos.
inline Page trending(yt::Transport& net, const string& genre = {}, int limit = 16) {
  return load(net, "/tracks/trending?limit=" + std::to_string(limit) + (genre.empty() ? "" : "&genre=" + net::urlEncode(genre)), track);
}
inline Page underground(yt::Transport& net) { return load(net, "/tracks/trending/underground?limit=12", track); }
// Cada lista llega con sus canciones: con más de 8, la respuesta pasa de 300 KB.
inline Page playlists(yt::Transport& net) { return load(net, "/playlists/trending?limit=8", playlist); }
inline Page searchTracks(yt::Transport& net, const string& q) { return load(net, "/tracks/search?limit=12&query=" + net::urlEncode(q), track); }
inline Page searchArtists(yt::Transport& net, const string& q) { return load(net, "/users/search?limit=8&query=" + net::urlEncode(q), artist); }
inline Page searchPlaylists(yt::Transport& net, const string& q) { return load(net, "/playlists/search?limit=6&query=" + net::urlEncode(q), playlist); }
inline Page contents(yt::Transport& net, const Item& item) {
  if (!validId(item.id)) return {{}, yt::Failure::JSON};
  return item.kind == Item::ARTIST ? load(net, "/users/" + item.id + "/tracks?limit=40&sort=plays", track)
                                   : load(net, "/playlists/" + item.id + "/tracks?limit=60", track);
}
}  // namespace music
