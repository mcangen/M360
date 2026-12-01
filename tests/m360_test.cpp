// Pruebas sin red: música propia, catálogo, redirecciones, letras, cola, datos guardados y colores de la portada.
// SPDX-License-Identifier: GPL-3.0-only
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <set>
#include "art.hpp"
#include "lyrics.hpp"
#include "store.hpp"

using music::Item;

struct Fake : yt::Transport {
  std::deque<yt::Response> answers;  // repite la última
  std::vector<std::string> asked;
  yt::Response request(const std::string&, const std::string&, bool) override { std::abort(); }
  yt::Response send(const yt::Request& q) override {
    asked.push_back(q.url);
    auto r = answers.front();
    if (answers.size() > 1) answers.pop_front();
    return r;
  }
  bool backoff(unsigned) override { return true; }
};
static yt::Response reply(long status, std::string body = {}, std::string location = {}) {
  yt::Response r;
  r.status = status;
  r.body = std::move(body);
  r.location = std::move(location);
  return r;
}
static Item song(const std::string& id) {
  Item i;
  i.id = i.title = id;
  i.artist = "Artista";
  i.seconds = 100;
  return i;
}

static void catalogue() {
  music::Page page;
  assert(music::parse(R"({"data":[
    {"id":"QV1m13","title":"Canción ñ\n1","duration":125,"play_count":932,"is_streamable":true,"is_stream_gated":false,
     "access":{"stream":true},"user":{"id":"Lw7gr","name":"Dabow"},
     "artwork":{"150x150":"https://val1.example.com/a.jpg","480x480":"https://val1.example.com/b.jpg",
     "mirrors":["https://192.168.1.1","http://val2.example.com",7,"https://val2.example.com","https://pc.local","https://val3.example.com","https://val4.example.com"]}},
    {"id":"pago","title":"De pago","is_streamable":true,"is_stream_gated":true},
    {"id":"acceso","title":"Sin acceso","is_streamable":true,"access":{"stream":false}},
    {"id":"no","title":"No disponible","is_streamable":false},
    {"id":"borrada","title":"Borrada","is_streamable":true,"is_delete":true},
    {"id":"../x","title":"Ruta","is_streamable":true},{"id":"vacia","title":"","is_streamable":true},
    {"id":"B2","title":"Sin imagen","is_streamable":true,"duration":-5,"user":{"id":"a/b"},"artwork":{"150x150":"https://127.0.0.1/a.jpg"}},
    null, 5]})", music::track, page));
  assert(page.items.size() == 2);
  const auto& a = page.items[0];
  assert(a.kind == Item::TRACK && a.id == "QV1m13" && a.title == "Canción ñ 1" && a.artist == "Dabow" && a.artistId == "Lw7gr");
  assert(a.seconds == 125 && a.count == 932 && a.art.ends_with("a.jpg") && a.cover.ends_with("b.jpg"));
  // Solo dos copias, nunca una IP, HTTP sin cifrar ni un equipo de la red local.
  assert((a.mirrors == std::vector<std::string>{"https://val2.example.com", "https://val3.example.com"}));
  assert(page.items[1].art.empty() && page.items[1].cover.empty() && page.items[1].artistId.empty() && page.items[1].seconds == 0);
  assert(music::streamUrl("QV1m13") == "https://api.audius.co/v1/tracks/QV1m13/stream?app_name=M360");

  music::Page lists, people;
  assert(music::parse(R"({"data":[{"id":"p1","playlist_name":"Lista","track_count":20,"user":{"name":"DJ"}},
    {"id":"p2","playlist_name":"Privada","is_private":true}]})", music::playlist, lists));
  assert(lists.items.size() == 1 && lists.items[0].kind == Item::PLAYLIST && lists.items[0].count == 20 && lists.items[0].artist == "DJ");
  assert(music::parse(R"({"data":[{"id":"u1","name":"Artista","follower_count":7},{"id":"u2","name":"X","is_deactivated":true}]})", music::artist, people));
  assert(people.items.size() == 1 && people.items[0].kind == Item::ARTIST && people.items[0].count == 7);
  music::Page none;
  for (const char* bad : {"", "<html>", "[]", "{}", R"({"data":null})", R"({"data":{}})"}) assert(!music::parse(bad, music::track, none));
  assert(!music::parse("{\"data\":" + std::string(100000, '['), music::track, none));

  // Las búsquedas escapan el texto y los filtros. Un id que no es válido no sale a la red.
  Fake net;
  net.answers = {reply(200, R"({"data":[]})")};
  assert(music::searchTracks(net, "año & más?").failure == yt::Failure::NONE);
  assert(net.asked.back() == "https://api.audius.co/v1/tracks/search?limit=12&query=a%C3%B1o%20%26%20m%C3%A1s%3F&app_name=M360");
  music::trending(net, "Hip-Hop/Rap", 8);
  assert(net.asked.back().ends_with("limit=8&genre=Hip-Hop%2FRap&app_name=M360"));
  Item bad = song("../x");
  net.asked.clear();
  assert(music::contents(net, bad).failure == yt::Failure::JSON && net.asked.empty());
  net.answers = {reply(200, "<html>")};
  assert(music::trending(net).failure == yt::Failure::JSON);
  net.answers = {reply(403)};
  net.asked.clear();
  assert(music::trending(net).failure == yt::Failure::HTTP && net.asked.size() == 1);
  net.answers = {reply(503), reply(200, R"({"data":[]})")};
  net.asked.clear();
  assert(music::trending(net).failure == yt::Failure::NONE && net.asked.size() == 2);
}

static void redirects() {
  for (const char* ok : {"https://creatornode.audius.co/x", "https://a.b-c.xyz/?q=1", "https://validator.1a2b.r2.cloudflarestorage.com/a?X-Amz=1"})
    assert(yt::publicUrl(ok));
  for (const char* bad : {"", "http://a.com/", "https://127.0.0.1/", "https://192.168.1.1/x", "https://[::1]/", "https://localhost/", "https://router/",
                          "https://router.local/", "https://nas.lan/x", "https://pc.home/", "https://x.localhost/", "https://a.com:8443/", "https://u@a.com/",
                          "https://a.com", "https://a.com?x", "https://a.com\\@b.com/", "https://a.com/\r\nX: y", "https://0x7f000001/", "https://.com/",
                          "https://1.1/", "https://a.com./x", "https://a.LOCAL/", "file:///etc/passwd"})
    assert(!yt::publicUrl(bad));

  // Sigue hasta tres saltos. No sale de HTTPS ni entra en la red local.
  Fake net;
  std::string url = "https://api.audius.co/s";
  net.answers = {reply(302, "", "https://a.audius.co/1"), reply(307, "", "https://b.example.com/2"), reply(206, "audio")};
  assert(yt::mediaGet(net, url).status == 206 && url == "https://b.example.com/2" && net.asked.size() == 3);
  for (const char* to : {"http://b.example.com/", "https://10.0.0.1/", "/relativa", "https://nas.local/"}) {
    url = "https://api.audius.co/s";
    net.answers = {reply(302, "", to)};
    net.asked.clear();
    assert(yt::mediaGet(net, url).body == "" && net.asked.size() == 1);
    net.asked.clear();
    const auto r = music::fetch(net, url, 1000);
    assert(yt::failureOf(r) != yt::Failure::NONE && net.asked.size() == 1);
  }
  url = "https://api.audius.co/s";
  net.answers = {reply(302, "", "https://a.example.com/")};
  net.asked.clear();
  assert(yt::mediaGet(net, url).status == 302 && net.asked.size() == 4);
  net.asked.clear();
  assert(yt::failureOf(music::fetch(net, url, 1000)) == yt::Failure::HTTP && net.asked.size() == 4);
}

static void words() {
  const auto l = lyrics::parseLrc("[ar:Alguien]\n[00:12.50] Primera\r\n[01:02.00][00:20.25]  Coro\n[00:30.00]\nsin marca\n[99:99]mal\n[00:xx]mal\n[00:05");
  assert(l.size() == 4 && l[0].at == 12.5 && l[0].text == "Primera" && l[1].at == 20.25 && l[1].text == "Coro" && l[2].text.empty() && l[3].at == 62);
  assert(lyrics::current(l, 0) == -1 && lyrics::current(l, 12.5) == 0 && lyrics::current(l, 25) == 1 && lyrics::current(l, 999) == 3);
  assert(lyrics::current({}, 5) == -1 && lyrics::current({{-1, "texto"}}, 5) == -1);
  assert(lyrics::normalize("¡Hola, MUNDO! (feat. X) [Remix]") == lyrics::normalize("¡hola mundo!") && lyrics::normalize("(solo)").empty());

  Item s = song("x");
  s.title = "Mi Canción (Remix)";
  s.artist = "Banda";
  s.seconds = 180;
  auto body = [](const char* title, const char* artist, int seconds, const char* synced, const char* plain) {
    return std::string("[{\"trackName\":\"") + title + "\",\"artistName\":\"" + artist + "\",\"duration\":" + std::to_string(seconds) +
        ",\"syncedLyrics\":" + synced + ",\"plainLyrics\":" + plain + "}]";
  };
  const char* synced = R"("[00:01.00] uno\n[00:02.00] dos")";
  assert(lyrics::choose(body("mi canción", "BANDA & Otro", 182, synced, "null"), s).size() == 2);
  const auto plain = lyrics::choose(body("Mi canción", "Banda", 180, "null", R"("a\nb\nc")"), s);
  assert(plain.size() == 3 && plain[0].at < 0 && plain[2].text == "c");
  assert(lyrics::choose(body("Otra", "Banda", 180, synced, "null"), s).empty());
  assert(lyrics::choose(body("Mi canción", "Distinto", 180, synced, "null"), s).empty());
  assert(lyrics::choose(body("Mi canción", "Banda", 190, synced, "null"), s).empty());
  assert(lyrics::choose("<html>", s).empty() && lyrics::choose("{}", s).empty() && lyrics::choose("[null,1]", s).empty());
  s.seconds = 0;
  assert(lyrics::choose(body("Mi canción", "Banda", 0, synced, "null"), s).empty());
}

static void order() {
  Queue q;
  assert(!q.current() && !q.next(true) && !q.previous());
  q.toggleShuffle();
  q.toggleShuffle();
  q.set({}, 3);
  assert(!q.current());
  std::vector<Item> list;
  for (int i = 0; i < 20; ++i) list.push_back(song("s" + std::to_string(i)));
  q.set(list, 18);
  assert(q.current()->id == "s18" && q.next(true) && q.current()->id == "s19");
  assert(!q.next(true) && q.current()->id == "s19");
  q.repeat = Queue::ONE;
  assert(q.next(true) && q.current()->id == "s19" && !q.next(false));
  q.repeat = Queue::ALL;
  assert(q.next(true) && q.current()->id == "s0" && q.previous() && q.current()->id == "s19");
  q.repeat = Queue::OFF;
  q.set(list, 0);
  assert(q.previous() && q.current()->id == "s0");

  // Mezclar mantiene la canción actual y no pierde ni repite ninguna. Después vuelve el orden original.
  q.set(list, 7);
  q.toggleShuffle();
  assert(q.shuffled && q.index == 0 && q.current()->id == "s7");
  std::set<std::string> seen;
  do seen.insert(q.current()->id); while (q.next(true));
  assert(seen.size() == 20);
  const std::string last = q.current()->id;
  q.toggleShuffle();
  assert(!q.shuffled && q.current()->id == last && q.items[3].id == "s3" && q.items[19].id == "s19");
  q.toggleShuffle();
  q.set(list, 4);
  assert(q.shuffled && q.index == 0 && q.current()->id == "s4" && q.items.size() == 20);
}

static bool exists(const std::string& path) {
  FILE* f = std::fopen(path.c_str(), "rb");
  if (f) std::fclose(f);
  return f != nullptr;
}
static void saved() {
  char dir[] = "/tmp/m360-test-XXXXXX";
  assert(mkdtemp(dir));
  const std::string path = std::string(dir) + "/m360-data.json";
  Store s;
  assert(s.load(path) && s.volume == 1 && s.liked.empty());
  Item a = song("abc");
  a.title = "Peña \"1\"";
  a.art = "https://val1.example.com/a.jpg";
  assert(s.toggleLike(a) && s.likes("abc"));
  s.shuffle = true;
  s.repeat = Queue::ONE;
  s.volume = 0.5f;
  for (int i = 0; i < 60; ++i) s.played(song("r" + std::to_string(i)));
  s.played(s.recent[5]);  // una que ya estaba vuelve al principio, aunque llegue como referencia a la lista
  assert(s.recent.size() == Store::RECENTS && s.recent[0].id == "r54" && s.recent[1].id == "r59");
  assert(s.save(path) && s.save(path) && !exists(path + ".tmp"));
  Store r;
  assert(r.load(path) && r.shuffle && r.repeat == Queue::ONE && r.volume == 0.5f && r.recent.size() == Store::RECENTS);
  assert(r.liked.size() == 1 && r.liked[0].title == "Peña \"1\"" && r.liked[0].art == a.art && r.liked[0].cover == a.art && r.liked[0].seconds == 100);
  assert(r.toggleLike(a) && !r.likes("abc"));
  for (size_t i = 0; i < Store::LIKES; ++i) assert(r.toggleLike(song("l" + std::to_string(i))));
  assert(!r.toggleLike(song("sobra")) && r.liked[0].id == "l" + std::to_string(Store::LIKES - 1));
  assert(r.save(path) && s.load(path) && s.liked.size() == Store::LIKES);

  // Un archivo dañado se aparta: no cambia la memoria ni se pierde.
  for (const std::string& bad : {std::string("{\"version\":1,"), std::string(R"({"version":2,"liked":[],"recent":[]})"),
                                 std::string(R"({"version":1,"liked":[{"id":"../x","title":"t"}],"recent":[]})"),
                                 std::string(R"({"version":1,"liked":[]})"), std::string(Store::MAX_BYTES + 10, ' ')}) {
    FILE* f = std::fopen(path.c_str(), "wb");
    assert(f && std::fwrite(bad.data(), 1, bad.size(), f) == bad.size() && !std::fclose(f));
    Store d;
    d.volume = 0.25f;
    assert(!d.load(path) && d.volume == 0.25f && d.liked.empty() && !exists(path) && exists(path + ".bad") && d.save(path));
  }
  Store odd;
  assert(odd.decode(R"({"version":1,"repeat":99,"volume":7,"liked":[{"id":"a","title":"t","art":"http://x.com/a"}],"recent":[]})"));
  assert(odd.repeat == Queue::ONE && odd.volume == 1 && odd.liked[0].art.empty());
  assert(!odd.save(std::string(dir) + "/no-existe/m360-data.json"));
  std::remove(path.c_str());
  std::remove((path + ".bad").c_str());
  std::remove(dir);
}

static void colours() {
  auto fill = [](int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    std::vector<uint8_t> px;
    for (int i = 0; i < w * h; ++i) for (uint8_t v : {r, g, b, uint8_t(255)}) px.push_back(v);
    return px;
  };
  // Azul puro: casi no tiene luminosidad y debe aclararse sin dejar de ser azul.
  auto blue = fill(150, 90, 0, 0, 255);
  auto a = art::process(blue.data(), 150, 90);
  assert(a.rgba.size() == 64 * 64 * 4 && a.accent.b > 200 && a.accent.b > a.accent.r && art::luma(a.accent) >= art::ACCENT_LUMA - 1);
  // En gris y negro el acento es neutro.
  for (uint8_t v : {0, 90, 255}) {
    auto grey = fill(64, 64, v, v, v);
    a = art::process(grey.data(), 64, 64);
    assert(std::fabs(a.accent.r - a.accent.b) <= 5 && std::abs(int(a.rgba[0]) - v) <= 1 && a.rgba[3] == 255);
  }
  auto pixel = fill(1, 1, 200, 40, 40);
  a = art::process(pixel.data(), 1, 1);
  assert(a.accent.r > a.accent.g && a.accent.r <= 255);
  // Media imagen roja y media negra: gana el rojo y el desenfoque suaviza el borde.
  auto half = fill(64, 64, 0, 0, 0);
  for (int y = 0; y < 64; ++y) for (int x = 0; x < 32; ++x) half[size_t(4 * (y * 64 + x))] = 220;
  a = art::process(half.data(), 64, 64);
  assert(a.accent.r > 150 && a.accent.g < 60);
  for (int x = 1; x < 64; ++x) assert(std::abs(int(a.rgba[size_t(4 * (32 * 64 + x))]) - int(a.rgba[size_t(4 * (32 * 64 + x - 1))])) < 24);

  // El fondo nunca lee fuera de la portada, se mueve con el tiempo y no da saltos.
  float moved = 0;
  for (float t = 0; t < 4000; t += 37.3f)
    for (float u = 0; u <= 1; u += 0.25f)
      for (float v = 0; v <= 1; v += 0.25f) {
        float x, y, x2, y2;
        art::warp(u, v, t, 1, 1.25f, x, y);
        art::warp(u, v, t + 1 / 30.f, 1, 1.25f, x2, y2);
        assert(std::isfinite(x) && std::isfinite(y) && x >= 0 && x <= 1 && y >= 0 && y <= 1);
        assert(std::fabs(x - x2) < 0.05f && std::fabs(y - y2) < 0.05f);
        moved = std::max(moved, std::fabs(x - x2));
      }
  assert(moved > 0);
  assert(std::fabs(art::snoise(0, 0)) < 1e-4f);
}

static void mine() {
  // Las rutas guardadas nunca salen de la carpeta de música.
  for (const char* good : {"musica/a.mp3", "musica/Rock/Año 2/b c.flac", "musica/..a/b.mp3"}) assert(local::validPath(good));
  for (const char* bad : {"", "musica", "musica/", "musica/../m360-data.json", "musica/a/../../b.mp3", "musica//a.mp3", "musica/./a.mp3", "musicaX/a.mp3",
                          "/musica/a.mp3", "musica/a\\..\\b.mp3", "musica/hdd:/a.mp3", "musica/a\n.mp3", "game:/musica/a.mp3"}) assert(!local::validPath(bad));
  assert(!local::validPath("musica/" + std::string(local::MAX_PATH_BYTES, 'a')));
  assert(local::validArt("local:musica/a.mp3") && !local::validArt("local:m360-data.json") && !local::validArt("https://x.com/a.jpg"));
  assert(local::picture("local:musica/../m360-data.json").empty());

  assert(local::clean("Coraz\xf3n") == "Corazón" && local::clean("  a\tb ") == "a b" && local::clean("日本") == "日本");
  assert(local::clean(std::string(199, 'a') + "ñ") == std::string(199, 'a') && local::clean("   ").empty());
  assert(local::fold("ÁLBUM Ñandú") == "album nandu");
  assert(local::before("2 b", "10 a") && !local::before("10 a", "2 b") && local::before("a", "a1") && !local::before("a", "a"));
  assert(local::before("pista 007", "pista 8") && local::extension("A.B.MP3") == "mp3" && local::extension("sin").empty());
  auto named = [](const char* path, std::string title = {}, std::string artist = {}) {
    local::fromName(path, title, artist);
    return artist + "|" + title;
  };
  assert(named("musica/01 - Hola.mp3") == "|Hola" && named("musica/01. Queen - Hola.mp3") == "Queen|Hola");
  assert(named("musica/99 Luftballons.mp3") == "|99 Luftballons" && named("musica/1999.mp3") == "|1999" && named("musica/07.mp3") == "|07");
  assert(named("musica/A - B.mp3", "T", "X") == "X|T" && named("musica/A - B.mp3", "T") == "|T" && named("musica/A - B.mp3", "", "X") == "X|B");

  auto make = [](const char* path, const char* title, const char* artist, const char* album, int order, bool picture) {
    local::Song s;
    s.item.path = path;
    s.item.title = title;
    s.item.artist = artist;
    s.item.album = album;
    s.order = order;
    s.picture = picture;
    return s;
  };
  std::vector<local::Song> songs = {
      make("musica/suelta.mp3", "Zeta", "", "", 0, true), make("musica/Rock/Uno/10.mp3", "Él", "Ana", "Disco", 1002, false),
      make("musica/Rock/Uno/2.mp3", "Día", "ANA", "Disco", 1001, true), make("musica/Rock/Uno/3.mp3", "Bis", "Luis", "disco", 1003, true),
      make("musica/Pop/a.mp3", "Alma", "Luis", "Disco", 1, false)};
  local::Library all;
  local::arrange(songs, {{"musica/Pop", "musica/Pop/cover.jpg"}, {"musica/Rock/Uno", "musica/Rock/Uno/folder.png"}}, all);
  assert(all.songs.size() == 5 && all.byTitle.size() == 5);
  auto titles = [](const std::vector<Item>& items) {
    std::string out;
    for (const auto& i : items) out += i.title + " ";
    return out;
  };
  assert(titles(all.pick(all.byTitle)) == "Alma Bis Día Él Zeta ");
  assert(all.folders.size() == 3 && all.folders[0].item.title == "Pop" && all.folders[1].item.title == "Rock" && all.folders[1].item.count == 3);
  assert(all.folders[2].item.title == "Uno" && all.folders[2].item.artist == "Rock");
  assert(titles(all.contents(all.folders[2].item.id)) == "Día Bis Él ");
  // Mismo nombre de álbum en otra carpeta y sin artista del álbum: son dos álbumes.
  assert(all.albums.size() == 2 && all.artists.size() == 2 && all.artists[0].item.title == "ANA" && all.artists[0].item.count == 2);
  for (const auto& a : all.albums) {
    if (a.songs.size() == 3) assert(a.item.artist == "Varios artistas" && titles(all.pick(a.songs)) == "Día Él Bis ");
    else assert(a.item.artist == "Luis");
  }
  for (const auto& s : all.songs) {
    assert(s.local && music::validId(s.id) && s.cover == s.art && local::validArt(s.art));
    if (s.path.starts_with("musica/Rock")) assert(s.art == "local:musica/Rock/Uno/2.mp3");
    if (s.path.starts_with("musica/Pop")) assert(s.art == "local:musica/Pop/cover.jpg");
  }
  assert(all.contents("nada").empty());

  // El índice conserva los datos, también los nombres que no son UTF-8, y descarta rutas peligrosas.
  songs[0].size = 123;
  songs[0].modified = 1796000000;
  songs[1].item.path = "musica/Coraz\xf3n.mp3";
  songs[2].item.path = "musica/../fuera.mp3";
  auto index = local::decodeIndex(local::encodeIndex(songs));
  assert(index.size() == 4 && index["musica/suelta.mp3"].size == 123 && index["musica/suelta.mp3"].modified == 1796000000);
  assert(index["musica/suelta.mp3"].picture && index.count("musica/Coraz\xf3n.mp3") && index["musica/Coraz\xf3n.mp3"].order == 1002);
  assert(local::decodeIndex("{").empty() && local::decodeIndex(R"({"version":2,"songs":[]})").empty());

  // Un "me gusta" propio guarda su ruta; una ruta o portada manipulada no se acepta.
  Store s, r;
  assert(s.toggleLike(all.songs[1]) && r.decode(s.encode()));
  assert(r.liked[0].local && r.liked[0].path == all.songs[1].path && r.liked[0].album == all.songs[1].album && r.liked[0].art == all.songs[1].art);
  assert(!r.decode(R"({"version":1,"liked":[{"id":"a","title":"t","path":"musica/../x.mp3"}],"recent":[]})"));
  assert(r.decode(R"({"version":1,"liked":[{"id":"a","title":"t","art":"local:musica/a.mp3"}],"recent":[]})") && r.liked[0].art.empty());

  // Sin artista no se pregunta por la letra.
  Fake net;
  net.answers = {reply(200, "[]")};
  Item unknown = song("a");
  unknown.artist.clear();
  assert(lyrics::fetch(net, unknown).empty() && net.asked.empty());

  // Carpeta: se crea si falta, y lo que no es música se cuenta sin detener la lectura.
  char dir[] = "/tmp/m360-musica-XXXXXX";
  assert(mkdtemp(dir));
  local::root = std::string(dir) + "/";
  std::atomic_bool cancel{false};
  auto first = local::scan(cancel);
  assert(first && first->folder && first->songs.empty() && !first->skipped && exists(local::root + "musica"));
  assert(files::write(local::root + "musica/falsa.mp3", "esto no es un MP3") && files::write(local::root + "musica/LEEME.txt", "hola") &&
         files::write(local::root + "musica/otra.wav", "RIFF") && files::write(local::root + "musica/.oculta.mp3", "x"));
  auto second = local::scan(cancel);
  assert(second && second->songs.empty() && second->skipped == 2);
  cancel = true;
  assert(!local::scan(cancel));
  for (const char* f : {"musica/falsa.mp3", "musica/LEEME.txt", "musica/otra.wav", "musica/.oculta.mp3", "musica", "m360-musica.json", ""})
    std::remove((local::root + f).c_str());
  local::root.clear();
}

int main() {
  mine();
  catalogue();
  redirects();
  words();
  order();
  saved();
  colours();
  std::puts("m360_test: OK");
}
