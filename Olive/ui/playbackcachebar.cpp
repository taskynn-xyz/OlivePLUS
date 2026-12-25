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

#include "playbackcachebar.h"

#include <QPainter>

#include "panels/panels.h"
#include "panels/timeline.h"
#include "panels/viewer.h"
#include "rendering/playbackcache.h"
#include "timeline/sequence.h"
#include "global/config.h"
#include "ui/styling.h"

PlaybackCacheBar::PlaybackCacheBar(QWidget *parent) :
  QWidget(parent)
{
  setFixedHeight(6);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setToolTip(tr("Green marks fresh cached frames. Blue marks old frames that need a refresh."));
  setAttribute(Qt::WA_OpaquePaintEvent);

  update_timer_.setInterval(100);
  connect(&update_timer_, SIGNAL(timeout()), this, SLOT(update()));
}

void PlaybackCacheBar::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  if (!update_timer_.isActive()) {
    update_timer_.start();
  }
  update();
}

void PlaybackCacheBar::hideEvent(QHideEvent* event) {
  QWidget::hideEvent(event);
  update_timer_.stop();
}

void PlaybackCacheBar::paintEvent(QPaintEvent*) {
  QPainter p(this);

  const olive::styling::Theme theme = olive::styling::CurrentTheme();
  p.fillRect(rect(), theme.field);
  p.setPen(theme.border);
  p.drawLine(0, height() - 1, width(), height() - 1);

  if (panel_timeline == nullptr || panel_sequence_viewer == nullptr
      || panel_sequence_viewer->seq == nullptr) {
    return;
  }

  Sequence* seq = panel_sequence_viewer->seq.get();
  const int divider = olive::CurrentConfig.playback_divider();
  const int width_px = qMax(1, seq->width / divider);
  const int height_px = qMax(1, seq->height / divider);

  long first_frame = panel_timeline->getTimelineFrameFromScreenPoint(0);
  long last_frame = panel_timeline->getTimelineFrameFromScreenPoint(qMax(0, width() - 1));
  if (last_frame < first_frame) {
    return;
  }

  const QVector<QPair<long, long>> stale_ranges = PlaybackCache::instance().StaleRanges(
        seq, width_px, height_px, divider, first_frame, last_frame);
  const QVector<QPair<long, long>> fresh_ranges = PlaybackCache::instance().CachedRanges(
        seq, width_px, height_px, divider, first_frame, last_frame);

  const QColor stale_color = theme.dark ? QColor(70, 132, 232) : QColor(56, 112, 204);
  const QColor cached_color = theme.dark ? QColor(72, 187, 96) : QColor(56, 158, 76);

  for (int i=0;i<stale_ranges.size();i++) {
    int start_x = panel_timeline->getTimelineScreenPointFromFrame(stale_ranges.at(i).first);
    int end_x = panel_timeline->getTimelineScreenPointFromFrame(stale_ranges.at(i).second + 1);
    if (end_x <= start_x) {
      end_x = start_x + 1;
    }
    QRect bar_rect(start_x, 0, end_x - start_x, height() - 1);
    p.fillRect(bar_rect.intersected(rect()), stale_color);
  }

  for (int i=0;i<fresh_ranges.size();i++) {
    int start_x = panel_timeline->getTimelineScreenPointFromFrame(fresh_ranges.at(i).first);
    int end_x = panel_timeline->getTimelineScreenPointFromFrame(fresh_ranges.at(i).second + 1);
    if (end_x <= start_x) {
      end_x = start_x + 1;
    }
    QRect bar_rect(start_x, 0, end_x - start_x, height() - 1);
    p.fillRect(bar_rect.intersected(rect()), cached_color);
  }
}
