#include "widgets.hpp"

#include <algorithm>
#include <cmath>

#include "qr.hpp"
#include "util.hpp"

namespace vos::ui {

float easeOut(float t) {
  t = std::min(1.f, std::max(0.f, t));
  return 1 - (1 - t) * (1 - t) * (1 - t);
}
float lerp(float a, float b, float t) { return a + (b - a) * t; }

Color tint(const std::string& slug) {
  uint32_t h = 2166136261u;
  for (unsigned char c : slug) h = (h ^ c) * 16777619u;
  // Warm family only, so the shelf reads as one volcano rather than a rainbow.
  static const Color palette[] = {Color(255, 106, 31), Color(255, 160, 60), Color(226, 70, 40),
                                  Color(240, 120, 90), Color(214, 150, 60), Color(255, 90, 110)};
  return palette[h % (sizeof palette / sizeof palette[0])];
}

void cornerTicks(Gfx& g, float x, float y, float w, float h, float len, float thick, Color c) {
  g.rect(x, y, len, thick, c);
  g.rect(x, y, thick, len, c);
  g.rect(x + w - len, y, len, thick, c);
  g.rect(x + w - thick, y, thick, len, c);
  g.rect(x, y + h - thick, len, thick, c);
  g.rect(x, y + h - len, thick, len, c);
  g.rect(x + w - len, y + h - thick, len, thick, c);
  g.rect(x + w - thick, y + h - len, thick, len, c);
}

namespace {

struct GlyphSpec {
  Color color;
  const char* letter;   // text glyph (Xbox/Nintendo/keyboard)
  int shape;            // 0 = letter, 1 cross, 2 circle, 3 square, 4 triangle
};

GlyphSpec faceGlyph(PadStyle s, Action a) {
  if (s == PadStyle::PlayStation) {
    switch (a) {
      case Action::Accept: return {Color(122, 162, 255), "", 1};
      case Action::Back: return {Color(255, 107, 107), "", 2};
      case Action::X: return {Color(255, 139, 209), "", 3};
      default: return {Color(94, 224, 160), "", 4};
    }
  }
  switch (a) {
    case Action::Accept: return {Color(126, 231, 135), "A", 0};
    case Action::Back: return {Color(255, 123, 114), "B", 0};
    case Action::X: return {Color(121, 192, 255), "X", 0};
    default: return {Color(242, 204, 96), "Y", 0};
  }
}

bool isFace(Action a) { return a == Action::Accept || a == Action::Back || a == Action::X || a == Action::Y; }

const char* keyLabel(Action a) {
  switch (a) {
    case Action::Accept: return "ENTER";
    case Action::Back: return "ESC";
    case Action::X: return "X";
    case Action::Y: return "R";
    case Action::LB: return "Q";
    case Action::RB: return "E";
    case Action::Start: return "TAB";
    case Action::Select: return "-";
    case Action::Home: return "F10";
    default: return "ARROWS";
  }
}

const char* padLabel(PadStyle s, Action a) {
  bool ps = s == PadStyle::PlayStation;
  switch (a) {
    case Action::LB: return ps ? "L1" : "LB";
    case Action::RB: return ps ? "R1" : "RB";
    case Action::Start: return ps ? "OPTIONS" : "MENU";
    case Action::Select: return ps ? "SHARE" : "VIEW";
    case Action::Home: return ps ? "PS" : "HOME";
    default: return "";
  }
}

// Returns the glyph's width, drawing it when `draw`.
float glyph(Gfx& g, PadStyle style, Action a, float x, float y, float size, float alpha, bool draw) {
  TextStyle ts;
  ts.font = Font::Head;
  ts.bold = true;
  ts.size = size * 0.78f;

  if (style == PadStyle::Keyboard || (!isFace(a) && std::string(padLabel(style, a)).empty())) {
    std::string lbl = keyLabel(a);
    ts.font = Font::Mono;
    ts.size = size * 0.62f;
    ts.tracking = 0.4f;
    float tw = g.measure(lbl, ts).x;
    float w = std::max(size * 1.15f, tw + size * 0.7f);
    if (draw) {
      g.rrect(x, y, w, size * 1.15f, 5, theme::panelHi.alpha(alpha));
      g.rrectLine(x, y, w, size * 1.15f, 5, 1.5f, theme::dim.alpha(alpha));
      ts.color = theme::text.alpha(alpha);
      g.text(lbl, x + w / 2, y + (size * 1.15f - g.measure(lbl, ts).y) / 2, [&] { auto t = ts; t.align = Align::Center; return t; }());
    }
    return w;
  }

  if (isFace(a)) {
    GlyphSpec spec = faceGlyph(style, a);
    float d = size * 1.15f, cx = x + d / 2, cy = y + d / 2;
    if (draw) {
      g.circle(cx, cy, d / 2, theme::panelHi.alpha(alpha));
      g.ring(cx, cy, d / 2, 1.8f, spec.color.alpha(alpha));
      Color c = spec.color.alpha(alpha);
      float r = d * 0.22f;
      switch (spec.shape) {
        case 0: {
          ts.color = c;
          ts.align = Align::Center;
          ts.size = size * 0.72f;
          g.text(spec.letter, cx, cy - g.measure(spec.letter, ts).y / 2, ts);
          break;
        }
        case 1:
          g.line(cx - r, cy - r, cx + r, cy + r, 2.4f, c);
          g.line(cx - r, cy + r, cx + r, cy - r, 2.4f, c);
          break;
        case 2: g.ring(cx, cy, r * 1.15f, 2.4f, c); break;
        case 3: g.rrectLine(cx - r, cy - r, r * 2, r * 2, 1, 2.4f, c); break;
        case 4: {
          float h = r * 1.25f;
          g.line(cx, cy - h, cx + h, cy + h * 0.75f, 2.4f, c);
          g.line(cx + h, cy + h * 0.75f, cx - h, cy + h * 0.75f, 2.4f, c);
          g.line(cx - h, cy + h * 0.75f, cx, cy - h, 2.4f, c);
          break;
        }
      }
    }
    return d;
  }

  // Shoulders, menu buttons: a pill with a short label.
  std::string lbl = padLabel(style, a);
  ts.font = Font::Mono;
  ts.size = size * 0.58f;
  ts.tracking = 0.4f;
  float tw = g.measure(lbl, ts).x;
  float w = tw + size * 0.9f, h = size * 1.05f;
  if (draw) {
    g.rrect(x, y + size * 0.05f, w, h, h / 2, theme::panelHi.alpha(alpha));
    g.rrectLine(x, y + size * 0.05f, w, h, h / 2, 1.5f, theme::dim.alpha(alpha));
    ts.color = theme::text.alpha(alpha);
    ts.align = Align::Center;
    g.text(lbl, x + w / 2, y + size * 0.05f + (h - g.measure(lbl, ts).y) / 2, ts);
  }
  return w;
}

}  // namespace

float buttonGlyph(Gfx& g, PadStyle style, Action a, float x, float y, float size) {
  return glyph(g, style == PadStyle::Keyboard ? PadStyle::Xbox : style, a, x, y, size, 1, true);
}

// Button prompts are no longer shown anywhere (the UI is driven by focus alone).
float promptWidth(Gfx&, PadStyle, Action, const std::string&, float) { return 0; }

float prompt(Gfx&, PadStyle, Action, const std::string&, float, float, float, float) { return 0; }

float chip(Gfx& g, const std::string& text, float x, float y, Color fg, Color border, float size, Color fill) {
  TextStyle ts;
  ts.size = size;
  ts.tracking = 0.6f;
  ts.color = fg;
  Vec2 m = g.measure(text, ts);
  float w = m.x + size * 1.3f, h = size * 1.9f;
  if (fill.a) g.rrect(x, y, w, h, 3, fill);
  g.rrectLine(x, y, w, h, 3, 1.4f, border);
  g.text(text, x + size * 0.65f, y + (h - m.y) / 2, ts);
  return w;
}

void glass(Gfx& g, float x, float y, float w, float h, float r, float alpha, float fill) {
  g.rrect(x, y, w, h, r, Color(28, 22, 19, static_cast<uint8_t>(255 * fill * alpha)));
  g.rrectLine(x, y, w, h, r, 1.2f, theme::line.alpha(alpha));
}

void focusRing(Gfx& g, float x, float y, float w, float h, float r, float alpha) {
  g.rrectLine(x - 3, y - 3, w + 6, h + 6, r + 3, 3, Color(255, 255, 255, static_cast<uint8_t>(255 * alpha)));
}

void toggleSwitch(Gfx& g, float x, float y, bool on, float alpha) {
  const float w = 68, h = 38;
  g.rrect(x, y, w, h, h / 2, on ? theme::magma.alpha(alpha) : Color(247, 241, 236, static_cast<uint8_t>(46 * alpha)));
  g.circle(x + (on ? w - h / 2 : h / 2), y + h / 2, 15, Color(255, 255, 255, static_cast<uint8_t>(255 * alpha)));
}

void spinner(Gfx& g, float cx, float cy, float r, double now) {
  g.ring(cx, cy, r, 3, theme::magma.alpha(0.3f));
  g.arc(cx, cy, r, 3, static_cast<float>(now) * 6, static_cast<float>(now) * 6 + 1.6f, theme::magma);
}

void icon(Gfx& g, Icon ic, float cx, float cy, float size, Color c) {
  const float u = size / 24.f, t = std::max(2.f, 2.1f * u);
  auto L = [&](float x1, float y1, float x2, float y2) { g.line(cx + (x1 - 12) * u, cy + (y1 - 12) * u, cx + (x2 - 12) * u, cy + (y2 - 12) * u, t, c); };
  auto A = [&](float x, float y, float r, float a0, float a1) { g.arc(cx + (x - 12) * u, cy + (y - 12) * u, r * u, t, a0, a1, c); };
  const float PI = 3.14159265f;
  // Arc drawn as joined line segments: stays continuous at small radii, unlike a thin ring sector.
  auto P = [&](float x, float y, float r, float a0, float a1) {
    const int n = 14;
    float px = cx + (x - 12 + r * std::cos(a0)) * u, py = cy + (y - 12 + r * std::sin(a0)) * u;
    for (int i = 1; i <= n; ++i) {
      float a = a0 + (a1 - a0) * i / n;
      float qx = cx + (x - 12 + r * std::cos(a)) * u, qy = cy + (y - 12 + r * std::sin(a)) * u;
      g.line(px, py, qx, qy, t, c);
      g.circle(qx, qy, t / 2, c);
      px = qx; py = qy;
    }
  };
  switch (ic) {
    case Icon::Trophy:
      g.rrectLine(cx - 6 * u, cy - 10 * u, 12 * u, 13 * u, 5 * u, t, c);
      L(12, 15, 12, 19); L(8, 21, 16, 21);
      A(5, 6.5f, 2.5f * 1.0f, PI * 0.5f, PI * 1.5f); A(19, 6.5f, 2.5f, -PI * 0.5f, PI * 0.5f);
      break;
    case Icon::Users:
      g.ring(cx - 3 * u, cy - 5 * u, 3.6f * u, t, c);
      L(2, 21, 2, 19); P(6, 19, 4, PI, PI * 1.5f); L(6, 15, 12, 15); P(12, 19, 4, PI * 1.5f, PI * 2); L(16, 19, 16, 21);
      P(16, 7, 4, -1.2f, 1.2f);
      L(22, 21, 22, 19); P(18, 19, 4, -1.32f, 0);
      break;
    case Icon::User:
      g.ring(cx, cy - 5 * u, 3.6f * u, t, c);
      L(5, 21, 5, 19); P(9, 19, 4, PI, PI * 1.5f); L(9, 15, 15, 15); P(15, 19, 4, PI * 1.5f, PI * 2); L(19, 19, 19, 21);
      break;
    case Icon::Refresh:
      A(12, 12, 9, PI, 5.53f); L(18.74f, 5.74f, 21, 8); L(21, 3, 21, 8); L(21, 8, 16, 8);
      A(12, 12, 9, 0, 2.39f); L(5.26f, 18.26f, 3, 16); L(3, 21, 3, 16); L(3, 16, 8, 16);
      break;
    case Icon::Wifi:
      for (int i = 0; i < 3; ++i) A(12, 20, 5.5f + i * 5.5f, -PI * 0.78f, -PI * 0.22f);
      g.circle(cx, cy + 8 * u, 1.6f * u, c);
      break;
    case Icon::Bluetooth:
      L(7, 7, 17, 17); L(17, 17, 12, 22); L(12, 22, 12, 2); L(12, 2, 17, 7); L(17, 7, 7, 17);
      break;
    case Icon::Expand:
      L(3, 8, 3, 3); L(3, 3, 8, 3); L(16, 3, 21, 3); L(21, 3, 21, 8);
      L(3, 16, 3, 21); L(3, 21, 8, 21); L(21, 16, 21, 21); L(21, 21, 16, 21);
      break;
    case Icon::SignOut:
      L(9, 21, 5, 21); L(5, 21, 3, 19); L(3, 19, 3, 5); L(3, 5, 5, 3); L(5, 3, 9, 3);
      L(21, 12, 9, 12); L(21, 12, 16, 7); L(21, 12, 16, 17);
      break;
    case Icon::Power:
      L(12, 2, 12, 12); A(12, 13, 8.5f, -PI * 0.5f + 0.75f, -PI * 0.5f + 2 * PI - 0.75f);
      break;
    case Icon::Bolt: L(13, 2, 5, 13.5f); L(5, 13.5f, 12, 13.5f); L(12, 10.5f, 19, 10.5f); L(19, 10.5f, 11, 22); L(13, 2, 12, 10.5f); L(12, 13.5f, 11, 22); break;
    case Icon::Clock:
      g.ring(cx, cy, 9 * u, t, c); L(12, 7, 12, 12); L(12, 12, 15.5f, 14);
      break;
    case Icon::Gamepad:
      g.rrectLine(cx - 10 * u, cy - 6 * u, 20 * u, 12 * u, 5 * u, t, c);
      L(6, 12, 10, 12); L(8, 10, 8, 14); g.circle(cx + 3 * u, cy + 1 * u, 1.2f * u, c); g.circle(cx + 6 * u, cy - 1 * u, 1.2f * u, c);
      break;
    case Icon::Plus: L(12, 5, 12, 19); L(5, 12, 19, 12); break;
    case Icon::Lock:
      g.rrect(cx - 6.5f * u, cy - 1 * u, 13 * u, 10.5f * u, 2.5f * u, c); A(12, 11, 4.5f, PI, PI * 2);
      break;
    case Icon::Restart:
      A(12, 12, 8, PI * 0.15f, PI * 1.8f); L(20, 3, 20, 8); L(20, 8, 15, 8);
      break;
    case Icon::Quit:
      L(6, 6, 18, 18); L(18, 6, 6, 18);
      break;
    case Icon::Speaker:
      L(3, 9, 7, 9); L(7, 9, 12, 5); L(12, 5, 12, 19); L(12, 19, 7, 15); L(7, 15, 3, 15); L(3, 15, 3, 9);
      P(12, 12, 4, -0.9f, 0.9f); P(12, 12, 8, -0.9f, 0.9f);
      break;
    case Icon::Display:
      g.rrectLine(cx - 10 * u, cy - 9 * u, 20 * u, 14 * u, 2 * u, t, c); L(12, 17, 12, 21); L(8, 21, 16, 21);
      break;
    case Icon::Storage:
      g.rrectLine(cx - 9 * u, cy - 9 * u, 18 * u, 8 * u, 2 * u, t, c); g.rrectLine(cx - 9 * u, cy + 1 * u, 18 * u, 8 * u, 2 * u, t, c);
      g.circle(cx - 5 * u, cy - 5 * u, 1.3f * u, c); g.circle(cx - 5 * u, cy + 5 * u, 1.3f * u, c);
      break;
    case Icon::Server:
      g.rrectLine(cx - 9 * u, cy - 9 * u, 18 * u, 8 * u, 2 * u, t, c); g.rrectLine(cx - 9 * u, cy + 1 * u, 18 * u, 8 * u, 2 * u, t, c);
      L(6, 7, 11, 7); L(6, 17, 11, 17); g.circle(cx + 5 * u, cy - 5 * u, 1.3f * u, c); g.circle(cx + 5 * u, cy + 5 * u, 1.3f * u, c);
      break;
    case Icon::Download:
      L(12, 3, 12, 15); L(7, 10, 12, 15); L(17, 10, 12, 15); L(4, 20, 20, 20);
      break;
    case Icon::Bell:
      P(12, 9, 6, PI, PI * 2); L(6, 9, 6, 13); L(18, 9, 18, 13); L(6, 13, 4, 17); L(18, 13, 20, 17); L(4, 17, 20, 17); P(12, 18.5f, 2, 0.2f, PI - 0.2f);
      break;
    case Icon::Bag:
      g.rrectLine(cx - 8 * u, cy - 4 * u, 16 * u, 14 * u, 2.5f * u, t, c); P(12, 8, 4, PI, PI * 2);
      break;
    case Icon::Trash:
      L(4, 6, 20, 6); L(9, 6, 9, 3); L(9, 3, 15, 3); L(15, 3, 15, 6); L(6, 6, 7, 21); L(18, 6, 17, 21); L(7, 21, 17, 21);
      break;
    case Icon::Search:
      g.ring(cx - 1.5f * u, cy - 1.5f * u, 7 * u, t, c); L(15.5f, 15.5f, 21, 21);
      break;
    case Icon::Check: L(5, 12.5f, 10, 17.5f); L(10, 17.5f, 19, 7); break;
    case Icon::Star:
      for (int i = 0; i < 5; ++i) {
        auto at = [&](int k) { float a = -PI / 2 + k * PI / 5, r = k % 2 ? 4.2f : 10.f; return SDL_FPoint{12 + r * std::cos(a), 12.6f + r * std::sin(a)}; };
        SDL_FPoint a = at(2 * i), b = at(2 * i + 1), d = at(2 * i + 2);
        L(a.x, a.y, b.x, b.y); L(b.x, b.y, d.x, d.y);
      }
      break;
    case Icon::Apps:
      for (int i = 0; i < 3; ++i) g.rrectLine(cx + (i % 2 ? 1.5f : -9.5f) * u, cy + (i / 2 ? 1.5f : -9.5f) * u, 8 * u, 8 * u, 2 * u, t, c);
      L(17.5f, 13.5f, 17.5f, 21.5f); L(13.5f, 17.5f, 21.5f, 17.5f);
      break;
    case Icon::Chip:
      g.rrectLine(cx - 6.5f * u, cy - 6.5f * u, 13 * u, 13 * u, 2 * u, t, c);
      for (int i = -1; i <= 1; ++i) { L(12 + i * 4.f, 2, 12 + i * 4.f, 5.5f); L(12 + i * 4.f, 18.5f, 12 + i * 4.f, 22); L(2, 12 + i * 4.f, 5.5f, 12 + i * 4.f); L(18.5f, 12 + i * 4.f, 22, 12 + i * 4.f); }
      break;
  }
}

void progressBar(Gfx& g, float x, float y, float w, float h, float frac, Color fill, Color track) {
  frac = std::min(1.f, std::max(0.f, frac));
  g.rrect(x, y, w, h, h / 2, track);
  if (frac > 0) {
    float fw = std::max(h, w * frac);
    g.rrectGrad(x, y, fw, h, h / 2, Color::mix(fill, Color(255, 255, 255), 0.25f), fill);
  }
}

void button(Gfx& g, float x, float y, float w, float h, const std::string& label, Color accent, bool enabled, double t) {
  float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(t) * 3.2f);
  if (enabled) {
    g.glow(x + w / 2, y + h / 2, w * 0.85f, h * 1.6f, accent.alpha(0.30f + 0.12f * pulse));
    g.rrectGrad(x, y, w, h, 6, Color::mix(accent, Color(255, 235, 200), 0.18f), Color::mix(accent, Color(120, 20, 0), 0.35f));
    g.rrectLine(x, y, w, h, 6, 1.5f, Color(255, 220, 180, 120));
  } else {
    g.rrect(x, y, w, h, 6, theme::panel);
    g.rrectLine(x, y, w, h, 6, 1.5f, theme::line);
  }
  TextStyle ts;
  ts.font = Font::Head;
  ts.bold = true;
  ts.size = h * 0.40f;
  ts.tracking = 4;
  ts.align = Align::Center;
  ts.color = enabled ? Color(20, 10, 6) : theme::faint;
  Vec2 m = g.measure(label, ts);
  g.lintMute(1);
  g.text(label, x + w / 2, y + (h - m.y) / 2, ts);
  g.lintMute(-1);
  if (g.lintOn() && m.x > w - 24) g.lintFail("button '" + label + "' is wider than its button (" + std::to_string(static_cast<int>(m.x)) + " > " + std::to_string(static_cast<int>(w)) + ")");
  g.lintBox(Gfx::Box::Button, x, y, w, h, label);
}

void placeholder(Gfx& g, float x, float y, float w, float h, const std::string& name, float alpha) {
  Color t = tint(name);
  g.rrectGrad(x, y, w, h, 10, Color::mix(theme::panel, t, 0.14f).alpha(alpha), Color::mix(theme::panel, t, 0.04f).alpha(alpha));
  g.stripes(x + 6, y + 6, w - 12, h - 12, t.alpha(0.13f * alpha), 16, 2.5f);
  std::string initials;
  bool take = true;
  for (unsigned char c : name) {
    if (c == ' ' || c == '-') take = true;
    else if (take && std::isalnum(c)) { initials += static_cast<char>(std::toupper(c)); take = false; }
    if (initials.size() >= 2) break;
  }
  if (initials.empty()) initials = "?";
  TextStyle ts;
  ts.font = Font::Head;
  ts.bold = true;
  ts.size = h * 0.34f;
  ts.tracking = 4;
  ts.align = Align::Center;
  ts.color = t.alpha(0.85f * alpha);
  Vec2 m = g.measure(initials, ts);
  g.text(initials, x + w / 2, y + (h - m.y) / 2, ts);
}

TextStyle label(float size, Color c, bool bold, Align align) {
  TextStyle t;
  t.font = Font::Head;
  t.size = size;
  t.color = c;
  t.bold = bold;
  t.align = align;
  return t;
}

void avatar(Gfx& g, float cx, float cy, float r, const std::string& tag, Color accent, SDL_Texture* tex, int tw, int th) {
  const float in = r - std::max(2.f, r * 0.12f);
  g.circle(cx, cy, r, accent);
  if (tex) {
    g.imageRound(tex, tw, th, cx - in, cy - in, in * 2, in * 2, in, 1.f);
    return;
  }
  g.circle(cx, cy, in, Color(42, 26, 18));
  TextStyle t = label(r * 0.86f, Color(255, 138, 85), true, Align::Center);
  // First character, not first byte: tags may be UTF-8.
  size_t n = 1;
  while (n < tag.size() && (static_cast<unsigned char>(tag[n]) & 0xC0) == 0x80) ++n;
  const std::string s = tag.empty() ? "?" : upper(tag.substr(0, n));
  g.text(s, cx, cy - g.measure(s, t).y / 2, t);
}

bool qr(Gfx& g, const std::string& text, float x, float y, float size) {
  static std::string cachedFor;
  static QrCode code;
  if (text != cachedFor) {
    cachedFor = text;
    code = encodeQr(text, true);
    if (code.size == 0) code = encodeQr(text, false);
  }
  if (code.size == 0) return false;
  // Whole device pixels per module, or neighbouring modules show hairline seams.
  const int n = code.size + 8;
  const float px = 1.f / g.scale(), m = std::max(1.f, std::floor(size * g.scale() / n)) * px;
  const float pad = std::round((size - m * code.size) / 2 * g.scale()) * px;
  const float ox = std::round(x * g.scale()) * px + pad, oy = std::round(y * g.scale()) * px + pad;
  g.rrect(x, y, size, size, 10, Color(255, 255, 255));
  for (int r = 0; r < code.size; ++r)
    for (int c = 0; c < code.size;) {
      if (!code.dark(c, r)) { ++c; continue; }
      int e = c;
      while (e < code.size && code.dark(e, r)) ++e;
      g.rect(ox + c * m, oy + r * m, (e - c) * m, m, Color(0, 0, 0));
      c = e;
    }
  return true;
}

void option(Gfx& g, const Option& o, float x, float y, float w, bool focus) {
  if (o.kind == Option::Header) {
    g.text(o.label, x + 8, y + 12, label(20, theme::dim));
    return;
  }
  const float h = o.height() - 10, r = 24, cy = y + h / 2;
  const float a = o.enabled ? 1.f : 0.45f;
  g.rrect(x, y, w, h, r, Color(255, 244, 236, focus ? 26 : 11));
  if (focus) focusRing(g, x, y, w, h, r);
  else g.rrectLine(x, y, w, h, r, 1.2f, theme::line);

  float right = x + w - 30;  // left edge of the control
  switch (o.kind) {
    case Option::Toggle:
      right -= 68;
      toggleSwitch(g, right, cy - 19, o.on, a);
      break;
    case Option::Slider: {
      const std::string v = std::to_string(o.value) + "%";
      g.text(v, right, cy - g.measure(v, label(20, theme::text)).y / 2, label(20, theme::text.alpha(a), true, Align::Right));
      const float bw = std::min(360.f, w * 0.34f), bx = right - 76 - bw;
      progressBar(g, bx, cy - 5, bw, 10, o.value / 100.f, theme::magma.alpha(a), Color(247, 241, 236, 40));
      g.circle(bx + bw * o.value / 100.f, cy, focus ? 14.f : 11.f, Color(255, 255, 255).alpha(a));
      right = bx - 14;
      break;
    }
    case Option::Choice: {
      TextStyle t = label(21, theme::text.alpha(a), true, Align::Center);
      const float cw = std::min(w * 0.46f, 460.f);
      const std::string v = g.ellipsize(o.text, t, cw - 90);
      const float mid = right - cw / 2;
      g.text(v, mid, cy - g.measure(v, t).y / 2, t);
      auto chevron = [&](float px, float d, bool live) {
        Color c = (focus && live ? theme::text : theme::faint).alpha(live ? a : a * 0.35f);
        g.line(px - 5 * d, cy - 9, px + 4 * d, cy, 2.6f, c);
        g.line(px + 4 * d, cy, px - 5 * d, cy + 9, 2.6f, c);
      };
      chevron(right - cw + 14, -1, !o.atStart);
      chevron(right - 14, 1, !o.atEnd);
      right -= cw;
      break;
    }
    case Option::Radio:
      right -= 30;
      g.ring(right + 15, cy, 14, 2.4f, (o.on ? theme::magma : theme::faint).alpha(a));
      if (o.on) g.circle(right + 15, cy, 7.5f, theme::magma.alpha(a));
      break;
    case Option::Action:
      if (!o.text.empty()) {
        TextStyle t = label(20, theme::dim.alpha(a), false, Align::Right);
        const std::string v = g.ellipsize(o.text, t, w * 0.45f);
        g.text(v, right, cy - g.measure(v, t).y / 2, t);
        right -= g.measure(v, t).x;
      }
      break;
    default: break;
  }
  const float tw = right - (x + 30) - 24;
  TextStyle l = label(23, (o.danger ? theme::err : theme::text).alpha(a));
  TextStyle s = label(17, theme::faint.alpha(a), false);
  if (o.sub.empty()) {
    g.text(g.ellipsize(o.label, l, tw), x + 30, cy - g.measure("A", l).y / 2, l);
  } else {
    g.text(g.ellipsize(o.label, l, tw), x + 30, cy - 29, l);
    g.text(g.ellipsize(o.sub, s, tw), x + 30, cy + 4, s);
  }
}

int windowStart(const std::vector<float>& h, int sel, float avail) {
  int start = 0;
  for (;; ++start) {
    float sum = 0;
    for (int i = start; i <= sel && i < static_cast<int>(h.size()); ++i) sum += h[i];
    if (sum <= avail || start >= sel) break;
  }
  return start;
}

}  // namespace vos::ui
