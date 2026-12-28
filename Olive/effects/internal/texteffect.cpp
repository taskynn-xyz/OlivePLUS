/***

    Olive - Non-Linear Video Editor
    Copyright (C) 2019  Olive Team

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.

***/

#include "texteffect.h"

#include <QGridLayout>
#include <QLabel>
#include <QOpenGLTexture>
#include <QTextEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QColorDialog>
#include <QFontDatabase>
#include <QComboBox>
#include <QWidget>
#include <QtMath>
#include <QMenu>

#include "ui/labelslider.h"
#include "ui/collapsiblewidget.h"
#include "timeline/clip.h"
#include "timeline/sequence.h"
#include "ui/comboboxex.h"
#include "ui/colorbutton.h"
#include "ui/fontcombobox.h"
#include "ui/blur.h"
#include "global/config.h"
#include "effects/fields/variableaxesfield.h"
#include <QFontInfo>

TextEffect::TextEffect(Clip* c, const EffectMeta* em) :
  Effect(c, em)
{
  SetFlags(Effect::SuperimposeFlag);

  EffectRow* text_field = new EffectRow(this, tr("Text"));
  text_val = new StringField(text_field, "text", false);
  text_val->SetColumnSpan(2);

  EffectRow* font_row = new EffectRow(this, tr("Font"));
  set_font_combobox = new FontField(font_row, "font");
  set_font_combobox->SetColumnSpan(2);

  EffectRow* size_row = new EffectRow(this, tr("Size"));
  size_val = new DoubleField(size_row, "size");
  size_val->SetMinimum(0);
  size_val->SetColumnSpan(2);

  EffectRow* color_row = new EffectRow(this, tr("Color"));
  set_color_button = new ColorField(color_row, "color");
  set_color_button->SetColumnSpan(2);

  EffectRow* alignment_row = new EffectRow(this, tr("Alignment"));
  halign_field = new ComboField(alignment_row, "halign");
  halign_field->AddItem(tr("Left"), Qt::AlignLeft);
  halign_field->AddItem(tr("Center"), Qt::AlignHCenter);
  halign_field->AddItem(tr("Right"), Qt::AlignRight);
  halign_field->AddItem(tr("Justify"), Qt::AlignJustify);

  valign_field = new ComboField(alignment_row, "valign");
  valign_field->AddItem(tr("Top"), Qt::AlignTop);
  valign_field->AddItem(tr("Center"), Qt::AlignVCenter);
  valign_field->AddItem(tr("Bottom"), Qt::AlignBottom);

  EffectRow* word_wrap_row = new EffectRow(this, tr("Word Wrap"));
  word_wrap_field = new BoolField(word_wrap_row, "wordwrap");
  word_wrap_field->SetColumnSpan(2);

  EffectRow* padding_row = new EffectRow(this, tr("Padding"));
  padding_field = new DoubleField(padding_row, "padding");
  padding_field->SetColumnSpan(2);

  EffectRow* position_row = new EffectRow(this, tr("Position"));
  position_x = new DoubleField(position_row, "posx");
  position_y = new DoubleField(position_row, "posy");

  EffectRow* outline_row = new EffectRow(this, tr("Outline"));
  outline_bool = new BoolField(outline_row, "outline");
  outline_bool->SetColumnSpan(2);

  EffectRow* outline_color_row = new EffectRow(this, tr("Outline Color"));
  outline_color = new ColorField(outline_color_row, "outlinecolor");
  outline_color->SetColumnSpan(2);

  EffectRow* outline_width_row = new EffectRow(this, tr("Outline Width"));
  outline_width = new DoubleField(outline_width_row, "outlinewidth");
  outline_width->SetColumnSpan(2);
  outline_width->SetMinimum(0);

  EffectRow* shadow_row = new EffectRow(this, tr("Shadow"));
  shadow_bool = new BoolField(shadow_row, "shadow");
  shadow_bool->SetColumnSpan(2);

  EffectRow* shadow_color_row = new EffectRow(this, tr("Shadow Color"));
  shadow_color = new ColorField(shadow_color_row, "shadowcolor");
  shadow_color->SetColumnSpan(2);

  EffectRow* shadow_angle_row = new EffectRow(this, tr("Shadow Angle"));
  shadow_angle = new DoubleField(shadow_angle_row, "shadowangle");
  shadow_angle->SetColumnSpan(2);

  EffectRow* shadow_distance_row = new EffectRow(this, tr("Shadow Distance"));
  shadow_distance = new DoubleField(shadow_distance_row, "shadowdistance");
  shadow_distance->SetColumnSpan(2);
  shadow_distance->SetMinimum(0);

  EffectRow* shadow_softness_row = new EffectRow(this, tr("Shadow Softness"));
  shadow_softness = new DoubleField(shadow_softness_row, "shadowsoftness");
  shadow_softness->SetColumnSpan(2);
  shadow_softness->SetMinimum(0);

  EffectRow* shadow_opacity_row = new EffectRow(this, tr("Shadow Opacity"));
  shadow_opacity = new DoubleField(shadow_opacity_row, "shadowopacity");
  shadow_opacity->SetColumnSpan(2);
  shadow_opacity->SetMinimum(0);
  shadow_opacity->SetMaximum(100);

  size_val->SetDefault(48);
  text_val->SetValueAt(0, tr("Sample Text"));
  set_color_button->SetValueAt(0, QColor(Qt::white));
  halign_field->SetValueAt(0, Qt::AlignHCenter);
  valign_field->SetValueAt(0, Qt::AlignVCenter);
  word_wrap_field->SetValueAt(0, true);
  outline_color->SetValueAt(0, QColor(Qt::black));
  shadow_color->SetValueAt(0, QColor(Qt::black));
  shadow_angle->SetDefault(45);
  shadow_opacity->SetDefault(100);
  shadow_softness->SetDefault(5);
  shadow_distance->SetDefault(5);
  shadow_opacity->SetDefault(80);
  outline_width->SetDefault(20);

  // Variable font axes. Appended after the existing rows so saved projects still load by row position.
  EffectRow* variable_axes_row = new EffectRow(this, tr("Variable Axes"), true, false);
  variable_axes = new VariableAxesField(variable_axes_row, "variableaxes", set_font_combobox);
  variable_axes->SetColumnSpan(2);

  // Tracking is also appended at the end to keep saved project row positions unchanged.
  EffectRow* tracking_row = new EffectRow(this, tr("Tracking"));
  tracking_val = new DoubleField(tracking_row, "tracking");
  tracking_val->SetColumnSpan(2);
  tracking_val->SetDefault(0);

  outline_enable(false);
  shadow_enable(false);

  connect(shadow_bool, SIGNAL(Toggled(bool)), this, SLOT(shadow_enable(bool)));
  connect(outline_bool, SIGNAL(Toggled(bool)), this, SLOT(outline_enable(bool)));

  vertPath = "common.vert";
  fragPath = "dropshadow.frag";
}

void TextEffect::redraw(double timecode) {
  const double requested_size = size_val->GetDoubleAt(timecode);
  if (!qIsFinite(requested_size) || requested_size <= 0.0) {
    return;
  }

  QColor bkg = set_color_button->GetColorAt(timecode);
  bkg.setAlpha(0);
  img.fill(bkg);

  QPainterPath path;
  BuildTextPath(timecode, path);
  if (path.isEmpty()) {
    return;
  }
  RenderText(timecode, path);
}

void TextEffect::BuildTextPath(double timecode, QPainterPath& out_path) {
  const double requested_size = size_val->GetDoubleAt(timecode);
  if (!qIsFinite(requested_size) || requested_size <= 0.0) {
    return;
  }
  const double size_value = qMin(requested_size, 4096.0);

  const double padding_value = padding_field->GetDoubleAt(timecode);
  const int padding = qIsFinite(padding_value)
      ? qBound(-100000, qRound(padding_value), 100000) : 0;
  int width = img.width() - padding * 2;
  int height = img.height() - padding * 2;

  const double tracking_value = tracking_val->GetDoubleAt(timecode);
  const double tracking = qIsFinite(tracking_value)
      ? qBound(-10000.0, tracking_value, 10000.0) : 0.0;

  // set font
  const QString family = set_font_combobox->GetFontAt(timecode);
  font.setStyleHint(QFont::Helvetica, QFont::PreferAntialias);
  font.setFamily(family);
  font.setPointSize(qRound(size_value));
  QFontMetrics fm(font);

  // Use FreeType outlines when the selected variable font has non-default axis values. Qt 5's
  // public API cannot apply variation axes, so its normal text path cannot show them.
  bool use_variable_font = false;
  if (variable_axes->HasVariationAt(timecode)) {
    const double pixel_size = qBound(1, QFontInfo(font).pixelSize(), 16384);
    if (variable_renderer_.Load(family, pixel_size, variable_axes->GetAxisValuesAt(timecode))) {
      use_variable_font = true;
    }
  }

  struct QtTextLayout {
    QVector<QString> chars;
    QVector<double> x_offsets;
    double width;
    QtTextLayout() : width(0.0) {}
  };

  // Lay out a string one character at a time with the font's kerning and tracking. Negative
  // tracking closes the gaps between glyphs but is limited so glyphs do not overlap.
  auto qt_layout = [&](const QString& s) -> QtTextLayout {
    QtTextLayout layout;
    const QVector<uint> code_points = s.toUcs4();
    const int count = code_points.size();
    if (count <= 0) return layout;

    layout.chars.reserve(count);
    for (int c = 0; c < count; c++) {
      layout.chars.append(QString::fromUcs4(code_points.constData() + c, 1));
    }

    QVector<double> advances(count, 0.0);
    QVector<double> kerns(qMax(0, count - 1), 0.0);
    QVector<double> positions(count, 0.0);
    for (int c = 0; c < count; c++) {
      advances[c] = double(fm.width(layout.chars.at(c)));
    }
    for (int c = 0; c + 1 < count; c++) {
      const QString pair = layout.chars.at(c) + layout.chars.at(c + 1);
      const double kern = double(fm.width(pair)) - advances.at(c) - advances.at(c + 1);
      if (qIsFinite(kern)) kerns[c] = kern;
    }
    double pen = 0.0;
    for (int c = 0; c < count; c++) {
      if (c > 0) pen += kerns.at(c - 1);
      positions[c] = pen;
      pen += advances.at(c);
    }

    double effective_tracking = tracking;
    if (tracking < 0.0 && count > 1) {
      double limit = -1e18;
      bool have_pair = false;
      int previous_visible = -1;
      double previous_right = 0.0;
      for (int c = 0; c < count; c++) {
        QPainterPath glyph;
        glyph.addText(0, 0, font, layout.chars.at(c));
        const QRectF bounds = glyph.boundingRect();
        if (bounds.width() <= 0.0 || bounds.height() <= 0.0) continue;
        const double left = positions.at(c) + bounds.left();
        const double right = left + bounds.width();
        if (previous_visible >= 0) {
          const int gaps = c - previous_visible;
          const double gap = left - previous_right;
          const double pair_limit = (gap > 0.0) ? -gap / double(gaps) : 0.0;
          if (!have_pair || pair_limit > limit) limit = pair_limit;
          have_pair = true;
        }
        previous_visible = c;
        previous_right = right;
      }
      if (have_pair) effective_tracking = qMax(tracking, limit);
    }

    layout.x_offsets.resize(count);
    for (int c = 0; c < count; c++) {
      layout.x_offsets[c] = positions.at(c) + double(c) * effective_tracking;
    }
    layout.width = positions.at(count - 1) + advances.at(count - 1)
        + double(count - 1) * effective_tracking;
    return layout;
  };

  auto measure_text = [&](const QString& s) -> double {
    if (use_variable_font) return variable_renderer_.Advance(s, tracking);
    if (qFuzzyIsNull(tracking)) return double(fm.width(s));
    return qt_layout(s).width;
  };
  auto add_text_path = [&](QPainterPath& target, const QString& s, double x, double y) {
    if (use_variable_font) {
      target.addPath(variable_renderer_.PathForText(s, x, y, tracking));
    } else if (qFuzzyIsNull(tracking)) {
      target.addText(x, y, font, s);
    } else {
      const QtTextLayout layout = qt_layout(s);
      for (int c = 0; c < layout.chars.size(); c++) {
        target.addText(x + layout.x_offsets.at(c), y, font, layout.chars.at(c));
      }
    }
  };
  const double line_height = use_variable_font ? variable_renderer_.Height() : double(fm.height());
  const double line_ascent = use_variable_font ? variable_renderer_.Ascent() : double(fm.ascent());
  const double line_descent = use_variable_font ? variable_renderer_.Descent() : double(fm.descent());

  QStringList lines = text_val->GetStringAt(timecode).split('\n');

  // word wrap function
  if (word_wrap_field->GetBoolAt(timecode)) {
    for (int i=0;i<lines.size();i++) {
      QString s(lines.at(i));
      if (measure_text(s) > width) {
        int last_space_index = 0;
        for (int j=0;j<s.length();j++) {
          if (s.at(j) == ' ') {
            if (measure_text(s.left(j)) > width) {
              break;
            } else {
              last_space_index = j;
            }
          }
        }
        if (last_space_index > 0) {
          lines.insert(i+1, s.mid(last_space_index + 1));
          lines[i] = s.left(last_space_index);
        }
      }
    }
  }

  QPainterPath path;

  double text_height = line_height * lines.size();

  for (int i=0;i<lines.size();i++) {
    double text_x, text_y;

    switch (halign_field->GetValueAt(timecode).toInt()) {
    case Qt::AlignLeft: text_x = 0; break;
    case Qt::AlignRight: text_x = width - measure_text(lines.at(i)); break;
    case Qt::AlignJustify:
      // add spaces until the string is too big
      text_x = 0;
      {
        double current_width = measure_text(lines.at(i));
        if (width > 0 && qIsFinite(current_width) && current_width > 0.0) {
          int iterations = 0;
          while (current_width < width && iterations < 10000) {
            bool space = false;
            QString spaced(lines.at(i));
            for (int j = 0; j < spaced.length(); j++) {
              if (spaced.at(j) == ' ') {
                // insert a space
                spaced.insert(j, ' ');
                space = true;

                // scan to next non-space
                while (j < spaced.length() && spaced.at(j) == ' ') j++;
              }
            }
            if (!space) {
              break;
            }
            const double spaced_width = measure_text(spaced);
            if (!qIsFinite(spaced_width) || spaced_width > width
                || spaced_width <= current_width) {
              break;
            }
            lines[i] = spaced;
            current_width = spaced_width;
            iterations++;
          }
        }
      }
      break;
    case Qt::AlignHCenter:
    default:
      text_x = (width/2) - (measure_text(lines.at(i))/2);
      break;
    }

    switch (valign_field->GetValueAt(timecode).toInt()) {
    case Qt::AlignTop:
      text_y = (line_height*i) + line_ascent;
      break;
    case Qt::AlignBottom:
      text_y = (height - text_height - line_descent) + (line_height*(i+1));
      break;
    case Qt::AlignVCenter:
    default:
      text_y = ((height/2) - (text_height/2) - line_descent) + (line_height*(i+1));
      break;
    }

    add_text_path(path, lines.at(i), text_x, text_y);
  }

  const double pos_x = position_x->GetDoubleAt(timecode);
  const double pos_y = position_y->GetDoubleAt(timecode);
  path.translate((qIsFinite(pos_x) ? pos_x : 0.0) + padding,
                 (qIsFinite(pos_y) ? pos_y : 0.0) + padding);

  out_path = path;
}

void TextEffect::DrawTextShadow(double timecode, const QPainterPath& path) {
  DrawTextShadowTo(img, timecode, path);
}

void TextEffect::DrawTextShadowTo(QImage& target, double timecode, const QPainterPath& path) {
  if (!shadow_bool->GetBoolAt(timecode)) {
    return;
  }

  // calculate offset using distance and angle
  const double angle_value = shadow_angle->GetDoubleAt(timecode);
  const double angle = (qIsFinite(angle_value) ? angle_value : 0.0) * M_PI / 180.0;
  const double distance_value = shadow_distance->GetDoubleAt(timecode);
  const int max_dimension = qMax(1, qMax(target.width(), target.height()));
  const double distance = qIsFinite(distance_value)
      ? double(qFloor(qBound(-double(max_dimension), distance_value, double(max_dimension))))
      : 0.0;
  int shadow_x_offset = qRound(qCos(angle) * distance);
  int shadow_y_offset = qRound(qSin(angle) * distance);

  QPainterPath shadow_path(path);
  shadow_path.translate(shadow_x_offset, shadow_y_offset);

  QColor col = shadow_color->GetColorAt(timecode);
  const double opacity_value = shadow_opacity->GetDoubleAt(timecode);
  col.setAlphaF(qBound(0.0, (qIsFinite(opacity_value) ? opacity_value : 0.0) * 0.01, 1.0));

  QPainter p(&target);
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(Qt::NoPen);
  p.setBrush(col);
  p.drawPath(shadow_path);
  p.end();

  const double softness_value = shadow_softness->GetDoubleAt(timecode);
  const int blurSoftness = qIsFinite(softness_value)
      ? qBound(0, qFloor(qBound(0.0, softness_value, double(max_dimension))), max_dimension)
      : 0;
  if (blurSoftness > 0) {
    olive::ui::blur(target, target.rect(), blurSoftness, true);
  }
}

void TextEffect::DrawTextFace(double timecode, const QPainterPath& path) {
  QPainter p(&img);
  p.setRenderHint(QPainter::Antialiasing);

  // draw outline
  const double outline_value = outline_width->GetDoubleAt(timecode);
  const int max_outline = qMax(1, qMax(img.width(), img.height())) * 2;
  int outline_width_val = qIsFinite(outline_value)
      ? qBound(0, qCeil(qBound(0.0, outline_value, double(max_outline))), max_outline)
      : 0;
  if (outline_bool->GetBoolAt(timecode) && outline_width_val > 0) {
    QPen outline(outline_color->GetColorAt(timecode));
    outline.setWidth(outline_width_val);
    p.setPen(outline);
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
  }

  // draw "master" text
  p.setPen(Qt::NoPen);
  p.setBrush(set_color_button->GetColorAt(timecode));
  p.drawPath(path);
  p.end();
}

void TextEffect::RenderText(double timecode, const QPainterPath& path) {
  DrawTextShadow(timecode, path);
  DrawTextFace(timecode, path);
}

void TextEffect::shadow_enable(bool e) {
  shadow_color->SetEnabled(e);
  shadow_angle->SetEnabled(e);
  shadow_distance->SetEnabled(e);
  shadow_softness->SetEnabled(e);
  shadow_opacity->SetEnabled(e);
}

void TextEffect::outline_enable(bool e) {
  outline_color->SetEnabled(e);
  outline_width->SetEnabled(e);
}
