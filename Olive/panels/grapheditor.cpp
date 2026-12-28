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

#include "grapheditor.h"

#include <QVBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QComboBox>
#include <QVariant>
#include <QSignalBlocker>

#include "ui/keyframenavigator.h"
#include "ui/fluidmotion.h"
#include "ui/timelineheader.h"
#include "ui/timelinetools.h"
#include "ui/labelslider.h"
#include "ui/graphview.h"
#include "effects/effect.h"
#include "effects/keyframe.h"
#include "effects/effectfields.h"
#include "effects/effectrow.h"
#include "timeline/clip.h"
#include "rendering/renderfunctions.h"
#include "panels.h"
#include "ui/icons.h"
#include "global/debug.h"

GraphEditor::GraphEditor(QWidget* parent) :
  Panel(parent),
  view(nullptr),
  header(nullptr),
  value_bar(nullptr),
  value_fields_widget(nullptr),
  value_layout(nullptr),
  current_row_desc(nullptr),
  stats_label(nullptr),
  hint_label(nullptr),
  row(nullptr),
  keyframe_nav(nullptr),
  linear_button(nullptr),
  bezier_button(nullptr),
  hold_button(nullptr),
  easing_label(nullptr),
  easing_combobox(nullptr),
  easing_settings_widget_(nullptr),
  easing_strength_widget_(nullptr),
  easing_count_widget_(nullptr),
  easing_seed_widget_(nullptr),
  easing_steps_widget_(nullptr),
  easing_amplitude_widget_(nullptr),
  easing_decay_widget_(nullptr),
  easing_strength_slider_(nullptr),
  easing_count_slider_(nullptr),
  easing_seed_slider_(nullptr),
  easing_steps_slider_(nullptr),
  easing_amplitude_slider_(nullptr),
  easing_decay_slider_(nullptr),
  fit_all_button(nullptr),
  fit_selection_button(nullptr),
  reset_view_button(nullptr)
{
  resize(760, 500);

  QWidget* main_widget = new QWidget(this);
  QVBoxLayout* layout = new QVBoxLayout(main_widget);
  layout->setContentsMargins(6, 6, 6, 6);
  layout->setSpacing(4);
  setWidget(main_widget);

  // Context header: clip / effect / row and keyframe count
  QWidget* context_widget = new QWidget(main_widget);
  context_widget->setObjectName(QStringLiteral("graphEditorHeader"));
  QHBoxLayout* context_layout = new QHBoxLayout(context_widget);
  context_layout->setContentsMargins(10, 4, 10, 4);
  context_layout->setSpacing(8);

  current_row_desc = new QLabel(context_widget);
  current_row_desc->setObjectName(QStringLiteral("graphEditorTitle"));
  current_row_desc->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  context_layout->addWidget(current_row_desc, 1);

  stats_label = new QLabel(context_widget);
  stats_label->setObjectName(QStringLiteral("graphEditorStats"));
  stats_label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  context_layout->addWidget(stats_label);

  layout->addWidget(context_widget);

  // Toolbar
  QWidget* tool_widget = new QWidget(main_widget);
  tool_widget->setObjectName(QStringLiteral("graphEditorToolbar"));
  QHBoxLayout* tools = new QHBoxLayout(tool_widget);
  tools->setContentsMargins(0, 0, 0, 0);
  tools->setSpacing(8);

  QWidget* left_tool_widget = new QWidget(tool_widget);
  QHBoxLayout* left_tool_layout = new QHBoxLayout(left_tool_widget);
  left_tool_layout->setContentsMargins(0, 0, 0, 0);
  left_tool_layout->setSpacing(4);

  keyframe_nav = new KeyframeNavigator(nullptr, false);
  keyframe_nav->enable_keyframes(true);
  keyframe_nav->enable_keyframe_toggle(false);
  left_tool_layout->addWidget(keyframe_nav);
  left_tool_layout->addStretch();

  QWidget* center_tool_widget = new QWidget(tool_widget);
  QHBoxLayout* center_tool_layout = new QHBoxLayout(center_tool_widget);
  center_tool_layout->setContentsMargins(0, 0, 0, 0);
  center_tool_layout->setSpacing(4);

  linear_button = new QPushButton(center_tool_widget);
  linear_button->setProperty("type", EFFECT_KEYFRAME_LINEAR);
  linear_button->setCheckable(true);
  bezier_button = new QPushButton(center_tool_widget);
  bezier_button->setProperty("type", EFFECT_KEYFRAME_BEZIER);
  bezier_button->setCheckable(true);
  hold_button = new QPushButton(center_tool_widget);
  hold_button->setProperty("type", EFFECT_KEYFRAME_HOLD);
  hold_button->setCheckable(true);

  easing_label = new QLabel(center_tool_widget);
  easing_combobox = new QComboBox(center_tool_widget);
  easing_combobox->setSizeAdjustPolicy(QComboBox::AdjustToContents);

  center_tool_layout->addWidget(linear_button);
  center_tool_layout->addWidget(bezier_button);
  center_tool_layout->addWidget(hold_button);
  center_tool_layout->addWidget(easing_label);
  center_tool_layout->addWidget(easing_combobox);

  easing_settings_widget_ = new QWidget(tool_widget);
  easing_settings_widget_->setObjectName(QStringLiteral("graphEasingSettings"));
  QHBoxLayout* easing_settings_layout = new QHBoxLayout(easing_settings_widget_);
  easing_settings_layout->setContentsMargins(4, 0, 4, 0);
  easing_settings_layout->setSpacing(8);

  auto create_easing_control = [this, easing_settings_layout](const QString& title,
                                                                        const QString& name,
                                                                        double minimum,
                                                                        double maximum,
                                                                        double default_value,
                                                                        int decimals) {
    QWidget* container = new QWidget(easing_settings_widget_);
    QHBoxLayout* control_layout = new QHBoxLayout(container);
    control_layout->setContentsMargins(0, 0, 0, 0);
    control_layout->setSpacing(3);
    QLabel* label = new QLabel(title, container);
    label->setObjectName(name + QStringLiteral("Label"));
    LabelSlider* slider = new LabelSlider(container);
    slider->setObjectName(name);
    slider->SetMinimum(minimum);
    slider->SetMaximum(maximum);
    slider->SetDefault(default_value);
    slider->SetValue(default_value);
    slider->SetDecimalPlaces(decimals);
    slider->setToolTip(title);
    control_layout->addWidget(label);
    control_layout->addWidget(slider);
    easing_settings_layout->addWidget(container);
    container->setVisible(false);
    return qMakePair(container, slider);
  };

  const QPair<QWidget*, LabelSlider*> strength_control = create_easing_control(
        tr("Strength"), QStringLiteral("graphEasingStrength"), 0.0, 2.0, 0.35, 2);
  easing_strength_widget_ = strength_control.first;
  easing_strength_slider_ = strength_control.second;
  const QPair<QWidget*, LabelSlider*> count_control = create_easing_control(
        tr("Count"), QStringLiteral("graphEasingCount"), 1.0, 32.0, 4.0, 0);
  easing_count_widget_ = count_control.first;
  easing_count_slider_ = count_control.second;
  const QPair<QWidget*, LabelSlider*> seed_control = create_easing_control(
        tr("Seed"), QStringLiteral("graphEasingSeed"), 0.0, 9999.0, 0.0, 0);
  easing_seed_widget_ = seed_control.first;
  easing_seed_slider_ = seed_control.second;
  const QPair<QWidget*, LabelSlider*> steps_control = create_easing_control(
        tr("Steps"), QStringLiteral("graphEasingSteps"), 2.0, 64.0, 8.0, 0);
  easing_steps_widget_ = steps_control.first;
  easing_steps_slider_ = steps_control.second;
  const QPair<QWidget*, LabelSlider*> amplitude_control = create_easing_control(
        tr("Amplitude"), QStringLiteral("graphEasingAmplitude"), 0.0, kEasingAmplitudeMax, 1.0, 2);
  easing_amplitude_widget_ = amplitude_control.first;
  easing_amplitude_slider_ = amplitude_control.second;
  const QPair<QWidget*, LabelSlider*> decay_control = create_easing_control(
        tr("Decay"), QStringLiteral("graphEasingDecay"), 0.0, kEasingDecayMax, 0.75, 2);
  easing_decay_widget_ = decay_control.first;
  easing_decay_slider_ = decay_control.second;
  easing_settings_widget_->setVisible(false);

  QWidget* right_tool_widget = new QWidget(tool_widget);
  QHBoxLayout* right_tool_layout = new QHBoxLayout(right_tool_widget);
  right_tool_layout->setContentsMargins(0, 0, 0, 0);
  right_tool_layout->setSpacing(4);

  fit_selection_button = new QPushButton(right_tool_widget);
  fit_selection_button->setObjectName(QStringLiteral("graphEditorViewButton"));
  fit_all_button = new QPushButton(right_tool_widget);
  fit_all_button->setObjectName(QStringLiteral("graphEditorViewButton"));
  reset_view_button = new QPushButton(right_tool_widget);
  reset_view_button->setObjectName(QStringLiteral("graphEditorViewButton"));
  right_tool_layout->addWidget(fit_selection_button);
  right_tool_layout->addWidget(fit_all_button);
  right_tool_layout->addWidget(reset_view_button);

  tools->addWidget(left_tool_widget);
  tools->addStretch(1);
  tools->addWidget(center_tool_widget);
  tools->addStretch(1);
  tools->addWidget(right_tool_widget);
  layout->addWidget(tool_widget);
  layout->addWidget(easing_settings_widget_);

  // Timeline header + graph
  QWidget* central_widget = new QWidget(main_widget);
  QVBoxLayout* central_layout = new QVBoxLayout(central_widget);
  central_layout->setSpacing(0);
  central_layout->setContentsMargins(0, 0, 0, 0);
  header = new TimelineHeader(central_widget);
  header->viewer = panel_sequence_viewer;
  central_layout->addWidget(header);
  view = new GraphView(central_widget);
  central_layout->addWidget(view, 1);
  layout->addWidget(central_widget, 1);
  connect(header, &TimelineHeader::wheel_zoom, this, [this](double factor, int) {
    view->zoom_by(factor);
  });

  // Visible curve controls and value sliders
  value_bar = new QWidget(main_widget);
  value_bar->setObjectName(QStringLiteral("graphEditorValues"));
  QHBoxLayout* values = new QHBoxLayout(value_bar);
  values->setContentsMargins(8, 4, 8, 4);
  values->setSpacing(8);
  values->addStretch(1);

  value_fields_widget = new QWidget(value_bar);
  value_layout = new QHBoxLayout(value_fields_widget);
  value_layout->setContentsMargins(0, 0, 0, 0);
  value_layout->setSpacing(12);
  values->addWidget(value_fields_widget);
  values->addStretch(1);
  layout->addWidget(value_bar);

  hint_label = new QLabel(main_widget);
  hint_label->setObjectName(QStringLiteral("graphEditorHint"));
  hint_label->setAlignment(Qt::AlignCenter);
  hint_label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  layout->addWidget(hint_label);

  value_bar->setVisible(false);
  hint_label->setVisible(false);

  connect(view, SIGNAL(zoom_changed(double, double)), header, SLOT(update_zoom(double)));
  connect(view, SIGNAL(x_scroll_changed(int)), header, SLOT(set_scroll(int)));
  connect(view, SIGNAL(selection_changed(bool, int)), this, SLOT(set_key_button_enabled(bool, int)));
  connect(view, SIGNAL(selection_changed(bool, int)), this, SLOT(update_stats()));

  connect(linear_button, SIGNAL(clicked(bool)), this, SLOT(set_keyframe_type()));
  connect(bezier_button, SIGNAL(clicked(bool)), this, SLOT(set_keyframe_type()));
  connect(hold_button, SIGNAL(clicked(bool)), this, SLOT(set_keyframe_type()));
  connect(easing_combobox, SIGNAL(activated(int)), this, SLOT(apply_easing()));
  connect(easing_strength_slider_, SIGNAL(valueChanged(double)), this, SLOT(set_easing_parameter(double)));
  connect(easing_count_slider_, SIGNAL(valueChanged(double)), this, SLOT(set_easing_parameter(double)));
  connect(easing_seed_slider_, SIGNAL(valueChanged(double)), this, SLOT(set_easing_parameter(double)));
  connect(easing_steps_slider_, SIGNAL(valueChanged(double)), this, SLOT(set_easing_parameter(double)));
  connect(easing_amplitude_slider_, SIGNAL(valueChanged(double)), this, SLOT(set_easing_parameter(double)));
  connect(easing_decay_slider_, SIGNAL(valueChanged(double)), this, SLOT(set_easing_parameter(double)));
  connect(view, SIGNAL(selection_changed(bool, int)), this, SLOT(update_easing_controls()));
  connect(easing_combobox, SIGNAL(activated(int)), this, SLOT(update_easing_controls()));
  connect(fit_all_button, SIGNAL(clicked(bool)), this, SLOT(fit_all()));
  connect(fit_selection_button, SIGNAL(clicked(bool)), this, SLOT(fit_selection()));
  connect(reset_view_button, SIGNAL(clicked(bool)), this, SLOT(reset_view()));

  Retranslate();
  set_key_button_enabled(false, -1);
  keyframe_nav->setEnabled(false);
  update_stats();
}

EffectRow *GraphEditor::get_row()
{
  return row;
}

void GraphEditor::Retranslate() {
  setWindowTitle(tr("Graph Editor"));

  linear_button->setText(tr("Linear"));
  linear_button->setToolTip(tr("Linear interpolation between keyframes"));
  bezier_button->setText(tr("Bezier"));
  bezier_button->setToolTip(tr("Smooth curve with editable handles"));
  hold_button->setText(tr("Hold"));
  hold_button->setToolTip(tr("Hold the value until the next keyframe"));
  easing_label->setText(tr("Easing:"));
  const int easing_index = easing_combobox->currentIndex();
  easing_combobox->clear();
  easing_combobox->addItem(tr("Ease In/Out"), int(KEYFRAME_EASING_IN_OUT));
  easing_combobox->addItem(tr("Sharp In/Out"), int(KEYFRAME_EASING_SHARP_IN_OUT));
  easing_combobox->addItem(tr("Ease In"), int(KEYFRAME_EASING_IN));
  easing_combobox->addItem(tr("Ease Out"), int(KEYFRAME_EASING_OUT));
  easing_combobox->addItem(tr("Elastic"), int(KEYFRAME_EASING_ELASTIC));
  easing_combobox->addItem(tr("Bounce"), int(KEYFRAME_EASING_BOUNCE));
  easing_combobox->addItem(tr("Random"), int(KEYFRAME_EASING_RANDOM));
  easing_combobox->addItem(tr("Step"), int(KEYFRAME_EASING_STEP));
  easing_combobox->setCurrentIndex(easing_index >= 0 ? easing_index : 0);
  easing_combobox->setAccessibleName(tr("Easing"));
  easing_combobox->setToolTip(tr("Apply an easing preset to the selected keyframes"));
  if (easing_strength_widget_ != nullptr) {
    easing_strength_widget_->findChild<QLabel*>(QStringLiteral("graphEasingStrengthLabel"))->setText(tr("Strength"));
    easing_count_widget_->findChild<QLabel*>(QStringLiteral("graphEasingCountLabel"))->setText(tr("Count"));
    easing_seed_widget_->findChild<QLabel*>(QStringLiteral("graphEasingSeedLabel"))->setText(tr("Seed"));
    easing_steps_widget_->findChild<QLabel*>(QStringLiteral("graphEasingStepsLabel"))->setText(tr("Steps"));
    easing_amplitude_widget_->findChild<QLabel*>(QStringLiteral("graphEasingAmplitudeLabel"))->setText(tr("Amplitude"));
    easing_decay_widget_->findChild<QLabel*>(QStringLiteral("graphEasingDecayLabel"))->setText(tr("Decay"));
  }

  fit_selection_button->setText(tr("Fit Selection"));
  fit_selection_button->setToolTip(tr("Fit selected keyframes in the view (1)"));
  fit_all_button->setText(tr("Fit All"));
  fit_all_button->setToolTip(tr("Fit all curves in the view (0)"));
  reset_view_button->setText(tr("Reset View"));
  reset_view_button->setToolTip(tr("Reset zoom and scroll to 1:1 (R)"));

  hint_label->setText(tr("Click a curve to add a key. Drag keys or handles. Middle-drag pans. Ctrl+wheel zooms."));

  if (row == nullptr) {
    current_row_desc->setText(tr("No keyframed property selected"));
  }
}

void GraphEditor::update_panel() {
  if (isVisible()) {
    if (row != nullptr) {
      int slider_index = 0;
      for (int i=0;i<row->FieldCount();i++) {
        EffectField* field = row->Field(i);
        if (field->type() == EffectField::EFFECT_FIELD_DOUBLE) {
          if (slider_index < field_sliders_.size()) {
            field->UpdateWidgetValue(field_sliders_.at(slider_index), field->Now());
          }
          slider_index++;
        }
      }
    }

    header->update();
    view->update();
  }
  update_stats();
}

void GraphEditor::set_row(EffectRow *r) {
  for (int i=0;i<field_widgets_.size();i++) {
    delete field_widgets_.at(i);
  }
  field_widgets_.clear();
  field_sliders_.clear();
  field_enable_buttons.clear();

  if (row != nullptr) {
    // clear old row connections
    disconnect(keyframe_nav, SIGNAL(goto_previous_key()), row, SLOT(GoToPreviousKeyframe()));
    disconnect(keyframe_nav, SIGNAL(toggle_key()), row, SLOT(ToggleKeyframe()));
    disconnect(keyframe_nav, SIGNAL(goto_next_key()), row, SLOT(GoToNextKeyframe()));
  }

  bool found_vals = false;

  if (r != nullptr && r->IsKeyframing()) {
    for (int i=0;i<r->FieldCount();i++) {
      EffectField* field = r->Field(i);
      if (field->type() == EffectField::EFFECT_FIELD_DOUBLE) {
        QWidget* field_widget = new QWidget(value_fields_widget);
        QHBoxLayout* field_layout = new QHBoxLayout(field_widget);
        field_layout->setContentsMargins(0, 0, 0, 0);
        field_layout->setSpacing(4);

        QPushButton* slider_button = new QPushButton(field_widget);
        slider_button->setObjectName(QStringLiteral("graphCurveToggle"));
        slider_button->setCheckable(true);
        slider_button->setChecked(field->IsEnabled());
        slider_button->setIcon(olive::icon::CreateIconFromSVG(":/icons/record.svg", false));
        slider_button->setIconSize(QSize(12, 12));
        slider_button->setProperty("field", i);
        slider_button->setToolTip(tr("Show or hide this curve"));
        connect(slider_button, SIGNAL(toggled(bool)), this, SLOT(set_field_visibility(bool)));

        LabelSlider* slider = static_cast<LabelSlider*>(field->CreateWidget());
        slider->SetColor(get_curve_color(i, r->FieldCount()).name());
        slider->SetDecimalPlaces(2);
        slider->setToolTip(tr("Drag to edit %1").arg(r->name()));
        field->UpdateWidgetValue(slider, field->Now());

        field_layout->addWidget(slider_button);
        field_layout->addWidget(slider);

        field_enable_buttons.append(slider_button);
        field_sliders_.append(slider);
        field_widgets_.append(field_widget);
        value_layout->addWidget(field_widget);

        found_vals = true;
      }
    }
  }

  if (found_vals) {
    row = r;
    Clip* clip = row->GetParentEffect()->parent_clip;
    const QString clip_name = (clip != nullptr && !clip->name().isEmpty()) ? clip->name() : tr("Clip");
    const QString effect_name = (row->GetParentEffect()->meta != nullptr)
        ? row->GetParentEffect()->meta->name : tr("Effect");
    const QString description = QStringLiteral("%1  /  %2  /  %3")
        .arg(clip_name, effect_name, row->name());
    current_row_desc->setText(description);
    current_row_desc->setToolTip(description);
    header->set_visible_in(clip != nullptr ? clip->timeline_in() : 0);

    connect(keyframe_nav, SIGNAL(goto_previous_key()), row, SLOT(GoToPreviousKeyframe()));
    connect(keyframe_nav, SIGNAL(toggle_key()), row, SLOT(ToggleKeyframe()));
    connect(keyframe_nav, SIGNAL(goto_next_key()), row, SLOT(GoToNextKeyframe()));

    olive::ui::FluidMotion::Show(value_bar);
    olive::ui::FluidMotion::Show(hint_label);
    keyframe_nav->setEnabled(true);
  } else {
    row = nullptr;
    current_row_desc->setText(tr("No keyframed property selected"));
    current_row_desc->setToolTip(QString());
    olive::ui::FluidMotion::Hide(value_bar);
    olive::ui::FluidMotion::Hide(hint_label);
    keyframe_nav->setEnabled(false);
    set_key_button_enabled(false, -1);
  }
  view->set_row(row);
  update_easing_controls();
  update_stats();
  update_panel();
}

bool GraphEditor::view_is_focused() {
  return view->hasFocus() || header->hasFocus();
}

bool GraphEditor::view_is_under_mouse() {
  return view->underMouse() || header->underMouse();
}

void GraphEditor::delete_selected_keys() {
  view->delete_selected_keys();
}

void GraphEditor::copy_selected_keys(bool cut) {
  view->copy_selected_keys(cut);
}

void GraphEditor::paste_keyframes() {
  view->paste_keyframes();
}

void GraphEditor::select_all() {
  view->select_all();
}

void GraphEditor::zoom_in() {
  view->zoom_in();
}

void GraphEditor::zoom_out() {
  view->zoom_out();
}

void GraphEditor::set_key_button_enabled(bool e, int type) {
  linear_button->setEnabled(e);
  linear_button->setChecked(e && type == EFFECT_KEYFRAME_LINEAR);
  bezier_button->setEnabled(e);
  bezier_button->setChecked(e && type == EFFECT_KEYFRAME_BEZIER);
  hold_button->setEnabled(e);
  hold_button->setChecked(e && type == EFFECT_KEYFRAME_HOLD);
  easing_label->setEnabled(e);
  easing_combobox->setEnabled(e);
}

void GraphEditor::set_keyframe_type() {
  linear_button->setChecked(linear_button == sender());
  bezier_button->setChecked(bezier_button == sender());
  hold_button->setChecked(hold_button == sender());
  view->set_selected_keyframe_type(sender()->property("type").toInt());
}

void GraphEditor::apply_easing() {
  view->apply_easing(easing_combobox->currentData().toInt());
  update_easing_controls();
}

void GraphEditor::update_easing_controls() {
  if (easing_strength_widget_ == nullptr) {
    return;
  }

  int easing = KEYFRAME_EASING_LINEAR;
  double strength = 0.35;
  int count = 4;
  int seed = 0;
  int step_size = 8;
  double amplitude = 1.0;
  double decay = 0.75;
  const bool single_key = view->selected_keyframe_count() == 1
      && view->selected_easing_settings(easing, strength, count, seed, step_size, amplitude, decay);
  if (single_key) {
    const int easing_index = easing_combobox->findData(easing);
    if (easing_index >= 0 && easing_combobox->currentIndex() != easing_index) {
      QSignalBlocker blocker(easing_combobox);
      easing_combobox->setCurrentIndex(easing_index);
    }
  }

  const bool selected_easing = single_key && easing_combobox->currentIndex() >= 0
      && easing == easing_combobox->currentData().toInt();
  const bool elastic_or_bounce = selected_easing
      && (easing == KEYFRAME_EASING_ELASTIC || easing == KEYFRAME_EASING_BOUNCE);
  const bool random = selected_easing && easing == KEYFRAME_EASING_RANDOM;
  const bool step = selected_easing && easing == KEYFRAME_EASING_STEP;

  easing_amplitude_widget_->setVisible(elastic_or_bounce);
  easing_decay_widget_->setVisible(elastic_or_bounce);
  easing_strength_widget_->setVisible(random);
  easing_count_widget_->setVisible(random);
  easing_seed_widget_->setVisible(random);
  easing_steps_widget_->setVisible(step);
  easing_settings_widget_->setVisible(elastic_or_bounce || random || step);

  QSignalBlocker strength_blocker(easing_strength_slider_);
  QSignalBlocker count_blocker(easing_count_slider_);
  QSignalBlocker seed_blocker(easing_seed_slider_);
  QSignalBlocker steps_blocker(easing_steps_slider_);
  QSignalBlocker amplitude_blocker(easing_amplitude_slider_);
  QSignalBlocker decay_blocker(easing_decay_slider_);
  easing_strength_slider_->SetValue(strength);
  easing_count_slider_->SetValue(count);
  easing_seed_slider_->SetValue(seed);
  easing_steps_slider_->SetValue(step_size);
  easing_amplitude_slider_->SetValue(amplitude);
  easing_decay_slider_->SetValue(decay);
}

void GraphEditor::set_easing_parameter(double value) {
  QObject* source = sender();
  int parameter = -1;
  if (source == easing_strength_slider_) {
    parameter = 0;
  } else if (source == easing_count_slider_) {
    parameter = 1;
  } else if (source == easing_seed_slider_) {
    parameter = 2;
  } else if (source == easing_steps_slider_) {
    parameter = 3;
  } else if (source == easing_amplitude_slider_) {
    parameter = 4;
  } else if (source == easing_decay_slider_) {
    parameter = 5;
  }
  if (parameter >= 0) {
    view->set_selected_easing_parameter(parameter, value);
    update_easing_controls();
  }
}

void GraphEditor::set_field_visibility(bool b) {
  const int field_index = sender()->property("field").toInt();
  view->set_field_visibility(field_index, b);
}

void GraphEditor::update_stats() {
  if (row != nullptr && view != nullptr) {
    const int total = view->total_keyframe_count();
    const int selected = view->selected_keyframe_count();
    QString text;
    if (total == 0) {
      text = tr("No keyframes");
    } else if (total == 1) {
      text = tr("1 keyframe");
    } else {
      text = tr("%1 keyframes").arg(total);
    }
    if (selected > 0) {
      text += QStringLiteral("  |  ") + tr("%1 selected").arg(selected);
    }
    stats_label->setText(text);
    fit_selection_button->setEnabled(view->has_selection());
    fit_all_button->setEnabled(true);
    reset_view_button->setEnabled(true);
  } else {
    stats_label->clear();
    fit_selection_button->setEnabled(false);
    fit_all_button->setEnabled(false);
    reset_view_button->setEnabled(false);
  }
}

void GraphEditor::fit_all() {
  view->set_view_to_all();
}

void GraphEditor::fit_selection() {
  view->set_view_to_selection();
}

void GraphEditor::reset_view() {
  view->reset_view();
}
