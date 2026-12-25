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

#ifndef SMOOTHMOTION_H
#define SMOOTHMOTION_H

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>

class QScrollBar;

namespace olive {
namespace ui {

/**
 * @brief Scaling helpers for user-tunable UI motion.
 *
 * All durations are given in milliseconds at normal speed. The helpers apply
 * the Preferences animation speed and enable flags.
 */
int ScaleDuration(int milliseconds);
int AnimationDuration(int milliseconds);
qreal MotionBlurScale();
int SmoothScrollDuration();
int SmoothZoomDuration();
double ScrollWheelSensitivity();
double ZoomWheelSensitivity();
bool ZoomAroundCursor();

/**
 * @brief Smooth scalar value that can be retargeted without snapping.
 *
 * The value approaches its target exponentially. Calling SetTarget() again
 * keeps the current value and moves toward the new target, so repeated wheel
 * events or reversed animations never jump to a different frame.
 */
class SmoothScalar : public QObject {
  Q_OBJECT
public:
  explicit SmoothScalar(QObject* parent = nullptr);

  double value() const { return value_; }
  double target() const { return target_; }
  bool active() const { return timer_.isActive(); }

  void SetTarget(double target, int duration_ms);
  void SnapTo(double value);
  void Stop();

signals:
  void valueChanged(double value);

private slots:
  void tick();

private:
  QTimer timer_;
  QElapsedTimer clock_;
  double value_;
  double target_;
  double tau_ms_;
};

/**
 * @brief Smooth wheel scrolling for a QScrollBar.
 *
 * Wheel steps are added to a target value. External changes (dragging the
 * scrollbar, programmatic setValue() calls) cancel the animation instead of
 * letting it fight the new position.
 */
class SmoothScroll : public QObject {
  Q_OBJECT
public:
  explicit SmoothScroll(QScrollBar* bar, QObject* parent = nullptr);

  void ScrollBy(int delta);
  void ScrollTo(int target);
  void Stop();
  bool IsActive() const;

private slots:
  void apply(double value);

private:
  QPointer<QScrollBar> bar_;
  SmoothScalar scalar_;
  bool applying_;
};

}
}

#endif // SMOOTHMOTION_H
