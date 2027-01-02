// Reusable UI pieces: controller button prompts, chips, bars, placeholders.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "gfx.hpp"
#include "input.hpp"

namespace vos::ui {

// Button glyph for `a` in the style of the connected controller (or keyboard
// keycaps), followed by `label`. Returns the width consumed.
float prompt(Gfx& g, PadStyle style, Action a, const std::string& label, float x, float y, float size, float alpha = 1);
// One controller button on its own, for pages that explain an app's controls. Returns its width.
float buttonGlyph(Gfx& g, PadStyle style, Action a, float x, float y, float size);
float promptWidth(Gfx& g, PadStyle style, Action a, const std::string& label, float size);

// Small bordered tag. Returns its width.
float chip(Gfx& g, const std::string& text, float x, float y, Color fg, Color border, float size = 15, Color fill = Color(0, 0, 0, 0));

void progressBar(Gfx& g, float x, float y, float w, float h, float frac, Color fill, Color track = theme::line);

// Primary action button (magma gradient when focused).
void button(Gfx& g, float x, float y, float w, float h, const std::string& label, Color accent, bool enabled, double t);

// Placeholder art: diagonal hatching over a tinted panel with the title's initials.
void placeholder(Gfx& g, float x, float y, float w, float h, const std::string& name, float alpha = 1);

// Deterministic accent per slug so tiles keep a stable identity.
Color tint(const std::string& slug);

// Notched panel corner ticks used to frame focused things.
void cornerTicks(Gfx& g, float x, float y, float w, float h, float len, float thick, Color c);

// Line icons (drawn from primitives) used across Control center and Settings.
enum class Icon { Trophy, Users, User, Refresh, Wifi, Bluetooth, Expand, SignOut, Power, Clock, Gamepad, Plus, Lock, Restart, Quit,
                  Speaker, Display, Storage, Download, Bell, Bag, Trash, Search, Check, Star, Server, Chip, Bolt, Apps };
void icon(Gfx& g, Icon i, float cx, float cy, float size, Color c);

// Translucent warm-black card with a hairline border.
void glass(Gfx& g, float x, float y, float w, float h, float r, float alpha = 1.f, float fill = 0.74f);
// White focus ring hugging a rounded rect (drawn outside it).
void focusRing(Gfx& g, float x, float y, float w, float h, float r, float alpha = 1.f);
// Orange on/off switch, 68x38.
void toggleSwitch(Gfx& g, float x, float y, bool on, float alpha = 1.f);
// Spinner arc.
void spinner(Gfx& g, float cx, float cy, float r, double now);

// Bold (or regular) heading-face text style, the one every screen uses.
TextStyle label(float size, Color c, bool bold = true, Align align = Align::Left);
// Round portrait: the picture when there is one, otherwise the tag's initial.
void avatar(Gfx& g, float cx, float cy, float r, const std::string& tag, Color accent, SDL_Texture* tex = nullptr, int tw = 0, int th = 0);
// QR code on a white tile, `size` units square including its quiet zone. False if the text is too long.
bool qr(Gfx& g, const std::string& text, float x, float y, float size);

// One line of an action menu the page asks the launcher to show.
struct MenuChoice {
  std::string label, sub;
  bool enabled = true, danger = false;
};
using ShowMenu = std::function<void(const std::string& title, const std::vector<MenuChoice>& items, std::function<void(int index)> picked)>;

// A settings row: label, one line of help and a control on the right.
struct Option {
  enum Kind { Header, Toggle, Slider, Choice, Action, Radio } kind = Action;
  std::string label, sub;
  bool on = false;        // Toggle / Radio
  int value = 0;          // Slider 0-100
  std::string text;       // Choice: the current value; Action: text on the right
  bool enabled = true, danger = false;
  bool atStart = false, atEnd = false;  // Choice: no more values that way
  // Toggle/Action/Radio: pressed (dir 0). Slider/Choice: dir -1 or +1 (0 = pressed).
  std::function<void(int dir)> act;
  float height() const { return kind == Header ? 48.f : 88.f; }
};
void option(Gfx& g, const Option& o, float x, float y, float w, bool focus);

// Index of the first row to draw so that `sel` stays inside `avail` units.
int windowStart(const std::vector<float>& heights, int sel, float avail);

float easeOut(float t);
float lerp(float a, float b, float t);

}  // namespace vos::ui
