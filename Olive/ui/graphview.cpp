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

#include "graphview.h"

#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QFontMetrics>
#include <QtMath>
#include <QHash>
#include <QSignalBlocker>
#include <QMutexLocker>
#include <algorithm>
#include <cfloat>
#include <cstring>
#include <cmath>

#include "global/config.h"
#include "global/math.h"
#include "panels/panels.h"
#include "panels/timeline.h"
#include "panels/viewer.h"
#include "timeline/sequence.h"
#include "effects/keyframe.h"
#include "undo/undo.h"
#include "undo/undostack.h"
#include "effects/effect.h"
#include "timeline/clip.h"
#include "rendering/renderfunctions.h"
#include "ui/menu.h"
#include "ui/smoothmotion.h"
#include "ui/styling.h"

namespace {

const double kGraphMinZoom = 0.001;
const double kGraphMaxZoom = 1000.0;
const double kGraphKeySize = 5.0;
const double kGraphHandleRadius = 3.5;
const double kGraphKeyHitRadius = 8.5;
const double kGraphHandleHitRadius = 7.5;
const double kGraphCurveHitTolerance = 5.0;

const int kBezierHandleNone = 1;
const int kBezierHandlePre = 2;
const int kBezierHandlePost = 3;

QVector<int> sort_keys_from_field(const EffectField* field) {
  QVector<int> sorted_keys;
  sorted_keys.reserve(field->keyframes.size());
  for (int k = 0; k < field->keyframes.size(); k++) {
    sorted_keys.append(k);
  }
  std::stable_sort(sorted_keys.begin(), sorted_keys.end(), [field](int a, int b) {
    return field->keyframes.at(a).time < field->keyframes.at(b).time;
  });
  return sorted_keys;
}

double nice_step_for(double raw) {
  if (!qIsFinite(raw) || raw <= 0.0) {
    return 1.0;
  }
  const double exponent = qFloor(std::log10(raw));
  const double base = qPow(10.0, exponent);
  const double fraction = raw / base;
  double nice_fraction;
  if (fraction <= 1.0) {
    nice_fraction = 1.0;
  } else if (fraction <= 2.0) {
    nice_fraction = 2.0;
  } else if (fraction <= 5.0) {
    nice_fraction = 5.0;
  } else {
    nice_fraction = 10.0;
  }
  return nice_fraction * base;
}

QString format_value(double value, int decimals) {
  decimals = qBound(0, decimals, 6);
  QString s = QString::number(value, 'f', decimals);
  if (s.contains(QLatin1Char('.'))) {
    while (s.endsWith(QLatin1Char('0'))) {
      s.chop(1);
    }
    if (s.endsWith(QLatin1Char('.'))) {
      s.chop(1);
    }
  }
  if (s == QStringLiteral("-0")) {
    s = QStringLiteral("0");
  }
  return s;
}

double point_distance_sq(const QPointF& a, const QPointF& b) {
  const double dx = a.x() - b.x();
  const double dy = a.y() - b.y();
  return (dx * dx) + (dy * dy);
}

void draw_keyframe_marker(QPainter& p, int type, const QPointF& pos, const QColor& color,
                          bool selected, bool hovered, const olive::styling::Theme& theme) {
  const double s = kGraphKeySize;
  const QColor outline = theme.dark ? QColor(14, 15, 17, 235) : QColor(255, 255, 255, 235);

  p.save();
  p.setBrush(color);
  p.setPen(QPen(outline, 1.4));

  switch (type) {
  case EFFECT_KEYFRAME_LINEAR:
  {
    QPolygonF diamond;
    diamond << QPointF(pos.x() - s, pos.y())
            << QPointF(pos.x(), pos.y() - s)
            << QPointF(pos.x() + s, pos.y())
            << QPointF(pos.x(), pos.y() + s);
    p.drawPolygon(diamond);
    break;
  }
  case EFFECT_KEYFRAME_BEZIER:
    p.drawEllipse(pos, s, s);
    break;
  case EFFECT_KEYFRAME_HOLD:
    p.drawRect(QRectF(pos.x() - s, pos.y() - s, s * 2.0, s * 2.0));
    break;
  }

  if (selected) {
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(theme.accent, 2.0));
    p.drawEllipse(pos, s + 2.0, s + 2.0);
  } else if (hovered) {
    QColor hover_ring = theme.text;
    hover_ring.setAlpha(190);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(hover_ring, 1.5));
    p.drawEllipse(pos, s + 1.5, s + 1.5);
  }

  p.restore();
}

}

QColor get_curve_color(int index, int length) {
  const bool dark = olive::styling::CurrentTheme().dark;
  int hue = (length > 1) ? qRound((double(index) / double(length)) * 360.0) : 210;
  hue %= 360;
  if (hue < 0) {
    hue += 360;
  }
  QColor c;
  c.setHsv(hue, dark ? 195 : 210, dark ? 255 : 175);
  return c;
}

GraphView::GraphView(QWidget* parent) :
  QWidget(parent),
  x_scroll(0),
  y_scroll(0),
  mousedown(false),
  panning(false),
  start_x(0),
  start_y(0),
  x_zoom(1.0),
  y_zoom(1.0),
  cache_signature_(0),
  cache_valid_(false),
  old_pre_handle_x(0.0),
  old_pre_handle_y(0.0),
  old_post_handle_x(0.0),
  old_post_handle_y(0.0),
  handle_field(-1),
  handle_index(-1),
  moved_keys(false),
  current_handle(kBezierHandleNone),
  row(nullptr),
  rect_select(false),
  rect_select_x(0),
  rect_select_y(0),
  rect_select_w(0),
  rect_select_h(0),
  rect_select_offset(0),
  visible_in(0),
  click_add(false),
  click_add_proc(false),
  click_add_field(nullptr),
  click_add_field_index(-1),
  click_add_key(-1),
    click_add_type(EFFECT_KEYFRAME_LINEAR),
  click_add_easing(KEYFRAME_EASING_LINEAR),
  mouse_inside_(false),

  hovered_key_field_(-1),
  hovered_key_index_(-1),
  hovered_handle_type_(kBezierHandleNone),
  hovered_handle_field_(-1),
  hovered_handle_key_(-1)
{
  applying_smooth_motion_ = false;
  x_zoom_motion_ = new olive::ui::SmoothScalar(this);
  y_zoom_motion_ = new olive::ui::SmoothScalar(this);
  x_scroll_motion_ = new olive::ui::SmoothScalar(this);
  y_scroll_motion_ = new olive::ui::SmoothScalar(this);
  x_zoom_motion_->SnapTo(x_zoom);
  y_zoom_motion_->SnapTo(y_zoom);
  x_scroll_motion_->SnapTo(x_scroll);
  y_scroll_motion_->SnapTo(y_scroll);

  connect(x_zoom_motion_, &olive::ui::SmoothScalar::valueChanged, this, [this](double v) {
    const bool previous = applying_smooth_motion_;
    applying_smooth_motion_ = true;
    set_zoom(v, y_zoom);
    update();
    applying_smooth_motion_ = previous;
  });
  connect(y_zoom_motion_, &olive::ui::SmoothScalar::valueChanged, this, [this](double v) {
    const bool previous = applying_smooth_motion_;
    applying_smooth_motion_ = true;
    set_zoom(x_zoom, v);
    update();
    applying_smooth_motion_ = previous;
  });
  connect(x_scroll_motion_, &olive::ui::SmoothScalar::valueChanged, this, [this](double v) {
    const bool previous = applying_smooth_motion_;
    applying_smooth_motion_ = true;
    set_scroll_x(qRound(v));
    update();
    applying_smooth_motion_ = previous;
  });
  connect(y_scroll_motion_, &olive::ui::SmoothScalar::valueChanged, this, [this](double v) {
    const bool previous = applying_smooth_motion_;
    applying_smooth_motion_ = true;
    set_scroll_y(qRound(v));
    update();
    applying_smooth_motion_ = previous;
  });

  setMouseTracking(true);
  setFocusPolicy(Qt::ClickFocus);
  setContextMenuPolicy(Qt::CustomContextMenu);
  connect(this, SIGNAL(customContextMenuRequested(const QPoint&)), this, SLOT(show_context_menu(const QPoint&)));
}

void GraphView::show_context_menu(const QPoint& pos) {
  Menu menu(this);

  Menu* easing_menu = new Menu(tr("Easing"));
  QAction* ease_both = easing_menu->addAction(tr("Ease In/Out"));
  ease_both->setData(KEYFRAME_EASING_IN_OUT);
  QAction* sharp_both = easing_menu->addAction(tr("Sharp In/Out (fast middle)"));
  sharp_both->setData(KEYFRAME_EASING_SHARP_IN_OUT);
  QAction* ease_in = easing_menu->addAction(tr("Ease In (arrive slowly)"));
  ease_in->setData(KEYFRAME_EASING_IN);
  QAction* ease_out = easing_menu->addAction(tr("Ease Out (leave slowly)"));
  ease_out->setData(KEYFRAME_EASING_OUT);
  QAction* elastic = easing_menu->addAction(tr("Elastic"));
  elastic->setData(KEYFRAME_EASING_ELASTIC);
  QAction* bounce = easing_menu->addAction(tr("Bounce"));
  bounce->setData(KEYFRAME_EASING_BOUNCE);
  QAction* random = easing_menu->addAction(tr("Random"));
  random->setData(KEYFRAME_EASING_RANDOM);
  QAction* step = easing_menu->addAction(tr("Step"));
  step->setData(KEYFRAME_EASING_STEP);

  const bool has_selection = (row != nullptr && !selected_keys.isEmpty());
  ease_both->setEnabled(has_selection);
  sharp_both->setEnabled(has_selection);
  ease_in->setEnabled(has_selection);
  ease_out->setEnabled(has_selection);
  elastic->setEnabled(has_selection);
  bounce->setEnabled(has_selection);
  random->setEnabled(has_selection);
  step->setEnabled(has_selection);

  // Connected per action: a QMenu::triggered() connection would also fire for actions added to a
  // submenu, applying the preset twice
  const QVector<QAction*> easing_actions = {ease_both, sharp_both, ease_in, ease_out,
                                             elastic, bounce, random, step};
  for (int i=0;i<easing_actions.size();i++) {
    QAction* action = easing_actions.at(i);
    connect(action, &QAction::triggered, this, [this, action]() {
      apply_easing(action->data().toInt());
    });
  }

  menu.addMenu(easing_menu);
  menu.addSeparator();

  QAction* zoom_to_selection = menu.addAction(tr("Zoom to Selection"));
  if (selected_keys.size() == 0 || row == nullptr) {
    zoom_to_selection->setEnabled(false);
  } else {
    connect(zoom_to_selection, SIGNAL(triggered(bool)), this, SLOT(set_view_to_selection()));
  }

  QAction* zoom_to_all = menu.addAction(tr("Zoom to Show All"));
  if (row == nullptr) {
    zoom_to_all->setEnabled(false);
  } else {
    connect(zoom_to_all, SIGNAL(triggered(bool)), this, SLOT(set_view_to_all()));
  }

  menu.addSeparator();

  QAction* reset_action = menu.addAction(tr("Reset View"));
  if (row == nullptr) {
    reset_action->setEnabled(false);
  } else {
    connect(reset_action, SIGNAL(triggered(bool)), this, SLOT(reset_view()));
  }

  menu.exec(mapToGlobal(pos));
}

void GraphView::reset_view() {
  set_zoom(1.0, 1.0);
  set_scroll_x(0);
  set_scroll_y(0);
  update();
}

void GraphView::set_view_to_selection() {
  if (row == nullptr || selected_keys.isEmpty()) {
    return;
  }

  long min_time = LONG_MAX;
  long max_time = LONG_MIN;
  double min_val = DBL_MAX;
  double max_val = -DBL_MAX;
  bool found = false;

  for (int i = 0; i < selected_keys.size(); i++) {
    const int field_index = selected_keys_fields.at(i);
    const int key_index = selected_keys.at(i);
    if (field_index < 0 || field_index >= row->FieldCount()) {
      continue;
    }
    EffectField* field = row->Field(field_index);
    if (field == nullptr || field->type() != EffectField::EFFECT_FIELD_DOUBLE
        || key_index < 0 || key_index >= field->keyframes.size()) {
      continue;
    }
    const EffectKeyframe& key = field->keyframes.at(key_index);
    min_time = qMin(key.time, min_time);
    max_time = qMax(key.time, max_time);
    min_val = qMin(key.data.toDouble(), min_val);
    max_val = qMax(key.data.toDouble(), max_val);
    found = true;
  }

  if (!found) {
    return;
  }

  const double clip_in = double(clip_in_frame());
  set_view_to_rect(double(min_time) - clip_in, min_val, double(max_time) - clip_in, max_val);
}

void GraphView::set_view_to_all() {
  if (row == nullptr) {
    return;
  }

  long min_time = LONG_MAX;
  long max_time = LONG_MIN;
  double min_val = DBL_MAX;
  double max_val = -DBL_MAX;
  bool can_set = false;

  auto add_field = [&](int i) {
    EffectField* field = row->Field(i);
    if (field == nullptr || field->type() != EffectField::EFFECT_FIELD_DOUBLE) {
      return;
    }
    for (int j = 0; j < field->keyframes.size(); j++) {
      const EffectKeyframe& key = field->keyframes.at(j);
      min_time = qMin(key.time, min_time);
      max_time = qMax(key.time, max_time);
      min_val = qMin(key.data.toDouble(), min_val);
      max_val = qMax(key.data.toDouble(), max_val);
      can_set = true;
    }
  };

  // Prefer visible curves, but fall back to all double fields if every curve is hidden.
  for (int i = 0; i < row->FieldCount(); i++) {
    if (i < field_visibility.size() && field_visibility.at(i)) {
      add_field(i);
    }
  }
  if (!can_set) {
    for (int i = 0; i < row->FieldCount(); i++) {
      add_field(i);
    }
  }

  if (can_set) {
    const double clip_in = double(clip_in_frame());
    set_view_to_rect(double(min_time) - clip_in, min_val, double(max_time) - clip_in, max_val);
  } else {
    reset_view();
  }
}

void GraphView::set_view_to_rect(double x1, double y1, double x2, double y2) {
  if (x2 < x1) {
    std::swap(x1, x2);
  }
  if (y2 < y1) {
    std::swap(y1, y2);
  }
  if (width() <= 0 || height() <= 0) {
    return;
  }

  const double x_diff = x2 - x1;
  const double y_diff = y2 - y1;
  const double x_pad = qMax(10.0, x_diff * 0.25);
  const double y_pad = qMax(10.0, y_diff * 0.25);
  const double x_range = qMax(1.0, x_diff + (x_pad * 2.0));
  const double y_range = qMax(1.0, y_diff + (y_pad * 2.0));

  double new_x_zoom = double(width()) / x_range;
  double new_y_zoom = double(height()) / y_range;
  new_x_zoom = qBound(kGraphMinZoom, new_x_zoom, kGraphMaxZoom);
  new_y_zoom = qBound(kGraphMinZoom, new_y_zoom, kGraphMaxZoom);

  set_zoom(new_x_zoom, new_y_zoom);
  set_scroll_x(qRound((x1 - x_pad) * x_zoom));
  set_scroll_y(qRound((y1 - y_pad) * y_zoom));
  update();
}

void GraphView::zoom_at(double factor, bool zoom_x, bool zoom_y, const QPoint& anchor) {
  if (!qIsFinite(factor) || factor <= 0.0 || width() <= 0 || height() <= 0
      || (!zoom_x && !zoom_y)) {
    return;
  }

  const double base_x_zoom = (x_zoom_motion_->active() ? x_zoom_motion_->target() : x_zoom);
  const double base_y_zoom = (y_zoom_motion_->active() ? y_zoom_motion_->target() : y_zoom);
  const double base_x_scroll = (x_scroll_motion_->active() ? x_scroll_motion_->target() : double(x_scroll));
  const double base_y_scroll = (y_scroll_motion_->active() ? y_scroll_motion_->target() : double(y_scroll));

  const double target_x_zoom = zoom_x
      ? qBound(kGraphMinZoom, base_x_zoom * factor, kGraphMaxZoom) : base_x_zoom;
  const double target_y_zoom = zoom_y
      ? qBound(kGraphMinZoom, base_y_zoom * factor, kGraphMaxZoom) : base_y_zoom;

  if (qFuzzyCompare(target_x_zoom, base_x_zoom) && qFuzzyCompare(target_y_zoom, base_y_zoom)) {
    return;
  }

  const double local_x = (double(anchor.x()) + base_x_scroll) / qMax(0.0001, base_x_zoom);
  const double value_y = (double(height()) + base_y_scroll - double(anchor.y())) / qMax(0.0001, base_y_zoom);
  const double target_scroll_x = zoom_x ? local_x * target_x_zoom - double(anchor.x()) : base_x_scroll;
  const double target_scroll_y = zoom_y ? double(anchor.y()) - double(height()) + value_y * target_y_zoom : base_y_scroll;

  const int duration = olive::ui::SmoothZoomDuration();
  if (zoom_x) {
    x_zoom_motion_->SetTarget(target_x_zoom, duration);
  }
  if (zoom_y) {
    y_zoom_motion_->SetTarget(target_y_zoom, duration);
  }
  if (zoom_x) {
    x_scroll_motion_->SetTarget(target_scroll_x, duration);
  }
  if (zoom_y) {
    y_scroll_motion_->SetTarget(target_scroll_y, duration);
  }
  update();
}

void GraphView::zoom_by(double factor) {
  zoom_at(factor, true, true, QPoint(width() / 2, height() / 2));
}

void GraphView::zoom_in() {
  zoom_by(1.25);
}

void GraphView::zoom_out() {
  zoom_by(0.8);
}

long GraphView::clip_in_frame() const {
  if (row != nullptr && row->GetParentEffect() != nullptr
      && row->GetParentEffect()->parent_clip != nullptr) {
    return row->GetParentEffect()->parent_clip->clip_in();
  }
  return 0;
}

long GraphView::timeline_in_frame() const {
  if (row != nullptr && row->GetParentEffect() != nullptr
      && row->GetParentEffect()->parent_clip != nullptr) {
    return row->GetParentEffect()->parent_clip->timeline_in();
  }
  return visible_in;
}

double GraphView::sequence_frame_rate() const {
  if (row != nullptr && row->GetParentEffect() != nullptr
      && row->GetParentEffect()->parent_clip != nullptr
      && row->GetParentEffect()->parent_clip->sequence != nullptr) {
    return row->GetParentEffect()->parent_clip->sequence->frame_rate;
  }
  return 30.0;
}

double GraphView::screen_x_time(double key_time) const {
  return (key_time - double(clip_in_frame())) * x_zoom - double(x_scroll);
}

double GraphView::screen_x_sequence(double seq_frame) const {
  return (seq_frame - double(timeline_in_frame())) * x_zoom - double(x_scroll);
}

double GraphView::screen_y_value(double value) const {
  return double(height()) + double(y_scroll) - (value * y_zoom);
}

long GraphView::get_value_x(int screen_x) const {
  long frame = qRound((double(screen_x) + double(x_scroll)) / x_zoom);
  if (row != nullptr) {
    frame += clip_in_frame();
  }
  return frame;
}

double GraphView::get_value_y(int screen_y) const {
  return (double(height()) + double(y_scroll) - double(screen_y)) / y_zoom;
}

bool GraphView::is_key_selected(int field, int key) const {
  for (int i = 0; i < selected_keys.size(); i++) {
    if (selected_keys.at(i) == key && selected_keys_fields.at(i) == field) {
      return true;
    }
  }
  return false;
}

int GraphView::selected_keyframe_count() const {
  return selected_keys.size();
}

bool GraphView::has_selection() const {
  return !selected_keys.isEmpty();
}

int GraphView::total_keyframe_count() const {
  int count = 0;
  if (row != nullptr) {
    for (int i = 0; i < row->FieldCount(); i++) {
      EffectField* field = row->Field(i);
      if (field != nullptr && field->type() == EffectField::EFFECT_FIELD_DOUBLE) {
        count += field->keyframes.size();
      }
    }
  }
  return count;
}

QPointF GraphView::key_screen_pos(int field_index, int key_index) const {
  if (row == nullptr || field_index < 0 || field_index >= row->FieldCount()) {
    return QPointF();
  }
  EffectField* field = row->Field(field_index);
  if (field == nullptr || key_index < 0 || key_index >= field->keyframes.size()) {
    return QPointF();
  }
  const EffectKeyframe& key = field->keyframes.at(key_index);
  return QPointF(screen_x_time(double(key.time)), screen_y_value(key.data.toDouble()));
}

QPointF GraphView::handle_screen_pos(int field_index, int key_index, bool post) const {
  if (row == nullptr || field_index < 0 || field_index >= row->FieldCount()) {
    return QPointF();
  }
  EffectField* field = row->Field(field_index);
  if (field == nullptr || key_index < 0 || key_index >= field->keyframes.size()) {
    return QPointF();
  }
  const EffectKeyframe& key = field->keyframes.at(key_index);
  const QPointF key_pos = key_screen_pos(field_index, key_index);
  const double handle_x = field->GetValidKeyframeHandlePosition(key_index, post);
  const double handle_y = post ? key.post_handle_y : key.pre_handle_y;
  return QPointF(key_pos.x() + (handle_x * x_zoom), key_pos.y() - (handle_y * y_zoom));
}

quint64 GraphView::compute_cache_signature() const {
  quint64 h = 1469598103934665603ULL;
  auto mix = [&h](quint64 v) {
    h ^= v;
    h *= 1099511628211ULL;
  };
  auto mix_double = [&mix](double d) {
    quint64 bits = 0;
    std::memcpy(&bits, &d, sizeof(bits));
    mix(bits);
  };

  mix(quint64(reinterpret_cast<quintptr>(row)));
  mix(quint64(qMax(0, width())));
  mix(quint64(qMax(0, height())));
  mix(quint64(x_scroll));
  mix(quint64(y_scroll));
  mix_double(x_zoom);
  mix_double(y_zoom);
  mix(quint64(clip_in_frame()));
  mix(quint64(timeline_in_frame()));
  mix_double(sequence_frame_rate());
  mix(quint64(qHash(font().key())));

  const olive::styling::Theme theme = olive::styling::CurrentTheme();
  mix(quint64(theme.field.rgba()));
  mix(quint64(theme.border.rgba()));
  mix(quint64(theme.text.rgba()));
  mix(quint64(theme.disabled_text.rgba()));
  mix(quint64(theme.surface.rgba()));
  mix(quint64(theme.accent.rgba()));
  mix(quint64(theme.dark ? 1 : 0));

  mix(quint64(field_visibility.size()));
  if (row != nullptr) {
    mix(quint64(row->FieldCount()));
    for (int i = 0; i < row->FieldCount(); i++) {
      mix((i < field_visibility.size() && field_visibility.at(i)) ? 1 : 0);
      EffectField* field = row->Field(i);
      if (field == nullptr) {
        mix(0);
        continue;
      }
      mix(quint64(field->type()));
      if (field->type() == EffectField::EFFECT_FIELD_DOUBLE) {
        mix(quint64(field->keyframes.size()));
        for (int j = 0; j < field->keyframes.size(); j++) {
          const EffectKeyframe& key = field->keyframes.at(j);
          mix(quint64(key.time));
          mix_double(key.data.toDouble());
          mix(quint64(key.type));
          mix(quint64(key.easing));
          mix_double(key.easing_strength);
          mix(quint64(key.easing_count));
          mix(quint64(key.easing_seed));
          mix(quint64(key.easing_step_size));
          mix_double(key.easing_amplitude);
          mix_double(key.easing_decay);
          mix_double(key.pre_handle_x);
          mix_double(key.pre_handle_y);
          mix_double(key.post_handle_x);
          mix_double(key.post_handle_y);
        }
      }
    }
  } else {
    mix(0);
  }

  return h;
}

void GraphView::ensure_cache() {
  if (width() <= 0 || height() <= 0) {
    return;
  }
  const quint64 signature = compute_cache_signature();
  const qreal dpr = devicePixelRatioF() > 0.0 ? devicePixelRatioF() : 1.0;
  const QSize cache_size(qMax(1, qCeil(width() * dpr)), qMax(1, qCeil(height() * dpr)));
  if (cache_valid_ && signature == cache_signature_
      && !cache_pixmap_.isNull() && cache_pixmap_.size() == cache_size
      && qFuzzyCompare(cache_pixmap_.devicePixelRatio(), dpr)) {
    return;
  }
  cache_signature_ = signature;
  cache_valid_ = true;
  build_cache();
}

void GraphView::draw_grid_lines(QPainter& p, const olive::styling::Theme& theme) const {
  const int w = width();
  const int h = height();
  if (w <= 0 || h <= 0 || row == nullptr) {
    return;
  }

  QColor minor = theme.border;
  minor.setAlpha(theme.dark ? 46 : 62);
  QColor major = theme.border;
  major.setAlpha(theme.dark ? 105 : 125);
  QColor zero = theme.text;
  zero.setAlpha(theme.dark ? 58 : 68);

  QVector<QLineF> minor_lines;
  QVector<QLineF> major_lines;

  // Vertical lines in sequence frames, aligned with the timecode header's seconds.
  const double fps = qMax(1.0, sequence_frame_rate());
  static const double second_steps[] = { 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900,
                                         1800, 3600, 7200, 14400, 43200, 86400 };
  const int second_step_count = int(sizeof(second_steps) / sizeof(second_steps[0]));
  double seconds = second_steps[0];
  int step_index = 0;
  while (step_index + 1 < second_step_count && (seconds * fps * x_zoom) < 90.0) {
    step_index++;
    seconds = second_steps[step_index];
  }
  while ((seconds * fps * x_zoom) < 90.0 && seconds < 1e9) {
    seconds *= 2.0;
  }
  const double frames_per_step = qMax(1.0, seconds * fps);
  const double major_px_x = frames_per_step * x_zoom;
  int subdiv_x = 1;
  if ((major_px_x / 5.0) >= 16.0) {
    subdiv_x = 5;
  } else if ((major_px_x / 2.0) >= 16.0) {
    subdiv_x = 2;
  }

  const double seq_left = double(timeline_in_frame()) + (double(x_scroll) / x_zoom);
  const double seq_right = double(timeline_in_frame()) + (double(x_scroll + w) / x_zoom);
  double k_start = qFloor(seq_left / frames_per_step);
  double k_end = qCeil(seq_right / frames_per_step);
  if (k_end - k_start > 400.0) {
    k_end = k_start + 400.0;
  }
  for (double k = k_start; k <= k_end; k += 1.0) {
    const double seq = k * frames_per_step;
    const double x = screen_x_sequence(seq);
    if (x >= -1.0 && x <= double(w) + 1.0) {
      const int ix = qRound(x);
      major_lines.append(QLineF(ix, 0, ix, h));
    }
    if (subdiv_x > 1) {
      for (int s = 1; s < subdiv_x; s++) {
        const double sub_seq = seq + (frames_per_step * double(s) / double(subdiv_x));
        const double sx = screen_x_sequence(sub_seq);
        if (sx >= -1.0 && sx <= double(w) + 1.0) {
          const int isx = qRound(sx);
          minor_lines.append(QLineF(isx, 0, isx, h));
        }
      }
    }
  }

  // Horizontal lines at nice value increments.
  const double step = nice_step_for(64.0 / y_zoom);
  const double major_px_y = step * y_zoom;
  int subdiv_y = 1;
  if ((major_px_y / 5.0) >= 14.0) {
    subdiv_y = 5;
  } else if ((major_px_y / 2.0) >= 14.0) {
    subdiv_y = 2;
  }

  const double bottom = double(y_scroll) / y_zoom;
  const double top = (double(h) + double(y_scroll)) / y_zoom;
  double k_start_y = qFloor(bottom / step);
  double k_end_y = qCeil(top / step);
  if (k_end_y - k_start_y > 400.0) {
    k_end_y = k_start_y + 400.0;
  }
  for (double k = k_start_y; k <= k_end_y; k += 1.0) {
    const double value = k * step;
    const double y = screen_y_value(value);
    if (y >= -1.0 && y <= double(h) + 1.0) {
      const int iy = qRound(y);
      major_lines.append(QLineF(0, iy, w, iy));
    }
    if (subdiv_y > 1) {
      for (int s = 1; s < subdiv_y; s++) {
        const double sub_value = value + (step * double(s) / double(subdiv_y));
        const double sy = screen_y_value(sub_value);
        if (sy >= -1.0 && sy <= double(h) + 1.0) {
          const int isy = qRound(sy);
          minor_lines.append(QLineF(0, isy, w, isy));
        }
      }
    }
  }

  p.save();
  p.setRenderHint(QPainter::Antialiasing, false);
  if (!minor_lines.isEmpty()) {
    p.setPen(QPen(minor, 1.0));
    p.drawLines(minor_lines);
  }
  if (!major_lines.isEmpty()) {
    p.setPen(QPen(major, 1.0));
    p.drawLines(major_lines);
  }
  if (bottom <= 0.0 && top >= 0.0) {
    const int zero_y = qRound(screen_y_value(0.0));
    p.setPen(QPen(zero, 1.0));
    p.drawLine(0, zero_y, w, zero_y);
  }
  p.restore();
}

void GraphView::draw_axis_labels(QPainter& p, const olive::styling::Theme& theme) const {
  const int w = width();
  const int h = height();
  if (w <= 0 || h <= 0 || row == nullptr) {
    return;
  }

  const double step = nice_step_for(64.0 / y_zoom);
  int decimals = 0;
  if (step < 1.0) {
    decimals = qBound(0, int(qCeil(-std::log10(step))), 4);
  }
  const double bottom = double(y_scroll) / y_zoom;
  const double top = (double(h) + double(y_scroll)) / y_zoom;
  double k_start = qFloor(bottom / step);
  double k_end = qCeil(top / step);
  if (k_end - k_start > 400.0) {
    k_end = k_start + 400.0;
  }

  const QFontMetrics fm(p.font());
  QColor box_bg = theme.surface;
  box_bg.setAlpha(205);
  QColor box_border = theme.border;
  box_border.setAlpha(150);

  p.save();
  p.setRenderHint(QPainter::Antialiasing, true);
  const double box_h = double(fm.height()) + 4.0;
  for (double k = k_start; k <= k_end; k += 1.0) {
    double value = k * step;
    if (qAbs(value) < step * 1e-6) {
      value = 0.0;
    }
    const double y = screen_y_value(value);
    if (y < (box_h * 0.5) + 4.0 || y > double(h) - (box_h * 0.5) - 4.0) {
      continue;
    }

    const QString text = format_value(value, decimals);
    const double text_w = double(fm.horizontalAdvance(text));
    const QRectF box(8.0, y - (box_h * 0.5), text_w + 12.0, box_h);

    p.setPen(QPen(box_border, 1.0));
    p.setBrush(box_bg);
    p.drawRoundedRect(box, 4.0, 4.0);
    p.setPen(theme.disabled_text);
    p.drawText(box, Qt::AlignCenter, text);
  }
  p.restore();
}

void GraphView::build_cache() {
  const olive::styling::Theme theme = olive::styling::CurrentTheme();

  if (width() <= 0 || height() <= 0) {
    cache_pixmap_ = QPixmap();
    cached_keys_.clear();
    cached_segments_.clear();
    return;
  }

  const qreal dpr = devicePixelRatioF() > 0.0 ? devicePixelRatioF() : 1.0;
  const QSize cache_size(qMax(1, qCeil(width() * dpr)), qMax(1, qCeil(height() * dpr)));
  cache_pixmap_ = QPixmap(cache_size);
  cache_pixmap_.setDevicePixelRatio(dpr);
  cache_pixmap_.fill(theme.field);
  cached_keys_.clear();
  cached_segments_.clear();

  if (row == nullptr) {
    return;
  }

  QPainter p(&cache_pixmap_);
  draw_grid_lines(p, theme);

  const double tolerance = kGraphCurveHitTolerance;
  const int field_count = row->FieldCount();

  p.setRenderHint(QPainter::Antialiasing, true);
  p.setClipRect(0, 0, width(), height());

  for (int i = field_count - 1; i >= 0; i--) {
    if (i >= field_visibility.size() || !field_visibility.at(i)) {
      continue;
    }
    EffectField* field = row->Field(i);
    if (field == nullptr || field->type() != EffectField::EFFECT_FIELD_DOUBLE) {
      continue;
    }
    const QVector<int> sorted_keys = sort_keys_from_field(field);
    if (sorted_keys.isEmpty()) {
      continue;
    }

    QColor color = get_curve_color(i, field_count);
    QPen pen(color, 2.0);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);

    QPainterPath field_path;

    const int first_index = sorted_keys.first();
    const QPointF first_pos = key_screen_pos(i, first_index);
    field_path.moveTo(0.0, first_pos.y());
    field_path.lineTo(first_pos);
    if (first_pos.x() > 0.0) {
      QPainterPath extension;
      extension.moveTo(0.0, first_pos.y());
      extension.lineTo(first_pos);
      CachedSegment segment;
      segment.field_index = i;
      segment.add_type = field->keyframes.at(first_index).type;
      segment.add_easing = field->keyframes.at(first_index).easing;
      segment.path = extension;
      segment.bounds = extension.controlPointRect().adjusted(-tolerance, -tolerance, tolerance, tolerance);
      cached_segments_.append(segment);
    }

    for (int j = 1; j < sorted_keys.size(); j++) {
      const int prev_index = sorted_keys.at(j - 1);
      const int key_index = sorted_keys.at(j);
      const EffectKeyframe& last_key = field->keyframes.at(prev_index);
      const EffectKeyframe& key = field->keyframes.at(key_index);

      const QPointF p0 = key_screen_pos(i, prev_index);
      const QPointF p1 = key_screen_pos(i, key_index);

      QPainterPath segment_path;
      segment_path.moveTo(p0);

      if (last_key.type == EFFECT_KEYFRAME_HOLD) {
        segment_path.lineTo(p1.x(), p0.y());
        segment_path.lineTo(p1);
      } else if (last_key.easing == KEYFRAME_EASING_ELASTIC
                 || last_key.easing == KEYFRAME_EASING_BOUNCE
                 || last_key.easing == KEYFRAME_EASING_RANDOM
                 || last_key.easing == KEYFRAME_EASING_STEP) {
        const int samples = 64;
        for (int sample = 1; sample <= samples; sample++) {
          const double progress = double(sample) / double(samples);
          const double eased = evaluate_keyframe_easing(last_key.easing, progress,
                                                         last_key.time, key.time,
                                                         last_key.easing_strength,
                                                         last_key.easing_count,
                                                         last_key.easing_seed,
                                                         last_key.easing_step_size,
                                                         last_key.easing_amplitude,
                                                         last_key.easing_decay);
          const double value = double_lerp(last_key.data.toDouble(), key.data.toDouble(), eased);
          segment_path.lineTo(p0.x() + (p1.x() - p0.x()) * progress, screen_y_value(value));
        }
      } else if (last_key.type == EFFECT_KEYFRAME_BEZIER || key.type == EFFECT_KEYFRAME_BEZIER) {
        if (last_key.type == EFFECT_KEYFRAME_BEZIER && key.type == EFFECT_KEYFRAME_BEZIER) {
          const double last_post = field->GetValidKeyframeHandlePosition(prev_index, true);
          const double next_pre = field->GetValidKeyframeHandlePosition(key_index, false);
          segment_path.cubicTo(QPointF(p0.x() + (last_post * x_zoom), p0.y() - (last_key.post_handle_y * y_zoom)),
                               QPointF(p1.x() + (next_pre * x_zoom), p1.y() - (key.pre_handle_y * y_zoom)),
                               p1);
        } else if (key.type == EFFECT_KEYFRAME_LINEAR) {
          const double last_post = field->GetValidKeyframeHandlePosition(prev_index, true);
          segment_path.quadTo(QPointF(p0.x() + (last_post * x_zoom), p0.y() - (last_key.post_handle_y * y_zoom)), p1);
        } else {
          const double next_pre = field->GetValidKeyframeHandlePosition(key_index, false);
          segment_path.quadTo(QPointF(p1.x() + (next_pre * x_zoom), p1.y() - (key.pre_handle_y * y_zoom)), p1);
        }
      } else {
        segment_path.lineTo(p1);
      }

      CachedSegment segment;
      segment.field_index = i;
      segment.add_type = last_key.type;
      segment.add_easing = last_key.easing;
      segment.path = segment_path;
      segment.bounds = segment_path.controlPointRect().adjusted(-tolerance, -tolerance, tolerance, tolerance);
      cached_segments_.append(segment);
      field_path.addPath(segment_path);
    }

    const int last_index = sorted_keys.last();
    const QPointF last_pos = key_screen_pos(i, last_index);
    if (last_pos.x() < double(width())) {
      field_path.lineTo(double(width()), last_pos.y());

      QPainterPath extension;
      extension.moveTo(last_pos);
      extension.lineTo(double(width()), last_pos.y());
      CachedSegment segment;
      segment.field_index = i;
      segment.add_type = field->keyframes.at(last_index).type;
      segment.add_easing = field->keyframes.at(last_index).easing;
      segment.path = extension;
      segment.bounds = extension.controlPointRect().adjusted(-tolerance, -tolerance, tolerance, tolerance);
      cached_segments_.append(segment);
    }

    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawPath(field_path);

    for (int j = 0; j < sorted_keys.size(); j++) {
      const int key_index = sorted_keys.at(j);
      CachedKey cached_key;
      cached_key.field_index = i;
      cached_key.key_index = key_index;
      cached_key.pos = key_screen_pos(i, key_index);
      cached_keys_.append(cached_key);
    }
  }

  // Draw all keyframe markers above all curves.
  for (int k = 0; k < cached_keys_.size(); k++) {
    const CachedKey& cached_key = cached_keys_.at(k);
    EffectField* field = row->Field(cached_key.field_index);
    if (field == nullptr || cached_key.key_index < 0 || cached_key.key_index >= field->keyframes.size()) {
      continue;
    }
    const EffectKeyframe& key = field->keyframes.at(cached_key.key_index);
    const QColor color = get_curve_color(cached_key.field_index, field_count);
    draw_keyframe_marker(p, key.type, cached_key.pos, color, false, false, theme);
  }

  draw_axis_labels(p, theme);
}

void GraphView::draw_selection_overlay(QPainter& p, const olive::styling::Theme& theme) const {
  if (row == nullptr) {
    return;
  }

  p.save();
  p.setClipRect(0, 0, width(), height());
  p.setRenderHint(QPainter::Antialiasing, true);
  const int field_count = row->FieldCount();

  for (int i = 0; i < selected_keys.size(); i++) {
    const int field_index = selected_keys_fields.at(i);
    const int key_index = selected_keys.at(i);
    if (field_index < 0 || field_index >= field_count) {
      continue;
    }
    if (field_index < field_visibility.size() && !field_visibility.at(field_index)) {
      continue;
    }
    EffectField* field = row->Field(field_index);
    if (field == nullptr || field->type() != EffectField::EFFECT_FIELD_DOUBLE
        || key_index < 0 || key_index >= field->keyframes.size()) {
      continue;
    }

    const EffectKeyframe& key = field->keyframes.at(key_index);
    const QPointF pos = key_screen_pos(field_index, key_index);
    const QColor color = get_curve_color(field_index, field_count);
    draw_keyframe_marker(p, key.type, pos, color, true, false, theme);

    if (key.type == EFFECT_KEYFRAME_BEZIER) {
      const QPointF pre = handle_screen_pos(field_index, key_index, false);
      const QPointF post = handle_screen_pos(field_index, key_index, true);

      QColor handle_line = color;
      handle_line.setAlpha(165);
      p.setPen(QPen(handle_line, 1.2));
      p.setBrush(Qt::NoBrush);
      p.drawLine(pos, pre);
      p.drawLine(pos, post);

      const QPointF handles[2] = { pre, post };
      const int handle_types[2] = { kBezierHandlePre, kBezierHandlePost };
      for (int h = 0; h < 2; h++) {
        const bool hovered = (hovered_handle_field_ == field_index
                              && hovered_handle_key_ == key_index
                              && hovered_handle_type_ == handle_types[h]);
        const double radius = hovered ? (kGraphHandleRadius + 1.0) : kGraphHandleRadius;
        p.setPen(QPen(theme.dark ? QColor(14, 15, 17, 235) : QColor(255, 255, 255, 235), 1.2));
        p.setBrush(hovered ? theme.accent : color);
        p.drawEllipse(handles[h], radius, radius);
      }
    }
  }

  if (hovered_key_field_ >= 0 && hovered_key_index_ >= 0
      && !is_key_selected(hovered_key_field_, hovered_key_index_)) {
    EffectField* field = row->Field(hovered_key_field_);
    if (field != nullptr && field->type() == EffectField::EFFECT_FIELD_DOUBLE
        && hovered_key_index_ < field->keyframes.size()
        && (hovered_key_field_ >= field_visibility.size() || field_visibility.at(hovered_key_field_))) {
      const QPointF pos = key_screen_pos(hovered_key_field_, hovered_key_index_);
      QColor hover_ring = theme.text;
      hover_ring.setAlpha(190);
      p.setPen(QPen(hover_ring, 1.5));
      p.setBrush(Qt::NoBrush);
      p.drawEllipse(pos, kGraphKeySize + 1.5, kGraphKeySize + 1.5);
    }
  }

  p.restore();
}

void GraphView::draw_playhead(QPainter& p, const olive::styling::Theme& theme) const {
  if (row == nullptr || panel_sequence_viewer == nullptr || panel_sequence_viewer->seq == nullptr) {
    return;
  }

  const double x = screen_x_sequence(double(panel_sequence_viewer->seq->playhead));
  if (x < -1.0 || x > double(width()) + 1.0) {
    return;
  }

  p.save();
  p.setRenderHint(QPainter::Antialiasing, true);
  QColor glow = theme.accent;
  glow.setAlpha(38);
  p.setPen(QPen(glow, 5.0));
  p.drawLine(QPointF(x, 0.0), QPointF(x, double(height())));
  p.setPen(QPen(theme.accent, 1.5));
  p.drawLine(QPointF(x, 0.0), QPointF(x, double(height())));
  p.restore();
}

void GraphView::draw_empty_state(QPainter& p, const olive::styling::Theme& theme, const QString& message) const {
  if (message.isEmpty()) {
    return;
  }
  p.save();
  p.setPen(theme.disabled_text);
  p.drawText(rect().adjusted(24, 24, -24, -24), Qt::AlignCenter | Qt::TextWordWrap, message);
  p.restore();
}

void GraphView::draw_readout(QPainter& p, const olive::styling::Theme& theme) const {
  if (row == nullptr) {
    return;
  }

  bool valid = false;
  bool show_color = false;
  QString title;
  QString timecode;
  QString value_text;
  QColor color;

  auto fill_from_key = [&](int field_index, int key_index) {
    if (field_index < 0 || field_index >= row->FieldCount()) {
      return false;
    }
    EffectField* field = row->Field(field_index);
    if (field == nullptr || field->type() != EffectField::EFFECT_FIELD_DOUBLE
        || key_index < 0 || key_index >= field->keyframes.size()) {
      return false;
    }
    const EffectKeyframe& key = field->keyframes.at(key_index);
    const long seq_frame = key.time - clip_in_frame() + timeline_in_frame();
    timecode = frame_to_timecode(seq_frame, olive::CurrentConfig.timecode_view, sequence_frame_rate());
    const int decimals = qBound(1, int(qCeil(std::log10(qMax(1.0, y_zoom)))) + 1, 4);
    value_text = format_value(key.data.toDouble(), decimals);
    title = row->name();
    color = get_curve_color(field_index, row->FieldCount());
    show_color = true;
    return true;
  };

  if (moved_keys && current_handle == kBezierHandleNone && !selected_keys.isEmpty()) {
    valid = fill_from_key(selected_keys_fields.first(), selected_keys.first());
  } else if (current_handle != kBezierHandleNone && handle_field >= 0) {
    valid = fill_from_key(handle_field, handle_index);
  } else if (hovered_key_field_ >= 0 && hovered_key_index_ >= 0) {
    valid = fill_from_key(hovered_key_field_, hovered_key_index_);
  } else if (mouse_inside_) {
    const double seq_frame = qRound((double(mouse_pos_.x()) + double(x_scroll)) / x_zoom) + double(timeline_in_frame());
    timecode = frame_to_timecode(long(seq_frame), olive::CurrentConfig.timecode_view, sequence_frame_rate());
    const int decimals = qBound(1, int(qCeil(std::log10(qMax(1.0, y_zoom)))) + 1, 4);
    value_text = format_value(get_value_y(mouse_pos_.y()), decimals);
    show_color = false;
    valid = true;
  }

  if (!valid) {
    return;
  }

  QString text;
  if (show_color) {
    text = title + QStringLiteral("   ") + timecode + QStringLiteral("   ") + value_text;
  } else {
    text = timecode + QStringLiteral("   ") + value_text;
  }

  const QFontMetrics fm(p.font());
  const double text_w = double(fm.horizontalAdvance(text));
  const double dot_space = show_color ? 14.0 : 0.0;
  const double box_w = text_w + dot_space + 20.0;
  const double box_h = double(fm.height()) + 10.0;
  const double margin = 8.0;
  const double box_x = qMax(margin, double(width()) - box_w - margin);
  const QRectF box(box_x, double(height()) - box_h - margin, box_w, box_h);

  QColor bg = theme.surface;
  bg.setAlpha(235);

  p.save();
  p.setRenderHint(QPainter::Antialiasing, true);
  p.setPen(QPen(theme.border, 1.0));
  p.setBrush(bg);
  p.drawRoundedRect(box, 5.0, 5.0);

  double text_x = box.left() + 10.0;
  if (show_color) {
    const QPointF dot_center(box.left() + 10.0, box.center().y());
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(dot_center, 3.5, 3.5);
    text_x += dot_space;
  }
  p.setPen(theme.text);
  p.drawText(QRectF(text_x, box.top(), box.right() - text_x - 8.0, box.height()),
             Qt::AlignVCenter | Qt::AlignLeft, text);
  p.restore();
}

void GraphView::paintEvent(QPaintEvent*) {
  if (width() <= 0 || height() <= 0) {
    return;
  }

  const olive::styling::Theme theme = olive::styling::CurrentTheme();
  ensure_cache();

  QPainter p(this);
  if (!cache_pixmap_.isNull()) {
    p.drawPixmap(0, 0, cache_pixmap_);
  } else {
    p.fillRect(rect(), theme.field);
  }

  draw_playhead(p, theme);

  QString empty_message;
  if (row == nullptr) {
    empty_message = tr("Select a keyframed property to edit its curve.");
  } else {
    bool any_visible_double = false;
    bool any_visible_keys = false;
    bool any_keys = false;
    for (int i = 0; i < row->FieldCount(); i++) {
      EffectField* field = row->Field(i);
      if (field != nullptr && field->type() == EffectField::EFFECT_FIELD_DOUBLE) {
        const bool visible = (i < field_visibility.size() && field_visibility.at(i));
        if (!field->keyframes.isEmpty()) {
          any_keys = true;
          if (visible) {
            any_visible_keys = true;
          }
        }
        if (visible) {
          any_visible_double = true;
        }
      }
    }
    if (!any_visible_double) {
      empty_message = tr("All curves are hidden.\nTurn on a property below to show its curve.");
    } else if (!any_visible_keys) {
      if (any_keys) {
        empty_message = tr("No keyframes on the visible curves.\nTurn on a hidden curve or add a keyframe.");
      } else {
        empty_message = tr("No keyframes yet.\nPress the keyframe button to add the first key.");
      }
    }
  }

  if (!empty_message.isEmpty()) {
    draw_empty_state(p, theme, empty_message);
  } else {
    draw_selection_overlay(p, theme);
    if (rect_select) {
      const QRect select_rect = QRect(rect_select_x, rect_select_y, rect_select_w, rect_select_h).normalized();
      QColor fill = theme.accent;
      fill.setAlpha(40);
      p.save();
      p.setRenderHint(QPainter::Antialiasing, true);
      p.setPen(QPen(theme.accent, 1.0));
      p.setBrush(fill);
      p.drawRect(select_rect);
      p.restore();
    }
    draw_readout(p, theme);
  }

  p.setRenderHint(QPainter::Antialiasing, false);
  p.setPen(theme.border);
  p.setBrush(Qt::NoBrush);
  p.drawRect(QRect(0, 0, width() - 1, height() - 1));
}

void GraphView::update_hover(const QPoint& pos) {
  mouse_pos_ = pos;
  mouse_inside_ = rect().contains(pos);
  hovered_key_field_ = -1;
  hovered_key_index_ = -1;
  hovered_handle_type_ = kBezierHandleNone;
  hovered_handle_field_ = -1;
  hovered_handle_key_ = -1;
  click_add = false;

  if (row == nullptr || !mouse_inside_) {
    unsetCursor();
    return;
  }

  if (panel_timeline != nullptr && panel_timeline->tool == TIMELINE_TOOL_HAND) {
    setCursor(Qt::OpenHandCursor);
    return;
  }

  ensure_cache();
  const QPointF mouse(pos);

  double best_key_dist = kGraphKeyHitRadius * kGraphKeyHitRadius;
  for (int i = 0; i < cached_keys_.size(); i++) {
    const CachedKey& key = cached_keys_.at(i);
    const double dist = point_distance_sq(mouse, key.pos);
    if (dist < best_key_dist) {
      best_key_dist = dist;
      hovered_key_field_ = key.field_index;
      hovered_key_index_ = key.key_index;
    }
  }
  if (hovered_key_field_ >= 0) {
    setCursor(Qt::SizeAllCursor);
    return;
  }

  double best_handle_dist = kGraphHandleHitRadius * kGraphHandleHitRadius;
  for (int i = 0; i < selected_keys.size(); i++) {
    const int field_index = selected_keys_fields.at(i);
    const int key_index = selected_keys.at(i);
    if (field_index < 0 || field_index >= row->FieldCount()) {
      continue;
    }
    if (field_index < field_visibility.size() && !field_visibility.at(field_index)) {
      continue;
    }
    EffectField* field = row->Field(field_index);
    if (field == nullptr || field->type() != EffectField::EFFECT_FIELD_DOUBLE
        || key_index < 0 || key_index >= field->keyframes.size()) {
      continue;
    }
    const EffectKeyframe& key = field->keyframes.at(key_index);
    if (key.type != EFFECT_KEYFRAME_BEZIER) {
      continue;
    }

    const QPointF pre = handle_screen_pos(field_index, key_index, false);
    double dist = point_distance_sq(mouse, pre);
    if (dist < best_handle_dist) {
      best_handle_dist = dist;
      hovered_handle_type_ = kBezierHandlePre;
      hovered_handle_field_ = field_index;
      hovered_handle_key_ = key_index;
    }
    const QPointF post = handle_screen_pos(field_index, key_index, true);
    dist = point_distance_sq(mouse, post);
    if (dist < best_handle_dist) {
      best_handle_dist = dist;
      hovered_handle_type_ = kBezierHandlePost;
      hovered_handle_field_ = field_index;
      hovered_handle_key_ = key_index;
    }
  }
  if (hovered_handle_type_ != kBezierHandleNone) {
    setCursor(Qt::SizeAllCursor);
    return;
  }

  const QRectF mouse_rect(mouse.x() - kGraphCurveHitTolerance,
                          mouse.y() - kGraphCurveHitTolerance,
                          kGraphCurveHitTolerance * 2.0,
                          kGraphCurveHitTolerance * 2.0);
  for (int i = 0; i < cached_segments_.size(); i++) {
    const CachedSegment& segment = cached_segments_.at(i);
    if (segment.bounds.intersects(mouse_rect) && segment.path.intersects(mouse_rect)) {
      click_add = true;
      click_add_field = row->Field(segment.field_index);
      click_add_type = segment.add_type;
      click_add_easing = segment.add_easing;
      setCursor(Qt::CrossCursor);
      return;
    }
  }

  unsetCursor();
}

void GraphView::mousePressEvent(QMouseEvent* event) {
  if (row == nullptr || width() <= 0 || height() <= 0) {
    return;
  }

  setFocus(Qt::MouseFocusReason);
  mousedown = true;
  panning = false;
  start_x = event->pos().x();
  start_y = event->pos().y();
  mouse_pos_ = event->pos();
  mouse_inside_ = rect().contains(event->pos());
  moved_keys = false;
  current_handle = kBezierHandleNone;
  click_add_proc = false;
  handle_field = -1;
  handle_index = -1;

  if (event->button() == Qt::MiddleButton
      || (panel_timeline != nullptr && panel_timeline->tool == TIMELINE_TOOL_HAND)) {
    panning = true;
    setCursor(Qt::ClosedHandCursor);
    return;
  }
  if (event->button() != Qt::LeftButton) {
    mousedown = false;
    return;
  }

  update_hover(event->pos());

  if (click_add && click_add_field != nullptr) {
    int field_index = -1;
    for (int i = 0; i < row->FieldCount(); i++) {
      if (row->Field(i) == click_add_field) {
        field_index = i;
        break;
      }
    }
    if (field_index >= 0) {
      EffectKeyframe key;
      key.time = get_value_x(event->pos().x());
      key.data = get_value_y(event->pos().y());
      key.type = click_add_type;
      key.easing = click_add_easing;
      click_add_field_index = field_index;
      click_add_key = click_add_field->keyframes.size();
      click_add_field->keyframes.append(key);

      selected_keys.clear();
      selected_keys_fields.clear();
      selected_keys.append(click_add_key);
      selected_keys_fields.append(field_index);
      selection_update();

      click_add_proc = true;
      update_effect_ui();
      update();
    }
    return;
  }

  const QPointF mouse(event->pos());
  int sel_key = -1;
  int sel_field = -1;
  double best_key_dist = kGraphKeyHitRadius * kGraphKeyHitRadius;
  for (int i = 0; i < cached_keys_.size(); i++) {
    const CachedKey& key = cached_keys_.at(i);
    const double dist = point_distance_sq(mouse, key.pos);
    if (dist < best_key_dist) {
      best_key_dist = dist;
      sel_key = key.key_index;
      sel_field = key.field_index;
    }
  }

  if (sel_key < 0) {
    double best_handle_dist = kGraphHandleHitRadius * kGraphHandleHitRadius;
    for (int i = 0; i < selected_keys.size(); i++) {
      const int field_index = selected_keys_fields.at(i);
      const int key_index = selected_keys.at(i);
      if (field_index < 0 || field_index >= row->FieldCount()) {
        continue;
      }
      if (field_index < field_visibility.size() && !field_visibility.at(field_index)) {
        continue;
      }
      EffectField* field = row->Field(field_index);
      if (field == nullptr || field->type() != EffectField::EFFECT_FIELD_DOUBLE
          || key_index < 0 || key_index >= field->keyframes.size()) {
        continue;
      }
      const EffectKeyframe& key = field->keyframes.at(key_index);
      if (key.type != EFFECT_KEYFRAME_BEZIER) {
        continue;
      }

      const QPointF pre = handle_screen_pos(field_index, key_index, false);
      double dist = point_distance_sq(mouse, pre);
      if (dist < best_handle_dist) {
        best_handle_dist = dist;
        sel_key = key_index;
        sel_field = field_index;
        current_handle = kBezierHandlePre;
        handle_field = field_index;
        handle_index = key_index;
        old_pre_handle_x = key.pre_handle_x;
        old_pre_handle_y = key.pre_handle_y;
        old_post_handle_x = key.post_handle_x;
        old_post_handle_y = key.post_handle_y;
      }
      const QPointF post = handle_screen_pos(field_index, key_index, true);
      dist = point_distance_sq(mouse, post);
      if (dist < best_handle_dist) {
        best_handle_dist = dist;
        sel_key = key_index;
        sel_field = field_index;
        current_handle = kBezierHandlePost;
        handle_field = field_index;
        handle_index = key_index;
        old_pre_handle_x = key.pre_handle_x;
        old_pre_handle_y = key.pre_handle_y;
        old_post_handle_x = key.post_handle_x;
        old_post_handle_y = key.post_handle_y;
      }
    }
  }

  if (sel_key >= 0) {
    const bool already_selected = is_key_selected(sel_field, sel_key);
    if (already_selected && (event->modifiers() & Qt::ShiftModifier)
        && current_handle == kBezierHandleNone) {
      for (int i = 0; i < selected_keys.size(); i++) {
        if (selected_keys.at(i) == sel_key && selected_keys_fields.at(i) == sel_field) {
          selected_keys.removeAt(i);
          selected_keys_fields.removeAt(i);
          break;
        }
      }
    } else if (!already_selected) {
      if (!(event->modifiers() & Qt::ShiftModifier)) {
        selected_keys.clear();
        selected_keys_fields.clear();
      }
      selected_keys.append(sel_key);
      selected_keys_fields.append(sel_field);
    }
    selection_update();
  } else {
    if (!(event->modifiers() & Qt::ShiftModifier)) {
      selected_keys.clear();
      selected_keys_fields.clear();
    }
    rect_select = true;
    rect_select_x = event->pos().x();
    rect_select_y = event->pos().y();
    rect_select_w = 0;
    rect_select_h = 0;
    rect_select_offset = selected_keys.size();
    selection_update();
  }

  update();
}

void GraphView::mouseMoveEvent(QMouseEvent* event) {
  const QPoint pos = event->pos();

  if (!mousedown) {
    update_hover(pos);
    update();
    return;
  }

  if (panning) {
    set_scroll_x(x_scroll + start_x - pos.x());
    set_scroll_y(y_scroll + pos.y() - start_y);
    start_x = pos.x();
    start_y = pos.y();
    mouse_pos_ = pos;
    mouse_inside_ = rect().contains(pos);
    update();
    return;
  }

  if (row == nullptr) {
    return;
  }

  mouse_pos_ = pos;
  mouse_inside_ = rect().contains(pos);

  if (click_add_proc && click_add_field != nullptr) {
    if (click_add_key >= 0 && click_add_key < click_add_field->keyframes.size()) {
      const long new_time = get_value_x(pos.x());
      const double new_value = get_value_y(pos.y());
      EffectKeyframe& key = click_add_field->keyframes[click_add_key];
      if (key.time != new_time || !qFuzzyCompare(key.data.toDouble() + 1.0, new_value + 1.0)) {
        key.time = new_time;
        key.data = new_value;
        update_effect_ui();
      }
      update();
    }
    return;
  }

  if (rect_select) {
    rect_select_w = pos.x() - rect_select_x;
    rect_select_h = pos.y() - rect_select_y;
    const QRect select_rect = QRect(rect_select_x, rect_select_y, rect_select_w, rect_select_h).normalized();

    selected_keys.resize(rect_select_offset);
    selected_keys_fields.resize(rect_select_offset);

    ensure_cache();
    for (int i = 0; i < cached_keys_.size(); i++) {
      const CachedKey& key = cached_keys_.at(i);
      if (!is_key_selected(key.field_index, key.key_index)
          && select_rect.contains(key.pos.toPoint())) {
        selected_keys.append(key.key_index);
        selected_keys_fields.append(key.field_index);
      }
    }
    update();
    return;
  }

  if (current_handle == kBezierHandleNone) {
    if (selected_keys.isEmpty()) {
      return;
    }
    const bool lock_value = (event->modifiers() & Qt::ShiftModifier);
    bool changed = false;
    for (int i = 0; i < selected_keys.size(); i++) {
      const int field_index = selected_keys_fields.at(i);
      const int key_index = selected_keys.at(i);
      if (field_index < 0 || field_index >= row->FieldCount()) {
        continue;
      }
      EffectField* field = row->Field(field_index);
      if (field == nullptr || key_index < 0 || key_index >= field->keyframes.size()) {
        continue;
      }
      EffectKeyframe& key = field->keyframes[key_index];
      const long new_time = qRound(double(selected_keys_old_vals.at(i))
                                   + (double(pos.x() - start_x) / x_zoom));
      double new_value = selected_keys_old_doubles.at(i);
      if (!lock_value) {
        new_value = double(qRound(selected_keys_old_doubles.at(i)
                                  + (double(start_y - pos.y()) / y_zoom)));
      }
      if (key.time != new_time || !qFuzzyCompare(key.data.toDouble() + 1.0, new_value + 1.0)) {
        key.time = new_time;
        key.data = new_value;
        changed = true;
      }
    }
    if (changed) {
      moved_keys = true;
      update_effect_ui();
      update();
    }
    return;
  }

  if (handle_field < 0 || handle_field >= row->FieldCount()) {
    return;
  }
  EffectField* field = row->Field(handle_field);
  if (field == nullptr || handle_index < 0 || handle_index >= field->keyframes.size()) {
    return;
  }

  double new_pre_handle_x = old_pre_handle_x;
  double new_pre_handle_y = old_pre_handle_y;
  double new_post_handle_x = old_post_handle_x;
  double new_post_handle_y = old_post_handle_y;

  const double x_diff = double(pos.x() - start_x) / x_zoom;
  const double y_diff = double(start_y - pos.y()) / y_zoom;

  if (current_handle == kBezierHandlePre) {
    new_pre_handle_x += x_diff;
    if (!(event->modifiers() & Qt::ShiftModifier)) {
      new_pre_handle_y += y_diff;
    }
    if (!(event->modifiers() & Qt::ControlModifier)) {
      new_post_handle_x = -new_pre_handle_x;
      new_post_handle_y = -new_pre_handle_y;
    }
  } else {
    new_post_handle_x += x_diff;
    if (!(event->modifiers() & Qt::ShiftModifier)) {
      new_post_handle_y += y_diff;
    }
    if (!(event->modifiers() & Qt::ControlModifier)) {
      new_pre_handle_x = -new_post_handle_x;
      new_pre_handle_y = -new_post_handle_y;
    }
  }

  EffectKeyframe& key = field->keyframes[handle_index];
  const double clamped_pre_x = qMin(0.0, new_pre_handle_x);
  const double clamped_post_x = qMax(0.0, new_post_handle_x);
  if (!qFuzzyCompare(key.pre_handle_x + 1.0, clamped_pre_x + 1.0)
      || !qFuzzyCompare(key.pre_handle_y + 1.0, new_pre_handle_y + 1.0)
      || !qFuzzyCompare(key.post_handle_x + 1.0, clamped_post_x + 1.0)
      || !qFuzzyCompare(key.post_handle_y + 1.0, new_post_handle_y + 1.0)) {
    key.pre_handle_x = clamped_pre_x;
    key.pre_handle_y = new_pre_handle_y;
    key.post_handle_x = clamped_post_x;
    key.post_handle_y = new_post_handle_y;
    moved_keys = true;
    update_effect_ui();
    update();
  }
}

void GraphView::mouseReleaseEvent(QMouseEvent* event) {
  if (panning) {
    panning = false;
    mousedown = false;
    update_hover(event->pos());
    update();
    return;
  }
  if (!mousedown) {
    return;
  }

  if (click_add_proc) {
    if (click_add_field != nullptr && click_add_key >= 0
        && click_add_key < click_add_field->keyframes.size()) {
      olive::UndoStack.push(new KeyframeAdd(click_add_field, click_add_key));
    }
  } else if (moved_keys && row != nullptr && !selected_keys.isEmpty()) {
    ComboAction* ca = new ComboAction();
    if (current_handle == kBezierHandleNone) {
      for (int i = 0; i < selected_keys.size(); i++) {
        const int field_index = selected_keys_fields.at(i);
        const int key_index = selected_keys.at(i);
        if (field_index < 0 || field_index >= row->FieldCount()) {
          continue;
        }
        EffectField* field = row->Field(field_index);
        if (field == nullptr || key_index < 0 || key_index >= field->keyframes.size()) {
          continue;
        }
        EffectKeyframe& key = field->keyframes[key_index];
        ca->append(new SetLong(&key.time, selected_keys_old_vals.at(i), key.time));
        ca->append(new SetQVariant(&key.data, selected_keys_old_doubles.at(i), key.data));
      }
    } else {
      if (handle_field >= 0 && handle_field < row->FieldCount()) {
        EffectField* field = row->Field(handle_field);
        if (field != nullptr && handle_index >= 0 && handle_index < field->keyframes.size()) {
          EffectKeyframe& key = field->keyframes[handle_index];
          ca->append(new SetDouble(&key.pre_handle_x, old_pre_handle_x, key.pre_handle_x));
          ca->append(new SetDouble(&key.pre_handle_y, old_pre_handle_y, key.pre_handle_y));
          ca->append(new SetDouble(&key.post_handle_x, old_post_handle_x, key.post_handle_x));
          ca->append(new SetDouble(&key.post_handle_y, old_post_handle_y, key.post_handle_y));
        }
      }
    }
    if (ca->hasActions()) {
      olive::UndoStack.push(ca);
    } else {
      delete ca;
    }
  }

  moved_keys = false;
  mousedown = false;
  click_add = false;
  click_add_proc = false;
  rect_select = false;
  current_handle = kBezierHandleNone;
  handle_field = -1;
  handle_index = -1;
  click_add_field = nullptr;
  click_add_key = -1;
  click_add_field_index = -1;

  selection_update();
  update_hover(event->pos());
  update();
}

void GraphView::leaveEvent(QEvent* event) {
  QWidget::leaveEvent(event);
  mouse_inside_ = false;
  hovered_key_field_ = -1;
  hovered_key_index_ = -1;
  hovered_handle_type_ = kBezierHandleNone;
  hovered_handle_field_ = -1;
  hovered_handle_key_ = -1;
  click_add = false;
  if (!mousedown || !panning) {
    unsetCursor();
  }
  update();
}

void GraphView::keyPressEvent(QKeyEvent* event) {
  if (row != nullptr && !selected_keys.isEmpty()) {
    const bool shift = (event->modifiers() & Qt::ShiftModifier);
    const long frame_step = shift ? 10 : 1;
    const double value_step = shift ? 10.0 : 1.0;
    if (event->key() == Qt::Key_Left) {
      nudge_selected_keys(-frame_step, 0.0);
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Right) {
      nudge_selected_keys(frame_step, 0.0);
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Up) {
      nudge_selected_keys(0, value_step);
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Down) {
      nudge_selected_keys(0, -value_step);
      event->accept();
      return;
    }
  }

  if (event->key() == Qt::Key_0) {
    set_view_to_all();
    event->accept();
    return;
  }
  if (event->key() == Qt::Key_1) {
    if (has_selection()) {
      set_view_to_selection();
    }
    event->accept();
    return;
  }
  if (event->key() == Qt::Key_R) {
    reset_view();
    event->accept();
    return;
  }
  if (event->key() == Qt::Key_Escape) {
    if (!selected_keys.isEmpty()) {
      selected_keys.clear();
      selected_keys_fields.clear();
      selection_update();
    }
    rect_select = false;
    click_add_proc = false;
    mousedown = false;
    update();
    event->accept();
    return;
  }

  QWidget::keyPressEvent(event);
}

void GraphView::nudge_selected_keys(long frame_delta, double value_delta) {
  if (row == nullptr || selected_keys.isEmpty()) {
    return;
  }

  ComboAction* ca = new ComboAction();
  for (int i = 0; i < selected_keys.size(); i++) {
    const int field_index = selected_keys_fields.at(i);
    const int key_index = selected_keys.at(i);
    if (field_index < 0 || field_index >= row->FieldCount()) {
      continue;
    }
    EffectField* field = row->Field(field_index);
    if (field == nullptr || field->type() != EffectField::EFFECT_FIELD_DOUBLE
        || key_index < 0 || key_index >= field->keyframes.size()) {
      continue;
    }
    EffectKeyframe& key = field->keyframes[key_index];
    if (frame_delta != 0) {
      ca->append(new SetLong(&key.time, key.time, key.time + frame_delta));
    }
    if (!qFuzzyIsNull(value_delta)) {
      const double old_value = key.data.toDouble();
      ca->append(new SetQVariant(&key.data, QVariant(old_value), QVariant(old_value + value_delta)));
    }
  }

  if (ca->hasActions()) {
    olive::UndoStack.push(ca);
    update_effect_ui();
    selection_update();
  } else {
    delete ca;
  }
}

void GraphView::wheelEvent(QWheelEvent* event) {
  const bool shift = (event->modifiers() & Qt::ShiftModifier);
  const bool ctrl = (event->modifiers() & Qt::ControlModifier);
  const bool alt = (event->modifiers() & Qt::AltModifier);

  int delta_h = event->angleDelta().x();
  int delta_v = event->angleDelta().y();

  // Ctrl+wheel always zooms; plain wheel zooms only when "Scroll Wheel Zooms" is on.
  // Default zoom: zoom uniformly (both axes equally)
  // Alt: zoom vertically
  // Shift: zoom horizontally
  // Alt + Shift: zoom uniformly
  const bool zooming = ctrl || olive::CurrentConfig.scroll_zooms;

  if (zooming) {
    int delta = (delta_v != 0) ? delta_v : -delta_h;
    if (delta == 0) {
      event->accept();
      return;
    }

    bool zoom_x = true;
    bool zoom_y = true;
    if (alt && !shift) {
      zoom_x = false;
    } else if (shift && !alt) {
      zoom_y = false;
    }

    const double exponent = double(qAbs(delta)) / 120.0 * olive::ui::ZoomWheelSensitivity();
    double ratio = qPow(1.33, exponent);
    if (delta < 0) {
      ratio = 1.0 / ratio;
    }
    const QPoint anchor = olive::ui::ZoomAroundCursor()
        ? event->pos() : QPoint(width() / 2, height() / 2);
    zoom_at(ratio, zoom_x, zoom_y, anchor);
  } else {
    if (shift) {
      std::swap(delta_h, delta_v);
    }
    const double sensitivity = olive::ui::ScrollWheelSensitivity();
    const double base_x = x_scroll_motion_->active() ? x_scroll_motion_->target() : double(x_scroll);
    const double base_y = y_scroll_motion_->active() ? y_scroll_motion_->target() : double(y_scroll);
    const int duration = olive::ui::SmoothScrollDuration();
    if (delta_h != 0) {
      x_scroll_motion_->SetTarget(qRound(base_x - double(delta_h) / 3.0 * sensitivity), duration);
    }
    if (delta_v != 0) {
      y_scroll_motion_->SetTarget(qRound(base_y + double(delta_v) / 3.0 * sensitivity), duration);
    }
    update();
  }
  event->accept();
}

void GraphView::set_row(EffectRow* r) {
  if (row != r) {
    selected_keys.clear();
    selected_keys_fields.clear();
    selected_keys_old_vals.clear();
    selected_keys_old_doubles.clear();
    field_visibility.clear();
    hovered_key_field_ = -1;
    hovered_key_index_ = -1;
    hovered_handle_type_ = kBezierHandleNone;
    hovered_handle_field_ = -1;
    hovered_handle_key_ = -1;
    click_add = false;
    click_add_field = nullptr;
    rect_select = false;
    cache_valid_ = false;
    emit selection_changed(false, -1);

    row = r;
    if (row != nullptr) {
      field_visibility.resize(row->FieldCount());
      for (int i = 0; i < row->FieldCount(); i++) {
        EffectField* field = row->Field(i);
        field_visibility[i] = (field != nullptr && field->IsEnabled());
      }
      visible_in = timeline_in_frame();
      set_view_to_all();
    } else {
      unsetCursor();
      update();
    }
  }
}

void GraphView::set_selected_keyframe_type(int type) {
  if (row == nullptr) {
    return;
  }
  if (type == EFFECT_KEYFRAME_BEZIER) {
    // Bezier means a smooth curve with automatic handles; keyframes that already have handles the
    // user dragged are left alone
    apply_easing(KEYFRAME_EASING_SMOOTH);
    return;
  }

  if (!selected_keys.isEmpty()) {
    ComboAction* ca = new ComboAction();
    for (int i = 0; i < selected_keys.size(); i++) {
      const int field_index = selected_keys_fields.at(i);
      const int key_index = selected_keys.at(i);
      if (field_index < 0 || field_index >= row->FieldCount()) {
        continue;
      }
      EffectField* field = row->Field(field_index);
      if (field == nullptr || key_index < 0 || key_index >= field->keyframes.size()) {
        continue;
      }
      EffectKeyframe& key = field->keyframes[key_index];
      ca->append(new SetInt(&key.type, type));
      ca->append(new SetInt(&key.easing, KEYFRAME_EASING_LINEAR));
    }
    if (ca->hasActions()) {
      olive::UndoStack.push(ca);
    } else {
      delete ca;
    }
    update_effect_ui();
    update();
  }
}

void GraphView::apply_easing(int easing) {
  if (row == nullptr || selected_keys.isEmpty()) {
    return;
  }

  QVector<EffectField*> fields;
  for (int i = 0; i < selected_keys_fields.size(); i++) {
    const int field_index = selected_keys_fields.at(i);
    if (field_index >= 0 && field_index < row->FieldCount()) {
      fields.append(row->Field(field_index));
    } else {
      fields.append(nullptr);
    }
  }

  apply_keyframe_easing(fields, selected_keys, static_cast<KeyframeEasing>(easing));
  update();
  selection_update();
}

bool GraphView::selected_easing_settings(int& easing, double& strength, int& count,
                                         int& seed, int& step_size, double& amplitude,
                                         double& decay) const {
  if (row == nullptr || selected_keys.size() != 1 || selected_keys_fields.size() != 1) {
    return false;
  }

  const int field_index = selected_keys_fields.first();
  const int key_index = selected_keys.first();
  if (field_index < 0 || field_index >= row->FieldCount()) {
    return false;
  }

  EffectField* field = row->Field(field_index);
  if (field == nullptr || key_index < 0 || key_index >= field->keyframes.size()) {
    return false;
  }

  const EffectKeyframe& key = field->keyframes.at(key_index);
  easing = key.easing;
  strength = key.easing_strength;
  count = key.easing_count;
  seed = key.easing_seed;
  step_size = key.easing_step_size;
  amplitude = key.easing_amplitude;
  decay = key.easing_decay;
  return true;
}

void GraphView::set_selected_easing_parameter(int parameter, double value) {
  if (row == nullptr || selected_keys.size() != 1 || selected_keys_fields.size() != 1
      || !qIsFinite(value)) {
    return;
  }

  const int field_index = selected_keys_fields.first();
  const int key_index = selected_keys.first();
  if (field_index < 0 || field_index >= row->FieldCount()) {
    return;
  }

  EffectField* field = row->Field(field_index);
  if (field == nullptr || key_index < 0 || key_index >= field->keyframes.size()) {
    return;
  }

  EffectKeyframe& key = field->keyframes[key_index];
  ComboAction* action = new ComboAction();
  switch (parameter) {
  case 0: {
    const double strength = qBound(0.0, value, 2.0);
    if (!qFuzzyCompare(key.easing_strength + 1.0, strength + 1.0)) {
      action->append(new SetDouble(&key.easing_strength, key.easing_strength, strength));
    }
    break;
  }
  case 1: {
    const int count = qBound(1, qRound(value), 32);
    if (key.easing_count != count) {
      action->append(new SetInt(&key.easing_count, count));
    }
    break;
  }
  case 2: {
    const int seed = qBound(0, qRound(value), 9999);
    if (key.easing_seed != seed) {
      action->append(new SetInt(&key.easing_seed, seed));
    }
    break;
  }
  case 3: {
    const int step_size = qBound(2, qRound(value), 64);
    if (key.easing_step_size != step_size) {
      action->append(new SetInt(&key.easing_step_size, step_size));
    }
    break;
  }
  case 4: {
    const double amplitude = qBound(0.0, value, kEasingAmplitudeMax);
    if (!qFuzzyCompare(key.easing_amplitude + 1.0, amplitude + 1.0)) {
      action->append(new SetDouble(&key.easing_amplitude, key.easing_amplitude, amplitude));
    }
    break;
  }
  case 5: {
    const double decay = qBound(0.0, value, kEasingDecayMax);
    if (!qFuzzyCompare(key.easing_decay + 1.0, decay + 1.0)) {
      action->append(new SetDouble(&key.easing_decay, key.easing_decay, decay));
    }
    break;
  }
  default:
    delete action;
    return;
  }

  if (action->hasActions()) {
    olive::UndoStack.push(action);
    update_effect_ui();
    update();
  } else {
    delete action;
  }
}

void GraphView::set_field_visibility(int field, bool b) {
  if (field < 0 || field >= field_visibility.size()) {
    return;
  }
  field_visibility[field] = b;
  if (!b) {
    bool removed = false;
    for (int i = selected_keys_fields.size() - 1; i >= 0; i--) {
      if (selected_keys_fields.at(i) == field) {
        selected_keys_fields.removeAt(i);
        if (i < selected_keys.size()) {
          selected_keys.removeAt(i);
        }
        removed = true;
      }
    }
    if (removed) {
      selection_update();
    }
  }
  update();
}

void GraphView::copy_selected_keys(bool cut) {
  keyframe_clipboard().clear();
  if (row == nullptr || selected_keys.isEmpty()
      || selected_keys.size() != selected_keys_fields.size()) {
    return;
  }

  Effect* effect = row->GetParentEffect();
  Clip* clip = effect != nullptr ? effect->parent_clip : nullptr;
  if (effect == nullptr || clip == nullptr) return;

  int row_index = -1;
  for (int i = 0; i < effect->row_count(); ++i) {
    if (effect->row(i) == row) {
      row_index = i;
      break;
    }
  }
  if (row_index < 0) return;

  long earliest_timeline_time = LONG_MAX;
  for (int i = 0; i < selected_keys.size(); ++i) {
    const int field_index = selected_keys_fields.at(i);
    const int key_index = selected_keys.at(i);
    if (field_index < 0 || field_index >= row->FieldCount()) continue;
    EffectField* field = row->Field(field_index);
    if (field == nullptr) continue;

    QMutexLocker locker(&field->value_mutex_);
    if (key_index < 0 || key_index >= field->keyframes.size()) continue;
    const long timeline_time = clip->timeline_in()
        + field->keyframes.at(key_index).time - clip->clip_in();
    earliest_timeline_time = qMin(earliest_timeline_time, timeline_time);
  }
  if (earliest_timeline_time == LONG_MAX) return;

  for (int i = 0; i < selected_keys.size(); ++i) {
    const int field_index = selected_keys_fields.at(i);
    const int key_index = selected_keys.at(i);
    if (field_index < 0 || field_index >= row->FieldCount()) continue;
    EffectField* field = row->Field(field_index);
    if (field == nullptr) continue;

    KeyframeClipboardItem item;
    item.effect_meta = effect->meta;
    item.row_index = row_index;
    item.field_index = field_index;
    {
      QMutexLocker locker(&field->value_mutex_);
      if (key_index < 0 || key_index >= field->keyframes.size()) continue;
      const long timeline_time = clip->timeline_in()
          + field->keyframes.at(key_index).time - clip->clip_in();
      item.relative_timeline_time = timeline_time - earliest_timeline_time;
      item.sequence_frame_rate = clip->sequence->frame_rate;
      item.key = field->keyframes.at(key_index);
    }
    keyframe_clipboard().append(item);
  }

  if (cut && !keyframe_clipboard().isEmpty()) {
    delete_selected_keys();
  }
}

void GraphView::paste_keyframes() {
  if (keyframe_clipboard().isEmpty() || row == nullptr
      || olive::ActiveSequence == nullptr) {
    return;
  }

  Effect* effect = row->GetParentEffect();
  Clip* clip = effect != nullptr ? effect->parent_clip : nullptr;
  if (effect == nullptr || clip == nullptr) return;

  int row_index = -1;
  for (int i = 0; i < effect->row_count(); ++i) {
    if (effect->row(i) == row) {
      row_index = i;
      break;
    }
  }
  if (row_index < 0) return;

  ComboAction* ca = new ComboAction();
  QHash<EffectField*, int> pending_insertions;
  bool keyframing_enabled = row->IsKeyframing();
  bool added = false;
  const long paste_timeline_frame = olive::ActiveSequence->playhead;

  for (int i = 0; i < keyframe_clipboard().size(); ++i) {
    const KeyframeClipboardItem& item = keyframe_clipboard().at(i);
    if (item.effect_meta != effect->meta || item.row_index != row_index
        || item.field_index < 0 || item.field_index >= row->FieldCount()) {
      continue;
    }

    EffectField* field = row->Field(item.field_index);
    if (field == nullptr || !field->IsEnabled()) continue;

    const double frame_scale = clip->sequence->frame_rate / item.sequence_frame_rate;
    const long relative_time = qRound64(item.relative_timeline_time * frame_scale);
    const long target_time = clip->clip_in() + paste_timeline_frame
        + relative_time - clip->timeline_in();
    int existing = -1;
    int field_size = 0;
    {
      QMutexLocker locker(&field->value_mutex_);
      field_size = field->keyframes.size();
      for (int k = 0; k < field_size; ++k) {
        if (field->keyframes.at(k).time == target_time) {
          existing = k;
          break;
        }
      }
    }

    EffectKeyframe key = item.key;
    key.time = target_time;
    key.pre_handle_x *= frame_scale;
    key.post_handle_x *= frame_scale;
    if (existing >= 0) {
      ca->append(new SetEffectKeyframe(field, existing, key));
    } else {
      const int insert_index = field_size + pending_insertions.value(field, 0);
      pending_insertions[field] = pending_insertions.value(field, 0) + 1;
      ca->append(new KeyframeInsert(field, insert_index, key));
    }

    if (!keyframing_enabled) {
      ca->append(new SetIsKeyframing(row, true));
      keyframing_enabled = true;
    }
    added = true;
  }

  if (added && ca->hasActions()) {
    olive::UndoStack.push(ca);
    update_effect_ui();
    selection_update();
  } else {
    delete ca;
  }
}

void GraphView::delete_selected_keys() {
  if (row == nullptr || selected_keys.isEmpty()) {
    return;
  }

  QVector<EffectField*> fields;
  QVector<int> keys;
  for (int i = 0; i < selected_keys.size(); i++) {
    const int field_index = selected_keys_fields.at(i);
    const int key_index = selected_keys.at(i);
    if (field_index < 0 || field_index >= row->FieldCount()) {
      continue;
    }
    EffectField* field = row->Field(field_index);
    if (field == nullptr || key_index < 0 || key_index >= field->keyframes.size()) {
      continue;
    }
    fields.append(field);
    keys.append(key_index);
  }

  if (!fields.isEmpty()) {
    delete_keyframes(fields, keys);
    selected_keys.clear();
    selected_keys_fields.clear();
    selection_update();
  }
}

void GraphView::select_all() {
  if (row == nullptr) {
    return;
  }
  selected_keys.clear();
  selected_keys_fields.clear();
  for (int i = 0; i < row->FieldCount(); i++) {
    if (i < field_visibility.size() && !field_visibility.at(i)) {
      continue;
    }
    EffectField* field = row->Field(i);
    if (field == nullptr || field->type() != EffectField::EFFECT_FIELD_DOUBLE) {
      continue;
    }
    for (int j = 0; j < field->keyframes.size(); j++) {
      selected_keys.append(j);
      selected_keys_fields.append(i);
    }
  }
  selection_update();
}

void GraphView::set_scroll_x(int s) {
  if (x_scroll == s) {
    return;
  }
  x_scroll = s;
  emit x_scroll_changed(x_scroll);
  if (!applying_smooth_motion_ && x_scroll_motion_ != nullptr) {
    QSignalBlocker blocker(x_scroll_motion_);
    x_scroll_motion_->SnapTo(x_scroll);
  }
}

void GraphView::set_scroll_y(int s) {
  if (y_scroll == s) {
    return;
  }
  y_scroll = s;
  emit y_scroll_changed(y_scroll);
  if (!applying_smooth_motion_ && y_scroll_motion_ != nullptr) {
    QSignalBlocker blocker(y_scroll_motion_);
    y_scroll_motion_->SnapTo(y_scroll);
  }
}

void GraphView::set_zoom(double xz, double yz) {
  if (!qIsFinite(xz) || !qIsFinite(yz)) {
    return;
  }
  xz = qBound(kGraphMinZoom, xz, kGraphMaxZoom);
  yz = qBound(kGraphMinZoom, yz, kGraphMaxZoom);
  if (qFuzzyCompare(x_zoom, xz) && qFuzzyCompare(y_zoom, yz)) {
    return;
  }
  x_zoom = xz;
  y_zoom = yz;
  emit zoom_changed(x_zoom, y_zoom);
  if (!applying_smooth_motion_ && x_zoom_motion_ != nullptr && y_zoom_motion_ != nullptr) {
    QSignalBlocker x_blocker(x_zoom_motion_);
    QSignalBlocker y_blocker(y_zoom_motion_);
    x_zoom_motion_->SnapTo(x_zoom);
    y_zoom_motion_->SnapTo(y_zoom);
  }
}

void GraphView::selection_update() {
  selected_keys_old_vals.clear();
  selected_keys_old_doubles.clear();

  int selected_key_type = -1;

  if (row != nullptr) {
    for (int i = 0; i < selected_keys.size(); i++) {
      const int field_index = selected_keys_fields.at(i);
      const int key_index = selected_keys.at(i);
      if (field_index < 0 || field_index >= row->FieldCount()) {
        continue;
      }
      EffectField* field = row->Field(field_index);
      if (field == nullptr || key_index < 0 || key_index >= field->keyframes.size()) {
        continue;
      }
      const EffectKeyframe& key = field->keyframes.at(key_index);
      selected_keys_old_vals.append(key.time);
      selected_keys_old_doubles.append(key.data.toDouble());

      if (selected_key_type == -1) {
        selected_key_type = key.type;
      } else if (selected_key_type != key.type) {
        selected_key_type = -2;
      }
    }
  }

  update();
  emit selection_changed(selected_keys.size() > 0, selected_key_type);
}
