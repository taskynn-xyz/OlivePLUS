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

#ifndef GRAPHVIEW_H
#define GRAPHVIEW_H

#include <QWidget>
#include <QVector>
#include <QColor>
#include <QPointF>
#include <QPainterPath>
#include <QPixmap>
#include <QRectF>

#include "effects/effectrow.h"
#include "effects/effectfields.h"

namespace olive {
  namespace styling {
    struct Theme;
  }
}

QColor get_curve_color(int index, int length);

namespace olive { namespace ui { class SmoothScalar; } }

class GraphView : public QWidget {
  Q_OBJECT
public:
  GraphView(QWidget* parent = nullptr);

  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;

  void set_row(EffectRow* r);

  void set_selected_keyframe_type(int type);
  void apply_easing(int easing);
  bool selected_easing_settings(int& easing, double& strength, int& count,
                                int& seed, int& step_size, double& amplitude,
                                double& decay) const;
  void set_selected_easing_parameter(int parameter, double value);
  void set_field_visibility(int field, bool b);

  void delete_selected_keys();
  void copy_selected_keys(bool cut);
  void paste_keyframes();
  void select_all();

  int total_keyframe_count() const;
  int selected_keyframe_count() const;
  bool has_selection() const;

signals:
  void x_scroll_changed(int);
  void y_scroll_changed(int);
  void zoom_changed(double, double);
  void selection_changed(bool, int);

public slots:
  void reset_view();
  void set_view_to_selection();
  void set_view_to_all();
  void zoom_by(double factor);
  void zoom_in();
  void zoom_out();

private:
  struct CachedKey {
    int field_index;
    int key_index;
    QPointF pos;
  };

  struct CachedSegment {
    int field_index;
    int add_type;
    int add_easing;
    QPainterPath path;
    QRectF bounds;
  };

  int x_scroll;
  int y_scroll;
  bool mousedown;
  bool panning;
  int start_x;
  int start_y;

  double x_zoom;
  double y_zoom;

  olive::ui::SmoothScalar* x_zoom_motion_;
  olive::ui::SmoothScalar* y_zoom_motion_;
  olive::ui::SmoothScalar* x_scroll_motion_;
  olive::ui::SmoothScalar* y_scroll_motion_;
  bool applying_smooth_motion_;

  void set_scroll_x(int s);
  void set_scroll_y(int s);
  void set_zoom(double xz, double yz);
  void zoom_at(double factor, bool zoom_x, bool zoom_y, const QPoint& anchor);
  void set_view_to_rect(double x1, double y1, double x2, double y2);

  double screen_x_time(double key_time) const;
  double screen_x_sequence(double seq_frame) const;
  double screen_y_value(double value) const;
  long get_value_x(int screen_x) const;
  double get_value_y(int screen_y) const;
  long clip_in_frame() const;
  long timeline_in_frame() const;
  double sequence_frame_rate() const;

  void selection_update();
  void nudge_selected_keys(long frame_delta, double value_delta);
  void update_hover(const QPoint& pos);
  bool is_key_selected(int field, int key) const;
  QPointF key_screen_pos(int field_index, int key_index) const;
  QPointF handle_screen_pos(int field_index, int key_index, bool post) const;

  void ensure_cache();
  void build_cache();
  quint64 compute_cache_signature() const;
  void draw_grid_lines(QPainter& p, const olive::styling::Theme& theme) const;
  void draw_axis_labels(QPainter& p, const olive::styling::Theme& theme) const;
  void draw_selection_overlay(QPainter& p, const olive::styling::Theme& theme) const;
  void draw_playhead(QPainter& p, const olive::styling::Theme& theme) const;
  void draw_empty_state(QPainter& p, const olive::styling::Theme& theme, const QString& message) const;
  void draw_readout(QPainter& p, const olive::styling::Theme& theme) const;

  QPixmap cache_pixmap_;
  quint64 cache_signature_;
  bool cache_valid_;
  QVector<CachedKey> cached_keys_;
  QVector<CachedSegment> cached_segments_;

  QVector<bool> field_visibility;

  QVector<int> selected_keys;
  QVector<int> selected_keys_fields;
  QVector<long> selected_keys_old_vals;
  QVector<double> selected_keys_old_doubles;

  double old_pre_handle_x;
  double old_pre_handle_y;
  double old_post_handle_x;
  double old_post_handle_y;

  int handle_field;
  int handle_index;

  bool moved_keys;

  int current_handle;

  EffectRow* row;

  bool rect_select;
  int rect_select_x;
  int rect_select_y;
  int rect_select_w;
  int rect_select_h;
  int rect_select_offset;

  long visible_in;

  bool click_add;
  bool click_add_proc;
  EffectField* click_add_field;
  int click_add_field_index;
  int click_add_key;
  int click_add_type;
  int click_add_easing;

  bool mouse_inside_;
  QPoint mouse_pos_;
  int hovered_key_field_;
  int hovered_key_index_;
  int hovered_handle_type_;
  int hovered_handle_field_;
  int hovered_handle_key_;

private slots:
  void show_context_menu(const QPoint& pos);
};

#endif // GRAPHVIEW_H
