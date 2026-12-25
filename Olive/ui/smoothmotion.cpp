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

#include "smoothmotion.h"

#include <QScrollBar>
#include <QtGlobal>
#include <QtMath>
#include <cmath>

#include "global/config.h"

namespace olive {
namespace ui {

int ScaleDuration(int milliseconds) {
  const double speed = qBound(0.25, CurrentConfig.ui_animation_speed, 3.0);
  return qMax(1, qRound(double(milliseconds) / speed));
}

int AnimationDuration(int milliseconds) {
  if (!CurrentConfig.ui_animations || milliseconds <= 0) {
    return 0;
  }
  return ScaleDuration(milliseconds);
}

qreal MotionBlurScale() {
  return qBound(0.0, CurrentConfig.ui_motion_blur, 2.0);
}

int SmoothScrollDuration() {
  if (!CurrentConfig.ui_animations || !CurrentConfig.smooth_scrolling) {
    return 0;
  }
  return ScaleDuration(qBound(30, CurrentConfig.smooth_scroll_ms, 1000));
}

int SmoothZoomDuration() {
  if (!CurrentConfig.ui_animations || !CurrentConfig.smooth_zooming) {
    return 0;
  }
  return ScaleDuration(qBound(30, CurrentConfig.smooth_zoom_ms, 1000));
}

double ScrollWheelSensitivity() {
  return qBound(0.25, CurrentConfig.scroll_wheel_sensitivity, 3.0);
}

double ZoomWheelSensitivity() {
  return qBound(0.25, CurrentConfig.zoom_wheel_sensitivity, 3.0);
}

bool ZoomAroundCursor() {
  return CurrentConfig.zoom_around_cursor;
}

SmoothScalar::SmoothScalar(QObject* parent) :
  QObject(parent),
  value_(0.0),
  target_(0.0),
  tau_ms_(50.0)
{
  timer_.setInterval(16);
  timer_.setTimerType(Qt::PreciseTimer);
  connect(&timer_, SIGNAL(timeout()), this, SLOT(tick()));
}

void SmoothScalar::SetTarget(double target, int duration_ms) {
  if (!qIsFinite(target)) {
    return;
  }

  target_ = target;

  if (qFuzzyCompare(value_ + 1.0, target_ + 1.0)) {
    Stop();
    return;
  }

  if (duration_ms <= 0) {
    SnapTo(target_);
    return;
  }

  // About 98% of the distance is covered after duration_ms.
  tau_ms_ = qMax(1.0, double(duration_ms) / 4.0);

  if (!timer_.isActive()) {
    clock_.restart();
    timer_.start();
  }
}

void SmoothScalar::SnapTo(double value) {
  if (!qIsFinite(value)) {
    return;
  }

  const bool changed = !qFuzzyCompare(value_ + 1.0, value + 1.0);
  value_ = value;
  target_ = value;
  timer_.stop();
  if (changed) {
    emit valueChanged(value_);
  }
}

void SmoothScalar::Stop() {
  timer_.stop();
  target_ = value_;
}

void SmoothScalar::tick() {
  qint64 elapsed_ns = clock_.nsecsElapsed();
  clock_.restart();

  if (elapsed_ns < 0) {
    elapsed_ns = 0;
  }

  const double dt_ms = qMax(0.001, double(elapsed_ns) / 1000000.0);
  const double alpha = 1.0 - std::exp(-dt_ms / tau_ms_);
  double next = value_ + (target_ - value_) * alpha;

  const bool finished = qAbs(target_ - next) <= qMax(0.0001, qAbs(target_) * 0.00002);
  if (finished) {
    next = target_;
    timer_.stop();
  }

  if (!qFuzzyCompare(next + 1.0, value_ + 1.0)) {
    value_ = next;
    emit valueChanged(value_);
  }
  if (finished && value_ != target_) {
    value_ = target_;
    emit valueChanged(value_);
  }
}

SmoothScroll::SmoothScroll(QScrollBar* bar, QObject* parent) :
  QObject(parent),
  bar_(bar),
  applying_(false)
{
  if (bar_ != nullptr) {
    connect(bar_, &QScrollBar::valueChanged, this, [this](int value) {
      if (!applying_) {
        scalar_.SnapTo(value);
      }
    });
    connect(bar_, &QScrollBar::sliderPressed, this, [this]() {
      if (bar_ != nullptr) {
        scalar_.SnapTo(bar_->value());
      }
    });
    scalar_.SnapTo(bar_->value());
  }
  connect(&scalar_, &SmoothScalar::valueChanged, this, &SmoothScroll::apply);
}

void SmoothScroll::ScrollBy(int delta) {
  if (bar_ == nullptr || delta == 0) {
    return;
  }
  const double base = scalar_.active() ? scalar_.target() : double(bar_->value());
  ScrollTo(qRound(base) + delta);
}

void SmoothScroll::ScrollTo(int target) {
  if (bar_ == nullptr) {
    return;
  }

  const int clamped = qBound(bar_->minimum(), target, bar_->maximum());
  if (clamped == bar_->value() && !scalar_.active()) {
    return;
  }

  scalar_.SetTarget(double(clamped), SmoothScrollDuration());
  if (SmoothScrollDuration() <= 0) {
    apply(double(clamped));
  }
}

void SmoothScroll::Stop() {
  if (bar_ != nullptr) {
    scalar_.SnapTo(bar_->value());
  } else {
    scalar_.Stop();
  }
}

bool SmoothScroll::IsActive() const {
  return scalar_.active();
}

void SmoothScroll::apply(double value) {
  if (bar_ == nullptr) {
    return;
  }
  const int next = qBound(bar_->minimum(), qRound(value), bar_->maximum());
  if (bar_->value() == next) {
    return;
  }
  applying_ = true;
  bar_->setValue(next);
  applying_ = false;
}

}
}
