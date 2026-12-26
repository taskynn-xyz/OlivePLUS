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

#include "effectpresetdialog.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

#include "effects/effect.h"

EffectPresetChooserDialog::EffectPresetChooserDialog(const EffectMeta* meta, QWidget* parent) :
  QDialog(parent),
  list_(nullptr),
  apply_button_(nullptr)
{
  setWindowTitle(tr("Preset Chooser"));
  setModal(true);
  setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
  resize(300, 280);
  setMinimumSize(240, 200);

  QVBoxLayout* layout = new QVBoxLayout(this);
  layout->setContentsMargins(10, 10, 10, 10);
  layout->setSpacing(6);

  QLabel* heading = new QLabel(tr("Presets for %1").arg(meta != nullptr ? meta->name : QString()), this);
  QFont heading_font = heading->font();
  heading_font.setBold(true);
  heading->setFont(heading_font);
  layout->addWidget(heading);

  list_ = new QListWidget(this);
  list_->setSelectionMode(QAbstractItemView::SingleSelection);
  list_->setAlternatingRowColors(true);
  layout->addWidget(list_);

  presets_ = olive::EffectPresets::List(meta);
  if (presets_.isEmpty()) {
    QListWidgetItem* empty_item = new QListWidgetItem(tr("No presets saved for this effect."), list_);
    empty_item->setFlags(Qt::NoItemFlags);
  } else {
    for (int i = 0; i < presets_.size(); i++) {
      list_->addItem(presets_.at(i).name);
    }
    list_->setCurrentRow(0);
  }

  QDialogButtonBox* buttons = new QDialogButtonBox(this);
  apply_button_ = buttons->addButton(tr("Apply"), QDialogButtonBox::AcceptRole);
  buttons->addButton(QDialogButtonBox::Cancel);
  apply_button_->setDefault(true);
  layout->addWidget(buttons);

  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(list_, &QListWidget::currentRowChanged, this, &EffectPresetChooserDialog::update_accept_state);
  connect(list_, &QListWidget::itemActivated, this, [this](QListWidgetItem*) {
    if (apply_button_->isEnabled()) accept();
  });

  update_accept_state();
}

EffectPreset EffectPresetChooserDialog::selected_preset() const {
  const int row = list_->currentRow();
  if (row >= 0 && row < presets_.size()) return presets_.at(row);
  return EffectPreset();
}

void EffectPresetChooserDialog::update_accept_state() {
  const int row = list_->currentRow();
  apply_button_->setEnabled(row >= 0 && row < presets_.size());
}

EffectPresetSaverDialog::EffectPresetSaverDialog(const EffectMeta* meta, QWidget* parent) :
  QDialog(parent),
  name_edit_(nullptr),
  save_button_(nullptr)
{
  setWindowTitle(tr("Save Preset"));
  setModal(true);
  setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
  setMinimumWidth(300);

  QVBoxLayout* layout = new QVBoxLayout(this);
  layout->setContentsMargins(10, 10, 10, 10);
  layout->setSpacing(6);

  QLabel* label = new QLabel(tr("Preset name for %1:").arg(meta != nullptr ? meta->name : QString()), this);
  layout->addWidget(label);

  name_edit_ = new QLineEdit(this);
  name_edit_->setPlaceholderText(tr("Preset name"));
  name_edit_->setText(meta != nullptr ? tr("%1 Preset").arg(meta->name) : QString());
  name_edit_->selectAll();
  layout->addWidget(name_edit_);

  QDialogButtonBox* buttons = new QDialogButtonBox(this);
  save_button_ = buttons->addButton(tr("Save"), QDialogButtonBox::AcceptRole);
  buttons->addButton(QDialogButtonBox::Cancel);
  save_button_->setDefault(true);
  layout->addWidget(buttons);

  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(name_edit_, &QLineEdit::textChanged, this, &EffectPresetSaverDialog::update_accept_state);

  update_accept_state();
  name_edit_->setFocus();
  adjustSize();
}

QString EffectPresetSaverDialog::preset_name() const {
  return name_edit_->text().trimmed();
}

void EffectPresetSaverDialog::update_accept_state() {
  save_button_->setEnabled(!name_edit_->text().trimmed().isEmpty());
}
