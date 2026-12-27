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

#include "effectfield.h"

#include <QDateTime>
#include <QtMath>

#include "rendering/renderfunctions.h"

#include "global/config.h"

#include "effects/effectrow.h"
#include "effects/effect.h"

#include "undo/undo.h"
#include "timeline/clip.h"
#include "timeline/sequence.h"

#include "global/math.h"

#include "global/debug.h"

EffectField::EffectField(EffectRow* parent, const QString &i, EffectFieldType t) :
  QObject(parent),
  type_(t),
  id_(i),
  enabled_(true),
  colspan_(1)
{
  // EffectField MUST be created with a parent.
  Q_ASSERT(parent != nullptr);
  Q_ASSERT(!i.isEmpty() || t == EFFECT_FIELD_UI);

  // Add this field to the parent row specified
  parent->AddField(this);

  // Set a very base default value
  SetValueAt(0, 0);

  // Connect this field to the effect's changed function
  connect(this, SIGNAL(Changed()), parent->GetParentEffect(), SLOT(FieldChanged()));
}

EffectRow *EffectField::GetParentRow()
{
  return static_cast<EffectRow*>(parent());
}

int EffectField::GetColumnSpan()
{
  return colspan_;
}

void EffectField::SetColumnSpan(int i)
{
  Q_ASSERT(i >= 1);
  colspan_ = i;
}

QVariant EffectField::ConvertStringToValue(const QString &s)
{
  return s;
}

QString EffectField::ConvertValueToString(const QVariant &v)
{
  return v.toString();
}

void EffectField::UpdateWidgetValue(QWidget *, double) {}

QVariant EffectField::GetValueAt(double timecode)
{
  QMutexLocker value_locker(&value_mutex_);
  if (HasKeyframes()) {
    // NaN is passed by the effect panel when several selected items have different values.
    // Never index keyframe arrays with it; return the last valid persistent value instead.
    if (!qIsFinite(timecode)) {
      return persistent_data_;
    }
    int before_keyframe;
    int after_keyframe;
    double progress;
    GetKeyframeData(timecode, before_keyframe, after_keyframe, progress);

    const QVariant& before_data = keyframes.at(before_keyframe).data;
    switch (type_) {
    case EFFECT_FIELD_DOUBLE:
    {
      double value;

      // Bezier curves are evaluated on the unrounded frame so sub-frame timecodes (motion blur) vary smoothly
      const double fractional_frame = timecode * GetParentRow()->GetParentEffect()->parent_clip->sequence->frame_rate;
      if (before_keyframe == after_keyframe) {
        value = keyframes.at(before_keyframe).data.toDouble();
      } else {
        const EffectKeyframe& before_key = keyframes.at(before_keyframe);
        const EffectKeyframe& after_key = keyframes.at(after_keyframe);

        double before_dbl = before_key.data.toDouble();
        double after_dbl = after_key.data.toDouble();

        if (before_key.type == EFFECT_KEYFRAME_HOLD) {

          // Hold keyframes will always return the previous keyframe with no interpolation
          value = before_dbl;

        } else if (before_key.easing == KEYFRAME_EASING_ELASTIC
                   || before_key.easing == KEYFRAME_EASING_BOUNCE
                   || before_key.easing == KEYFRAME_EASING_RANDOM
                   || before_key.easing == KEYFRAME_EASING_STEP) {
          const double eased = evaluate_keyframe_easing(before_key.easing, progress,
                                                         before_key.time, after_key.time,
                                                         before_key.easing_strength,
                                                         before_key.easing_count,
                                                         before_key.easing_seed,
                                                         before_key.easing_step_size,
                                                         before_key.easing_amplitude,
                                                         before_key.easing_decay);
          value = double_lerp(before_dbl, after_dbl, eased);

        } else if (before_key.type == EFFECT_KEYFRAME_BEZIER || after_key.type == EFFECT_KEYFRAME_BEZIER) {

          // bezier interpolation
          if (before_key.type == EFFECT_KEYFRAME_BEZIER && after_key.type == EFFECT_KEYFRAME_BEZIER) {

            // cubic bezier
            double t = cubic_t_from_x(fractional_frame,
                                      before_key.time,
                                      before_key.time+GetValidKeyframeHandlePosition(before_keyframe, true),
                                      after_key.time+GetValidKeyframeHandlePosition(after_keyframe, false),
                                      after_key.time);

            value = cubic_from_t(before_dbl,
                                 before_dbl+before_key.post_handle_y,
                                 after_dbl+after_key.pre_handle_y,
                                 after_dbl,
                                 t);

          } else if (after_key.type == EFFECT_KEYFRAME_LINEAR) { // quadratic bezier

            // last keyframe is the bezier one
            double t = quad_t_from_x(fractional_frame,
                                     before_key.time,
                                     before_key.time+GetValidKeyframeHandlePosition(before_keyframe, true),
                                     after_key.time);

            value = quad_from_t(before_dbl,
                                before_dbl+before_key.post_handle_y,
                                after_dbl,
                                t);

          } else {
            // this keyframe is the bezier one
            double t = quad_t_from_x(fractional_frame,
                                     before_key.time,
                                     after_key.time+GetValidKeyframeHandlePosition(after_keyframe, false),
                                     after_key.time);

            value = quad_from_t(before_dbl,
                                after_dbl+after_key.pre_handle_y,
                                after_dbl,
                                t);
          }
        } else {

          // Linear interpolation (default)
          value = double_lerp(before_dbl, after_dbl, progress);

        }
      }
      persistent_data_ = value;
      break;
    }
    case EFFECT_FIELD_COLOR:
    {
      QColor value;
      if (before_keyframe == after_keyframe) {
        value = keyframes.at(before_keyframe).data.value<QColor>();
      } else {
        const EffectKeyframe& before_key = keyframes.at(before_keyframe);
        const EffectKeyframe& after_key = keyframes.at(after_keyframe);
        QColor before_data = before_key.data.value<QColor>();
        QColor after_data = after_key.data.value<QColor>();
        if (before_key.type == EFFECT_KEYFRAME_HOLD) {
          value = before_data;
        } else {
          double eased_progress = progress;
          if (before_key.easing == KEYFRAME_EASING_ELASTIC
              || before_key.easing == KEYFRAME_EASING_BOUNCE
              || before_key.easing == KEYFRAME_EASING_RANDOM
              || before_key.easing == KEYFRAME_EASING_STEP) {
            eased_progress = evaluate_keyframe_easing(before_key.easing, progress,
                                                        before_key.time, after_key.time,
                                                        before_key.easing_strength,
                                                        before_key.easing_count,
                                                        before_key.easing_seed,
                                                        before_key.easing_step_size,
                                                         before_key.easing_amplitude,
                                                         before_key.easing_decay);
          }
          value = QColor(lerp(before_data.red(), after_data.red(), eased_progress),
                         lerp(before_data.green(), after_data.green(), eased_progress),
                         lerp(before_data.blue(), after_data.blue(), eased_progress));
        }
      }
      persistent_data_ = value;
      break;
    }
    case EFFECT_FIELD_STRING:
    case EFFECT_FIELD_BOOL:
    case EFFECT_FIELD_COMBO:
    case EFFECT_FIELD_FONT:
    case EFFECT_FIELD_FILE:
      persistent_data_ = before_data;
      break;
    default:
      break;
    }
  }

  return persistent_data_;
}

void EffectField::SetValueAt(double time, const QVariant &value)
{
  {
    QMutexLocker value_locker(&value_mutex_);

    if (HasKeyframes()) {

      // Create keyframe here

      // Convert seconds timecode to frame
      long frame_timecode = SecondsToFrame(time);

      // Check array if a keyframe at this time already exists
      int keyframe_index = -1;
      for (int i=0;i<keyframes.size();i++) {
        if (keyframes.at(i).time == frame_timecode) {
          keyframe_index = i;
          break;
        }
      }

      // If keyframe doesn't exist, make it
      if (keyframe_index == -1) {
        EffectKeyframe key;
        key.time = frame_timecode;
        key.data = value;
        key.type = (keyframes.isEmpty()) ? EFFECT_KEYFRAME_LINEAR : keyframes.last().type;
        keyframes.append(key);
      } else {
        EffectKeyframe& key = keyframes[keyframe_index];
        key.data = value;
      }

    } else {

      persistent_data_ = value;

    }
  }

  emit Changed();
}

double EffectField::Now()
{
  Clip* c = GetParentRow()->GetParentEffect()->parent_clip;
  return playhead_to_clip_seconds(c, c->sequence->playhead);
}

long EffectField::NowInFrames()
{
  Clip* c = GetParentRow()->GetParentEffect()->parent_clip;
  return playhead_to_clip_frame(c, c->sequence->playhead);
}

void EffectField::PrepareDataForKeyframing(bool enabled, ComboAction *ca)
{
  if (enabled) {

    // Create keyframe from perpetual data
    const QVariant current_data = GetValueAt(Now());
    int new_index = 0;
    {
      QMutexLocker locker(&value_mutex_);
      EffectKeyframe key;

      key.time = NowInFrames();
      key.data = current_data;
      key.type = EFFECT_KEYFRAME_LINEAR;

      keyframes.append(key);
      new_index = keyframes.size() - 1;
    }

    ca->append(new KeyframeAdd(this, new_index));

  } else {

    // Convert keyframes to one "perpetual" keyframe

    // Set first keyframe to whatever the data is now
    const QVariant current_data = GetValueAt(Now());
    QVariant old_data;
    int key_count = 0;
    {
      QMutexLocker locker(&value_mutex_);
      old_data = persistent_data_;
      key_count = keyframes.size();
    }
    ca->append(new SetQVariant(&persistent_data_, old_data, current_data, this));

    // Delete all keyframes
    for (int i=0;i<key_count;i++) {
      ca->append(new KeyframeDelete(this, 0));
    }

  }
}

const EffectField::EffectFieldType &EffectField::type()
{
  return type_;
}

const QString &EffectField::id()
{
  return id_;
}

double EffectField::GetValidKeyframeHandlePosition(int key, bool post) {
  int comp_key = -1;

  // find keyframe before or after this one
  for (int i=0;i<keyframes.size();i++) {
    if (i != key
        && ((keyframes.at(i).time > keyframes.at(key).time) == post)
        && (comp_key == -1
          || ((keyframes.at(i).time < keyframes.at(comp_key).time) == post))) {
      // compare with next keyframe for post or previous frame for pre
      comp_key = i;
    }
  }

  double adjusted_key = post ? keyframes.at(key).post_handle_x : keyframes.at(key).pre_handle_x;

  // if this is the earliest/latest keyframe, no validation is required
  if (comp_key == -1) {
    return adjusted_key;
  }

  const double comp = keyframes.at(comp_key).time - keyframes.at(key).time;

  // Keep each handle inside the time range of its own segment. Handles from the two
  // keyframes may cross the middle of the segment, which makes a sharp S-curve possible.
  if (post) {
    return qBound(0.0, adjusted_key, comp);
  } else {
    return qBound(comp, adjusted_key, 0.0);
  }
}

double EffectField::FrameToSeconds(long frame) {
  return (double(frame) / GetParentRow()->GetParentEffect()->parent_clip->sequence->frame_rate);
}

long EffectField::SecondsToFrame(double seconds) {
  Clip* clip = GetParentRow()->GetParentEffect()->parent_clip;
  if (clip == nullptr || clip->sequence == nullptr || !qIsFinite(seconds)) {
    return 0;
  }
  const double frame = seconds * clip->sequence->frame_rate;
  if (!qIsFinite(frame)) {
    return 0;
  }
  if (frame >= 2147483647.0) {
    return 2147483647L;
  }
  if (frame <= -2147483648.0) {
    return -2147483647L - 1L;
  }
  return (long)qRound64(frame);
}

void EffectField::GetKeyframeData(double timecode, int &before, int &after, double &progress) {
  int before_keyframe_index = -1;
  int after_keyframe_index = -1;
  long before_keyframe_time = LONG_MIN;
  long after_keyframe_time = LONG_MAX;
  // Compare against the unrounded frame so sub-frame timecodes (motion blur) interpolate smoothly instead
  // of snapping to a keyframe. The tolerance keeps whole-frame timecodes landing exactly on keyframes.
  const double frame = timecode * GetParentRow()->GetParentEffect()->parent_clip->sequence->frame_rate;
  const double kFrameTolerance = 1e-4;

  if (!qIsFinite(frame)) {
    before = 0;
    after = 0;
    progress = 0.0;
    return;
  }

  for (int i=0;i<keyframes.size();i++) {
    long eval_keyframe_time = keyframes.at(i).time;
    if (qAbs(double(eval_keyframe_time) - frame) < kFrameTolerance) {
      before = i;
      after = i;
      return;
    } else if (double(eval_keyframe_time) < frame && eval_keyframe_time > before_keyframe_time) {
      before_keyframe_index = i;
      before_keyframe_time = eval_keyframe_time;
    } else if (double(eval_keyframe_time) > frame && eval_keyframe_time < after_keyframe_time) {
      after_keyframe_index = i;
      after_keyframe_time = eval_keyframe_time;
    }
  }

  if ((type_ == EFFECT_FIELD_DOUBLE || type_ == EFFECT_FIELD_COLOR)
      && (before_keyframe_index > -1 && after_keyframe_index > -1)) {
    // interpolate
    before = before_keyframe_index;
    after = after_keyframe_index;
    progress = (timecode-FrameToSeconds(before_keyframe_time))/(FrameToSeconds(after_keyframe_time)-FrameToSeconds(before_keyframe_time));
  } else if (before_keyframe_index > -1) {
    before = before_keyframe_index;
    after = before_keyframe_index;
  } else if (after_keyframe_index > -1) {
    before = after_keyframe_index;
    after = after_keyframe_index;
  } else if (!keyframes.isEmpty()) {
    // Defensive fallback: never leave an invalid index for GetValueAt() to read.
    before = 0;
    after = 0;
  }
}

bool EffectField::HasKeyframes() {
  return (GetParentRow()->IsKeyframing() && !keyframes.isEmpty());
}

bool EffectField::IsEnabled() {
  return enabled_;
}

void EffectField::SetEnabled(bool e) {
  enabled_ = e;
  emit EnabledChanged(enabled_);
}
