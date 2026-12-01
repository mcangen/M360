// Letras de LRCLIB, sincronizadas por línea cuando existen. Se envían el título y el artista de la canción.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>
#include <cstdlib>
#include "music.hpp"

namespace lyrics {
using std::string;

struct Line { double at = -1; string text; };  // at < 0: letra sin sincronizar
using Lines = std::vector<Line>;

// "[mm:ss.xx] texto"; una línea puede llevar varias marcas. Las etiquetas como [ar:...] se ignoran.
inline Lines parseLrc(const string& text) {
  Lines out;
  for (auto row : net::split(text, '\n')) {
    std::vector<double> marks;
    while (!row.empty() && row[0] == '[') {
      const auto end = row.find(']');
      if (end == string::npos) break;
      int minutes = 0, used = 0;
      double seconds = 0;
      const string mark = row.substr(1, end - 1);
      if (std::sscanf(mark.c_str(), "%d:%lf%n", &minutes, &seconds, &used) == 2 && size_t(used) == mark.size() &&
          minutes >= 0 && minutes < 600 && std::isfinite(seconds) && seconds >= 0 && seconds < 60)
        marks.push_back(minutes * 60 + seconds);
      row.erase(0, end + 1);
    }
    const auto first = row.find_first_not_of(" \t");
    const string words = first == string::npos ? "" : row.substr(first);
    for (double at : marks) out.push_back({at, words});
  }
  std::stable_sort(out.begin(), out.end(), [](const Line& a, const Line& b) { return a.at < b.at; });
  return out;
}

// Compara nombres sin mayúsculas, signos ni lo que va entre paréntesis ("(feat. ...)", "[Remix]").
inline string normalize(const string& s) {
  string out;
  int depth = 0;
  for (char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    if (c == '(' || c == '[') ++depth;
    else if (c == ')' || c == ']') depth = std::max(0, depth - 1);
    else if (!depth && (c >= 0x80 || std::isalnum(c))) out += char(c < 0x80 ? std::tolower(c) : c);
  }
  return out;
}

// Elige una letra solo si coinciden el título, el artista y la duración: es mejor no mostrar nada que otra canción.
inline Lines choose(const string& body, const music::Item& song) {
  json::Value root;
  if (!json::parse(body, root)) return {};
  const string title = normalize(song.title), artist = normalize(song.artist);
  if (title.empty() || artist.empty() || song.seconds <= 0) return {};
  Lines plain;
  for (const auto& v : json::array(root)) {
    const string t = normalize(json::str(v, "trackName")), a = normalize(json::str(v, "artistName"));
    if (t != title || a.empty() || (a.find(artist) == string::npos && artist.find(a) == string::npos)) continue;
    if (std::fabs(json::num(v, "duration") - song.seconds) > 3) continue;
    // Aquí sí importan los saltos de línea, que str() convierte en espacios.
    const auto& synced = json::get(v, "syncedLyrics");
    if (synced.is<string>()) {
      auto lines = parseLrc(synced.get<string>());
      if (!lines.empty()) return lines;
    }
    const auto& text = json::get(v, "plainLyrics");
    if (plain.empty() && text.is<string>())
      for (auto& row : net::split(text.get<string>(), '\n')) plain.push_back({-1, row});
  }
  return plain;
}
inline Lines fetch(yt::Transport& net, const music::Item& song) {
  // Sin estos datos choose() descartaría cualquier letra: no hace falta enviar nada.
  if (normalize(song.title).empty() || normalize(song.artist).empty() || song.seconds <= 0) return {};
  auto r = music::fetch(net, "https://lrclib.net/api/search?track_name=" + net::urlEncode(song.title) +
                             "&artist_name=" + net::urlEncode(song.artist), 1024 * 1024);
  return yt::failureOf(r) == yt::Failure::NONE ? choose(r.body, song) : Lines{};
}
// Línea que suena en ese momento; -1 antes de la primera.
inline int current(const Lines& lines, double position) {
  if (lines.empty() || lines[0].at < 0) return -1;
  const auto next = std::upper_bound(lines.begin(), lines.end(), position, [](double p, const Line& l) { return p < l.at; });
  return int(next - lines.begin()) - 1;
}
}  // namespace lyrics
