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

#ifndef PRERENDERDIALOG_H
#define PRERENDERDIALOG_H

#include <QDialog>

#include "timeline/sequence.h"

class QCheckBox;
class QCloseEvent;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QShowEvent;
class QSlider;
class QSpinBox;
class PrerenderThread;

/**
 * @brief Tool dialog for prerendering frames into the playback cache
 */
class PrerenderDialog : public QDialog {
  Q_OBJECT
public:
  explicit PrerenderDialog(QWidget* parent = nullptr);
  ~PrerenderDialog();

  void stop_and_wait();

protected:
  void closeEvent(QCloseEvent* e) override;
  void showEvent(QShowEvent* e) override;

private slots:
  void range_mode_changed();
  void range_values_changed();
  void start_prerender();
  void toggle_pause();
  void stop_prerender();
  void clear_cache();
  void on_progress(long frame, int done, int total, int rendered, int skipped, int failed);
  void on_finished(bool stopped, int rendered, int skipped, int failed, bool cache_full, const QString& error);
  void on_thread_finished();

private:
  void setup_ui();
  void update_range_ui();
  void set_running_ui(bool running);
  void refresh_cache_limits();
  void update_cache_limit_labels();
  int quality_divider() const;
  bool get_range(long* start, long* end, QString* reason) const;

  QComboBox* range_mode_;
  QSpinBox* start_frame_;
  QSpinBox* end_frame_;
  QLabel* range_info_;
  QLabel* cache_info_;
  QComboBox* quality_combo_;
  QSpinBox* step_spin_;
  QSpinBox* retries_spin_;
  QComboBox* existing_combo_;
  QCheckBox* clear_before_check_;
  QCheckBox* reverse_check_;
  QSlider* ram_limit_slider_;
  QSlider* disk_limit_slider_;
  QLabel* ram_limit_value_;
  QLabel* disk_limit_value_;
  QProgressBar* progress_bar_;
  QLabel* status_label_;
  QLabel* stats_label_;
  QLabel* eta_label_;
  QPushButton* start_button_;
  QPushButton* pause_button_;
  QPushButton* stop_button_;
  QPushButton* clear_button_;
  QPushButton* close_button_;

  PrerenderThread* thread_;
  SequencePtr source_seq_;
  SequencePtr render_seq_;
  bool running_;
  bool paused_;
  bool updating_range_;
  bool range_valid_;
  qint64 start_msecs_;
};

#endif // PRERENDERDIALOG_H
