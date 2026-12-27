#include "effectui.h"

#include <QApplication>
#include <QDir>
#include <QHBoxLayout>
#include <QPoint>
#include <QPushButton>
#include <QMessageBox>
#include <QStatusBar>

#include "timeline/clip.h"
#include "ui/menuhelper.h"
#include "ui/keyframenavigator.h"
#include "ui/clickablelabel.h"
#include "ui/menu.h"
#include "ui/icons.h"
#include "ui/mainwindow.h"
#include "panels/panels.h"
#include "global/config.h"
#include "global/path.h"
#include "dialogs/effectpresetdialog.h"
#include "effects/effectpresets.h"
#include "undo/undo.h"
#include "undo/undostack.h"

EffectUI::EffectUI(Effect* e) :
  effect_(e)
{
  Q_ASSERT(e != nullptr);

  QString effect_name;

  // If this effect is actually a transition
  if (e->meta->type == EFFECT_TYPE_TRANSITION) {

    Transition* t = static_cast<Transition*>(e);

    // Since effects can have two clip attachments, find out which one is selected
    Clip* selected_clip = t->parent_clip;
    bool both_selected = false;

    // Check if this is a shared transition
    if (t->secondary_clip != nullptr) {

      // Check which clips are selected
      if (t->secondary_clip->IsSelected()) {

        selected_clip = t->secondary_clip;

        if (t->parent_clip->IsSelected()) {
          // Both clips are selected
          both_selected = true;
        }

      } else if (!t->parent_clip->IsSelected()) {

        // Neither are selected, but the naming scheme (no "opening" or "closing" modifier) will be the same
        both_selected = true;

      }

    }

    // See if the transition is the clip's opening or closing transition and label it accordingly
    if (both_selected) {
      effect_name = t->name;
    } else if (selected_clip->opening_transition.get() == t) {
      effect_name = tr("%1 (Opening)").arg(t->name);
    } else {
      effect_name = tr("%1 (Closing)").arg(t->name);
    }

  } else {

    // Otherwise just set the title normally
    effect_name = e->name;

  }

  SetTitle(effect_name);

  if (e->meta != nullptr && e->meta->type == EFFECT_TYPE_EFFECT) {
    QPushButton* preset_chooser_button = new QPushButton(this);
    preset_chooser_button->setObjectName(QStringLiteral("effectPresetChooserButton"));
    preset_chooser_button->setIcon(olive::icon::MediaFolder);
    preset_chooser_button->setIconSize(QSize(14, 14));
    preset_chooser_button->setFixedSize(18, 18);
    preset_chooser_button->setFlat(true);
    preset_chooser_button->setFocusPolicy(Qt::NoFocus);
    preset_chooser_button->setToolTip(tr("Preset Chooser"));
    connect(preset_chooser_button, &QPushButton::clicked, this, &EffectUI::show_preset_chooser);
    AddHeaderWidget(preset_chooser_button);

    QPushButton* save_preset_button = new QPushButton(this);
    save_preset_button->setObjectName(QStringLiteral("effectPresetSaveButton"));
    save_preset_button->setIcon(olive::icon::CreateIconFromSVG(QStringLiteral(":/icons/save.svg"), false));
    save_preset_button->setIconSize(QSize(14, 14));
    save_preset_button->setFixedSize(18, 18);
    save_preset_button->setFlat(true);
    save_preset_button->setFocusPolicy(Qt::NoFocus);
    save_preset_button->setToolTip(tr("Save Preset"));
    connect(save_preset_button, &QPushButton::clicked, this, &EffectUI::show_preset_saver);
    AddHeaderWidget(save_preset_button);
  }

  QWidget* ui = new QWidget(this);
  ui->setObjectName(QStringLiteral("effectUI"));
  ui->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  SetContents(ui);

  SetExpanded(e->IsExpanded());
  connect(this, SIGNAL(visibleChanged(bool)), e, SLOT(SetExpanded(bool)));

  QVBoxLayout* outer_layout = new QVBoxLayout(ui);
  outer_layout->setContentsMargins(4, 2, 4, 4);
  outer_layout->setSpacing(2);

  if (e->meta != nullptr && e->meta->internal == EFFECT_INTERNAL_OFX
      && !olive::CurrentConfig.hide_ofx_warning) {
    QWidget* ofx_warning_container = new QWidget(ui);
    ofx_warning_container->setObjectName(QStringLiteral("ofxWarningContainer"));
    QHBoxLayout* warning_layout = new QHBoxLayout(ofx_warning_container);
    warning_layout->setContentsMargins(0, 0, 0, 0);
    warning_layout->setSpacing(4);

    QLabel* ofx_warning = new QLabel(tr("Warning: OFX plug-ins can slow down performance in this project."), ofx_warning_container);
    ofx_warning->setObjectName(QStringLiteral("ofxWarningLabel"));
    ofx_warning->setWordWrap(true);
    ofx_warning->setTextFormat(Qt::PlainText);
    ofx_warning->setToolTip(tr("OFX plug-ins process each frame through the plug-in. Heavy OFX effects can reduce playback and render speed."));
    warning_layout->addWidget(ofx_warning, 1);

    QPushButton* dismiss_warning = new QPushButton(tr("Don't show again"), ofx_warning_container);
    dismiss_warning->setObjectName(QStringLiteral("ofxWarningDismissButton"));
    dismiss_warning->setToolTip(tr("Hide this warning in future sessions."));
    dismiss_warning->setFocusPolicy(Qt::NoFocus);
    warning_layout->addWidget(dismiss_warning);

    connect(dismiss_warning, &QPushButton::clicked, ofx_warning_container, [ofx_warning_container]() {
      olive::CurrentConfig.hide_ofx_warning = true;

      const QString config_path = get_config_path();
      if (!config_path.isEmpty()) {
        QDir config_dir(config_path);
        if (config_dir.mkpath(".")) {
          olive::CurrentConfig.save(config_dir.filePath("config.xml"));
        }
      }

      // Hide warnings on every OFX effect currently shown, not only this one.
      const QList<QWidget*> widgets = QApplication::allWidgets();
      for (int i = 0; i < widgets.size(); i++) {
        if (widgets.at(i)->objectName() == QStringLiteral("ofxWarningContainer")) {
          widgets.at(i)->hide();
        }
      }
      ofx_warning_container->hide();
    });

    outer_layout->addWidget(ofx_warning_container);
  }

  connect(title_bar,
          SIGNAL(customContextMenuRequested(const QPoint&)),
          this,
          SLOT(show_context_menu(const QPoint&)));

  // Find maximum column to place keyframe controls. Count column spans, not just fields, so a
  // spanning field (e.g. a multi-column widget) cannot overlap the keyframe navigator.
  int maximum_column = 1;
  for (int i=0;i<e->row_count();i++) {
    int field_columns = 0;
    EffectRow* row = e->row(i);
    for (int j=0;j<row->FieldCount();j++) {
      field_columns += qMax(1, row->Field(j)->GetColumnSpan());
    }
    maximum_column = qMax(maximum_column, field_columns + 1);
  }

  // Rows without a section live in this grid
  QWidget* root_widget = new QWidget(ui);
  layout_ = new QGridLayout(root_widget);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setHorizontalSpacing(4);
  layout_->setVerticalSpacing(1);
  layout_->setColumnStretch(1, 1);
  outer_layout->addWidget(root_widget);
  int root_rows = 0;

  QVector<QString> section_names;
  QVector<QGridLayout*> section_layouts;
  QVector<int> section_row_counts;
  QVector<bool> section_open_flags;

  QVector<QGridLayout*> row_grids;
  QVector<int> row_indices;

  labels_.resize(e->row_count());
  widgets_.resize(e->row_count());
  keyframe_navigators_.resize(e->row_count());
  row_grids.resize(e->row_count());
  row_indices.resize(e->row_count());

  for (int i=0;i<e->row_count();i++) {
    EffectRow* row = e->row(i);

    QGridLayout* row_layout = layout_;
    int row_index = 0;

    const QString section = row->Section();
    if (!section.isEmpty()) {
      int pos = -1;
      for (int s=0;s<section_names.size();s++) {
        if (section_names.at(s) == section) {
          pos = s;
          break;
        }
      }
      if (pos == -1) {
        CollapsibleWidget* section_widget = new CollapsibleWidget(ui);
        section_widget->SetCheckVisible(false);
        section_widget->SetTitle(section);

        QWidget* section_contents = new QWidget();
        QGridLayout* section_grid = new QGridLayout(section_contents);
        section_grid->setContentsMargins(6, 1, 0, 1);
        section_grid->setHorizontalSpacing(4);
        section_grid->setVerticalSpacing(1);
        section_grid->setColumnStretch(1, 1);
        section_widget->SetContents(section_contents);

        // open the first section that requests it, collapse the rest to reduce clutter
        bool any_section_open = false;
        for (int s=0;s<section_open_flags.size();s++) {
          if (section_open_flags.at(s)) { any_section_open = true; break; }
        }
        section_widget->SetExpanded(row->SectionOpen() && !any_section_open);
        section_open_flags.append(row->SectionOpen() && !any_section_open);
        outer_layout->addWidget(section_widget);

        section_names.append(section);
        section_layouts.append(section_grid);
        section_row_counts.append(0);
        pos = section_names.size() - 1;
      }
      row_layout = section_layouts.at(pos);
      row_index = section_row_counts.at(pos);
      section_row_counts[pos] = row_index + 1;
    } else {
      row_index = root_rows;
      root_rows++;
    }

    row_grids[i] = row_layout;
    row_indices[i] = row_index;

    ClickableLabel* row_label = new ClickableLabel(row->name());
    row_label->setMinimumWidth(64);
    connect(row_label, SIGNAL(clicked()), row, SLOT(FocusRow()));

    labels_[i] = row_label;

    row_layout->addWidget(row_label, row_index, 0);

    widgets_[i].resize(row->FieldCount());

    int column = 1;
    for (int j=0;j<row->FieldCount();j++) {
      EffectField* field = row->Field(j);

      QWidget* widget = field->CreateWidget();

      widgets_[i][j] = widget;

      row_layout->addWidget(widget, row_index, column, 1, field->GetColumnSpan());

      column += field->GetColumnSpan();
    }
  }

  root_widget->setVisible(root_rows > 0);

  // Create keyframe controls
  for (int i=0;i<e->row_count();i++) {
    EffectRow* row = e->row(i);

    KeyframeNavigator* nav;

    if (row->IsKeyframable()) {

      nav = new KeyframeNavigator();

      nav->enable_keyframes(row->IsKeyframing());

      AttachKeyframeNavigationToRow(row, nav);

      row_grids.at(i)->addWidget(nav, row_indices.at(i), maximum_column);

    } else {

      nav = nullptr;

    }

    keyframe_navigators_[i] = nav;

  }

  // Keep all sections at the top while the effect height changes.
  outer_layout->addStretch();

  enabled_check->setChecked(e->IsEnabled());
  connect(enabled_check, SIGNAL(toggled(bool)), e, SLOT(SetEnabled(bool)));
  connect(enabled_check, SIGNAL(toggled(bool)), e, SLOT(FieldChanged()));
}

void EffectUI::AddAdditionalEffect(Effect *e)
{
  // Ensure this is the same kind of effect and will be fully compatible
  Q_ASSERT(e->meta == effect_->meta);

  // Add 'multiple' modifier to header label (but only once)
  if (additional_effects_.isEmpty()) {
    QString new_title = tr("%1 (multiple)").arg(Title());

    SetTitle(new_title);
  }

  // Add effect to list
  additional_effects_.append(e);

  // Attach this UI's widgets to the additional effect
  for (int i=0;i<effect_->row_count();i++) {

    EffectRow* row = effect_->row(i);

    // Attach existing keyframe navigator to this effect's row
    AttachKeyframeNavigationToRow(e->row(i), keyframe_navigators_.at(i));

    for (int j=0;j<row->FieldCount();j++) {

      // Attach existing field widget to this effect's field
      e->row(i)->Field(j)->CreateWidget(Widget(i, j));

    }

  }
}

Effect *EffectUI::GetEffect()
{
  return effect_;
}

int EffectUI::GetRowY(int row, QWidget* mapToWidget) {
  if (row < 0 || row >= labels_.size() || labels_.at(row) == nullptr || mapToWidget == nullptr) return 0;

  QLabel* row_label = labels_.at(row);

  // map the center of the label, so rows inside collapsible sections line up correctly.
  // mapTo() only works for ancestors, and the keyframe view is not an ancestor of the label.
  QWidget* window = mapToWidget->window();
  if (window == nullptr) return 0;
  const QPoint in_window = row_label->mapTo(window, QPoint(0, row_label->height() / 2));
  return mapToWidget->mapFrom(window, in_window).y();
}

bool EffectUI::IsRowVisible(int row) {
  if (row < 0 || row >= labels_.size() || labels_.at(row) == nullptr) return false;
  return labels_.at(row)->isVisibleTo(this);
}

void EffectUI::UpdateFromEffect()
{
  Effect* effect = GetEffect();

  for (int j=0;j<effect->row_count();j++) {

    EffectRow* row = effect->row(j);

    for (int k=0;k<row->FieldCount();k++) {
      EffectField* field = row->Field(k);

      // Check if this UI object is attached to one effect or many
      if (additional_effects_.isEmpty()) {

        field->UpdateWidgetValue(Widget(j, k), field->Now());

      } else {

        bool same_value = true;

        for (int i=0;i<additional_effects_.size();i++) {
          EffectField* previous_field = i > 0 ? additional_effects_.at(i-1)->row(j)->Field(k) : field;
          EffectField* additional_field = additional_effects_.at(i)->row(j)->Field(k);

          if (additional_field->GetValueAt(additional_field->Now()) != previous_field->GetValueAt(previous_field->Now())) {
            same_value = false;
            break;
          }
        }

        if (same_value) {
          field->UpdateWidgetValue(Widget(j, k), field->Now());
        } else {
          field->UpdateWidgetValue(Widget(j, k), qSNaN());
        }

      }
    }
  }
}

bool EffectUI::IsAttachedToClip(Clip *c)
{
  if (GetEffect()->parent_clip == c) {
    return true;
  }

  for (int i=0;i<additional_effects_.size();i++) {
    if (additional_effects_.at(i)->parent_clip == c) {
      return true;
    }
  }

  return false;
}

QWidget *EffectUI::Widget(int row, int field)
{
  return widgets_.at(row).at(field);
}

void EffectUI::AttachKeyframeNavigationToRow(EffectRow *row, KeyframeNavigator *nav)
{
  if (nav == nullptr) {
    return;
  }

  connect(nav, SIGNAL(goto_previous_key()), row, SLOT(GoToPreviousKeyframe()));
  connect(nav, SIGNAL(toggle_key()), row, SLOT(ToggleKeyframe()));
  connect(nav, SIGNAL(goto_next_key()), row, SLOT(GoToNextKeyframe()));
  connect(nav, SIGNAL(keyframe_enabled_changed(bool)), row, SLOT(SetKeyframingEnabled(bool)));
  connect(nav, SIGNAL(clicked()), row, SLOT(FocusRow()));
  connect(row, SIGNAL(KeyframingSetChanged(bool)), nav, SLOT(enable_keyframes(bool)));
}

void EffectUI::show_context_menu(const QPoint& pos) {
  if (effect_->meta->type == EFFECT_TYPE_EFFECT) {
    Menu menu;

    Clip* c = effect_->parent_clip;

    int index = c->IndexOfEffect(effect_);

    QAction* cut_action = menu.addAction(tr("Cu&t"));
    connect(cut_action, SIGNAL(triggered(bool)), this, SIGNAL(CutRequested()));

    QAction* copy_action = menu.addAction(tr("&Copy"));
    connect(copy_action, SIGNAL(triggered(bool)), this, SIGNAL(CopyRequested()));

    olive::MenuHelper.create_effect_paste_action(&menu);

    menu.addSeparator();

    QAction* move_up_action = nullptr;
    QAction* move_down_action = nullptr;

    if (index > 0) {
      move_up_action = menu.addAction(tr("Move &Up"), GetEffect(), SLOT(move_up()));
    }

    if (index < c->effects.size() - 1) {
      move_down_action = menu.addAction(tr("Move &Down"), GetEffect(), SLOT(move_down()));
    }

    menu.addSeparator();

    QAction* delete_action = menu.addAction(tr("D&elete"), GetEffect(), SLOT(delete_self()));

    // Loop through additional effects and link these too
    for (int i=0;i<additional_effects_.size();i++) {
      if (move_up_action != nullptr) {
        connect(move_up_action, SIGNAL(triggered(bool)), additional_effects_.at(i), SLOT(move_up()));
      }

      if (move_down_action != nullptr) {
        connect(move_down_action, SIGNAL(triggered(bool)), additional_effects_.at(i), SLOT(move_down()));
      }

      connect(delete_action, SIGNAL(triggered(bool)), additional_effects_.at(i), SLOT(delete_self()));
    }

    menu.addSeparator();

    menu.addAction(tr("Preset Chooser..."), this, SLOT(show_preset_chooser()));

    menu.addAction(tr("Save Preset..."), this, SLOT(show_preset_saver()));

    menu.addSeparator();

    menu.addAction(tr("Load Settings From File"), GetEffect(), SLOT(load_from_file()));

    menu.addAction(tr("Save Settings to File"), GetEffect(), SLOT(save_to_file()));

    menu.exec(title_bar->mapToGlobal(pos));
  }
}

void EffectUI::show_preset_chooser() {
  if (effect_ == nullptr || effect_->meta == nullptr || effect_->meta->type != EFFECT_TYPE_EFFECT) return;

  EffectPresetChooserDialog dialog(effect_->meta, this);
  if (dialog.exec() != QDialog::Accepted) return;

  const EffectPreset preset = dialog.selected_preset();
  if (preset.data.isEmpty()) return;

  ComboAction* ca = new ComboAction();
  ca->append(new SetEffectData(effect_, preset.data));
  for (int i = 0; i < additional_effects_.size(); i++) {
    ca->append(new SetEffectData(additional_effects_.at(i), preset.data));
  }
  olive::UndoStack.push(ca);
  update_effect_ui();
}

void EffectUI::show_preset_saver() {
  if (effect_ == nullptr || effect_->meta == nullptr || effect_->meta->type != EFFECT_TYPE_EFFECT) return;

  EffectPresetSaverDialog dialog(effect_->meta, this);
  if (dialog.exec() != QDialog::Accepted) return;

  const QString name = dialog.preset_name();
  if (name.isEmpty()) return;

  if (olive::EffectPresets::Exists(effect_->meta, name)) {
    if (QMessageBox::question(this,
                              tr("Overwrite Preset"),
                              tr("A preset named \"%1\" already exists. Overwrite it?").arg(name),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No) != QMessageBox::Yes) {
      return;
    }
  }

  QString error;
  if (!olive::EffectPresets::Save(effect_, name, &error)) {
    QMessageBox::critical(this, tr("Save Preset Failed"), error, QMessageBox::Ok);
    return;
  }

  if (olive::MainWindow != nullptr) {
    olive::MainWindow->statusBar()->showMessage(tr("Preset \"%1\" saved.").arg(name), 3000);
  }
}
