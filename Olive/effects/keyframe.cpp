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

#include "keyframe.h"

#include <QVector>
#include <QtMath>

#include "effectfields.h"
#include "undo/undo.h"
#include "undo/undostack.h"
#include "panels/panels.h"

QVector<KeyframeClipboardItem>& keyframe_clipboard() {
  static QVector<KeyframeClipboardItem> clipboard;
  return clipboard;
}

namespace {

/// Handle length used when a keyframe has no neighbour to measure against
const double kAutoHandleFallback = 40;

/// Finds the closest keyframe before (or after) `key` in time. Returns -1 if there is none.
int find_neighbour_keyframe(const QVector<EffectKeyframe>& keys, int key, bool after) {
  int found = -1;

  for (int i=0;i<keys.size();i++) {
    if (i == key) {
      continue;
    }

    if (after) {
      if (keys.at(i).time > keys.at(key).time
          && (found == -1 || keys.at(i).time < keys.at(found).time)) {
        found = i;
      }
    } else {
      if (keys.at(i).time < keys.at(key).time
          && (found == -1 || keys.at(i).time > keys.at(found).time)) {
        found = i;
      }
    }
  }

  return found;
}

/**
 * @brief Build one side of a keyframe's bezier handles
 *
 * An eased side gets a flat handle (pointing at the keyframe's own value), so the curve arrives
 * or leaves at rest. A side that is not eased is aimed along the straight line to the neighbour,
 * which keeps that half of the segment at a constant speed instead of easing it too.
 */
void set_side_handle(EffectKeyframe& key,
                     bool post,
                     const EffectKeyframe* neighbour,
                     bool eased,
                     bool numeric,
                     double handle_scale) {
  double x = post ? kAutoHandleFallback : -kAutoHandleFallback;
  double y = 0;

  if (neighbour != nullptr) {
    const double gap = double(neighbour->time) - double(key.time);

    if (!qFuzzyIsNull(gap)) {
      x = gap * handle_scale;

      if (!eased && numeric) {
        y = (neighbour->data.toDouble() - key.data.toDouble()) / 3.0;
      }
    }
  }

  if (post) {
    key.post_handle_x = x;
    key.post_handle_y = y;
  } else {
    key.pre_handle_x = x;
    key.pre_handle_y = y;
  }
}

struct EasedKeyframe {
  int type;
  int easing;
  double pre_handle_x;
  double pre_handle_y;
  double post_handle_x;
  double post_handle_y;
  bool rebuild_handles;
};

EasedKeyframe compute_eased_keyframe(EffectField* field, int key, KeyframeEasing easing) {
  const EffectKeyframe& current = field->keyframes.at(key);

  EasedKeyframe result;
  result.type = current.type;
  result.easing = current.easing;
  result.pre_handle_x = current.pre_handle_x;
  result.pre_handle_y = current.pre_handle_y;
  result.post_handle_x = current.post_handle_x;
  result.post_handle_y = current.post_handle_y;
  result.rebuild_handles = false;

  if (easing == KEYFRAME_EASING_LINEAR) {
    result.type = EFFECT_KEYFRAME_LINEAR;
    result.easing = KEYFRAME_EASING_LINEAR;
    return result;
  }

  if (easing == KEYFRAME_EASING_HOLD) {
    result.type = EFFECT_KEYFRAME_HOLD;
    result.easing = KEYFRAME_EASING_LINEAR;
    return result;
  }

  if (easing == KEYFRAME_EASING_STEP) {
    result.type = EFFECT_KEYFRAME_LINEAR;
    result.easing = KEYFRAME_EASING_STEP;
    return result;
  }

  if (easing == KEYFRAME_EASING_ELASTIC
      || easing == KEYFRAME_EASING_BOUNCE
      || easing == KEYFRAME_EASING_RANDOM) {
    result.type = EFFECT_KEYFRAME_LINEAR;
    result.easing = easing;
    return result;
  }

  result.easing = KEYFRAME_EASING_LINEAR;

  // Smoothing a keyframe that is already bezier must not throw away handles the user has dragged
  if (easing == KEYFRAME_EASING_SMOOTH && current.type == EFFECT_KEYFRAME_BEZIER) {
    return result;
  }

  const int prev = find_neighbour_keyframe(field->keyframes, key, false);
  const int next = find_neighbour_keyframe(field->keyframes, key, true);

  const bool sharp = (easing == KEYFRAME_EASING_SHARP_IN_OUT);
  const bool ease_in = sharp || (easing != KEYFRAME_EASING_OUT);
  const bool ease_out = sharp || (easing != KEYFRAME_EASING_IN);
  const bool numeric = (field->type() == EffectField::EFFECT_FIELD_DOUBLE);
  // A sharp ease uses long flat handles. The two handles meet and cross in the middle of
  // the segment, so the value holds near each key and changes quickly in the centre.
  const double handle_scale = sharp ? 0.85 : (1.0 / 3.0);

  EffectKeyframe working = current;
  set_side_handle(working, false, (prev > -1) ? &field->keyframes.at(prev) : nullptr,
                  ease_in, numeric, handle_scale);
  set_side_handle(working, true, (next > -1) ? &field->keyframes.at(next) : nullptr,
                  ease_out, numeric, handle_scale);

  result.type = EFFECT_KEYFRAME_BEZIER;
  result.pre_handle_x = working.pre_handle_x;
  result.pre_handle_y = working.pre_handle_y;
  result.post_handle_x = working.post_handle_x;
  result.post_handle_y = working.post_handle_y;
  result.rebuild_handles = true;
  return result;
}

}

EffectKeyframe::EffectKeyframe()
{
  pre_handle_x = -40;
  pre_handle_y = 0;
  post_handle_x = 40;
  post_handle_y = 0;
  easing = KEYFRAME_EASING_LINEAR;
  easing_strength = 0.35;
  easing_count = 4;
  easing_seed = 0;
  easing_step_size = 8;
  easing_amplitude = 1.0;
  easing_decay = 0.75;
}

double evaluate_keyframe_easing(int easing, double progress, long start_time, long end_time,
                                double strength, int count, int seed_value, int step_size,
                                double amplitude, double decay) {
  const double t = qBound(0.0, progress, 1.0);
  const double pi = 3.14159265358979323846;
  const double safe_strength = qBound(0.0, qIsFinite(strength) ? strength : 0.35, 2.0);
  const int safe_count = qBound(1, count, 32);
  const double safe_amplitude = qBound(0.0, qIsFinite(amplitude) ? amplitude : 1.0, kEasingAmplitudeMax);
  const double safe_decay = qBound(0.0, qIsFinite(decay) ? decay : 0.75, kEasingDecayMax);

  if (t <= 0.0 || t >= 1.0) {
    return t;
  }

  switch (easing) {
  case KEYFRAME_EASING_ELASTIC:
  {
    // Elastic settle: a smooth ease-out base with an overshoot and oscillation that settles
    // into the destination. Amplitude scales only the bounce, so zero keeps the smooth ease
    // instead of becoming linear. Decay controls how fast the bounce settles (0.75 gives the
    // classic 2^-10t falloff).
    const double period = 0.3;
    const double offset = period * 0.25;
    const double base_ease = 1.0 - qPow(2.0, -10.0 * t);
    const double decay_rate = safe_decay * (10.0 / 0.75);
    const double raw = 1.0 + qPow(2.0, -decay_rate * t) * qSin((t - offset) * 2.0 * pi / period);
    return base_ease + safe_amplitude * (raw - base_ease);
  }
  case KEYFRAME_EASING_BOUNCE:
  {
    // Simple bounce: the value drops and bounces with decreasing height into the destination.
    // Amplitude scales the rebound height. Decay controls how fast later rebounds shrink
    // (0.75 gives the classic 1/4 height per rebound; 1 or more removes later rebounds).
    const double bounces = 2.75;
    double x = t;
    if (x < 1.0 / bounces) {
      return 7.5625 * x * x;
    }

    double base_value;
    int bounce_index;
    if (x < 2.0 / bounces) {
      x -= 1.5 / bounces;
      base_value = 7.5625 * x * x + 0.75;
      bounce_index = 0;
    } else if (x < 2.5 / bounces) {
      x -= 2.25 / bounces;
      base_value = 7.5625 * x * x + 0.9375;
      bounce_index = 1;
    } else {
      x -= 2.625 / bounces;
      base_value = 7.5625 * x * x + 0.984375;
      bounce_index = 2;
    }

    const double classic_depth = 0.25 * qPow(0.25, bounce_index);
    const double shape = (1.0 - base_value) / classic_depth;
    const double bounce_retention = qMax(0.0, 1.0 - safe_decay);
    const double depth = safe_amplitude * 0.25 * qPow(bounce_retention, bounce_index) * shape;
    return 1.0 - depth;
  }
  case KEYFRAME_EASING_RANDOM:
  {
    // Seeded, repeatable smooth noise. Segment times also vary the seed so adjacent intervals
    // do not repeat the same random path.
    const int points = qBound(2, safe_count, 32);
    const double point = t * double(points);
    const int index = int(qFloor(point));
    const double f = point - double(index);
    const double smooth = f * f * (3.0 - 2.0 * f);
    const quint32 base_state = quint32(seed_value) ^ (quint32(start_time) * 1664525u)
        ^ (quint32(end_time) * 1013904223u) ^ 0x9e3779b9u;
    const auto noise_at = [base_state](int i) {
      quint32 value = base_state + quint32(i) * 0x6d2b79f5u + 0x9e3779b9u;
      value = (value ^ (value >> 16)) * 0x7feb352du;
      value = (value ^ (value >> 15)) * 0x846ca68bu;
      value ^= value >> 16;
      return (double(value & 0xffffu) / 32767.5) - 1.0;
    };
    const double noise0 = noise_at(index);
    const double noise1 = noise_at(index + 1);
    const double noise = noise0 + (noise1 - noise0) * smooth;
    return t + safe_strength * qSin(pi * t) * noise;
  }
  case KEYFRAME_EASING_STEP:
  {
    const int steps = qBound(2, step_size, 64);
    return qFloor(t * double(steps)) / double(steps);
  }
  default:
    return t;
  }
}

void delete_keyframes(QVector<EffectField *>& selected_key_fields, QVector<int> &selected_keys) {
  QVector<EffectField*> fields;
  QVector<int> key_indices;

  for (int i=0;i<selected_keys.size();i++) {
    bool added = false;
    for (int j=0;j<key_indices.size();j++) {
      if (key_indices.at(j) < selected_keys.at(i)) {
        key_indices.insert(j, selected_keys.at(i));
        fields.insert(j, selected_key_fields.at(i));
        added = true;
        break;
      }
    }
    if (!added) {
      key_indices.append(selected_keys.at(i));
      fields.append(selected_key_fields.at(i));
    }
  }

  if (fields.size() > 0) {
    ComboAction* ca = new ComboAction();
    for (int i=0;i<key_indices.size();i++) {
      ca->append(new KeyframeDelete(fields.at(i), key_indices.at(i)));
    }
    olive::UndoStack.push(ca);
    selected_keys.clear();
    selected_key_fields.clear();
    update_effect_ui();
  }
}

void apply_keyframe_easing(EffectField* field, int key, KeyframeEasing easing) {
  if (field == nullptr || key < 0 || key >= field->keyframes.size()) {
    return;
  }

  const EasedKeyframe result = compute_eased_keyframe(field, key, easing);
  EffectKeyframe& keyframe = field->keyframes[key];

  keyframe.type = result.type;
  keyframe.easing = result.easing;

  if (result.rebuild_handles) {
    keyframe.pre_handle_x = result.pre_handle_x;
    keyframe.pre_handle_y = result.pre_handle_y;
    keyframe.post_handle_x = result.post_handle_x;
    keyframe.post_handle_y = result.post_handle_y;
  }
}

void apply_keyframe_easing(QVector<EffectField *> &fields, QVector<int> &keys, KeyframeEasing easing) {
  if (fields.isEmpty() || fields.size() != keys.size()) {
    return;
  }

  ComboAction* ca = new ComboAction();

  for (int i=0;i<fields.size();i++) {
    EffectField* field = fields.at(i);
    const int index = keys.at(i);

    if (field == nullptr || index < 0 || index >= field->keyframes.size()) {
      continue;
    }

    const EasedKeyframe result = compute_eased_keyframe(field, index, easing);
    EffectKeyframe& keyframe = field->keyframes[index];

    if (keyframe.type != result.type) {
      ca->append(new SetInt(&keyframe.type, result.type));
    }
    if (keyframe.easing != result.easing) {
      ca->append(new SetInt(&keyframe.easing, result.easing));
    }

    if (result.rebuild_handles) {
      ca->append(new SetDouble(&keyframe.pre_handle_x, keyframe.pre_handle_x, result.pre_handle_x));
      ca->append(new SetDouble(&keyframe.pre_handle_y, keyframe.pre_handle_y, result.pre_handle_y));
      ca->append(new SetDouble(&keyframe.post_handle_x, keyframe.post_handle_x, result.post_handle_x));
      ca->append(new SetDouble(&keyframe.post_handle_y, keyframe.post_handle_y, result.post_handle_y));
    }
  }

  if (ca->hasActions()) {
    olive::UndoStack.push(ca);
    update_effect_ui();
  } else {
    delete ca;
  }
}
