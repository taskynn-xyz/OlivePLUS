#include "titleeffect.h"

#include <QFont>
#include <QFontInfo>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTransform>
#include <QtMath>

#include "textrender.h"
#include "effects/fields/variableaxesfield.h"

namespace {

QStringList SplitTitleParagraphs(const QString& text) {
  QStringList paragraphs;
  QString current;
  for (int i = 0; i < text.size(); i++) {
    const QChar c = text.at(i);
    if (c == '\n' || c == QChar(0x2028)) {
      paragraphs.append(current);
      current.clear();
    } else {
      current.append(c);
    }
  }
  paragraphs.append(current);
  return paragraphs;
}

QStringList WrapTitleLine(const QString& text, olive::variablefont::Renderer& renderer,
                          double max_width) {
  QStringList lines;
  if (!qIsFinite(max_width) || max_width <= 0.0) {
    lines.append(text);
    return lines;
  }
  QString remaining = text;

  while (!remaining.isEmpty()) {
    if (renderer.Advance(remaining) <= max_width) {
      lines.append(remaining);
      break;
    }

    int last_space = -1;
    for (int i = 1; i < remaining.size(); i++) {
      if (remaining.at(i) == ' ') {
        if (renderer.Advance(remaining.left(i)) > max_width) {
          break;
        }
        last_space = i;
      }
    }

    if (last_space <= 0) {
      // No usable space: keep the word on one line even if it overflows.
      lines.append(remaining);
      break;
    }

    lines.append(remaining.left(last_space));
    remaining = remaining.mid(last_space + 1);
  }

  if (lines.isEmpty()) {
    lines.append(QString());
  }
  return lines;
}

}

TitleEffect::TitleEffect(Clip* c, const EffectMeta* em) : RichTextEffect(c, em) {
  // Appended after the rows the Rich Text effect creates (text, layout, gradient, outline, shadow).
  EffectRow* font_row = new EffectRow(this, tr("Font"));
  font_field = new FontField(font_row, "font");
  font_field->SetColumnSpan(2);

  EffectRow* size_row = new EffectRow(this, tr("Size"));
  size_field = new DoubleField(size_row, "size");
  size_field->SetMinimum(1);

  EffectRow* bold_row = new EffectRow(this, tr("Bold"));
  bold_field = new BoolField(bold_row, "bold");
  bold_field->SetColumnSpan(2);

  EffectRow* italic_row = new EffectRow(this, tr("Italic"));
  italic_field = new BoolField(italic_row, "italic");
  italic_field->SetColumnSpan(2);

  EffectRow* color_row = new EffectRow(this, tr("Color"));
  color_field = new ColorField(color_row, "color");
  color_field->SetColumnSpan(2);

  // Appended after the existing rows so saved projects still load by row position.
  EffectRow* variable_axes_row = new EffectRow(this, tr("Variable Axes"), true, false);
  variable_axes = new VariableAxesField(variable_axes_row, "variableaxes", font_field);
  variable_axes->SetColumnSpan(2);

  // Default to the application's own font so a new title looks familiar before it is styled.
  const QFont default_font;
  if (!default_font.family().isEmpty()) {
    font_field->SetValueAt(0, default_font.family());
  }
  size_field->SetDefault(36);
  color_field->SetValueAt(0, QColor(Qt::white));
}

void TitleEffect::redraw(double timecode) {
  if (!variable_axes->HasVariationAt(timecode)) {
    RichTextEffect::redraw(timecode);
    return;
  }

  const double requested_size = size_field->GetDoubleAt(timecode);
  if (!qIsFinite(requested_size) || requested_size <= 0.0) {
    RichTextEffect::redraw(timecode);
    return;
  }
  const double point_size = qBound(1.0, requested_size, 4096.0);
  const QString family = font_field->GetFontAt(timecode);

  QFont measure_font;
  measure_font.setFamily(family);
  measure_font.setPointSizeF(point_size);
  const int pixel_size = qBound(1, QFontInfo(measure_font).pixelSize(), 16384);

  QMap<QString, double> axis_values = variable_axes->GetAxisValuesAt(timecode);
  if (bold_field->GetBoolAt(timecode)) {
    const QVector<VariableFontAxis> axes = olive::variablefont::AxesForFamily(family);
    for (int i = 0; i < axes.size(); i++) {
      if (axes.at(i).tag == QStringLiteral("wght")) {
        const double current = axis_values.contains(QStringLiteral("wght"))
            ? axis_values.value(QStringLiteral("wght"))
            : axes.at(i).default_value;
        if (current < 700.0 && qIsFinite(axes.at(i).max_value)
            && qIsFinite(axes.at(i).min_value)) {
          const double target = qMax(axes.at(i).min_value,
                                     qMin(700.0, axes.at(i).max_value));
          axis_values.insert(QStringLiteral("wght"), target);
        }
        break;
      }
    }
  }

  if (!variable_renderer_.Load(family, pixel_size, axis_values)) {
    RichTextEffect::redraw(timecode);
    return;
  }

  // The document still supplies the text and per-paragraph alignment from the stored HTML. The
  // layout itself is done with the variable font's own metrics so changed advances line up.
  QTextDocument td;
  td.setHtml(text_val->GetStringAt(timecode));
  PrepareDocument(td, timecode);

  const double padding_value = padding_field->GetDoubleAt(timecode);
  const int padding = qIsFinite(padding_value)
      ? qBound(-100000, qRound(padding_value), 100000) : 0;
  const int width = qMax(1, img.width() - 2 * padding);

  struct TitleLine {
    QString text;
    Qt::Alignment alignment;
  };
  QVector<TitleLine> lines;

  for (QTextBlock block = td.begin(); block.isValid(); block = block.next()) {
    const Qt::Alignment alignment = block.blockFormat().alignment();
    const QStringList paragraphs = SplitTitleParagraphs(block.text());
    for (int p = 0; p < paragraphs.size(); p++) {
      const QStringList wrapped = WrapTitleLine(paragraphs.at(p), variable_renderer_, width);
      for (int w = 0; w < wrapped.size(); w++) {
        TitleLine line;
        line.text = wrapped.at(w);
        line.alignment = alignment;
        lines.append(line);
      }
    }
  }

  const double line_height = qMax(1.0, variable_renderer_.Height());
  const double line_ascent = variable_renderer_.Ascent();
  const double total_height = line_height * lines.size();
  const QPoint offset = CalculateRenderOffset(timecode, width, qRound(total_height));

  QPainterPath combined;
  const bool italic = italic_field->GetBoolAt(timecode);

  for (int i = 0; i < lines.size(); i++) {
    const QString& line_text = lines.at(i).text;
    const double line_width = variable_renderer_.Advance(line_text);

    double x = 0;
    if (lines.at(i).alignment & Qt::AlignHCenter) {
      x = (width - line_width) / 2.0;
    } else if (lines.at(i).alignment & Qt::AlignRight) {
      x = width - line_width;
    }

    const double baseline = line_height * i + line_ascent;
    QPainterPath line_path = variable_renderer_.PathForText(line_text, x, baseline);
    if (italic) {
      // The index prefers the upright variable file, so apply a synthetic italic slant.
      QTransform shear(1, 0, 0.2, 1, -0.2 * baseline, 0);
      line_path = shear.map(line_path);
    }
    combined.addPath(line_path);
  }

  img.fill(Qt::transparent);

  RenderTitlePath(combined, timecode, offset);
}

void TitleEffect::RenderTitlePath(const QPainterPath& path, double timecode, const QPoint& offset) {
  TextViewStyle style;
  BuildStyle(timecode, style);
  olive::text::RenderStyledPath(img, path, color_field->GetColorAt(timecode), offset,
                                img.rect(), style);
}

QColor TitleEffect::TitleColor(double timecode) {
  return color_field->GetColorAt(timecode);
}

void TitleEffect::PrepareDocument(QTextDocument& doc, double timecode) {
  QTextCharFormat format;

  const QString family = font_field->GetFontAt(timecode);
  if (!family.isEmpty()) {
    format.setFontFamily(family);
  }
  const double raw_point_size = size_field->GetDoubleAt(timecode);
  format.setFontPointSize(qIsFinite(raw_point_size)
                          ? qBound(1.0, raw_point_size, 4096.0) : 36.0);
  format.setFontWeight(bold_field->GetBoolAt(timecode) ? QFont::Bold : QFont::Normal);
  format.setFontItalic(italic_field->GetBoolAt(timecode));
  format.setForeground(color_field->GetColorAt(timecode));

  // merge over the whole document: characters that arrived with their own family (pasted HTML, a
  // font set in the Edit Text dialog) are re-styled to the panel's settings
  QTextCursor cursor(&doc);
  cursor.select(QTextCursor::Document);
  cursor.mergeCharFormat(format);
}
