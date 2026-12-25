#include "maskpathfield.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QtMath>

#include "undo/undo.h"
#include "undo/undostack.h"
#include "effects/effectrow.h"

MaskPathField::MaskPathField(EffectRow* parent, const QString& id) :
  EffectField(parent, id, EFFECT_FIELD_STRING)
{
  SetValueAt(0, Serialize(DefaultPoints()));
}

QVector<MaskBezierPoint> MaskPathField::DefaultPoints() {
  // Close ellipse approximation with four cubic segments. The points go clockwise starting at the
  // top, so dragging any anchor or handle gives a predictable closed mask.
  const double cx = 0.5;
  const double cy = 0.5;
  const double rx = 0.26;
  const double ry = 0.26;
  const double kappa = 0.5522847498;

  QVector<MaskBezierPoint> points;
  for (int i = 0; i < 4; i++) {
    const double angle = (-M_PI / 2.0) + (double(i) * M_PI / 2.0);
    const double px = cx + rx * qCos(angle);
    const double py = cy + ry * qSin(angle);
    const double tx = -rx * qSin(angle) * kappa;
    const double ty = ry * qCos(angle) * kappa;

    MaskBezierPoint p;
    p.x = px;
    p.y = py;
    p.in_x = px - tx;
    p.in_y = py - ty;
    p.out_x = px + tx;
    p.out_y = py + ty;
    points.append(p);
  }
  return points;
}

QString MaskPathField::Serialize(const QVector<MaskBezierPoint>& points) {
  QStringList records;
  for (int i = 0; i < points.size(); i++) {
    const MaskBezierPoint& p = points.at(i);
    QStringList values;
    values << QString::number(p.x, 'g', 10)
           << QString::number(p.y, 'g', 10)
           << QString::number(p.in_x, 'g', 10)
           << QString::number(p.in_y, 'g', 10)
           << QString::number(p.out_x, 'g', 10)
           << QString::number(p.out_y, 'g', 10);
    records.append(values.join(','));
  }
  return records.join(';');
}

QVector<MaskBezierPoint> MaskPathField::Parse(const QString& s) {
  QVector<MaskBezierPoint> points;
  const QStringList records = s.split(';', QString::SkipEmptyParts);
  for (int i = 0; i < records.size(); i++) {
    const QStringList values = records.at(i).split(',');
    if (values.size() < 6) {
      continue;
    }
    bool ok[6] = { false, false, false, false, false, false };
    MaskBezierPoint p;
    p.x = values.at(0).toDouble(&ok[0]);
    p.y = values.at(1).toDouble(&ok[1]);
    p.in_x = values.at(2).toDouble(&ok[2]);
    p.in_y = values.at(3).toDouble(&ok[3]);
    p.out_x = values.at(4).toDouble(&ok[4]);
    p.out_y = values.at(5).toDouble(&ok[5]);
    if (ok[0] && ok[1] && ok[2] && ok[3] && ok[4] && ok[5]
        && qIsFinite(p.x) && qIsFinite(p.y)
        && qIsFinite(p.in_x) && qIsFinite(p.in_y)
        && qIsFinite(p.out_x) && qIsFinite(p.out_y)) {
      points.append(p);
    }
  }
  return points;
}

QVector<MaskBezierPoint> MaskPathField::GetPointsAt(double timecode) {
  const QVector<MaskBezierPoint> points = Parse(GetValueAt(timecode).toString());
  return points.isEmpty() ? DefaultPoints() : points;
}

void MaskPathField::SetPointsAt(double timecode, const QVector<MaskBezierPoint>& points) {
  SetValueAt(timecode, Serialize(points));
}

QWidget* MaskPathField::CreateWidget(QWidget* existing) {
  QWidget* widget;
  QPushButton* reset_button;
  QPushButton* add_button;

  if (existing == nullptr) {
    widget = new QWidget();
    QHBoxLayout* layout = new QHBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    QLabel* hint = new QLabel(tr("Bezier path: drag points in the viewer"), widget);
    layout->addWidget(hint, 1);

    add_button = new QPushButton(tr("Add Point"), widget);
    add_button->setObjectName(QStringLiteral("maskAddPointButton"));
    add_button->setToolTip(tr("Add a point to the closing path segment"));
    layout->addWidget(add_button);

    reset_button = new QPushButton(tr("Reset"), widget);
    reset_button->setObjectName(QStringLiteral("maskResetPathButton"));
    reset_button->setToolTip(tr("Reset the path to the default ellipse"));
    layout->addWidget(reset_button);

    widget->setEnabled(IsEnabled());
  } else {
    widget = static_cast<QWidget*>(existing);
    add_button = widget->findChild<QPushButton*>(QStringLiteral("maskAddPointButton"));
    reset_button = widget->findChild<QPushButton*>(QStringLiteral("maskResetPathButton"));
  }

  if (add_button != nullptr) {
    connect(add_button, SIGNAL(clicked()), this, SLOT(add_point()));
  }
  if (reset_button != nullptr) {
    connect(reset_button, SIGNAL(clicked()), this, SLOT(reset_path()));
  }
  connect(this, SIGNAL(EnabledChanged(bool)), widget, SLOT(setEnabled(bool)));

  return widget;
}

void MaskPathField::UpdateWidgetValue(QWidget*, double) {}

void MaskPathField::reset_path() {
  emit PathEdited();
  KeyframeDataChange* kdc = new KeyframeDataChange(this);
  SetPointsAt(Now(), DefaultPoints());
  kdc->SetNewKeyframes();
  olive::UndoStack.push(kdc);
}

void MaskPathField::add_point() {
  QVector<MaskBezierPoint> points = GetPointsAt(Now());
  if (points.size() >= 32) {
    return;
  }
  emit PathEdited();

  if (points.isEmpty()) {
    points = DefaultPoints();
  } else {
    // Split the closing segment (last point -> first point) at its midpoint using de Casteljau,
    // which keeps the curve shape unchanged when the new anchor and handles are inserted.
    const MaskBezierPoint& last = points.last();
    const MaskBezierPoint& first = points.first();

    const double p0x = last.x, p0y = last.y;
    const double p1x = last.out_x, p1y = last.out_y;
    const double p2x = first.in_x, p2y = first.in_y;
    const double p3x = first.x, p3y = first.y;

    const double q0x = (p0x + p1x) * 0.5;
    const double q0y = (p0y + p1y) * 0.5;
    const double q1x = (p1x + p2x) * 0.5;
    const double q1y = (p1y + p2y) * 0.5;
    const double q2x = (p2x + p3x) * 0.5;
    const double q2y = (p2y + p3y) * 0.5;

    const double r0x = (q0x + q1x) * 0.5;
    const double r0y = (q0y + q1y) * 0.5;
    const double r1x = (q1x + q2x) * 0.5;
    const double r1y = (q1y + q2y) * 0.5;

    MaskBezierPoint inserted;
    inserted.x = (r0x + r1x) * 0.5;
    inserted.y = (r0y + r1y) * 0.5;
    inserted.in_x = r0x;
    inserted.in_y = r0y;
    inserted.out_x = r1x;
    inserted.out_y = r1y;

    points.last().out_x = q0x;
    points.last().out_y = q0y;
    points.first().in_x = q2x;
    points.first().in_y = q2y;
    points.append(inserted);
  }

  KeyframeDataChange* kdc = new KeyframeDataChange(this);
  SetPointsAt(Now(), points);
  kdc->SetNewKeyframes();
  olive::UndoStack.push(kdc);
}
