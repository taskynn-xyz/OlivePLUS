#ifndef VARIABLEFONT_H
#define VARIABLEFONT_H

#include <QMap>
#include <QPainterPath>
#include <QString>
#include <QVector>

struct VariableFontAxis {
  QString tag;
  QString name;
  double min_value;
  double default_value;
  double max_value;
};

namespace olive {
namespace variablefont {

/**
 * @brief Get the variable axes of a font family
 *
 * Returns an empty list for fonts without variation axes (or fonts that are not installed).
 * The result is cached, so repeated calls are cheap.
 */
QVector<VariableFontAxis> AxesForFamily(const QString& family);

/**
 * @brief Get the font file that provides the variable version of a family
 *
 * Returns an empty string when no variable font file is found.
 */
QString FontFileForFamily(const QString& family);

/**
 * @brief Renders text outlines from a variable font with specific axis coordinates
 *
 * Qt 5's public font API cannot set variation axes, so this uses FreeType directly for the glyph
 * outlines. A renderer object keeps its FreeType face open between calls, so reusing it across
 * frames avoids reopening the font file every time.
 */
class Renderer {
public:
  Renderer();
  ~Renderer();

  /**
   * @brief Load a font family with axis values, at a pixel size
   *
   * Axis values that are missing from the map (or unknown to the font) use the axis default and
   * are clamped to the axis range.
   */
  bool Load(const QString& family, double pixel_size, const QMap<QString, double>& axis_values);

  bool IsValid() const;

  double Ascent() const;
  double Descent() const;
  double Height() const;

  double Advance(const QString& text, double tracking = 0.0);

  /**
   * @brief Build the outline path of a string at a given pen position and baseline
   *
   * tracking adds extra space between adjacent characters, in the same units as the glyph
   * advances.
   */
  QPainterPath PathForText(const QString& text, double x, double baseline_y, double tracking = 0.0);

private:
  class Private;
  Private* d_;

  Renderer(const Renderer&);
  Renderer& operator=(const Renderer&);
};

}
}

#endif // VARIABLEFONT_H
