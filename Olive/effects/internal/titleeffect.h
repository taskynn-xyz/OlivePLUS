#ifndef TITLETEFFECT_H
#define TITLETEFFECT_H

#include <QPainterPath>

#include "richtexteffect.h"
#include "effects/variablefont.h"

class VariableAxesField;

/**
 * @brief A text generator for titles, with its formatting in the effect panel
 *
 * This is the title generator the Timeline's "Title" command uses. It renders exactly like the Rich
 * Text effect (same text field, gradient, outline and shadow) but exposes Font, Size, Bold, Italic
 * and Color as effect fields and forces them onto the text before rendering. That makes the font in
 * the panel authoritative: it cannot be lost to whatever the stored HTML happens to carry.
 */
class TitleEffect : public RichTextEffect {
  Q_OBJECT
public:
  TitleEffect(Clip* c, const EffectMeta* em);
  void redraw(double timecode);

protected:
  void PrepareDocument(QTextDocument& doc, double timecode) override;
  virtual void RenderTitlePath(const QPainterPath& path, double timecode, const QPoint& offset);
  QColor TitleColor(double timecode);

private:
  FontField* font_field;
  DoubleField* size_field;
  BoolField* bold_field;
  BoolField* italic_field;
  ColorField* color_field;

  VariableAxesField* variable_axes;
  olive::variablefont::Renderer variable_renderer_;
};

#endif // TITLETEFFECT_H
