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

#include "keyframeview.h"

#include <QMouseEvent>
#include <QHash>
#include <QSet>
#include <QSignalBlocker>
#include <QtMath>
#include <QWheelEvent>
#include <QMutexLocker>

#include "effects/effect.h"
#include "ui/collapsiblewidget.h"
#include "panels/panels.h"
#include "timeline/clip.h"
#include "panels/timeline.h"
#include "ui/timelineheader.h"
#include "undo/undo.h"
#include "undo/undostack.h"
#include "panels/viewer.h"
#include "ui/viewerwidget.h"
#include "timeline/sequence.h"
#include "rendering/renderfunctions.h"
#include "panels/grapheditor.h"
#include "ui/keyframedrawing.h"
#include "ui/clickablelabel.h"
#include "ui/resizablescrollbar.h"
#include "ui/rectangleselect.h"
#include "effects/keyframe.h"
#include "ui/graphview.h"
#include "ui/menu.h"
#include "ui/smoothmotion.h"
#include "ui/styling.h"

KeyframeView::KeyframeView(QWidget *parent) :
  QWidget(parent),
  visible_in(0),
  visible_out(0),
  mousedown(false),
  dragging(false),
  keys_selected(false),
  select_rect(false),
  x_scroll(0),
  y_scroll(0),
  scroll_drag(false),
  zoom_motion_(nullptr),
  zoom_anchor_x_(0),
  zoom_anchor_content_x_(0.0)
{
  zoom_motion_ = new olive::ui::SmoothScalar(this);
  connect(zoom_motion_, &olive::ui::SmoothScalar::valueChanged, this, [this](double v) {
    apply_zoom_animated(v);
  });

  setFocusPolicy(Qt::ClickFocus);
  setMouseTracking(true);

  setContextMenuPolicy(Qt::CustomContextMenu);
  connect(this, SIGNAL(customContextMenuRequested(const QPoint&)), this, SLOT(show_context_menu(const QPoint&)));
}

void KeyframeView::SetEffects(const QVector<EffectUI *> &open_effects)
{
  open_effects_ = open_effects;
}

void KeyframeView::show_context_menu(const QPoint& pos) {
  if (selected_fields.size() > 0) {
    Menu menu(this);

    QAction* linear = menu.addAction(tr("Linear"));
    linear->setData(EFFECT_KEYFRAME_LINEAR);

    // "Bezier" means a smooth curve with automatic handles (existing beziers keep theirs)
    QAction* bezier = menu.addAction(tr("Bezier"));
    bezier->setProperty("easing", int(KEYFRAME_EASING_SMOOTH));

    QAction* hold = menu.addAction(tr("Hold"));
    hold->setData(EFFECT_KEYFRAME_HOLD);

    Menu* easing_menu = new Menu(tr("Easing"));
    QAction* ease_both = easing_menu->addAction(tr("Ease In/Out"));
    ease_both->setProperty("easing", int(KEYFRAME_EASING_IN_OUT));
    QAction* sharp_both = easing_menu->addAction(tr("Sharp In/Out (fast middle)"));
    sharp_both->setProperty("easing", int(KEYFRAME_EASING_SHARP_IN_OUT));
    QAction* ease_in = easing_menu->addAction(tr("Ease In (arrive slowly)"));
    ease_in->setProperty("easing", int(KEYFRAME_EASING_IN));
    QAction* ease_out = easing_menu->addAction(tr("Ease Out (leave slowly)"));
    ease_out->setProperty("easing", int(KEYFRAME_EASING_OUT));
    QAction* elastic = easing_menu->addAction(tr("Elastic"));
    elastic->setProperty("easing", int(KEYFRAME_EASING_ELASTIC));
    QAction* bounce = easing_menu->addAction(tr("Bounce"));
    bounce->setProperty("easing", int(KEYFRAME_EASING_BOUNCE));
    QAction* random = easing_menu->addAction(tr("Random"));
    random->setProperty("easing", int(KEYFRAME_EASING_RANDOM));
    QAction* step = easing_menu->addAction(tr("Step"));
    step->setProperty("easing", int(KEYFRAME_EASING_STEP));
    menu.addMenu(easing_menu);

    menu.addSeparator();
    menu.addAction(tr("Graph Editor"));

    // Connected per action: a QMenu::triggered() connection would also fire for actions added to a
    // submenu, applying the preset twice
    QVector<QAction*> easing_actions;
    easing_actions.append(bezier);
    easing_actions.append(ease_both);
    easing_actions.append(sharp_both);
    easing_actions.append(ease_in);
    easing_actions.append(ease_out);
    easing_actions.append(elastic);
    easing_actions.append(bounce);
    easing_actions.append(random);
    easing_actions.append(step);
    for (int i=0;i<easing_actions.size();i++) {
      QAction* action = easing_actions.at(i);
      connect(action, &QAction::triggered, this, [this, action]() { menu_apply_easing(action); });
    }

    connect(&menu, SIGNAL(triggered(QAction*)), this, SLOT(menu_set_key_type(QAction*)));
    menu.exec(mapToGlobal(pos));
  }
}

void KeyframeView::menu_apply_easing(QAction* a) {
  if (!a->property("easing").isValid()) {
    return;
  }

  apply_keyframe_easing(selected_fields, selected_keyframes,
                        static_cast<KeyframeEasing>(a->property("easing").toInt()));
  update_keys();
}

void KeyframeView::menu_set_key_type(QAction* a) {
  if (a->property("easing").isValid()) {
    // handled by menu_apply_easing()
    return;
  }

  if (a->data().isNull()) {
    // load graph editor
    panel_graph_editor->show();
  } else {
    ComboAction* ca = new ComboAction();
    for (int i=0;i<selected_fields.size();i++) {
      EffectField* f = selected_fields.at(i);
      EffectKeyframe& key = f->keyframes[selected_keyframes.at(i)];
      ca->append(new SetInt(&key.type, a->data().toInt()));
      ca->append(new SetInt(&key.easing, KEYFRAME_EASING_LINEAR));
    }
    olive::UndoStack.push(ca);
    update_effect_ui();
  }
}

void KeyframeView::paintEvent(QPaintEvent*) {
  QPainter p(this);

  rowY.clear();
  rows.clear();

  if (!open_effects_.isEmpty()) {
    visible_in = LONG_MAX;
    visible_out = 0;

    for (int i=0;i<open_effects_.size();i++) {
      Clip* c = open_effects_.at(i)->GetEffect()->parent_clip;
      visible_in = qMin(visible_in, c->timeline_in());
      visible_out = qMax(visible_out, c->timeline_out());
    }

    for (int j=0;j<open_effects_.size();j++) {

      EffectUI* container = open_effects_.at(j);
      Effect* e = container->GetEffect();

      if (container->IsExpanded()) {
        for (int j=0;j<e->row_count();j++) {
          EffectRow* row = e->row(j);
          if (!container->IsRowVisible(j)) continue;

          int keyframe_y = container->GetRowY(j, this);

          // Count how many fields have a key at each time once. The old code
          // rescanned every field for every keyframe, which was O(keys squared).
          const int field_count = row->FieldCount();
          QHash<long, int> appearances;
          for (int l=0;l<field_count;l++) {
            EffectField* f = row->Field(l);
            for (int k=0;k<f->keyframes.size();k++) {
              appearances[f->keyframes.at(k).time]++;
            }
          }

          QSet<long> drawn_times;
          for (int l=0;l<field_count;l++) {
            EffectField* f = row->Field(l);
            for (int k=0;k<f->keyframes.size();k++) {
              const long key_time = f->keyframes.at(k).time;
              if (drawn_times.contains(key_time)) {
                continue;
              }
              drawn_times.insert(key_time);

              bool keyframe_selected = keyframeIsSelected(f, k);
              long keyframe_frame = adjust_row_keyframe(row, key_time, visible_in);
              int keyframe_x = getScreenPointFromFrame(panel_effect_controls->zoom, keyframe_frame) - x_scroll;

              if (appearances.value(key_time) != field_count) {
                QColor cc = get_curve_color(l, field_count);
                draw_keyframe(p, f->keyframes.at(k).type, keyframe_x, keyframe_y, keyframe_selected, cc.red(), cc.green(), cc.blue());
              } else {
                draw_keyframe(p, f->keyframes.at(k).type, keyframe_x, keyframe_y, keyframe_selected);
              }
            }
          }

          rows.append(row);
          rowY.append(keyframe_y);
        }
      }
    }

    int max_width = getScreenPointFromFrame(panel_effect_controls->zoom, visible_out - visible_in);
    if (max_width < width()) {
      p.fillRect(QRect(max_width, 0, width(), height()), QColor(0, 0, 0, 64));
    }
    panel_effect_controls->horizontalScrollBar->setMaximum(qMax(max_width - width(), 0));
    header->set_visible_in(visible_in);

    int playhead_x = getScreenPointFromFrame(panel_effect_controls->zoom, olive::ActiveSequence->playhead-visible_in) - x_scroll;
    if (dragging && panel_timeline->snapped) {
      p.setPen(olive::styling::CurrentTheme().text);
    } else {
      p.setPen(Qt::red);
    }
    p.drawLine(playhead_x, 0, playhead_x, height());
  }

  if (select_rect) {
    draw_selection_rectangle(p, QRect(rect_select_x, rect_select_y, rect_select_w, rect_select_h));
  }
  // (easing presets share the keyframe selection made above)

  /*if (mouseover && mouseover_row < rowY.size()) {
    draw_keyframe(p, getScreenPointFromFrame(panel_effect_controls->zoom, mouseover_frame - visible_in), rowY.at(mouseover_row), true);
    }*/
}

void KeyframeView::wheelEvent(QWheelEvent *e) {
  if (e->modifiers() & Qt::ControlModifier) {
    int delta = e->angleDelta().y();
    if (delta == 0) {
      delta = -e->angleDelta().x();
    }
    if (delta != 0) {
      const double exponent = double(delta) / 120.0 * olive::ui::ZoomWheelSensitivity();
      zoom_by(qPow(1.25, exponent), e->pos().x());
    }
    e->accept();
    return;
  }
  emit wheel_event_signal(e);
}

void KeyframeView::zoom_by(double factor, int anchor_x) {
  if (panel_effect_controls == nullptr || zoom_motion_ == nullptr
      || !qIsFinite(factor) || factor <= 0.0) {
    return;
  }

  const double displayed_zoom = panel_effect_controls->zoom;
  const double base_zoom = zoom_motion_->active() ? zoom_motion_->target() : displayed_zoom;
  const double new_zoom = qBound(0.001, base_zoom * factor, 1000.0);
  if (qFuzzyCompare(base_zoom, new_zoom)) {
    return;
  }

  if (!olive::ui::ZoomAroundCursor() || anchor_x < 0) {
    anchor_x = width() / 2;
  }
  anchor_x = qBound(0, anchor_x, qMax(0, width() - 1));

  const double current_scroll = (panel_effect_controls->horizontalScrollBar != nullptr)
      ? double(panel_effect_controls->horizontalScrollBar->value()) : double(x_scroll);
  zoom_anchor_x_ = anchor_x;
  zoom_anchor_content_x_ = double(anchor_x + current_scroll) / qMax(0.001, displayed_zoom);

  if (!zoom_motion_->active()
      && !qFuzzyCompare(zoom_motion_->value() + 1.0, displayed_zoom + 1.0)) {
    QSignalBlocker blocker(zoom_motion_);
    zoom_motion_->SnapTo(displayed_zoom);
  }

  zoom_motion_->SetTarget(new_zoom, olive::ui::SmoothZoomDuration());
}

void KeyframeView::apply_zoom_animated(double new_zoom) {
  if (panel_effect_controls == nullptr) {
    return;
  }

  panel_effect_controls->zoom = new_zoom;
  if (header != nullptr) {
    header->update_zoom(new_zoom);
  }

  const int max_width = getScreenPointFromFrame(new_zoom, qMax(0L, visible_out - visible_in));
  const int max_scroll = qMax(0, max_width - width());
  const int new_scroll = qBound(0, qRound(zoom_anchor_content_x_ * new_zoom - double(zoom_anchor_x_)), max_scroll);
  if (panel_effect_controls->horizontalScrollBar != nullptr) {
    panel_effect_controls->horizontalScrollBar->setMaximum(max_scroll);
    panel_effect_controls->horizontalScrollBar->setValue(new_scroll);
  }
  update();
}

bool KeyframeView::keyframeIsSelected(EffectField *field, int keyframe) {
  for (int i=0;i<selected_fields.size();i++) {
    if (selected_fields.at(i) == field && selected_keyframes.at(i) == keyframe) {
      return true;
    }
  }
  return false;
}

void KeyframeView::update_keys() {
  //	panel_graph_editor->update_panel();
  update();
}

void KeyframeView::delete_selected_keyframes() {
  delete_keyframes(selected_fields, selected_keyframes);
}

void KeyframeView::copy_selected_keyframes(bool cut) {
  keyframe_clipboard().clear();
  if (selected_fields.isEmpty() || selected_fields.size() != selected_keyframes.size()) {
    return;
  }

  long earliest_frame = LONG_MAX;
  for (int i = 0; i < selected_fields.size(); ++i) {
    EffectField* field = selected_fields.at(i);
    const int key_index = selected_keyframes.at(i);
    if (field == nullptr) continue;
    EffectRow* row = field->GetParentRow();
    Effect* effect = row != nullptr ? row->GetParentEffect() : nullptr;
    Clip* clip = effect != nullptr ? effect->parent_clip : nullptr;
    if (clip == nullptr) continue;
    QMutexLocker locker(&field->value_mutex_);
    if (key_index < 0 || key_index >= field->keyframes.size()) continue;
    const long timeline_time = clip->timeline_in()
        + field->keyframes.at(key_index).time - clip->clip_in();
    earliest_frame = qMin(earliest_frame, timeline_time);
  }
  if (earliest_frame == LONG_MAX) {
    return;
  }

  for (int i = 0; i < selected_fields.size(); ++i) {
    EffectField* field = selected_fields.at(i);
    const int key_index = selected_keyframes.at(i);
    if (field == nullptr) continue;
    EffectRow* row = field->GetParentRow();
    if (row == nullptr) continue;
    const int field_index = [&]() {
      for (int j = 0; j < row->FieldCount(); ++j) {
        if (row->Field(j) == field) return j;
      }
      return -1;
    }();
    int effect_row_index = -1;
    Effect* effect = row->GetParentEffect();
    if (effect == nullptr || effect->parent_clip == nullptr) continue;
    for (int j = 0; j < effect->row_count(); ++j) {
      if (effect->row(j) == row) {
        effect_row_index = j;
        break;
      }
    }
    if (field_index < 0 || effect_row_index < 0) continue;
    KeyframeClipboardItem item;
    item.effect_meta = effect->meta;
    item.row_index = effect_row_index;
    item.field_index = field_index;
    {
      QMutexLocker locker(&field->value_mutex_);
      if (key_index < 0 || key_index >= field->keyframes.size()) continue;
      const long timeline_time = effect->parent_clip->timeline_in()
          + field->keyframes.at(key_index).time - effect->parent_clip->clip_in();
      item.relative_timeline_time = timeline_time - earliest_frame;
      item.sequence_frame_rate = effect->parent_clip->sequence->frame_rate;
      item.key = field->keyframes.at(key_index);
    }
    keyframe_clipboard().append(item);
  }

  if (cut && !selected_fields.isEmpty()) {
    delete_selected_keyframes();
  }
}

void KeyframeView::paste_keyframes() {
  if (keyframe_clipboard().isEmpty() || panel_effect_controls == nullptr
      || olive::ActiveSequence == nullptr) {
    return;
  }

  ComboAction* ca = new ComboAction();
  const long paste_timeline_frame = olive::ActiveSequence->playhead;
  QHash<EffectField*, int> pending_insertions;
  bool added = false;

  for (int i = 0; i < keyframe_clipboard().size(); ++i) {
    const KeyframeClipboardItem& item = keyframe_clipboard().at(i);
    for (int j = 0; j < rows.size(); ++j) {
      EffectRow* row = rows.at(j);
      Effect* effect = row != nullptr ? row->GetParentEffect() : nullptr;
      if (effect == nullptr || item.row_index < 0
          || effect->meta != item.effect_meta
          || item.row_index >= effect->row_count()
          || effect->row(item.row_index) != row
          || item.field_index < 0 || item.field_index >= row->FieldCount()) {
        continue;
      }
      EffectField* field = row->Field(item.field_index);
      Clip* clip = effect->parent_clip;
      if (field == nullptr || clip == nullptr || !field->IsEnabled()) {
        continue;
      }
      if (!row->IsKeyframing()) {
        ca->append(new SetIsKeyframing(row, true));
      }
      const double frame_scale = clip->sequence->frame_rate / item.sequence_frame_rate;
      const long relative_time = qRound64(item.relative_timeline_time * frame_scale);
      const long target_time = clip->clip_in()
          + paste_timeline_frame + relative_time - clip->timeline_in();
      int existing = -1;
      int field_size = 0;
      {
        QMutexLocker locker(&field->value_mutex_);
        field_size = field->keyframes.size();
        for (int k = 0; k < field_size; ++k) {
          if (field->keyframes.at(k).time == target_time) {
            existing = k;
            break;
          }
        }
      }
      EffectKeyframe key = item.key;
      key.time = target_time;
      key.pre_handle_x *= frame_scale;
      key.post_handle_x *= frame_scale;
      if (existing >= 0) {
        ca->append(new SetEffectKeyframe(field, existing, key));
      } else {
        const int insert_index = field_size + pending_insertions.value(field, 0);
        pending_insertions[field] = pending_insertions.value(field, 0) + 1;
        ca->append(new KeyframeInsert(field, insert_index, key));
      }
      added = true;
    }
  }

  if (added && ca->hasActions()) {
    olive::UndoStack.push(ca);
    update_effect_ui();
    update_keys();
  } else {
    delete ca;
  }
}

void KeyframeView::set_x_scroll(int s) {
  x_scroll = s;
  update_keys();
}

void KeyframeView::set_y_scroll(int s) {
  y_scroll = s;
  update_keys();
}

void KeyframeView::resize_move(double d) {
  panel_effect_controls->zoom *= d;
  if (header != nullptr) {
    header->update_zoom(panel_effect_controls->zoom);
  }
  if (zoom_motion_ != nullptr) {
    QSignalBlocker blocker(zoom_motion_);
    zoom_motion_->SnapTo(panel_effect_controls->zoom);
  }
  update();
}

void KeyframeView::mousePressEvent(QMouseEvent *event) {
  rect_select_x = event->x();
  rect_select_y = event->y();
  rect_select_w = 0;
  rect_select_h = 0;

  if (panel_timeline->tool == TIMELINE_TOOL_HAND || event->buttons() & Qt::MiddleButton) {
    scroll_drag = true;
    return;
  }

  old_key_vals.clear();

  int mouse_x = event->x() + x_scroll;
  int mouse_y = event->y();
  int row_index = -1;
  int field_index = -1;
  int keyframe_index = -1;
  long frame_diff = 0;
  long frame_min = getFrameFromScreenPoint(panel_effect_controls->zoom, mouse_x-KEYFRAME_SIZE);
  drag_frame_start = getFrameFromScreenPoint(panel_effect_controls->zoom, mouse_x);
  long frame_max = getFrameFromScreenPoint(panel_effect_controls->zoom, mouse_x+KEYFRAME_SIZE);
  for (int i=0;i<rowY.size();i++) {
    if (mouse_y > rowY.at(i)-KEYFRAME_SIZE-KEYFRAME_SIZE && mouse_y < rowY.at(i)+KEYFRAME_SIZE+KEYFRAME_SIZE) {
      EffectRow* row = rows.at(i);

      row->FocusRow();

      for (int k=0;k<row->FieldCount();k++) {
        EffectField* f = row->Field(k);
        for (int j=0;j<f->keyframes.size();j++) {
          long eval_keyframe_time = f->keyframes.at(j).time-row->GetParentEffect()->parent_clip->clip_in()+(row->GetParentEffect()->parent_clip->timeline_in()-visible_in);
          if (eval_keyframe_time >= frame_min && eval_keyframe_time <= frame_max) {
            long eval_frame_diff = qAbs(eval_keyframe_time - drag_frame_start);
            if (keyframe_index == -1 || eval_frame_diff < frame_diff) {
              row_index = i;
              field_index = k;
              keyframe_index = j;
              frame_diff = eval_frame_diff;
            }
          }
        }
      }
      break;
    }
  }
  bool already_selected = false;
  keys_selected = false;
  if (keyframe_index > -1) {
    already_selected = keyframeIsSelected(rows.at(row_index)->Field(field_index), keyframe_index);
  } else {
    select_rect = true;
  }
  if (!already_selected) {
    if (!(event->modifiers() & Qt::ShiftModifier)) {
      selected_fields.clear();
      selected_keyframes.clear();
    }
    if (keyframe_index > -1) {
      selected_fields.append(rows.at(row_index)->Field(field_index));
      selected_keyframes.append(keyframe_index);

      // find other field with keyframes at the same time
      long comp_time = rows.at(row_index)->Field(field_index)->keyframes.at(keyframe_index).time;
      for (int i=0;i<rows.at(row_index)->FieldCount();i++) {
        if (i != field_index) {
          EffectField* f = rows.at(row_index)->Field(i);
          for (int j=0;j<f->keyframes.size();j++) {
            if (f->keyframes.at(j).time == comp_time) {
              selected_fields.append(f);
              selected_keyframes.append(j);
            }
          }
        }
      }
    }
  }

  if (selected_fields.size() > 0) {
    for (int i=0;i<selected_fields.size();i++) {
      old_key_vals.append(selected_fields.at(i)->keyframes.at(selected_keyframes.at(i)).time);
    }
    keys_selected = true;
  }

  rect_select_offset = selected_fields.size();

  update_keys();

  if (event->button() == Qt::LeftButton) {
    mousedown = true;
  }
  setFocus(Qt::MouseFocusReason);
}

void KeyframeView::mouseMoveEvent(QMouseEvent* event) {
  if (panel_timeline->tool == TIMELINE_TOOL_HAND) {
    setCursor(Qt::OpenHandCursor);
  } else {
    unsetCursor();
  }
  if (scroll_drag) {
    panel_effect_controls->horizontalScrollBar->setValue(panel_effect_controls->horizontalScrollBar->value() + rect_select_x - event->pos().x());
    panel_effect_controls->verticalScrollBar->setValue(panel_effect_controls->verticalScrollBar->value() + rect_select_y - event->pos().y());
    rect_select_x = event->pos().x();
    rect_select_y = event->pos().y();
  } else if (mousedown) {
    int mouse_x = event->x() + x_scroll;

    long current_frame = getFrameFromScreenPoint(panel_effect_controls->zoom, mouse_x);
    panel_effect_controls->scroll_to_frame(current_frame + visible_in);

    if (select_rect) {
      // do a rect select
      selected_fields.resize(rect_select_offset);
      selected_keyframes.resize(rect_select_offset);

      rect_select_w = event->x() - rect_select_x;
      rect_select_h = event->y() - rect_select_y;

      int min_row = qMin(rect_select_y, event->y())-KEYFRAME_SIZE;
      int max_row = qMax(rect_select_y, event->y())+KEYFRAME_SIZE;

      long frame_start = getFrameFromScreenPoint(panel_effect_controls->zoom, rect_select_x+x_scroll);
      long min_frame = qMin(frame_start, current_frame)-KEYFRAME_SIZE;
      long max_frame = qMax(frame_start, current_frame)+KEYFRAME_SIZE;

      for (int i=0;i<rowY.size();i++) {
        if (rowY.at(i) >= min_row && rowY.at(i) <= max_row) {
          EffectRow* row = rows.at(i);
          for (int k=0;k<row->FieldCount();k++) {
            EffectField* field = row->Field(k);
            for (int j=0;j<field->keyframes.size();j++) {
              long keyframe_frame = adjust_row_keyframe(row, field->keyframes.at(j).time, visible_in);
              if (!keyframeIsSelected(field, j) && keyframe_frame >= min_frame && keyframe_frame <= max_frame) {
                selected_fields.append(field);
                selected_keyframes.append(j);
              }
            }
          }
        }
      }

      update_keys();
    } else if (keys_selected) {
      // move keyframes
      long frame_diff = current_frame - drag_frame_start;

      // snapping to playhead
      panel_timeline->snapped = false;
      if (panel_timeline->snapping) {
        for (int i=0;i<selected_keyframes.size();i++) {
          EffectField* field = selected_fields.at(i);
          Clip* c = field->GetParentRow()->GetParentEffect()->parent_clip;
          long key_time = old_key_vals.at(i) + frame_diff - c->clip_in() + c->timeline_in();
          long key_eval = key_time;
          if (panel_timeline->snap_to_point(olive::ActiveSequence->playhead, &key_eval)) {
            frame_diff += (key_eval - key_time);
            break;
          }
        }
      }

      // validate frame_diff (make sure no keyframes overlap each other)
      for (int i=0;i<selected_fields.size();i++) {
        EffectField* field = selected_fields.at(i);
        long eval_key = old_key_vals.at(i);
        for (int j=0;j<field->keyframes.size();j++) {
          while (!keyframeIsSelected(field, j) && field->keyframes.at(j).time == eval_key + frame_diff) {
            if (last_frame_diff > frame_diff) {
              frame_diff++;
              panel_timeline->snapped = false;
            } else {
              frame_diff--;
              panel_timeline->snapped = false;
            }
          }
        }
      }

      // apply frame_diffs
      for (int i=0;i<selected_keyframes.size();i++) {
        EffectField* field = selected_fields.at(i);
        field->keyframes[selected_keyframes.at(i)].time = old_key_vals.at(i) + frame_diff;
      }

      last_frame_diff = frame_diff;

      dragging = true;

      update_effect_ui();
    }
  }
}

void KeyframeView::mouseReleaseEvent(QMouseEvent*) {
  if (dragging) {
    ComboAction* ca = new ComboAction();
    for (int i=0;i<selected_fields.size();i++) {
      ca->append(new SetLong(
                   &selected_fields.at(i)->keyframes[selected_keyframes.at(i)].time,
                 old_key_vals.at(i),
                 selected_fields.at(i)->keyframes.at(selected_keyframes.at(i)).time
                 ));
    }
    olive::UndoStack.push(ca);
  }

  select_rect = false;
  dragging = false;
  mousedown = false;
  scroll_drag = false;
  panel_timeline->snapped = false;
  update_effect_ui();
}
