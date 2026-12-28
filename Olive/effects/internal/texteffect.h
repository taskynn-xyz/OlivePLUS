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

#ifndef TEXTEFFECT_H
#define TEXTEFFECT_H

#include "effects/effect.h"
#include "effects/variablefont.h"

#include <QFont>
#include <QImage>
#include <QPainterPath>

class VariableAxesField;

class TextEffect : public Effect {
  Q_OBJECT
public:
  TextEffect(Clip* c, const EffectMeta *em);
  void redraw(double timecode);
protected:
  void BuildTextPath(double timecode, QPainterPath& out_path);
  void DrawTextShadow(double timecode, const QPainterPath& path);
  void DrawTextShadowTo(QImage& target, double timecode, const QPainterPath& path);
  void DrawTextFace(double timecode, const QPainterPath& path);
  virtual void RenderText(double timecode, const QPainterPath& path);
private slots:
  void outline_enable(bool);
  void shadow_enable(bool);
protected:
  QFont font;

  StringField* text_val;
  DoubleField* size_val;
  ColorField* set_color_button;
  FontField* set_font_combobox;
  ComboField* halign_field;
  ComboField* valign_field;
  BoolField* word_wrap_field;
  DoubleField* padding_field;
  DoubleField* position_x;
  DoubleField* position_y;
  DoubleField* tracking_val;

  BoolField* outline_bool;
  DoubleField* outline_width;
  ColorField* outline_color;

  BoolField* shadow_bool;
  DoubleField* shadow_angle;
  DoubleField* shadow_distance;
  ColorField* shadow_color;
  DoubleField* shadow_softness;
  DoubleField* shadow_opacity;

  VariableAxesField* variable_axes;
  olive::variablefont::Renderer variable_renderer_;
};

#endif // TEXTEFFECT_H
