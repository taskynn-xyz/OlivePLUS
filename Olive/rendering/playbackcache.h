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

#ifndef PLAYBACKCACHE_H
#define PLAYBACKCACHE_H

#include <QByteArray>
#include <QHash>
#include <QMutex>
#include <QPair>
#include <QSet>
#include <QString>
#include <QVector>

/**
 * @brief Cache of rendered playback frames
 *
 * Stores finished preview frames (raw RGBA8 pixels) so that replaying or scrubbing over
 * already rendered frames does not have to run the compositor again. Frames are kept in
 * RAM while there is room in the configured RAM budget. When RAM is full, new frames are
 * written to a temporary folder on disk instead. When the disk budget or free disk space
 * is used up, caching stops for that frame and playback continues from the normal renderer.
 *
 * Editing an effect or parameter marks existing cached frames as stale instead of deleting
 * them. Stale frames are shown in blue in the cache bar, are not returned by Get(), and are
 * replaced with fresh frames as those frames render again. Sequence changes and preview
 * resolution changes clear the whole cache.
 */
class PlaybackCache {
public:
  static PlaybackCache& instance();

  /**
   * @brief Look up a rendered frame
   *
   * Checks RAM first, then the disk cache. Returns true and fills out with RGBA8 pixels
   * when the frame is found.
   */
  bool Get(const void* seq, long frame, int width, int height, int divider, QByteArray* out);

  /**
   * @brief Store a rendered frame
   *
   * Stores the frame in RAM while the RAM budget allows it. Otherwise it is written to
   * the disk cache when the disk budget and free disk space allow it.
   */
  bool Put(const void* seq, long frame, int width, int height, int divider, const QByteArray& data,
           bool overwrite = false);

  /**
   * @brief Check whether a frame is already cached
   */
  bool Contains(const void* seq, long frame, int width, int height, int divider) const;

  /**
   * @brief Get ranges of cached frames for UI display
   *
   * Returns inclusive frame ranges inside [min_frame, max_frame] for the given preview
   * size. Adjacent cached frames are merged into one range.
   */
  QVector<QPair<long, long>> CachedRanges(const void* seq, int width, int height, int divider,
                                          long min_frame, long max_frame) const;

  /**
   * @brief Get ranges of stale frames for UI display
   *
   * Stale frames are old cached frames from before an edit. Get() ignores them until they
   * are rendered again.
   */
  QVector<QPair<long, long>> StaleRanges(const void* seq, int width, int height, int divider,
                                         long min_frame, long max_frame) const;

  /**
   * @brief Mark all fresh cached frames as stale
   *
   * Keeps the old pixels so the cache bar can show them in blue. Rendering a frame again
   * replaces its stale entry with a fresh one.
   */
  void MarkStale();

  /**
   * @brief Remove all cached frames from RAM and disk
   */
  void Invalidate();

  /**
   * @brief Version of the cache contents
   *
   * Incremented by Invalidate(). Background work can use this to stop when the
   * project changes and the cache is cleared.
   */
  quint64 Generation() const;

private:
  PlaybackCache();
  ~PlaybackCache();

  QString stream_id(const void* seq, int width, int height, int divider) const;
  QString make_key(const void* seq, long frame, int width, int height, int divider) const;
  QString cache_dir() const;
  void remove_disk_cache();

  mutable QMutex mutex_;
  QHash<QString, QByteArray> ram_;
  QHash<QString, QSet<long>> cached_frames_;
  QHash<QString, QSet<long>> stale_frames_;
  qint64 ram_bytes_;
  qint64 disk_bytes_;
  quint64 generation_;
  bool disk_warned_;
};

#endif // PLAYBACKCACHE_H
