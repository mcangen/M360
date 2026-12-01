// Lectura con límite y escritura segura de archivos pequeños.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cerrno>
#include <cstdio>
#include <string>

namespace files {
enum Result { OK, MISSING, BLOCKED, BAD };  // BLOCKED: existe y no se puede abrir; BAD: falló la lectura o pasa de `limit`

inline Result read(const std::string& path, size_t limit, std::string& out) {
  out.clear();
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return errno == ENOENT ? MISSING : BLOCKED;
  char block[4096];
  for (size_t n; out.size() <= limit && (n = std::fread(block, 1, sizeof block, f)) > 0;) out.append(block, n);
  const bool ok = !std::ferror(f) && out.size() <= limit;
  std::fclose(f);
  return ok ? OK : BAD;
}
// Escribe aparte y reemplaza al final, para que un corte de luz no deje el archivo a medias.
inline bool write(const std::string& path, const std::string& raw) {
  const std::string tmp = path + ".tmp";
  FILE* f = std::fopen(tmp.c_str(), "wb");
  if (!f) return false;
  bool ok = std::fwrite(raw.data(), 1, raw.size(), f) == raw.size();
  ok = std::fclose(f) == 0 && ok;
  ok = ok && std::rename(tmp.c_str(), path.c_str()) == 0;
  if (!ok) std::remove(tmp.c_str());
  return ok;
}
}  // namespace files
