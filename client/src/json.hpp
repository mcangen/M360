// Lectura defensiva de JSON recibido por la red.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifndef PICOJSON_USE_LOCALE
#define PICOJSON_USE_LOCALE 0
#endif
#include <string>
#include "picojson.h"

namespace json {
using Value = picojson::value;
using Object = picojson::object;
using Array = picojson::array;

inline const Value& get(const Value& v, const char* key) {
  static const Value nil;
  return v.is<Object>() ? v.get(key) : nil;
}
inline std::string str(const Value& v, const char* key) {
  const Value& s = get(v, key);
  if (!s.is<std::string>()) return {};
  std::string out = s.get<std::string>();
  for (char& c : out) if (static_cast<unsigned char>(c) < 32 || c == 127) c = ' ';
  return out;
}
inline double num(const Value& v, const char* key) {
  const Value& n = get(v, key);
  return n.is<double>() ? n.get<double>() : 0;
}
inline int count(const Value& v, const char* key) {
  const double n = num(v, key);
  return n > 0 && n < 2e9 ? int(n) : 0;
}
inline bool flag(const Value& v, const char* key) {
  const Value& b = get(v, key);
  return b.is<bool>() && b.get<bool>();
}
inline const Array& array(const Value& v) {
  static const Array empty;
  return v.is<Array>() ? v.get<Array>() : empty;
}
inline bool parse(const std::string& body, Value& root) {
  // picojson es recursivo y no limita la profundidad; en la consola el hilo tiene 512 KB de pila.
  int depth = 0;
  bool quoted = false, escaped = false;
  for (char c : body) {
    if (escaped) escaped = false;
    else if (quoted) { if (c == '\\') escaped = true; else if (c == '"') quoted = false; }
    else if (c == '"') quoted = true;
    else if ((c == '{' || c == '[') && ++depth > 48) return false;
    else if (c == '}' || c == ']') --depth;
  }
  std::string error;
  picojson::parse(root, body.begin(), body.end(), &error);
  return error.empty();
}
}  // namespace json
