#include <algorithm>
#include "rekit/sdl/theme.h"

#include <fstream>
#include <iterator>

#include "kit_assets.h"

namespace rekit::sdl {
namespace {

std::vector<unsigned char> file_or(const std::string& path, detail::Asset kit) {
  if (!path.empty()) {
    std::ifstream f(path, std::ios::binary);
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (f.good() || f.eof())
      if (!bytes.empty()) return bytes;
  }
  return std::vector<unsigned char>(kit.data, kit.data + kit.size);
}

}  // namespace

std::vector<unsigned char> theme_font(const Theme& t, bool body) {
  if (!body) return file_or(t.font, detail::kit_font_bold());
  return file_or(t.font_body.empty() ? t.font : t.font_body, detail::kit_font_body());
}

std::vector<unsigned char> theme_sound(const Theme& t, bool hover) {
  return hover ? file_or(t.hover_wav, detail::kit_hover_wav()) : file_or(t.click_wav, detail::kit_click_wav());
}

Theme one_look(const Theme& game, std::string* dropped) {
  Theme t;
  t.header = game.header, t.badge = game.badge;
  if (dropped) {
    std::string d;
    const auto said = [&](bool differs, const char* name) {
      if (differs) d += (d.empty() ? "" : ", ") + std::string(name);
    };
    const auto colour = [](const SDL_Color& a, const SDL_Color& b) { return a.r != b.r || a.g != b.g || a.b != b.b || a.a != b.a; };
    said(!game.font.empty() || !game.font_body.empty(), "font");
    said(!game.background.empty() || !game.band.empty() || !game.plate.empty(), "art");
    said(!game.click_wav.empty() || !game.hover_wav.empty(), "sounds");
    said(colour(game.bg, t.bg) || colour(game.band_colour, t.band_colour) || colour(game.rule, t.rule) ||
             colour(game.panel, t.panel) || colour(game.text, t.text) || colour(game.dim, t.dim) ||
             colour(game.accent, t.accent) || colour(game.plate_colour, t.plate_colour) ||
             colour(game.plate_off, t.plate_off) || colour(game.plate_edge, t.plate_edge) ||
             colour(game.plate_text, t.plate_text) || colour(game.on_accent, t.on_accent) || colour(game.good, t.good) ||
             colour(game.bad, t.bad) || colour(game.ready, t.ready) || colour(game.scrim, t.scrim) ||
             colour(game.nav_on, t.nav_on) || colour(game.well, t.well),
         "colours");
    *dropped = d;
  }
  return t;
}

SDL_FRect badge_fit(SDL_Texture* badge, const SDL_FRect& box) {
  float w = 0, h = 0;
  if (!badge || !SDL_GetTextureSize(badge, &w, &h) || w <= 0 || h <= 0) return box;
  const float k = std::min(box.w / w, box.h / h);
  return {box.x + (box.w - w * k) / 2, box.y + (box.h - h * k) / 2, w * k, h * k};
}

}  // namespace rekit::sdl
