#ifndef MASKPATHFIELD_H
#define MASKPATHFIELD_H

#include "../effectfield.h"

#include <QVector>

/**
 * @brief One point of a closed cubic Bezier mask path
 *
 * Coordinates are normalized to the clip frame: 0..1 across the width and height, with (0,0) at
 * the top left. Each point has an incoming and outgoing handle (absolute normalized coordinates)
 * used as the control points of the two adjacent curve segments.
 */
struct MaskBezierPoint {
  double x, y;
  double in_x, in_y;
  double out_x, out_y;
};

/**
 * @brief EffectField storing a closed Bezier mask path
 *
 * The value is a string of point records so it saves and loads with normal effect fields and can
 * be keyframed. The widget offers Reset and Add Point buttons; the path itself is edited in the
 * viewer with the mask gizmo.
 */
class MaskPathField : public EffectField {
  Q_OBJECT
public:
  MaskPathField(EffectRow* parent, const QString& id);

  QVector<MaskBezierPoint> GetPointsAt(double timecode);
  void SetPointsAt(double timecode, const QVector<MaskBezierPoint>& points);

  static QVector<MaskBezierPoint> DefaultPoints();
  static QString Serialize(const QVector<MaskBezierPoint>& points);
  static QVector<MaskBezierPoint> Parse(const QString& s);

  virtual QWidget* CreateWidget(QWidget* existing = nullptr) override;
  virtual void UpdateWidgetValue(QWidget* widget, double timecode) override;

signals:
  void PathEdited();

private slots:
  void reset_path();
  void add_point();
};

#endif // MASKPATHFIELD_H
