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

#include "labelslider.h"

#include <QMouseEvent>
#include <QInputDialog>
#include <QApplication>
#include <QMenu>

#include "undo/undo.h"
#include "panels/viewer.h"
#include "global/config.h"
#include "global/math.h"
#include "global/debug.h"
#include "ui/styling.h"
#include "ui/menu.h"

LabelSlider::LabelSlider(QWidget* parent) : QLabel(parent) {
  // set a default frame rate - fallback, shouldn't ever really be used
  frame_rate = 30;

  decimal_places = 1;
  drag_start = false;
  drag_proc = false;
  min_enabled = false;
  max_enabled = false;
  SetColor();
  SetDefaultCursor();
  internal_value = -1;
  set = false;
  display_type = Normal;

  SetDefault(0);

  setContextMenuPolicy(Qt::CustomContextMenu);
  connect(this, SIGNAL(customContextMenuRequested(const QPoint&)), this, SLOT(ShowContextMenu(const QPoint&)));
}

void LabelSlider::SetFrameRate(double d) {
  frame_rate = d;
}

void LabelSlider::SetDecimalPlaces(int places)
{
  decimal_places = qBound(0, places, 10);
  if (set || !text().isEmpty()) {
    setText(ValueToString());
  }
}

void LabelSlider::SetDisplayType(const DisplayType& type) {
  display_type = type;
  setText(ValueToString());
}

void LabelSlider::SetValue(double v) {
  set = true;

  double new_value = v;
  if (min_enabled && new_value < min_value) {
    new_value = min_value;
  }
  if (max_enabled && new_value > max_value) {
    new_value = max_value;
  }

  bool same = false;
  if (qIsNaN(new_value) || qIsNaN(internal_value)) {
    same = qIsNaN(new_value) && qIsNaN(internal_value);
  } else if (qIsInf(new_value) || qIsInf(internal_value)) {
    same = (new_value == internal_value);
  } else {
    same = qAbs(new_value - internal_value) <= 1e-12 * qMax(1.0, qMax(qAbs(new_value), qAbs(internal_value)));
  }

  if (!same) {
    internal_value = new_value;
    setText(ValueToString());
  }
}

bool LabelSlider::IsDragging() {
  return drag_proc;
}

QString LabelSlider::ValueToString() {
  double v = internal_value;
  if (qIsNaN(v)) {
    return "---";
  } else {
    switch (display_type) {
    case FrameNumber:
      return frame_to_timecode(long(v), olive::CurrentConfig.timecode_view, frame_rate);
    case Percent:
      return QString::number((v*100), 'f', decimal_places).append("%");
    case Decibel:
    {
      QString db_str;

      // -96 dB is considered -infinity
      if (amplitude_to_db(v) <= -96) {
        // hex sequence for -infinity
        db_str = "-\xE2\x88\x9E";
      } else {
        db_str = QString::number(amplitude_to_db(v), 'f', decimal_places);
      }

      // add "dB" suffix
      db_str.append(" dB");

      return db_str;
    }
    default:
    {
      QString s = QString::number(v, 'f', decimal_places);
      // Avoid showing "-0" or "-0.00" for tiny negative values that round to zero.
      if (s.startsWith(QLatin1Char('-'))) {
        bool only_zero = true;
        for (int i = 1; i < s.size(); i++) {
          const QChar c = s.at(i);
          if (c != QLatin1Char('0') && c != QLatin1Char('.')) {
            only_zero = false;
            break;
          }
        }
        if (only_zero) {
          s.remove(0, 1);
        }
      }
      return s;
    }
    }
  }
}

void LabelSlider::SetColor(QString c) {
  const olive::styling::Theme theme = olive::styling::CurrentTheme();
  if (c.isEmpty()) {
    c = theme.accent.name();
  }
  setStyleSheet("QLabel{color:" + c + ";text-decoration:underline;}QLabel:disabled{color:" + theme.disabled_text.name() + ";}");
}

double LabelSlider::value() {
  return internal_value;
}

void LabelSlider::SetDefault(double v) {
  default_value = v;
  if (!set) {
    internal_value = v;
    if (min_enabled && internal_value < min_value) {
      internal_value = min_value;
    }
    if (max_enabled && internal_value > max_value) {
      internal_value = max_value;
    }
    setText(ValueToString());
  }
}

void LabelSlider::SetMinimum(double v) {
  min_value = v;
  min_enabled = true;
  if (set && !qIsNaN(internal_value) && internal_value < min_value) {
    internal_value = min_value;
    setText(ValueToString());
  }
}

void LabelSlider::SetMaximum(double v) {
  max_value = v;
  max_enabled = true;
  if (set && !qIsNaN(internal_value) && internal_value > max_value) {
    internal_value = max_value;
    setText(ValueToString());
  }
}

void LabelSlider::mousePressEvent(QMouseEvent *ev) {
  // if primary button is clicked
  if (ev->button() == Qt::LeftButton && !drag_start) {

    // store initial value to be compared while dragging
    drag_start_value = internal_value;

    // alt + click sets labelslider to default value
    if (ev->modifiers() & Qt::AltModifier) {

      // reset to default
      ResetToDefault();

    } else {

      // if value isn't valid, we set to a "default" of 0
      if (qIsNaN(internal_value)) internal_value = 0;

      // hide the cursor and store information about it for dragging
      SetActiveCursor();

      drag_start = true;
      drag_start_x = cursor().pos().x();
      drag_start_y = cursor().pos().y();
    }

    emit clicked();

  } else {

    // handler if the user clicks with a non-primary button
    // prevents mouse from getting stuck in "dragging" mode
    mouseReleaseEvent(ev);

  }
}

void LabelSlider::mouseMoveEvent(QMouseEvent* event) {
  if (drag_start) {
    // if we're dragging

    // we don't actually start fully dragging until the cursor has moved
    // while the mouse is down, this helps prevent accidental drags
    drag_proc = true;

    // get amount cursor moved by
    double diff = (cursor().pos().x()-drag_start_x) + (drag_start_y-cursor().pos().y());

    // ctrl + drag drags in smaller increments
    if (event->modifiers() & Qt::ControlModifier) diff *= 0.01;

    if (display_type == Percent) {
      // we'll also need to drag in smaller increments for a percent value

      diff *= 0.01;
    }

    // determine what the new value will be
    double new_value;

    if (display_type == Decibel) {
      // we move in terms of dB for decibel display

      double db = amplitude_to_db(internal_value);
      if (!qIsFinite(db)) {
        db = -96.0;
      }
      db = qBound(-300.0, db + diff, 300.0);
      new_value = db_to_amplitude(db);

    } else {
      // for most display types, just add the mouse difference

      new_value = internal_value + diff;
    }

    if (!qIsFinite(new_value)) {
      new_value = internal_value;
    }

    // set internal value
    SetValue(new_value);
    emit valueChanged(internal_value);

    // keep the cursor in the same location while dragging
    cursor().setPos(drag_start_x, drag_start_y);
  }
}

void LabelSlider::mouseReleaseEvent(QMouseEvent*) {
  if (drag_start) {

    // unhide cursor
    SetDefaultCursor();

    drag_start = false;

    if (drag_proc) {
      // if we just finished fully dragging

      drag_proc = false;

      emit valueChanged(internal_value);

    } else {

      ShowDialog();

    }
  }
}

void LabelSlider::SetDefaultCursor() {
  setCursor(Qt::SizeHorCursor);
}

void LabelSlider::SetActiveCursor() {
  setCursor(Qt::BlankCursor);
}

void LabelSlider::ShowContextMenu(const QPoint &pos)
{
  Menu menu(this);

  menu.addAction(tr("&Edit"), this, SLOT(ShowDialog()));

  menu.addSeparator();

  menu.addAction(tr("&Reset to Default"), this, SLOT(ResetToDefault()));

  menu.exec(mapToGlobal(pos));
}

void LabelSlider::ResetToDefault()
{
  // if the value is not already default, and there is a default to set
  if (!qFuzzyCompare(internal_value, default_value)
      && !qIsNaN(default_value)) {

    // set back to default
    SetValue(default_value);
    emit valueChanged(internal_value);

  }
}

void LabelSlider::ShowDialog()
{
  // if the user didn't actually drag, and just clicked in one place,
  // we instead present a dialog prompt for the user to enter a
  // specific value

  double d = internal_value;
  if (qIsNaN(d)) {
    d = qIsNaN(default_value) ? 0.0 : default_value;
  }

  if (display_type == FrameNumber) {

    // ask the user to enter a timecode
    QString s = QInputDialog::getText(
          this,
          tr("Set Value"),
          tr("New value:"),
          QLineEdit::Normal,
          ValueToString()
          );
    if (s.isEmpty()) return;

    // parse string timecode to a frame number
    d = timecode_to_frame(s, olive::CurrentConfig.timecode_view, frame_rate);

  } else {

    // ask the user to enter a normal number value
    bool ok = false;

    double shown_value = d;
    double shown_minimum_value = min_enabled ? min_value : double(INT_MIN);
    double shown_maximum_value = max_enabled ? max_value : double(INT_MAX);

    if (display_type == Percent) {
      shown_value *= 100.0;
      shown_minimum_value = min_enabled ? min_value * 100.0 : double(INT_MIN);
      shown_maximum_value = max_enabled ? max_value * 100.0 : double(INT_MAX);
    } else if (display_type == Decibel) {
      shown_value = amplitude_to_db(d);
      if (!qIsFinite(shown_value) || shown_value < -96.0) {
        shown_value = -96.0;
      }
      shown_minimum_value = (min_enabled && min_value > 0.0)
          ? amplitude_to_db(min_value) : -96.0;
      shown_maximum_value = (max_enabled && max_value > 0.0)
          ? amplitude_to_db(max_value) : double(INT_MAX);
    }

    if (!qIsFinite(shown_minimum_value)) {
      shown_minimum_value = double(INT_MIN);
    }
    if (!qIsFinite(shown_maximum_value)) {
      shown_maximum_value = double(INT_MAX);
    }
    if (shown_minimum_value > shown_maximum_value) {
      qSwap(shown_minimum_value, shown_maximum_value);
    }
    shown_value = qBound(shown_minimum_value, shown_value, shown_maximum_value);

    // percentages are stored 0.0 - 1.0 but displayed as 0% - 100%
    d = QInputDialog::getDouble(
          this,
          tr("Set Value"),
          tr("New value:"),
          shown_value,
          shown_minimum_value,
          shown_maximum_value,
          qBound(0, decimal_places, 10),
          &ok
          );
    if (!ok) return;

    // convert shown value back to internal value
    if (display_type == Percent) {
      d *= 0.01;
    } else if (display_type == Decibel) {
      if (!qIsFinite(d)) return;
      d = db_to_amplitude(d);
    }
    if (!qIsFinite(d)) return;
  }

  // if the value actually changed, trigger a change event
  bool same = false;
  if (qIsNaN(d) || qIsNaN(internal_value)) {
    same = qIsNaN(d) && qIsNaN(internal_value);
  } else if (qIsInf(d) || qIsInf(internal_value)) {
    same = (d == internal_value);
  } else {
    same = qAbs(d - internal_value) <= 1e-12 * qMax(1.0, qMax(qAbs(d), qAbs(internal_value)));
  }
  if (!same) {
    SetValue(d);
    emit valueChanged(internal_value);
  }
}
