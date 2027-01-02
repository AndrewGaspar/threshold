// Host test of src/picture.cpp against a small model of the engine's texture pool (STEP3.md).
//   g++ -std=c++20 -Wall -Wextra -Isrc -I../../src test/picture_test.cpp src/picture.cpp && ./a.out
#include <cstdio>
#include <string>
#include <utility>

#include "picture.h"

using namespace overlap;
using th::stereo_common::Output;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

struct Tex {
  int w = 0;
  bool used = false;
  std::string left, right;  // what each half shows
};

struct Model {
  Tex pool[8];
  Tex back;             // not of the pool
  Texture* current = nullptr;
  unsigned char owned = 0;
  std::string shown;    // what the end of the frame copied out
  Picture picture;
  bool wrong_release = false, to_back = false;

  bool known(void* t) { return t >= pool && t < pool + 8; }
  Tex* get(int w) {
    for (auto& t : pool) if (!t.used && (!t.w || t.w == w)) return t = {w, true, "", ""}, &t;  // old contents are gone
    return nullptr;
  }
  void release(void* t) {
    auto* x = static_cast<Tex*>(t);
    if (!x->used) wrong_release = true;
    x->used = false;
  }
  PictureEngine engine() {
    return {&current, &owned, [this](void* t) { return known(t); },
            [](void* t) { return !std::exchange(static_cast<Tex*>(t)->used, true); }, [this](void* t) { release(t); },
            [this](void* like, int scale) -> void* { return get(static_cast<Tex*>(like)->w * scale); },
            [](void* into, int half, void* from) {
              auto* t = static_cast<Tex*>(into); auto* f = static_cast<Tex*>(from);
              (half ? t->right : t->left) = f->left;
            }};
  }
  void world(int eye) {  // draws, and gives its picture back to the pool at once
    Tex* t = to_back ? &back : get(100);
    t->left = t->right = eye < 0 ? "L" : eye > 0 ? "R" : "M";
    if (!to_back) release(t);
    current = t;
  }
  void hud() {
    if (!current) { Tex* t = get(100); t->left = "", owned = 1, current = t; }
    auto add = [](void* t) { static_cast<Tex*>(t)->left += "+ui"; };
    add(current);
    if (void* o = picture.other(engine())) add(o);
  }
  void end(bool pack, Output o) {
    if (pack) picture.compose(engine(), o);
    auto* t = static_cast<Tex*>(current);
    shown = t->left + "|" + t->right + "|" + std::to_string(t->w);
    if (owned) release(t), owned = 0;
    current = nullptr;
    picture.done(engine());
  }
  int in_use() { int n = 0; for (auto& t : pool) n += t.used; return n; }
};

int main() {
  for (int shown : {-1, 1})
    for (Output o : {Output::hsbs, Output::sbs}) {
      Model m;
      const std::string w = o == Output::sbs ? "|200" : "|100";
      for (int i = 0; i < 4; i++) {
        for (int eye : {-shown, shown}) m.world(eye), m.picture.keep(m.engine(), eye);
        m.hud(), m.end(true, o);
        CHECK(m.shown == "L+ui|R+ui" + w);
        m.world(0), m.hud(), m.end(true, o);  // one world render
        CHECK(m.shown == "M+ui|M+ui" + w);
        m.hud(), m.end(true, o);  // a menu: the HUD makes the picture
        CHECK(m.shown == "+ui|+ui" + w);
        CHECK(m.in_use() == 0);
      }
      CHECK(m.picture.pairs == 4 && m.picture.monos == 8 && !m.picture.failed);
      // A picture of ours for the other eye of a menu.
      Tex* ours = m.get(100);
      ours->left = ours->right = "kept";
      m.hud(), m.picture.lend(m.engine(), shown, ours), m.end(true, o);
      CHECK(m.shown == (shown < 0 ? "+ui|kept" : "kept|+ui") + w && m.in_use() == 0 && !m.wrong_release);
      m.hud(), m.end(true, o);
      CHECK(m.shown == "+ui|+ui" + w);
      m.world(0), m.hud(), m.end(false, o);  // 3D off
      CHECK(m.shown == "M+ui|M|100" && m.in_use() == 0);
      m.to_back = true;  // straight into the back buffer: left alone
      m.world(-shown), m.picture.keep(m.engine(), -shown), m.world(shown), m.picture.keep(m.engine(), shown);
      m.hud(), m.end(true, o);
      CHECK(m.picture.failed == 1 && m.in_use() == 0 && !m.wrong_release);
    }
  printf(fails ? "%d checks FAILED\n" : "PASSED\n", fails);
  return fails != 0;
}
