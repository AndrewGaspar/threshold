#pragma once
#include <cstdint>
#include <string>

// For development: a few rows of every picture that reaches the screen, generated ones included, as a file for lab/pictures_fg.py.
// [debug] pictures = 1 reads them back (probe.h); record = "COUNT:NAME" keeps the next COUNT in <run folder>/rows-NAME.bin.
namespace aberrant {

struct PictureRows {
  uint64_t pair;  // pairs drawn when it was presented
  double ms;
  uint32_t width, rows, texel, pitch;
  uint32_t format;  // DXGI_FORMAT
  const uint8_t* data;
};
void record_register();
void record_picture(const PictureRows& p);  // the presenting thread
void record_missed();
std::string record_json();

}  // namespace aberrant
