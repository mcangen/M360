// Prueba con red y sin ventana: usa el mismo TLS, catálogo, letras y reproductor de la app.
// Uso: live-probe disk <carpeta que contiene musica> (sin red) | api | live-probe play <segundos> [posición] | live-probe seek | live-probe end
// Necesita SDL_AUDIO_DRIVER=dummy si no hay sonido.
// SPDX-License-Identifier: GPL-3.0-only
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "audio.hpp"
#include "lyrics.hpp"

#define SAY(...) (std::printf(__VA_ARGS__), std::printf("\n"), std::fflush(stdout))

static bool check(bool ok, const char* what, size_t n) {
  SAY("%-4s %s (%u)", ok ? "OK" : "MAL", what, unsigned(n));
  return ok;
}
static bool api(yt::Transport& net) {
  bool ok = true;
  auto hot = music::trending(net);
  ok &= check(hot.items.size() >= 10, "tendencias", hot.items.size());
  if (hot.items.empty()) { SAY("estado %s", yt::failureName(hot.failure)); return false; }
  for (const char* genre : {"Latin", "Electronic", "Hip-Hop/Rap", "Pop", "Rock", "House", "Lo-Fi", "R&B/Soul"}) {
    auto p = music::trending(net, genre, 12);
    ok &= check(p.items.size() >= 5, genre, p.items.size());
  }
  auto under = music::underground(net);
  ok &= check(!under.items.empty(), "artistas emergentes", under.items.size());
  auto lists = music::playlists(net);
  ok &= check(lists.items.size() >= 3, "listas", lists.items.size());
  if (!lists.items.empty()) {
    auto inside = music::contents(net, lists.items[0]);
    ok &= check(!inside.items.empty(), "canciones de una lista", inside.items.size());
  }
  auto songs = music::searchTracks(net, "año");
  ok &= check(songs.failure == yt::Failure::NONE, "búsqueda de canciones con ñ", songs.items.size());
  auto people = music::searchArtists(net, "deadmau5");
  ok &= check(!people.items.empty(), "búsqueda de artistas", people.items.size());
  if (!people.items.empty()) {
    auto theirs = music::contents(net, people.items[0]);
    ok &= check(theirs.failure == yt::Failure::NONE, "canciones de un artista", theirs.items.size());
  }
  ok &= check(music::searchPlaylists(net, "house").failure == yt::Failure::NONE, "búsqueda de listas", 0);
  size_t images = 0, asked = 0;
  for (const auto& i : hot.items) {
    if (i.art.empty() || asked == 6) continue;
    ++asked;
    auto r = music::fetch(net, i.art, 2 * 1024 * 1024, 8000);
    images += r.status == 200 && (r.body.starts_with("\xff\xd8") || r.body.starts_with("\x89PNG"));
  }
  ok &= check(images >= 4, "portadas JPEG o PNG, de 6", images);
  music::Item known;
  known.title = "Bohemian Rhapsody";
  known.artist = "Queen";
  known.seconds = 354;
  auto words = lyrics::fetch(net, known);
  ok &= check(words.size() > 20 && words[0].at >= 0, "letra sincronizada de LRCLIB", words.size());
  return ok;
}

struct Run { bool ok = false; double played = 0, wall = 0; int pauses = 0; uint64_t first = 0; };
static Run listen(audio::Player& p, double seconds) {
  Run out;
  const uint64_t began = SDL_GetTicks();
  double start = -1, last = -1;
  int state = audio::LOADING, backwards = 0;
  while (SDL_GetTicks() - began < uint64_t(seconds * 1000)) {
    p.update();
    const int now = p.state();
    if (now == audio::PLAYING && !out.first) { out.first = SDL_GetTicks() - began; start = p.position(); }
    if (state == audio::PLAYING && now == audio::LOADING) { ++out.pauses; SAY("pausa en %.1f s", p.position()); }
    if (now == audio::ENDED || now == audio::FAILED) { state = now; break; }
    if (now == audio::PLAYING) {
      const double at = p.position();
      if (last >= 0 && at < last - 0.02) ++backwards;
      last = at;
    }
    state = now;
    SDL_Delay(10);
  }
  out.played = last - start;
  out.wall = (SDL_GetTicks() - began - out.first) / 1000.0;
  out.ok = state != audio::FAILED && out.first && !backwards;
  SAY("estado %d, primer sonido %llu ms, reproducido %.1f de %.1f s, pausas %d, retrocesos %d, reserva %.1f s, fallo %s", state,
      (unsigned long long)out.first, out.played, out.wall, out.pauses, backwards, p.buffered(), yt::failureName(p.lastFailure()));
  return out;
}

// Lee la carpeta dos veces (la segunda con el índice) y reproduce cada canción: principio, salto y final.
static bool disk(const char* folder) {
  local::root = std::string(folder) + "/";
  std::atomic_bool cancel{false};
  auto lib = local::scan(cancel);
  const uint64_t began = SDL_GetTicks();
  auto again = local::scan(cancel);
  if (!lib || !again || lib->songs.empty()) return false;
  bool ok = check(again->songs.size() == lib->songs.size(), "segunda lectura", again->songs.size());
  SAY("segunda lectura en %llu ms, %d omitidos", (unsigned long long)(SDL_GetTicks() - began), lib->skipped);
  for (const auto* groups : {&lib->folders, &lib->albums, &lib->artists}) {
    for (const auto& g : *groups) SAY("  grupo: %s | %s | %d", g.item.title.c_str(), g.item.artist.c_str(), g.item.count);
    SAY("  --");
  }
  audio::Player p;
  if (!p.init()) return false;
  for (const auto& s : lib->songs) {
    SAY("canción: %s | %s | %s | %d s | portada %u bytes", s.title.c_str(), s.artist.c_str(), s.album.c_str(), s.seconds, unsigned(local::picture(s.art).size()));
    p.play(s.path);
    bool good = listen(p, 2).ok;
    p.seek(s.seconds * 0.5);
    good = listen(p, 1.5).ok && std::fabs(p.position() - s.seconds * 0.5 - 1.5) < 2 && good;
    SAY("  tras el salto a %.1f: %.1f s", s.seconds * 0.5, p.position());
    p.seek(std::max(0, s.seconds - 2));
    listen(p, 6);
    good = good && p.state() == audio::ENDED && std::fabs(p.position() - s.seconds) < 1.5;
    SAY("%s final en %.1f s, estado %d", good ? "OK  " : "MAL ", p.position(), int(p.state()));
    ok = ok && good;
  }
  return ok;
}

int main(int argc, char** argv) {
  if (!SDL_Init(SDL_INIT_AUDIO)) { SAY("SDL: %s", SDL_GetError()); return 1; }
  const std::string mode = argc > 1 ? argv[1] : "api";
  bool ok = false;
  {
    auto net = yt::https();
    if (mode == "api") ok = api(*net);
    else if (mode == "disk") ok = argc > 2 && disk(argv[2]);
    else {
      auto page = music::trending(*net);
      const size_t index = argc > 3 ? size_t(std::atoi(argv[3])) : 0;
      audio::Player p;
      if (index < page.items.size() && p.init()) {
        const auto& song = page.items[index];
        SAY("canción: %s - %s (%d s)", song.artist.c_str(), song.title.c_str(), song.seconds);
        const auto url = music::streamUrl(song.id);
        if (mode == "play") {
          const double seconds = argc > 2 ? std::atof(argv[2]) : 30;
          p.play(url);
          const auto r = listen(p, seconds);
          ok = r.ok && !r.pauses && r.played > r.wall * 0.97;
        } else if (mode == "seek") {
          const double target = song.seconds * 0.6;
          p.play(url);
          ok = listen(p, 6).ok;
          p.seek(target);
          ok = listen(p, 8).ok && ok;
          const double at = p.position();
          SAY("búsqueda a %.1f s; 8 s después, %.1f s", target, at);
          ok = ok && at > target && at < target + 12;
          p.pause(true);
          SDL_Delay(300);
          const double frozen = p.position();
          SDL_Delay(700);
          ok = ok && p.position() - frozen < 0.1;
          SAY("en pausa avanzó %.3f s", p.position() - frozen);
          p.pause(false);
          ok = listen(p, 3).ok && ok;
        } else if (mode == "end") {
          p.play(url, std::max(0, song.seconds - 12));
          listen(p, 40);
          const double at = p.position();
          SAY("terminó en %.1f s de %d", at, song.seconds);
          ok = p.state() == audio::ENDED && std::fabs(at - song.seconds) < 3;
        }
      }
    }
  }
  SDL_Quit();
  SAY(ok ? "live_probe: OK" : "live_probe: FALLO");
  return ok ? 0 : 1;
}
