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

#ifndef PLAYBACKCACHEBAR_H
#define PLAYBACKCACHEBAR_H

#include <QTimer>
#include <QWidget>

class PlaybackCacheBar : public QWidget
{
  Q_OBJECT
public:
  explicit PlaybackCacheBar(QWidget *parent = 0);

protected:
  void paintEvent(QPaintEvent*);
  void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;

private:
  QTimer update_timer_;
};

#endif // PLAYBACKCACHEBAR_H
