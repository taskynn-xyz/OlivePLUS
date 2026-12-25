#ifndef MENU_H
#define MENU_H

#include <QMenu>

class QShowEvent;

class Menu : public QMenu
{
public:
  Menu(QWidget* parent = nullptr);
  Menu(const QString &title, QWidget *parent = nullptr);
protected:
  void showEvent(QShowEvent* event) override;
};

#endif // MENU_H
