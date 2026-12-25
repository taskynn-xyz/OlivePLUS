#include "fluidmotion.h"

#include <QGraphicsEffect>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QTimer>
#include <QVariantAnimation>
#include <QtMath>

#include "ui/blur.h"
#include "ui/smoothmotion.h"

namespace {

class BlurFadeEffect : public QGraphicsEffect {
public:
  explicit BlurFadeEffect(QObject* parent = nullptr) :
    QGraphicsEffect(parent),
    opacity_(1.0),
    blur_radius_(0.0),
    hiding_(false)
  {}

  qreal opacity() const { return opacity_; }
  qreal blurRadius() const { return blur_radius_; }
  bool isHiding() const { return hiding_; }

  void setOpacity(qreal opacity) {
    opacity = qBound(0.0, opacity, 1.0);
    if (qFuzzyCompare(opacity_ + 1.0, opacity + 1.0)) {
      return;
    }
    opacity_ = opacity;
    update();
  }

  void setBlurRadius(qreal radius) {
    radius = qMax(0.0, radius);
    if (qFuzzyCompare(blur_radius_ + 1.0, radius + 1.0)) {
      return;
    }
    blur_radius_ = radius;
    update();
  }

  void setHiding(bool hiding) { hiding_ = hiding; }

protected:
  void draw(QPainter* painter) override {
    if (opacity_ <= 0.001) {
      return;
    }

    QPoint offset;
    QPixmap pixmap = sourcePixmap(Qt::LogicalCoordinates, &offset, QGraphicsEffect::NoPad);
    if (pixmap.isNull()) {
      return;
    }

    if (blur_radius_ >= 0.4) {
      QImage image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
      if (!image.isNull()) {
        const int radius = qBound(1, qRound(blur_radius_), 18);
        olive::ui::blur(image, image.rect(), radius, false);
        pixmap = QPixmap::fromImage(image);
      }
    }

    painter->save();
    painter->setOpacity(painter->opacity() * opacity_);
    painter->drawPixmap(offset, pixmap);
    painter->restore();
  }

private:
  qreal opacity_;
  qreal blur_radius_;
  bool hiding_;
};

BlurFadeEffect* motion_effect(QWidget* widget) {
  if (widget == nullptr) {
    return nullptr;
  }
  return dynamic_cast<BlurFadeEffect*>(widget->graphicsEffect());
}

BlurFadeEffect* ensure_motion_effect(QWidget* widget) {
  BlurFadeEffect* effect = motion_effect(widget);
  if (effect == nullptr) {
    effect = new BlurFadeEffect();
    widget->setGraphicsEffect(effect);
  } else {
    // Stop a previous animation before the caller starts a new one on the same effect.
    const QList<QVariantAnimation*> old_animations = effect->findChildren<QVariantAnimation*>();
    for (int i = 0; i < old_animations.size(); i++) {
      old_animations.at(i)->stop();
      old_animations.at(i)->deleteLater();
    }
  }
  return effect;
}

void run_effect_animation(QWidget* widget,
                          qreal start_opacity,
                          qreal end_opacity,
                          qreal start_blur,
                          qreal end_blur,
                          int duration,
                          QEasingCurve::Type curve,
                          bool hide_at_end,
                          std::function<void()> on_hidden) {
  QPointer<QWidget> guard(widget);
  BlurFadeEffect* effect = ensure_motion_effect(widget);
  effect->setHiding(hide_at_end);
  effect->setOpacity(start_opacity);
  effect->setBlurRadius(start_blur);

  QPointer<BlurFadeEffect> effect_guard(effect);
  QVariantAnimation* animation = new QVariantAnimation(effect);
  animation->setDuration(qMax(1, duration));
  animation->setStartValue(0.0);
  animation->setEndValue(1.0);
  animation->setEasingCurve(curve);

  QObject::connect(animation, &QVariantAnimation::valueChanged, effect,
                   [effect, start_opacity, end_opacity, start_blur, end_blur](const QVariant& value) {
    const qreal t = value.toReal();
    effect->setOpacity(start_opacity + (end_opacity - start_opacity) * t);
    effect->setBlurRadius(start_blur + (end_blur - start_blur) * t);
  });

  QObject::connect(animation, &QVariantAnimation::finished, effect,
                   [guard, effect_guard, hide_at_end, on_hidden]() {
    QPointer<QWidget> widget_guard = guard;
    if (widget_guard.isNull()) {
      return;
    }
    QTimer::singleShot(0, widget_guard.data(),
                       [widget_guard, effect_guard, hide_at_end, on_hidden]() {
      if (widget_guard.isNull() || effect_guard.isNull()) {
        return;
      }
      if (widget_guard->graphicsEffect() != effect_guard.data()) {
        // A new animation replaced this one.
        return;
      }
      if (hide_at_end) {
        if (!effect_guard->isHiding()) {
          // Show() reversed the animation before this cleanup ran.
          return;
        }
        widget_guard->setGraphicsEffect(nullptr);
        widget_guard->hide();
        if (on_hidden) {
          on_hidden();
        }
      } else {
        if (effect_guard->isHiding()) {
          // Hide() started before this cleanup ran; let the hide finish.
          return;
        }
        widget_guard->setGraphicsEffect(nullptr);
      }
    });
  });

  animation->start();
}

} // namespace

namespace olive {
namespace ui {

void FluidMotion::Show(QWidget* widget, int duration, qreal max_blur) {
  if (widget == nullptr) {
    return;
  }

  max_blur *= MotionBlurScale();

  BlurFadeEffect* existing = motion_effect(widget);
  const bool start_visible = widget->isVisible();

  if (start_visible && existing == nullptr) {
    return;
  }
  if (start_visible && existing != nullptr && !existing->isHiding()) {
    return;
  }

  const int scaled_duration = AnimationDuration(duration);
  if (scaled_duration <= 0) {
    widget->show();
    Clear(widget);
    return;
  }

  widget->show();
  if (!widget->isVisible()) {
    // The parent is hidden, so the widget will appear with the parent instantly.
    Clear(widget);
    return;
  }

  qreal start_opacity = 0.0;
  qreal start_blur = max_blur;
  if (start_visible && existing != nullptr) {
    start_opacity = existing->opacity();
    start_blur = existing->blurRadius();
  }

  // Reversing mid-animation covers only the remaining distance, so it never
  // rushes or snaps back to the start frame.
  const double distance = qBound(0.2, 1.0 - start_opacity, 1.0);
  run_effect_animation(widget, start_opacity, 1.0, start_blur, 0.0,
                       qMax(1, qRound(scaled_duration * distance)),
                       QEasingCurve::OutCubic, false, nullptr);
}

void FluidMotion::Hide(QWidget* widget, int duration, qreal max_blur,
                       std::function<void()> on_hidden) {
  if (widget == nullptr) {
    return;
  }

  max_blur *= MotionBlurScale();

  if (!widget->isVisible()) {
    widget->hide();
    Clear(widget);
    if (on_hidden) {
      on_hidden();
    }
    return;
  }

  const int scaled_duration = AnimationDuration(duration);
  if (scaled_duration <= 0) {
    Clear(widget);
    widget->hide();
    if (on_hidden) {
      on_hidden();
    }
    return;
  }

  BlurFadeEffect* existing = motion_effect(widget);
  if (existing != nullptr && existing->isHiding()) {
    return;
  }

  qreal start_opacity = 1.0;
  qreal start_blur = 0.0;
  if (existing != nullptr) {
    start_opacity = existing->opacity();
    start_blur = existing->blurRadius();
  }

  const double distance = qBound(0.2, start_opacity, 1.0);
  run_effect_animation(widget, start_opacity, 0.0, start_blur, max_blur,
                       qMax(1, qRound(scaled_duration * distance)),
                       QEasingCurve::InCubic, true, on_hidden);
}

void FluidMotion::SetAppearProgress(QWidget* widget, qreal progress, qreal max_blur) {
  if (widget == nullptr) {
    return;
  }
  progress = qBound(0.0, progress, 1.0);
  if (progress >= 0.999) {
    Clear(widget);
    return;
  }

  max_blur *= MotionBlurScale();
  BlurFadeEffect* effect = ensure_motion_effect(widget);
  effect->setHiding(false);
  effect->setOpacity(progress);
  const qreal remaining = 1.0 - progress;
  effect->setBlurRadius(max_blur * remaining * remaining);
}

void FluidMotion::SetDisappearProgress(QWidget* widget, qreal progress, qreal max_blur) {
  if (widget == nullptr) {
    return;
  }
  progress = qBound(0.0, progress, 1.0);

  max_blur *= MotionBlurScale();
  BlurFadeEffect* effect = ensure_motion_effect(widget);
  effect->setHiding(true);
  effect->setOpacity(1.0 - progress);
  effect->setBlurRadius(max_blur * progress);
}

qreal FluidMotion::Opacity(QWidget* widget) {
  BlurFadeEffect* effect = motion_effect(widget);
  return (effect == nullptr) ? 1.0 : effect->opacity();
}

void FluidMotion::Clear(QWidget* widget) {
  if (widget == nullptr) {
    return;
  }
  if (motion_effect(widget) != nullptr) {
    widget->setGraphicsEffect(nullptr);
  }
}

}
}
