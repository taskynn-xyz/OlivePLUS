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

#include "preferencesdialog.h"

#include <QMenuBar>
#include <QAction>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QListWidget>
#include <QStackedWidget>
#include <QScrollArea>
#include <QFrame>
#include <QPainter>
#include <QPainterPath>
#include <QLineEdit>
#include <QLabel>
#include <QComboBox>
#include <QGroupBox>
#include <QCheckBox>
#include <QRadioButton>
#include <QDialogButtonBox>
#include <QTreeWidget>
#include <QVector>
#include <QPushButton>
#include <QTreeWidgetItem>
#include <QList>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QMessageBox>
#include <QAudioDeviceInfo>
#include <QApplication>
#include <QProcess>
#include <QDebug>

#include "global/global.h"
#include "global/config.h"
#include "global/gpu.h"
#include "global/path.h"
#include "rendering/audio.h"
#include "panels/panels.h"
#include "ui/columnedgridlayout.h"
#include "ui/mainwindow.h"
#include "dialogs/newsequencedialog.h"

namespace {

bool is_native_theme(olive::styling::Style style) {
  return style == olive::styling::kNativeDarkIcons || style == olive::styling::kNativeLightIcons;
}

void refresh_theme_panels() {
  if (panel_timeline != nullptr) panel_timeline->repaint_timeline();
  if (panel_effect_controls != nullptr) panel_effect_controls->update_keyframes();
  if (panel_graph_editor != nullptr) panel_graph_editor->update_panel();
  if (panel_sequence_viewer != nullptr) panel_sequence_viewer->update();
  if (panel_footage_viewer != nullptr) panel_footage_viewer->update();
  if (olive::MainWindow != nullptr) olive::MainWindow->update();
}

} // namespace

class ThemePreviewWidget : public QWidget {
public:
  explicit ThemePreviewWidget(QWidget* parent = nullptr) :
    QWidget(parent),
    theme_(olive::styling::GetTheme(olive::styling::kOliveDefaultDark)) {
    setMinimumHeight(112);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  }

  void SetTheme(const olive::styling::Theme& theme) {
    theme_ = theme;
    update();
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const QRectF outer = rect().adjusted(1, 1, -1, -1);
    QPainterPath outer_path;
    outer_path.addRoundedRect(outer, 8, 8);
    p.fillPath(outer_path, theme_.window);
    p.setPen(QPen(theme_.border, 1));
    p.drawPath(outer_path);

    const QRectF panel = outer.adjusted(12, 12, -12, -36);
    p.setPen(QPen(theme_.border, 1));
    p.setBrush(theme_.surface);
    p.drawRoundedRect(panel, 6, 6);

    p.setPen(Qt::NoPen);
    p.setBrush(theme_.text);
    p.drawRoundedRect(QRectF(panel.left() + 12, panel.top() + 13, panel.width() * 0.34, 6), 3, 3);
    p.setBrush(theme_.disabled_text);
    p.drawRoundedRect(QRectF(panel.left() + 12, panel.top() + 26, panel.width() * 0.52, 4), 2, 2);

    p.setPen(QPen(theme_.border, 1));
    p.setBrush(theme_.field);
    p.drawRoundedRect(QRectF(panel.left() + 12, panel.top() + 40, panel.width() * 0.40, 18), 4, 4);

    p.setPen(Qt::NoPen);
    p.setBrush(theme_.accent_solid);
    p.drawRoundedRect(QRectF(panel.right() - 92, panel.top() + 40, 80, 18), 4, 4);
    p.setBrush(theme_.accent_text);
    p.drawRoundedRect(QRectF(panel.right() - 80, panel.top() + 46, 56, 6), 3, 3);

    QFont title_font = p.font();
    title_font.setBold(true);
    p.setFont(title_font);
    p.setPen(theme_.text);
    p.drawText(panel.adjusted(12, 8, -12, 0), Qt::AlignTop | Qt::AlignRight, theme_.name);

    const QColor swatches[] = {
      theme_.window, theme_.surface, theme_.field, theme_.border,
      theme_.text, theme_.accent, theme_.selection
    };
    const int count = int(sizeof(swatches) / sizeof(swatches[0]));
    const qreal gap = 6;
    const qreal width = (outer.width() - 24 - gap * (count - 1)) / count;
    p.setPen(Qt::NoPen);
    for (int i=0;i<count;i++) {
      p.setBrush(swatches[i]);
      p.drawRoundedRect(QRectF(outer.left() + 12 + i * (width + gap), outer.bottom() - 24, width, 12), 3, 3);
    }
  }

private:
  olive::styling::Theme theme_;
};

KeySequenceEditor::KeySequenceEditor(QWidget* parent, QAction* a)
  : QKeySequenceEdit(parent), action(a) {
  setKeySequence(action->shortcut());
}

void KeySequenceEditor::set_action_shortcut() {
  action->setShortcut(keySequence());
}

void KeySequenceEditor::reset_to_default() {
  setKeySequence(action->property("default").toString());
}

QString KeySequenceEditor::action_name() {
  return action->property("id").toString();
}

QString KeySequenceEditor::export_shortcut() {
  QString ks = keySequence().toString();
  if (ks != action->property("default")) {
    return action->property("id").toString() + "\t" + ks;
  }
  return nullptr;
}

PreferencesDialog::PreferencesDialog(QWidget *parent) :
  QDialog(parent),
  theme_preview_(nullptr),
  original_style_(olive::CurrentConfig.style),
  ui_scale_spinbox(nullptr)
{
  setWindowTitle(tr("Preferences"));
  setSizeGripEnabled(true);
  resize(940, 680);
  setMinimumSize(760, 540);

  setup_ui();

  setup_kbd_shortcuts(olive::MainWindow->menuBar());

  // set up default sequence
  default_sequence.name = tr("Default Sequence");
  default_sequence.width = olive::CurrentConfig.default_sequence_width;
  default_sequence.height = olive::CurrentConfig.default_sequence_height;
  default_sequence.frame_rate = olive::CurrentConfig.default_sequence_framerate;
  default_sequence.audio_frequency = olive::CurrentConfig.default_sequence_audio_frequency;
  default_sequence.audio_layout = olive::CurrentConfig.default_sequence_audio_channel_layout;
}

void PreferencesDialog::setup_kbd_shortcut_worker(QMenu* menu, QTreeWidgetItem* parent) {
  QList<QAction*> actions = menu->actions();
  for (int i=0;i<actions.size();i++) {
    QAction* a = actions.at(i);

    if (!a->isSeparator() && a->property("keyignore").isNull()) {
      QTreeWidgetItem* item = new QTreeWidgetItem(parent);
      item->setText(0, a->text().replace("&", ""));

      parent->addChild(item);

      if (a->menu() != nullptr) {
        item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
        setup_kbd_shortcut_worker(a->menu(), item);
      } else {
        key_shortcut_items.append(item);
        key_shortcut_actions.append(a);
      }
    }
  }
}

void PreferencesDialog::delete_previews(char type) {
  if (type != 't' && type != 'w' && type != 1) return;

  QDir preview_path(get_data_path() + "/previews");

  if (type == 1) {
    // indiscriminately delete everything
    preview_path.removeRecursively();
  } else {
    QStringList preview_file_list = preview_path.entryList(QDir::Files | QDir::NoDotAndDotDot);
    for (int i=0;i<preview_file_list.size();i++) {

      const QString& preview_file_str = preview_file_list.at(i);

      // use filename to determine whether this is a thumbnail or a waveform
      int identifier_char_index = qMax(0, preview_file_str.size()-2);

      // find identifier char
      while (identifier_char_index >= 0
             && preview_file_str.at(identifier_char_index) >= 48
             && preview_file_str.at(identifier_char_index) <= 57) {
        identifier_char_index--;
      }

      // thumbnails will have a 't' towards the end of the filenames, waveforms will have a 'w'
      // if they match the type of preview we're deleting, remove them
      if (preview_file_str.at(identifier_char_index) == type) {
        QFile::remove(preview_path.filePath(preview_file_str));
      }
    }
  }
}

void PreferencesDialog::AddBoolPair(QCheckBox *ui, bool *value, bool restart_required)
{
  bool_ui.append(ui);
  bool_value.append(value);
  bool_restart_required.append(restart_required);

  ui->setChecked(*value);
}

void PreferencesDialog::setup_kbd_shortcuts(QMenuBar* menubar) {
  QList<QAction*> menus = menubar->actions();

  for (int i=0;i<menus.size();i++) {
    QMenu* menu = menus.at(i)->menu();

    QTreeWidgetItem* item = new QTreeWidgetItem(keyboard_tree);
    item->setText(0, menu->title().replace("&", ""));

    keyboard_tree->addTopLevelItem(item);

    setup_kbd_shortcut_worker(menu, item);
  }

  for (int i=0;i<key_shortcut_items.size();i++) {
    if (!key_shortcut_actions.at(i)->property("id").isNull()) {
      KeySequenceEditor* editor = new KeySequenceEditor(keyboard_tree, key_shortcut_actions.at(i));
      keyboard_tree->setItemWidget(key_shortcut_items.at(i), 1, editor);
      key_shortcut_fields.append(editor);
    }
  }
}

void PreferencesDialog::accept() {
  bool restart_after_saving = false;
  bool reinit_audio = false;
  bool reload_language = false;
  bool reload_effects = false;

  // Validate whether the specified CSS file exists
  if (!custom_css_fn->text().isEmpty() && !QFileInfo::exists(custom_css_fn->text())) {
    QMessageBox::critical(
          this,
          tr("Invalid CSS File"),
          tr("CSS file '%1' does not exist.").arg(custom_css_fn->text())
          );
    return;
  }

  // Validate whether the effects panel should refresh itself
  if (olive::CurrentConfig.effect_textbox_lines != effect_textbox_lines_field->value()) {
    reload_effects = true;
  }

  bool bool_requires_restart = false;
  for (int i=0;i<bool_restart_required.size();i++) {
    if (bool_restart_required.at(i)
        && bool_ui.at(i)->isChecked() != *bool_value.at(i)) {
      bool_requires_restart = true;
      break;
    }
  }

  const olive::styling::Style selected_style =
      static_cast<olive::styling::Style>(ui_style->currentData().toInt());
  const bool style_needs_restart = (selected_style != original_style_)
      && (is_native_theme(selected_style) || is_native_theme(original_style_));

  // Check if any settings will require a restart of Olive
  if (bool_requires_restart
      || olive::CurrentConfig.gpu_acceleration != gpu_acceleration_combobox->currentIndex()
      || (gpu_device_combobox != nullptr
          && olive::CurrentConfig.gpu_device != gpu_device_combobox->currentData().toString())
      || olive::CurrentConfig.thumbnail_resolution != thumbnail_res_spinbox->value()
      || olive::CurrentConfig.waveform_resolution != waveform_res_spinbox->value()
      || olive::CurrentConfig.css_path != custom_css_fn->text()
      || (ui_scale_spinbox != nullptr
          && olive::CurrentConfig.ui_scale_percent != ui_scale_spinbox->value())
      || style_needs_restart) {

    // any changes to these settings will require a restart - ask the user if we should do one now or later

    int ret = QMessageBox::question(this,
                                    "Restart Required",
                                    "Some of the changed settings will require a restart of Olive. Would you like "
                                    "to restart now?",
                                    QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);

    if (ret == QMessageBox::Cancel) {
      // Return to Preferences dialog without saving any settings
      return;
    } else if (ret == QMessageBox::Yes) {

      // Check if we can close the current project. If not, we'll treat it as if the user clicked "Cancel".
      if (olive::Global->can_close_project()) {
        restart_after_saving = true;
      } else {
        return;
      }
    }
    // Selecting "No" will save the settings and not restart. They will become active next time Olive opens.

  }

  // Audio settings may require the audio device to be re-initiated.
  if (olive::CurrentConfig.preferred_audio_output != audio_output_devices->currentData().toString()
      || olive::CurrentConfig.preferred_audio_input != audio_input_devices->currentData().toString()
      || olive::CurrentConfig.audio_rate != audio_sample_rate->currentData().toInt()) {
    reinit_audio = true;
  }

  // see if the language file should be reloaded (not necessary if the app is restarting anyway)
  if (!restart_after_saving
      && olive::CurrentConfig.language_file != language_combobox->currentData().toString()) {
    reload_language = true;
  }

  // save settings from UI to backend
  olive::CurrentConfig.css_path = custom_css_fn->text();
  if (ui_scale_spinbox != nullptr) {
    olive::CurrentConfig.ui_scale_percent = ui_scale_spinbox->value();
  }
  olive::CurrentConfig.recording_mode = recordingComboBox->currentIndex() + 1;
  olive::CurrentConfig.img_seq_formats = imgSeqFormatEdit->text();
  olive::CurrentConfig.upcoming_queue_size = upcoming_queue_spinbox->value();
  olive::CurrentConfig.upcoming_queue_type = upcoming_queue_type->currentIndex();
  olive::CurrentConfig.previous_queue_size = previous_queue_spinbox->value();
  olive::CurrentConfig.previous_queue_type = previous_queue_type->currentIndex();
  olive::CurrentConfig.playback_cache_ram_mb = playback_cache_ram_spinbox->value();
  olive::CurrentConfig.playback_cache_disk_mb = playback_cache_disk_spinbox->value();

  olive::CurrentConfig.preferred_audio_output = audio_output_devices->currentData().toString();
  olive::CurrentConfig.preferred_audio_input = audio_input_devices->currentData().toString();
  olive::CurrentConfig.audio_rate = audio_sample_rate->currentData().toInt();

  olive::CurrentConfig.effect_textbox_lines = effect_textbox_lines_field->value();
  olive::CurrentConfig.ui_animation_speed = ui_animation_speed_spinbox->value();
  olive::CurrentConfig.ui_motion_blur = ui_motion_blur_spinbox->value();
  olive::CurrentConfig.smooth_scroll_ms = smooth_scroll_ms_spinbox->value();
  olive::CurrentConfig.scroll_wheel_sensitivity = scroll_wheel_sensitivity_spinbox->value();
  olive::CurrentConfig.smooth_zoom_ms = smooth_zoom_ms_spinbox->value();
  olive::CurrentConfig.zoom_wheel_sensitivity = zoom_wheel_sensitivity_spinbox->value();
  olive::CurrentConfig.gpu_acceleration = gpu_acceleration_combobox->currentIndex();
  olive::CurrentConfig.render_threads = render_threads_spinbox->value();
  if (gpu_device_combobox != nullptr) {
    olive::CurrentConfig.gpu_device = gpu_device_combobox->currentData().toString();
  }
  olive::CurrentConfig.language_file = language_combobox->currentData().toString();

  olive::CurrentConfig.default_sequence_width = default_sequence.width;
  olive::CurrentConfig.default_sequence_height = default_sequence.height;
  olive::CurrentConfig.default_sequence_framerate = default_sequence.frame_rate;
  olive::CurrentConfig.default_sequence_audio_frequency = default_sequence.audio_frequency;
  olive::CurrentConfig.default_sequence_audio_channel_layout = default_sequence.audio_layout;

  for (int i=0;i<bool_ui.size();i++) {
    *bool_value[i] = bool_ui.at(i)->isChecked();
  }

  olive::CurrentConfig.style = selected_style;

  // Built-in colorways apply immediately; only native UI changes need a restart.
  if (!restart_after_saving && !style_needs_restart && !is_native_theme(selected_style)
      && olive::MainWindow != nullptr) {
    olive::MainWindow->Restyle();
    refresh_theme_panels();
  }

  // Check if the thumbnail or waveform icon
  if (olive::CurrentConfig.thumbnail_resolution != thumbnail_res_spinbox->value()
      || olive::CurrentConfig.waveform_resolution != waveform_res_spinbox->value()) {
    // we're changing the size of thumbnails and waveforms, so let's delete them and regenerate them next start

    // delete nothing
    char delete_match = 0;

    if (olive::CurrentConfig.thumbnail_resolution != thumbnail_res_spinbox->value()) {
      // delete existing thumbnails
      olive::CurrentConfig.thumbnail_resolution = thumbnail_res_spinbox->value();

      // delete only thumbnails
      delete_match = 't';
    }

    if (olive::CurrentConfig.waveform_resolution != waveform_res_spinbox->value()) {
      // delete existing waveforms
      olive::CurrentConfig.waveform_resolution = waveform_res_spinbox->value();

      // if we're already deleting thumbnails
      if (delete_match == 't') {
        // delete all
        delete_match = 1;
      } else {
        // just delete waveforms
        delete_match = 'w';
      }
    }

    delete_previews(delete_match);
  }

  // Save keyboard shortcuts
  for (int i=0;i<key_shortcut_fields.size();i++) {
    key_shortcut_fields.at(i)->set_action_shortcut();
  }

  // Audio settings may require the audio device to be re-initiated.
  if (reinit_audio) {
    init_audio();
  }

  if (reload_effects) {
    panel_effect_controls->Reload();
  }

  // reload language file if it changed
  if (reload_language) {
    olive::Global->load_translation_from_config();
  }

  QDialog::accept();

  if (restart_after_saving) {
    // since we already ran can_close_project(), bypass checking again by running set_modified(false)
    olive::Global->set_modified(false);

    olive::MainWindow->close();

    QProcess::startDetached(QApplication::applicationFilePath(), { olive::ActiveProjectFilename });
  }
}

void PreferencesDialog::theme_selection_changed() {
  if (ui_style == nullptr) return;

  const olive::styling::Style selected =
      static_cast<olive::styling::Style>(ui_style->currentData().toInt());
  if (theme_preview_ != nullptr) {
    theme_preview_->SetTheme(olive::styling::GetTheme(selected));
  }

  // Preview built-in colorways live. Native UI switching needs a restart instead.
  if (!is_native_theme(original_style_) && !is_native_theme(selected)
      && olive::MainWindow != nullptr && olive::CurrentConfig.style != selected) {
    olive::CurrentConfig.style = selected;
    olive::MainWindow->Restyle();
    refresh_theme_panels();
  }
}

void PreferencesDialog::reject() {
  if (olive::CurrentConfig.style != original_style_) {
    olive::CurrentConfig.style = original_style_;
    if (olive::MainWindow != nullptr) {
      olive::MainWindow->Restyle();
      refresh_theme_panels();
    }
  }
  QDialog::reject();
}

void PreferencesDialog::reset_default_shortcut() {
  QList<QTreeWidgetItem*> items = keyboard_tree->selectedItems();
  for (int i=0;i<items.size();i++) {
    QTreeWidgetItem* item = keyboard_tree->selectedItems().at(i);
    static_cast<KeySequenceEditor*>(keyboard_tree->itemWidget(item, 1))->reset_to_default();
  }
}

void PreferencesDialog::reset_all_shortcuts() {
  if (QMessageBox::question(
        this,
        tr("Confirm Reset All Shortcuts"),
        tr("Are you sure you wish to reset all keyboard shortcuts to their defaults?"),
        QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes) {
    for (int i=0;i<key_shortcut_fields.size();i++) {
      key_shortcut_fields.at(i)->reset_to_default();
    }
  }
}

bool PreferencesDialog::refine_shortcut_list(const QString &s, QTreeWidgetItem* parent) {
  if (parent == nullptr) {
    for (int i=0;i<keyboard_tree->topLevelItemCount();i++) {
      refine_shortcut_list(s, keyboard_tree->topLevelItem(i));
    }
  } else {
    parent->setExpanded(!s.isEmpty());

    bool all_children_are_hidden = !s.isEmpty();

    for (int i=0;i<parent->childCount();i++) {
      QTreeWidgetItem* item = parent->child(i);
      if (item->childCount() > 0) {
        all_children_are_hidden = refine_shortcut_list(s, item);
      } else {
        item->setHidden(false);
        if (s.isEmpty()) {
          all_children_are_hidden = false;
        } else {
          QString shortcut;
          if (keyboard_tree->itemWidget(item, 1) != nullptr) {
            shortcut = static_cast<QKeySequenceEdit*>(keyboard_tree->itemWidget(item, 1))->keySequence().toString();
          }
          if (item->text(0).contains(s, Qt::CaseInsensitive) || shortcut.contains(s, Qt::CaseInsensitive)) {
            all_children_are_hidden = false;
          } else {
            item->setHidden(true);
          }
        }
      }
    }

    if (parent->text(0).contains(s, Qt::CaseInsensitive)) all_children_are_hidden = false;

    parent->setHidden(all_children_are_hidden);

    return all_children_are_hidden;
  }
  return true;
}

void PreferencesDialog::load_shortcut_file() {
  QString fn = QFileDialog::getOpenFileName(this, tr("Import Keyboard Shortcuts"));
  if (!fn.isEmpty()) {
    QFile f(fn);
    if (f.exists() && f.open(QFile::ReadOnly)) {
      QByteArray ba = f.readAll();
      f.close();
      for (int i=0;i<key_shortcut_fields.size();i++) {
        int index = ba.indexOf(key_shortcut_fields.at(i)->action_name());
        if (index == 0 || (index > 0 && ba.at(index-1) == '\n')) {
          while (index < ba.size() && ba.at(index) != '\t') index++;
          QString ks;
          index++;
          while (index < ba.size() && ba.at(index) != '\n') {
            ks.append(ba.at(index));
            index++;
          }
          key_shortcut_fields.at(i)->setKeySequence(ks);
        } else {
          key_shortcut_fields.at(i)->reset_to_default();
        }
      }
    } else {
      QMessageBox::critical(
            this,
            tr("Error saving shortcuts"),
            tr("Failed to open file for reading")
            );
    }
  }
}

void PreferencesDialog::save_shortcut_file() {
  QString fn = QFileDialog::getSaveFileName(this, tr("Export Keyboard Shortcuts"));
  if (!fn.isEmpty()) {
    QFile f(fn);
    if (f.open(QFile::WriteOnly)) {
      bool start = true;
      for (int i=0;i<key_shortcut_fields.size();i++) {
        QString s = key_shortcut_fields.at(i)->export_shortcut();
        if (!s.isEmpty()) {
          if (!start) f.write("\n");
          f.write(s.toUtf8());
          start = false;
        }
      }
      f.close();
      QMessageBox::information(this, tr("Export Shortcuts"), tr("Shortcuts exported successfully"));
    } else {
      QMessageBox::critical(this, tr("Error saving shortcuts"), tr("Failed to open file for writing"));
    }
  }
}

void PreferencesDialog::browse_css_file() {
  QString fn = QFileDialog::getOpenFileName(this, tr("Browse for CSS file"));
  if (!fn.isEmpty()) {
    custom_css_fn->setText(fn);
  }
}

void PreferencesDialog::delete_all_previews() {
  if (QMessageBox::question(this,
                            tr("Delete All Previews"),
                            tr("Are you sure you want to delete all previews?"),
                            QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes) {
    delete_previews(1);
    QMessageBox::information(this,
                             tr("Previews Deleted"),
                             tr("All previews deleted successfully. You may have to re-open your current project for changes to take effect."),
                             QMessageBox::Ok);
  }
}

void PreferencesDialog::edit_default_sequence_settings()
{
  NewSequenceDialog nsd(this, nullptr, &default_sequence);
  nsd.SetNameEditable(false);
  nsd.exec();
}

void PreferencesDialog::setup_ui() {
  // Every settings page uses the same paddings: 18px around the page, 28px of blank
  // space at the end, and a fixed 10px gap between setting rows inside each group.
  const int page_margin = 18;
  const int page_bottom_margin = 28;
  const int row_spacing = 10;
  const int group_margin_h = 12;
  const int group_margin_top = 16;
  const int group_margin_bottom = 12;
  const int group_spacing = 10;

  QVBoxLayout* verticalLayout = new QVBoxLayout(this);
  verticalLayout->setContentsMargins(14, 14, 14, 14);
  verticalLayout->setSpacing(12);

  QHBoxLayout* content_layout = new QHBoxLayout();
  content_layout->setSpacing(16);

  QVBoxLayout* nav_layout = new QVBoxLayout();
  nav_layout->setSpacing(6);

  QLabel* nav_title = new QLabel(tr("Settings"), this);
  nav_title->setObjectName("settingsNavTitle");
  nav_layout->addWidget(nav_title);

  QListWidget* settings_nav = new QListWidget(this);
  settings_nav->setObjectName("settingsNav");
  settings_nav->setFixedWidth(180);
  nav_layout->addWidget(settings_nav, 1);
  content_layout->addLayout(nav_layout);

  QStackedWidget* settings_stack = new QStackedWidget(this);
  content_layout->addWidget(settings_stack, 1);

  connect(settings_nav, SIGNAL(currentRowChanged(int)), settings_stack, SLOT(setCurrentIndex(int)));

  auto add_page = [&](QWidget* page, const QString& title, bool scrollable = true) {
    if (scrollable) {
      QScrollArea* scroll = new QScrollArea(this);
      scroll->setWidgetResizable(true);
      scroll->setFrameShape(QFrame::NoFrame);
      scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
      scroll->setWidget(page);
      settings_stack->addWidget(scroll);
    } else {
      settings_stack->addWidget(page);
    }
    new QListWidgetItem(title, settings_nav);
  };

  auto setup_page_layout = [&](QBoxLayout* layout) {
    layout->setContentsMargins(page_margin, page_margin, page_margin, page_bottom_margin);
    layout->setSpacing(14);
  };

  auto setup_group_layout = [&](QGridLayout* layout) {
    layout->setContentsMargins(group_margin_h, group_margin_top, group_margin_h, group_margin_bottom);
    layout->setHorizontalSpacing(12);
    layout->setVerticalSpacing(group_spacing);
  };

  auto setup_group_box_layout = [&](QVBoxLayout* layout) {
    layout->setContentsMargins(group_margin_h, group_margin_top, group_margin_h, group_margin_bottom);
    layout->setSpacing(group_spacing);
  };

  // row counter used to ease adding new rows
  int row = 0;

  // General
  QWidget* general_tab = new QWidget(this);
  QGridLayout* general_layout = new QGridLayout(general_tab);
  general_layout->setContentsMargins(page_margin, page_margin, page_margin, page_bottom_margin);
  general_layout->setHorizontalSpacing(12);
  general_layout->setVerticalSpacing(row_spacing);

  // General -> Language
  general_layout->addWidget(new QLabel(tr("Language:")), row, 0);

  language_combobox = new QComboBox();

  // add default language (en-US)
  language_combobox->addItem(QLocale::languageToString(QLocale("en-US").language()));

  // add languages from file
  QList<QString> translation_paths = get_language_paths();

  // iterate through all language search paths
  for (int j=0;j<translation_paths.size();j++) {
    QDir translation_dir(translation_paths.at(j));
    if (translation_dir.exists()) {
      QStringList translation_files = translation_dir.entryList({"*.qm"}, QDir::Files | QDir::NoDotAndDotDot);
      for (int i=0;i<translation_files.size();i++) {
        // get path of translation relative to the application path
        QString locale_full_path = translation_dir.filePath(translation_files.at(i));
        QString locale_relative_path = QDir(get_app_path()).relativeFilePath(locale_full_path);

        QFileInfo locale_file(translation_files.at(i));
        QString locale_file_basename = locale_file.baseName();
        QString locale_str = locale_file_basename.mid(locale_file_basename.lastIndexOf('_')+1);
        language_combobox->addItem(QLocale(locale_str).nativeLanguageName(), locale_relative_path);

        if (olive::CurrentConfig.language_file == locale_relative_path) {
          language_combobox->setCurrentIndex(language_combobox->count() - 1);
        }
      }
    }
  }

  general_layout->addWidget(language_combobox, row, 1, 1, 4);

  row++;

  // General -> Image Sequence Formats
  general_layout->addWidget(new QLabel(tr("Image sequence formats:"), this), row, 0);

  imgSeqFormatEdit = new QLineEdit(general_tab);
  imgSeqFormatEdit->setText(olive::CurrentConfig.img_seq_formats);

  general_layout->addWidget(imgSeqFormatEdit, row, 1, 1, 4);

  row++;

  // General -> Thumbnail and Waveform Resolution
  general_layout->addWidget(new QLabel(tr("Thumbnail Resolution:"), this), row, 0);

  thumbnail_res_spinbox = new QSpinBox(this);
  thumbnail_res_spinbox->setMinimum(0);
  thumbnail_res_spinbox->setMaximum(INT_MAX);
  thumbnail_res_spinbox->setValue(olive::CurrentConfig.thumbnail_resolution);
  general_layout->addWidget(thumbnail_res_spinbox, row, 1);

  general_layout->addWidget(new QLabel(tr("Waveform Resolution:"), this), row, 2);

  waveform_res_spinbox = new QSpinBox(this);
  waveform_res_spinbox->setMinimum(0);
  waveform_res_spinbox->setMaximum(INT_MAX);
  waveform_res_spinbox->setValue(olive::CurrentConfig.waveform_resolution);
  general_layout->addWidget(waveform_res_spinbox, row, 3);

  QPushButton* delete_preview_btn = new QPushButton(tr("Delete Previews"));
  general_layout->addWidget(delete_preview_btn, row, 4);
  connect(delete_preview_btn, SIGNAL(clicked(bool)), this, SLOT(delete_all_previews()));

  row++;

  // General -> Use Software Fallbacks When Possible
  QCheckBox* use_software_fallbacks_checkbox = new QCheckBox(tr("Use Software Fallbacks When Possible"));
  AddBoolPair(use_software_fallbacks_checkbox, &olive::CurrentConfig.use_software_fallback, true);
  general_layout->addWidget(use_software_fallbacks_checkbox, row, 0, 1, 4);

  row++;

  // General -> GPU Acceleration
  general_layout->addWidget(new QLabel(tr("GPU Acceleration:")), row, 0);

  gpu_acceleration_combobox = new QComboBox();
  gpu_acceleration_combobox->addItem(tr("Light"));
  gpu_acceleration_combobox->addItem(tr("Balanced"));
  gpu_acceleration_combobox->addItem(tr("Aggressive"));
  gpu_acceleration_combobox->setCurrentIndex(qBound(0, olive::CurrentConfig.gpu_acceleration, 2));
  gpu_acceleration_combobox->setToolTip(tr("How much work Olive hands to the GPU. Light: no multisampling, vsync "
                                          "on, and previews render at half resolution at most. Balanced: 4x "
                                          "multisampling with previews at the Playback Quality you pick. "
                                          "Aggressive: 8x multisampling and vsync off so the viewer renders as fast "
                                          "as the GPU allows. Takes effect after a restart."));
  general_layout->addWidget(gpu_acceleration_combobox, row, 1, 1, 4);

  row++;

  // General -> CPU Threads
  general_layout->addWidget(new QLabel(tr("CPU Threads:")), row, 0);

  render_threads_spinbox = new QSpinBox(this);
  render_threads_spinbox->setMinimum(0);
  render_threads_spinbox->setMaximum(64);
  render_threads_spinbox->setSpecialValueText(tr("Automatic"));
  render_threads_spinbox->setValue(olive::CurrentConfig.render_threads);
  render_threads_spinbox->setToolTip(tr("How many CPU threads Olive may use for decoding and CPU effects "
                                        "while preparing previews. Automatic uses every CPU core. Lower values "
                                        "keep Olive from saturating the CPU in the background. The Viewer "
                                        "composites on a single GPU render thread either way."));
  general_layout->addWidget(render_threads_spinbox, row, 1, 1, 4);

  row++;

  // General -> GPU selection, only shown when there is actually more than one adapter to choose between
  QVector<olive::gpu::Device> gpu_devices = olive::gpu::EnumerateDevices();
  if (gpu_devices.size() > 1) {
    general_layout->addWidget(new QLabel(tr("GPU:")), row, 0);

    gpu_device_combobox = new QComboBox();
    gpu_device_combobox->addItem(tr("Automatic (let the driver decide)"), QString());
    for (int i=0;i<gpu_devices.size();i++) {
      const olive::gpu::Device& device = gpu_devices.at(i);
      QString label = device.name;
      if (device.integrated) {
        label += tr(" (integrated)");
      }
      if (device.memory > 0) {
        label += tr(" - %1 MB").arg(device.memory / (1024 * 1024));
      }
      gpu_device_combobox->addItem(label, device.name);
    }
    gpu_device_combobox->setCurrentIndex(qMax(0, gpu_device_combobox->findData(olive::CurrentConfig.gpu_device)));
    gpu_device_combobox->setToolTip(tr("Which graphics adapter Olive asks for. The request is handed to Windows and "
                                       "to the graphics driver, which can still override it; games and other "
                                       "applications running at the same time are not affected. Takes effect "
                                       "after a restart."));
    general_layout->addWidget(gpu_device_combobox, row, 1, 1, 4);

    row++;
  }

  // General -> Default Sequence Settings
  QPushButton* default_sequence_settings = new QPushButton(tr("Default Sequence Settings"));
  connect(default_sequence_settings, SIGNAL(clicked(bool)), this, SLOT(edit_default_sequence_settings()));
  general_layout->addWidget(default_sequence_settings, row, 0, 1, 2);
  row++;
  general_layout->setRowStretch(row, 1);

  add_page(general_tab, tr("General"));

  // Behavior
  QWidget* behavior_tab = new QWidget(this);
  QVBoxLayout* behavior_tab_layout = new QVBoxLayout(behavior_tab);
  setup_page_layout(behavior_tab_layout);
  add_page(behavior_tab, tr("Behavior"));

  QCheckBox* add_default_effects_to_clips = new QCheckBox(tr("Add Default Effects to New Clips"));
  AddBoolPair(add_default_effects_to_clips, &olive::CurrentConfig.add_default_effects_to_clips);
  behavior_tab_layout->addWidget(add_default_effects_to_clips);

  QCheckBox* auto_seek_to_beginning = new QCheckBox(tr("Automatically Seek to the Beginning When Playing at the End of a Sequence"));
  AddBoolPair(auto_seek_to_beginning, &olive::CurrentConfig.auto_seek_to_beginning);
  behavior_tab_layout->addWidget(auto_seek_to_beginning);

  QCheckBox* selecting_also_seeks = new QCheckBox(tr("Selecting Also Seeks"));
  AddBoolPair(selecting_also_seeks, &olive::CurrentConfig.select_also_seeks);
  behavior_tab_layout->addWidget(selecting_also_seeks);

  QCheckBox* edit_tool_also_seeks = new QCheckBox(tr("Edit Tool Also Seeks"));
  AddBoolPair(edit_tool_also_seeks, &olive::CurrentConfig.edit_tool_also_seeks);
  behavior_tab_layout->addWidget(edit_tool_also_seeks);

  QCheckBox* edit_tool_selects_links = new QCheckBox(tr("Edit Tool Selects Links"));
  AddBoolPair(edit_tool_selects_links, &olive::CurrentConfig.edit_tool_selects_links);
  behavior_tab_layout->addWidget(edit_tool_selects_links);

  QCheckBox* seek_also_selects = new QCheckBox(tr("Seek Also Selects"));
  AddBoolPair(seek_also_selects, &olive::CurrentConfig.seek_also_selects);
  behavior_tab_layout->addWidget(seek_also_selects);

  QCheckBox* seek_to_end_of_pastes = new QCheckBox(tr("Seek to the End of Pastes"));
  AddBoolPair(seek_to_end_of_pastes, &olive::CurrentConfig.paste_seeks);
  behavior_tab_layout->addWidget(seek_to_end_of_pastes);

  QCheckBox* scroll_wheel_zooms = new QCheckBox(tr("Scroll Wheel Zooms"));
  scroll_wheel_zooms->setToolTip(tr("Hold CTRL to toggle this setting"));
  AddBoolPair(scroll_wheel_zooms, &olive::CurrentConfig.scroll_zooms);
  behavior_tab_layout->addWidget(scroll_wheel_zooms);

  QCheckBox* invert_timeline_scroll_axes = new QCheckBox(tr("Invert Timeline Scroll Axes"));
  AddBoolPair(invert_timeline_scroll_axes, &olive::CurrentConfig.invert_timeline_scroll_axes);
  behavior_tab_layout->addWidget(invert_timeline_scroll_axes);

  QCheckBox* enable_drag_files_to_timeline = new QCheckBox(tr("Enable Drag Files to Timeline"));
  AddBoolPair(enable_drag_files_to_timeline, &olive::CurrentConfig.enable_drag_files_to_timeline);
  behavior_tab_layout->addWidget(enable_drag_files_to_timeline);

  QCheckBox* autoscale_by_default = new QCheckBox(tr("Auto-Scale By Default"));
  AddBoolPair(autoscale_by_default, &olive::CurrentConfig.autoscale_by_default);
  behavior_tab_layout->addWidget(autoscale_by_default);

  QCheckBox* enable_seek_to_import = new QCheckBox(tr("Auto-Seek to Imported Clips"));
  AddBoolPair(enable_seek_to_import, &olive::CurrentConfig.enable_seek_to_import);
  behavior_tab_layout->addWidget(enable_seek_to_import);

  QCheckBox* enable_audio_scrubbing = new QCheckBox(tr("Audio Scrubbing"));
  AddBoolPair(enable_audio_scrubbing, &olive::CurrentConfig.enable_audio_scrubbing);
  behavior_tab_layout->addWidget(enable_audio_scrubbing);

  QCheckBox* enable_drop_on_media_to_replace = new QCheckBox(tr("Drop Files on Media to Replace"));
  AddBoolPair(enable_drop_on_media_to_replace, &olive::CurrentConfig.drop_on_media_to_replace);
  behavior_tab_layout->addWidget(enable_drop_on_media_to_replace);

  QCheckBox* enable_hover_focus = new QCheckBox(tr("Enable Hover Focus"));
  AddBoolPair(enable_hover_focus, &olive::CurrentConfig.hover_focus);
  behavior_tab_layout->addWidget(enable_hover_focus);

  QCheckBox* set_name_and_marker = new QCheckBox(tr("Ask For Name When Setting Marker"));
  AddBoolPair(set_name_and_marker, &olive::CurrentConfig.set_name_with_marker);
  behavior_tab_layout->addWidget(set_name_and_marker);
  behavior_tab_layout->addStretch(1);

  // Appearance
  QWidget* appearance_tab = new QWidget(this);
  add_page(appearance_tab, tr("Appearance"));

  QVBoxLayout* appearance_layout = new QVBoxLayout(appearance_tab);
  setup_page_layout(appearance_layout);

  // Appearance -> Colorway
  QGroupBox* colorway_group = new QGroupBox(tr("Colorway"), appearance_tab);
  QVBoxLayout* colorway_layout = new QVBoxLayout(colorway_group);
  setup_group_box_layout(colorway_layout);

  ui_style = new QComboBox(colorway_group);
  const QVector<olive::styling::Style> colorways = olive::styling::ColorwayStyles();
  for (int i=0;i<colorways.size();i++) {
    const olive::styling::Style style = colorways.at(i);
    const olive::styling::Theme theme = olive::styling::GetTheme(style);
    const QString label = (style == olive::styling::kOliveDefaultDark)
        ? tr("Olive Dark (Default)") : theme.name;
    ui_style->addItem(label, int(style));
  }
  ui_style->insertSeparator(ui_style->count());
  ui_style->addItem(tr("Native"), int(olive::styling::kNativeDarkIcons));
  ui_style->addItem(tr("Native (Light Icons)"), int(olive::styling::kNativeLightIcons));
  ui_style->setCurrentIndex(qMax(0, ui_style->findData(int(olive::CurrentConfig.style))));
  colorway_layout->addWidget(ui_style);

  theme_preview_ = new ThemePreviewWidget(colorway_group);
  theme_preview_->SetTheme(olive::styling::GetTheme(olive::CurrentConfig.style));
  colorway_layout->addWidget(theme_preview_);

  QLabel* theme_hint = new QLabel(tr("Pick a colorway to preview it now. Cancel restores the current colorway."), colorway_group);
  theme_hint->setObjectName("settingsHint");
  theme_hint->setWordWrap(true);
  colorway_layout->addWidget(theme_hint);

  connect(ui_style, SIGNAL(currentIndexChanged(int)), this, SLOT(theme_selection_changed()));
  appearance_layout->addWidget(colorway_group);

  // Appearance -> Interface
  QGroupBox* interface_group = new QGroupBox(tr("Interface"), appearance_tab);
  QGridLayout* interface_layout = new QGridLayout(interface_group);
  setup_group_layout(interface_layout);
  row = 0;

#ifdef Q_OS_WIN
  // Native menu styling is only available on Windows. Environments like Ubuntu and Mac use the native menu system by
  // default
  QCheckBox* native_menus = new QCheckBox(tr("Use Native Menu Styling"));
  AddBoolPair(native_menus, &olive::CurrentConfig.use_native_menu_styling, true);
  interface_layout->addWidget(native_menus, row, 0, 1, 3);
  row++;
#endif

  interface_layout->addWidget(new QLabel(tr("Custom CSS:"), interface_group), row, 0);

  custom_css_fn = new QLineEdit(interface_group);
  custom_css_fn->setText(olive::CurrentConfig.css_path);
  interface_layout->addWidget(custom_css_fn, row, 1);

  QPushButton* custom_css_browse = new QPushButton(tr("Browse"), interface_group);
  connect(custom_css_browse, SIGNAL(clicked(bool)), this, SLOT(browse_css_file()));
  interface_layout->addWidget(custom_css_browse, row, 2);

  row++;

  QLabel* css_hint = new QLabel(tr("Optional stylesheet. Leave empty to use the selected colorway."), interface_group);
  css_hint->setObjectName("settingsHint");
  css_hint->setWordWrap(true);
  interface_layout->addWidget(css_hint, row, 0, 1, 3);

  row++;
  interface_layout->addWidget(new QLabel(tr("UI Scale:"), interface_group), row, 0);
  ui_scale_spinbox = new QSpinBox(interface_group);
  ui_scale_spinbox->setRange(75, 150);
  ui_scale_spinbox->setValue(olive::CurrentConfig.ui_scale_percent);
  ui_scale_spinbox->setSuffix(tr("%"));
  ui_scale_spinbox->setToolTip(tr("Scales the entire interface, including text, buttons and panels. Restart OlivePLUS to apply."));
  interface_layout->addWidget(ui_scale_spinbox, row, 1);

  appearance_layout->addWidget(interface_group);

  // Appearance -> Effects
  QGroupBox* effects_group = new QGroupBox(tr("Effect Controls"), appearance_tab);
  QGridLayout* effects_layout = new QGridLayout(effects_group);
  setup_group_layout(effects_layout);
  effects_layout->addWidget(new QLabel(tr("Effect Textbox Lines:"), effects_group), 0, 0);

  effect_textbox_lines_field = new QSpinBox(effects_group);
  effect_textbox_lines_field->setMinimum(1);
  effect_textbox_lines_field->setValue(olive::CurrentConfig.effect_textbox_lines);
  effects_layout->addWidget(effect_textbox_lines_field, 0, 1, 1, 2);

  appearance_layout->addWidget(effects_group);
  appearance_layout->addStretch();

  // Animations
  QWidget* animations_tab = new QWidget(this);
  add_page(animations_tab, tr("Animations"));

  QVBoxLayout* animations_layout = new QVBoxLayout(animations_tab);
  setup_page_layout(animations_layout);

  // Animations -> UI Motion
  QGroupBox* motion_group = new QGroupBox(tr("UI Motion"), animations_tab);
  QGridLayout* motion_layout = new QGridLayout(motion_group);
  setup_group_layout(motion_layout);
  int motion_row = 0;

  QCheckBox* enable_ui_animations = new QCheckBox(tr("Enable UI Animations"), motion_group);
  enable_ui_animations->setToolTip(tr("Animate menus, panels, effects and collapsing sections. Turn off for instant changes."));
  AddBoolPair(enable_ui_animations, &olive::CurrentConfig.ui_animations);
  motion_layout->addWidget(enable_ui_animations, motion_row++, 0, 1, 3);

  motion_layout->addWidget(new QLabel(tr("Animation Speed:"), motion_group), motion_row, 0);
  ui_animation_speed_spinbox = new QDoubleSpinBox(motion_group);
  ui_animation_speed_spinbox->setRange(0.25, 3.0);
  ui_animation_speed_spinbox->setSingleStep(0.05);
  ui_animation_speed_spinbox->setDecimals(2);
  ui_animation_speed_spinbox->setSuffix(tr("x"));
  ui_animation_speed_spinbox->setValue(olive::CurrentConfig.ui_animation_speed);
  ui_animation_speed_spinbox->setToolTip(tr("Higher values make UI transitions faster. 1.00x is normal."));
  motion_layout->addWidget(ui_animation_speed_spinbox, motion_row++, 1, 1, 2);

  motion_layout->addWidget(new QLabel(tr("Motion Blur:"), motion_group), motion_row, 0);
  ui_motion_blur_spinbox = new QDoubleSpinBox(motion_group);
  ui_motion_blur_spinbox->setRange(0.0, 2.0);
  ui_motion_blur_spinbox->setSingleStep(0.1);
  ui_motion_blur_spinbox->setDecimals(2);
  ui_motion_blur_spinbox->setSuffix(tr("x"));
  ui_motion_blur_spinbox->setValue(olive::CurrentConfig.ui_motion_blur);
  ui_motion_blur_spinbox->setToolTip(tr("Strength of the blur during UI transitions. Set to 0.00x to use fade only."));
  motion_layout->addWidget(ui_motion_blur_spinbox, motion_row++, 1, 1, 2);

  QLabel* motion_hint = new QLabel(tr("Animation speed and blur apply to menus, effect panels and collapsing sections."), motion_group);
  motion_hint->setObjectName("settingsHint");
  motion_hint->setWordWrap(true);
  motion_layout->addWidget(motion_hint, motion_row++, 0, 1, 3);

  animations_layout->addWidget(motion_group);

  // Animations -> Scrolling and Zooming
  QGroupBox* scroll_group = new QGroupBox(tr("Scrolling and Zooming"), animations_tab);
  QGridLayout* scroll_layout = new QGridLayout(scroll_group);
  setup_group_layout(scroll_layout);
  int scroll_row = 0;

  QCheckBox* enable_smooth_scrolling = new QCheckBox(tr("Smooth Scrolling"), scroll_group);
  enable_smooth_scrolling->setToolTip(tr("Ease wheel scrolling in the timeline, viewers and graph editor."));
  AddBoolPair(enable_smooth_scrolling, &olive::CurrentConfig.smooth_scrolling);
  scroll_layout->addWidget(enable_smooth_scrolling, scroll_row++, 0, 1, 3);

  scroll_layout->addWidget(new QLabel(tr("Scroll Smoothing:"), scroll_group), scroll_row, 0);
  smooth_scroll_ms_spinbox = new QSpinBox(scroll_group);
  smooth_scroll_ms_spinbox->setRange(30, 1000);
  smooth_scroll_ms_spinbox->setSingleStep(10);
  smooth_scroll_ms_spinbox->setSuffix(tr(" ms"));
  smooth_scroll_ms_spinbox->setValue(olive::CurrentConfig.smooth_scroll_ms);
  smooth_scroll_ms_spinbox->setToolTip(tr("Time for smooth scrolling to settle. Lower values feel tighter."));
  scroll_layout->addWidget(smooth_scroll_ms_spinbox, scroll_row++, 1, 1, 2);

  scroll_layout->addWidget(new QLabel(tr("Scroll Speed:"), scroll_group), scroll_row, 0);
  scroll_wheel_sensitivity_spinbox = new QDoubleSpinBox(scroll_group);
  scroll_wheel_sensitivity_spinbox->setRange(0.25, 3.0);
  scroll_wheel_sensitivity_spinbox->setSingleStep(0.05);
  scroll_wheel_sensitivity_spinbox->setDecimals(2);
  scroll_wheel_sensitivity_spinbox->setSuffix(tr("x"));
  scroll_wheel_sensitivity_spinbox->setValue(olive::CurrentConfig.scroll_wheel_sensitivity);
  scroll_wheel_sensitivity_spinbox->setToolTip(tr("How far one wheel step scrolls."));
  scroll_layout->addWidget(scroll_wheel_sensitivity_spinbox, scroll_row++, 1, 1, 2);

  QCheckBox* enable_smooth_zooming = new QCheckBox(tr("Smooth Zooming"), scroll_group);
  enable_smooth_zooming->setToolTip(tr("Ease wheel zooming in the timeline, viewers, effect keyframes and graph editor."));
  AddBoolPair(enable_smooth_zooming, &olive::CurrentConfig.smooth_zooming);
  scroll_layout->addWidget(enable_smooth_zooming, scroll_row++, 0, 1, 3);

  scroll_layout->addWidget(new QLabel(tr("Zoom Smoothing:"), scroll_group), scroll_row, 0);
  smooth_zoom_ms_spinbox = new QSpinBox(scroll_group);
  smooth_zoom_ms_spinbox->setRange(30, 1000);
  smooth_zoom_ms_spinbox->setSingleStep(10);
  smooth_zoom_ms_spinbox->setSuffix(tr(" ms"));
  smooth_zoom_ms_spinbox->setValue(olive::CurrentConfig.smooth_zoom_ms);
  smooth_zoom_ms_spinbox->setToolTip(tr("Time for smooth zooming to settle. Lower values feel tighter."));
  scroll_layout->addWidget(smooth_zoom_ms_spinbox, scroll_row++, 1, 1, 2);

  scroll_layout->addWidget(new QLabel(tr("Zoom Speed:"), scroll_group), scroll_row, 0);
  zoom_wheel_sensitivity_spinbox = new QDoubleSpinBox(scroll_group);
  zoom_wheel_sensitivity_spinbox->setRange(0.25, 3.0);
  zoom_wheel_sensitivity_spinbox->setSingleStep(0.05);
  zoom_wheel_sensitivity_spinbox->setDecimals(2);
  zoom_wheel_sensitivity_spinbox->setSuffix(tr("x"));
  zoom_wheel_sensitivity_spinbox->setValue(olive::CurrentConfig.zoom_wheel_sensitivity);
  zoom_wheel_sensitivity_spinbox->setToolTip(tr("How much one wheel step zooms."));
  scroll_layout->addWidget(zoom_wheel_sensitivity_spinbox, scroll_row++, 1, 1, 2);

  QCheckBox* enable_zoom_around_cursor = new QCheckBox(tr("Zoom Around Mouse Pointer"), scroll_group);
  enable_zoom_around_cursor->setToolTip(tr("Keep the point under the mouse fixed while zooming. Turn off to zoom around the playhead or view center."));
  AddBoolPair(enable_zoom_around_cursor, &olive::CurrentConfig.zoom_around_cursor);
  scroll_layout->addWidget(enable_zoom_around_cursor, scroll_row++, 0, 1, 3);

  QLabel* scroll_hint = new QLabel(tr("Smooth motion keeps the current position when new wheel steps arrive, so it does not jump between frames."), scroll_group);
  scroll_hint->setObjectName("settingsHint");
  scroll_hint->setWordWrap(true);
  scroll_layout->addWidget(scroll_hint, scroll_row++, 0, 1, 3);

  animations_layout->addWidget(scroll_group);
  animations_layout->addStretch();

  // Playback
  QWidget* playback_tab = new QWidget(this);
  QVBoxLayout* playback_tab_layout = new QVBoxLayout(playback_tab);
  setup_page_layout(playback_tab_layout);

  // Playback -> Memory Usage
  QGroupBox* memory_usage_group = new QGroupBox(playback_tab);
  memory_usage_group->setTitle(tr("Memory Usage"));
  QGridLayout* memory_usage_layout = new QGridLayout(memory_usage_group);
  setup_group_layout(memory_usage_layout);
  memory_usage_layout->addWidget(new QLabel(tr("Upcoming Frame Queue:"), playback_tab), 0, 0);
  upcoming_queue_spinbox = new QDoubleSpinBox(playback_tab);
  upcoming_queue_spinbox->setValue(olive::CurrentConfig.upcoming_queue_size);
  memory_usage_layout->addWidget(upcoming_queue_spinbox, 0, 1);
  upcoming_queue_type = new QComboBox(playback_tab);
  upcoming_queue_type->addItem(tr("frames"));
  upcoming_queue_type->addItem(tr("seconds"));
  upcoming_queue_type->setCurrentIndex(olive::CurrentConfig.upcoming_queue_type);
  memory_usage_layout->addWidget(upcoming_queue_type, 0, 2);
  memory_usage_layout->addWidget(new QLabel(tr("Previous Frame Queue:"), playback_tab), 1, 0);
  previous_queue_spinbox = new QDoubleSpinBox(playback_tab);
  previous_queue_spinbox->setValue(olive::CurrentConfig.previous_queue_size);
  memory_usage_layout->addWidget(previous_queue_spinbox, 1, 1);
  previous_queue_type = new QComboBox(playback_tab);
  previous_queue_type->addItem(tr("frames"));
  previous_queue_type->addItem(tr("seconds"));
  previous_queue_type->setCurrentIndex(olive::CurrentConfig.previous_queue_type);
  memory_usage_layout->addWidget(previous_queue_type, 1, 2);
  playback_tab_layout->addWidget(memory_usage_group);

  // Playback -> Playback Cache
  QGroupBox* playback_cache_group = new QGroupBox(playback_tab);
  playback_cache_group->setTitle(tr("Playback Cache"));
  QGridLayout* playback_cache_layout = new QGridLayout(playback_cache_group);
  setup_group_layout(playback_cache_layout);

  QLabel* playback_cache_info = new QLabel(tr("Preview frames are cached automatically as they render."), playback_tab);
  playback_cache_info->setWordWrap(true);
  playback_cache_layout->addWidget(playback_cache_info, 0, 0, 1, 2);

  playback_cache_layout->addWidget(new QLabel(tr("RAM Limit (MB):"), playback_tab), 1, 0);
  playback_cache_ram_spinbox = new QSpinBox(playback_tab);
  playback_cache_ram_spinbox->setRange(0, 65536);
  playback_cache_ram_spinbox->setValue(olive::CurrentConfig.playback_cache_ram_mb);
  playback_cache_layout->addWidget(playback_cache_ram_spinbox, 1, 1);

  playback_cache_layout->addWidget(new QLabel(tr("Disk Limit (MB):"), playback_tab), 2, 0);
  playback_cache_disk_spinbox = new QSpinBox(playback_tab);
  playback_cache_disk_spinbox->setRange(0, 1048576);
  playback_cache_disk_spinbox->setValue(olive::CurrentConfig.playback_cache_disk_mb);
  playback_cache_layout->addWidget(playback_cache_disk_spinbox, 2, 1);

  playback_tab_layout->addWidget(playback_cache_group);
  playback_tab_layout->addStretch(1);

  add_page(playback_tab, tr("Playback"));

  // Audio
  QWidget* audio_tab = new QWidget(this);

  QGridLayout* audio_tab_layout = new QGridLayout(audio_tab);
  audio_tab_layout->setContentsMargins(page_margin, page_margin, page_margin, page_bottom_margin);
  audio_tab_layout->setHorizontalSpacing(12);
  audio_tab_layout->setVerticalSpacing(row_spacing);

  row = 0;

  // Audio -> Output Device

  audio_tab_layout->addWidget(new QLabel(tr("Output Device:")), row, 0);

  audio_output_devices = new QComboBox();
  audio_output_devices->addItem(tr("Default"), "");

  // list all available audio output devices
  QList<QAudioDeviceInfo> devs = QAudioDeviceInfo::availableDevices(QAudio::AudioOutput);
  bool found_preferred_device = false;
  for (int i=0;i<devs.size();i++) {
    audio_output_devices->addItem(devs.at(i).deviceName(), devs.at(i).deviceName());
    if (!found_preferred_device
        && devs.at(i).deviceName() == olive::CurrentConfig.preferred_audio_output) {
      audio_output_devices->setCurrentIndex(audio_output_devices->count()-1);
      found_preferred_device = true;
    }
  }

  audio_tab_layout->addWidget(audio_output_devices, row, 1);

  row++;

  // Audio -> Input Device

  audio_tab_layout->addWidget(new QLabel(tr("Input Device:")), row, 0);

  audio_input_devices = new QComboBox();
  audio_input_devices->addItem(tr("Default"), "");

  // list all available audio input devices
  devs = QAudioDeviceInfo::availableDevices(QAudio::AudioInput);
  found_preferred_device = false;
  for (int i=0;i<devs.size();i++) {
    audio_input_devices->addItem(devs.at(i).deviceName(), devs.at(i).deviceName());
    if (!found_preferred_device
        && devs.at(i).deviceName() == olive::CurrentConfig.preferred_audio_input) {
      audio_input_devices->setCurrentIndex(audio_input_devices->count()-1);
      found_preferred_device = true;
    }
  }

  audio_tab_layout->addWidget(audio_input_devices, row, 1);

  row++;

  // Audio -> Sample Rate

  audio_tab_layout->addWidget(new QLabel(tr("Sample Rate:")), row, 0);

  audio_sample_rate = new QComboBox();
  combobox_audio_sample_rates(audio_sample_rate);
  for (int i=0;i<audio_sample_rate->count();i++) {
    if (audio_sample_rate->itemData(i).toInt() == olive::CurrentConfig.audio_rate) {
      audio_sample_rate->setCurrentIndex(i);
      break;
    }
  }

  audio_tab_layout->addWidget(audio_sample_rate, row, 1);

  row++;

  // Audio -> Audio Recording
  audio_tab_layout->addWidget(new QLabel(tr("Audio Recording:"), this), row, 0);

  recordingComboBox = new QComboBox(general_tab);
  recordingComboBox->addItem(tr("Mono"));
  recordingComboBox->addItem(tr("Stereo"));
  recordingComboBox->setCurrentIndex(olive::CurrentConfig.recording_mode - 1);
  audio_tab_layout->addWidget(recordingComboBox, row, 1);

  row++;
  audio_tab_layout->setRowStretch(row, 1);

  add_page(audio_tab, tr("Audio"));

  // Shortcuts
  QWidget* shortcut_tab = new QWidget(this);

  QVBoxLayout* shortcut_layout = new QVBoxLayout(shortcut_tab);
  setup_page_layout(shortcut_layout);

  QLineEdit* key_search_line = new QLineEdit(shortcut_tab);
  key_search_line->setPlaceholderText(tr("Search for action or shortcut"));
  connect(key_search_line, SIGNAL(textChanged(const QString &)), this, SLOT(refine_shortcut_list(const QString &)));

  shortcut_layout->addWidget(key_search_line);

  keyboard_tree = new QTreeWidget(shortcut_tab);
  QTreeWidgetItem* tree_header = keyboard_tree->headerItem();
  tree_header->setText(0, tr("Action"));
  tree_header->setText(1, tr("Shortcut"));
  shortcut_layout->addWidget(keyboard_tree);

  QHBoxLayout* reset_shortcut_layout = new QHBoxLayout(shortcut_tab);

  QPushButton* import_shortcut_button = new QPushButton(tr("Import"), shortcut_tab);
  reset_shortcut_layout->addWidget(import_shortcut_button);
  connect(import_shortcut_button, SIGNAL(clicked(bool)), this, SLOT(load_shortcut_file()));

  QPushButton* export_shortcut_button = new QPushButton(tr("Export"), shortcut_tab);
  reset_shortcut_layout->addWidget(export_shortcut_button);
  connect(export_shortcut_button, SIGNAL(clicked(bool)), this, SLOT(save_shortcut_file()));

  reset_shortcut_layout->addStretch();

  QPushButton* reset_selected_shortcut_button = new QPushButton(tr("Reset Selected"), shortcut_tab);
  reset_shortcut_layout->addWidget(reset_selected_shortcut_button);
  connect(reset_selected_shortcut_button, SIGNAL(clicked(bool)), this, SLOT(reset_default_shortcut()));

  QPushButton* reset_all_shortcut_button = new QPushButton(tr("Reset All"), shortcut_tab);
  reset_shortcut_layout->addWidget(reset_all_shortcut_button);
  connect(reset_all_shortcut_button, SIGNAL(clicked(bool)), this, SLOT(reset_all_shortcuts()));

  shortcut_layout->addLayout(reset_shortcut_layout);

  add_page(shortcut_tab, tr("Keyboard"), false);

  settings_nav->setCurrentRow(0);
  verticalLayout->addLayout(content_layout, 1);

  QDialogButtonBox* buttonBox = new QDialogButtonBox(this);
  buttonBox->setOrientation(Qt::Horizontal);
  buttonBox->setStandardButtons(QDialogButtonBox::Cancel|QDialogButtonBox::Ok);

  verticalLayout->addWidget(buttonBox);

  connect(buttonBox, SIGNAL(accepted()), this, SLOT(accept()));
  connect(buttonBox, SIGNAL(rejected()), this, SLOT(reject()));
}
