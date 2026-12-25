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

#include "viewercontainer.h"

#include <QWidget>
#include <QResizeEvent>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QApplication>
#include <QSignalBlocker>

#include "viewerwidget.h"
#include "panels/viewer.h"
#include "timeline/sequence.h"
#include "global/debug.h"
#include "ui/smoothmotion.h"

// enforces aspect ratio
ViewerContainer::ViewerContainer(QWidget *parent) :
  QWidget(parent),
  fit(true),
  zoom(1.0),
  child(nullptr),
  zoom_motion_(nullptr),
  horizontal_scroll_motion_(nullptr),
  vertical_scroll_motion_(nullptr),
  applying_zoom_(false)
{
  horizontal_scrollbar = new QScrollBar(Qt::Horizontal, this);
  vertical_scrollbar = new QScrollBar(Qt::Vertical, this);

  horizontal_scrollbar->setVisible(false);
  vertical_scrollbar->setVisible(false);

  horizontal_scrollbar->setSingleStep(20);
  vertical_scrollbar->setSingleStep(20);

  child = new ViewerWidget(this);
  child->container = this;

  zoom_motion_ = new olive::ui::SmoothScalar(this);
  horizontal_scroll_motion_ = new olive::ui::SmoothScroll(horizontal_scrollbar, this);
  vertical_scroll_motion_ = new olive::ui::SmoothScroll(vertical_scrollbar, this);
  connect(zoom_motion_, &olive::ui::SmoothScalar::valueChanged, this, [this](double z) {
    applying_zoom_ = true;
    zoom = z;
    fit = false;
    adjust();
    applying_zoom_ = false;
  });

  connect(horizontal_scrollbar, SIGNAL(valueChanged(int)), this, SLOT(scroll_changed()));
  connect(vertical_scrollbar, SIGNAL(valueChanged(int)), this, SLOT(scroll_changed()));
}

ViewerContainer::~ViewerContainer() {}

void ViewerContainer::dragScrollPress(const QPoint &p) {
  drag_start_x = p.x();
  drag_start_y = p.y();

  horiz_start = horizontal_scrollbar->value();
  vert_start = vertical_scrollbar->value();
}

void ViewerContainer::dragScrollMove(const QPoint &p) {
  int this_x = p.x();
  int this_y = p.y();

  horizontal_scrollbar->setValue(horiz_start + (drag_start_x-this_x));
  vertical_scrollbar->setValue(vert_start + (drag_start_y-this_y));
}

void ViewerContainer::parseWheelEvent(QWheelEvent *event) {
  if (event == nullptr) {
    return;
  }

  const bool horizontal = (event->modifiers() & Qt::AltModifier) != 0;
  const double sensitivity = olive::ui::ScrollWheelSensitivity();
  const QPoint pixel_delta = event->pixelDelta();
  const QPoint angle_delta = event->angleDelta();

  double amount = 0.0;
  if (!pixel_delta.isNull()) {
    double pixels = horizontal ? double(pixel_delta.x()) : double(pixel_delta.y());
    if (horizontal && qFuzzyIsNull(pixels)) {
      pixels = double(pixel_delta.y());
    } else if (!horizontal && qFuzzyIsNull(pixels)) {
      pixels = double(pixel_delta.x());
    }
    amount = -pixels * sensitivity;
  } else {
    double angle = horizontal ? double(angle_delta.x()) : double(angle_delta.y());
    if (horizontal && qFuzzyIsNull(angle)) {
      angle = double(angle_delta.y());
    } else if (!horizontal && qFuzzyIsNull(angle)) {
      angle = -double(angle_delta.x());
    }
    QScrollBar* bar = horizontal ? horizontal_scrollbar : vertical_scrollbar;
    amount = double(bar->singleStep()) * angle / -120.0 * sensitivity;
  }

  if (qFuzzyIsNull(amount)) {
    return;
  }

  if (horizontal) {
    horizontal_scroll_motion_->ScrollBy(qRound(amount));
  } else {
    vertical_scroll_motion_->ScrollBy(qRound(amount));
  }
  event->accept();
}

void ViewerContainer::zoom_by(double factor) {
  if (viewer == nullptr || viewer->seq == nullptr || child == nullptr || child->waveform) {
    return;
  }
  if (!qIsFinite(factor) || factor <= 0.0) {
    return;
  }

  double current_zoom = zoom_motion_->active() ? zoom_motion_->target() : zoom;
  if (current_zoom <= 0.0 && child->width() > 0 && viewer->seq->width > 0) {
    current_zoom = double(child->width()) / double(viewer->seq->width);
  }
  if (current_zoom <= 0.0) {
    return;
  }

  const double new_zoom = qBound(0.01, current_zoom * factor, 64.0);
  if (qFuzzyCompare(new_zoom, current_zoom)) {
    return;
  }

  fit = false;
  const int duration = olive::ui::SmoothZoomDuration();
  if (duration <= 0) {
    set_zoom_value(new_zoom);
  } else {
    zoom_motion_->SetTarget(new_zoom, duration);
  }
}

void ViewerContainer::set_zoom_value(double z) {
  if (!qIsFinite(z) || z <= 0.0) {
    return;
  }
  fit = false;
  zoom = qBound(0.01, z, 64.0);
  if (zoom_motion_ != nullptr) {
    QSignalBlocker blocker(zoom_motion_);
    zoom_motion_->SnapTo(zoom);
  }
  adjust();
}

void ViewerContainer::adjust() {
  if (viewer->seq != nullptr) {
    if (child->waveform) {
      child->move(0, 0);
      child->resize(size());
    } else {
      const bool had_scrollbars = horizontal_scrollbar->isVisible() && vertical_scrollbar->isVisible();
      const double keep_x = (had_scrollbars && horizontal_scrollbar->maximum() > 0)
          ? double(horizontal_scrollbar->value()) / double(horizontal_scrollbar->maximum()) : 0.5;
      const double keep_y = (had_scrollbars && vertical_scrollbar->maximum() > 0)
          ? double(vertical_scrollbar->value()) / double(vertical_scrollbar->maximum()) : 0.5;

      horizontal_scrollbar->setVisible(false);
      vertical_scrollbar->setVisible(false);

      int zoomed_width = qRound(double(viewer->seq->width)*zoom);
            int zoomed_height = qRound(double(viewer->seq->height)*zoom);

            if (fit || zoomed_width > width() || zoomed_height > height()) {
                // if the zoom size is greater than or equal to the available area, only use the available area

                double aspect_ratio = double(viewer->seq->width)/double(viewer->seq->height);

                int widget_x = 0;
                int widget_y = 0;
                int widget_width = width();
                int widget_height = height();

                if (!fit) {
                    widget_width -= vertical_scrollbar->sizeHint().width();
                    widget_height -= horizontal_scrollbar->sizeHint().height();
                }

                double widget_ar = double(widget_width) / double(widget_height);

                bool widget_is_wider_than_sequence = widget_ar > aspect_ratio;

                if (widget_is_wider_than_sequence) {
                    widget_width = widget_height * aspect_ratio;
                    widget_x = (width() / 2) - (widget_width / 2);
                } else {
                    widget_height = widget_width / aspect_ratio;
                    widget_y = (height() / 2) - (widget_height / 2);
                }

                child->move(widget_x, widget_y);
                child->resize(widget_width, widget_height);

                if (fit) {
                    zoom = double(widget_width) / double(viewer->seq->width);
                    if (!applying_zoom_ && zoom_motion_ != nullptr) {
                        QSignalBlocker blocker(zoom_motion_);
                        zoom_motion_->SnapTo(zoom);
                    }
                    child->set_scroll(0.5, 0.5);
                } else if (zoomed_width > width() || zoomed_height > height()) {
                    horizontal_scrollbar->setVisible(true);
                    vertical_scrollbar->setVisible(true);

                    horizontal_scrollbar->setMaximum(zoomed_width - width());
                    vertical_scrollbar->setMaximum(zoomed_height - height());

                    // Keep the view where it was instead of snapping to the middle.
                    horizontal_scrollbar->setValue(qRound(keep_x * horizontal_scrollbar->maximum()));
                    vertical_scrollbar->setValue(qRound(keep_y * vertical_scrollbar->maximum()));

                    adjust_scrollbars();
                } else if (!applying_zoom_ && zoom_motion_ != nullptr) {
                    QSignalBlocker blocker(zoom_motion_);
                    zoom_motion_->SnapTo(zoom);
                }
            } else {
                // if the zoom size is smaller than the available area, scale the surface down

                int zoomed_x = 0;
                int zoomed_y = 0;

                if (zoomed_width < width()) zoomed_x = (width()>>1)-(zoomed_width>>1);
                if (zoomed_height < height()) zoomed_y = (height()>>1)-(zoomed_height>>1);

                child->move(zoomed_x, zoomed_y);
                child->resize(zoomed_width, zoomed_height);
                if (!applying_zoom_ && zoom_motion_ != nullptr) {
                    QSignalBlocker blocker(zoom_motion_);
                    zoom_motion_->SnapTo(zoom);
                }
            }
    }
  }
}

void ViewerContainer::adjust_scrollbars() {
  horizontal_scrollbar->move(0, height()-horizontal_scrollbar->height());
  horizontal_scrollbar->setFixedWidth(qMax(0, width()-vertical_scrollbar->width()));
  horizontal_scrollbar->setPageStep(width());

  vertical_scrollbar->move(width() - vertical_scrollbar->width(), 0);
  vertical_scrollbar->setFixedHeight(qMax(0, height()-horizontal_scrollbar->height()));
  vertical_scrollbar->setPageStep(height());
}

void ViewerContainer::resizeEvent(QResizeEvent *event) {
  event->accept();
  adjust();
}

void ViewerContainer::scroll_changed() {
  const double x = (horizontal_scrollbar->maximum() > 0)
      ? double(horizontal_scrollbar->value()) / double(horizontal_scrollbar->maximum()) : 0.5;
  const double y = (vertical_scrollbar->maximum() > 0)
      ? double(vertical_scrollbar->value()) / double(vertical_scrollbar->maximum()) : 0.5;
  child->set_scroll(x, y);
}
