#include "threedtransform.h"

#include <QtMath>

#include "timeline/clip.h"
#include "timeline/sequence.h"
#include "global/math.h"
#include "rendering/renderfunctions.h"
#include "cameraeffect.h"

namespace {

// Must match MAX_SAMPLES in motionblur3d.frag
const int kMaxBlurSamples = 64;

// Row-major 3x3 homography helpers.

// Builds the homography that maps the unit square (0,0), (1,0), (1,1), (0,1) to the given quad.
bool SquareToQuad(const double x[4], const double y[4], double out[9]) {
  const double dx1 = x[1] - x[2];
  const double dx2 = x[3] - x[2];
  const double dx3 = x[0] - x[1] + x[2] - x[3];
  const double dy1 = y[1] - y[2];
  const double dy2 = y[3] - y[2];
  const double dy3 = y[0] - y[1] + y[2] - y[3];

  const double den = (dx1 * dy2) - (dx2 * dy1);
  if (qAbs(den) < 1e-12) {
    return false;
  }

  const double g = ((dx3 * dy2) - (dx2 * dy3)) / den;
  const double h = ((dx1 * dy3) - (dx3 * dy1)) / den;

  out[0] = x[1] - x[0] + (g * x[1]);
  out[1] = x[3] - x[0] + (h * x[3]);
  out[2] = x[0];
  out[3] = y[1] - y[0] + (g * y[1]);
  out[4] = y[3] - y[0] + (h * y[3]);
  out[5] = y[0];
  out[6] = g;
  out[7] = h;
  out[8] = 1.0;
  return true;
}

bool Invert3x3(const double m[9], double out[9]) {
  const double c00 = (m[4] * m[8]) - (m[5] * m[7]);
  const double c01 = -((m[3] * m[8]) - (m[5] * m[6]));
  const double c02 = (m[3] * m[7]) - (m[4] * m[6]);
  const double det = (m[0] * c00) + (m[1] * c01) + (m[2] * c02);
  if (qAbs(det) < 1e-15) {
    return false;
  }
  const double inv_det = 1.0 / det;

  out[0] = c00 * inv_det;
  out[1] = ((m[2] * m[7]) - (m[1] * m[8])) * inv_det;
  out[2] = ((m[1] * m[5]) - (m[2] * m[4])) * inv_det;
  out[3] = c01 * inv_det;
  out[4] = ((m[0] * m[8]) - (m[2] * m[6])) * inv_det;
  out[5] = ((m[2] * m[3]) - (m[0] * m[5])) * inv_det;
  out[6] = c02 * inv_det;
  out[7] = ((m[1] * m[6]) - (m[0] * m[7])) * inv_det;
  out[8] = ((m[0] * m[4]) - (m[1] * m[3])) * inv_det;
  return true;
}

void Multiply3x3(const double a[9], const double b[9], double out[9]) {
  for (int r = 0; r < 3; r++) {
    for (int c = 0; c < 3; c++) {
      out[r * 3 + c] = (a[r * 3] * b[c])
          + (a[r * 3 + 1] * b[3 + c])
          + (a[r * 3 + 2] * b[6 + c]);
    }
  }
}

void NormalizeHomography(double m[9]) {
  double scale = 0.0;
  for (int i = 0; i < 9; i++) {
    scale = qMax(scale, qAbs(m[i]));
  }
  if (scale > 1e-15) {
    for (int i = 0; i < 9; i++) {
      m[i] /= scale;
    }
  }
}

bool HomographyIsIdentity(const double m[9]) {
  // Compare where a few screen points map to; this ignores the arbitrary overall scale of a
  // homography matrix.
  const double test_x[5] = { 0.5, 0.25, 0.75, 0.25, 0.75 };
  const double test_y[5] = { 0.5, 0.25, 0.25, 0.75, 0.75 };
  for (int i = 0; i < 5; i++) {
    const double x = m[0] * test_x[i] + m[1] * test_y[i] + m[2];
    const double y = m[3] * test_x[i] + m[4] * test_y[i] + m[5];
    const double w = m[6] * test_x[i] + m[7] * test_y[i] + m[8];
    if (qAbs(w) < 1e-12) {
      return false;
    }
    if (qAbs(x / w - test_x[i]) > 1e-6 || qAbs(y / w - test_y[i]) > 1e-6) {
      return false;
    }
  }
  return true;
}

}

ThreeDTransformEffect::ThreeDTransformEffect(Clip* c, const EffectMeta* em) : Effect(c, em) {
  SetFlags(Effect::CoordsFlag);

  // Post-transform shader used for the 3D motion blur pass. The shader flag itself is only set on
  // frames that need the pass, see UpdateMotionBlur().
  vertPath = "motionblur/motionblur3d.vert";
  fragPath = "motionblur/motionblur3d.frag";

  EffectRow* position_row = new EffectRow(this, tr("Position"));

  position_x = new DoubleField(position_row, "posx");
  position_y = new DoubleField(position_row, "posy");
  position_z = new DoubleField(position_row, "posz");

  EffectRow* rotation_row = new EffectRow(this, tr("Rotation"));

  rotation_x = new DoubleField(rotation_row, "rotx");
  rotation_y = new DoubleField(rotation_row, "roty");
  rotation_z = new DoubleField(rotation_row, "rotz");

  EffectRow* scale_row = new EffectRow(this, tr("Scale"));
  scale_field = new DoubleField(scale_row, "scale");
  scale_field->SetMinimum(0);

  EffectRow* distance_row = new EffectRow(this, tr("Perspective"));
  distance_field = new DoubleField(distance_row, "distance");
  distance_field->SetMinimum(1);
  // camera distance in pixels: smaller values give a stronger, more dramatic perspective; larger
  // values look almost orthographic

  EffectRow* anchor_row = new EffectRow(this, tr("Anchor Point"));
  anchor_x = new DoubleField(anchor_row, "anchorx");
  anchor_y = new DoubleField(anchor_row, "anchory");

  EffectRow* opacity_row = new EffectRow(this, tr("Opacity"));
  opacity_field = new DoubleField(opacity_row, "opacity");
  opacity_field->SetMinimum(0);
  opacity_field->SetMaximum(100);

  // Motion blur rows. These MUST stay after the existing rows: saved projects match rows by position.
  EffectRow* shutter_angle_row = new EffectRow(this, tr("Shutter Angle"));
  shutter_angle = new DoubleField(shutter_angle_row, "shutterangle");
  shutter_angle->SetMinimum(0);
  shutter_angle->SetMaximum(720);

  EffectRow* shutter_phase_row = new EffectRow(this, tr("Shutter Phase"));
  shutter_phase = new DoubleField(shutter_phase_row, "shutterphase");
  shutter_phase->SetMinimum(-360);
  shutter_phase->SetMaximum(360);

  EffectRow* shutter_samples_row = new EffectRow(this, tr("Blur Samples"));
  shutter_samples = new DoubleField(shutter_samples_row, "shuttersamples");
  shutter_samples->SetMinimum(1);
  shutter_samples->SetMaximum(kMaxBlurSamples);

  // defaults: centred on the sequence, facing the camera
  position_z->SetDefault(0);
  rotation_x->SetDefault(0);
  rotation_y->SetDefault(0);
  rotation_z->SetDefault(0);
  scale_field->SetDefault(100);
  distance_field->SetDefault(2000);
  anchor_x->SetDefault(0);
  anchor_y->SetDefault(0);
  opacity_field->SetDefault(100);
  shutter_angle->SetDefault(180); // 0 disables motion blur
  shutter_phase->SetDefault(0);   // 0 = exposure centred on the frame
  shutter_samples->SetDefault(16);

  refresh();
}

void ThreeDTransformEffect::refresh() {
  if (parent_clip != nullptr && parent_clip->sequence != nullptr) {
    position_x->SetDefault(parent_clip->sequence->width / 2);
    position_y->SetDefault(parent_clip->sequence->height / 2);
  }
}

bool ThreeDTransformEffect::BuildMeshProjection(double timecode, ThreeDMeshProjection* out) {
  if (out == nullptr) {
    return false;
  }
  Clip* c = parent_clip;
  if (c == nullptr) {
    return false;
  }

  const double anchor_x_value = anchor_x->GetDoubleAt(timecode);
  const double anchor_y_value = anchor_y->GetDoubleAt(timecode);
  const double scale_value = scale_field->GetDoubleAt(timecode) * 0.01;

  // Position is in sequence pixels with the sequence centre as the origin, exactly like the default
  // Transform effect, so the two effects can be swapped without the clip jumping.
  double translate_x = 0;
  double translate_y = 0;
  if (c->sequence != nullptr) {
    translate_x = position_x->GetDoubleAt(timecode) - (c->sequence->width / 2.0);
    translate_y = position_y->GetDoubleAt(timecode) - (c->sequence->height / 2.0);
  }
  const double translate_z = position_z->GetDoubleAt(timecode);

  // Parenting happens here, in scene space. A 3D null contributes its real 3D transform, so its
  // child is actually rotated, moved and scaled in depth instead of being given a flat matrix.
  const double playhead = c->sequence != nullptr
      ? double(c->timeline_in(true)) - double(c->clip_in(true))
        + (timecode * c->sequence->frame_rate)
      : 0.0;

  double parent_matrix[16];
  bool used_3d_parent = false;
  const bool has_parent = build_parent_matrix(c, playhead, parent_matrix, true, &used_3d_parent);

  // This clip's own transform, as a matrix so the parent chain can be composed onto it. With no 3D
  // parent the order is translate, Y/X/Z rotation, scale, then the anchor offset, so rotation and
  // scale happen around the layer's own centre (anchor-relative, as before).
  //
  // Under a 3D null the rotation and scale are applied *before* the layer's position instead: the
  // null's centre is the origin of this parent space, so the layer now turns around the null rather
  // than around itself. That is what makes a group of parented layers orbit and scale as one object
  // instead of every layer spinning in place.
  double local[16];
  mat4_identity(local);
  if (used_3d_parent) {
    mat4_rotate_y(local, rotation_y->GetDoubleAt(timecode));
    mat4_rotate_x(local, rotation_x->GetDoubleAt(timecode));
    mat4_rotate_z(local, rotation_z->GetDoubleAt(timecode));
    mat4_scale(local, scale_value, scale_value);
    mat4_translate(local, translate_x, translate_y, translate_z);
    mat4_translate(local, -anchor_x_value, -anchor_y_value, 0);
  } else {
    mat4_translate(local, translate_x, translate_y, translate_z);
    mat4_rotate_y(local, rotation_y->GetDoubleAt(timecode));
    mat4_rotate_x(local, rotation_x->GetDoubleAt(timecode));
    mat4_rotate_z(local, rotation_z->GetDoubleAt(timecode));
    mat4_scale(local, scale_value, scale_value);
    mat4_translate(local, -anchor_x_value, -anchor_y_value, 0);
  }

  // Where the layer actually sits normally comes from its flat Transform effect, which the compositor
  // applies through the modelview *after* the 3D projection. That offset would then never take part in
  // the parent's rotation, so rotating a null would spin the layer around its own centre and only
  // afterwards move it in screen space. Folding the flat matrix into the scene matrix places the layer
  // before the parent chain is applied, so the null's own centre is the pivot it turns around.
  double placement[16];
  if (build_clip_flat_matrix(c, timecode, placement)) {
    double composed[16];
    mat4_multiply(placement, local, composed);
    for (int i = 0; i < 16; i++) {
      local[i] = composed[i];
    }
  }

  double scene[16];
  if (has_parent) {
    mat4_multiply(parent_matrix, local, scene);
  } else {
    for (int i = 0; i < 16; i++) {
      scene[i] = local[i];
    }
  }

  for (int i = 0; i < 16; i++) {
    out->scene[i] = scene[i];
  }

  // A camera layer in the same sequence replaces the effect's own Perspective distance. Clips
  // without a 3D Transform never get here, so a camera only acts on 3D layers.
  Clip* camera_clip = c->sequence != nullptr ? camera::ActiveCamera(c->sequence, qRound(playhead))
                                             : nullptr;
  out->camera = camera::EffectOf(camera_clip);
  out->camera_timecode = 0.0;
  if (out->camera != nullptr && camera_clip->sequence != nullptr) {
    out->camera_timecode = (qMax(0.0, playhead - double(camera_clip->timeline_in(true)))
                            + double(camera_clip->clip_in(true))) / camera_clip->sequence->frame_rate;
  }

  out->own_camera_distance = qMax(1.0, distance_field->GetDoubleAt(timecode));
  return true;
}

void ThreeDTransformEffect::ProjectMeshPoint(const ThreeDMeshProjection& projection,
                                             double x, double y, double z,
                                             double* out_x, double* out_y, double* out_w) {
  double scene_x, scene_y, scene_z;
  mat4_transform_point_3d(projection.scene, x, y, z, &scene_x, &scene_y, &scene_z);

  if (projection.camera != nullptr) {
    projection.camera->ProjectPoint(projection.camera_timecode, scene_x, scene_y, scene_z,
                                    out_x, out_y, out_w);
  } else {
    // No camera layer: the effect's own perspective, a camera on the Z axis looking at the plane.
    double denominator = projection.own_camera_distance - scene_z;
    if (denominator < 1.0) {
      denominator = 1.0;
    }
    const double perspective = projection.own_camera_distance / denominator;
    *out_x = scene_x * perspective;
    *out_y = scene_y * perspective;
    *out_w = perspective;
  }
}

void ThreeDTransformEffect::Project(double timecode, double media_w, double media_h,
                                    double vertex_x[4], double vertex_y[4],
                                    double perspective[4]) {
  ThreeDMeshProjection projection;
  mat4_identity(projection.scene);
  projection.camera = nullptr;
  projection.camera_timecode = 0.0;
  projection.own_camera_distance = 2000.0;
  BuildMeshProjection(timecode, &projection);

  const double half_w = media_w / 2.0;
  const double half_h = media_h / 2.0;

  // Corner order must match the order compose_sequence() draws them in (clockwise from top left).
  const double corner_x[4] = { -half_w, half_w, half_w, -half_w };
  const double corner_y[4] = { -half_h, -half_h, half_h, half_h };

  for (int i = 0; i < 4; i++) {
    ProjectMeshPoint(projection, corner_x[i], corner_y[i], 0.0,
                     &vertex_x[i], &vertex_y[i], &perspective[i]);
  }
}

bool ThreeDTransformEffect::HasExtrudedTextSibling() const {
  Clip* c = parent_clip;
  if (c == nullptr) {
    return false;
  }

  for (int i=0;i<c->effects.size();i++) {
    Effect* e = c->effects.at(i).get();
    if (e != nullptr && e != this && e->IsEnabled() && e->meta != nullptr
        && e->meta->internal == EFFECT_INTERNAL_EXTRUDED_TEXT) {
      return true;
    }
  }
  return false;
}

void ThreeDTransformEffect::process_coords(double timecode, GLTextureCoords& coords, int) {
  Clip* c = parent_clip;

  const double media_w = c->media_width();
  const double media_h = c->media_height();

  if (media_w <= 0 || media_h <= 0) {
    return;
  }

  if (HasExtrudedTextSibling()) {
    // Extruded Text builds a real 3D mesh and projects it with this effect's controls itself.
    // Keep the clip quad flat so the projected image is not transformed a second time, and turn
    // off the 3D motion-blur pass because it maps the flat clip quad, not the mesh.
    const int half_w = qRound(media_w / 2.0);
    const int half_h = qRound(media_h / 2.0);
    coords.vertexTopLeftX = coords.vertexBottomLeftX = -half_w;
    coords.vertexTopLeftY = coords.vertexTopRightY = -half_h;
    coords.vertexTopRightX = coords.vertexBottomRightX = half_w;
    coords.vertexBottomLeftY = coords.vertexBottomRightY = half_h;
    coords.textureTopLeftX = coords.textureBottomLeftX = 0.0f;
    coords.textureTopLeftY = coords.textureTopRightY = 0.0f;
    coords.textureTopRightX = coords.textureBottomRightX = 1.0f;
    coords.textureBottomLeftY = coords.textureBottomRightY = 1.0f;
    coords.textureTopLeftQ = coords.textureTopRightQ = 1.0f;
    coords.textureBottomRightQ = coords.textureBottomLeftQ = 1.0f;
    coords.opacity *= float(opacity_field->GetDoubleAt(timecode) * 0.01);
    SetFlags(Effect::CoordsFlag);
    return;
  }

  // decide whether this frame needs the motion blur pass (runs before the shader flag is checked)
  UpdateMotionBlur(timecode);

  double vertex_x[4];
  double vertex_y[4];
  double perspective[4];
  Project(timecode, media_w, media_h, vertex_x, vertex_y, perspective);

  const double corner_u[4] = { 0.0, 1.0, 1.0, 0.0 };
  const double corner_v[4] = { 0.0, 0.0, 1.0, 1.0 };

  int* out_x[4] = { &coords.vertexTopLeftX, &coords.vertexTopRightX,
                    &coords.vertexBottomRightX, &coords.vertexBottomLeftX };
  int* out_y[4] = { &coords.vertexTopLeftY, &coords.vertexTopRightY,
                    &coords.vertexBottomRightY, &coords.vertexBottomLeftY };
  float* tex_u[4] = { &coords.textureTopLeftX, &coords.textureTopRightX,
                      &coords.textureBottomRightX, &coords.textureBottomLeftX };
  float* tex_v[4] = { &coords.textureTopLeftY, &coords.textureTopRightY,
                      &coords.textureBottomRightY, &coords.textureBottomLeftY };
  float* tex_q[4] = { &coords.textureTopLeftQ, &coords.textureTopRightQ,
                      &coords.textureBottomRightQ, &coords.textureBottomLeftQ };

  for (int i = 0; i < 4; i++) {
    *out_x[i] = qRound(vertex_x[i]);
    *out_y[i] = qRound(vertex_y[i]);

    // projective texture coordinates: the hardware divides by Q, which reproduces the correct
    // perspective interpolation across the quad
    *tex_u[i] = float(corner_u[i] * perspective[i]);
    *tex_v[i] = float(corner_v[i] * perspective[i]);
    *tex_q[i] = float(perspective[i]);
  }

  coords.opacity *= float(opacity_field->GetDoubleAt(timecode) * 0.01);
}

bool ThreeDTransformEffect::GetTransformMatrix(double timecode, double* matrix) {
  Clip* c = parent_clip;
  if (c == nullptr || c->sequence == nullptr) {
    return false;
  }

  const double scale_value = scale_field->GetDoubleAt(timecode) * 0.01;

  // Position is in sequence pixels with the sequence centre as the origin.
  const double translate_x = position_x->GetDoubleAt(timecode) - (c->sequence->width / 2.0);
  const double translate_y = position_y->GetDoubleAt(timecode) - (c->sequence->height / 2.0);
  const double translate_z = position_z->GetDoubleAt(timecode);

  // Same rotation order as Project(): Z, then X, then Y.
  mat4_identity(matrix);
  mat4_translate(matrix, translate_x, translate_y, translate_z);
  mat4_rotate_y(matrix, rotation_y->GetDoubleAt(timecode));
  mat4_rotate_x(matrix, rotation_x->GetDoubleAt(timecode));
  mat4_rotate_z(matrix, rotation_z->GetDoubleAt(timecode));
  mat4_scale(matrix, scale_value, scale_value);

  // This is the clip's pure scene-space transform: no perspective is folded in. A parented child
  // composes it in 3D and projects the result with the camera, so nothing has to be faked here.
  mat4_translate(matrix, -anchor_x->GetDoubleAt(timecode), -anchor_y->GetDoubleAt(timecode), 0);

  // Same as Project(): the layer's flat Transform placement belongs inside the scene matrix, so a
  // child of this layer follows where it really sits (build_parent_matrix() skips that flat effect
  // for a parent that has a 3D Transform, so it is only counted here).
  double placement[16];
  if (build_clip_flat_matrix(c, timecode, placement)) {
    double composed[16];
    mat4_multiply(placement, matrix, composed);
    for (int i = 0; i < 16; i++) {
      matrix[i] = composed[i];
    }
  }

  return true;
}

bool ThreeDTransformEffect::ProjectiveMatrix(double timecode, double media_w, double media_h,
                                             double out_matrix[9]) {
  Clip* c = parent_clip;
  if (c == nullptr || c->sequence == nullptr) {
    return false;
  }

  const double seq_w = c->sequence->width;
  const double seq_h = c->sequence->height;
  if (seq_w <= 0 || seq_h <= 0) {
    return false;
  }

  double vertex_x[4];
  double vertex_y[4];
  double perspective[4];
  Project(timecode, media_w, media_h, vertex_x, vertex_y, perspective);

  // Normalized sequence coordinates matching the sequence-space render target.
  double screen_x[4];
  double screen_y[4];
  for (int i = 0; i < 4; i++) {
    screen_x[i] = (vertex_x[i] + (seq_w * 0.5)) / seq_w;
    screen_y[i] = (vertex_y[i] + (seq_h * 0.5)) / seq_h;
  }

  return SquareToQuad(screen_x, screen_y, out_matrix);
}

bool ThreeDTransformEffect::GetMotionBlurSettings(double timecode, double* angle, double* phase, int* samples) {
  const bool has_clip = (parent_clip != nullptr);
  double angle_value = has_clip ? shutter_angle->GetDoubleAt(timecode) : 0.0;
  double phase_value = has_clip ? shutter_phase->GetDoubleAt(timecode) : 0.0;
  const double samples_value = has_clip ? shutter_samples->GetDoubleAt(timecode) : 1.0;

  if (!qIsFinite(angle_value)) angle_value = 0.0;
  if (!qIsFinite(phase_value)) phase_value = 0.0;
  const int sample_count = qIsFinite(samples_value)
      ? qBound(1, qRound(samples_value), kMaxBlurSamples) : 1;

  if (angle != nullptr) *angle = angle_value;
  if (phase != nullptr) *phase = phase_value;
  if (samples != nullptr) *samples = sample_count;
  return has_clip && angle_value > 0.0;
}

bool ThreeDTransformEffect::GetMotionBlurOffsets(double timecode, QVector<double>& offsets) {
  offsets.clear();

  Sequence* seq = (parent_clip != nullptr) ? parent_clip->sequence : nullptr;
  if (seq == nullptr || seq->frame_rate <= 0.0) {
    return false;
  }

  double angle = 0.0;
  double phase = 0.0;
  int samples = 1;
  if (!GetMotionBlurSettings(timecode, &angle, &phase, &samples)) {
    return false;
  }

  motionblur::ShutterSampleOffsets(angle, phase, samples, offsets);
  return !offsets.isEmpty();
}

void ThreeDTransformEffect::UpdateMotionBlur(double timecode) {
  blur_row0_.clear();
  blur_row1_.clear();
  blur_row2_.clear();

  bool active = false;

  Sequence* seq = parent_clip->sequence;

  if (seq != nullptr && seq->frame_rate > 0) {
    const double angle = shutter_angle->GetDoubleAt(timecode);

    if (angle > 0.0) {
      const double media_w = parent_clip->media_width();
      const double media_h = parent_clip->media_height();

      if (media_w > 0 && media_h > 0) {
        const int sample_count = qBound(1, qRound(shutter_samples->GetDoubleAt(timecode)), kMaxBlurSamples);

        QVector<double> sample_times;
        motionblur::ShutterSampleOffsets(angle, shutter_phase->GetDoubleAt(timecode),
                                         sample_count, sample_times);

        // Homography of the current frame: media texture coordinates -> current screen.
        double current[9];
        if (ProjectiveMatrix(timecode, media_w, media_h, current)) {
          bool moving = false;
          blur_row0_.reserve(sample_times.size());
          blur_row1_.reserve(sample_times.size());
          blur_row2_.reserve(sample_times.size());

          for (int i=0;i<sample_times.size();i++) {
            double sample[9];
            double sample_inv[9];
            double map[9] = {0,0,0, 0,0,0, 0,0,0};

            // For the output screen position s at the sample time, the source point is
            // sample^-1(s). Its position in the current transformed result is
            // current(sample^-1(s)), so the shader samples the current result through
            // current * sample^-1. This keeps rotation and perspective exact.
            if (ProjectiveMatrix(timecode + sample_times.at(i) / seq->frame_rate,
                                 media_w, media_h, sample)
                && Invert3x3(sample, sample_inv)) {
              Multiply3x3(current, sample_inv, map);
              NormalizeHomography(map);
              if (!HomographyIsIdentity(map)) {
                moving = true;
              }
            }

            blur_row0_.append(QVector3D(float(map[0]), float(map[1]), float(map[2])));
            blur_row1_.append(QVector3D(float(map[3]), float(map[4]), float(map[5])));
            blur_row2_.append(QVector3D(float(map[6]), float(map[7]), float(map[8])));
          }

          active = moving && !sample_times.isEmpty();

          // Evaluating fields stores the result in each field's persistent data, so finish on the
          // real timecode to leave the UI showing the right values.
          double restore[9];
          (void) ProjectiveMatrix(timecode, media_w, media_h, restore);
        }
      }
    }
  }

  if (!active) {
    blur_row0_.clear();
    blur_row1_.clear();
    blur_row2_.clear();
  }

  // The pass runs after the clip has been drawn with its 3D projection, in sequence space, so it
  // can sample the transformed result instead of the source plane.
  SetFlags(active ? (Effect::CoordsFlag | Effect::PostTransformShaderFlag) : Effect::CoordsFlag);
}

void ThreeDTransformEffect::process_shader(double timecode, GLTextureCoords& coords, int iteration) {
  // resolution, time and every field's uniform
  Effect::process_shader(timecode, coords, iteration);

  const int count = blur_row0_.size();
  glslProgram->setUniformValue("mbCount", count);
  if (count > 0) {
    glslProgram->setUniformValueArray("mbRow0", blur_row0_.constData(), count);
    glslProgram->setUniformValueArray("mbRow1", blur_row1_.constData(), count);
    glslProgram->setUniformValueArray("mbRow2", blur_row2_.constData(), count);
  }
}

void ThreeDTransformEffect::startEffect() {
  // Effect::open() only builds the shader program if the shader flag was set at that moment, which
  // it usually wasn't (the flag is only set on frames that are blurred), so build it on first use.
  if (is_open() && glslProgram == nullptr) {
    close();
    open();
  }

  Effect::startEffect();
}
