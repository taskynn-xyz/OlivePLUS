#include "variableaxesfield.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>
#include <QtMath>

#include "ui/labelslider.h"
#include "undo/undo.h"
#include "undo/undostack.h"
#include "effects/effectrow.h"

namespace {

bool axis_values_differ(const VariableFontAxis& a, const VariableFontAxis& b) {
  return a.tag != b.tag || a.name != b.name
      || !qFuzzyCompare(a.min_value + 1.0, b.min_value + 1.0)
      || !qFuzzyCompare(a.default_value + 1.0, b.default_value + 1.0)
      || !qFuzzyCompare(a.max_value + 1.0, b.max_value + 1.0);
}

bool axes_differ(const QVector<VariableFontAxis>& a, const QVector<VariableFontAxis>& b) {
  if (a.size() != b.size()) {
    return true;
  }
  for (int i = 0; i < a.size(); i++) {
    if (axis_values_differ(a.at(i), b.at(i))) {
      return true;
    }
  }
  return false;
}

double axis_value_from_map(const VariableFontAxis& axis, const QMap<QString, double>& values) {
  double value = values.contains(axis.tag) ? values.value(axis.tag) : axis.default_value;
  if (!qIsFinite(value)) {
    value = axis.default_value;
  }
  if (!qIsFinite(axis.min_value) || !qIsFinite(axis.max_value)) {
    return value;
  }
  return qBound(axis.min_value, value, axis.max_value);
}

int axis_decimal_places(const VariableFontAxis& axis) {
  const bool integral = qAbs(axis.min_value - qRound(axis.min_value)) < 0.0001
      && qAbs(axis.max_value - qRound(axis.max_value)) < 0.0001
      && qAbs(axis.default_value - qRound(axis.default_value)) < 0.0001;
  return (integral && (axis.max_value - axis.min_value) >= 10.0) ? 0 : 2;
}

}

VariableAxesWidget::VariableAxesWidget(QWidget* parent) :
  QWidget(parent),
  layout_(nullptr),
  axes_initialized_(false),
  empty_label_(nullptr)
{
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(1);
}

void VariableAxesWidget::UpdateAxes(const QVector<VariableFontAxis>& axes,
                                    const QMap<QString, double>& values) {
  if (!axes_initialized_ || axes_differ(axes, axes_)) {
    axes_initialized_ = true;
    axes_ = axes;

    while (QLayoutItem* item = layout_->takeAt(0)) {
      QWidget* old_widget = item->widget();
      if (old_widget != nullptr) {
        // The old slider can still be inside its own valueChanged signal when the
        // axes are rebuilt. Hide it now and delete it after the event returns.
        old_widget->hide();
        old_widget->deleteLater();
      }
      delete item;
    }
    sliders_.clear();
    empty_label_ = nullptr;

    if (axes_.isEmpty()) {
      empty_label_ = new QLabel(tr("No variable axes for this font"), this);
      empty_label_->setEnabled(false);
      layout_->addWidget(empty_label_);
    } else {
      for (int i = 0; i < axes_.size(); i++) {
        const VariableFontAxis axis = axes_.at(i);

        QWidget* row = new QWidget(this);
        QHBoxLayout* row_layout = new QHBoxLayout(row);
        row_layout->setContentsMargins(0, 0, 0, 0);
        row_layout->setSpacing(4);

        QLabel* name_label = new QLabel(QStringLiteral("%1 (%2)").arg(axis.name, axis.tag), row);
        const int decimals = axis_decimal_places(axis);
        name_label->setMinimumWidth(112);
        name_label->setToolTip(tr("%1 range: %2 to %3 (default %4)")
                               .arg(axis.name,
                                    QString::number(axis.min_value, 'f', decimals),
                                    QString::number(axis.max_value, 'f', decimals),
                                    QString::number(axis.default_value, 'f', decimals)));
        row_layout->addWidget(name_label, 0);

        LabelSlider* slider = new LabelSlider(row);
        slider->SetMinimum(axis.min_value);
        slider->SetMaximum(axis.max_value);
        slider->SetDecimalPlaces(decimals);
        slider->SetDefault(axis.default_value);
        slider->SetValue(axis_value_from_map(axis, values));
        slider->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        slider->setMinimumWidth(72);
        slider->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        row_layout->addWidget(slider, 1);

        const QString tag = axis.tag;
        connect(slider, &LabelSlider::valueChanged, this,
                [this, tag, slider](double value) {
                  emit axisValueChanged(tag, value, slider->IsDragging());
                });

        sliders_.insert(tag, slider);
        layout_->addWidget(row);
      }
    }
  }

  for (int i = 0; i < axes_.size(); i++) {
    const VariableFontAxis& axis = axes_.at(i);
    LabelSlider* slider = sliders_.value(axis.tag, nullptr);
    if (slider != nullptr) {
      slider->SetMinimum(axis.min_value);
      slider->SetMaximum(axis.max_value);
      slider->SetDefault(axis.default_value);
      slider->SetDecimalPlaces(axis_decimal_places(axis));
      slider->SetValue(axis_value_from_map(axis, values));
    }
  }
}

VariableAxesField::VariableAxesField(EffectRow* parent, const QString& id, FontField* font_field) :
  EffectField(parent, id, EFFECT_FIELD_STRING),
  font_field_(font_field)
{
  SetValueAt(0, QString());
}

VariableAxesField::~VariableAxesField() {
  qDeleteAll(drag_changes_);
}

QMap<QString, double> VariableAxesField::ParseValues(const QString& s) {
  QMap<QString, double> values;
  const QStringList parts = s.split(';', QString::SkipEmptyParts);
  for (int i = 0; i < parts.size(); i++) {
    const QString part = parts.at(i);
    const int equals = part.indexOf('=');
    if (equals <= 0) {
      continue;
    }
    const QString tag = part.left(equals);
    bool ok = false;
    const double value = part.mid(equals + 1).toDouble(&ok);
    if (ok && qIsFinite(value) && !tag.isEmpty()) {
      values.insert(tag, value);
    }
  }
  return values;
}

QString VariableAxesField::SerializeValues(const QMap<QString, double>& values) {
  QStringList parts;
  for (QMap<QString, double>::const_iterator it = values.constBegin();
       it != values.constEnd(); ++it) {
    if (!it.key().isEmpty()) {
      parts.append(it.key() + QLatin1Char('=') + QString::number(it.value(), 'g', 12));
    }
  }
  return parts.join(';');
}

QMap<QString, double> VariableAxesField::GetAxisValuesAt(double timecode) {
  return ParseValues(GetValueAt(timecode).toString());
}

bool VariableAxesField::HasVariationAt(double timecode) {
  if (font_field_ == nullptr) {
    return false;
  }
  const QString family = font_field_->GetFontAt(timecode);
  const QVector<VariableFontAxis> axes = olive::variablefont::AxesForFamily(family);
  if (axes.isEmpty()) {
    return false;
  }
  const QMap<QString, double> values = ParseValues(GetValueAt(timecode).toString());
  for (int i = 0; i < axes.size(); i++) {
    const VariableFontAxis& axis = axes.at(i);
    const double value = axis_value_from_map(axis, values);
    if (qAbs(value - axis.default_value) > 0.0001) {
      return true;
    }
  }
  return false;
}

QWidget* VariableAxesField::CreateWidget(QWidget* existing) {
  VariableAxesWidget* widget;
  if (existing == nullptr) {
    widget = new VariableAxesWidget();
    widget->setEnabled(IsEnabled());
  } else {
    widget = static_cast<VariableAxesWidget*>(existing);
  }

  connect(widget, SIGNAL(axisValueChanged(QString,double,bool)),
          this, SLOT(UpdateFromWidget(QString,double,bool)));
  connect(this, SIGNAL(EnabledChanged(bool)), widget, SLOT(setEnabled(bool)));

  if (existing == nullptr) {
    UpdateWidgetValue(widget, 0);
  }

  return widget;
}

void VariableAxesField::UpdateWidgetValue(QWidget* widget, double timecode) {
  if (qIsNaN(timecode)) {
    return;
  }
  VariableAxesWidget* axes_widget = static_cast<VariableAxesWidget*>(widget);
  QString family;
  if (font_field_ != nullptr) {
    family = font_field_->GetFontAt(timecode);
  }
  const QVector<VariableFontAxis> axes = olive::variablefont::AxesForFamily(family);
  axes_widget->UpdateAxes(axes, GetAxisValuesAt(timecode));
}

void VariableAxesField::UpdateFromWidget(const QString& tag, double value, bool dragging) {
  if (tag.isEmpty() || !qIsFinite(value)) {
    return;
  }
  const double now = Now();
  QMap<QString, double> values = GetAxisValuesAt(now);
  values.insert(tag, value);
  const QString serialized = SerializeValues(values);

  KeyframeDataChange* kdc = drag_changes_.value(tag, nullptr);

  if (dragging) {
    if (kdc == nullptr) {
      kdc = new KeyframeDataChange(this);
      drag_changes_.insert(tag, kdc);
    }
    SetValueAt(now, serialized);
  } else {
    if (kdc != nullptr) {
      drag_changes_.remove(tag);
    } else {
      kdc = new KeyframeDataChange(this);
    }
    SetValueAt(now, serialized);
    kdc->SetNewKeyframes();
    olive::UndoStack.push(kdc);
  }
}
