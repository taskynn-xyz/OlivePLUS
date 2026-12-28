#ifndef THREEDTRANSFORMEFFECT_H
#define THREEDTRANSFORMEFFECT_H

#include <QVector3D>

#include "effects/effect.h"
#include "motionblur.h"

class CameraEffect;

/**
 * @brief Scene matrix and camera needed to project a point through the 3D Transform
 *
 * Extruded Text reads this from the clip's 3D Transform so its real 3D mesh follows the same
 * Position, Rotation, Scale, Anchor Point, Perspective, parent chain and camera as a clip quad.
 * Local coordinates are in sequence pixels with the origin at the clip's centre, Z positive
 * towards the viewer.
 */
struct ThreeDMeshProjection {
  double scene[16];
  CameraEffect* camera;
  double camera_timecode;
  double own_camera_distance;
};

/**
 * @brief A perspective (3D) transform for clips
 *
 * Unlike the default Transform effect, this one rotates the clip in three dimensions and projects
 * it with a camera, so keyframing Y rotation gives the classic "card flip" motion-graphics move.
 * The compositor already draws clips as a single quad, so the projection is done on the CPU: each
 * corner is transformed and perspective-divided, and its texture coordinate carries the perspective
 * weight (GLTextureCoords::texture*Q) so the image is interpolated correctly across the quad.
 *
 * Motion blur runs as a post-transform pass on the transformed result in sequence space. Each
 * shutter sample has a projective homography (screen -> current transformed image), so the blur
 * follows the whole 3D motion, including rotation and perspective, instead of smearing the clip's
 * source plane before the transform.
 */
class ThreeDTransformEffect : public Effect {
  Q_OBJECT
public:
  ThreeDTransformEffect(Clip* c, const EffectMeta* em);

  void process_coords(double timecode, GLTextureCoords& coords, int data) override;

  /**
   * @brief Build the scene matrix and camera for a given clip time
   *
   * Returns FALSE if there is no clip to build a transform for.
   */
  bool BuildMeshProjection(double timecode, ThreeDMeshProjection* out);

  /**
   * @brief Read the shutter settings used for Extruded Text motion blur
   *
   * Returns FALSE when motion blur is disabled (shutter angle <= 0). The sample count is
   * clamped to the supported range.
   */
  bool GetMotionBlurSettings(double timecode, double* angle, double* phase, int* samples);

  /**
   * @brief Fill offsets with the sub-frame shutter sample times, in frames
   */
  bool GetMotionBlurOffsets(double timecode, QVector<double>& offsets);

  /**
   * @brief Project a point in local clip space (origin at the clip centre, Z towards the viewer)
   *
   * Writes screen coordinates in sequence pixels with the origin at the sequence centre and the
   * perspective weight in out_w. The weight is positive and larger when the point is closer.
   */
  static void ProjectMeshPoint(const ThreeDMeshProjection& projection,
                               double x, double y, double z,
                               double* out_x, double* out_y, double* out_w);

  // parenting: this clip's own scene-space transform, without any projection baked in
  bool GetTransformMatrix(double timecode, double* matrix) override;
  void process_shader(double timecode, GLTextureCoords& coords, int iteration) override;
  void startEffect() override;

protected:
  void refresh() override;

private:
  /**
   * @brief Project the media's four corners at a given time
   *
   * Fills the screen position (in sequence pixels, origin at the sequence centre) and the
   * perspective weight of each corner, in the order the compositor draws them: top left, top right,
   * bottom right, bottom left.
   */
  void Project(double timecode, double media_w, double media_h,
               double vertex_x[4], double vertex_y[4], double perspective[4]);

  /**
   * @brief Project the media's four corners to a 3x3 screen homography
   *
   * Maps media texture coordinates (0..1) to normalized sequence coordinates (0..1). Returns false
   * when the quad is edge-on to the camera and cannot be inverted.
   */
  bool ProjectiveMatrix(double timecode, double media_w, double media_h, double out_matrix[9]);

  void UpdateMotionBlur(double timecode);

  /**
   * @brief True when this clip also carries an enabled Extruded Text generator
   *
   * That generator builds a true 3D mesh and projects it with this effect's controls itself.
   * The clip quad must then stay flat, otherwise the projected image gets transformed twice.
   */
  bool HasExtrudedTextSibling() const;

  DoubleField* position_x;
  DoubleField* position_y;
  DoubleField* position_z;

  DoubleField* rotation_x;
  DoubleField* rotation_y;
  DoubleField* rotation_z;

  DoubleField* scale_field;
  DoubleField* distance_field;

  DoubleField* anchor_x;
  DoubleField* anchor_y;

  DoubleField* opacity_field;

  DoubleField* shutter_angle;
  DoubleField* shutter_phase;
  DoubleField* shutter_samples;

  QVector<QVector3D> blur_row0_;
  QVector<QVector3D> blur_row1_;
  QVector<QVector3D> blur_row2_;
};

#endif // THREEDTRANSFORMEFFECT_H
