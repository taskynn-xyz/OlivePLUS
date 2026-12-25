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
  const double size_value = qMin(requested_size, 4096.0);

  QColor bkg = set_color_button->GetColorAt(timecode);
  bkg.setAlpha(0);
  img.fill(bkg);

  QPainter p(&img);
  p.setRenderHint(QPainter::Antialiasing);
  const double padding_value = padding_field->GetDoubleAt(timecode);
  const int padding = qIsFinite(padding_value)
      ? qBound(-100000, qRound(padding_value), 100000) : 0;
  int width = img.width() - padding * 2;
  int height = img.height() - padding * 2;

  // set font
  const QString family = set_font_combobox->GetFontAt(timecode);
  font.setStyleHint(QFont::Helvetica, QFont::PreferAntialias);
  font.setFamily(family);
  font.setPointSize(qRound(size_value));
  p.setFont(font);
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

  auto measure_text = [&](const QString& s) -> double {
    return use_variable_font ? variable_renderer_.Advance(s) : double(fm.width(s));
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

    if (use_variable_font) {
      path.addPath(variable_renderer_.PathForText(lines.at(i), text_x, text_y));
    } else {
      path.addText(text_x, text_y, font, lines.at(i));
    }
  }

  const double pos_x = position_x->GetDoubleAt(timecode);
  const double pos_y = position_y->GetDoubleAt(timecode);
  path.translate((qIsFinite(pos_x) ? pos_x : 0.0) + padding,
                 (qIsFinite(pos_y) ? pos_y : 0.0) + padding);

  // draw software shadow
  if (shadow_bool->GetBoolAt(timecode)) {
    p.setPen(Qt::NoPen);

    // calculate offset using distance and angle
    const double angle_value = shadow_angle->GetDoubleAt(timecode);
    const double angle = (qIsFinite(angle_value) ? angle_value : 0.0) * M_PI / 180.0;
    const double distance_value = shadow_distance->GetDoubleAt(timecode);
    const int max_dimension = qMax(1, qMax(img.width(), img.height()));
    const double distance = qIsFinite(distance_value)
        ? double(qFloor(qBound(-double(max_dimension), distance_value, double(max_dimension))))
        : 0.0;
    int shadow_x_offset = qRound(qCos(angle) * distance);
    int shadow_y_offset = qRound(qSin(angle) * distance);

    QPainterPath shadow_path(path);
    shadow_path.translate(shadow_x_offset, shadow_y_offset);

    QColor col = shadow_color->GetColorAt(timecode);
    col.setAlpha(0);
    img.fill(col);

    const double opacity_value = shadow_opacity->GetDoubleAt(timecode);
    col.setAlphaF(qBound(0.0, (qIsFinite(opacity_value) ? opacity_value : 0.0) * 0.01, 1.0));
    p.setBrush(col);
    p.drawPath(shadow_path);

    const double softness_value = shadow_softness->GetDoubleAt(timecode);
    const int blurSoftness = qIsFinite(softness_value)
        ? qBound(0, qFloor(qBound(0.0, softness_value, double(max_dimension))), max_dimension)
        : 0;
    if (blurSoftness > 0) olive::ui::blur(img, img.rect(), blurSoftness, true);
  }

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
