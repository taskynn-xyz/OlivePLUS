#include "menu.h"

#include <QEasingCurve>
#include <QPropertyAnimation>
#include <QShowEvent>

#include "global/global.h"
#include "global/config.h"
#include "ui/styling.h"
#include "ui/smoothmotion.h"

Menu::Menu(QWidget *parent) :
  QMenu(parent)
{
  if (olive::CurrentConfig.use_native_menu_styling && olive::styling::UseNativeUI()) {
    OliveGlobal::SetNativeStyling(this);
  }
}

Menu::Menu(const QString &title, QWidget *parent) :
  QMenu(title, parent)
{
  if (olive::CurrentConfig.use_native_menu_styling && olive::styling::UseNativeUI()) {
    OliveGlobal::SetNativeStyling(this);
  }
}

void Menu::showEvent(QShowEvent* event) {
  const QList<QPropertyAnimation*> old_animations = findChildren<QPropertyAnimation*>();
  for (int i = 0; i < old_animations.size(); i++) {
    old_animations.at(i)->stop();
    old_animations.at(i)->deleteLater();
  }

  const int duration = olive::ui::AnimationDuration(120);
  if (duration <= 0) {
    setWindowOpacity(1.0);
    QMenu::showEvent(event);
    return;
  }

  setWindowOpacity(0.0);
  QMenu::showEvent(event);

  QPropertyAnimation* animation = new QPropertyAnimation(this, "windowOpacity", this);
  animation->setDuration(duration);
  animation->setStartValue(0.0);
  animation->setEndValue(1.0);
  animation->setEasingCurve(QEasingCurve::OutCubic);
  animation->start(QAbstractAnimation::DeleteWhenStopped);
}
