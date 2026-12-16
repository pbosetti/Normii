#include "settings.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <system_error>

namespace Normii {

using json = nlohmann::json;

namespace {

constexpr LaserColor all_colors[] = {LaserColor::red, LaserColor::green,
                                     LaserColor::blue, LaserColor::yellow,
                                     LaserColor::magenta};

void read_double(const json &j, const char *key, double &out, double lo,
                 double hi) {
  auto it = j.find(key);
  if (it == j.end() || !it->is_number())
    return;
  double v = it->get<double>();
  if (std::isnan(v))
    return;
  out = std::clamp(v, lo, hi);
}

void read_bool(const json &j, const char *key, bool &out) {
  auto it = j.find(key);
  if (it != j.end() && it->is_boolean())
    out = it->get<bool>();
}

void read_string(const json &j, const char *key, std::string &out) {
  auto it = j.find(key);
  if (it != j.end() && it->is_string())
    out = it->get<std::string>();
}

template <typename T>
void read_int(const json &j, const char *key, T &out, long long hi) {
  auto it = j.find(key);
  if (it == j.end() || !it->is_number_integer())
    return;
  long long v = it->get<long long>();
  out = static_cast<T>(std::clamp<long long>(v, 0, hi));
}

json combo_to_json(const std::optional<KeyCombo> &c) {
  if (!c)
    return nullptr;
  return json{{"vk", c->vk},
              {"scan", c->scan},
              {"extended", c->extended},
              {"mods", c->mods},
              {"label", c->label}};
}

std::optional<KeyCombo> combo_from_json(const json &j, const char *key) {
  auto it = j.find(key);
  if (it == j.end() || !it->is_object())
    return std::nullopt;
  KeyCombo c;
  read_int(*it, "vk", c.vk, 0xFFFF);
  read_int(*it, "scan", c.scan, 0xFFFF);
  read_bool(*it, "extended", c.extended);
  read_int(*it, "mods", c.mods, 0x0F);
  read_string(*it, "label", c.label);
  return c;
}

} // namespace

std::string_view to_string(LaserColor c) {
  switch (c) {
  case LaserColor::red:
    return "red";
  case LaserColor::green:
    return "green";
  case LaserColor::blue:
    return "blue";
  case LaserColor::yellow:
    return "yellow";
  case LaserColor::magenta:
    return "magenta";
  }
  return "red";
}

std::optional<LaserColor> laser_color_from_string(std::string_view s) {
  for (LaserColor c : all_colors)
    if (to_string(c) == s)
      return c;
  return std::nullopt;
}

Rgb rgb(LaserColor c) {
  switch (c) {
  case LaserColor::red:
    return {1, 0.12, 0.1};
  case LaserColor::green:
    return {0.2, 1, 0.25};
  case LaserColor::blue:
    return {0.2, 0.55, 1};
  case LaserColor::yellow:
    return {1, 0.9, 0.1};
  case LaserColor::magenta:
    return {1, 0.2, 0.85};
  }
  return {1, 0.12, 0.1};
}

std::string settings_to_json(const Settings &s) {
  json j = {{"laserColor", std::string(to_string(s.laser_color))},
            {"laserSize", s.laser_size},
            {"magnifierZoom", s.magnifier_zoom},
            {"magnifierDiameter", s.magnifier_diameter},
            {"sensitivity", s.sensitivity},
            {"showBatteryPercent", s.show_battery_percent},
            {"launchAtLogin", s.launch_at_login},
            {"pointerScreen", s.pointer_screen},
            {"nessoID", s.nesso_id},
            {"nessoStandby", s.nesso_standby},
            {"nessoFlip", s.nesso_flip},
            {"swipeUp", combo_to_json(s.swipe_up)},
            {"swipeDown", combo_to_json(s.swipe_down)}};
  return j.dump(2, ' ', false, json::error_handler_t::replace);
}

Settings settings_from_json(std::string_view text) {
  Settings s;
  json j = json::parse(text.begin(), text.end(), nullptr, false);
  if (!j.is_object())
    return s;
  auto color = j.find("laserColor");
  if (color != j.end() && color->is_string())
    if (auto c = laser_color_from_string(color->get<std::string>()))
      s.laser_color = *c;
  read_double(j, "laserSize", s.laser_size, 8, 40);
  read_double(j, "magnifierZoom", s.magnifier_zoom, 1.25, 5);
  read_double(j, "magnifierDiameter", s.magnifier_diameter, 150, 600);
  read_double(j, "sensitivity", s.sensitivity, 0.3, 3);
  read_bool(j, "showBatteryPercent", s.show_battery_percent);
  read_bool(j, "launchAtLogin", s.launch_at_login);
  read_string(j, "pointerScreen", s.pointer_screen);
  read_string(j, "nessoID", s.nesso_id);
  read_int(j, "nessoStandby", s.nesso_standby, 255);
  read_bool(j, "nessoFlip", s.nesso_flip);
  s.swipe_up = combo_from_json(j, "swipeUp");
  s.swipe_down = combo_from_json(j, "swipeDown");
  return s;
}

Settings load_settings(const std::filesystem::path &file) {
  try {
    std::ifstream in(file, std::ios::binary);
    if (!in)
      return Settings{};
    std::string text((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
    return settings_from_json(text);
  } catch (...) {
    return Settings{};
  }
}

bool save_settings(const std::filesystem::path &file, const Settings &s) {
  try {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (file.has_parent_path()) {
      fs::create_directories(file.parent_path(), ec);
      if (ec)
        return false;
    }
    fs::path tmp = file;
    tmp += ".tmp";
    {
      std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
      if (!out)
        return false;
      std::string text = settings_to_json(s);
      out.write(text.data(), static_cast<std::streamsize>(text.size()));
      out.flush();
      if (!out) {
        out.close();
        fs::remove(tmp, ec);
        return false;
      }
    }
    fs::rename(tmp, file, ec);
    if (ec) {
      fs::remove(tmp, ec);
      return false;
    }
    return true;
  } catch (...) {
    return false;
  }
}

} // namespace Normii
