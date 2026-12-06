#pragma once
// Song title -> cover URL matching. Plain C++ (no Arduino) so it can be tested on a PC: tools/test_albumart.cpp
#include <string>
#include <ctype.h>
#include <stdint.h>

namespace albumart {

// "Song (2009 Remaster) [Live] feat. X" -> "Song"
inline std::string clean(const std::string& in) {
  std::string s;
  int depth = 0;
  for (char c : in) {
    if (c == '(' || c == '[') depth++;
    else if (c == ')' || c == ']') { if (depth) depth--; }
    else if (!depth) s += c;
  }
  std::string low;
  for (char c : s) low += (char)tolower((unsigned char)c);
  for (const char* t : { " feat.", " feat ", " ft.", " ft ", " featuring " }) {
    size_t p = low.find(t);
    if (p != std::string::npos) { s.resize(p); low.resize(p); }
  }
  while (!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
  while (!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
  return s;
}

// letters and digits only, lower case; "&" = "and", leading "the" dropped. UTF-8 bytes are kept.
inline std::string norm(const std::string& in) {
  std::string s;
  for (unsigned char c : in) {
    if (c == '&') s += "and";
    else if (c >= 0x80 || isalnum(c)) s += (char)tolower(c);
  }
  if (s.size() > 5 && s.compare(0, 3, "the") == 0) s.erase(0, 3);
  return s;
}

inline bool similar(const std::string& a, const std::string& b) {
  std::string x = norm(clean(a)), y = norm(clean(b));
  if (x.empty() || y.empty()) return false;
  if (x == y) return true;
  if (x.size() < 4 || y.size() < 4) return false;        // "U2" must match exactly
  return x.find(y) != std::string::npos || y.find(x) != std::string::npos;
}

inline std::string jsonStr(const std::string& j, const char* key, size_t from, size_t to) {
  std::string k = std::string("\"") + key + "\":\"";
  size_t p = j.find(k, from);
  if (p == std::string::npos || p >= to) return "";
  std::string out;
  for (p += k.size(); p < j.size() && j[p] != '"'; p++) {
    if (j[p] == '\\' && p + 1 < j.size()) p++;
    out += j[p];
  }
  return out;
}

// Splits "Artist - Title"; false when the station sends something else.
inline bool split(const std::string& t, std::string& artist, std::string& title) {
  size_t p = t.find(" - ");
  if (p == std::string::npos) return false;
  artist = clean(t.substr(0, p));
  title = clean(t.substr(p + 3));
  return !artist.empty() && !title.empty();
}

inline std::string searchUrl(const std::string& artist, const std::string& title) {
  std::string u = "https://itunes.apple.com/search?media=music&entity=song&limit=8&term=";
  char b[4];
  for (unsigned char c : artist + " " + title) {
    if (isalnum(c)) u += (char)c;
    else if (c == ' ') u += '+';
    else { const char* h = "0123456789ABCDEF"; b[0] = '%'; b[1] = h[c >> 4]; b[2] = h[c & 15]; b[3] = 0; u += b; }
  }
  return u;
}

// Cover of the first result whose artist AND title match (either way round); "" when none does.
inline std::string pick(const std::string& json, const std::string& artist, const std::string& title, int px) {
  size_t p = json.find("\"wrapperType\"");
  while (p != std::string::npos) {
    size_t n = json.find("\"wrapperType\"", p + 1);
    size_t end = n == std::string::npos ? json.size() : n;
    std::string a = jsonStr(json, "artistName", p, end), t = jsonStr(json, "trackName", p, end);
    std::string u = jsonStr(json, "artworkUrl100", p, end);
    if (u.find(".mzstatic.com/") != std::string::npos && u.compare(0, 8, "https://") == 0 &&
        ((similar(a, artist) && similar(t, title)) || (similar(a, title) && similar(t, artist)))) {
      size_t s = u.rfind("100x100");
      if (s != std::string::npos) {
        std::string d = std::to_string(px);
        // "bb" fits the picture inside the box (160x159 for covers that aren't quite square), "cc" crops to exactly px*px
        u.replace(s, u.compare(s + 7, 2, "bb") == 0 ? 9 : 7, d + "x" + d + "cc");
        u.replace(0, 8, "http://");                      // public picture: saves a second TLS handshake
        return u;
      }
    }
    p = n;
  }
  return "";
}

}  // namespace albumart
