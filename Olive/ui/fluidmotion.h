#ifndef FLUIDMOTION_H
#define FLUIDMOTION_H

#include <QWidget>
#include <functional>

namespace olive {
namespace ui {

/**
 * @brief Small helpers for short fade, blur and slide-style UI motion.
 *
 * Animations are intentionally short and only run while a widget is visible.
 * They do not keep a widget hidden forever if another animation starts.
 */
namespace FluidMotion {

/**
 * @brief Show a widget with a short blur-and-fade in animation.
 *
 * If the widget is already visible without an active motion, nothing changes.
 * If a hide animation is running, it reverses smoothly.
 */
void Show(QWidget* widget, int duration = 200, qreal max_blur = 7.0);

/**
 * @brief Hide a widget with a short fade-and-blur out animation.
 *
 * The widget is hidden at the end. If Show() is called before it finishes,
 * the hide is cancelled.
 */
void Hide(QWidget* widget, int duration = 170, qreal max_blur = 6.0,
          std::function<void()> on_hidden = nullptr);

/**
 * @brief Apply a blur/fade appearance frame for custom animations.
 *
 * @param progress 0.0 = invisible and blurred, 1.0 = fully visible and sharp.
 */
void SetAppearProgress(QWidget* widget, qreal progress, qreal max_blur = 6.0);

/**
 * @brief Apply a blur/fade disappearance frame for custom animations.
 *
 * @param progress 0.0 = fully visible and sharp, 1.0 = invisible and blurred.
 */
void SetDisappearProgress(QWidget* widget, qreal progress, qreal max_blur = 6.0);

/**
 * @brief Current opacity of a running motion effect (1.0 when none is active).
 */
qreal Opacity(QWidget* widget);

/**
 * @brief Remove a motion effect from a widget immediately.
 */
void Clear(QWidget* widget);

}
}
}

#endif // FLUIDMOTION_H
