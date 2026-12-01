// M360: música en Xbox 360. El diseño es el de ytm-rs (Rust/egui, GPL-3.0) pasado a C++ y a mando, sobre el motor de
// Tube360 (MIT). Ver README.md. El mismo código corre en el PC (SDL + Vulkan) y en la consola (vulkan4xenon).
// SPDX-License-Identifier: GPL-3.0-only
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#undef STB_TRUETYPE_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#include "stb_image.h"
#undef STB_IMAGE_IMPLEMENTATION

#include "audio.hpp"
#include "boot_log.h"
#include "display_layout.hpp"
#include "gfx.hpp"
#include "loader.hpp"
#include "startup.hpp"
#include "store.hpp"
#include "ui.hpp"

#ifdef __XSDK__
#include "xsdk/net.h"
extern "C" void install_player_fault_handler();
// XAM empieza con 16 KB de recepción por socket; 63 KB le da margen al audio.
extern "C" const XsdkNetworkLimits xsdk_network_limits = {32, 8, 63, 16};
#endif

using gfx::Color;
using loader::Job;
using music::Item;
using K = i18n::Key;
using namespace ui;

static const char* failureText(yt::Failure f) {
  switch (f) {
    case yt::Failure::TLS_DATE: return "Revisa la fecha y la hora de la consola";
    case yt::Failure::TLS: return "No se pudo verificar la conexión segura";
    case yt::Failure::DNS: return "No se encontró el servidor: revisa la red";
    case yt::Failure::HTTP: return "Audius rechazó la solicitud";
    case yt::Failure::JSON: return "Audius cambió su respuesta: hay que actualizar la app";
    default: return "No hay conexión con Audius";
  }
}
static std::string amount(int n) {
  char b[32];
  if (n >= 1000000) std::snprintf(b, sizeof b, "%.1f M", n / 1e6);
  else if (n >= 1000) std::snprintf(b, sizeof b, "%.1f K", n / 1e3);
  else std::snprintf(b, sizeof b, "%d", n);
  return b;
}
static std::string clockText(double seconds) {
  char b[32];
  const int s = std::max(0, int(seconds));
  std::snprintf(b, sizeof b, "%d:%02d", s / 60, s % 60);
  return b;
}
static std::string countText(const Item& i) {
  if (i.count <= 0) return "";
  return amount(i.count) + (i.kind == Item::TRACK ? " reproducciones" : i.kind == Item::ARTIST && !i.local ? " seguidores" : i.count == 1 ? " canción" : " canciones");
}
static std::string join(const std::string& a, const std::string& b) { return a.empty() ? b : b.empty() ? a : a + " • " + b; }

// ---------------------------------------------------------------- pantallas
// CHIPS: botones. GRID: canciones en columnas de 4. CARDS: tarjetas. LIST: filas. TOP: mejor resultado y canciones.
struct Shelf {
  enum Kind { CHIPS, GRID, CARDS, LIST, TOP } kind = CARDS;
  std::string eyebrow, title;
  std::vector<Item> items;
  std::vector<std::string> labels;
  bool pending = false, tabs = false;  // tabs: los botones cambian lo que muestra la pantalla
  int sel = 0;
  float scroll = 0;
  int count() const { return kind == CHIPS ? int(labels.size()) : int(items.size()); }
};
struct Page {
  enum Kind { HOME, EXPLORE, LIBRARY, SEARCH, DETAIL } kind = HOME;
  Item item;          // DETAIL
  std::string query;  // SEARCH
  std::vector<Shelf> shelves;
  std::vector<music::Page> found;  // SEARCH: canciones, artistas y listas
  yt::Failure failure = yt::Failure::NONE;
  uint64_t stamp = 0;  // 0: sin cargar
  int row = 0, chip = 0;
  float scroll = 0;

  bool loading() const { return std::any_of(shelves.begin(), shelves.end(), [](const Shelf& s) { return s.pending; }); }
  bool empty() const { return std::all_of(shelves.begin(), shelves.end(), [](const Shelf& s) { return s.items.empty(); }); }
  // Las secciones aparecen en orden: así las que llegan tarde no empujan a las que ya se ven.
  std::vector<int> visible() const {
    std::vector<int> out;
    for (size_t i = 0; i < shelves.size() && !shelves[i].pending; ++i) if (shelves[i].count()) out.push_back(int(i));
    return out;
  }
};
struct Genre { const char *label, *name; };
static constexpr Genre GENRES[] = {{"Todo", ""}, {"Latina", "Latin"}, {"Electrónica", "Electronic"}, {"Hip-Hop", "Hip-Hop/Rap"}, {"Pop", "Pop"},
                                   {"Rock", "Rock"}, {"House", "House"}, {"Lo-Fi", "Lo-Fi"}, {"R&B", "R&B/Soul"}};

class App {
 public:
  App(gfx::Gfx& g_, std::string assets) : g(g_), storePath(assets + "m360-data.json") { local::root = assets; }

  bool init(const display::Layout& layout, const std::string& assets) {
    W = layout.width;
    narrow = layout.narrow;
    big = layout.sd ? 1.35f : 1;
    if (!gfx::loadFonts(g, assets, {{"inter-400.ttf", 16.5f * big}, {"inter-600.ttf", 16.5f * big}, {"inter-400.ttf", 14.5f * big},
                                    {"inter-600.ttf", 12.5f * big}, {"inter-700.ttf", 25 * big}, {"inter-700.ttf", 40 * big},
                                    {"inter-700.ttf", 33 * big}, {"lucide.ttf", 22 * big, ICONS}, {"lucide.ttf", 34 * big, ICONS}}))
      startup::fail(K::StartupFonts, "inter-*.ttf, lucide.ttf", K::StartupCopy);
    if (!player.init() || !api.start("catalogo", 2) || !pictures.start("imagenes", 2) || !disk.start("disco", 1)) return false;

    side = narrow ? 84 : 214;
    x0 = side + 24;
    contentW = W - x0 - 28;
    rowH = std::max(54.f, lineH(g, F_SEMI) + lineH(g, F_SMALL) + 14);
    cardS = 148 * (big > 1 ? 1.15f : 1);
    chipH = lineH(g, F_SEMI) + 14;
    top = 34 + chipH + 8;

    cover = gfx::makeImage(g, loader::COVER, loader::COVER, VK_FORMAT_R8G8B8A8_UNORM, true);
    // Mientras no suena nada: un fondo gris propio.
    uint8_t base[16 * 16 * 4];
    for (int i = 0; i < 16 * 16; ++i) {
      const float t = float(i % 16 + i / 16) / 30, glow = std::max(0.f, 1 - std::fabs(t - 0.3f) * 3);
      const uint8_t px[4] = {uint8_t(58 + 62 * glow), uint8_t(57 + 55 * glow), uint8_t(62 + 52 * glow), 255};
      std::memcpy(base + 4 * i, px, 4);
    }
    defaultBack = art::process(base, 16, 16).rgba;
    for (auto& t : back) {
      t = gfx::makeImage(g, art::SIZE, art::SIZE, VK_FORMAT_R8G8B8A8_UNORM, true);
      gfx::upload(g, t, defaultBack.data(), defaultBack.size());
    }

    if (!store.load(storePath)) say("No se pudieron leer tus me gusta y ajustes");
    queue.shuffled = store.shuffle;
    queue.repeat = store.repeat;
    player.volume(store.volume);
    for (int i = 0; i < 4; ++i) roots[i].kind = Page::Kind(i);
    startScan();
    openRoot(Page::HOME);
    bootStart = SDL_GetTicks();
    return true;
  }

  bool quit = false;
  Input in;

  std::string status() {
    const auto* s = queue.current();
    Page& p = page();
    const auto vis = p.visible();
    const int r = active(p, vis);
    char b[512];
    std::snprintf(b, sizeof b,
                  "foco=%d pagina=%d detalles=%u fila=%d sel=%d secciones=%u cargando=%d fallo=%s escribiendo=%d texto='%s' sonando=%d cajon=%d "
                  "mias=%d leyendo=%d cola=%d/%u mezcla=%d repetir=%d estado=%d pausa=%d pos=%.1f reserva=%.1f gusta=%u recientes=%u letra=%u vol=%.1f cancion='%.60s'",
                  focus, int(p.kind), unsigned(details.size()), r, r < 0 ? -1 : p.shelves[size_t(r)].sel, unsigned(vis.size()), p.loading(),
                  yt::failureName(p.failure), typing, keyboard.text.c_str(), nowPlaying, drawer, mine ? int(mine->songs.size()) : -1, scanning, queue.index, unsigned(queue.items.size()),
                  queue.shuffled, queue.repeat, player.state(), player.isPaused(), position(), player.buffered(), unsigned(store.liked.size()),
                  unsigned(store.recent.size()), unsigned(lyric.size()), store.volume, s ? s->title.c_str() : "");
    return b;
  }

  void update(uint64_t time) {
    dt = std::min(0.1f, float(time - now) / 1000);
    now = time;
    ++frame;
    receive();
    playback();
    if (!bootEnd && std::any_of(std::begin(in.fired), std::end(in.fired), [](bool f) { return f; })) bootEnd = now;
    act();
    for (bool& f : in.fired) f = false;
  }

  void draw() {
    const float step = std::min(1.f, dt * 10);
    npShown += ((nowPlaying ? 1.f : 0.f) - npShown) * step;
    accent.r += (accentTo.r - accent.r) * step;
    accent.g += (accentTo.g - accent.g) * step;
    accent.b += (accentTo.b - accent.b) * step;
    background();
    if (nowPlaying) drawNowPlaying();
    else {
      drawSide();
      drawTop();
      if (typing) drawKeyboard();
      else drawPage(page());
    }
    drawBar();
    if (drawer) drawQueue();
    drawSplash();
    drawToast();
  }
  void close() {
    player.stop();
    save();
  }

 private:
  enum Focus { SIDE, SEARCH_BOX, CONTENT };
  enum Control { LIKE, SHUFFLE, PREVIOUS, PLAY, NEXT, REPEAT, QUEUE, CONTROLS };
  static constexpr float H = 720, BAR = 74, COVER_SMALL = 40;
  static constexpr size_t MAX_DETAILS = 12;

  gfx::Gfx& g;
  std::string storePath;
  Store store;
  Queue queue;
  audio::Player player;
  loader::Thumbs thumbs;
  Keyboard keyboard;

  Page roots[4];
  std::vector<Page> details;  // listas y artistas abiertos, uno encima de otro
  int root = 0, focus = CONTENT, sideSel = 0, control = PLAY, queueSel = 0;
  bool typing = false, nowPlaying = false, drawer = false;
  uint64_t stamps = 0, now = 0, frame = 0, toastUntil = 0, bootStart = 0, bootEnd = 0;
  std::string toast;
  float dt = 0, npShown = 0, queueScroll = 0;

  float W = 1280, big = 1, side = 0, x0 = 0, contentW = 0, rowH = 0, cardS = 0, chipH = 0, top = 0;
  bool narrow = false;

  // Reproducción
  uint64_t songStamp = 0, playAt = 0, seekAt = 0;  // playAt y seekAt: acciones que esperan a que se deje de pulsar
  double seekTo = -1;
  int failures = 0;
  bool settled = true;  // ya se actuó sobre el final o el fallo de esta canción
  bool heard = false;   // ya sonó y está en recientes

  std::shared_ptr<local::Library> mine;  // música propia; nulo hasta la primera lectura
  bool scanning = false, scanAsked = false;

  // Portada, fondo y letra de la canción actual
  gfx::Tex cover, back[2];
  std::vector<uint8_t> defaultBack;
  bool coverReady = false, lyricsPending = false;
  int backNow = 0;
  uint64_t backSince = 0;
  Color accent = DEFAULT_ACCENT, accentTo = DEFAULT_ACCENT;
  struct Verse { double at; std::vector<std::string> rows; float y, h; };
  std::vector<Verse> lyric;
  lyrics::Lines lyricLines;
  float lyricScroll = 0;

  // Al final: sus hilos se detienen antes de destruir lo demás.
  loader::Worker api, pictures, disk;

  // ---------------------------------------------------------------- utilidades
  Page& page() { return details.empty() ? roots[root] : details.back(); }
  void say(std::string text) { toast = std::move(text); toastUntil = SDL_GetTicks() + 4000; }
  void save() { if (!store.save(storePath)) say("No se pudo guardar en esta unidad"); }
  // Fila con el foco: la elegida o, si todavía no se ve, la más cercana por encima.
  static int active(const Page& p, const std::vector<int>& vis) {
    int out = vis.empty() ? -1 : vis.front();
    for (int i : vis) if (i <= p.row) out = i;
    return out;
  }
  static void glide(float& value, float target, float dt) {
    value += (target - value) * std::min(1.f, dt * 14);
    if (std::fabs(value - target) < 0.5f) value = target;
  }

  // ---------------------------------------------------------------- carga de pantallas
  void request(Page& p, Shelf::Kind kind, std::string eyebrow, std::string title, std::function<music::Page(yt::Transport&)> fetch) {
    Shelf s;
    s.kind = kind;
    s.eyebrow = std::move(eyebrow);
    s.title = std::move(title);
    s.pending = true;
    Job j;
    j.stamp = p.stamp;
    j.slot = p.shelves.size();
    j.fetch = std::move(fetch);
    p.shelves.push_back(std::move(s));
    api.add(std::move(j));
  }
  void addShelf(Page& p, Shelf::Kind kind, std::string title, std::vector<Item> items) {
    Shelf s;
    s.kind = kind;
    s.title = std::move(title);
    s.items = std::move(items);
    p.shelves.push_back(std::move(s));
  }
  void addButtons(Page& p) {
    Shelf s;
    s.kind = Shelf::CHIPS;
    s.labels = {"Reproducir", "Aleatorio"};
    p.shelves.push_back(std::move(s));
  }
  void addTabs(Page& p, std::vector<std::string> labels) {
    Shelf s;
    s.kind = Shelf::CHIPS;
    s.tabs = true;
    s.labels = std::move(labels);
    s.sel = p.chip;
    p.shelves.push_back(std::move(s));
  }
  void buildMine(Page& p) {
    if (!mine) {
      Shelf wait;
      wait.pending = true;
      p.shelves.push_back(std::move(wait));
      return;
    }
    if (mine->songs.empty()) return;
    addButtons(p);
    auto groups = [&](const char* title, const std::vector<local::Group>& list) {
      std::vector<Item> items;
      for (const auto& i : list) items.push_back(i.item);
      addShelf(p, Shelf::CARDS, title, std::move(items));
    };
    groups("Carpetas", mine->folders);
    groups("Álbumes", mine->albums);
    groups("Artistas", mine->artists);
    addShelf(p, Shelf::LIST, "Todas las canciones", mine->pick(mine->byTitle));
    std::string note = std::to_string(mine->songs.size()) + (mine->songs.size() == 1 ? " CANCIÓN" : " CANCIONES");
    if (mine->skipped) note = join(note, std::to_string(mine->skipped) + (mine->skipped == 1 ? " OMITIDO" : " OMITIDOS"));
    if (mine->full) note = join(note, "LÍMITE ALCANZADO");
    p.shelves.back().eyebrow = note;
  }
  // La lista anterior sigue en uso hasta que llega la nueva.
  void startScan() {
    if (scanning) return;
    scanning = true;
    Job j;
    j.type = Job::SCAN;
    disk.add(std::move(j));
  }
  void forget(uint64_t stamp) { api.drop([=](const Job& j) { return j.type == Job::LIST && j.stamp == stamp; }); }

  void build(Page& p) {
    if (p.stamp) forget(p.stamp);
    p.stamp = ++stamps;
    p.shelves.clear();
    p.found.clear();
    p.failure = yt::Failure::NONE;
    auto genre = [&](Shelf::Kind kind, int index, const char* eyebrow, int limit) {
      const std::string name = GENRES[index].name;
      request(p, kind, eyebrow, GENRES[index].label, [=](yt::Transport& net) { return music::trending(net, name, limit); });
    };
    switch (p.kind) {
      case Page::HOME: {
        std::vector<std::string> names;
        for (const auto& i : GENRES) names.emplace_back(i.label);
        addTabs(p, std::move(names));
        if (p.chip) { genre(Shelf::LIST, p.chip, "LO MÁS ESCUCHADO", 40); break; }
        request(p, Shelf::GRID, "", "Selección rápida", [](yt::Transport& net) { return music::trending(net); });
        request(p, Shelf::CARDS, "", "Listas del momento", [](yt::Transport& net) { return music::playlists(net); });
        genre(Shelf::CARDS, 1, "PARA BAILAR", 12);
        request(p, Shelf::CARDS, "POR DESCUBRIR", "Artistas emergentes", [](yt::Transport& net) { return music::underground(net); });
        break;
      }
      case Page::EXPLORE:
        for (int i = 2; i < int(std::size(GENRES)); ++i) genre(Shelf::CARDS, i, "", 12);
        break;
      case Page::LIBRARY:
        addTabs(p, {"Me gusta", "Mi música"});
        if (p.chip == 1) { buildMine(p); break; }
        if (!store.liked.empty()) addButtons(p);
        addShelf(p, Shelf::CARDS, "Escuchado hace poco", store.recent);
        addShelf(p, Shelf::LIST, "Tus me gusta", store.liked);
        break;
      case Page::SEARCH: {
        const std::string q = p.query;
        p.found.resize(3);
        request(p, Shelf::TOP, "", "", [=](yt::Transport& net) { return music::searchTracks(net, q); });
        request(p, Shelf::CARDS, "", "", [=](yt::Transport& net) { return music::searchArtists(net, q); });
        request(p, Shelf::CARDS, "", "", [=](yt::Transport& net) { return music::searchPlaylists(net, q); });
        break;
      }
      case Page::DETAIL: {
        const Item item = p.item;
        addButtons(p);
        if (item.local) { addShelf(p, Shelf::LIST, "Canciones", mine ? mine->contents(item.id) : std::vector<Item>()); break; }
        request(p, Shelf::LIST, "", "Canciones", [=](yt::Transport& net) { return music::contents(net, item); });
        break;
      }
    }
  }
  // Con las tres respuestas: mejor resultado junto a las primeras canciones, y después artistas, listas y el resto.
  void arrangeSearch(Page& p) {
    auto& songs = p.found[0].items;
    auto& artists = p.found[1].items;
    std::vector<Item> first, rest;
    const std::string wanted = lyrics::normalize(p.query);
    for (const auto& a : artists)
      if (first.empty() && !wanted.empty() && lyrics::normalize(a.title) == wanted) first.push_back(a);
    const size_t beside = 4 + (first.empty() ? 1 : 0);  // sin artista exacto, la primera canción es el mejor resultado
    for (size_t i = 0; i < songs.size(); ++i) (i < beside ? first : rest).push_back(songs[i]);
    p.shelves.clear();
    if (narrow || first.size() < 2) addShelf(p, Shelf::LIST, "Mejores resultados", std::move(first));
    else addShelf(p, Shelf::TOP, "Mejor resultado", std::move(first));
    addShelf(p, Shelf::CARDS, "Artistas", std::move(artists));
    addShelf(p, Shelf::CARDS, "Listas", std::move(p.found[2].items));
    addShelf(p, Shelf::LIST, "Más canciones", std::move(rest));
    p.found.clear();
  }
  void openRoot(int next) {
    for (auto& d : details) forget(d.stamp);
    details.clear();
    thumbs.cancel(pictures);
    Page& p = roots[next];
    const bool again = root == next && p.stamp;
    root = next;
    if (next < 3) sideSel = next;
    typing = false;
    if (p.kind == Page::SEARCH) return;
    if (p.kind == Page::LIBRARY && p.chip == 1 && again) {
      startScan();
      scanAsked = true;
      say("Buscando cambios en tu música...");
    }
    if (!p.stamp || again || p.kind == Page::LIBRARY || (p.failure != yt::Failure::NONE && !p.loading())) {
      if (again || !p.stamp) { p.row = p.kind == Page::HOME && !p.chip ? 1 : 0; p.scroll = 0; }
      build(p);
    }
  }
  void openDetail(const Item& item) {
    if (details.size() >= MAX_DETAILS) { forget(details.front().stamp); details.erase(details.begin()); }
    thumbs.cancel(pictures);
    Page p;
    p.kind = Page::DETAIL;
    p.item = item;
    build(p);
    details.push_back(std::move(p));
    focus = CONTENT;
  }
  void search() {
    const std::string q = keyboard.query();
    if (Keyboard::length(q) < Keyboard::MIN) { say("Escribe al menos 2 letras"); return; }
    openRoot(Page::SEARCH);
    Page& p = roots[Page::SEARCH];
    p.query = q;
    p.row = 0;
    p.scroll = 0;
    build(p);
    focus = CONTENT;
  }

  void receive() {
    loader::Result r;
    while (api.pop(r)) {
      if (r.job.type == Job::LYRICS) {
        if (r.job.stamp != songStamp) continue;
        lyricsPending = false;
        lyricLines = std::move(r.lines);
        layoutLyrics();
        continue;
      }
      Page* p = nullptr;
      for (auto& x : roots) if (x.stamp == r.job.stamp) p = &x;
      for (auto& x : details) if (x.stamp == r.job.stamp) p = &x;
      if (!p || r.job.slot >= p->shelves.size()) continue;  // de una carga que ya se reemplazó
      if (!bootEnd) bootEnd = now;
      if (r.page.failure != yt::Failure::NONE) p->failure = r.page.failure;
      p->shelves[r.job.slot].pending = false;
      if (p->kind != Page::SEARCH) p->shelves[r.job.slot].items = std::move(r.page.items);
      else {
        p->found[r.job.slot] = std::move(r.page);
        if (!p->loading()) arrangeSearch(*p);
      }
    }
    while (disk.pop(r)) {
      scanning = false;
      if (!r.library) continue;
      mine = std::move(r.library);
      if (scanAsked) say(mine->songs.empty() ? "No se encontró música" : "Tu música está actualizada");
      scanAsked = false;
      if (details.empty() && root == Page::LIBRARY && page().chip == 1) refresh(page());
    }
    // Subir una imagen detiene la GPU un momento: pocas por cuadro.
    for (int n = 0; n < 2 && pictures.pop(r); ++n) {
      if (r.job.type == Job::THUMBNAIL) { thumbs.arrived(g, r.job.url, r.rgba, frame); continue; }
      if (r.job.stamp != songStamp) continue;
      const bool ok = !r.rgba.empty();
      vkDeviceWaitIdle(g.dev);
      if (ok) gfx::upload(g, cover, r.rgba.data(), r.rgba.size());
      coverReady = ok;
      showBack(ok ? r.art.rgba : defaultBack);
      accentTo = ok ? Color{r.art.accent.r / 255, r.art.accent.g / 255, r.art.accent.b / 255, 1} : DEFAULT_ACCENT;
    }
  }
  void showBack(const std::vector<uint8_t>& rgba) {
    backNow ^= 1;
    gfx::upload(g, back[backNow], rgba.data(), rgba.size());
    backSince = now;
  }

  // ---------------------------------------------------------------- reproducción
  double position() { return seekTo >= 0 ? seekTo : playAt ? 0 : player.position(); }
  bool busy() const { return playAt || seekTo >= 0 || player.state() == audio::LOADING; }
  bool sounding() const { return queue.current() && !player.isPaused() && (busy() || player.state() == audio::PLAYING); }

  // Muestra la canción al momento; el audio empieza cuando se deja de pulsar, para no abrir una conexión por cada salto.
  void playCurrent() {
    if (!queue.current()) return;
    player.stop();
    player.pause(false);
    api.drop([](const Job& j) { return j.type == Job::LYRICS; });
    pictures.drop([](const Job& j) { return j.type == Job::COVER_ART; });
    songStamp = ++stamps;
    seekTo = -1;
    playAt = now + 250;
    settled = heard = false;
    coverReady = false;
    lyricsPending = true;
    lyric.clear();
    lyricLines.clear();
    lyricScroll = 0;
  }
  void startSong() {
    playAt = 0;
    const Item song = *queue.current();
    player.play(song.local ? song.path : music::streamUrl(song.id));
    LOG("m360: suena %s - %s", song.artist.c_str(), song.title.c_str());
    Job words;
    words.type = Job::LYRICS;
    words.stamp = songStamp;
    words.song = song;
    api.add(std::move(words));
    Job image;
    image.type = Job::COVER_ART;
    image.stamp = songStamp;
    image.url = song.cover;
    image.fallback = song.art;
    image.mirrors = song.mirrors;
    pictures.add(std::move(image), true);
  }
  void playList(const std::vector<Item>& items, int start) {
    std::vector<Item> songs;
    int at = 0;
    for (int i = 0; i < int(items.size()); ++i) {
      if (items[size_t(i)].kind != Item::TRACK) continue;
      if (i == start) at = int(songs.size());
      songs.push_back(items[size_t(i)]);
    }
    if (songs.empty()) return;
    failures = 0;
    queue.set(std::move(songs), at);
    playCurrent();
  }
  void playAll(const std::vector<Item>& items, bool shuffled) {
    if (items.empty()) return;
    queue.shuffled = store.shuffle = shuffled;
    playList(items, shuffled ? int(queue.random() % items.size()) : 0);
  }
  void skip(bool forward) {
    if (!queue.current()) return;
    failures = 0;
    // Como en ytm-rs: pasados unos segundos, "anterior" vuelve al principio.
    if (!forward && !playAt && position() > 3 && player.state() == audio::PLAYING) { seek(-position()); return; }
    if (forward ? queue.next(false) : queue.previous()) playCurrent();
    else say("No hay más canciones en la cola");
  }
  void togglePlay() {
    if (!queue.current()) return;
    const auto s = player.state();
    if (!playAt && (s == audio::IDLE || s == audio::ENDED || s == audio::FAILED)) { failures = 0; playCurrent(); }
    else player.pause(!player.isPaused());
  }
  // Los saltos seguidos se suman y se hace una sola búsqueda.
  void seek(double delta) {
    const Item* song = queue.current();
    if (!song || playAt || song->seconds <= 0 || (player.state() != audio::PLAYING && player.state() != audio::LOADING)) return;
    seekTo = std::clamp(position() + delta, 0.0, std::max(0.0, song->seconds - 2.0));
    seekAt = now + 400;
  }
  void toggleLike() {
    const Item* song = queue.current();
    if (!song) return;
    if (!store.toggleLike(*song)) { say("Ya tienes " + std::to_string(Store::LIKES) + " me gusta: quita uno primero"); return; }
    say(store.likes(song->id) ? "Guardada en tus me gusta" : "Quitada de tus me gusta");
    save();
    Page& p = page();
    if (p.kind == Page::LIBRARY && p.chip == 0) refresh(p);
  }
  // Rehace la pantalla sin perder el lugar.
  void refresh(Page& p) {
    const std::vector<Shelf> old = p.shelves;
    const int row = active(p, p.visible());
    build(p);
    p.row = 0;
    for (size_t i = 0; i < p.shelves.size(); ++i)
      for (size_t k = 0; k < old.size(); ++k) {
        Shelf& s = p.shelves[i];
        if (old[k].pending || old[k].kind != s.kind || old[k].title != s.title || old[k].tabs != s.tabs) continue;
        s.sel = std::clamp(old[k].sel, 0, std::max(0, s.count() - 1));
        s.scroll = old[k].scroll;
        if (int(k) == row) p.row = int(i);
      }
  }
  void toggleShuffle() {
    queue.toggleShuffle();
    store.shuffle = queue.shuffled;
    queueSel = std::max(0, queue.index);
    say(queue.shuffled ? "Aleatorio activado" : "Aleatorio desactivado");
    save();
  }
  void cycleRepeat() {
    store.repeat = queue.repeat = (queue.repeat + 1) % 3;
    say(queue.repeat == Queue::ONE ? "Repetir esta canción" : queue.repeat == Queue::ALL ? "Repetir la cola" : "Sin repetir");
    save();
  }
  void openQueue() {
    if (!queue.current()) { say("La cola está vacía: elige una canción"); return; }
    drawer = true;
    queueSel = queue.index;
    queueScroll = std::max(0.f, float(queueSel - 3) * rowH);
  }
  void playback() {
    if (playAt && now >= playAt) startSong();
    if (seekTo >= 0 && now >= seekAt) {
      player.seek(seekTo);
      seekTo = -1;
    }
    player.update();
    if (player.state() == audio::PLAYING && !heard && queue.current()) {
      heard = true;
      failures = 0;
      store.played(*queue.current());
      save();
    }
    if (settled || playAt || seekTo >= 0) return;
    if (player.state() == audio::ENDED) {
      settled = true;
      if (queue.next(true)) playCurrent();
    } else if (player.state() == audio::FAILED) {
      settled = true;
      const auto f = player.lastFailure();
      LOG("m360: fallo de audio, %s", yt::failureName(f));
      // Sin red no tiene sentido probar otra. Si falla esa canción, se prueba la siguiente, con límite.
      const bool song = f == yt::Failure::NONE || f == yt::Failure::HTTP || f == yt::Failure::JSON;
      if (!song) say(failureText(f));
      else if (++failures <= 3 && queue.next(false)) { say("Esa canción no está disponible: paso a la siguiente"); playCurrent(); }
      else say("No se pudo reproducir la canción");
    }
  }

  // ---------------------------------------------------------------- mando
  void act() {
    if (in.hit(Input::LB)) skip(false);
    if (in.hit(Input::RB)) skip(true);
    if (in.hit(Input::LT)) seek(-10);
    if (in.hit(Input::RT)) seek(10);
    if (in.hit(Input::BACK)) toggleLike();
    if (typing && !drawer && !nowPlaying) { actKeyboard(); return; }
    if (in.hit(Input::X)) togglePlay();
    if (drawer) { actQueue(); return; }
    if (in.hit(Input::Y)) { openQueue(); return; }
    if (nowPlaying) { actNowPlaying(); return; }
    if (in.hit(Input::START)) {
      if (queue.current()) { nowPlaying = true; npShown = 0; control = PLAY; }
      else say("Elige una canción para empezar");
      return;
    }
    if (focus == SIDE) actSide();
    else if (focus == SEARCH_BOX) actSearchBox();
    else actContent();
  }
  void actKeyboard() {
    keyboard.move(int(in.hit(Input::RIGHT)) - int(in.hit(Input::LEFT)), int(in.hit(Input::DOWN)) - int(in.hit(Input::UP)));
    if (in.hit(Input::A)) keyboard.type(keyboard.rows[size_t(keyboard.row)][size_t(keyboard.col)]);
    if (in.hit(Input::X)) keyboard.erase();
    if (in.hit(Input::Y)) keyboard.type(" ");
    if (in.hit(Input::B)) typing = false;
    else if (in.hit(Input::START)) search();
  }
  void actQueue() {
    const int last = int(queue.items.size()) - 1;
    if (in.hit(Input::UP)) queueSel = std::max(0, queueSel - 1);
    if (in.hit(Input::DOWN)) queueSel = std::min(last, queueSel + 1);
    if (in.hit(Input::A)) {
      if (queueSel == queue.index) togglePlay();
      else { queue.index = queueSel; failures = 0; playCurrent(); }
    }
    if (in.hit(Input::B) || in.hit(Input::Y) || in.hit(Input::LEFT)) drawer = false;
  }
  void actNowPlaying() {
    control = std::clamp(control + int(in.hit(Input::RIGHT)) - int(in.hit(Input::LEFT)), 0, CONTROLS - 1);
    const int louder = int(in.hit(Input::UP)) - int(in.hit(Input::DOWN));
    if (louder) {
      store.volume = std::clamp(std::round(store.volume * 10 + float(louder)) / 10, 0.f, 1.f);
      player.volume(store.volume);
      say("Volumen: " + std::to_string(int(std::lround(store.volume * 100))) + " %");
    }
    if (in.hit(Input::A)) switch (control) {
      case LIKE: toggleLike(); break;
      case SHUFFLE: toggleShuffle(); break;
      case PREVIOUS: skip(false); break;
      case PLAY: togglePlay(); break;
      case NEXT: skip(true); break;
      case REPEAT: cycleRepeat(); break;
      case QUEUE: openQueue(); break;
    }
    if (in.hit(Input::B) || in.hit(Input::START)) { nowPlaying = false; save(); }
  }
  void actSide() {
    sideSel = std::clamp(sideSel + int(in.hit(Input::DOWN)) - int(in.hit(Input::UP)), 0, 3);
    if (in.hit(Input::RIGHT)) focus = CONTENT;
    else if (in.hit(Input::B)) { focus = CONTENT; if (!details.empty()) details.pop_back(); }
    else if (in.hit(Input::A)) {
      if (sideSel == 3) quit = true;
      else { openRoot(sideSel); focus = CONTENT; }
    }
  }
  void actSearchBox() {
    if (in.hit(Input::A)) typing = true;
    else if (in.hit(Input::DOWN) || in.hit(Input::B)) focus = CONTENT;
    else if (in.hit(Input::LEFT)) { focus = SIDE; sideSel = std::min(sideSel, 2); }
  }
  void actContent() {
    Page& p = page();
    if (in.hit(Input::B)) {
      if (!details.empty()) { forget(p.stamp); details.pop_back(); thumbs.cancel(pictures); }
      else if (p.kind == Page::SEARCH) typing = true;
      else focus = SIDE;
      return;
    }
    const auto vis = p.visible();
    const int r = active(p, vis);
    const bool up = in.hit(Input::UP), down = in.hit(Input::DOWN), left = in.hit(Input::LEFT), right = in.hit(Input::RIGHT), a = in.hit(Input::A);
    if (a && p.failure != yt::Failure::NONE && p.empty() && !p.loading()) { build(p); return; }
    if (r < 0) {
      if (up) focus = SEARCH_BOX;
      else if (left) focus = SIDE;
      return;
    }
    Shelf& s = p.shelves[size_t(r)];
    const int n = s.count();
    bool leaveUp = false, leaveDown = false, leaveLeft = false;
    switch (s.kind) {
      case Shelf::GRID:
        if (up) { if (s.sel % 4) --s.sel; else leaveUp = true; }
        if (down) { if (s.sel % 4 < 3 && s.sel + 1 < n) ++s.sel; else leaveDown = true; }
        if (left) { if (s.sel >= 4) s.sel -= 4; else leaveLeft = true; }
        if (right && s.sel / 4 < (n - 1) / 4) s.sel = std::min(s.sel + 4, n - 1);
        break;
      case Shelf::LIST:
        if (up) { if (s.sel) --s.sel; else leaveUp = true; }
        if (down) { if (s.sel + 1 < n) ++s.sel; else leaveDown = true; }
        leaveLeft = left;
        break;
      case Shelf::TOP:
        if (up) { if (s.sel > 1) --s.sel; else leaveUp = true; }
        if (down) { if (s.sel && s.sel + 1 < n) ++s.sel; else leaveDown = true; }
        if (left) { if (s.sel) s.sel = 0; else leaveLeft = true; }
        if (right && !s.sel) s.sel = 1;
        break;
      default:
        leaveUp = up;
        leaveDown = down;
        if (left) { if (s.sel) --s.sel; else leaveLeft = true; }
        if (right && s.sel + 1 < n) ++s.sel;
    }
    const auto at = std::find(vis.begin(), vis.end(), r);
    if (leaveLeft) focus = SIDE;
    else if (leaveUp) { if (at == vis.begin()) focus = SEARCH_BOX; else p.row = *(at - 1); }
    else if (leaveDown && at + 1 != vis.end()) {
      p.row = *(at + 1);
      Shelf& to = p.shelves[size_t(p.row)];
      if (to.kind == Shelf::LIST) to.sel = 0;
    } else if (a) press(p, s);
  }
  void press(Page& p, Shelf& s) {
    if (s.kind == Shelf::CHIPS) {
      if (s.tabs) {
        if (p.chip == s.sel) return;
        p.chip = s.sel;
        p.row = 0;
        thumbs.cancel(pictures);
        build(p);
      } else for (const auto& list : p.shelves)
        if (list.kind == Shelf::LIST) { playAll(std::vector<Item>(list.items), s.sel == 1); break; }
      return;
    }
    const Item item = s.items[size_t(s.sel)];
    if (item.kind != Item::TRACK) openDetail(item);
    else if (queue.current() && queue.current()->id == item.id && sounding()) { nowPlaying = true; npShown = 0; control = PLAY; }
    else playList(std::vector<Item>(s.items), s.sel);
  }

  // ---------------------------------------------------------------- fondo
  void background() {
    const float dim = 0.5f + 0.25f * npShown, t = float(now % 86400000) / 1000;
    const float arriving = std::min(1.f, float(now - backSince) / 1000);
    constexpr int COLS = 16, ROWS = 9;
    static gfx::Vtx grid[ROWS + 1][COLS + 1];
    for (int r = 0; r <= ROWS; ++r)
      for (int c = 0; c <= COLS; ++c) {
        const float u = float(c) / COLS, v = float(r) / ROWS;
        auto& p = grid[r][c];
        // Un poco más grande que la pantalla, para llenar también los márgenes de un televisor SD.
        p.x = (u * 1.16f - 0.08f) * W;
        p.y = (v * 1.16f - 0.08f) * H;
        art::warp(u, v, t, 1, 1.2f, p.u, p.v);
        const float edge = std::min(1.f, 2 * ((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f)));
        p.r = p.g = p.b = dim * (1 - 0.35f * edge);
      }
    static gfx::Vtx mesh[ROWS * COLS * 6];
    for (int layer = arriving < 1 ? 0 : 1; layer < 2; ++layer) {
      int n = 0;
      for (int r = 0; r < ROWS; ++r)
        for (int c = 0; c < COLS; ++c)
          for (const gfx::Vtx* p : {&grid[r][c], &grid[r][c + 1], &grid[r + 1][c + 1], &grid[r][c], &grid[r + 1][c + 1], &grid[r + 1][c]}) {
            mesh[n] = *p;
            mesh[n++].a = layer ? arriving : 1;
          }
      // Tamaño enorme y radio 0: la máscara de esquinas redondeadas no recorta nada.
      const float params[4] = {4096, 4096, 0, 1};
      gfx::push(g, gfx::IMAGE, back[layer ? backNow : backNow ^ 1].set, params, mesh, n);
    }
  }

  // ---------------------------------------------------------------- piezas
  void art(const Item& item, float x, float y, float size, float radius) {
    if (const gfx::Tex* t = thumbs.get(pictures, item, frame)) { gfx::image(g, *t, x, y, size, size, radius); return; }
    gfx::rect(g, x, y, size, size, glass(0.1f), radius);
    icon(g, item.kind == Item::ARTIST ? USER : MUSIC, x + size / 2, y + size / 2, FAINT, size > 80 ? F_ICON_BIG : F_ICON);
  }
  // El acento para textos e iconos: si la portada es oscura, se aclara hasta que se lea sobre una fila resaltada.
  Color ink() const {
    const float l = 0.299f * accent.r + 0.587f * accent.g + 0.114f * accent.b, t = std::max(0.f, 0.72f - l) / std::max(0.01f, 1 - l);
    return {accent.r + (1 - accent.r) * t, accent.g + (1 - accent.g) * t, accent.b + (1 - accent.b) * t, 1};
  }
  static std::string byline(const Item& i) { return i.local && i.kind == Item::TRACK && i.artist.empty() ? "Artista desconocido" : i.artist; }
  bool isCurrent(const Item& i) const { return i.kind == Item::TRACK && queue.current() && queue.current()->id == i.id; }
  void songRow(const Item& item, float x, float y, float w, bool on, bool details_) {
    const bool current = isCurrent(item);
    if (on || current) gfx::rect(g, x, y + 2, w, rowH - 4, glass(on ? 0.2f : 0.08f), 8);
    const float cy = y + rowH / 2, tx = x + 8 + COVER_SMALL + 12;
    art(item, x + 8, cy - COVER_SMALL / 2, COVER_SMALL, item.kind == Item::ARTIST ? COVER_SMALL / 2 : 5);
    if (current) {
      gfx::rect(g, x + 8, cy - COVER_SMALL / 2, COVER_SMALL, COVER_SMALL, shade(0.55f), 5);
      playGlyph(g, x + 8 + COVER_SMALL / 2, cy, 8, TEXT, sounding());
    }
    float right = x + w - 14;
    if (details_) {
      if (item.seconds > 0) label(g, F_SMALL, clockText(item.seconds), right, cy, 80 * big, DIM, 2);
      right -= 64 * big;
      if (!narrow) { label(g, F_SMALL, item.local ? item.album : countText(item), right - 190, cy, 180, DIM); right -= 210; }
    }
    const float text = (lineH(g, F_SEMI) + lineH(g, F_SMALL)) / 2;
    label(g, F_SEMI, item.title, tx, cy - text + lineH(g, F_SEMI) / 2, right - tx, current ? ink() : TEXT);
    const std::string second = item.kind == Item::TRACK ? (details_ ? byline(item) : join(byline(item), countText(item)))
                             : item.kind == Item::ARTIST ? join("Artista", countText(item)) : join("Lista", item.artist);
    label(g, F_SMALL, second, tx, cy + text - lineH(g, F_SMALL) / 2, right - tx, DIM);
  }
  void card(const Item& item, float x, float y, bool on) {
    const bool round = item.kind == Item::ARTIST;
    if (on) gfx::rect(g, x - 7, y - 7, cardS + 14, cardHeight() + 3, glass(0.2f), 12);
    art(item, x, y, cardS, round ? cardS / 2 : 8);
    if (on && !round) {
      const float cx = x + cardS - 28, cy = y + cardS - 28;
      circle(g, cx, cy, 20, shade(0.65f));
      playGlyph(g, cx, cy, 8, TEXT, isCurrent(item) && sounding());
    }
    float ty = y + cardS + 8;
    const std::vector<std::string> lines = gfx::wrap(g, F_SEMI, item.title, cardS, 2);
    for (const auto& l : lines) { gfx::text(g, F_SEMI, l, x, ty, isCurrent(item) ? ink() : TEXT); ty += lineH(g, F_SEMI); }
    const std::string second = round ? countText(item) : item.kind == Item::PLAYLIST ? join(item.artist, countText(item)) : byline(item);
    gfx::text(g, F_SMALL, gfx::ellipsize(g, F_SMALL, second, cardS), x, ty + 2, DIM);
  }
  float cardHeight() { return cardS + 2 * lineH(g, F_SEMI) + lineH(g, F_SMALL) + 18; }
  float titleHeight(const Shelf& s) { return s.title.empty() ? 0 : (s.eyebrow.empty() ? 0 : lineH(g, F_EYEBROW) + 3) + lineH(g, F_TITLE) + 12; }
  float shelfHeight(const Shelf& s) {
    switch (s.kind) {
      case Shelf::CHIPS: return chipH;
      case Shelf::GRID: return titleHeight(s) + float(std::min(4, s.count())) * rowH;
      case Shelf::LIST: return titleHeight(s) + float(s.count()) * rowH;
      case Shelf::TOP: return titleHeight(s) + 4 * rowH;
      default: return titleHeight(s) + cardHeight();
    }
  }
  float headerHeight(const Page& p) { return p.kind == Page::DETAIL ? 176 + 20 : 0; }

  // ---------------------------------------------------------------- pantalla
  void drawPage(Page& p) {
    constexpr float GAP = 24;
    const float bottom = H - BAR, view = bottom - top;
    const auto vis = p.visible();
    const int focused = active(p, vis);

    // Desplazamiento: lo elegido siempre queda completo en pantalla.
    float y = headerHeight(p), target = p.scroll;
    for (int i : vis) {
      const Shelf& s = p.shelves[size_t(i)];
      if (i == focused) {
        const bool list = s.kind == Shelf::LIST;
        const float start = i == vis.front() && !(list && s.sel) ? 0 : y + (list && s.sel ? titleHeight(s) + float(s.sel) * rowH : 0);
        const float end = list ? y + titleHeight(s) + float(s.sel + 1) * rowH : y + shelfHeight(s);
        if (end + 14 - view > target) target = end + 14 - view;
        if (start < target) target = start;
      }
      y += shelfHeight(s) + GAP;
    }
    glide(p.scroll, std::max(0.f, target), dt);

    g.clip[0] = side; g.clip[1] = top; g.clip[2] = W + W * 0.08f; g.clip[3] = bottom;
    y = top - p.scroll;
    if (p.kind == Page::DETAIL) { drawHeader(p, y); y += headerHeight(p); }
    for (int i : vis) {
      Shelf& s = p.shelves[size_t(i)];
      const float h = shelfHeight(s);
      if (y + h > top && y < bottom) drawShelf(p, s, y, i == focused && focus == CONTENT);
      y += h + GAP;
    }
    const bool own = p.kind == Page::LIBRARY && p.chip == 1;
    if (p.loading()) {
      const float cy = std::min(std::max(y + 40, top + 60), bottom - 40);
      spinner(g, x0 + contentW / 2, cy, 20, now, accent);
      if (own) label(g, F_BODY, "Leyendo tu música: " + std::to_string(local::progress), x0 + contentW / 2, cy + 48, contentW, DIM, 1);
    } else if (own && p.empty()) {
      const float cy = top + view * 0.36f;
      label(g, F_TITLE, !mine->folder ? "No se pudo abrir la carpeta musica" : mine->skipped ? "No hay archivos compatibles" : "Tu carpeta musica está vacía",
            x0 + contentW / 2, cy, contentW, TEXT, 1);
      const char* lines[] = {mine->folder ? "Copia canciones o carpetas en musica, junto a default.xex" : "Créala junto a default.xex y copia ahí tu música",
                             "Formatos: MP3, M4A (AAC) y FLAC", "Para actualizar, elige otra vez Biblioteca en la barra lateral"};
      for (int i = 0; i < 3; ++i)
        label(g, F_BODY, lines[i], x0 + contentW / 2, cy + lineH(g, F_TITLE) + float(i) * (lineH(g, F_BODY) + 6), contentW, DIM, 1);
    } else if (p.empty()) {
      const bool failed = p.failure != yt::Failure::NONE;
      const char* text = failed ? failureText(p.failure) : p.kind == Page::SEARCH ? "No hay resultados para esa búsqueda"
          : p.kind == Page::LIBRARY ? "Aquí verás lo que escuches y tus me gusta" : "No hay canciones disponibles";
      const float cy = std::max(y + 60, top + view * 0.4f);
      label(g, F_TITLE, text, x0 + contentW / 2, cy, contentW, TEXT, 1);
      label(g, F_BODY, failed ? "Pulsa A para intentarlo de nuevo" : p.kind == Page::LIBRARY ? "Pulsa BACK mientras suena una canción para guardarla" : "",
            x0 + contentW / 2, cy + lineH(g, F_TITLE), contentW, DIM, 1);
    }
    g.clip[0] = g.clip[1] = -1e9f;
    g.clip[2] = g.clip[3] = 1e9f;
  }
  void drawHeader(const Page& p, float y) {
    const bool artist = p.item.kind == Item::ARTIST;
    constexpr float S = 160;
    gfx::shadow(g, x0, y + 8, S, S, artist ? S / 2 : 10, 18, 0.4f);
    art(p.item, x0, y + 4, S, artist ? S / 2 : 10);
    const float tx = x0 + S + 26, w = contentW - S - 26;
    const float block = lineH(g, F_EYEBROW) + lineH(g, F_HERO) + lineH(g, F_BODY) + 8;
    float ty = y + 4 + (S - block) / 2;
    gfx::text(g, F_EYEBROW, p.item.local ? "TU MÚSICA" : artist ? "ARTISTA" : "LISTA", tx, ty, DIM, 0, 1);
    ty += lineH(g, F_EYEBROW) + 2;
    gfx::text(g, F_HERO, gfx::ellipsize(g, F_HERO, p.item.title, w), tx, ty, TEXT);
    ty += lineH(g, F_HERO) + 6;
    gfx::text(g, F_BODY, gfx::ellipsize(g, F_BODY, artist ? countText(p.item) : join(p.item.artist, countText(p.item)), w), tx, ty, DIM);
  }
  void drawShelf(Page& p, Shelf& s, float y, bool on) {
    const float head = titleHeight(s);
    float step = 0, span = 0;  // ancho de cada columna y de toda la sección, si se desplaza de lado
    int column = s.sel;
    if (s.kind == Shelf::GRID) {
      step = std::min(contentW, 300 * big) + 14;
      column = s.sel / 4;
      span = float((s.count() + 3) / 4) * step - 14;
    } else if (s.kind == Shelf::CARDS) {
      step = cardS + 16;
      span = float(s.count()) * step - 16;
    }
    float chipX = 0;  // los botones tienen anchos distintos
    if (s.kind == Shelf::CHIPS) {
      float x = 0;
      for (int i = 0; i < s.count(); ++i) {
        const float w = chipWidth(s, i);
        if (i == s.sel) { chipX = x; step = w; }
        x += w + 10;
      }
      span = x - 10;
    }
    const float limit = std::max(0.f, span - contentW);
    if (step > 0) {
      const float a = s.kind == Shelf::CHIPS ? chipX : float(column) * step, b = a + step - (s.kind == Shelf::CHIPS ? 0 : 14);
      float target = s.scroll;
      if (b - target > contentW) target = b - contentW;
      if (a < target) target = a;
      glide(s.scroll, std::clamp(target, 0.f, limit), dt);
    }

    if (head > 0) {
      float ty = y;
      if (!s.eyebrow.empty()) { gfx::text(g, F_EYEBROW, s.eyebrow, x0, ty, DIM); ty += lineH(g, F_EYEBROW) + 3; }
      label(g, F_TITLE, s.title, x0, ty + lineH(g, F_TITLE) / 2, s.kind == Shelf::TOP ? topWidth() : contentW - 90, TEXT);
      if (s.kind == Shelf::TOP)
        label(g, F_TITLE, "Canciones", x0 + topWidth() + 24, ty + lineH(g, F_TITLE) / 2, contentW - topWidth() - 24, TEXT);
      if (limit > 0) {
        icon(g, LEFT, x0 + contentW - 46, ty + lineH(g, F_TITLE) / 2, s.scroll > 1 ? TEXT : fade(FAINT, 0.5f));
        icon(g, RIGHT, x0 + contentW - 12, ty + lineH(g, F_TITLE) / 2, s.scroll < limit - 1 ? TEXT : fade(FAINT, 0.5f));
      }
      y += head;
    }
    const float from = x0 - s.scroll, bottom = H - BAR;
    if (s.kind == Shelf::CHIPS) {
      float x = from;
      for (int i = 0; i < s.count(); ++i) {
        const float w = chipWidth(s, i);
        const bool home = s.tabs, chosen = home ? i == p.chip : i == 0, hot = on && i == s.sel;
        const float radius = home ? 8 : chipH / 2, cy = y + chipH / 2;
        if (hot) gfx::rect(g, x - 3, y - 3, w + 6, chipH + 6, accent, radius + 3);
        gfx::rect(g, x, y, w, chipH, chosen ? TEXT : hot ? gfx::rgb(0x4a4550) : glass(0.12f), radius);
        const Color ink = chosen ? DARK : TEXT;
        if (home) label(g, F_SEMI, s.labels[size_t(i)], x + w / 2, cy, w, ink, 1);
        else {
          if (i == 0) playGlyph(g, x + 14 + 11 * big, cy, 7, ink, false);
          else icon(g, ui::SHUFFLE, x + 14 + 11 * big, cy, ink);
          label(g, F_SEMI, s.labels[size_t(i)], x + 20 + 23 * big, cy, w, ink);
        }
        x += w + 10;
      }
    } else if (s.kind == Shelf::TOP) {
      drawTopResult(s.items[0], y, on && s.sel == 0);
      const float x = x0 + topWidth() + 24;
      for (int i = 1; i < s.count(); ++i) songRow(s.items[size_t(i)], x, y + float(i - 1) * rowH, contentW - topWidth() - 24, on && s.sel == i, true);
    } else for (int i = 0; i < s.count(); ++i) {
      const Item& item = s.items[size_t(i)];
      const bool hot = on && i == s.sel;
      if (s.kind == Shelf::LIST) {
        const float ry = y + float(i) * rowH;
        if (ry + rowH > top && ry < bottom) songRow(item, x0, ry, contentW, hot, true);
      } else {
        const float x = from + float(s.kind == Shelf::GRID ? i / 4 : i) * step;
        if (x + step < side || x > W * 1.08f) continue;
        if (s.kind == Shelf::GRID) songRow(item, x, y + float(i % 4) * rowH, step - 14, hot, false);
        else card(item, x, y, hot);
      }
    }
  }
  float chipWidth(const Shelf& s, int i) {
    return gfx::textWidth(g, F_SEMI, s.labels[size_t(i)]) + (s.tabs ? 28 : 40 + 23 * big);
  }
  float topWidth() const { return std::min(360.f, contentW * 0.38f); }
  void drawTopResult(const Item& item, float y, bool on) {
    const float w = topWidth(), h = 4 * rowH, S = h - 40 - lineH(g, F_TITLE) - lineH(g, F_SMALL) - 12;
    gfx::rect(g, x0, y, w, h, glass(on ? 0.2f : 0.08f), 14);
    art(item, x0 + 20, y + 20, S, item.kind == Item::ARTIST ? S / 2 : 8);
    float ty = y + 20 + S + 8 + lineH(g, F_TITLE) / 2;
    label(g, F_TITLE, item.title, x0 + 20, ty, w - 104, isCurrent(item) ? ink() : TEXT);
    ty += (lineH(g, F_TITLE) + lineH(g, F_SMALL)) / 2 + 2;
    label(g, F_SMALL, item.kind == Item::ARTIST ? join("Artista", countText(item)) : item.artist, x0 + 20, ty, w - 104, DIM);
    const float cx = x0 + w - 46, cy = y + h - 46;
    circle(g, cx, cy, 26, {1, 1, 1, on ? 1.f : 0.5f});
    if (item.kind == Item::TRACK) playGlyph(g, cx, cy, 10, DARK, isCurrent(item) && sounding());
    else icon(g, RIGHT, cx, cy, DARK);
  }

  // ---------------------------------------------------------------- barra lateral y buscador
  void drawSide() {
    const float edge = -W * 0.08f, bottom = H - BAR;
    gfx::rect(g, edge, -100, side - edge, bottom + 100, shade(0.28f));
    const float logoX = narrow ? side / 2 : 46, logoY = 50, itemH = chipH + 10;
    // Marca propia: tres barras de ecualizador.
    const float heights[] = {14, 26, 19};
    for (int i = 0; i < 3; ++i) gfx::rect(g, logoX - 13 + float(i) * 10, logoY - heights[i] / 2, 6, heights[i], accent, 3);
    if (!narrow) label(g, F_TITLE, "M360", 76, logoY, 130, TEXT);

    auto entry = [&](int index, Icon symbol, const char* text, float y) {
      const bool hot = focus == SIDE && sideSel == index && !typing, chosen = index < 3 && root == index;
      if (hot || chosen) gfx::rect(g, 18, y, side - 32, itemH, glass(hot ? 0.24f : 0.1f), 10);
      const Color c = hot || chosen ? TEXT : DIM;
      icon(g, symbol, narrow ? side / 2 + 2 : 42, y + itemH / 2, c);
      if (!narrow) label(g, chosen ? F_SEMI : F_BODY, text, 66, y + itemH / 2, side - 80, c);
    };
    float y = 92;
    entry(0, HOUSE, "Inicio", y);
    entry(1, COMPASS, "Explorar", y += itemH + 3);
    entry(2, LIBRARY, "Biblioteca", y += itemH + 3);
    y += itemH + 16;
    gfx::rect(g, 18, y, side - 32, 1, glass(0.1f));
    y += 18;
    if (!narrow) {
      // Donde ytm-rs invita a iniciar sesión, aquí van los botones del mando.
      static constexpr Hint keys[] = {{"X", "Pausa"}, {"Y", "Cola"}, {"LB RB", "Canción"}, {"LT RT", "10 segundos"}, {"BACK", "Me gusta"}, {"START", "Reproductor"}};
      for (const auto& k : keys) {
        hints(g, 22, y + 12, side, {k});
        y += 33;
      }
    }
    entry(3, EXIT, "Salir", bottom - itemH - 12);
  }
  void drawTop() {
    const float y = 28, cy = y + chipH / 2 + 2, h = chipH + 4;
    icon(g, LEFT, x0 + 8, cy, details.empty() ? fade(FAINT, 0.6f) : TEXT);
    const float x = x0 + 34, w = std::min(contentW - 34, 440 * big);
    const bool hot = typing || focus == SEARCH_BOX;
    if (hot) gfx::rect(g, x - 3, y - 3, w + 6, h + 6, accent, h / 2 + 3);
    gfx::rect(g, x, y, w, h, hot ? gfx::rgb(0x38343c) : glass(0.1f), h / 2);
    icon(g, ui::SEARCH, x + 22, cy, DIM);
    const float room = w - 60;
    const bool results = details.empty() && root == Page::SEARCH;
    std::string shown = typing ? keyboard.text + "|" : results ? roots[Page::SEARCH].query : "";
    if (shown.empty() || (typing && keyboard.text.empty())) {
      label(g, F_BODY, "Busca canciones, artistas o listas", x + 42, cy, room, DIM);
      return;
    }
    // Al escribir se ve siempre el final.
    while (typing && shown.size() > 1 && gfx::textWidth(g, F_BODY, shown) > room)
      do shown.erase(shown.begin()); while (!shown.empty() && Keyboard::tail(shown.front()));
    label(g, F_BODY, shown, x + 42, cy, room, TEXT);
  }
  void drawKeyboard() {
    const float gap = 9, keyW = std::min(78.f, (contentW - 9 * gap) / 10), keyH = 66, y0 = top + 36;
    const float left = x0 + (contentW - 10 * keyW - 9 * gap) / 2;
    for (size_t r = 0; r < keyboard.rows.size(); ++r)
      for (size_t c = 0; c < keyboard.rows[r].size(); ++c) {
        const float x = left + float(c) * (keyW + gap), y = y0 + float(r) * (keyH + gap);
        const bool on = int(r) == keyboard.row && int(c) == keyboard.col;
        gfx::rect(g, x, y, keyW, keyH, on ? TEXT : glass(0.1f), 10);
        label(g, F_TITLE, keyboard.rows[r][c], x + keyW / 2, y + keyH / 2, keyW, on ? DARK : TEXT, 1);
      }
    hints(g, left, y0 + 4 * (keyH + gap) + 32, x0 + contentW, {{"START", "Buscar"}, {"A", "Escribir"}, {"X", "Borrar"}, {"Y", "Espacio"}, {"B", "Cerrar"}});
  }

  // ---------------------------------------------------------------- barra del reproductor
  void drawBar() {
    const float y = H - BAR, cy = y + BAR / 2 + 1, edge = -W * 0.08f;
    gfx::rect(g, edge, y, W - 2 * edge, BAR + 100, shade(0.82f));
    const Item* song = queue.current();
    if (!song) {
      hints(g, 28, cy, W - 20, {{"A", "Abrir"}, {"B", "Volver"}, {"X", "Pausa"}, {"Y", "Cola"}, {"LB RB", "Canción"}, {"START", "Reproductor"}, {"BACK", "Me gusta"}});
      return;
    }
    const double at = position(), total = song->seconds;
    gfx::rect(g, edge, y, W - 2 * edge, 3, glass(0.12f));
    if (total > 0) gfx::rect(g, edge, y, -edge + W * float(std::clamp(at / total, 0.0, 1.0)), 3, accent);

    const float S = 48, middle = narrow ? W * 0.53f : W / 2;
    art(*song, 28, cy - S / 2, S, 6);
    const float tx = 28 + S + 14, text = (lineH(g, F_SEMI) + lineH(g, F_SMALL)) / 2, room = middle - 152 - tx - 44;
    const float titleW = label(g, F_SEMI, song->title, tx, cy - text + lineH(g, F_SEMI) / 2, room, TEXT);
    const float artistW = label(g, F_SMALL, byline(*song), tx, cy + text - lineH(g, F_SMALL) / 2, room, DIM);

    const float right = W - 32, xs[CONTROLS] = {tx + std::max(titleW, artistW) + 30, middle - 102, middle - 54, middle, middle + 54, middle + 102, right - 34};
    if (nowPlaying && !drawer) {
      if (control == PLAY) circle(g, xs[PLAY], cy, 28, accent);
      else circle(g, xs[control], cy, 21, glass(0.28f));
    }
    icon(g, HEART, xs[LIKE], cy, store.likes(song->id) ? ink() : DIM);
    icon(g, ui::SHUFFLE, xs[SHUFFLE], cy, queue.shuffled ? ink() : DIM);
    icon(g, ui::PREVIOUS, xs[PREVIOUS], cy, TEXT);
    circle(g, xs[PLAY], cy, 23, {1, 1, 1, 1});
    if (busy() && !player.isPaused()) spinner(g, xs[PLAY], cy, 11, now, DARK);
    else playGlyph(g, xs[PLAY], cy, 9, DARK, sounding());
    icon(g, ui::NEXT, xs[NEXT], cy, TEXT);
    icon(g, queue.repeat == Queue::ONE ? REPEAT_ONE : ui::REPEAT, xs[REPEAT], cy, queue.repeat == Queue::OFF ? DIM : ink());

    icon(g, ui::QUEUE, xs[QUEUE], cy, drawer ? ink() : TEXT);
    icon(g, nowPlaying ? DOWN : UP, right, cy, TEXT);
    float x = xs[QUEUE] - 30;
    if (!narrow) {
      icon(g, MIC, x - 6, cy, lyric.empty() ? fade(FAINT, 0.6f) : TEXT);
      x -= 34;
      constexpr float BARW = 64;
      gfx::rect(g, x - BARW, cy - 1.5f, BARW, 3, glass(0.2f), 1.5f);
      gfx::rect(g, x - BARW, cy - 1.5f, BARW * store.volume, 3, TEXT, 1.5f);
      icon(g, store.volume > 0 ? VOLUME : MUTED, x - BARW - 18, cy, DIM);
      x -= BARW + 40;
    }
    label(g, F_SMALL, total > 0 ? clockText(at) + " / " + clockText(total) : clockText(at), x, cy, std::max(0.f, x - xs[REPEAT] - 26), DIM, 2);
  }

  void drawQueue() {
    const float w = std::min(W - 60, 400 * big), x = W - w, y = 0, bottom = H - BAR, edge = W * 0.08f;
    gfx::rect(g, -edge, -100, W + 2 * edge, bottom + 100, shade(0.35f));
    gfx::rect(g, x, -100, w + edge, bottom + 100, fade(MENU, 0.97f), 14);
    label(g, F_TITLE, "A continuación", x + 22, y + 46, w - 120, TEXT);
    label(g, F_SMALL, std::to_string(queue.index + 1) + " de " + std::to_string(queue.items.size()), x + w - 24, y + 46, 110 * big, DIM, 2);
    const float listTop = 80, hintH = lineH(g, F_SMALL) + 28, listBottom = bottom - hintH, view = listBottom - listTop;
    const float a = float(queueSel) * rowH;
    float target = queueScroll;
    if (a + rowH - target > view) target = a + rowH - view;
    if (a < target) target = a;
    glide(queueScroll, std::max(0.f, target), dt);
    g.clip[0] = x; g.clip[1] = listTop; g.clip[2] = W + edge; g.clip[3] = listBottom;
    for (int i = 0; i < int(queue.items.size()); ++i) {
      const float ry = listTop + float(i) * rowH - queueScroll;
      if (ry + rowH > listTop && ry < listBottom) songRow(queue.items[size_t(i)], x + 12, ry, w - 36, i == queueSel, false);
    }
    g.clip[0] = g.clip[1] = -1e9f;
    g.clip[2] = g.clip[3] = 1e9f;
    hints(g, x + 22, bottom - hintH / 2, W, {{"A", "Reproducir"}, {"B", "Cerrar"}});
  }

  // ---------------------------------------------------------------- reproductor a pantalla completa
  float lyricX() const { return W * (narrow ? 0.47f : 0.46f); }
  float lyricW() const { return W - lyricX() - 48; }
  void layoutLyrics() {
    lyric.clear();
    float y = 0;
    for (const auto& line : lyricLines) {
      Verse v{line.at, gfx::wrap(g, F_LYRIC, line.text.empty() ? "• • •" : line.text, lyricW(), 4), y, 0};
      v.h = float(v.rows.size()) * lineH(g, F_LYRIC);
      y += v.h + 22;
      lyric.push_back(std::move(v));
    }
  }
  void drawNowPlaying() {
    const Item* song = queue.current();
    if (!song) { nowPlaying = false; return; }
    const float bottom = H - BAR, slide = 36 * (1 - npShown), edge = W * 0.08f;
    gfx::vgrad(g, -edge, bottom - 160, W + 2 * edge, 160, shade(0), shade(0.35f));
    const bool words = !lyric.empty();
    const float textH = lineH(g, F_TITLE) + lineH(g, F_BODY) + 22;
    const float S = std::min({words ? lyricX() - 112 : W * 0.4f, bottom - 92 - textH, 430.f});
    const float x = words ? (lyricX() - S) / 2 : (W - S) / 2, y = 56 + std::max(0.f, (bottom - 76 - S - textH) / 2) + slide;
    if (coverReady) {
      gfx::shadow(g, x, y + 10, S, S, 12, 30, 0.45f);
      gfx::image(g, cover, x, y, S, S, 12);
    } else art(*song, x, y, S, 12);
    const float tx = words ? x : W / 2, tw = words ? S : W - 160;
    label(g, F_TITLE, song->title, tx, y + S + 18 + lineH(g, F_TITLE) / 2, tw, TEXT, words ? 0 : 1);
    label(g, F_BODY, byline(*song), tx, y + S + 22 + lineH(g, F_TITLE) + lineH(g, F_BODY) / 2, tw, DIM, words ? 0 : 1);

    icon(g, DOWN, 40, 40, TEXT);
    hints(g, 62, 40, words ? lyricX() - 10 : W - 30, {{"B", "Volver"}, {"ARRIBA/ABAJO", "Volumen"}});
    if (lyricsPending) label(g, F_SMALL, "Buscando la letra...", W - 48, 40, 300, DIM, 2);
    if (!words) return;

    // La línea que suena queda a un 40 % de la altura. Sin tiempos, la letra avanza con la canción.
    const double at = position();
    const int line = lyrics::current(lyricLines, at);
    const bool synced = lyric[0].at >= 0;
    const float all = lyric.back().y + lyric.back().h, regionTop = 70, region = bottom - 20 - regionTop;
    float target = 0;
    if (line >= 0) target = lyric[size_t(line)].y + lyric[size_t(line)].h / 2;
    else if (!synced && song->seconds > 0) target = all * float(std::clamp(at / song->seconds, 0.0, 1.0));
    lyricScroll += (target - lyricScroll) * std::min(1.f, dt * 6);
    const float base = regionTop + region * 0.4f - lyricScroll;
    for (int i = 0; i < int(lyric.size()); ++i) {
      const Verse& v = lyric[size_t(i)];
      float ry = base + v.y + slide;
      if (ry + v.h < regionTop || ry > regionTop + region) continue;
      // Se desvanece hacia los bordes.
      const float gap = std::min(ry - regionTop, regionTop + region - (ry + v.h));
      const float alpha = (i == line ? 1.f : synced ? 0.36f : 0.8f) * std::clamp((gap + 30) / 80, 0.f, 1.f);
      for (const auto& r : v.rows) { gfx::text(g, F_LYRIC, r, lyricX(), ry, fade(TEXT, alpha)); ry += lineH(g, F_LYRIC); }
    }
  }

  // ---------------------------------------------------------------- inicio y avisos
  void drawSplash() {
    // Dura hasta la primera respuesta, buena o mala, o hasta que se pulsa un botón. Después se desvanece.
    constexpr uint64_t FADE_IN = 400, FADE_OUT = 250;
    if (bootEnd && now - bootEnd >= FADE_OUT) return;
    const float out = bootEnd ? 1 - float(now - bootEnd) / FADE_OUT : 1;
    const float alpha = out * std::min(1.f, float(now - bootStart) / FADE_IN);
    gfx::rect(g, -W * 0.08f, -100, W * 1.16f, H + 200, fade(BG, out));
    for (int i = 0; i < 5; ++i) {
      const float h = 26 + 22 * std::sin(float(now % 100000) / 260 + float(i) * 0.9f);
      gfx::rect(g, W / 2 - 46 + float(i) * 20, H / 2 - 70 - h / 2, 12, h, fade(accent, alpha), 6);
    }
    gfx::text(g, F_HERO, "M360", W / 2, H / 2 - 20, fade(TEXT, alpha), 1);
    spinner(g, W / 2, H / 2 + 84, 20, now, accent, alpha);
  }
  void drawToast() {
    if (now >= toastUntil) return;
    const std::string text = gfx::ellipsize(g, F_SEMI, toast, W - 120);
    const float w = gfx::textWidth(g, F_SEMI, text) + 40, h = lineH(g, F_SEMI) + 20, y = H - BAR - h - 18;
    gfx::rect(g, (W - w) / 2, y, w, h, MENU, h / 2);
    label(g, F_SEMI, text, W / 2, y + h / 2, w, TEXT, 1);
  }
};

static int run() {
#ifdef __XSDK__
  install_player_fault_handler();
  SDL_SetHint("SDL_AUDIO_XSDK_HARDWARE_THREAD", "1");
  const std::string assets;
  const bool sdl = SDL_Init(SDL_INIT_GAMEPAD | SDL_INIT_EVENTS | SDL_INIT_AUDIO);
#else
  std::string assets = std::getenv("XT_ASSETS") ? std::getenv("XT_ASSETS") : "assets/";
  if (!assets.empty() && assets.back() != '/') assets += '/';
  const bool sdl = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO);
#endif
  startup::configure(assets);
  startup::language = i18n::Lang::ES;
  if (!sdl) return startup::fail(K::StartupSDL, SDL_GetError());
  const auto missing = startup::missingFonts(assets);
  if (!missing.empty()) return startup::fail(K::StartupFonts, missing, K::StartupCopy);
  yt::placeThread("presentation", 0, 2);

  static gfx::Gfx g{};
  gfx::emergencyGraphics = &g;
  startup::releaseGraphics = gfx::closeForEmergency;
  gfx::failureScreen = [](const char* reason) { startup::fail(K::StartupVideo, reason); };
#ifndef __XSDK__
  // Prueba en el PC: XT_KEYS pulsa un botón cada XT_KEYS_MS, en el orden de Input (UDLRABXYQ[]S<>).
  // Además, '!' captura la pantalla en XT_SHOT-N.ppm y '.' espera. Al terminar, sale.
  auto number = [](const char* name, uint64_t value) { return std::getenv(name) ? std::strtoull(std::getenv(name), nullptr, 10) : value; };
  const char* keys = std::getenv("XT_KEYS");
  const char* shot = std::getenv("XT_SHOT");
  const uint64_t keyMs = number("XT_KEYS_MS", 2000);
  uint64_t nextKey = SDL_GetTicks() + number("XT_KEYS_START", 6000);
  int shots = 0;
  g.readback = shot != nullptr;
#endif
  if (!gfx::init(g, 1280, 720, "M360")) return startup::fail(K::StartupVideo, SDL_GetError());
  const auto layout = display::layout(g.extent.width, g.extent.height, false, gfx::outputAspect());
  g.scale = layout.scale; g.scaleX = layout.scaleX; g.insetX = layout.insetX; g.insetY = layout.insetY;
  boot_network();
  // En memoria dinámica: se destruye antes de SDL_Quit.
  auto app = std::make_unique<App>(g, assets);
  if (!app->init(layout, assets)) return startup::fail(K::StartupSDL, SDL_GetError());

  SDL_Gamepad* pad = nullptr;
  Input& in = app->in;
  while (!app->quit) {
    const uint64_t now = SDL_GetTicks();
    boot_session_heartbeat();
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) app->quit = true;
      if (e.type == SDL_EVENT_GAMEPAD_ADDED && !pad) pad = SDL_OpenGamepad(e.gdevice.which);
      if (e.type == SDL_EVENT_GAMEPAD_REMOVED && pad && e.gdevice.which == SDL_GetGamepadID(pad)) {
        SDL_CloseGamepad(pad);
        pad = nullptr;
        for (int b = 0; b < Input::N; ++b) in.setPad(b, false, now);
      }
#ifndef __XSDK__
      if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) {
        static constexpr SDL_Keycode map[Input::N] = {SDLK_UP, SDLK_DOWN, SDLK_LEFT, SDLK_RIGHT, SDLK_RETURN, SDLK_ESCAPE, SDLK_X, SDLK_Y,
                                                     SDLK_F10, SDLK_PAGEUP, SDLK_PAGEDOWN, SDLK_F2, SDLK_COMMA, SDLK_PERIOD};
        for (int b = 0; b < Input::N; ++b) if (e.key.key == map[b]) in.set(b, e.type == SDL_EVENT_KEY_DOWN, now);
      }
#endif
    }
    if (pad) {
      static constexpr struct { int input; SDL_GamepadButton button; } map[] = {
          {Input::A, SDL_GAMEPAD_BUTTON_SOUTH}, {Input::B, SDL_GAMEPAD_BUTTON_EAST}, {Input::X, SDL_GAMEPAD_BUTTON_WEST},
          {Input::Y, SDL_GAMEPAD_BUTTON_NORTH}, {Input::BACK, SDL_GAMEPAD_BUTTON_BACK}, {Input::LB, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
          {Input::RB, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER}, {Input::START, SDL_GAMEPAD_BUTTON_START}};
      for (const auto& m : map) in.setPad(m.input, SDL_GetGamepadButton(pad, m.button), now);
      const int lx = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), ly = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
      in.setPad(Input::UP, SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP) || ly < -20000, now);
      in.setPad(Input::DOWN, SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || ly > 20000, now);
      in.setPad(Input::LEFT, SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || lx < -20000, now);
      in.setPad(Input::RIGHT, SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || lx > 20000, now);
      in.setPad(Input::LT, SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 12000, now);
      in.setPad(Input::RT, SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 12000, now);
    }
    in.repeat(now);
    std::string capture;
#ifndef __XSDK__
    if (keys && now >= nextKey) {
      nextKey = now + keyMs;
      LOG("tecla %c: %s", *keys ? *keys : '$', app->status().c_str());
      const char order[] = "UDLRABXYQ[]S<>";
      if (!*keys) app->quit = true;
      else if (*keys == '!') { if (shot) capture = std::string(shot) + "-" + std::to_string(++shots) + ".ppm"; }
      else if (const char* at = std::strchr(order, *keys)) in.fired[at - order] = true;
      if (*keys) ++keys;
    }
#endif
    app->update(now);
    gfx::begin(g);
    app->draw();
    gfx::end(g, capture.empty() ? nullptr : capture.c_str());
  }
  app->close();
  gfx::quiesce(g, "exit");
  app.reset();
  return 0;
}

int main(int, char**) {
#ifdef __XSDK__
  boot_open("", "app");
  xsdk_on_terminate(boot_session_terminated);
#else
  boot_open(std::getenv("XT_ASSETS") ? std::getenv("XT_ASSETS") : "assets/", "app");
#endif
  boot_session_version(2, "0.2.0");
  boot_environment();
  try {
    const int result = run();
    if (result == 0) boot_session_clean();
    boot_close();
    SDL_Quit();
    return result;
  } catch (const std::exception& error) {
    return startup::fail(K::StartupVideo, error.what());
  }
}
