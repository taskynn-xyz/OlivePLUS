#include "styling.h"

#include <QColor>
#include <QPalette>

#include "global/config.h"

namespace {

QColor mix(const QColor& a, const QColor& b, double t) {
  return QColor::fromRgbF(a.redF() * (1.0 - t) + b.redF() * t,
                          a.greenF() * (1.0 - t) + b.greenF() * t,
                          a.blueF() * (1.0 - t) + b.blueF() * t,
                          a.alphaF() * (1.0 - t) + b.alphaF() * t);
}

QString hex(const QColor& c) {
  return c.name();
}

} // namespace

bool olive::styling::UseDarkIcons()
{
  if (olive::CurrentConfig.style == kNativeDarkIcons) return true;
  if (olive::CurrentConfig.style == kNativeLightIcons) return false;
  return !GetTheme(olive::CurrentConfig.style).dark;
}

QColor olive::styling::GetIconColor()
{
  if (UseDarkIcons()) {
    return Qt::black;
  } else {
    return Qt::white;
  }
}

bool olive::styling::UseNativeUI()
{
  return olive::CurrentConfig.style == kNativeLightIcons || olive::CurrentConfig.style == kNativeDarkIcons;
}

olive::styling::Theme olive::styling::GetTheme(Style style)
{
  Theme t;
  t.style = style;
  t.dark = true;

  switch (style) {
  case kOliveDefaultLight:
  case kNativeDarkIcons:
    // soft, low-contrast light
    t.name = "Olive Light";
    t.dark = false;
    t.window = QColor("#f1f2f4");
    t.surface = QColor("#fafbfc");
    t.field = QColor("#ffffff");
    t.border = QColor("#d6dae0");
    t.hover = QColor("#e8eaee");
    t.pressed = QColor("#dde1e6");
    t.text = QColor("#20252b");
    t.disabled_text = QColor("#8d949e");
    t.accent = QColor("#3d7ea6");
    t.accent_solid = QColor("#2f6f96");
    t.accent_text = QColor("#ffffff");
    t.selection = QColor("#cfe4f2");
    t.selection_text = QColor("#132029");
    break;

  case kOlivePaper:
    // warm paper light
    t.name = "Paper";
    t.dark = false;
    t.window = QColor("#f3efe6");
    t.surface = QColor("#fbf8f2");
    t.field = QColor("#fffdf8");
    t.border = QColor("#ddd3c2");
    t.hover = QColor("#ece4d6");
    t.pressed = QColor("#e2d8c7");
    t.text = QColor("#2b2620");
    t.disabled_text = QColor("#8f877a");
    t.accent = QColor("#9c6b3d");
    t.accent_solid = QColor("#8a5c32");
    t.accent_text = QColor("#ffffff");
    t.selection = QColor("#ead9c2");
    t.selection_text = QColor("#241f19");
    break;

  case kOliveMidnight:
    t.name = "Midnight";
    t.dark = true;
    t.window = QColor("#12161f");
    t.surface = QColor("#171c28");
    t.field = QColor("#0e121a");
    t.border = QColor("#272f3e");
    t.hover = QColor("#1e2533");
    t.pressed = QColor("#0b0f16");
    t.text = QColor("#d5dbe6");
    t.disabled_text = QColor("#6f7a8a");
    t.accent = QColor("#7fb0e0");
    t.accent_solid = QColor("#3f6fa8");
    t.accent_text = QColor("#f2f6fb");
    t.selection = QColor("#283a52");
    t.selection_text = QColor("#eef3f9");
    break;

  case kOliveNord:
    t.name = "Nord";
    t.dark = true;
    t.window = QColor("#2e3440");
    t.surface = QColor("#353c4a");
    t.field = QColor("#272c36");
    t.border = QColor("#434c5e");
    t.hover = QColor("#3b4252");
    t.pressed = QColor("#242933");
    t.text = QColor("#d8dee9");
    t.disabled_text = QColor("#7d8799");
    t.accent = QColor("#88c0d0");
    t.accent_solid = QColor("#5e81ac");
    t.accent_text = QColor("#eceff4");
    t.selection = QColor("#3b4a60");
    t.selection_text = QColor("#eceff4");
    break;

  case kOliveForest:
    t.name = "Forest";
    t.dark = true;
    t.window = QColor("#18201b");
    t.surface = QColor("#202a23");
    t.field = QColor("#121813");
    t.border = QColor("#334235");
    t.hover = QColor("#2a372d");
    t.pressed = QColor("#111711");
    t.text = QColor("#dce5dc");
    t.disabled_text = QColor("#7e8f80");
    t.accent = QColor("#8fbf8a");
    t.accent_solid = QColor("#4f7f55");
    t.accent_text = QColor("#f3f8f1");
    t.selection = QColor("#2f4a36");
    t.selection_text = QColor("#eef4ec");
    break;

  case kOliveOcean:
    t.name = "Ocean";
    t.dark = true;
    t.window = QColor("#101c22");
    t.surface = QColor("#16272f");
    t.field = QColor("#0b151a");
    t.border = QColor("#28424e");
    t.hover = QColor("#1e3440");
    t.pressed = QColor("#091217");
    t.text = QColor("#d5e4ea");
    t.disabled_text = QColor("#708a96");
    t.accent = QColor("#66c2c9");
    t.accent_solid = QColor("#2c7a86");
    t.accent_text = QColor("#f0fafb");
    t.selection = QColor("#234b58");
    t.selection_text = QColor("#eaf6f8");
    break;

  case kOliveDusk:
    t.name = "Dusk";
    t.dark = true;
    t.window = QColor("#191622");
    t.surface = QColor("#221d30");
    t.field = QColor("#120f19");
    t.border = QColor("#3a3152");
    t.hover = QColor("#2c2540");
    t.pressed = QColor("#100d17");
    t.text = QColor("#e3ddf0");
    t.disabled_text = QColor("#857c9a");
    t.accent = QColor("#b39ddb");
    t.accent_solid = QColor("#6f5a9e");
    t.accent_text = QColor("#f7f3ff");
    t.selection = QColor("#3b315a");
    t.selection_text = QColor("#f3edff");
    break;

  case kOliveEmber:
    t.name = "Ember";
    t.dark = true;
    t.window = QColor("#211b17");
    t.surface = QColor("#2b231e");
    t.field = QColor("#17120f");
    t.border = QColor("#44362d");
    t.hover = QColor("#372c25");
    t.pressed = QColor("#15100d");
    t.text = QColor("#ebe0d5");
    t.disabled_text = QColor("#998a7d");
    t.accent = QColor("#e39a62");
    t.accent_solid = QColor("#a65f32");
    t.accent_text = QColor("#fff7ef");
    t.selection = QColor("#4d3323");
    t.selection_text = QColor("#fdf0e4");
    break;

  case kOliveWine:
    t.name = "Wine";
    t.dark = true;
    t.window = QColor("#21171c");
    t.surface = QColor("#2b1e25");
    t.field = QColor("#170f13");
    t.border = QColor("#46303b");
    t.hover = QColor("#39252f");
    t.pressed = QColor("#140d11");
    t.text = QColor("#eddde3");
    t.disabled_text = QColor("#9a808c");
    t.accent = QColor("#d98ca4");
    t.accent_solid = QColor("#8d4560");
    t.accent_text = QColor("#fff1f6");
    t.selection = QColor("#4d2b3a");
    t.selection_text = QColor("#fceaf1");
    break;

  case kOliveGraphite:
    t.name = "Graphite";
    t.dark = true;
    t.window = QColor("#1e1f21");
    t.surface = QColor("#28292c");
    t.field = QColor("#17181a");
    t.border = QColor("#3d3f43");
    t.hover = QColor("#333538");
    t.pressed = QColor("#151618");
    t.text = QColor("#e3e4e6");
    t.disabled_text = QColor("#87898d");
    t.accent = QColor("#b8c0cc");
    t.accent_solid = QColor("#606873");
    t.accent_text = QColor("#ffffff");
    t.selection = QColor("#3f454f");
    t.selection_text = QColor("#f2f4f7");
    break;

  case kOliveCobalt:
    t.name = "Cobalt";
    t.dark = true;
    t.window = QColor("#111a2b");
    t.surface = QColor("#18243a");
    t.field = QColor("#0c1422");
    t.border = QColor("#2b3e5f");
    t.hover = QColor("#223150");
    t.pressed = QColor("#0a101b");
    t.text = QColor("#d9e3f5");
    t.disabled_text = QColor("#7485a3");
    t.accent = QColor("#6fa8ff");
    t.accent_solid = QColor("#2f62b8");
    t.accent_text = QColor("#f4f8ff");
    t.selection = QColor("#243d66");
    t.selection_text = QColor("#ecf3ff");
    break;

  case kOliveSolarizedDark:
    t.name = "Solarized Dark";
    t.dark = true;
    t.window = QColor("#002b36");
    t.surface = QColor("#073642");
    t.field = QColor("#00212b");
    t.border = QColor("#0f4b58");
    t.hover = QColor("#0a4654");
    t.pressed = QColor("#001f27");
    t.text = QColor("#93a1a1");
    t.disabled_text = QColor("#586e75");
    t.accent = QColor("#2aa198");
    t.accent_solid = QColor("#268bd2");
    t.accent_text = QColor("#fdf6e3");
    t.selection = QColor("#0b5363");
    t.selection_text = QColor("#eee8d5");
    break;

  case kOliveSolarizedLight:
    t.name = "Solarized Light";
    t.dark = false;
    t.window = QColor("#eee8d5");
    t.surface = QColor("#fdf6e3");
    t.field = QColor("#fffbf0");
    t.border = QColor("#d3cdb8");
    t.hover = QColor("#e4dfcc");
    t.pressed = QColor("#d9d2bd");
    t.text = QColor("#073642");
    t.disabled_text = QColor("#93a1a1");
    t.accent = QColor("#268bd2");
    t.accent_solid = QColor("#2075b1");
    t.accent_text = QColor("#ffffff");
    t.selection = QColor("#cfe6f7");
    t.selection_text = QColor("#073642");
    break;

  case kOliveGruvboxDark:
    t.name = "Gruvbox Dark";
    t.dark = true;
    t.window = QColor("#282828");
    t.surface = QColor("#32302f");
    t.field = QColor("#1d2021");
    t.border = QColor("#504945");
    t.hover = QColor("#3c3836");
    t.pressed = QColor("#1b1b1b");
    t.text = QColor("#ebdbb2");
    t.disabled_text = QColor("#928374");
    t.accent = QColor("#fabd2f");
    t.accent_solid = QColor("#d79921");
    t.accent_text = QColor("#282828");
    t.selection = QColor("#504945");
    t.selection_text = QColor("#fbf1c7");
    break;

  case kOliveGruvboxLight:
    t.name = "Gruvbox Light";
    t.dark = false;
    t.window = QColor("#f2e5bc");
    t.surface = QColor("#fbf1c7");
    t.field = QColor("#fff7d6");
    t.border = QColor("#d5c4a1");
    t.hover = QColor("#ebddb2");
    t.pressed = QColor("#e0d0a4");
    t.text = QColor("#3c3836");
    t.disabled_text = QColor("#928374");
    t.accent = QColor("#af3a03");
    t.accent_solid = QColor("#9d0006");
    t.accent_text = QColor("#ffffff");
    t.selection = QColor("#e2cfa0");
    t.selection_text = QColor("#282828");
    break;

  case kOliveDracula:
    t.name = "Dracula";
    t.dark = true;
    t.window = QColor("#191a21");
    t.surface = QColor("#282a36");
    t.field = QColor("#1e1f29");
    t.border = QColor("#44475a");
    t.hover = QColor("#343746");
    t.pressed = QColor("#15161d");
    t.text = QColor("#f8f8f2");
    t.disabled_text = QColor("#6272a4");
    t.accent = QColor("#bd93f9");
    t.accent_solid = QColor("#7c5cc4");
    t.accent_text = QColor("#ffffff");
    t.selection = QColor("#44475a");
    t.selection_text = QColor("#f8f8f2");
    break;

  case kOliveTokyoNight:
    t.name = "Tokyo Night";
    t.dark = true;
    t.window = QColor("#16161e");
    t.surface = QColor("#1f2335");
    t.field = QColor("#13131a");
    t.border = QColor("#2f3549");
    t.hover = QColor("#292e42");
    t.pressed = QColor("#101014");
    t.text = QColor("#c0caf5");
    t.disabled_text = QColor("#565f89");
    t.accent = QColor("#7aa2f7");
    t.accent_solid = QColor("#3d59a1");
    t.accent_text = QColor("#f5f7ff");
    t.selection = QColor("#2e3c64");
    t.selection_text = QColor("#e6edff");
    break;

  case kOliveMonokai:
    t.name = "Monokai";
    t.dark = true;
    t.window = QColor("#1e1f1c");
    t.surface = QColor("#272822");
    t.field = QColor("#171814");
    t.border = QColor("#3e3d32");
    t.hover = QColor("#34352d");
    t.pressed = QColor("#141510");
    t.text = QColor("#f8f8f2");
    t.disabled_text = QColor("#75715e");
    t.accent = QColor("#a6e22e");
    t.accent_solid = QColor("#6f9a1e");
    t.accent_text = QColor("#141510");
    t.selection = QColor("#49483e");
    t.selection_text = QColor("#f8f8f2");
    break;

  case kOliveCatppuccinMocha:
    t.name = "Catppuccin Mocha";
    t.dark = true;
    t.window = QColor("#181825");
    t.surface = QColor("#1e1e2e");
    t.field = QColor("#11111b");
    t.border = QColor("#313244");
    t.hover = QColor("#2a2a3c");
    t.pressed = QColor("#0f0f17");
    t.text = QColor("#cdd6f4");
    t.disabled_text = QColor("#6c7086");
    t.accent = QColor("#89b4fa");
    t.accent_solid = QColor("#5a7fc7");
    t.accent_text = QColor("#11111b");
    t.selection = QColor("#45475a");
    t.selection_text = QColor("#f5e0dc");
    break;

  case kOliveCatppuccinLatte:
    t.name = "Catppuccin Latte";
    t.dark = false;
    t.window = QColor("#e6e9ef");
    t.surface = QColor("#eff1f5");
    t.field = QColor("#f7f8fa");
    t.border = QColor("#ccd0da");
    t.hover = QColor("#dce0e8");
    t.pressed = QColor("#d3d7e0");
    t.text = QColor("#4c4f69");
    t.disabled_text = QColor("#9ca0b0");
    t.accent = QColor("#1e66f5");
    t.accent_solid = QColor("#1a56cf");
    t.accent_text = QColor("#ffffff");
    t.selection = QColor("#bcc0cc");
    t.selection_text = QColor("#4c4f69");
    break;

  case kOliveRosePine:
    t.name = "Rose Pine";
    t.dark = true;
    t.window = QColor("#191724");
    t.surface = QColor("#1f1d2e");
    t.field = QColor("#151320");
    t.border = QColor("#403d52");
    t.hover = QColor("#2a273f");
    t.pressed = QColor("#13111d");
    t.text = QColor("#e0def4");
    t.disabled_text = QColor("#6e6a86");
    t.accent = QColor("#c4a7e7");
    t.accent_solid = QColor("#9072b8");
    t.accent_text = QColor("#191724");
    t.selection = QColor("#403d52");
    t.selection_text = QColor("#e0def4");
    break;

  case kOliveSand:
    t.name = "Sand";
    t.dark = false;
    t.window = QColor("#ece5d8");
    t.surface = QColor("#f6f0e5");
    t.field = QColor("#fffaf0");
    t.border = QColor("#d5c9b6");
    t.hover = QColor("#e3d9c8");
    t.pressed = QColor("#d8ccb9");
    t.text = QColor("#3b342b");
    t.disabled_text = QColor("#918575");
    t.accent = QColor("#b07d4f");
    t.accent_solid = QColor("#966338");
    t.accent_text = QColor("#ffffff");
    t.selection = QColor("#e6d4b8");
    t.selection_text = QColor("#2d261e");
    break;

  case kOliveMint:
    t.name = "Mint";
    t.dark = false;
    t.window = QColor("#e7f0ea");
    t.surface = QColor("#f2f8f4");
    t.field = QColor("#fbfffc");
    t.border = QColor("#c8dbcf");
    t.hover = QColor("#dbe9df");
    t.pressed = QColor("#d0e1d5");
    t.text = QColor("#23332a");
    t.disabled_text = QColor("#82968a");
    t.accent = QColor("#3f9a72");
    t.accent_solid = QColor("#2e7d5b");
    t.accent_text = QColor("#ffffff");
    t.selection = QColor("#c4e2d2");
    t.selection_text = QColor("#1d2c24");
    break;

  case kOliveLavender:
    t.name = "Lavender";
    t.dark = false;
    t.window = QColor("#ece9f5");
    t.surface = QColor("#f6f3fc");
    t.field = QColor("#fdfbff");
    t.border = QColor("#d4cce6");
    t.hover = QColor("#e2ddf0");
    t.pressed = QColor("#d8d2e8");
    t.text = QColor("#332d45");
    t.disabled_text = QColor("#938ba8");
    t.accent = QColor("#7d6bc4");
    t.accent_solid = QColor("#6351ad");
    t.accent_text = QColor("#ffffff");
    t.selection = QColor("#d8d0ef");
    t.selection_text = QColor("#282238");
    break;

  case kNativeLightIcons:
    t.name = "Native (Light Icons)";
    t.dark = true;
    // fall back to the default dark colours for icons
  case kOliveDefaultDark:
  default:
    // soft slate dark - the default look
    t.name = "Olive Dark";
    t.dark = true;
    t.window = QColor("#20242a");
    t.surface = QColor("#272c34");
    t.field = QColor("#1a1e23");
    t.border = QColor("#363d47");
    t.hover = QColor("#313842");
    t.pressed = QColor("#1b1f25");
    t.text = QColor("#dfe3e8");
    t.disabled_text = QColor("#7c848e");
    t.accent = QColor("#7aa2c8");
    t.accent_solid = QColor("#4f7fa8");
    t.accent_text = QColor("#f4f7fa");
    t.selection = QColor("#33495e");
    t.selection_text = QColor("#eef3f8");
    break;
  }

  return t;
}

olive::styling::Theme olive::styling::CurrentTheme()
{
  return GetTheme(olive::CurrentConfig.style);
}

QVector<olive::styling::Style> olive::styling::ColorwayStyles()
{
  QVector<Style> styles;
  styles << kOliveDefaultDark
         << kOliveDefaultLight
         << kOliveMidnight
         << kOliveNord
         << kOlivePaper
         << kOliveForest
         << kOliveOcean
         << kOliveDusk
         << kOliveEmber
         << kOliveWine
         << kOliveGraphite
         << kOliveCobalt
         << kOliveSolarizedDark
         << kOliveSolarizedLight
         << kOliveGruvboxDark
         << kOliveGruvboxLight
         << kOliveDracula
         << kOliveTokyoNight
         << kOliveMonokai
         << kOliveCatppuccinMocha
         << kOliveCatppuccinLatte
         << kOliveRosePine
         << kOliveSand
         << kOliveMint
         << kOliveLavender;
  return styles;
}

QPalette olive::styling::GetPalette(const Theme& t)
{
  QPalette p;
  p.setColor(QPalette::Window, t.window);
  p.setColor(QPalette::WindowText, t.text);
  p.setColor(QPalette::Base, t.field);
  p.setColor(QPalette::AlternateBase, t.surface);
  p.setColor(QPalette::ToolTipBase, t.surface);
  p.setColor(QPalette::ToolTipText, t.text);
  p.setColor(QPalette::Text, t.text);
  p.setColor(QPalette::Button, t.surface);
  p.setColor(QPalette::ButtonText, t.text);
  p.setColor(QPalette::BrightText, QColor(220, 80, 80));
  p.setColor(QPalette::Disabled, QPalette::WindowText, t.disabled_text);
  p.setColor(QPalette::Disabled, QPalette::Text, t.disabled_text);
  p.setColor(QPalette::Disabled, QPalette::ButtonText, t.disabled_text);
  p.setColor(QPalette::Disabled, QPalette::Base, t.window);
  p.setColor(QPalette::PlaceholderText, mix(t.disabled_text, t.field, 0.25));
  p.setColor(QPalette::Link, t.accent);
  p.setColor(QPalette::Highlight, t.accent_solid);
  p.setColor(QPalette::HighlightedText, t.accent_text);
  return p;
}

QString olive::styling::GetStyleSheet(const Theme& t)
{
  const QString arrow = t.dark ? ":/icons/chevron-down-dark.svg" : ":/icons/chevron-down-light.svg";
  const QColor handle = mix(t.border, t.text, 0.30);
  const QColor handle_hover = mix(t.border, t.text, 0.55);
  const QColor handle_pressed = mix(t.accent_solid, t.text, 0.15);
  const QColor title_color = mix(t.text, t.disabled_text, 0.28);
  const QColor input_hover = mix(t.border, t.accent, 0.45);
  const QColor splitter_hover = mix(t.border, t.accent, 0.40);
  const QColor row_alt = mix(t.window, t.surface, 0.35);

  QString sheet;

  // --- base containers ----------------------------------------------------
  sheet += QString(
    "QMainWindow, QDialog, QDockWidget { background: %1; color: %2; }"
    "QWidget#qt_scrollarea_viewport { background: %1; }"
    "QToolTip { background: %3; color: %2; border: 1px solid %4; border-radius: 5px; padding: 5px 8px; }"
    "QGroupBox { background: %3; border: 1px solid %4; border-radius: 9px; margin-top: 14px; padding: 12px 10px 10px 10px; }"
    "QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; left: 12px; padding: 0 6px; color: %5; font-weight: 600; }"
    "QStatusBar { background: %3; border-top: 1px solid %4; color: %6; padding: 2px 6px; }"
    "QStatusBar::item { border: none; }"
    ).arg(hex(t.window), hex(t.text), hex(t.surface), hex(t.border), hex(title_color), hex(t.disabled_text));

  // --- panels, docks and tabs --------------------------------------------
  sheet += QString(
    "QDockWidget::title { background: %1; padding: 9px 11px 8px 11px; color: %2; font-weight: 600;"
    "  border-bottom: 1px solid %3; border-top-left-radius: 7px; border-top-right-radius: 7px; }"
    "QTabBar::tab { background: transparent; color: %4; padding: 7px 14px; margin-right: 3px; border: none;"
    "  border-top-left-radius: 6px; border-top-right-radius: 6px; border-bottom: 2px solid transparent; }"
    "QTabBar::tab:hover { color: %5; background: %7; }"
    "QTabBar::tab:selected { color: %5; background: %1; border-bottom: 2px solid %6; }"
    "QTabWidget::pane { border: none; border-top: 1px solid %3; }"
    ).arg(hex(t.surface), hex(title_color), hex(t.border), hex(t.disabled_text), hex(t.text), hex(t.accent), hex(t.hover));

  // --- buttons ------------------------------------------------------------
  sheet += QString(
    "QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: 6px;"
    "  padding: 4px 11px; min-height: 16px; }"
    "QPushButton:hover { background: %4; border-color: %5; }"
    "QPushButton:pressed { background: %6; border-color: %5; }"
    "QPushButton:focus { border-color: %5; }"
    "QPushButton:checked { background: %7; border-color: %7; color: %8; }"
    "QPushButton:disabled { background: %1; color: %9; border-color: %3; }"
    "QPushButton:flat { background: transparent; border-color: transparent; }"
    "QPushButton:flat:hover { background: %4; }"
    "QToolButton { background: transparent; color: %2; border: 1px solid transparent; border-radius: 6px; padding: 5px; }"
    "QToolButton:hover { background: %4; border-color: %3; }"
    "QToolButton:pressed { background: %6; }"
    "QToolButton:checked { background: %7; border-color: %7; color: %8; }"
    ).arg(hex(t.surface), hex(t.text), hex(t.border), hex(t.hover), hex(t.accent),
          hex(t.pressed), hex(t.accent_solid), hex(t.accent_text), hex(t.disabled_text));

  // --- inputs -------------------------------------------------------------
  sheet += QString(
    "QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QAbstractSpinBox, QTextEdit, QPlainTextEdit {"
    "  background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 4px 8px;"
    "  selection-background-color: %4; selection-color: %5; }"
    "QLineEdit:hover, QComboBox:hover, QSpinBox:hover, QDoubleSpinBox:hover, QTextEdit:hover, QPlainTextEdit:hover {"
    "  border-color: %9; }"
    "QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QTextEdit:focus, QPlainTextEdit:focus {"
    "  border: 1px solid %6; }"
    "QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QTextEdit:disabled, QPlainTextEdit:disabled {"
    "  color: %7; background: %11; }"
    "QComboBox { padding-right: 22px; }"
    "QComboBox::drop-down { subcontrol-origin: padding; subcontrol-position: center right; width: 22px;"
    "  border: none; background: transparent; }"
    "QComboBox::down-arrow { image: url(%8); width: 10px; height: 10px; }"
    "QComboBox::down-arrow:disabled { image: none; }"
    "QAbstractSpinBox::up-button, QAbstractSpinBox::down-button { border: none; background: transparent; width: 18px;"
    "  border-radius: 3px; }"
    "QAbstractSpinBox::up-button:hover, QAbstractSpinBox::down-button:hover { background: %10; }"
    "QComboBox QAbstractItemView { background: %11; color: %2; border: 1px solid %3; border-radius: 6px;"
    "  padding: 5px; outline: 0; selection-background-color: %4; selection-color: %5; }"
    "QComboBox QAbstractItemView::item { padding: 5px 8px; border-radius: 4px; }"
    ).arg(hex(t.field), hex(t.text), hex(t.border), hex(t.selection), hex(t.selection_text),
          hex(t.accent), hex(t.disabled_text), arrow, hex(input_hover), hex(t.hover), hex(t.surface));

  // --- menus --------------------------------------------------------------
  sheet += QString(
    "QMenuBar { background: %1; color: %9; border-bottom: 1px solid %3; padding: 3px 6px; }"
    "QMenuBar::item { background: transparent; padding: 5px 11px; border-radius: 5px; }"
    "QMenuBar::item:selected { background: %4; color: %2; }"
    "QMenu { background: %5; color: %2; border: 1px solid %3; border-radius: 8px; padding: 6px; }"
    "QMenu::item { padding: 7px 30px 7px 22px; border-radius: 5px; background: transparent; }"
    "QMenu::item:selected { background: %6; color: %7; }"
    "QMenu::item:disabled { color: %8; }"
    "QMenu::separator { height: 1px; background: %3; margin: 5px 10px; }"
    ).arg(hex(t.window), hex(t.text), hex(t.border), hex(t.hover), hex(t.surface),
          hex(t.selection), hex(t.selection_text), hex(t.disabled_text), hex(title_color));

  // --- scrollbars and splitters ------------------------------------------
  sheet += QString(
    "QScrollBar:vertical { background: transparent; width: 11px; margin: 0; }"
    "QScrollBar::handle:vertical { background: %1; border-radius: 4px; min-height: 30px; margin: 2px; }"
    "QScrollBar::handle:vertical:hover { background: %2; }"
    "QScrollBar::handle:vertical:pressed { background: %3; }"
    "QScrollBar:horizontal { background: transparent; height: 11px; margin: 0; }"
    "QScrollBar::handle:horizontal { background: %1; border-radius: 4px; min-width: 30px; margin: 2px; }"
    "QScrollBar::handle:horizontal:hover { background: %2; }"
    "QScrollBar::handle:horizontal:pressed { background: %3; }"
    "QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }"
    "QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }"
    "QScrollBar::corner { background: transparent; }"
    "QSplitter::handle { background: transparent; }"
    "QSplitter::handle:hover { background: %4; }"
    ).arg(hex(handle), hex(handle_hover), hex(handle_pressed), hex(splitter_hover));

  // --- progress, checkboxes, radios, sliders ------------------------------
  sheet += QString(
    "QProgressBar { background: %1; border: 1px solid %2; border-radius: 6px; text-align: center;"
    "  min-height: 15px; color: %3; }"
    "QProgressBar::chunk { background: %4; border-radius: 5px; }"
    "QCheckBox, QRadioButton { spacing: 7px; color: %3; }"
    "QCheckBox::indicator { width: 15px; height: 15px; border: 1px solid %2; border-radius: 4px; background: %1; }"
    "QCheckBox::indicator:hover { border-color: %5; }"
    "QCheckBox::indicator:checked { background: %4; border-color: %4; image: url(:/icons/check.svg); }"
    "QRadioButton::indicator { width: 15px; height: 15px; border: 1px solid %2; border-radius: 8px; background: %1; }"
    "QRadioButton::indicator:hover { border-color: %5; }"
    "QRadioButton::indicator:checked { background: %4; border: 3px solid %1; }"
    "QSlider::groove:horizontal { height: 5px; background: %2; border-radius: 2px; }"
    "QSlider::sub-page:horizontal { background: %4; border-radius: 2px; }"
    "QSlider::handle:horizontal { width: 15px; margin: -6px 0; border-radius: 7px; background: %5; }"
    ).arg(hex(t.field), hex(t.border), hex(t.text), hex(t.accent_solid), hex(t.accent));

  // --- item views ---------------------------------------------------------
  sheet += QString(
    "QTreeView, QListView, QTableView { background: %1; color: %2; border: 1px solid %3;"
    "  border-radius: 7px; alternate-background-color: %4; outline: 0; }"
    "QTreeView::item, QListView::item, QTableView::item { padding: 5px 7px; border: none; border-radius: 4px; }"
    "QTreeView::item:hover, QListView::item:hover, QTableView::item:hover { background: %5; }"
    "QTreeView::item:selected, QListView::item:selected, QTableView::item:selected {"
    "  background: %6; color: %7; }"
    "QHeaderView { background: transparent; border: none; }"
    "QHeaderView::section { background: %9; color: %8; font-weight: 600; border: none; border-right: 1px solid %3;"
    "  border-bottom: 1px solid %3; padding: 6px 9px; }"
    ).arg(hex(t.field), hex(t.text), hex(t.border), hex(row_alt), hex(t.hover),
          hex(t.selection), hex(t.selection_text), hex(title_color), hex(t.surface));

  // --- toolbar icons and viewer footer -----------------------------------
  sheet += QString(
    "QWidget#project_toolbar { background: %1; border-bottom: 1px solid %2; }"
    "QWidget#timeline_toolbar { background: %1; border-right: 1px solid %2; }"
    "QWidget#viewerControls { background: %1; border-top: 1px solid %2; }"
    "QWidget#project_toolbar QPushButton, QWidget#timeline_toolbar QPushButton, QWidget#viewerControls QPushButton {"
    "  background: transparent; border: 1px solid transparent; border-radius: 6px; padding: 3px;"
    "  min-width: 26px; max-width: 26px; min-height: 26px; max-height: 26px; }"
    "QWidget#project_toolbar QPushButton:hover, QWidget#timeline_toolbar QPushButton:hover, QWidget#viewerControls QPushButton:hover {"
    "  background: %3; border-color: %2; }"
    "QWidget#project_toolbar QPushButton:pressed, QWidget#timeline_toolbar QPushButton:pressed, QWidget#viewerControls QPushButton:pressed {"
    "  background: %4; }"
    "QWidget#project_toolbar QPushButton:checked, QWidget#timeline_toolbar QPushButton:checked {"
    "  background: %5; border-color: %6; }"
    "QWidget#project_toolbar QPushButton:disabled, QWidget#timeline_toolbar QPushButton:disabled, QWidget#viewerControls QPushButton:disabled {"
    "  background: transparent; border-color: transparent; }"
    "QWidget#project_toolbar QLineEdit { padding: 4px 8px; min-height: 18px; }"
    "QPushButton#projectDirectoryUp { background: transparent; border: 1px solid transparent; border-radius: 6px; padding: 3px; }"
    "QPushButton#projectDirectoryUp:hover { background: %3; border-color: %2; }"
    "QWidget#viewerControls QPushButton#viewerPlayButton { min-width: 30px; max-width: 30px; background: %5; border-color: %6; }"
    "QWidget#viewerControls QPushButton#viewerPlayButton:hover { background: %3; border-color: %6; }"
    "QWidget#viewerControls QPushButton#previewQualityButton { min-width: 46px; max-width: 16777215px; padding: 3px 16px 3px 10px; }"
    "QLabel#viewerTimecode { color: %7; padding: 0 6px; }"
    ).arg(hex(t.surface), hex(t.border), hex(t.hover), hex(t.pressed), hex(t.selection),
          hex(t.accent), hex(title_color));

  // --- OlivePLUS panel specifics -----------------------------------------
  sheet += QString(
    "QWidget#veHeader, QWidget#aeHeader { background: %1; border: 1px solid %2; border-radius: 7px; }"
    "QWidget#veHeader QPushButton, QWidget#aeHeader QPushButton { background: transparent; border: 1px solid transparent;"
    "  padding: 3px 8px; min-height: 24px; }"
    "QWidget#veHeader QPushButton:hover, QWidget#aeHeader QPushButton:hover { background: %3; border-color: %2; }"
    "QWidget#effectUI QPushButton { padding: 1px 4px; min-height: 12px; }"
    "QWidget#effectUI QComboBox, QWidget#effectUI QLineEdit, QWidget#effectUI QTextEdit { padding: 1px 5px; }"
    "QLabel#effectsSectionLabel { color: %4; font-weight: 600; }"
    "QLabel#effectsEmptyHint { color: %5; padding: 18px 14px; background: %1; border: 1px dashed %2;"
    "  border-radius: 8px; margin: 8px; }"
    "QWidget#graphEditorHeader, QWidget#graphEditorValues { background: %1; border: 1px solid %2; border-radius: 7px; }"
    "QLabel#graphEditorTitle { color: %4; font-weight: 600; }"
    "QLabel#graphEditorStats, QLabel#graphEditorHint { color: %5; }"
    "QWidget#graphEditorToolbar QPushButton { padding: 4px 10px; min-height: 14px; }"
    "QPushButton#graphCurveToggle { padding: 0px; min-width: 20px; max-width: 20px; min-height: 20px;"
    "  max-height: 20px; border-radius: 4px; }"
    ).arg(hex(t.surface), hex(t.border), hex(t.hover), hex(t.text), hex(t.disabled_text));

  // --- OFX performance warning --------------------------------------------
  const QColor ofx_warning_color = t.dark ? QColor(245, 179, 66) : QColor(154, 85, 0);
  const QColor ofx_warning_bg = mix(t.surface, ofx_warning_color, 0.12);
  const QColor ofx_warning_border = mix(t.border, ofx_warning_color, 0.55);
  sheet += QString(
    "QLabel#ofxWarningLabel { color: %1; background: %2; border: 1px solid %3;"
    "  border-radius: 5px; padding: 4px 6px; }"
    ).arg(hex(ofx_warning_color), hex(ofx_warning_bg), hex(ofx_warning_border));

  // --- settings dialog sidebar --------------------------------------------
  sheet += QString(
    "QLabel#settingsNavTitle { color: %2; font-weight: 600; padding: 4px 6px; }"
    "QLabel#settingsHint { color: %7; }"
    "QListWidget#settingsNav { background: %1; color: %2; border: 1px solid %3;"
    "  border-radius: 8px; padding: 6px; outline: 0; }"
    "QListWidget#settingsNav::item { padding: 9px 10px; border-radius: 6px; margin: 2px 0; }"
    "QListWidget#settingsNav::item:hover { background: %4; }"
    "QListWidget#settingsNav::item:selected { background: %5; color: %6; }"
    ).arg(hex(t.surface), hex(t.text), hex(t.border), hex(t.hover),
          hex(t.selection), hex(t.selection_text), hex(t.disabled_text));

  return sheet;
}

QString olive::styling::GetFluentStyleSheet(bool dark)
{
  return GetStyleSheet(GetTheme(dark ? kOliveDefaultDark : kOliveDefaultLight));
}
