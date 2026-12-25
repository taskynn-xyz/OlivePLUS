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

#ifndef PRERENDERTHREAD_H
#define PRERENDERTHREAD_H

#include <QOffscreenSurface>
#include <QMutex>
#include <QString>
#include <QThread>
#include <QWaitCondition>

class QOpenGLContext;
class Sequence;

/**
 * @brief Background renderer that fills the playback cache
 *
 * Renders a private copy of a sequence frame by frame into the PlaybackCache without
 * touching the playhead or the preview used by the Viewer. The copy shares the Viewer's
 * OpenGL context group so all media and effects can be rendered in a separate thread.
 */
class PrerenderThread : public QThread {
  Q_OBJECT
public:
  struct Params {
    long start_frame;
    long end_frame;
    int frame_step;
    int divider;
    bool skip_cached;
    bool overwrite_cached;
    bool reverse;
    int retries;
    quint64 cache_generation;
  };

  PrerenderThread(const Params& params,
                  Sequence* render_seq,
                  const void* cache_seq,
                  QOpenGLContext* share_context,
                  QObject* parent = nullptr);
  ~PrerenderThread();

  void stop();
  void setPaused(bool paused);
  bool isPaused() const;

signals:
  void ProgressChanged(long frame, int done, int total, int rendered, int skipped, int failed);
  void Finished(bool stopped, int rendered, int skipped, int failed, bool cache_full, const QString& error);

protected:
  void run() override;

private:
  void wait_if_paused();
  bool stop_requested() const;
  quint64 current_generation() const;

  Params params_;
  Sequence* render_seq_;
  const void* cache_seq_;
  QOpenGLContext* share_ctx_;
  QOpenGLContext* ctx_;
  bool context_ok_;
  QOffscreenSurface surface_;

  mutable QMutex mutex_;
  QWaitCondition pause_cond_;
  bool stop_;
  bool paused_;
};

#endif // PRERENDERTHREAD_H
