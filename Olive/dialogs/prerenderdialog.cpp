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

#include "prerenderdialog.h"

#include <climits>

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QOpenGLContext>
#include <QProgressBar>
#include <QPushButton>
#include <QShowEvent>
#include <QSlider>
#include <QSpinBox>
#include <QStorageInfo>
#include <QVBoxLayout>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "global/config.h"
#include "panels/panels.h"
#include "panels/timeline.h"
#include "panels/viewer.h"
#include "rendering/playbackcache.h"
#include "rendering/prerenderthread.h"
#include "timeline/clip.h"
#include "ui/viewerwidget.h"

namespace {
enum RangeMode {
  RANGE_ENTIRE,
  RANGE_WORKAREA,
  RANGE_PLAYHEAD_TO_END,
  RANGE_START_TO_PLAYHEAD,
  RANGE_SELECTED_CLIPS,
  RANGE_CUSTOM
};

const qint64 kBytesPerMB = 1024LL * 1024LL;
// Keep a small reserve free on the disk, matching the playback cache writer.
const qint64 kDiskSafetyBytes = 64LL * 1024LL * 1024LL;

qint64 available_memory_bytes() {
#ifdef Q_OS_WIN
  MEMORYSTATUSEX status;
  status.dwLength = sizeof(status);
  if (GlobalMemoryStatusEx(&status)) {
    return qint64(status.ullAvailPhys);
  }
  return 0;
#else
#ifdef _SC_AVPHYS_PAGES
  const long available_pages = sysconf(_SC_AVPHYS_PAGES);
  const long page_size = sysconf(_SC_PAGESIZE);
  if (available_pages > 0 && page_size > 0) {
    return qint64(available_pages) * qint64(page_size);
  }
#else
  const long page_size = sysconf(_SC_PAGESIZE);
#endif
  const long total_pages = sysconf(_SC_PHYS_PAGES);
  if (total_pages > 0 && page_size > 0) {
    return qint64(total_pages) * qint64(page_size);
  }
  return 0;
#endif
}

qint64 available_disk_bytes() {
  const QString path = QDir::tempPath();
  if (path.isEmpty()) {
    return 0;
  }
  QStorageInfo storage(path);
  if (storage.isValid()) {
    const qint64 available = storage.bytesAvailable();
    if (available > 0) {
      return available;
    }
  }
  return 0;
}

QString format_size_mb(int mb) {
  if (mb <= 0) {
    return QObject::tr("Off");
  }
  if (mb >= 1024 * 1024) {
    return QString::number(double(mb) / (1024.0 * 1024.0), 'f', 2) + QObject::tr(" TB");
  }
  if (mb >= 1024) {
    return QString::number(double(mb) / 1024.0, 'f', 1) + QObject::tr(" GB");
  }
  return QString::number(mb) + QObject::tr(" MB");
}

QString format_duration(qint64 ms) {
  if (ms < 0) ms = 0;
  qint64 total_seconds = ms / 1000;
  qint64 hours = total_seconds / 3600;
  qint64 minutes = (total_seconds / 60) % 60;
  qint64 seconds = total_seconds % 60;
  return QString("%1:%2:%3")
      .arg(hours, 2, 10, QChar('0'))
      .arg(minutes, 2, 10, QChar('0'))
      .arg(seconds, 2, 10, QChar('0'));
}
}

PrerenderDialog::PrerenderDialog(QWidget* parent) :
  QDialog(parent),
  thread_(nullptr),
  running_(false),
  paused_(false),
  updating_range_(false),
  range_valid_(false),
  start_msecs_(0)
{
  setWindowTitle(tr("Prerender Playback Cache"));
  setMinimumWidth(520);
  setup_ui();
  update_range_ui();
}

PrerenderDialog::~PrerenderDialog() {
  stop_and_wait();
}

void PrerenderDialog::setup_ui() {
  QVBoxLayout* layout = new QVBoxLayout(this);

  // Range
  QGroupBox* range_group = new QGroupBox(tr("Range"), this);
  QGridLayout* range_layout = new QGridLayout(range_group);

  range_layout->addWidget(new QLabel(tr("Range:"), range_group), 0, 0);
  range_mode_ = new QComboBox(range_group);
  range_mode_->addItem(tr("Entire Sequence"), RANGE_ENTIRE);
  range_mode_->addItem(tr("Work Area"), RANGE_WORKAREA);
  range_mode_->addItem(tr("Playhead to End"), RANGE_PLAYHEAD_TO_END);
  range_mode_->addItem(tr("Start to Playhead"), RANGE_START_TO_PLAYHEAD);
  range_mode_->addItem(tr("Selected Clips"), RANGE_SELECTED_CLIPS);
  range_mode_->addItem(tr("Custom Range"), RANGE_CUSTOM);
  range_layout->addWidget(range_mode_, 0, 1, 1, 3);

  range_layout->addWidget(new QLabel(tr("Start frame:"), range_group), 1, 0);
  start_frame_ = new QSpinBox(range_group);
  start_frame_->setRange(0, INT_MAX);
  range_layout->addWidget(start_frame_, 1, 1);

  range_layout->addWidget(new QLabel(tr("End frame:"), range_group), 1, 2);
  end_frame_ = new QSpinBox(range_group);
  end_frame_->setRange(0, INT_MAX);
  range_layout->addWidget(end_frame_, 1, 3);

  range_info_ = new QLabel(range_group);
  range_layout->addWidget(range_info_, 2, 0, 1, 4);

  cache_info_ = new QLabel(range_group);
  range_layout->addWidget(cache_info_, 3, 0, 1, 4);

  layout->addWidget(range_group);

  // Render options
  QGroupBox* options_group = new QGroupBox(tr("Render Options"), this);
  QGridLayout* options_layout = new QGridLayout(options_group);

  options_layout->addWidget(new QLabel(tr("Preview quality:"), options_group), 0, 0);
  quality_combo_ = new QComboBox(options_group);
  quality_combo_->addItem(tr("Current Preview Quality"), 0);
  quality_combo_->addItem(tr("Full"), 1);
  quality_combo_->addItem(tr("1/2"), 2);
  quality_combo_->addItem(tr("1/4"), 4);
  quality_combo_->addItem(tr("1/8"), 8);
  quality_combo_->addItem(tr("1/16"), 16);
  quality_combo_->setToolTip(tr("Frames are cached at this preview quality"));
  options_layout->addWidget(quality_combo_, 0, 1);

  options_layout->addWidget(new QLabel(tr("Frame step:"), options_group), 0, 2);
  step_spin_ = new QSpinBox(options_group);
  step_spin_->setRange(1, 100);
  step_spin_->setValue(1);
  step_spin_->setSuffix(tr(" frames"));
  step_spin_->setToolTip(tr("Render every Nth frame. Use 1 to cache every frame."));
  options_layout->addWidget(step_spin_, 0, 3);

  options_layout->addWidget(new QLabel(tr("Existing frames:"), options_group), 1, 0);
  existing_combo_ = new QComboBox(options_group);
  existing_combo_->addItem(tr("Skip already cached frames"), 0);
  existing_combo_->addItem(tr("Render again and overwrite cached frames"), 1);
  existing_combo_->setToolTip(tr("Choose what happens when a frame is already in the cache"));
  options_layout->addWidget(existing_combo_, 1, 1);

  options_layout->addWidget(new QLabel(tr("Retries for frames not ready:"), options_group), 1, 2);
  retries_spin_ = new QSpinBox(options_group);
  retries_spin_->setRange(0, 100);
  retries_spin_->setValue(5);
  retries_spin_->setSuffix(tr(" tries"));
  retries_spin_->setToolTip(tr("Try a frame again when its source media is still loading"));
  options_layout->addWidget(retries_spin_, 1, 3);

  clear_before_check_ = new QCheckBox(tr("Clear playback cache before starting"), options_group);
  options_layout->addWidget(clear_before_check_, 2, 0, 1, 4);

  reverse_check_ = new QCheckBox(tr("Render from end to start"), options_group);
  options_layout->addWidget(reverse_check_, 3, 0, 1, 4);

  layout->addWidget(options_group);

  // Cache limits
  QGroupBox* cache_group = new QGroupBox(tr("Cache Limits"), this);
  QGridLayout* cache_layout = new QGridLayout(cache_group);
  cache_layout->setColumnStretch(1, 1);

  cache_layout->addWidget(new QLabel(tr("RAM limit:"), cache_group), 0, 0);
  ram_limit_slider_ = new QSlider(Qt::Horizontal, cache_group);
  ram_limit_slider_->setRange(0, 65536);
  ram_limit_slider_->setValue(olive::CurrentConfig.playback_cache_ram_mb);
  ram_limit_slider_->setToolTip(tr("0 = use the disk cache only. The maximum follows available system memory."));
  cache_layout->addWidget(ram_limit_slider_, 0, 1);
  ram_limit_value_ = new QLabel(cache_group);
  ram_limit_value_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  ram_limit_value_->setMinimumWidth(190);
  cache_layout->addWidget(ram_limit_value_, 0, 2);

  cache_layout->addWidget(new QLabel(tr("Disk limit:"), cache_group), 1, 0);
  disk_limit_slider_ = new QSlider(Qt::Horizontal, cache_group);
  disk_limit_slider_->setRange(0, 1048576);
  disk_limit_slider_->setValue(olive::CurrentConfig.playback_cache_disk_mb);
  disk_limit_slider_->setToolTip(tr("0 = do not write the cache to disk. The maximum follows free space on the cache drive."));
  cache_layout->addWidget(disk_limit_slider_, 1, 1);
  disk_limit_value_ = new QLabel(cache_group);
  disk_limit_value_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  disk_limit_value_->setMinimumWidth(190);
  cache_layout->addWidget(disk_limit_value_, 1, 2);

  QLabel* cache_note = new QLabel(tr("Preview frames cache automatically as they render. Prerendering fills the cache ahead of playback. Slider limits follow the memory and disk space available on this machine."), cache_group);
  cache_note->setWordWrap(true);
  cache_layout->addWidget(cache_note, 2, 0, 1, 3);

  connect(ram_limit_slider_, &QSlider::valueChanged, this, &PrerenderDialog::update_cache_limit_labels);
  connect(disk_limit_slider_, &QSlider::valueChanged, this, &PrerenderDialog::update_cache_limit_labels);

  refresh_cache_limits();
  ram_limit_slider_->setValue(olive::CurrentConfig.playback_cache_ram_mb);
  disk_limit_slider_->setValue(olive::CurrentConfig.playback_cache_disk_mb);
  update_cache_limit_labels();

  layout->addWidget(cache_group);

  // Progress
  QGroupBox* progress_group = new QGroupBox(tr("Progress"), this);
  QVBoxLayout* progress_layout = new QVBoxLayout(progress_group);

  progress_bar_ = new QProgressBar(progress_group);
  progress_bar_->setRange(0, 100);
  progress_bar_->setValue(0);
  progress_layout->addWidget(progress_bar_);

  status_label_ = new QLabel(tr("Ready."), progress_group);
  progress_layout->addWidget(status_label_);

  stats_label_ = new QLabel(tr("Cached: 0   Skipped: 0   Failed: 0"), progress_group);
  progress_layout->addWidget(stats_label_);

  eta_label_ = new QLabel(tr("Elapsed: 00:00:00   Remaining: 00:00:00"), progress_group);
  progress_layout->addWidget(eta_label_);

  layout->addWidget(progress_group);

  // Buttons
  QHBoxLayout* button_layout = new QHBoxLayout();
  start_button_ = new QPushButton(tr("Start Prerender"), this);
  pause_button_ = new QPushButton(tr("Pause"), this);
  stop_button_ = new QPushButton(tr("Stop"), this);
  clear_button_ = new QPushButton(tr("Clear Cache"), this);
  close_button_ = new QPushButton(tr("Close"), this);
  button_layout->addWidget(start_button_);
  button_layout->addWidget(pause_button_);
  button_layout->addWidget(stop_button_);
  button_layout->addWidget(clear_button_);
  button_layout->addStretch();
  button_layout->addWidget(close_button_);
  layout->addLayout(button_layout);

  connect(range_mode_, SIGNAL(currentIndexChanged(int)), this, SLOT(range_mode_changed()));
  connect(start_frame_, SIGNAL(valueChanged(int)), this, SLOT(range_values_changed()));
  connect(end_frame_, SIGNAL(valueChanged(int)), this, SLOT(range_values_changed()));
  connect(quality_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(range_values_changed()));
  connect(start_button_, SIGNAL(clicked()), this, SLOT(start_prerender()));
  connect(pause_button_, SIGNAL(clicked()), this, SLOT(toggle_pause()));
  connect(stop_button_, SIGNAL(clicked()), this, SLOT(stop_prerender()));
  connect(clear_button_, SIGNAL(clicked()), this, SLOT(clear_cache()));
  connect(close_button_, SIGNAL(clicked()), this, SLOT(close()));

  pause_button_->setEnabled(false);
  stop_button_->setEnabled(false);
}

int PrerenderDialog::quality_divider() const {
  int data = quality_combo_->currentData().toInt();
  if (data > 0) {
    return data;
  }
  return olive::CurrentConfig.playback_divider();
}

bool PrerenderDialog::get_range(long* start, long* end, QString* reason) const {
  Sequence* seq = (panel_sequence_viewer != nullptr) ? panel_sequence_viewer->seq.get() : nullptr;
  if (seq == nullptr) {
    if (reason != nullptr) *reason = tr("No sequence is open.");
    return false;
  }

  long seq_end = seq->getEndFrame() - 1;
  if (seq_end < 0) {
    if (reason != nullptr) *reason = tr("The sequence has no frames.");
    return false;
  }

  long first = 0;
  long last = seq_end;

  switch (range_mode_->currentIndex()) {
  case RANGE_ENTIRE:
    first = 0;
    last = seq_end;
    break;
  case RANGE_WORKAREA:
    if (!seq->using_workarea) {
      if (reason != nullptr) *reason = tr("The sequence has no work area. Set In and Out points first.");
      return false;
    }
    first = qBound(0L, seq->workarea_in, seq_end);
    last = qBound(-1L, seq->workarea_out - 1, seq_end);
    if (last < first) {
      if (reason != nullptr) *reason = tr("The work area has no frames.");
      return false;
    }
    break;
  case RANGE_PLAYHEAD_TO_END:
    first = qBound(0L, seq->playhead, seq_end);
    last = seq_end;
    break;
  case RANGE_START_TO_PLAYHEAD:
    first = 0;
    last = qBound(0L, seq->playhead, seq_end);
    break;
  case RANGE_SELECTED_CLIPS:
  {
    long min_in = LONG_MAX;
    long max_out = LONG_MIN;
    for (int i=0;i<seq->clips.size();i++) {
      Clip* clip = seq->clips.at(i).get();
      if (clip != nullptr && seq->IsClipSelected(clip, true)) {
        min_in = qMin(min_in, clip->timeline_in());
        max_out = qMax(max_out, clip->timeline_out());
      }
    }
    if (max_out <= min_in) {
      if (reason != nullptr) *reason = tr("No clips are selected.");
      return false;
    }
    first = qBound(0L, min_in, seq_end);
    last = qBound(-1L, max_out - 1, seq_end);
    if (last < first) {
      if (reason != nullptr) *reason = tr("The selected clips have no frames inside the sequence.");
      return false;
    }
    break;
  }
  case RANGE_CUSTOM:
    first = start_frame_->value();
    last = end_frame_->value();
    if (last < first) {
      if (reason != nullptr) *reason = tr("End frame is before the start frame.");
      return false;
    }
    if (first > seq_end) {
      if (reason != nullptr) *reason = tr("Start frame is after the end of the sequence.");
      return false;
    }
    last = qMin(last, seq_end);
    break;
  default:
    break;
  }

  if (start != nullptr) *start = first;
  if (end != nullptr) *end = last;
  return true;
}

void PrerenderDialog::range_mode_changed() {
  update_range_ui();
}

void PrerenderDialog::range_values_changed() {
  if (updating_range_) return;
  update_range_ui();
}

void PrerenderDialog::update_range_ui() {
  Sequence* seq = (panel_sequence_viewer != nullptr) ? panel_sequence_viewer->seq.get() : nullptr;
  long seq_end = (seq != nullptr) ? qMax(0L, seq->getEndFrame() - 1) : 0;
  bool custom = (range_mode_->currentIndex() == RANGE_CUSTOM);

  updating_range_ = true;

  start_frame_->setMaximum(int(qMin(seq_end, long(INT_MAX))));
  end_frame_->setMaximum(int(qMin(seq_end, long(INT_MAX))));
  start_frame_->setEnabled(!running_ && custom);
  end_frame_->setEnabled(!running_ && custom);

  if (!custom) {
    long first = 0;
    long last = 0;
    if (get_range(&first, &last, nullptr)) {
      start_frame_->setValue(int(first));
      end_frame_->setValue(int(last));
    }
  }

  updating_range_ = false;

  long first = 0;
  long last = 0;
  QString reason;
  range_valid_ = get_range(&first, &last, &reason);

  if (!range_valid_) {
    range_info_->setText(reason);
    cache_info_->setText(QString());
  } else {
    long frame_count = last - first + 1;
    range_info_->setText(tr("Frames %1 to %2 (%3 frames)").arg(first).arg(last).arg(frame_count));

    long cached_count = 0;
    if (seq != nullptr) {
      int divider = quality_divider();
      int tex_width = qMax(1, seq->width / divider);
      int tex_height = qMax(1, seq->height / divider);
      QVector<QPair<long, long>> ranges = PlaybackCache::instance().CachedRanges(
            seq, tex_width, tex_height, divider, first, last);
      for (int i=0;i<ranges.size();i++) {
        cached_count += ranges.at(i).second - ranges.at(i).first + 1;
      }
    }
    cache_info_->setText(tr("Already cached in this range: %1 of %2 frames").arg(cached_count).arg(frame_count));
  }

  start_button_->setEnabled(!running_ && thread_ == nullptr && range_valid_);
}

void PrerenderDialog::set_running_ui(bool running) {
  range_mode_->setEnabled(!running);
  quality_combo_->setEnabled(!running);
  step_spin_->setEnabled(!running);
  existing_combo_->setEnabled(!running);
  retries_spin_->setEnabled(!running);
  clear_before_check_->setEnabled(!running);
  reverse_check_->setEnabled(!running);
  ram_limit_slider_->setEnabled(!running);
  disk_limit_slider_->setEnabled(!running);
  start_button_->setEnabled(!running && range_valid_);
  pause_button_->setEnabled(running);
  stop_button_->setEnabled(running);
  clear_button_->setEnabled(!running);
  if (!running) {
    paused_ = false;
    pause_button_->setText(tr("Pause"));
  }
  range_mode_changed();
}

void PrerenderDialog::start_prerender() {
  if (thread_ != nullptr) return;
  if (panel_sequence_viewer == nullptr || panel_sequence_viewer->seq == nullptr) {
    status_label_->setText(tr("No sequence is open."));
    return;
  }

  long start = 0;
  long end = 0;
  QString reason;
  if (!get_range(&start, &end, &reason)) {
    status_label_->setText(reason);
    return;
  }

  QOpenGLContext* share = panel_sequence_viewer->viewer_widget->get_share_context();
  if (share == nullptr) {
    status_label_->setText(tr("The preview is not ready yet. Open the sequence and try again."));
    return;
  }

  if (panel_sequence_viewer->playing) panel_sequence_viewer->pause();
  if (panel_footage_viewer != nullptr && panel_footage_viewer->playing) panel_footage_viewer->pause();

  olive::CurrentConfig.playback_cache_ram_mb = ram_limit_slider_->value();
  olive::CurrentConfig.playback_cache_disk_mb = disk_limit_slider_->value();

  if (clear_before_check_->isChecked()) {
    PlaybackCache::instance().Invalidate();
  }

  source_seq_ = panel_sequence_viewer->seq;
  render_seq_ = source_seq_->copy_for_render();
  if (render_seq_ == nullptr) {
    source_seq_.reset();
    status_label_->setText(tr("Could not prepare the sequence for prerendering."));
    return;
  }

  PrerenderThread::Params params;
  params.start_frame = start;
  params.end_frame = end;
  params.frame_step = step_spin_->value();
  params.divider = quality_divider();
  params.skip_cached = (existing_combo_->currentIndex() == 0);
  params.overwrite_cached = (existing_combo_->currentIndex() == 1);
  params.reverse = reverse_check_->isChecked();
  params.retries = retries_spin_->value();
  params.cache_generation = PlaybackCache::instance().Generation();

  thread_ = new PrerenderThread(params, render_seq_.get(), source_seq_.get(), share, this);

  connect(thread_, SIGNAL(ProgressChanged(long,int,int,int,int,int)),
          this, SLOT(on_progress(long,int,int,int,int,int)));
  connect(thread_, SIGNAL(Finished(bool,int,int,int,bool,QString)),
          this, SLOT(on_finished(bool,int,int,int,bool,QString)));
  connect(thread_, SIGNAL(finished()), this, SLOT(on_thread_finished()));

  running_ = true;
  paused_ = false;
  start_msecs_ = QDateTime::currentMSecsSinceEpoch();
  progress_bar_->setValue(0);
  status_label_->setText(tr("Preparing prerender..."));
  stats_label_->setText(tr("Cached: 0   Skipped: 0   Failed: 0"));
  eta_label_->setText(tr("Elapsed: 00:00:00   Remaining: 00:00:00"));
  set_running_ui(true);

  thread_->start();
}

void PrerenderDialog::toggle_pause() {
  if (thread_ == nullptr) return;
  paused_ = !paused_;
  thread_->setPaused(paused_);
  pause_button_->setText(paused_ ? tr("Resume") : tr("Pause"));
  if (paused_) {
    status_label_->setText(tr("Paused."));
  }
}

void PrerenderDialog::stop_prerender() {
  if (thread_ == nullptr) return;
  stop_and_wait();
  status_label_->setText(tr("Stopped."));
  update_range_ui();
  if (panel_timeline != nullptr) panel_timeline->repaint_timeline();
}

void PrerenderDialog::clear_cache() {
  stop_and_wait();
  PlaybackCache::instance().Invalidate();
  progress_bar_->setValue(0);
  stats_label_->setText(tr("Cached: 0   Skipped: 0   Failed: 0"));
  eta_label_->setText(tr("Elapsed: 00:00:00   Remaining: 00:00:00"));
  status_label_->setText(tr("Playback cache cleared."));
  update_range_ui();
  if (panel_timeline != nullptr) panel_timeline->repaint_timeline();
}

void PrerenderDialog::stop_and_wait() {
  if (thread_ != nullptr) {
    thread_->stop();
    thread_->wait();
    thread_->disconnect(this);
    delete thread_;
    thread_ = nullptr;
  }
  render_seq_.reset();
  source_seq_.reset();
  running_ = false;
  paused_ = false;
  set_running_ui(false);
}

void PrerenderDialog::on_progress(long frame, int done, int total, int rendered, int skipped, int failed) {
  if (total > 0) {
    progress_bar_->setValue(int((qint64(done) * 100) / total));
  }
  status_label_->setText(tr("Prerendering frame %1 (%2 of %3)").arg(frame).arg(done).arg(total));
  stats_label_->setText(tr("Cached: %1   Skipped: %2   Failed: %3").arg(rendered).arg(skipped).arg(failed));

  qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - start_msecs_;
  qint64 remaining = 0;
  if (done > 0 && total > done) {
    remaining = (elapsed / done) * (total - done);
  }
  eta_label_->setText(tr("Elapsed: %1   Remaining: %2").arg(format_duration(elapsed)).arg(format_duration(remaining)));

  if (panel_timeline != nullptr) {
    panel_timeline->repaint_timeline();
  }
}

void PrerenderDialog::on_finished(bool stopped, int rendered, int skipped, int failed, bool cache_full, const QString& error) {
  if (!cache_full) {
    progress_bar_->setValue(stopped ? progress_bar_->value() : 100);
  }
  stats_label_->setText(tr("Cached: %1   Skipped: %2   Failed: %3").arg(rendered).arg(skipped).arg(failed));

  if (!error.isEmpty()) {
    status_label_->setText(error);
  } else if (stopped) {
    status_label_->setText(tr("Prerender stopped."));
  } else if (failed > 0) {
    status_label_->setText(tr("Prerender finished with %1 failed frames.").arg(failed));
  } else {
    status_label_->setText(tr("Prerender finished."));
  }

  if (panel_timeline != nullptr) {
    panel_timeline->repaint_timeline();
  }
}

void PrerenderDialog::on_thread_finished() {
  PrerenderThread* finished_thread = qobject_cast<PrerenderThread*>(sender());
  if (finished_thread == nullptr || finished_thread != thread_) {
    return;
  }
  thread_->wait();
  thread_->deleteLater();
  thread_ = nullptr;
  render_seq_.reset();
  source_seq_.reset();
  running_ = false;
  paused_ = false;
  set_running_ui(false);
}

void PrerenderDialog::refresh_cache_limits() {
  if (ram_limit_slider_ == nullptr || disk_limit_slider_ == nullptr) {
    return;
  }

  const qint64 ram_bytes = available_memory_bytes();
  int ram_max_mb = 65536;
  if (ram_bytes > 0) {
    ram_max_mb = int(qBound<qint64>(1LL, ram_bytes / kBytesPerMB, 1048576LL));
  }
  ram_limit_slider_->setRange(0, qMax(0, ram_max_mb));
  ram_limit_slider_->setSingleStep(qMax(1, ram_max_mb / 256));
  ram_limit_slider_->setPageStep(qMax(1, ram_max_mb / 10));

  const qint64 disk_bytes = available_disk_bytes();
  int disk_max_mb = 1048576;
  if (disk_bytes > 0) {
    const qint64 usable_bytes = qMax<qint64>(0, disk_bytes - kDiskSafetyBytes);
    disk_max_mb = int(qBound<qint64>(0LL, usable_bytes / kBytesPerMB, 16777216LL));
  }
  disk_limit_slider_->setRange(0, qMax(0, disk_max_mb));
  disk_limit_slider_->setSingleStep(qMax(1, disk_max_mb / 256));
  disk_limit_slider_->setPageStep(qMax(1, disk_max_mb / 10));

  update_cache_limit_labels();
}

void PrerenderDialog::update_cache_limit_labels() {
  if (ram_limit_value_ == nullptr || disk_limit_value_ == nullptr
      || ram_limit_slider_ == nullptr || disk_limit_slider_ == nullptr) {
    return;
  }
  ram_limit_value_->setText(tr("%1 / %2 available")
                            .arg(format_size_mb(ram_limit_slider_->value()),
                                 format_size_mb(ram_limit_slider_->maximum())));
  disk_limit_value_->setText(tr("%1 / %2 available")
                             .arg(format_size_mb(disk_limit_slider_->value()),
                                  format_size_mb(disk_limit_slider_->maximum())));
}

void PrerenderDialog::showEvent(QShowEvent* e) {
  QDialog::showEvent(e);
  if (!running_) {
    refresh_cache_limits();
    ram_limit_slider_->setValue(olive::CurrentConfig.playback_cache_ram_mb);
    disk_limit_slider_->setValue(olive::CurrentConfig.playback_cache_disk_mb);
    update_cache_limit_labels();
    update_range_ui();
  }
}

void PrerenderDialog::closeEvent(QCloseEvent* e) {
  stop_and_wait();
  QDialog::closeEvent(e);
}
