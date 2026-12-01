// Música propia: la carpeta "musica", junto al XEX (USB o disco duro), con canciones sueltas o en carpetas.
// Lee las etiquetas con FFmpeg y guarda un índice para abrir solo los archivos nuevos o modificados.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <dirent.h>
#include <sys/stat.h>
#include <atomic>
#include <map>
#include <memory>
#include "files.hpp"
#include "music.hpp"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

namespace local {
using music::Item;
using std::string;

inline constexpr const char* FOLDER = "musica";
inline constexpr const char* ART = "local:";  // prefijo de las portadas que se leen del disco
constexpr size_t MAX_SONGS = 2000, MAX_PICTURE = 8 * 1024 * 1024, MAX_INDEX = 4 * 1024 * 1024;
constexpr size_t MAX_PATH_BYTES = 240;  // xsdk admite 260 con la unidad
constexpr int MAX_DEPTH = 8, MAX_ENTRIES = 20000;
inline string root;                       // carpeta del XEX: vacía en la consola
inline std::atomic<int> progress{0};      // archivos leídos en la búsqueda actual

// Las rutas también llegan de archivos guardados: nunca deben salir de la carpeta de música.
inline bool validPath(const string& path) {
  if (!path.starts_with(string(FOLDER) + "/") || path.size() > MAX_PATH_BYTES) return false;
  for (unsigned char c : path) if (c < 32 || c == 127 || c == '\\' || c == ':') return false;
  for (size_t from = 0; from <= path.size();) {
    const size_t end = std::min(path.find('/', from), path.size());
    const string part = path.substr(from, end - from);
    if (part.empty() || part == "." || part == "..") return false;
    from = end + 1;
  }
  return true;
}
inline bool validArt(const string& url) { return url.starts_with(ART) && validPath(url.substr(std::strlen(ART))); }

// ---------------------------------------------------------------- textos
inline bool isUtf8(const string& s) {
  for (size_t i = 0; i < s.size();) {
    const auto c = static_cast<unsigned char>(s[i]);
    const size_t n = c < 0x80 ? 1 : c >= 0xc2 && c < 0xe0 ? 2 : c >= 0xe0 && c < 0xf0 ? 3 : c >= 0xf0 && c < 0xf5 ? 4 : 0;
    if (!n || i + n > s.size()) return false;
    for (size_t k = 1; k < n; ++k) if ((static_cast<unsigned char>(s[i + k]) & 0xc0) != 0x80) return false;
    i += n;
  }
  return true;
}
// Las etiquetas antiguas y algunos nombres de archivo llegan en Latin-1.
inline string clean(const string& raw) {
  string s;
  if (isUtf8(raw)) s = raw;
  else for (char ch : raw) {
    const auto c = static_cast<unsigned char>(ch);
    if (c < 0x80) s += ch;
    else { s += char(0xc0 | c >> 6); s += char(0x80 | (c & 0x3f)); }
  }
  for (char& c : s) if (static_cast<unsigned char>(c) < 32 || c == 127) c = ' ';
  if (s.size() > 200) {
    size_t end = 200;
    while (end && (static_cast<unsigned char>(s[end]) & 0xc0) == 0x80) --end;
    s.resize(end);
  }
  const auto first = s.find_first_not_of(' ');
  return first == string::npos ? "" : s.substr(first, s.find_last_not_of(' ') - first + 1);
}
// Para ordenar y agrupar: sin mayúsculas ni tildes.
inline string fold(const string& s) {
  static constexpr char plain[] = "aaaaaaaceeeeiiiidnooooo*ouuuuypsaaaaaaaceeeeiiiidnooooo/ouuuuypy";  // U+00C0 a U+00FF
  string out;
  for (size_t i = 0; i < s.size(); ++i) {
    const auto c = static_cast<unsigned char>(s[i]);
    const auto next = i + 1 < s.size() ? static_cast<unsigned char>(s[i + 1]) : 0;
    if (c == 0xc3 && next >= 0x80 && next < 0xc0) { out += plain[next - 0x80]; ++i; }
    else out += char(c < 0x80 ? std::tolower(c) : c);
  }
  return out;
}
// Orden natural: "2" va antes que "10".
inline bool before(const string& a, const string& b) {
  auto digit = [](char c) { return c >= '0' && c <= '9'; };
  size_t i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    if (digit(a[i]) && digit(b[j])) {
      while (i < a.size() && a[i] == '0') ++i;
      while (j < b.size() && b[j] == '0') ++j;
      size_t m = i, n = j;
      while (m < a.size() && digit(a[m])) ++m;
      while (n < b.size() && digit(b[n])) ++n;
      if (m - i != n - j) return m - i < n - j;
      if (const int c = a.compare(i, m - i, b, j, n - j)) return c < 0;
      i = m;
      j = n;
    } else {
      if (a[i] != b[j]) return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[j]);
      ++i;
      ++j;
    }
  }
  return a.size() - i < b.size() - j;
}
inline string folderOf(const string& path) { return path.substr(0, path.rfind('/')); }
inline string nameOf(const string& path) { return path.substr(path.rfind('/') + 1); }
inline string extension(const string& name) {
  const auto dot = name.rfind('.');
  return dot == string::npos ? "" : fold(name.substr(dot + 1));
}
// Identificador estable de una ruta: solo letras y números, como los de Audius.
inline string makeId(char kind, const string& text) {
  uint64_t h = 1469598103934665603ULL;
  for (unsigned char c : text) h = (h ^ c) * 1099511628211ULL;
  char b[24];
  std::snprintf(b, sizeof b, "%c%016llx", kind, static_cast<unsigned long long>(h));
  return b;
}
// Sin etiquetas, el nombre del archivo: "Artista - Título", "01 - Título" o "01. Título".
inline void fromName(const string& path, string& title, string& artist) {
  const string file = nameOf(path);
  string name = clean(file.substr(0, file.rfind('.')));
  const auto digits = name.find_first_not_of("0123456789");
  if (digits != string::npos && digits > 0 && digits <= 3) {
    const auto rest = name.find_first_not_of(" .-_", digits);
    const string gap = rest == string::npos ? "" : name.substr(digits, rest - digits);
    if (gap.find_first_of(".-_") != string::npos) name.erase(0, rest);
  }
  const auto dash = name.find(" - ");
  if (title.empty()) {
    title = name;
    if (dash != string::npos && dash > 0 && dash + 3 < name.size()) {
      title = clean(name.substr(dash + 3));
      if (artist.empty()) artist = clean(name.substr(0, dash));
    }
  }
  if (title.empty()) title = "Sin título";
}

// ---------------------------------------------------------------- archivos de audio
struct DiskFile {
  FILE* f = nullptr;
  int64_t size = 0;
  explicit DiskFile(const string& path) {
    if (!validPath(path) || !(f = std::fopen((root + path).c_str(), "rb"))) return;
    // off_t es de 32 bits en la consola: un archivo de 2 GB o más no se abre.
    size = std::fseek(f, 0, SEEK_END) == 0 ? int64_t(std::ftell(f)) : -1;
    if (size <= 0 || size > INT32_MAX || std::fseek(f, 0, SEEK_SET) != 0) { std::fclose(f); f = nullptr; }
  }
  ~DiskFile() { if (f) std::fclose(f); }
  DiskFile(const DiskFile&) = delete;
  static int pull(void* p, uint8_t* dst, int count) {
    FILE* f = static_cast<DiskFile*>(p)->f;
    const size_t n = count > 0 ? std::fread(dst, 1, size_t(count), f) : 0;
    return n ? int(n) : std::ferror(f) ? AVERROR(EIO) : AVERROR_EOF;
  }
  static int64_t seek(void* p, int64_t offset, int whence) {
    auto& d = *static_cast<DiskFile*>(p);
    whence &= ~AVSEEK_FORCE;
    if (whence == AVSEEK_SIZE) return d.size;
    const int64_t from = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? int64_t(std::ftell(d.f)) : whence == SEEK_END ? d.size : -1;
    if (from < 0 || offset < -from || offset > d.size - from) return AVERROR(EINVAL);
    return std::fseek(d.f, long(from + offset), SEEK_SET) ? AVERROR(EIO) : from + offset;
  }
};
struct Media {
  DiskFile file;
  AVFormatContext* fmt = nullptr;
  AVIOContext* io = nullptr;
  explicit Media(const string& path) : file(path) {
    if (!file.f || !(fmt = avformat_alloc_context())) return;
    auto* buffer = static_cast<uint8_t*>(av_malloc(32768));
    io = buffer ? avio_alloc_context(buffer, 32768, 0, &file, DiskFile::pull, nullptr, DiskFile::seek) : nullptr;
    if (!io) { av_free(buffer); avformat_free_context(fmt); fmt = nullptr; return; }
    fmt->pb = io;
    fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    avformat_open_input(&fmt, nullptr, nullptr, nullptr);  // si falla, deja fmt en nulo
  }
  ~Media() {
    avformat_close_input(&fmt);
    if (io) av_freep(&io->buffer);
    avio_context_free(&io);
  }
  Media(const Media&) = delete;
};

struct Song {
  Item item;
  string albumArtist;
  int order = 0;  // disco y pista
  bool picture = false;
  int64_t size = 0, modified = 0;
};
// Devuelve false si no es un MP3, AAC o FLAC que se pueda abrir.
inline bool probe(const string& path, Song& song) {
  Media m(path);
  if (!m.fmt) return false;
  AVStream* audio = nullptr;
  for (unsigned i = 0; i < m.fmt->nb_streams; ++i) {
    AVStream* st = m.fmt->streams[i];
    const auto id = st->codecpar->codec_id;
    if (st->disposition & AV_DISPOSITION_ATTACHED_PIC) song.picture |= st->attached_pic.size > 0;
    if (!audio && (id == AV_CODEC_ID_MP3 || id == AV_CODEC_ID_AAC || id == AV_CODEC_ID_FLAC)) audio = st;
    else st->discard = AVDISCARD_ALL;
  }
  if (!audio) return false;
  auto tag = [&](const char* key) {
    const AVDictionaryEntry* e = av_dict_get(m.fmt->metadata, key, nullptr, 0);
    if (!e) e = av_dict_get(audio->metadata, key, nullptr, 0);
    return e ? clean(e->value) : string();
  };
  Item& item = song.item;
  item.title = tag("title");
  item.artist = tag("artist");
  item.album = tag("album");
  song.albumArtist = tag("album_artist");
  if (item.artist.empty()) item.artist = song.albumArtist;
  const int disc = std::clamp(std::atoi(tag("disc").c_str()), 0, 99), number = std::clamp(std::atoi(tag("track").c_str()), 0, 999);
  song.order = disc * 1000 + number;
  double seconds = audio->duration > 0 ? double(audio->duration) * av_q2d(audio->time_base) : 0;
  if (seconds <= 0) {
    // Un MP3 sin cabecera Xing no dice cuánto dura: se calcula con el principio del archivo.
    m.fmt->probesize = 128 * 1024;
    m.fmt->max_analyze_duration = AV_TIME_BASE / 2;
    if (avformat_find_stream_info(m.fmt, nullptr) >= 0 && m.fmt->duration > 0) seconds = double(m.fmt->duration) / AV_TIME_BASE;
  }
  item.seconds = seconds > 0 && seconds < 360000 ? int(seconds + 0.5) : 0;
  return true;
}
// Bytes de una portada: la imagen de la carpeta o la que va dentro de la canción.
inline string picture(const string& url) {
  if (!validArt(url)) return {};
  const string path = url.substr(std::strlen(ART)), type = extension(path);
  string out;
  if (type == "jpg" || type == "jpeg" || type == "png") {
    if (files::read(root + path, MAX_PICTURE, out) != files::OK) out.clear();
    return out;
  }
  Media m(path);
  for (unsigned i = 0; m.fmt && i < m.fmt->nb_streams; ++i) {
    const AVStream* st = m.fmt->streams[i];
    if (!(st->disposition & AV_DISPOSITION_ATTACHED_PIC) || st->attached_pic.size <= 0 || size_t(st->attached_pic.size) > MAX_PICTURE) continue;
    out.assign(reinterpret_cast<const char*>(st->attached_pic.data), size_t(st->attached_pic.size));
    break;
  }
  return out;
}

// ---------------------------------------------------------------- biblioteca
struct Group { Item item; std::vector<int> songs; };
struct Library {
  std::vector<Item> songs;   // por ruta
  std::vector<int> byTitle;
  std::vector<Group> folders, albums, artists;
  int skipped = 0;           // archivos que no se pudieron usar
  bool full = false, folder = false;  // se llegó al límite; la carpeta existe
  std::vector<Item> pick(const std::vector<int>& which) const {
    std::vector<Item> out;
    for (int i : which) out.push_back(songs[size_t(i)]);
    return out;
  }
  std::vector<Item> contents(const string& id) const {
    for (const auto* list : {&folders, &albums, &artists})
      for (const auto& g : *list) if (g.item.id == id) return pick(g.songs);
    return {};
  }
};

// covers: imagen suelta (cover.jpg, folder.jpg...) de cada carpeta. Sin disco, para poder probarlo.
inline void arrange(std::vector<Song> songs, const std::map<string, string>& covers, Library& out) {
  std::sort(songs.begin(), songs.end(), [](const Song& a, const Song& b) { return before(fold(a.item.path), fold(b.item.path)); });
  // Las canciones de un álbum comparten portada: así se lee y se guarda una sola vez.
  std::map<string, string> shared;
  auto albumKey = [](const Song& s) { return folderOf(s.item.path) + "\n" + fold(s.item.album); };
  for (const auto& s : songs) if (s.picture && !s.item.album.empty()) shared.emplace(albumKey(s), ART + s.item.path);

  std::map<string, size_t> index;
  auto add = [&](std::vector<Group>& groups, char type, Item::Kind kind, const string& key, const string& title, const string& artist, int song) {
    const string id = makeId(type, key);
    const auto [at, fresh] = index.emplace(id, groups.size());
    if (fresh) {
      Group g;
      g.item.kind = kind;
      g.item.local = true;
      g.item.id = id;
      g.item.title = title;
      g.item.artist = artist;
      groups.push_back(std::move(g));
    }
    Group& g = groups[at->second];
    if (type == 'B' && fold(g.item.artist) != fold(artist)) g.item.artist = "Varios artistas";
    if (g.item.art.empty()) g.item.art = out.songs[size_t(song)].art;
    g.songs.push_back(song);
    g.item.count = int(g.songs.size());
  };
  for (const auto& s : songs) {
    Item item = s.item;
    const string folder = folderOf(item.path);
    item.local = true;
    item.id = makeId('L', item.path);
    const auto common = item.album.empty() ? shared.end() : shared.find(albumKey(s));
    const auto cover = covers.find(folder);
    item.art = common != shared.end() ? common->second : s.picture ? ART + item.path : cover != covers.end() ? ART + cover->second : "";
    item.cover = item.art;
    const int n = int(out.songs.size());
    out.songs.push_back(item);
    out.byTitle.push_back(n);
    // Una carpeta incluye también lo que hay en sus subcarpetas.
    for (string at = folder; at != FOLDER; at = folderOf(at)) {
      const string parent = folderOf(at);
      add(out.folders, 'F', Item::PLAYLIST, at, clean(nameOf(at)), parent == FOLDER ? "" : clean(nameOf(parent)), n);
    }
    // Sin artista del álbum, dos álbumes con el mismo nombre solo se juntan si están en la misma carpeta.
    if (!item.album.empty())
      add(out.albums, 'B', Item::PLAYLIST, fold(item.album) + "\n" + (s.albumArtist.empty() ? folder : fold(s.albumArtist)), item.album,
          s.albumArtist.empty() ? item.artist : s.albumArtist, n);
    if (!item.artist.empty()) add(out.artists, 'A', Item::ARTIST, fold(item.artist), item.artist, "", n);
  }

  std::vector<string> titles, names;
  for (const auto& s : out.songs) { titles.push_back(fold(s.title)); names.push_back(fold(s.album)); }
  std::stable_sort(out.byTitle.begin(), out.byTitle.end(), [&](int a, int b) { return before(titles[size_t(a)], titles[size_t(b)]); });
  for (auto& g : out.albums)
    std::stable_sort(g.songs.begin(), g.songs.end(), [&](int a, int b) { return songs[size_t(a)].order < songs[size_t(b)].order; });
  for (auto& g : out.artists)
    std::stable_sort(g.songs.begin(), g.songs.end(), [&](int a, int b) {
      const string &x = names[size_t(a)], &y = names[size_t(b)];
      return x != y ? before(x, y) : songs[size_t(a)].order < songs[size_t(b)].order;
    });
  for (auto* groups : {&out.folders, &out.albums, &out.artists})
    std::stable_sort(groups->begin(), groups->end(), [](const Group& a, const Group& b) { return before(fold(a.item.title), fold(b.item.title)); });
}

inline string encodeIndex(const std::vector<Song>& songs) {
  json::Array list;
  for (const auto& s : songs) {
    json::Object o;
    o["path"] = json::Value(s.item.path);
    o["title"] = json::Value(s.item.title);
    o["artist"] = json::Value(s.item.artist);
    o["album"] = json::Value(s.item.album);
    o["albumArtist"] = json::Value(s.albumArtist);
    o["seconds"] = json::Value(double(s.item.seconds));
    o["order"] = json::Value(double(s.order));
    o["picture"] = json::Value(s.picture);
    o["size"] = json::Value(double(s.size));
    o["modified"] = json::Value(double(s.modified));
    list.emplace_back(std::move(o));
  }
  json::Object all;
  all["version"] = json::Value(1.0);
  all["songs"] = json::Value(std::move(list));
  return json::Value(std::move(all)).serialize();
}
// Un índice dañado no importa: se vuelve a leer todo.
inline std::map<string, Song> decodeIndex(const string& raw) {
  std::map<string, Song> out;
  json::Value all;
  if (!json::parse(raw, all) || json::num(all, "version") != 1) return out;
  for (const auto& v : json::array(json::get(all, "songs"))) {
    Song s;
    s.item.path = json::str(v, "path");
    s.item.title = json::str(v, "title");
    if (!validPath(s.item.path) || s.item.title.empty()) continue;
    s.item.artist = json::str(v, "artist");
    s.item.album = json::str(v, "album");
    s.albumArtist = json::str(v, "albumArtist");
    s.item.seconds = json::count(v, "seconds");
    s.order = json::count(v, "order");
    s.picture = json::flag(v, "picture");
    s.size = int64_t(json::num(v, "size"));
    s.modified = int64_t(json::num(v, "modified"));
    out[s.item.path] = std::move(s);
  }
  return out;
}

// Recorre la carpeta (y la crea si falta). Devuelve nulo si se cancela.
inline std::shared_ptr<Library> scan(const std::atomic_bool& cancel) {
  progress = 0;
  auto out = std::make_shared<Library>();
  struct stat info {};
  if (stat((root + FOLDER).c_str(), &info) != 0) {
    mkdir((root + FOLDER).c_str(), 0755);
    out->folder = stat((root + FOLDER).c_str(), &info) == 0 && S_ISDIR(info.st_mode);
  } else out->folder = S_ISDIR(info.st_mode);

  const string indexPath = root + "m360-musica.json";
  string raw;
  std::map<string, Song> known;
  if (files::read(indexPath, MAX_INDEX, raw) == files::OK) known = decodeIndex(raw);
  string().swap(raw);

  std::vector<Song> songs;
  std::map<string, string> covers;
  int entries = 0, reused = 0;
  std::vector<std::pair<string, int>> folders;  // ruta y profundidad
  if (out->folder) folders.push_back({FOLDER, 0});
  while (!folders.empty() && !out->full) {
    const auto [folder, depth] = folders.back();
    folders.pop_back();
    DIR* dir = opendir((root + folder).c_str());
    if (!dir) { ++out->skipped; continue; }
    // Primero todos los nombres: no se abre nada mientras se lista la carpeta.
    std::vector<string> names;
    for (;;) {
      errno = 0;
      const dirent* e = readdir(dir);
      if (!e && errno == ENAMETOOLONG) { ++out->skipped; continue; }
      if (!e) break;
      if (e->d_name[0] != '.') names.emplace_back(e->d_name);  // ni "." ni archivos ocultos
      if (++entries > MAX_ENTRIES) { out->full = true; break; }
    }
    closedir(dir);
    std::sort(names.begin(), names.end());
    for (const auto& name : names) {
      if (cancel) return nullptr;
      const string path = folder + "/" + name, type = extension(name);
      if (!validPath(path) || stat((root + path).c_str(), &info) != 0) { ++out->skipped; continue; }
      if (S_ISDIR(info.st_mode)) {
        if (depth + 1 < MAX_DEPTH) folders.push_back({path, depth + 1});
        else ++out->skipped;
        continue;
      }
      if (type == "jpg" || type == "jpeg" || type == "png") {
        const string base = fold(name.substr(0, name.rfind('.')));
        if (base == "cover" || base == "folder" || base == "front" || base == "portada") covers.emplace(folder, path);
        continue;
      }
      const bool other = type == "wav" || type == "wma" || type == "ogg" || type == "opus" || type == "aac" || type == "m4p" || type == "aiff";
      if (other) ++out->skipped;
      if (type != "mp3" && type != "m4a" && type != "flac") continue;
      if (songs.size() >= MAX_SONGS) { out->full = true; break; }
      ++progress;
      Song song;
      const auto old = known.find(path);
      if (old != known.end() && old->second.size == int64_t(info.st_size) && old->second.modified == int64_t(info.st_mtime)) {
        song = old->second;
        ++reused;
      } else {
        song.item.path = path;
        song.size = int64_t(info.st_size);
        song.modified = int64_t(info.st_mtime);
        if (!probe(path, song)) { ++out->skipped; continue; }
        fromName(path, song.item.title, song.item.artist);
      }
      songs.push_back(std::move(song));
    }
  }
  if (cancel) return nullptr;
  if (size_t(reused) != songs.size() || songs.size() != known.size()) files::write(indexPath, encodeIndex(songs));
  known.clear();
  std::fprintf(stderr, "m360: %u canciones propias, %d del índice, %d omitidos\n", unsigned(songs.size()), reused, out->skipped);
  arrange(std::move(songs), covers, *out);
  return out;
}
}  // namespace local
