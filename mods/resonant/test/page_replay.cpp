// What the rules for the page's elements (src/markers_logic.h) make of pages recorded in the game: aberrant.log with [debug] ui_dump. The logs stay out of the
// repository. Usage: page_replay LOG...   A log has no positions in the world: a place counts as the same while its distance and its place on the screen are.
#include <cstdio>
#include <cstring>
#include <map>

#include "markers_logic.h"
using namespace aberrant::markers;

struct Page {
  std::vector<Piece> pieces;
  std::vector<Anchor> places;
  bool playing = true;
  double t = 0;
};
static std::vector<Page> read(const char* file) {
  std::vector<Page> pages;
  FILE* f = fopen(file, "r");
  if (!f) return pages;
  char line[1024];
  bool in_places = true;
  while (fgets(line, sizeof line, f)) {
    const char* u = strstr(line, "ui: ");
    if (!u) continue;
    Piece p;
    unsigned call, b, i, row, look;
    float x, y, z;
    unsigned long long pair;
    int n, playing;
    if (sscanf(u, "ui: call %u draw %u.%u row %u look %u: %lf %lf to %lf %lf, origin %lf %lf", &call, &b, &i, &row, &look, &p.x0, &p.y0, &p.x1, &p.y1, &p.ox, &p.oy) == 11) {
      if (in_places) pages.emplace_back(), sscanf(line, "[ %lf", &pages.back().t);
      in_places = false, pages.back().pieces.push_back(p);
    } else if (!pages.empty() && sscanf(u, "ui: place %d: %f %f, %f m, pair %llu", &n, &x, &y, &z, &pair) == 5) {
      in_places = true;
      const float k = 2 * 16 / 9.0f;  // about where it is in the world, if the camera stood still
      pages.back().places.push_back({{(x - 0.5f) * k * z, (0.5f - y) * 2 * z, z}, x, y, z, pair});
    } else if (!pages.empty() && sscanf(u, "ui: playing %d", &playing) == 1) pages.back().playing = playing;
  }
  fclose(f);
  return pages;
}

int main(int argc, char** argv) {
  int bad = 0;
  for (int a = 1; a < argc; a++) {
    const auto pages = read(argv[a]);
    int bars = 0, bars_on = 0, others = 0, others_on = 0, menu = 0, menu_on = 0;
    std::map<int, int> beyond;  // of the bars with a depth, by tens of metres
    Markers marks;
    Stills stills;
    for (const Page& page : pages) {
      marks.begin(page.t);
      std::vector<int> which(page.pieces.size(), -1);
      const uint64_t pair = page.places.empty() ? 0 : page.places.back().pair;
      for (int round = 0; round < 2; round++) {  // as the mod does it when a part comes before its marker
        int last = -1;
        for (size_t i = 0; i < page.pieces.size(); i++) {
          const Piece& p = page.pieces[i];
          bool exact, bar, fresh;
          int at = match(p, page.places, last, &exact, [&](const Anchor& o) { return marks.marked(o); }, page.playing, &bar);
          if (bar && !stills.still(p, newest(page.places, size_t(at)), pair)) exact = true;
          if (exact && !marks.on(page.places[size_t(at)], page.playing, &fresh)) at = -1, exact = false;
          if (at >= 0 && !exact && stills.still(p, newest(page.places, size_t(at)), pair)) at = -1;
          if (exact) last = at;
          which[i] = at;
        }
      }
      for (size_t i = 0; i < page.pieces.size(); i++) {
        const Piece& p = page.pieces[i];
        const bool is_bar = bar_like(p) && p.oy > 0.15 && p.oy < 0.65 && p.ox > 0.1 && p.ox < 0.85 && p.x1 - p.x0 > 2.5 * (p.y1 - p.y0);
        if (!page.playing) menu++, menu_on += which[i] >= 0;
        else if (is_bar) bars++, bars_on += which[i] >= 0, beyond[which[i] < 0 ? -1 : int(page.places[size_t(which[i])].z / 10) * 10]++;
        else others++, others_on += which[i] >= 0;
      }
    }
    printf("%s: %zu pages; bars %d of %d at a depth; others %d of %d; not playing %d of %d;", argv[a], pages.size(), bars_on, bars, others_on, others, menu_on, menu);
    for (auto [m, n] : beyond) m < 0 ? printf(" none %d", n) : printf(" %d m+ %d", m, n);
    puts("");
    bad += bars_on != bars;
  }
  return bad != 0;
}
