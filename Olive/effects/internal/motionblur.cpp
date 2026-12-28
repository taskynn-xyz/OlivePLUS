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

#include "motionblur.h"

#include <QtMath>

#include "timeline/clip.h"
#include "rendering/renderfunctions.h"
#include "global/math.h"
#include "transformeffect.h"
#include "shakeeffect.h"

int motionblur::ShutterSampleOffsets(double angle_deg, double phase_deg, int samples, QVector<double>& offsets) {
  offsets.clear();

  if (samples < 1) samples = 1;

  // exposure window in frames, relative to this frame
  const double exposure = angle_deg / 360.0;
  const double start = phase_deg / 360.0 - exposure * 0.5;

  for (int i=0;i<samples;i++) {
    offsets.append(start + exposure * (double(i) + 0.5) / double(samples));
  }

  return samples;
}

bool motionblur::BuildSamples(const MotionBlurPose& current,
                              const QVector<MotionBlurPose>& samples,
                              double media_w, double media_h,
                              QVector<QVector4D>& matrices,
                              QVector<QVector3D>& offsets) {
  bool moving = false;

  if (media_w <= 0 || media_h <= 0) return false;

  // a pose collapsed to a line or a point has no image to blur
  const double det0 = current.m00 * current.m11 - current.m01 * current.m10;
  if (qAbs(det0) < 1e-12) return false;

  for (int i=0;i<samples.size();i++) {
    const MotionBlurPose& s = samples.at(i);

    const double det = s.m00 * s.m11 - s.m01 * s.m10;
    if (qAbs(det) < 1e-12) {
      // the clip is collapsed to a line/point at this sample; it contributes nothing
      continue;
    }

    // inverse of the sample's linear part
    const double i00 =  s.m11 / det;
    const double i01 = -s.m01 / det;
    const double i10 = -s.m10 / det;
    const double i11 =  s.m00 / det;

    // The output pixel at sequence position s shows media point M_0^-1(s) at this frame and
    // M_i^-1(s) at the sample time. The blur pass runs before the transform, so we need the
    // equivalent map from this frame's media pixels to the sample's media pixels:
    //   C_i(p) = M_i^-1(M_0(p)) = A*p + b,  A = L_i^-1 * L_0
    const double a00 = i00 * current.m00 + i01 * current.m10;
    const double a01 = i00 * current.m01 + i01 * current.m11;
    const double a10 = i10 * current.m00 + i11 * current.m10;
    const double a11 = i10 * current.m01 + i11 * current.m11;

    // b = anchor_i - A*anchor_0 + L_i^-1 * (T_0 - T_i)
    const double dtx = current.tx - s.tx;
    const double dty = current.ty - s.ty;
    const double bx = s.ax - (a00 * current.ax + a01 * current.ay) + (i00 * dtx + i01 * dty);
    const double by = s.ay - (a10 * current.ax + a11 * current.ay) + (i10 * dtx + i11 * dty);

    // Media pixels to normalized texture coordinates: p = (uv - 0.5) * size. A is expressed in
    // pixels, so the aspect ratio has to be folded into the off-diagonal terms; skipping this makes
    // rotation smear in the wrong direction on non-square frames.
    const double u00 = a00;
    const double u01 = a01 * media_h / media_w;
    const double u10 = a10 * media_w / media_h;
    const double u11 = a11;
    const double ox = 0.5 - 0.5 * (u00 + u01) + bx / media_w;
    const double oy = 0.5 - 0.5 * (u10 + u11) + by / media_h;

    // an unchanged pose maps every coordinate to itself: identity matrix, zero offset
    if (qAbs(u00 - 1) > 1e-6 || qAbs(u11 - 1) > 1e-6
        || qAbs(u01) > 1e-6 || qAbs(u10) > 1e-6
        || qAbs(ox) > 1e-6 || qAbs(oy) > 1e-6) {
      moving = true;
    }

    matrices.append(QVector4D(float(u00), float(u01), float(u10), float(u11)));
    offsets.append(QVector3D(float(ox), float(oy), 1.0f));
  }

  return moving;
}


MotionBlurPose motionblur::ComposePose(const MotionBlurPose& parent, const MotionBlurPose& child) {
  MotionBlurPose result;

  // The anchor stays the child's anchor: composing keeps "screen = L * (p - anchor) + T".
  result.ax = child.ax;
  result.ay = child.ay;

  result.m00 = (parent.m00 * child.m00) + (parent.m01 * child.m10);
  result.m01 = (parent.m00 * child.m01) + (parent.m01 * child.m11);
  result.m10 = (parent.m10 * child.m00) + (parent.m11 * child.m10);
  result.m11 = (parent.m10 * child.m01) + (parent.m11 * child.m11);

  result.tx = (parent.m00 * child.tx) + (parent.m01 * child.ty) + parent.tx;
  result.ty = (parent.m10 * child.tx) + (parent.m11 * child.ty) + parent.ty;

  return result;
}

MotionBlurPose motionblur::FitAffinePose(const double px[4], const double py[4],
                                        const double qx[4], const double qy[4]) {
  // Least squares fit of  screen = L * source + t  over the four corners. The sums below are the
  // mean-removed normal equations of that 2x2 fit.
  double mean_px = 0, mean_py = 0, mean_qx = 0, mean_qy = 0;
  for (int i = 0; i < 4; i++) {
    mean_px += px[i] * 0.25;
    mean_py += py[i] * 0.25;
    mean_qx += qx[i] * 0.25;
    mean_qy += qy[i] * 0.25;
  }

  double sxx = 0, sxy = 0, syy = 0;
  double sx_qx = 0, sx_qy = 0, sy_qx = 0, sy_qy = 0;
  for (int i = 0; i < 4; i++) {
    const double dx = px[i] - mean_px;
    const double dy = py[i] - mean_py;
    const double dqx = qx[i] - mean_qx;
    const double dqy = qy[i] - mean_qy;

    sxx += dx * dx;
    sxy += dx * dy;
    syy += dy * dy;
    sx_qx += dx * dqx;
    sx_qy += dx * dqy;
    sy_qx += dy * dqx;
    sy_qy += dy * dqy;
  }

  MotionBlurPose pose;
  pose.ax = 0;
  pose.ay = 0;

  const double det = (sxx * syy) - (sxy * sxy);
  if (qAbs(det) < 1e-9) {
    // degenerate quad (edge on to the camera) - no usable motion
    pose.m00 = pose.m11 = 0;
    pose.m01 = pose.m10 = 0;
    pose.tx = pose.ty = 0;
    return pose;
  }

  // L = inverse([sxx sxy; sxy syy]) * [sx_qx sx_qy; sy_qx sy_qy]
  pose.m00 = ((syy * sx_qx) - (sxy * sy_qx)) / det;
  pose.m01 = ((sxx * sy_qx) - (sxy * sx_qx)) / det;
  pose.m10 = ((syy * sx_qy) - (sxy * sy_qy)) / det;
  pose.m11 = ((sxx * sy_qy) - (sxy * sx_qy)) / det;

  pose.tx = mean_qx - ((pose.m00 * mean_px) + (pose.m01 * mean_py));
  pose.ty = mean_qy - ((pose.m10 * mean_px) + (pose.m11 * mean_py));

  return pose;
}

bool motionblur::ParentPose(Clip* clip, double playhead, MotionBlurPose& pose) {
  double matrix[16];

  if (clip == nullptr || !build_parent_matrix(clip, playhead, matrix)) {
    return false;
  }

  // build_parent_matrix() returns a column-major 4x4 in sequence pixels, origin at the sequence
  // centre, which is exactly the pose convention.
  pose.ax = 0;
  pose.ay = 0;
  pose.m00 = matrix[0];
  pose.m10 = matrix[1];
  pose.m01 = matrix[4];
  pose.m11 = matrix[5];
  pose.tx = matrix[12];
  pose.ty = matrix[13];

  return true;
}

bool motionblur::SquareToQuad(const double x[4], const double y[4], double out[9]) {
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

bool motionblur::Invert3x3(const double m[9], double out[9]) {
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

void motionblur::Multiply3x3(const double a[9], const double b[9], double out[9]) {
  for (int r = 0; r < 3; r++) {
    for (int c = 0; c < 3; c++) {
      out[r * 3 + c] = (a[r * 3] * b[c])
          + (a[r * 3 + 1] * b[3 + c])
          + (a[r * 3 + 2] * b[6 + c]);
    }
  }
}

void motionblur::NormalizeHomography(double m[9]) {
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

bool motionblur::HomographyIsIdentity(const double m[9]) {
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

bool motionblur::MatrixToScreenHomography(const double matrix[16],
                                          double media_w, double media_h,
                                          double seq_w, double seq_h,
                                          double out[9]) {
  if (media_w <= 0.0 || media_h <= 0.0 || seq_w <= 0.0 || seq_h <= 0.0) {
    return false;
  }

  const double media_x[4] = { -media_w * 0.5, media_w * 0.5, media_w * 0.5, -media_w * 0.5 };
  const double media_y[4] = { -media_h * 0.5, -media_h * 0.5, media_h * 0.5, media_h * 0.5 };
  double screen_x[4];
  double screen_y[4];
  for (int i = 0; i < 4; i++) {
    double x, y;
    mat4_transform_point(matrix, media_x[i], media_y[i], &x, &y);
    screen_x[i] = (x + (seq_w * 0.5)) / seq_w;
    screen_y[i] = (y + (seq_h * 0.5)) / seq_h;
  }
  return SquareToQuad(screen_x, screen_y, out);
}

bool motionblur::BuildFlatMotionMatrix(Clip* clip, double timecode, double playhead,
                                       double out_matrix[16]) {
  mat4_identity(out_matrix);
  if (clip == nullptr) {
    return false;
  }

  double parent_matrix[16];
  if (build_parent_matrix(clip, playhead, parent_matrix)) {
    for (int i = 0; i < 16; i++) {
      out_matrix[i] = parent_matrix[i];
    }
  }

  double coord_offset_x = 0.0;
  double coord_offset_y = 0.0;
  for (int i = 0; i < clip->effects.size(); i++) {
    Effect* effect = clip->effects.at(i).get();
    if (effect == nullptr || !effect->IsEnabled()) {
      continue;
    }

    TransformEffect* transform = dynamic_cast<TransformEffect*>(effect);
    if (transform != nullptr) {
      transform->AccumulateFlatMotion(timecode, out_matrix, &coord_offset_x, &coord_offset_y);
      continue;
    }

    ShakeEffect* shake = dynamic_cast<ShakeEffect*>(effect);
    if (shake != nullptr) {
      shake->AccumulateFlatMotion(timecode, out_matrix, &coord_offset_x, &coord_offset_y);
    }
  }

  // Match the compositor's auto-scale, which is applied after the effect transforms.
  if (clip->autoscaled() && clip->sequence != nullptr) {
    const int media_w = clip->media_width();
    const int media_h = clip->media_height();
    const int seq_w = clip->sequence->width;
    const int seq_h = clip->sequence->height;
    if (media_w > 0 && media_h > 0 && media_w != seq_w && media_h != seq_h) {
      const double width_multiplier = double(seq_w) / double(media_w);
      const double height_multiplier = double(seq_h) / double(media_h);
      const double scale_multiplier = qMin(width_multiplier, height_multiplier);
      mat4_scale(out_matrix, scale_multiplier, scale_multiplier);
    }
  }

  // Shake adds its offset to the vertex coordinates and Transform subtracts its anchor from them,
  // so the offset is in the object coordinates the transform matrix receives.
  mat4_translate(out_matrix, coord_offset_x, coord_offset_y, 0.0);
  return true;
}

bool motionblur::BuildFlatClipHomography(Clip* clip, double timecode, double playhead,
                                         double out[9]) {
  if (clip == nullptr || clip->sequence == nullptr) {
    return false;
  }

  const double media_w = clip->media_width();
  const double media_h = clip->media_height();
  const double seq_w = clip->sequence->width;
  const double seq_h = clip->sequence->height;
  if (media_w <= 0.0 || media_h <= 0.0 || seq_w <= 0.0 || seq_h <= 0.0) {
    return false;
  }

  double matrix[16];
  if (!BuildFlatMotionMatrix(clip, timecode, playhead, matrix)) {
    return false;
  }
  return MatrixToScreenHomography(matrix, media_w, media_h, seq_w, seq_h, out);
}

Effect* motionblur::FlatBlurController(Clip* clip, double timecode) {
  if (clip == nullptr || clip_has_3d_transform(clip)) {
    return nullptr;
  }

  for (int i = 0; i < clip->effects.size(); i++) {
    Effect* effect = clip->effects.at(i).get();
    if (effect == nullptr || !effect->IsEnabled()) {
      continue;
    }
    TransformEffect* transform = dynamic_cast<TransformEffect*>(effect);
    double angle = 0.0;
    if (transform != nullptr && transform->GetMotionBlurSettings(timecode, &angle, nullptr, nullptr)
        && angle > 0.0) {
      return effect;
    }
  }

  for (int i = 0; i < clip->effects.size(); i++) {
    Effect* effect = clip->effects.at(i).get();
    if (effect == nullptr || !effect->IsEnabled()) {
      continue;
    }
    ShakeEffect* shake = dynamic_cast<ShakeEffect*>(effect);
    double angle = 0.0;
    if (shake != nullptr && shake->GetMotionBlurSettings(timecode, &angle, nullptr, nullptr)
        && angle > 0.0) {
      return effect;
    }
  }

  return nullptr;
}
