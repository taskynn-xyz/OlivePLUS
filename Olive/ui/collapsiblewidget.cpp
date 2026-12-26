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

#include "collapsiblewidget.h"

#include <QDebug>
#include <QLabel>
#include <QLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QPushButton>
#include <QMouseEvent>
#include <QWidget>
#include <QPainter>
#include <QEasingCurve>
#include <QVariantAnimation>
#include <QtMath>

#include "ui/icons.h"
#include "ui/fluidmotion.h"
#include "ui/smoothmotion.h"
#include "ui/styling.h"
#include "global/debug.h"

CollapsibleWidget::CollapsibleWidget(QWidget* parent) : QWidget(parent) {
  selected = false;
  expanded_ = false;

  layout = new QVBoxLayout(this);
  layout->setMargin(0);
  layout->setSpacing(0);

  title_bar = new CollapsibleWidgetHeader(this);
  title_bar->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  title_bar->setFocusPolicy(Qt::ClickFocus);
  title_bar->setAutoFillBackground(true);
  title_bar_layout = new QHBoxLayout(title_bar);
  title_bar_layout->setContentsMargins(8, 4, 8, 4);
  title_bar_layout->setSpacing(6);
  enabled_check = new QCheckBox(title_bar);
  enabled_check->setChecked(true);
  header = new QLabel(title_bar);
  QFont header_font = header->font();
  header_font.setBold(true);
  header->setFont(header_font);
  collapse_button = new QPushButton(title_bar);
  collapse_button->setIconSize(collapse_button->iconSize()*0.5);
  collapse_button->setFlat(true);
  collapse_button->setFixedSize(16, 16);
  SetTitle(tr("<untitled>"));
  title_bar_layout->addWidget(collapse_button);
  title_bar_layout->addWidget(enabled_check);
  title_bar_layout->addWidget(header);
  title_bar_layout->addStretch();
  layout->addWidget(title_bar);

  connect(title_bar, SIGNAL(select(bool, bool)), this, SLOT(header_click(bool, bool)));

  set_button_icon(true);

  contents = nullptr;
  clip_ = nullptr;
}

void CollapsibleWidget::reset_contents_height_lock() {
  if (contents != nullptr) {
    contents->setMinimumHeight(0);
    contents->setMaximumHeight(QWIDGETSIZE_MAX);
  }
}

void CollapsibleWidget::header_click(bool s, bool deselect) {
  selected = s;
  title_bar->selected = s;
  title_bar->update();
  if (deselect) emit deselect_others(this);
}

bool CollapsibleWidget::IsFocused() {
  if (hasFocus()) return true;
  return title_bar->hasFocus();
}

bool CollapsibleWidget::IsExpanded() {
  return expanded_;
}

void CollapsibleWidget::SetExpanded(bool s)
{
  const bool animation_running = collapse_animation_ != nullptr
      && collapse_animation_->state() == QAbstractAnimation::Running;

  // A second request for the same target must not restart or jump the motion.
  if (animation_running && expanded_ == s) {
    return;
  }

  if (collapse_animation_ != nullptr) {
    // Detach first so the old finished handler cannot hide or resize the contents.
    disconnect(collapse_animation_, nullptr, this, nullptr);
    collapse_animation_->stop();
    collapse_animation_->deleteLater();
    collapse_animation_ = nullptr;
  }

  if (contents == nullptr || clip_ == nullptr) {
    expanded_ = s;
    set_button_icon(s);
    return;
  }

  auto apply_final = [this](bool open, bool notify) {
    reset_contents_height_lock();
    olive::ui::FluidMotion::Clear(clip_);
    clip_->setMaximumHeight(QWIDGETSIZE_MAX);
    clip_->setVisible(open);
    expanded_ = open;
    set_button_icon(open);
    if (notify) {
      emit visibleChanged(open);
    }
  };

  // When the widget is not on screen (for example during construction), apply the
  // final state instantly instead of animating hidden widgets.
  if (!isVisible()) {
    apply_final(s, true);
    return;
  }

  if (expanded_ == s) {
    apply_final(s, false);
    return;
  }

  // The clip widget is the only widget that changes height. Its contents keep
  // their full height, so rows never reflow while the section opens or closes.
  const int max_height = clip_->maximumHeight();
  const int current_height = clip_->isVisible()
      ? (max_height == QWIDGETSIZE_MAX ? clip_->height() : max_height)
      : 0;
  const qreal current_opacity = clip_->isVisible()
      ? qBound(qreal(0.0), olive::ui::FluidMotion::Opacity(clip_), qreal(1.0))
      : qreal(0.0);

  // Remove any height lock left by an interrupted animation to measure the
  // full natural height of the contents.
  reset_contents_height_lock();
  const int full_height = qMax(1, contents->sizeHint().height());

  expanded_ = s;
  set_button_icon(s);

  const int target_height = s ? full_height : 0;
  const int start_height = s ? qMin(current_height, full_height)
                             : qMax(1, current_height);
  const qreal start_progress = s ? current_opacity : (1.0 - current_opacity);

  if ((s && start_height >= full_height && start_progress >= 0.999)
      || (!s && (!clip_->isVisible() || current_height <= 0 || current_opacity <= 0.001))) {
    apply_final(s, true);
    return;
  }

  const int base_duration = olive::ui::AnimationDuration(
      s ? qBound(120, 110 + full_height / 5, 260)
        : qBound(100, 100 + start_height / 6, 220));
  if (base_duration <= 0) {
    apply_final(s, true);
    return;
  }

  contents->setFixedHeight(full_height);
  clip_->setMaximumHeight(start_height);
  if (s) {
    if (start_progress < 0.999) {
      olive::ui::FluidMotion::SetAppearProgress(clip_, start_progress, 6.0);
    }
    clip_->show();
  } else {
    olive::ui::FluidMotion::SetDisappearProgress(clip_, start_progress, 6.0);
  }

  const double remaining = s
      ? qMax(double(full_height - start_height) / double(qMax(1, full_height)), 1.0 - start_progress)
      : qMax(double(start_height) / double(qMax(1, full_height)), 1.0 - start_progress);
  const int duration = qMax(1, qRound(base_duration * qBound(0.2, remaining, 1.0)));

  QVariantAnimation* animation = new QVariantAnimation(this);
  animation->setDuration(duration);
  animation->setStartValue(0.0);
  animation->setEndValue(1.0);
  animation->setEasingCurve(s ? QEasingCurve::OutCubic : QEasingCurve::InOutCubic);

  connect(animation, &QVariantAnimation::valueChanged, this,
          [this, s, start_height, target_height, start_progress](const QVariant& value) {
    if (clip_ == nullptr) {
      return;
    }
    const qreal t = value.toReal();
    const qreal progress = start_progress + (1.0 - start_progress) * t;
    clip_->setMaximumHeight(qRound(start_height + (target_height - start_height) * t));
    if (s) {
      olive::ui::FluidMotion::SetAppearProgress(clip_, progress, 6.0);
    } else {
      olive::ui::FluidMotion::SetDisappearProgress(clip_, progress, 6.0);
    }
  });
  connect(animation, &QVariantAnimation::finished, this, [this, animation, s]() {
    if (clip_ != nullptr) {
      if (!s) {
        clip_->hide();
      }
      reset_contents_height_lock();
      clip_->setMaximumHeight(QWIDGETSIZE_MAX);
      olive::ui::FluidMotion::Clear(clip_);
    }
    if (collapse_animation_ == animation) {
      collapse_animation_ = nullptr;
    }
    animation->deleteLater();
  });

  collapse_animation_ = animation;
  animation->start();
  emit visibleChanged(s);
}

bool CollapsibleWidget::IsSelected()
{
  return selected;
}

void CollapsibleWidget::SetCheckVisible(bool visible)
{
  enabled_check->setVisible(visible);
}

void CollapsibleWidget::AddHeaderWidget(QWidget* widget)
{
  if (widget != nullptr) {
    title_bar_layout->addWidget(widget);
  }
}

void CollapsibleWidget::set_button_icon(bool open) {
  collapse_button->setIcon(open ? olive::icon::DownArrow : olive::icon::RightArrow);
}

void CollapsibleWidget::SetContents(QWidget* c) {
  if (contents == nullptr && c != nullptr) {
    contents = c;
    clip_ = new QWidget(this);
    clip_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    QVBoxLayout* clip_layout = new QVBoxLayout(clip_);
    clip_layout->setContentsMargins(0, 0, 0, 0);
    clip_layout->setSpacing(0);
    clip_layout->addWidget(contents, 0, Qt::AlignTop);
    layout->addWidget(clip_);
    // Spare height from a changing parent must stay below the section, not
    // stretch the header or the contents.
    layout->addStretch();
    expanded_ = true;
    contents->show();
    clip_->show();
    connect(enabled_check, SIGNAL(toggled(bool)), contents, SLOT(setEnabled(bool)));
    connect(collapse_button, SIGNAL(clicked()), this, SLOT(on_visible_change()));
  }
}

QString CollapsibleWidget::Title()
{
  return header->text();
}

void CollapsibleWidget::SetTitle(const QString &s) {
  header->setText(s);
}

void CollapsibleWidget::on_visible_change() {
  SetExpanded(!IsExpanded());
}

CollapsibleWidgetHeader::CollapsibleWidgetHeader(QWidget* parent)
: QWidget(parent), selected(false), hovered_(false) {
  setContextMenuPolicy(Qt::CustomContextMenu);
  setAttribute(Qt::WA_Hover, true);
}

void CollapsibleWidgetHeader::enterEvent(QEvent* event) {
  Q_UNUSED(event);
  hovered_ = true;
  update();
}

void CollapsibleWidgetHeader::leaveEvent(QEvent* event) {
  Q_UNUSED(event);
  hovered_ = false;
  update();
}

void CollapsibleWidgetHeader::mousePressEvent(QMouseEvent* event) {
  if (selected) {
    if ((event->modifiers() & Qt::ShiftModifier)) {
      selected = false;
      emit select(selected, false);
    }
  } else {
    selected = true;
    emit select(selected, !(event->modifiers() & Qt::ShiftModifier));
  }
}

void CollapsibleWidgetHeader::paintEvent(QPaintEvent *event) {
  Q_UNUSED(event);
  const olive::styling::Theme theme = olive::styling::CurrentTheme();
  QPainter p(this);

  QColor fill = hovered_ ? theme.hover : theme.surface;
  if (selected) {
    fill = QColor::fromRgbF(theme.surface.redF() * 0.82 + theme.accent.redF() * 0.18,
                            theme.surface.greenF() * 0.82 + theme.accent.greenF() * 0.18,
                            theme.surface.blueF() * 0.82 + theme.accent.blueF() * 0.18);
  }
  p.fillRect(rect(), fill);

  if (selected) {
    p.fillRect(QRect(0, 0, 3, height() - 1), theme.accent);
  }

  p.setPen(theme.border);
  int line_y = height() - 1;
  p.drawLine(0, line_y, width(), line_y);
}
