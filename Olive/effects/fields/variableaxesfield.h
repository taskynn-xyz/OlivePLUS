#ifndef VARIABLEAXESFIELD_H
#define VARIABLEAXESFIELD_H

#include "fontfield.h"
#include "../variablefont.h"

#include <QHash>
#include <QMap>
#include <QVector>
#include <QWidget>

class QLabel;
class QVBoxLayout;
class LabelSlider;
class KeyframeDataChange;

/**
 * @brief Widget for editing variable font axes
 *
 * Shows one slider per axis of the selected font. The field rebuilds the sliders whenever the
 * selected font's axes change.
 */
class VariableAxesWidget : public QWidget {
  Q_OBJECT
public:
  explicit VariableAxesWidget(QWidget* parent = nullptr);

  void UpdateAxes(const QVector<VariableFontAxis>& axes, const QMap<QString, double>& values);

signals:
  void axisValueChanged(const QString& tag, double value, bool dragging);

private:
  QVBoxLayout* layout_;
  QVector<VariableFontAxis> axes_;
  bool axes_initialized_;
  QHash<QString, LabelSlider*> sliders_;
  QLabel* empty_label_;
};

/**
 * @brief EffectField for variable font axis values
 *
 * The value is stored as a string of "tag=value" pairs, e.g. "wght=700;wdth=100". The field is
 * not keyframable, but undo/redo works through KeyframeDataChange like the other fields.
 */
class VariableAxesField : public EffectField {
  Q_OBJECT
public:
  VariableAxesField(EffectRow* parent, const QString& id, FontField* font_field);
  ~VariableAxesField();

  QMap<QString, double> GetAxisValuesAt(double timecode);
  bool HasVariationAt(double timecode);

  virtual QWidget* CreateWidget(QWidget* existing = nullptr) override;
  virtual void UpdateWidgetValue(QWidget* widget, double timecode) override;

  static QMap<QString, double> ParseValues(const QString& s);
  static QString SerializeValues(const QMap<QString, double>& values);

private:
  FontField* font_field_;
  QHash<QString, KeyframeDataChange*> drag_changes_;

private slots:
  void UpdateFromWidget(const QString& tag, double value, bool dragging);
};

#endif // VARIABLEAXESFIELD_H
