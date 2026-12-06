// g++ -std=c++17 tools/test_albumart.cpp -o /tmp/t && /tmp/t "Artist - Title" [result.json]
#include "../src/plugins/albumart/match.h"
#include <cstdio>
#include <fstream>
#include <iterator>
int main(int c, char** v) {
  std::string a, t;
  if (!albumart::split(v[1], a, t)) { puts("NOSPLIT"); return 0; }
  if (c < 3) { puts(albumart::searchUrl(a, t).c_str()); return 0; }
  std::ifstream f(v[2]); std::string j((std::istreambuf_iterator<char>(f)), {});
  std::string u = albumart::pick(j, a, t, 160);
  puts(u.empty() ? "none" : u.c_str());
}
