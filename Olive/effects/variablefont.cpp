#include "variablefont.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>
#include <QStandardPaths>
#include <QStringList>
#include <QtMath>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_OUTLINE_H

namespace {

QMutex g_font_mutex;
bool g_font_index_built = false;
QHash<QString, QString> g_font_files;
QHash<QString, QVector<VariableFontAxis> > g_font_axes;
QHash<QString, int> g_font_scores;
QSet<QString> g_known_families;

QString resolve_variable_family_locked(const QString& family) {
  const QString key = family.trimmed().toLower();
  if (key.isEmpty()) {
    return QString();
  }
  if (g_font_files.contains(key)) {
    return key;
  }
  if (g_known_families.contains(key)) {
    // This exact family exists as a non-variable font.
    return QString();
  }

  // Qt can list named instances of a variable font as families (for example
  // "Bodoni Moda 11pt" or "Segoe UI Variable Display"). Match those to the base variable
  // family when the suffix starts on a word boundary.
  QString best_key;
  for (QHash<QString, QString>::const_iterator it = g_font_files.constBegin();
       it != g_font_files.constEnd(); ++it) {
    const QString& base = it.key();
    if (key.size() > base.size() && key.startsWith(base)) {
      const QChar next = key.at(base.size());
      if ((next.isSpace() || next == QLatin1Char('-') || next == QLatin1Char('_')
           || next.isDigit()) && base.size() > best_key.size()) {
        best_key = base;
      }
    }
  }
  return best_key;
}

QString axis_tag_string(FT_ULong tag) {
  char chars[4];
  chars[0] = char((tag >> 24) & 0xff);
  chars[1] = char((tag >> 16) & 0xff);
  chars[2] = char((tag >> 8) & 0xff);
  chars[3] = char(tag & 0xff);
  return QString::fromLatin1(chars, 4);
}

QString pretty_axis_name(const QString& tag, const QString& raw_name) {
  if (tag == "wght") return QStringLiteral("Weight");
  if (tag == "wdth") return QStringLiteral("Width");
  if (tag == "opsz") return QStringLiteral("Optical Size");
  if (tag == "slnt") return QStringLiteral("Slant");
  if (tag == "ital") return QStringLiteral("Italic");
  if (tag == "GRAD") return QStringLiteral("Grade");
  if (tag == "XTRA") return QStringLiteral("Counter Width");
  if (tag == "YTLC") return QStringLiteral("Lowercase Height");
  if (tag == "YTUC") return QStringLiteral("Uppercase Height");
  if (tag == "YTAS") return QStringLiteral("Ascender Height");
  if (tag == "YTDE") return QStringLiteral("Descender Depth");
  if (tag == "YTFI") return QStringLiteral("Figure Height");

  if (!raw_name.isEmpty()) {
    QString result;
    for (int i = 0; i < raw_name.size(); i++) {
      const QChar c = raw_name.at(i);
      if (i > 0 && c.isUpper() && !raw_name.at(i - 1).isUpper()
          && raw_name.at(i - 1).isLetter()) {
        result.append(' ');
      }
      result.append(c);
    }
    return result;
  }

  return tag;
}

void ensure_font_index() {
  if (g_font_index_built) {
    return;
  }

  g_font_index_built = true;

  QStringList dirs;
  dirs.append(QStandardPaths::standardLocations(QStandardPaths::FontsLocation));

#ifdef Q_OS_WIN
  const QString windir = qEnvironmentVariable("WINDIR", QStringLiteral("C:/Windows"));
  dirs.append(QDir(windir).filePath("Fonts"));
  const QString local_app_data = qEnvironmentVariable("LOCALAPPDATA");
  if (!local_app_data.isEmpty()) {
    dirs.append(QDir(local_app_data).filePath("Microsoft/Windows/Fonts"));
  }
#endif

#ifdef Q_OS_MAC
  dirs.append(QStringLiteral("/System/Library/Fonts"));
  dirs.append(QStringLiteral("/System/Library/Fonts/Supplemental"));
  dirs.append(QStringLiteral("/Library/Fonts"));
  dirs.append(QDir::homePath() + QStringLiteral("/Library/Fonts"));
#endif

#ifdef Q_OS_LINUX
  dirs.append(QStringLiteral("/usr/share/fonts"));
  dirs.append(QStringLiteral("/usr/local/share/fonts"));
  dirs.append(QDir::homePath() + QStringLiteral("/.fonts"));
  dirs.append(QDir::homePath() + QStringLiteral("/.local/share/fonts"));
#endif

  QSet<QString> seen_dirs;
  QSet<QString> seen_files;

  FT_Library library = nullptr;
  if (FT_Init_FreeType(&library) != 0) {
    return;
  }

  for (int d = 0; d < dirs.size(); d++) {
    if (dirs.at(d).isEmpty()) {
      continue;
    }

    const QString dir_path = QDir::cleanPath(dirs.at(d));
    const QString dir_key = QDir(dir_path).absolutePath().toLower();
    if (seen_dirs.contains(dir_key)) {
      continue;
    }
    seen_dirs.insert(dir_key);

    QDir dir(dir_path);
    if (!dir.exists()) {
      continue;
    }

    QDirIterator it(dir_path, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      it.next();
      const QFileInfo info = it.fileInfo();
      const QString suffix = info.suffix().toLower();
      if (suffix != "ttf" && suffix != "otf") {
        continue;
      }

      const QString file_path = info.absoluteFilePath();
      const QString file_key = file_path.toLower();
      if (seen_files.contains(file_key)) {
        continue;
      }
      seen_files.insert(file_key);

      FT_Face face = nullptr;
      const QByteArray encoded_path = QFile::encodeName(file_path);
      if (FT_New_Face(library, encoded_path.constData(), 0, &face) != 0) {
        continue;
      }

      const QString face_family = face->family_name != nullptr
          ? QString::fromUtf8(face->family_name).trimmed()
          : QString();
      if (!face_family.isEmpty()) {
        g_known_families.insert(face_family.toLower());
      }

      FT_MM_Var* mm = nullptr;
      if (FT_Get_MM_Var(face, &mm) == 0 && mm != nullptr && mm->num_axis > 0) {
        const QString family = face_family;
        const QString style = face->style_name != nullptr
            ? QString::fromUtf8(face->style_name).trimmed()
            : QString();
        const QString filename = info.fileName();

        if (!family.isEmpty()) {
          // Prefer the upright face when a family ships both an upright and an italic variable file.
          int score = 0;
          if (!style.contains(QStringLiteral("italic"), Qt::CaseInsensitive)) score += 100;
          if (!filename.contains(QStringLiteral("italic"), Qt::CaseInsensitive)) score += 20;
          if (style.contains(QStringLiteral("regular"), Qt::CaseInsensitive)) score += 10;
          score += int(mm->num_axis);

          const QString key = family.toLower();
          if (!g_font_files.contains(key) || score > g_font_scores.value(key)) {
            QVector<VariableFontAxis> axes;
            for (FT_UInt i = 0; i < mm->num_axis; i++) {
              VariableFontAxis axis;
              axis.tag = axis_tag_string(mm->axis[i].tag);
              const QString raw_name = mm->axis[i].name != nullptr
                  ? QString::fromUtf8(mm->axis[i].name)
                  : QString();
              axis.name = pretty_axis_name(axis.tag, raw_name);
              axis.min_value = double(mm->axis[i].minimum) / 65536.0;
              axis.default_value = double(mm->axis[i].def) / 65536.0;
              axis.max_value = double(mm->axis[i].maximum) / 65536.0;
              axes.append(axis);
            }
            g_font_files.insert(key, QDir::toNativeSeparators(file_path));
            g_font_axes.insert(key, axes);
            g_font_scores.insert(key, score);
          }
        }

        FT_Done_MM_Var(library, mm);
      }

      FT_Done_Face(face);
    }
  }

  FT_Done_FreeType(library);
}

struct OutlineContext {
  QPainterPath* path;
  double pen_x;
  double baseline_y;
};

int outline_move_to(const FT_Vector* to, void* user) {
  OutlineContext* ctx = static_cast<OutlineContext*>(user);
  ctx->path->moveTo(ctx->pen_x + double(to->x) / 64.0,
                    ctx->baseline_y - double(to->y) / 64.0);
  return 0;
}

int outline_line_to(const FT_Vector* to, void* user) {
  OutlineContext* ctx = static_cast<OutlineContext*>(user);
  ctx->path->lineTo(ctx->pen_x + double(to->x) / 64.0,
                    ctx->baseline_y - double(to->y) / 64.0);
  return 0;
}

int outline_conic_to(const FT_Vector* control, const FT_Vector* to, void* user) {
  OutlineContext* ctx = static_cast<OutlineContext*>(user);
  const QPointF control_point(ctx->pen_x + double(control->x) / 64.0,
                              ctx->baseline_y - double(control->y) / 64.0);
  const QPointF end_point(ctx->pen_x + double(to->x) / 64.0,
                          ctx->baseline_y - double(to->y) / 64.0);
  ctx->path->quadTo(control_point, end_point);
  return 0;
}

int outline_cubic_to(const FT_Vector* control1, const FT_Vector* control2,
                     const FT_Vector* to, void* user) {
  OutlineContext* ctx = static_cast<OutlineContext*>(user);
  const QPointF control1_point(ctx->pen_x + double(control1->x) / 64.0,
                               ctx->baseline_y - double(control1->y) / 64.0);
  const QPointF control2_point(ctx->pen_x + double(control2->x) / 64.0,
                               ctx->baseline_y - double(control2->y) / 64.0);
  const QPointF end_point(ctx->pen_x + double(to->x) / 64.0,
                          ctx->baseline_y - double(to->y) / 64.0);
  ctx->path->cubicTo(control1_point, control2_point, end_point);
  return 0;
}

}

namespace olive {
namespace variablefont {

QVector<VariableFontAxis> AxesForFamily(const QString& family) {
  QMutexLocker locker(&g_font_mutex);
  ensure_font_index();
  const QString key = resolve_variable_family_locked(family);
  if (key.isEmpty()) {
    return QVector<VariableFontAxis>();
  }
  return g_font_axes.value(key);
}

QString FontFileForFamily(const QString& family) {
  QMutexLocker locker(&g_font_mutex);
  ensure_font_index();
  const QString key = resolve_variable_family_locked(family);
  if (key.isEmpty()) {
    return QString();
  }
  return g_font_files.value(key);
}

class Renderer::Private {
public:
  Private() :
    library(nullptr),
    face(nullptr),
    pixel_size(0),
    ascent(0),
    descent(0),
    height(0)
  {}

  ~Private() {
    if (face != nullptr) {
      FT_Done_Face(face);
    }
    if (library != nullptr) {
      FT_Done_FreeType(library);
    }
  }

  void ClearCaches() {
    advance_cache.clear();
    kerning_cache.clear();
    outline_cache.clear();
    bounds_cache.clear();
  }

  double GetAdvance(FT_UInt glyph_index) {
    QHash<FT_UInt, double>::const_iterator it = advance_cache.constFind(glyph_index);
    if (it != advance_cache.constEnd()) {
      return it.value();
    }

    double advance = 0.0;
    if (face != nullptr
        && FT_Load_Glyph(face, glyph_index, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) == 0) {
      advance = double(face->glyph->advance.x) / 64.0;
    }
    advance_cache.insert(glyph_index, advance);
    return advance;
  }

  double GetKerning(FT_UInt left_glyph, FT_UInt right_glyph) {
    if (face == nullptr || !FT_HAS_KERNING(face)) {
      return 0.0;
    }

    const quint64 key = (quint64(left_glyph) << 32) | quint64(right_glyph);
    QHash<quint64, double>::const_iterator it = kerning_cache.constFind(key);
    if (it != kerning_cache.constEnd()) {
      return it.value();
    }

    double kerning = 0.0;
    FT_Vector delta;
    if (FT_Get_Kerning(face, left_glyph, right_glyph, FT_KERNING_DEFAULT, &delta) == 0) {
      kerning = double(delta.x) / 64.0;
    }
    kerning_cache.insert(key, kerning);
    return kerning;
  }

  QPainterPath GetOutline(FT_UInt glyph_index) {
    QHash<FT_UInt, QPainterPath>::const_iterator it = outline_cache.constFind(glyph_index);
    if (it != outline_cache.constEnd()) {
      return it.value();
    }

    QPainterPath glyph_path;
    double advance = 0.0;
    if (face != nullptr
        && FT_Load_Glyph(face, glyph_index, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) == 0) {
      advance = double(face->glyph->advance.x) / 64.0;
      if (face->glyph->format == FT_GLYPH_FORMAT_OUTLINE
          && face->glyph->outline.n_points > 0) {
        FT_Outline_Funcs funcs;
        funcs.move_to = outline_move_to;
        funcs.line_to = outline_line_to;
        funcs.conic_to = outline_conic_to;
        funcs.cubic_to = outline_cubic_to;
        funcs.shift = 0;
        funcs.delta = 0;

        OutlineContext glyph_context;
        glyph_context.path = &glyph_path;
        glyph_context.pen_x = 0.0;
        glyph_context.baseline_y = 0.0;
        FT_Outline_Decompose(&face->glyph->outline, &funcs, &glyph_context);
      }
    }

    outline_cache.insert(glyph_index, glyph_path);
    advance_cache.insert(glyph_index, advance);
    return glyph_path;
  }

  QRectF GetBounds(FT_UInt glyph_index) {
    QHash<FT_UInt, QRectF>::const_iterator it = bounds_cache.constFind(glyph_index);
    if (it != bounds_cache.constEnd()) {
      return it.value();
    }
    const QRectF bounds = GetOutline(glyph_index).boundingRect();
    bounds_cache.insert(glyph_index, bounds);
    return bounds;
  }

  // Negative tracking closes the gaps between glyphs but is limited so glyphs do not overlap.
  double EffectiveTracking(const QVector<uint>& code_points, double tracking) {
    if (tracking >= 0.0 || code_points.size() < 2) {
      return tracking;
    }
    const int count = code_points.size();
    QVector<FT_UInt> glyphs(count);
    QVector<double> positions(count, 0.0);
    double pen = 0.0;
    for (int i = 0; i < count; i++) {
      glyphs[i] = FT_Get_Char_Index(face, code_points.at(i));
      if (i > 0) {
        pen += GetKerning(glyphs.at(i - 1), glyphs.at(i));
      }
      positions[i] = pen;
      pen += GetAdvance(glyphs.at(i));
    }

    double limit = -1e18;
    bool have_pair = false;
    int previous_visible = -1;
    double previous_right = 0.0;
    for (int i = 0; i < count; i++) {
      const QRectF bounds = GetBounds(glyphs.at(i));
      if (bounds.width() <= 0.0 || bounds.height() <= 0.0) continue;
      const double left = positions.at(i) + bounds.left();
      const double right = left + bounds.width();
      if (previous_visible >= 0) {
        const int gaps = i - previous_visible;
        const double gap = left - previous_right;
        const double pair_limit = (gap > 0.0) ? -gap / double(gaps) : 0.0;
        if (!have_pair || pair_limit > limit) limit = pair_limit;
        have_pair = true;
      }
      previous_visible = i;
      previous_right = right;
    }
    return have_pair ? qMax(tracking, limit) : tracking;
  }

  FT_Library library;
  FT_Face face;
  QString file_path;
  double pixel_size;
  double ascent;
  double descent;
  double height;
  QMap<QString, double> axes;
  mutable QMutex mutex;
  QHash<FT_UInt, double> advance_cache;
  QHash<quint64, double> kerning_cache;
  QHash<FT_UInt, QPainterPath> outline_cache;
  QHash<FT_UInt, QRectF> bounds_cache;
};

Renderer::Renderer() :
  d_(new Private())
{
}

Renderer::~Renderer() {
  delete d_;
}

bool Renderer::Load(const QString& family, double pixel_size,
                    const QMap<QString, double>& axis_values) {
  if (!qIsFinite(pixel_size) || pixel_size <= 0.0 || pixel_size > 16384.0) {
    return false;
  }

  QMap<QString, double> clean_axes;
  for (QMap<QString, double>::const_iterator it = axis_values.constBegin();
       it != axis_values.constEnd(); ++it) {
    if (qIsFinite(it.value())) {
      clean_axes.insert(it.key(), it.value());
    }
  }

  const QString file_path = FontFileForFamily(family);
  if (file_path.isEmpty()) {
    return false;
  }

  QMutexLocker locker(&d_->mutex);

  if (d_->library == nullptr && FT_Init_FreeType(&d_->library) != 0) {
    d_->library = nullptr;
    return false;
  }

  if (d_->face == nullptr || d_->file_path != file_path) {
    if (d_->face != nullptr) {
      FT_Done_Face(d_->face);
      d_->face = nullptr;
    }
    d_->ClearCaches();

    const QByteArray encoded_path = QFile::encodeName(file_path);
    if (FT_New_Face(d_->library, encoded_path.constData(), 0, &d_->face) != 0) {
      d_->face = nullptr;
      return false;
    }
    d_->file_path = file_path;
    d_->pixel_size = 0;
    d_->axes.clear();
  }

  const bool same_request = qAbs(d_->pixel_size - pixel_size) < 1e-6
      && d_->axes == clean_axes;
  if (same_request && d_->face != nullptr) {
    return true;
  }

  FT_MM_Var* mm = nullptr;
  if (FT_Get_MM_Var(d_->face, &mm) == 0 && mm != nullptr) {
    QVector<FT_Fixed> coords(mm->num_axis);
    for (FT_UInt i = 0; i < mm->num_axis; i++) {
      coords[i] = mm->axis[i].def;
    }

    for (FT_UInt i = 0; i < mm->num_axis; i++) {
      const QString tag = axis_tag_string(mm->axis[i].tag);
      if (clean_axes.contains(tag)) {
        const double min_value = double(mm->axis[i].minimum) / 65536.0;
        const double max_value = double(mm->axis[i].maximum) / 65536.0;
        const double value = qBound(min_value, clean_axes.value(tag), max_value);
        coords[i] = FT_Fixed(qRound64(value * 65536.0));
      }
    }

    const FT_Error axis_error = FT_Set_Var_Design_Coordinates(d_->face, mm->num_axis, coords.data());
    FT_Done_MM_Var(d_->library, mm);
    if (axis_error != 0) {
      d_->pixel_size = 0;
      d_->axes.clear();
      d_->ClearCaches();
      return false;
    }
  }

  const FT_F26Dot6 char_size = FT_F26Dot6(qRound64(pixel_size * 64.0));
  if (char_size <= 0 || FT_Set_Char_Size(d_->face, 0, char_size, 72, 72) != 0) {
    d_->pixel_size = 0;
    d_->axes.clear();
    d_->ClearCaches();
    return false;
  }

  d_->pixel_size = pixel_size;
  d_->axes = clean_axes;
  d_->ascent = double(d_->face->size->metrics.ascender) / 64.0;
  d_->descent = -double(d_->face->size->metrics.descender) / 64.0;
  d_->height = double(d_->face->size->metrics.height) / 64.0;
  d_->ClearCaches();

  return true;
}

bool Renderer::IsValid() const {
  QMutexLocker locker(&d_->mutex);
  return d_->face != nullptr && d_->pixel_size > 0;
}

double Renderer::Ascent() const {
  QMutexLocker locker(&d_->mutex);
  return d_->ascent;
}

double Renderer::Descent() const {
  QMutexLocker locker(&d_->mutex);
  return d_->descent;
}

double Renderer::Height() const {
  QMutexLocker locker(&d_->mutex);
  return d_->height;
}

double Renderer::Advance(const QString& text, double tracking) {
  QMutexLocker locker(&d_->mutex);
  if (d_->face == nullptr) {
    return 0;
  }

  double pen_x = 0;
  FT_UInt previous_glyph = 0;
  bool has_previous = false;

  const QVector<uint> code_points = text.toUcs4();
  const double effective_tracking = d_->EffectiveTracking(code_points, tracking);
  for (int i = 0; i < code_points.size(); i++) {
    const FT_UInt glyph_index = FT_Get_Char_Index(d_->face, code_points.at(i));

    if (has_previous) {
      pen_x += d_->GetKerning(previous_glyph, glyph_index);
    }
    pen_x += d_->GetAdvance(glyph_index);
    if (i + 1 < code_points.size()) {
      pen_x += effective_tracking;
    }

    previous_glyph = glyph_index;
    has_previous = true;
  }

  return pen_x;
}

QPainterPath Renderer::PathForText(const QString& text, double x, double baseline_y, double tracking) {
  QPainterPath path;
  QMutexLocker locker(&d_->mutex);
  if (d_->face == nullptr) {
    return path;
  }

  double pen_x = x;
  FT_UInt previous_glyph = 0;
  bool has_previous = false;

  const QVector<uint> code_points = text.toUcs4();
  const double effective_tracking = d_->EffectiveTracking(code_points, tracking);
  for (int i = 0; i < code_points.size(); i++) {
    const FT_UInt glyph_index = FT_Get_Char_Index(d_->face, code_points.at(i));

    if (has_previous) {
      pen_x += d_->GetKerning(previous_glyph, glyph_index);
    }

    const QPainterPath glyph_path = d_->GetOutline(glyph_index);
    if (!glyph_path.isEmpty()) {
      path.addPath(glyph_path.translated(pen_x, baseline_y));
    }
    pen_x += d_->GetAdvance(glyph_index);
    if (i + 1 < code_points.size()) {
      pen_x += effective_tracking;
    }

    previous_glyph = glyph_index;
    has_previous = true;
  }

  return path;
}

}
}
