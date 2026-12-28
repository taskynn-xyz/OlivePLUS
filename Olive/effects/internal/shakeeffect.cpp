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

#include "shakeeffect.h"

#include <QGridLayout>
#include <QLabel>
#include <QtMath>
#include <QOpenGLFunctions>

#include "ui/labelslider.h"
#include "ui/collapsiblewidget.h"
#include "timeline/clip.h"
#include "timeline/sequence.h"
#include "panels/timeline.h"
#include "global/debug.h"
#include "global/math.h"

namespace {

// Must match MAX_SAMPLES in motionblur.frag
const int kMaxBlurSamples = 64;

}

ShakeEffect::ShakeEffect(Clip* c, const EffectMeta *em) : Effect(c, em) {
  SetFlags(Effect::CoordsFlag);

  // Post-transform shader used for the motion blur pass (shared with Transform and 3D Transform).
  // The shader flag itself is only set on frames that need the pass (see UpdateMotionBlur()). Paths
  // are relative to an effects folder, so motionblur/ ships in effects/motionblur/ (next to the
  // executable's effects directory).
  vertPath = "motionblur/motionblur3d.vert";
  fragPath = "motionblur/motionblur3d.frag";

  EffectRow* intensity_row = new EffectRow(this, tr("Intensity"));
  intensity_val = new DoubleField(intensity_row, "intensity");
  intensity_val->SetMinimum(0);
  intensity_val->SetDefault(25);

  EffectRow* rotation_row = new EffectRow(this, tr("Rotation"));
  rotation_val = new DoubleField(rotation_row, "rotation");
  rotation_val->SetMinimum(0);
  rotation_val->SetDefault(10);

  EffectRow* frequency_row = new EffectRow(this, tr("Frequency"));
  frequency_val = new DoubleField(frequency_row, "frequency");
  frequency_val->SetMinimum(0);
  frequency_val->SetDefault(5);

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

  shutter_angle->SetDefault(180); // 0 disables motion blur
  shutter_phase->SetDefault(0);   // 0 = exposure centred on the frame
  shutter_samples->SetDefault(16);

  const auto limit = std::numeric_limits<int32_t>::max();
  for (int i=0;i<RANDOM_VAL_SIZE;i++) {
    random_vals[i] = static_cast<double>(this->randomNumber<int32_t>()) / limit;
  }
}

void ShakeEffect::shake_at(double timecode, double& xoff, double& yoff, double& rotoff) {
  int lim = RANDOM_VAL_SIZE/6;

  double multiplier = intensity_val->GetDoubleAt(timecode)/lim;
  double rotmult = rotation_val->GetDoubleAt(timecode)/lim/10;
  double x = timecode * frequency_val->GetDoubleAt(timecode);

  xoff = 0;
  yoff = 0;
  rotoff = 0;

  for (int i=0;i<lim;i++) {
    int offset = 6*i;
    xoff += qSin((x+random_vals[offset])*random_vals[offset+1]);
    yoff += qSin((x+random_vals[offset+2])*random_vals[offset+3]);
    rotoff += qSin((x+random_vals[offset+4])*random_vals[offset+5]);
  }

  xoff *= multiplier;
  yoff *= multiplier;
  rotoff *= rotmult;
}

void ShakeEffect::process_coords(double timecode, GLTextureCoords& coords, int) {
  // decide whether this frame needs the motion blur pass (runs before the shader flag is checked)
  UpdateMotionBlur(timecode);

  double xoff, yoff, rotoff;
  shake_at(timecode, xoff, yoff, rotoff);

  coords.vertexTopLeftX += xoff;
  coords.vertexTopRightX += xoff;
  coords.vertexBottomLeftX += xoff;
  coords.vertexBottomRightX += xoff;

  coords.vertexTopLeftY += yoff;
  coords.vertexTopRightY += yoff;
  coords.vertexBottomLeftY += yoff;
  coords.vertexBottomRightY += yoff;

  glRotatef(rotoff, 0, 0, 1);
}

MotionBlurPose ShakeEffect::pose_at(double timecode) {
  double xoff, yoff, rotoff;
  shake_at(timecode, xoff, yoff, rotoff);

  MotionBlurPose p;
  p.tx = xoff;
  p.ty = yoff;

  // glRotatef pivots around the clip's centre, which is the pose space origin (anchor 0)
  p.ax = 0;
  p.ay = 0;

  const double rad = qDegreesToRadians(rotoff);
  const double c = qCos(rad);
  const double s = qSin(rad);

  p.m00 = c;
  p.m01 = -s;
  p.m10 = s;
  p.m11 = c;
  return p;
}

bool ShakeEffect::GetMotionBlurSettings(double timecode, double* angle, double* phase,
                                        int* samples) {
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

void ShakeEffect::AccumulateFlatMotion(double timecode, double* gl_matrix,
                                       double* coord_offset_x, double* coord_offset_y) {
  double xoff, yoff, rotoff;
  shake_at(timecode, xoff, yoff, rotoff);

  double local[16];
  mat4_identity(local);
  mat4_rotate_z(local, rotoff);

  double combined[16];
  mat4_multiply(gl_matrix, local, combined);
  for (int i = 0; i < 16; i++) {
    gl_matrix[i] = combined[i];
  }

  *coord_offset_x += xoff;
  *coord_offset_y += yoff;
}

void ShakeEffect::UpdateMotionBlur(double timecode) {
  blur_row0_.clear();
  blur_row1_.clear();
  blur_row2_.clear();

  bool active = false;

  Sequence* seq = parent_clip->sequence;

  if (seq != nullptr && seq->frame_rate > 0
      && motionblur::FlatBlurController(parent_clip, timecode) == this) {
    double angle = 0.0;
    double phase = 0.0;
    int sample_count = 1;
    if (GetMotionBlurSettings(timecode, &angle, &phase, &sample_count)) {
      QVector<double> sample_times;
      motionblur::ShutterSampleOffsets(angle, phase, sample_count, sample_times);

      const double base_playhead = double(parent_clip->timeline_in(true))
          - double(parent_clip->clip_in(true)) + (timecode * seq->frame_rate);

      double current[9];
      if (motionblur::BuildFlatClipHomography(parent_clip, timecode, base_playhead, current)) {
        bool moving = false;
        blur_row0_.reserve(sample_times.size());
        blur_row1_.reserve(sample_times.size());
        blur_row2_.reserve(sample_times.size());

        for (int i=0;i<sample_times.size();i++) {
          double sample[9];
          double sample_inv[9];
          double map[9] = {0,0,0, 0,0,0, 0,0,0};

          if (motionblur::BuildFlatClipHomography(parent_clip,
                                                  timecode + sample_times.at(i) / seq->frame_rate,
                                                  base_playhead + sample_times.at(i),
                                                  sample)
              && motionblur::Invert3x3(sample, sample_inv)) {
            motionblur::Multiply3x3(current, sample_inv, map);
            motionblur::NormalizeHomography(map);
            if (!motionblur::HomographyIsIdentity(map)) {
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
        (void) motionblur::BuildFlatClipHomography(parent_clip, timecode, base_playhead, restore);
      }
    }
  }

  if (!active) {
    blur_row0_.clear();
    blur_row1_.clear();
    blur_row2_.clear();
  }

  // The pass runs after the clip has been drawn with its transform, in sequence space, so the blur
  // trail can extend outside the image bounds instead of being clipped to the clip's own quad.
  SetFlags(active ? (Effect::CoordsFlag | Effect::PostTransformShaderFlag) : Effect::CoordsFlag);
}

void ShakeEffect::process_shader(double timecode, GLTextureCoords& coords, int iteration) {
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

void ShakeEffect::startEffect() {
  // Effect::open() only builds the shader program if the shader flag was set at that moment, which it
  // usually wasn't (the flag is only set on frames that are blurred), so build it on first use.
  if (is_open() && glslProgram == nullptr) {
    close();
    open();
  }

  Effect::startEffect();
}
