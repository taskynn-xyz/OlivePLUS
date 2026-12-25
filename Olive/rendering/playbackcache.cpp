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

#include "playbackcache.h"

#include <algorithm>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutexLocker>
#include <QStorageInfo>

#include "global/config.h"

namespace {
// Leave at least this much free space on the disk before writing cache files
const qint64 kMinDiskFreeBytes = 64LL * 1024LL * 1024LL;
}

PlaybackCache& PlaybackCache::instance() {
  static PlaybackCache cache;
  return cache;
}

PlaybackCache::PlaybackCache() :
  ram_bytes_(0),
  disk_bytes_(0),
  generation_(0),
  disk_warned_(false)
{}

PlaybackCache::~PlaybackCache() {
  // do not hold the lock while cleaning up at exit
  remove_disk_cache();
}

QString PlaybackCache::cache_dir() const {
  return QDir::tempPath() + QStringLiteral("/oliveplus_playback_cache_%1").arg(QCoreApplication::applicationPid());
}

QString PlaybackCache::stream_id(const void* seq, int width, int height, int divider) const {
  return QStringLiteral("%1_%2x%3_%4")
      .arg(reinterpret_cast<quintptr>(seq))
      .arg(width)
      .arg(height)
      .arg(divider);
}

QString PlaybackCache::make_key(const void* seq, long frame, int width, int height, int divider) const {
  return stream_id(seq, width, height, divider) + QStringLiteral("_") + QString::number(frame);
}

void PlaybackCache::remove_disk_cache() {
  QDir dir(cache_dir());
  if (dir.exists()) {
    dir.removeRecursively();
  }
}

void PlaybackCache::Invalidate() {
  QMutexLocker locker(&mutex_);
  ram_.clear();
  cached_frames_.clear();
  stale_frames_.clear();
  ram_bytes_ = 0;
  remove_disk_cache();
  disk_bytes_ = 0;
  generation_++;
  disk_warned_ = false;
}

void PlaybackCache::MarkStale() {
  QMutexLocker locker(&mutex_);

  for (QHash<QString, QSet<long>>::const_iterator it = cached_frames_.constBegin();
       it != cached_frames_.constEnd(); ++it) {
    if (!it.value().isEmpty()) {
      stale_frames_[it.key()].unite(it.value());
    }
  }
  cached_frames_.clear();
  generation_++;
}

quint64 PlaybackCache::Generation() const {
  QMutexLocker locker(&mutex_);
  return generation_;
}

bool PlaybackCache::Contains(const void* seq, long frame, int width, int height, int divider) const {
  if (seq == nullptr || width <= 0 || height <= 0) return false;
  QMutexLocker locker(&mutex_);
  return cached_frames_.value(stream_id(seq, width, height, divider)).contains(frame);
}

bool PlaybackCache::Get(const void* seq, long frame, int width, int height, int divider, QByteArray* out) {
  if (out == nullptr) return false;
  if (seq == nullptr || width <= 0 || height <= 0) return false;

  const qint64 expected = qint64(width) * qint64(height) * 4;
  const QString stream = stream_id(seq, width, height, divider);
  const QString key = make_key(seq, frame, width, height, divider);

  QMutexLocker locker(&mutex_);

  // Stale frames are old pixels from before an edit. Do not show them as cached previews.
  if (!cached_frames_.value(stream).contains(frame)) {
    return false;
  }

  QHash<QString, QByteArray>::const_iterator it = ram_.find(key);
  if (it != ram_.end()) {
    *out = it.value();
    return true;
  }

  // RAM does not have the frame: check the disk fallback
  QFile file(cache_dir() + "/" + key + ".raw");
  if (file.exists() && file.size() == expected && file.open(QIODevice::ReadOnly)) {
    QByteArray data = file.readAll();
    file.close();
    if (data.size() == expected) {
      *out = data;
      return true;
    }
  }
  return false;
}

bool PlaybackCache::Put(const void* seq, long frame, int width, int height, int divider, const QByteArray& data,
                        bool overwrite) {
  if (seq == nullptr || width <= 0 || height <= 0) return false;
  const qint64 expected = qint64(width) * qint64(height) * 4;
  if (data.size() != expected) return false;

  const QString stream = stream_id(seq, width, height, divider);
  const QString key = make_key(seq, frame, width, height, divider);
  const qint64 ram_limit = qint64(qMax(0, olive::CurrentConfig.playback_cache_ram_mb)) * 1024LL * 1024LL;
  const qint64 disk_limit = qint64(qMax(0, olive::CurrentConfig.playback_cache_disk_mb)) * 1024LL * 1024LL;

  QMutexLocker locker(&mutex_);

  const bool was_stale = stale_frames_.value(stream).contains(frame);
  const bool was_fresh = cached_frames_.value(stream).contains(frame);

  if (was_fresh && !overwrite) {
    return true;
  }

  if (ram_.contains(key)) {
    if (overwrite || was_stale) {
      ram_.insert(key, data);
    }
    stale_frames_[stream].remove(frame);
    cached_frames_[stream].insert(frame);
    return true;
  }

  // Use RAM first while there is room
  if (ram_bytes_ + expected <= ram_limit) {
    // replacing a stale disk frame: drop the old file so it does not waste disk budget
    if (was_stale) {
      const QString old_path = cache_dir() + "/" + key + ".raw";
      QFileInfo old_file(old_path);
      if (old_file.exists()) {
        const qint64 old_size = old_file.size();
        if (QFile::remove(old_path)) {
          disk_bytes_ = qMax(qint64(0), disk_bytes_ - old_size);
        }
      }
    }
    ram_.insert(key, data);
    ram_bytes_ += expected;
    stale_frames_[stream].remove(frame);
    cached_frames_[stream].insert(frame);
    return true;
  }

  // RAM is full: use the disk fallback
  if (disk_limit <= 0) {
    return false;
  }

  const QString dir_path = cache_dir();
  const QString file_path = dir_path + "/" + key + ".raw";
  QFileInfo existing_file(file_path);
  if (existing_file.exists()) {
    if (!overwrite && !was_stale) {
      if (existing_file.size() == expected) {
        stale_frames_[stream].remove(frame);
        cached_frames_[stream].insert(frame);
        return true;
      }
      return false;
    }
    qint64 old_size = existing_file.size();
    if (!QFile::remove(file_path)) {
      return false;
    }
    disk_bytes_ = qMax(qint64(0), disk_bytes_ - old_size);
  }

  if (disk_bytes_ + expected > disk_limit) {
    return false;
  }

  QDir dir(dir_path);
  if (!dir.exists() && !dir.mkpath(dir_path)) {
    return false;
  }

  QStorageInfo storage(dir_path);
  if (storage.isValid() && storage.bytesAvailable() < expected + kMinDiskFreeBytes) {
    // not enough free disk space: skip this frame instead of failing playback
    if (!disk_warned_) {
      qWarning() << "Playback cache: disk is full, caching paused";
      disk_warned_ = true;
    }
    return false;
  }

  QFile file(file_path);
  if (file.open(QIODevice::WriteOnly)) {
    if (file.write(data) == expected) {
      disk_bytes_ += expected;
      stale_frames_[stream].remove(frame);
      cached_frames_[stream].insert(frame);
      disk_warned_ = false;
      file.close();
      return true;
    } else {
      file.close();
      file.remove();
      disk_warned_ = false;
    }
    file.close();
  }
  return false;
}

namespace {

QVector<QPair<long, long>> frames_to_ranges(const QSet<long>& frames, long min_frame, long max_frame) {
  QVector<QPair<long, long>> ranges;
  QVector<long> visible;
  for (QSet<long>::const_iterator it = frames.constBegin(); it != frames.constEnd(); ++it) {
    if (*it >= min_frame && *it <= max_frame) {
      visible.append(*it);
    }
  }
  std::sort(visible.begin(), visible.end());

  long start = -1;
  long end = -1;
  for (int i=0;i<visible.size();i++) {
    long frame = visible.at(i);
    if (start < 0) {
      start = frame;
      end = frame;
    } else if (frame == end + 1) {
      end = frame;
    } else {
      ranges.append(qMakePair(start, end));
      start = frame;
      end = frame;
    }
  }
  if (start >= 0) {
    ranges.append(qMakePair(start, end));
  }
  return ranges;
}

} // namespace

QVector<QPair<long, long>> PlaybackCache::CachedRanges(const void* seq, int width, int height, int divider,
                                                       long min_frame, long max_frame) const {
  if (seq == nullptr || width <= 0 || height <= 0 || min_frame > max_frame) return QVector<QPair<long, long>>();

  QSet<long> frames;
  {
    QMutexLocker locker(&mutex_);
    frames = cached_frames_.value(stream_id(seq, width, height, divider));
  }
  return frames_to_ranges(frames, min_frame, max_frame);
}

QVector<QPair<long, long>> PlaybackCache::StaleRanges(const void* seq, int width, int height, int divider,
                                                      long min_frame, long max_frame) const {
  if (seq == nullptr || width <= 0 || height <= 0 || min_frame > max_frame) return QVector<QPair<long, long>>();

  QSet<long> frames;
  {
    QMutexLocker locker(&mutex_);
    frames = stale_frames_.value(stream_id(seq, width, height, divider));
  }
  return frames_to_ranges(frames, min_frame, max_frame);
}
