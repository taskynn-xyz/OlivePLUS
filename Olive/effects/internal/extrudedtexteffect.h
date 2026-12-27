#ifndef EXTRUDEDTEXTEFFECT_H
#define EXTRUDEDTEXTEFFECT_H

#include <QVector>

#include "texteffect.h"

/**
 * @brief Text generator with a real extruded 3D mesh.
 *
 * Builds a front face, a back face and side walls for every glyph contour. The mesh is projected
 * through the clip's 3D Transform effect (Position, Rotation, Scale, Anchor Point, Perspective,
 * camera and 3D parents) and rasterized with a depth buffer, so rotating the text shows real
 * side walls, thickness and hidden surfaces instead of a flat card.
 *
 * Shares all text, font, alignment, outline and shadow controls with the Text generator.
 */
class ExtrudedTextEffect : public TextEffect {
  Q_OBJECT
public:
  ExtrudedTextEffect(Clip* c, const EffectMeta* em);

  bool HasExternalChange(double timecode) override;

protected:
  void RenderText(double timecode, const QPainterPath& path) override;

private:
  DoubleField* extrusion_depth_;
  DoubleField* extrusion_angle_;
  ColorField* extrusion_color_;
  DoubleField* bevel_size_;
  DoubleField* bevel_segments_;
  DoubleField* specular_;
  DoubleField* shininess_;

  QVector<double> external_signature_;
};

#endif // EXTRUDEDTEXTEFFECT_H
