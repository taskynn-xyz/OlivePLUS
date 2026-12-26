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

#ifndef EFFECTPRESETDIALOG_H
#define EFFECTPRESETDIALOG_H

#include <QDialog>
#include <QVector>

#include "effects/effectpresets.h"

class EffectMeta;
class QLineEdit;
class QListWidget;
class QPushButton;

class EffectPresetChooserDialog : public QDialog {
  Q_OBJECT
public:
  explicit EffectPresetChooserDialog(const EffectMeta* meta, QWidget* parent = nullptr);
  EffectPreset selected_preset() const;

private slots:
  void update_accept_state();

private:
  QVector<EffectPreset> presets_;
  QListWidget* list_;
  QPushButton* apply_button_;
};

class EffectPresetSaverDialog : public QDialog {
  Q_OBJECT
public:
  explicit EffectPresetSaverDialog(const EffectMeta* meta, QWidget* parent = nullptr);
  QString preset_name() const;

private slots:
  void update_accept_state();

private:
  QLineEdit* name_edit_;
  QPushButton* save_button_;
};

#endif // EFFECTPRESETDIALOG_H
