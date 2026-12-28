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

#ifndef KEYFRAME_H
#define KEYFRAME_H

#include <QVariant>
#include <QVector>

class EffectField;
struct EffectMeta;

class EffectKeyframe {
public:
  EffectKeyframe();

  int type;
  long time;
  QVariant data;
  int easing;
  double easing_strength;
  int easing_count;
  int easing_seed;
  int easing_step_size;
  double easing_amplitude;
  double easing_decay;

  // only for bezier type
  double pre_handle_x;
  double pre_handle_y;
  double post_handle_x;
  double post_handle_y;
};

struct KeyframeClipboardItem {
  const EffectMeta* effect_meta;
  int row_index;
  int field_index;
  long relative_timeline_time;
  double sequence_frame_rate;
  EffectKeyframe key;
};

QVector<KeyframeClipboardItem>& keyframe_clipboard();

/**
 * @brief Easing presets that can be applied to keyframes
 *
 * LINEAR and HOLD select the corresponding interpolation type. SMOOTH, IN_OUT, IN and OUT use
 * bezier interpolation. ELASTIC, BOUNCE, RANDOM and STEP use explicit interpolation modes and
 * per-key settings, saved so playback and the Graph Editor use the same curve.
 */
enum KeyframeEasing {
  /** Straight interpolation towards the next keyframe. */
  KEYFRAME_EASING_LINEAR = 0,

  /** Keep this keyframe's value until the next keyframe. */
  KEYFRAME_EASING_HOLD,

  /** Bezier interpolation with automatic handles. Keyframes that are already bezier keep their handles. */
  KEYFRAME_EASING_SMOOTH,

  /** Slow arrival and slow departure - the classic "easy ease". */
  KEYFRAME_EASING_IN_OUT,

  /** Slow arrival, constant-speed departure. */
  KEYFRAME_EASING_IN,

  /** Slow departure, constant-speed arrival. */
  KEYFRAME_EASING_OUT,

  /** Strong ease in and out: flat ends and a very fast change in the middle. */
  KEYFRAME_EASING_SHARP_IN_OUT,

  /** Elastic overshoot and settle. */
  KEYFRAME_EASING_ELASTIC,

  /** Bouncing arrival at the next keyframe. */
  KEYFRAME_EASING_BOUNCE,

  /** Seeded, smooth random movement that meets both keyframes. */
  KEYFRAME_EASING_RANDOM,

  /** Move through a set number of even value steps between keyframes. */
  KEYFRAME_EASING_STEP
};

constexpr double kEasingAmplitudeMax = 10.0;
constexpr double kEasingDecayMax = 5.0;

double evaluate_keyframe_easing(int easing, double progress, long start_time, long end_time,
                                double strength = 0.35, int count = 4, int seed = 0,
                                int step_size = 8, double amplitude = 1.0, double decay = 0.75);

void delete_keyframes(QVector<EffectField *> &selected_key_fields, QVector<int> &selected_keys);

/**
 * @brief Apply an easing preset to a single keyframe, without an undo action
 */
void apply_keyframe_easing(EffectField* field, int key, KeyframeEasing easing);

/**
 * @brief Apply an easing preset to a selection of keyframes as one undoable action
 *
 * `fields` and `keys` are parallel arrays, as used by the keyframe and graph views.
 */
void apply_keyframe_easing(QVector<EffectField *> &fields, QVector<int> &keys, KeyframeEasing easing);

#endif // KEYFRAME_H
