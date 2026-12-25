#ifndef MASKEFFECT_H
#define MASKEFFECT_H

#include <QMutex>
#include <QPainterPath>
#include <QVector>

#include "effects/effect.h"
#include "effects/fields/maskpathfield.h"

/**
 * @brief Alpha mask effect with an editable Bezier path or automatic subject detection
 *
 * The effect runs on the clip's source frame on the CPU before it is uploaded as a texture
 * (Effect::ImageFlag), so auto mode can inspect the actual pixels. Bezier mode keeps a closed
 * cubic path of normalized points; the points and their handles can be dragged in the viewer and
 * the path can be keyframed.
 *
 * Auto Subject mode analyses a downscaled copy of each frame: it builds a colour palette from the
 * border pixels, scores every pixel by distance from that background colour, local edge strength
 * and a centre bias, thresholds it (Otsu with the Sensitivity control), cleans the result with a
 * morphological close and hole fill, keeps the best centre-weighted connected component, and
 * optionally smooths it over time before feathering and upscaling it back onto the frame alpha.
 */
class MaskEffect : public Effect {
  Q_OBJECT
public:
  enum MaskMode {
    MASK_BEZIER,
    MASK_AUTO_SUBJECT
  };

  MaskEffect(Clip* c, const EffectMeta* em);

  void process_image(double timecode, uint8_t* input, uint8_t* output, int size,
                     int width, int height, int stride) override;
  void gizmo_draw(double timecode, GLTextureCoords& coords) override;
  void gizmo_move(EffectGizmo* gizmo, int x_movement, int y_movement, double timecode, bool done) override;
  bool are_gizmos_enabled() override;

private slots:
  void update_ui();
  void switch_to_bezier();

private:
  QPainterPath build_bezier_path(const QVector<MaskBezierPoint>& points, int width, int height) const;
  bool build_bezier_mask(double timecode, int width, int height, QVector<float>& mask,
                         int& mask_w, int& mask_h);
  bool build_auto_mask(double timecode, const uint8_t* input, int width, int height, int stride,
                       QVector<float>& mask, int& mask_w, int& mask_h);
  void apply_small_mask(uint8_t* output, int width, int height, int stride,
                        const QVector<float>& mask, int sw, int sh,
                        bool invert, double opacity, bool premultiplied) const;

  ComboField* mode_;
  MaskPathField* path_;
  BoolField* invert_;
  DoubleField* opacity_;
  DoubleField* feather_;
  DoubleField* sensitivity_;
  DoubleField* center_bias_;
  DoubleField* temporal_smoothing_;

  EffectGizmo* bezier_gizmo_;
  KeyframeDataChange* path_drag_change_;

  // Guards the auto mask state if two render threads use the same effect.
  QMutex process_mutex_;

  // Previous low-resolution auto mask for temporal smoothing (kept between frames).
  QVector<float> prev_auto_mask_;
  int prev_auto_w_;
  int prev_auto_h_;
  double prev_auto_time_;
};

#endif // MASKEFFECT_H
