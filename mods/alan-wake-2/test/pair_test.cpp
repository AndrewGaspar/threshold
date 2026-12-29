// Host test of src/pair.cpp against a small model of what Alan Wake II's world render uses up (STEP3.md).
//   g++ -std=c++20 -Wall -Wextra -Isrc test/pair_test.cpp src/pair.cpp && ./a.out
#include <cstdio>
#include <cstring>

#include "pair.h"

using namespace overlap;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

struct Model {
  uint8_t view[0x500] = {};
  uint8_t reset = 0, mode_changed = 0, cut = 0;
  uint32_t viewport = 1;
  KeptList kept;
  uint64_t frame = 100;
  double object = 0, object_previous = 0;  // one moving thing
  double eye_x = 0;
  int jobs_open = 0;
  bool lost_job = false;
  Pair pair;
  void* made[8] = {};  // the texture list each eye builds
  int lists = 0;
  char tokens[8];

  struct Seen {
    double camera = 0, previous = 0, motion = 0;
    bool reset = false;
    uint32_t viewport = 0;
    void* kept = nullptr;
  } seen[3];  // by eye + 1

  double& current() { return *reinterpret_cast<double*>(view + 0x10); }
  double& previous() { return *reinterpret_cast<double*>(view + 0x440); }

  void render(int eye, double x) {
    if (jobs_open) lost_job = true;
    jobs_open = 1;
    current() = x;
    if (mode_changed) reset = 1, mode_changed = 0;
    if (cut) reset = 1, view[kPreviousValid] = 0;
    if (!view[kPreviousValid]) cut = 1, reset = 1;
    if (!kept.list) kept = {&tokens[lists++ % 8], 1, 1};
    seen[eye + 1] = {x, previous(), object - object_previous, reset != 0, viewport, kept.list};
    if (!pair.skip_store()) object_previous = object;  // the graph's last pass
    reset = 0;
  }
  void roll() { previous() = current(), view[kPreviousValid] = 1; }
  PairEngine engine() {
    return {view, &reset, &mode_changed, &viewport, &kept, frame, [this] { jobs_open = 0; }, [this] { roll(); }};
  }
  void update(int shown, char stage) {
    object += 1, eye_x += 10;  // the world and the camera move
    if (shown) pair.run(engine(), shown, stage, [&](int eye, bool moved) { render(eye, eye_x + (moved ? eye : 0)); });
    else pair.single(engine()), render(0, eye_x);
    roll(), cut = 0, jobs_open = 0, frame++;  // the end of the frame
  }
};

int main() {
  for (int shown : {-1, 1}) {
    Model m;
    for (int i = 0; i < 3; i++) m.update(0, 'c');
    CHECK(!m.seen[1].reset && m.seen[1].motion == 1);
    m.update(shown, 'c');
    CHECK(m.seen[0].reset && m.seen[2].reset);  // the first pair starts over, in both eyes
    void* const kept[] = {m.seen[0].kept, nullptr, m.seen[2].kept};
    for (int i = 0; i < 5; i++) {
      m.update(shown, 'c');
      for (int eye : {-1, 1}) {
        auto& s = m.seen[eye + 1];
        CHECK(!s.reset);
        CHECK(s.camera == m.eye_x + eye && s.previous == m.eye_x - 10 + eye);  // its own camera of the last update
        CHECK(s.motion == 1);
        CHECK(s.viewport == (eye == shown ? 1u : 2u));
        CHECK(s.kept == kept[eye + 1]);  // its own textures of the last update
      }
      CHECK(m.seen[0].kept != m.seen[2].kept);
    }
    CHECK(m.current() == m.eye_x + shown && m.viewport == 1);  // what the HUD and the end of the frame see
    CHECK(m.pair.restarts == 1);
    m.reset = 1;
    m.update(shown, 'c');
    CHECK(m.seen[0].reset && m.seen[2].reset);
    m.mode_changed = 1;
    m.update(shown, 'c');
    CHECK(m.seen[0].reset && m.seen[2].reset);
    m.cut = 1;
    m.update(shown, 'c');
    CHECK(m.seen[0].reset && m.seen[2].reset);
    m.update(shown, 'c');
    CHECK(!m.seen[0].reset && !m.seen[2].reset);
    m.frame += 5;  // a menu: updates without a world render
    m.update(shown, 'c');
    CHECK(m.seen[0].reset && m.seen[2].reset);
    m.update(shown, 'c');
    m.update(-shown, 'c');  // the other eye shown
    CHECK(m.seen[0].reset && m.seen[2].reset);
    m.update(-shown, 'c');
    CHECK(!m.seen[0].reset && !m.seen[2].reset);
    m.update(0, 'c');  // 3D off
    CHECK(m.seen[1].reset);
    m.update(0, 'c');
    CHECK(!m.seen[1].reset && m.seen[1].motion == 1);
    CHECK(!m.lost_job);

    Model a;  // stage a: histories shared, nothing moved
    a.update(0, 'a');
    for (int i = 0; i < 3; i++) a.update(shown, 'a');
    CHECK(a.seen[0].camera == a.eye_x && a.seen[2].camera == a.eye_x && a.seen[0].viewport == 1 && a.seen[2].viewport == 1);
    CHECK(!a.seen[0].reset && !a.seen[2].reset && !a.lost_job && a.pair.stores_skipped == 0 && a.pair.restarts == 0);
    a.update(shown, 'b');
    a.update(shown, 'b');
    CHECK(a.seen[0].camera == a.eye_x && a.seen[2].motion == 1 && a.seen[0].motion == 1 && a.seen[1 - shown].viewport == 2);
  }
  printf(fails ? "%d checks FAILED\n" : "PASSED\n", fails);
  return fails != 0;
}
