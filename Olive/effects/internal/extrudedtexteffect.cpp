#include "extrudedtexteffect.h"

#include <QtMath>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QPolygonF>
#include <QVector3D>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

#include "effects/effect.h"
#include "global/math.h"
#include "timeline/clip.h"
#include "timeline/sequence.h"
#include "threedtransform.h"

namespace {

const double kOutlineZOffset = 0.05;

struct Vec2 {
  double x;
  double y;
};

struct Vec3 {
  double x;
  double y;
  double z;
};

struct ColorBytes {
  unsigned char r;
  unsigned char g;
  unsigned char b;
  unsigned char a;
};

ColorBytes PremultipliedColor(const QColor& color) {
  const int alpha = qBound(0, color.alpha(), 255);
  const int red = qBound(0, color.red(), 255);
  const int green = qBound(0, color.green(), 255);
  const int blue = qBound(0, color.blue(), 255);

  ColorBytes out;
  out.r = static_cast<unsigned char>((red * alpha + 127) / 255);
  out.g = static_cast<unsigned char>((green * alpha + 127) / 255);
  out.b = static_cast<unsigned char>((blue * alpha + 127) / 255);
  out.a = static_cast<unsigned char>(alpha);
  return out;
}

ColorBytes ScaledPremultipliedColor(const QColor& color, double factor) {
  const QColor scaled(qBound(0, qRound(color.red() * factor), 255),
                      qBound(0, qRound(color.green() * factor), 255),
                      qBound(0, qRound(color.blue() * factor), 255),
                      qBound(0, color.alpha(), 255));
  return PremultipliedColor(scaled);
}

struct Contour {
  std::vector<Vec2> points;
};

std::vector<Contour> ExtractContours(const QPainterPath& path) {
  std::vector<Contour> contours;
  const QList<QPolygonF> polygons = path.toSubpathPolygons();

  for (int pi = 0; pi < polygons.size(); pi++) {
    const QPolygonF& polygon = polygons.at(pi);
    Contour contour;
    for (int i = 0; i < polygon.size(); i++) {
      const Vec2 point = { polygon.at(i).x(), polygon.at(i).y() };
      if (!contour.points.empty()
          && qAbs(point.x - contour.points.back().x) < 1e-6
          && qAbs(point.y - contour.points.back().y) < 1e-6) {
        continue;
      }
      contour.points.push_back(point);
    }

    if (contour.points.size() >= 2
        && qAbs(contour.points.front().x - contour.points.back().x) < 1e-6
        && qAbs(contour.points.front().y - contour.points.back().y) < 1e-6) {
      contour.points.pop_back();
    }

    if (contour.points.size() >= 3) {
      contours.push_back(contour);
    }
  }

  return contours;
}

bool FilledSideIsLeft(const Contour& contour, const QPainterPath& fill_path) {
  const size_t count = contour.points.size();
  if (count < 3) {
    return true;
  }

  // Use the longest edge so the test point stays away from tiny curved segments.
  size_t longest_edge = 0;
  double longest_length_sq = -1.0;
  for (size_t i = 0; i < count; i++) {
    const Vec2& a = contour.points.at(i);
    const Vec2& b = contour.points.at((i + 1) % count);
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double length_sq = (dx * dx) + (dy * dy);
    if (length_sq > longest_length_sq) {
      longest_length_sq = length_sq;
      longest_edge = i;
    }
  }

  const Vec2& a = contour.points.at(longest_edge);
  const Vec2& b = contour.points.at((longest_edge + 1) % count);
  const double dx = b.x - a.x;
  const double dy = b.y - a.y;
  const double length = qSqrt((dx * dx) + (dy * dy));
  if (length < 1e-9) {
    return true;
  }

  const double nx = -dy / length;
  const double ny = dx / length;
  const double mx = (a.x + b.x) * 0.5;
  const double my = (a.y + b.y) * 0.5;
  const double epsilons[] = { 0.05, 0.01, 0.2, 0.5 };
  for (size_t i = 0; i < sizeof(epsilons) / sizeof(epsilons[0]); i++) {
    const double epsilon = epsilons[i];
    const bool left = fill_path.contains(QPointF(mx + (nx * epsilon), my + (ny * epsilon)));
    const bool right = fill_path.contains(QPointF(mx - (nx * epsilon), my - (ny * epsilon)));
    if (left != right) {
      return left;
    }
  }

  return true;
}

Contour OffsetContourIntoFill(const Contour& contour, const QPainterPath& fill_path,
                              double distance) {
  Contour result = contour;
  const size_t count = contour.points.size();
  if (count < 3 || distance <= 0.0) {
    return result;
  }

  const bool left_filled = FilledSideIsLeft(contour, fill_path);
  std::vector<Vec2> edge_normals(count, Vec2{ 0.0, 0.0 });

  for (size_t i = 0; i < count; i++) {
    const Vec2& a = contour.points.at(i);
    const Vec2& b = contour.points.at((i + 1) % count);
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double length = qSqrt((dx * dx) + (dy * dy));
    if (length < 1e-9) {
      continue;
    }

    const double nx = -dy / length;
    const double ny = dx / length;
    edge_normals[i] = left_filled ? Vec2{ nx, ny } : Vec2{ -nx, -ny };
  }

  for (size_t i = 0; i < count; i++) {
    Vec2 previous = edge_normals.at((i + count - 1) % count);
    Vec2 next = edge_normals.at(i);
    const bool previous_valid = (qAbs(previous.x) + qAbs(previous.y)) > 1e-9;
    const bool next_valid = (qAbs(next.x) + qAbs(next.y)) > 1e-9;
    if (!previous_valid && !next_valid) {
      continue;
    }
    if (!previous_valid) {
      previous = next;
    }
    if (!next_valid) {
      next = previous;
    }

    Vec2 bisector = { previous.x + next.x, previous.y + next.y };
    const double bisector_length = qSqrt((bisector.x * bisector.x) + (bisector.y * bisector.y));
    if (bisector_length < 1e-9) {
      bisector = next;
    } else {
      bisector.x /= bisector_length;
      bisector.y /= bisector_length;
    }

    // Clamp the miter at sharp corners so the bevel does not spike.
    const double projection = (bisector.x * next.x) + (bisector.y * next.y);
    const double offset = distance / qMax(projection, 0.25);
    result.points[i] = Vec2{
      contour.points.at(i).x + (bisector.x * offset),
      contour.points.at(i).y + (bisector.y * offset)
    };
  }

  return result;
}

struct MeshTriangle {
  int i0;
  int i1;
  int i2;
  ColorBytes color;
  bool lit;
};

struct Mesh {
  std::vector<Vec3> vertices;
  std::vector<MeshTriangle> triangles;

  int AddVertex(double x, double y, double z) {
    vertices.push_back(Vec3{ x, y, z });
    return static_cast<int>(vertices.size()) - 1;
  }

  void AddTriangle(int i0, int i1, int i2, const ColorBytes& color, bool lit) {
    triangles.push_back(MeshTriangle{ i0, i1, i2, color, lit });
  }
};

struct BandEdge {
  double x0;
  double y0;
  double x1;
  double y1;
  int direction;

  double X(double y) const {
    const double dy = y1 - y0;
    if (qAbs(dy) < 1e-12) {
      return x0;
    }
    return x0 + ((y - y0) * (x1 - x0) / dy);
  }

  double MinY() const { return qMin(y0, y1); }
  double MaxY() const { return qMax(y0, y1); }
};

struct Crossing {
  double x;
  int edge;
  int direction;
};

void AddFaceSpan(Mesh& mesh, const BandEdge& left, const BandEdge& right,
                 double y0, double y1, double z, double offset_x, double offset_y,
                 const ColorBytes& color) {
  double lx0 = left.X(y0);
  double lx1 = left.X(y1);
  double rx0 = right.X(y0);
  double rx1 = right.X(y1);

  if (lx0 > rx0) {
    std::swap(lx0, rx0);
  }
  if (lx1 > rx1) {
    std::swap(lx1, rx1);
  }

  if ((rx0 - lx0) < 1e-9 && (rx1 - lx1) < 1e-9) {
    return;
  }

  const int v0 = mesh.AddVertex(lx0 + offset_x, y0 + offset_y, z);
  const int v1 = mesh.AddVertex(rx0 + offset_x, y0 + offset_y, z);
  const int v2 = mesh.AddVertex(rx1 + offset_x, y1 + offset_y, z);
  const int v3 = mesh.AddVertex(lx1 + offset_x, y1 + offset_y, z);

  mesh.AddTriangle(v0, v1, v2, color, false);
  mesh.AddTriangle(v0, v2, v3, color, false);
}

void AddPlanarFace(Mesh& mesh, const std::vector<Contour>& contours, Qt::FillRule fill_rule,
                   double z, double offset_x, double offset_y, const ColorBytes& color) {
  std::vector<BandEdge> edges;
  std::vector<double> ys;

  for (size_t ci = 0; ci < contours.size(); ci++) {
    const Contour& contour = contours.at(ci);
    const size_t count = contour.points.size();
    if (count < 3) {
      continue;
    }

    for (size_t i = 0; i < count; i++) {
      const Vec2& a = contour.points.at(i);
      const Vec2& b = contour.points.at((i + 1) % count);
      ys.push_back(a.y);

      if (qAbs(a.y - b.y) < 1e-9) {
        continue;
      }

      BandEdge edge;
      edge.x0 = a.x;
      edge.y0 = a.y;
      edge.x1 = b.x;
      edge.y1 = b.y;
      edge.direction = (b.y > a.y) ? 1 : -1;
      edges.push_back(edge);
    }
  }

  if (edges.empty() || ys.size() < 2) {
    return;
  }

  std::sort(ys.begin(), ys.end());
  std::vector<double> unique_ys;
  for (size_t i = 0; i < ys.size(); i++) {
    if (unique_ys.empty() || (ys.at(i) - unique_ys.back()) > 1e-7) {
      unique_ys.push_back(ys.at(i));
    }
  }

  for (size_t band = 0; band + 1 < unique_ys.size(); band++) {
    const double y0 = unique_ys.at(band);
    const double y1 = unique_ys.at(band + 1);
    if ((y1 - y0) <= 1e-9) {
      continue;
    }

    const double ymid = (y0 + y1) * 0.5;
    std::vector<Crossing> crossings;
    crossings.reserve(edges.size());

    for (int ei = 0; ei < static_cast<int>(edges.size()); ei++) {
      const BandEdge& edge = edges.at(ei);
      if (ymid <= edge.MinY() || ymid >= edge.MaxY()) {
        continue;
      }
      crossings.push_back(Crossing{ edge.X(ymid), ei, edge.direction });
    }

    if (crossings.size() < 2) {
      continue;
    }

    std::sort(crossings.begin(), crossings.end(),
              [](const Crossing& a, const Crossing& b) {
                if (a.x != b.x) {
                  return a.x < b.x;
                }
                return a.edge < b.edge;
              });

    if (fill_rule == Qt::OddEvenFill) {
      for (size_t k = 0; k + 1 < crossings.size(); k += 2) {
        AddFaceSpan(mesh, edges.at(crossings.at(k).edge), edges.at(crossings.at(k + 1).edge),
                    y0, y1, z, offset_x, offset_y, color);
      }
    } else {
      int winding = 0;
      int start_edge = -1;
      for (size_t k = 0; k < crossings.size(); k++) {
        const int previous = winding;
        winding += crossings.at(k).direction;

        if (previous == 0 && winding != 0) {
          start_edge = crossings.at(k).edge;
        } else if (previous != 0 && winding == 0 && start_edge >= 0) {
          AddFaceSpan(mesh, edges.at(start_edge), edges.at(crossings.at(k).edge),
                      y0, y1, z, offset_x, offset_y, color);
          start_edge = -1;
        }
      }
    }
  }
}

void AddWalls(Mesh& mesh, const std::vector<Contour>& contours,
              double front_t, double back_t,
              double extruded_x, double extruded_y,
              double front_z, double depth_z,
              const ColorBytes& base_color) {
  const double x_front = extruded_x * front_t;
  const double y_front = extruded_y * front_t;
  const double z_front = front_z + (depth_z * front_t);
  const double x_back = extruded_x * back_t;
  const double y_back = extruded_y * back_t;
  const double z_back = front_z + (depth_z * back_t);

  for (size_t ci = 0; ci < contours.size(); ci++) {
    const Contour& contour = contours.at(ci);
    const size_t count = contour.points.size();
    for (size_t i = 0; i < count; i++) {
      const Vec2& a = contour.points.at(i);
      const Vec2& b = contour.points.at((i + 1) % count);
      if (qAbs(a.x - b.x) < 1e-9 && qAbs(a.y - b.y) < 1e-9) {
        continue;
      }

      const int f0 = mesh.AddVertex(a.x + x_front, a.y + y_front, z_front);
      const int f1 = mesh.AddVertex(b.x + x_front, b.y + y_front, z_front);
      const int b1 = mesh.AddVertex(b.x + x_back, b.y + y_back, z_back);
      const int b0 = mesh.AddVertex(a.x + x_back, a.y + y_back, z_back);

      mesh.AddTriangle(f0, f1, b1, base_color, true);
      mesh.AddTriangle(f0, b1, b0, base_color, true);
    }
  }
}

void AddBevel(Mesh& mesh,
              const std::vector<Contour>& outer_contours,
              const std::vector<Contour>& inset_contours,
              bool front_side, int segments, double bevel_fraction,
              double extruded_x, double extruded_y,
              double front_z, double depth_z,
              const ColorBytes& base_color) {
  if (segments < 1) {
    return;
  }

  const double half_pi = 1.57079632679489661923;
  for (size_t ci = 0; ci < outer_contours.size(); ci++) {
    if (ci >= inset_contours.size()) {
      break;
    }

    const Contour& outer = outer_contours.at(ci);
    const Contour& inset = inset_contours.at(ci);
    const size_t count = outer.points.size();
    if (count < 3 || inset.points.size() != count) {
      continue;
    }

    std::vector<std::vector<int>> rings(segments + 1, std::vector<int>(count));
    for (int segment = 0; segment <= segments; segment++) {
      const double theta = half_pi * double(segment) / double(segments);
      const double keep_inset = 1.0 - qSin(theta);
      const double t = front_side
          ? (bevel_fraction * (1.0 - qCos(theta)))
          : (1.0 - (bevel_fraction * (1.0 - qCos(theta))));
      const double ox = extruded_x * t;
      const double oy = extruded_y * t;
      const double z = front_z + (depth_z * t);

      for (size_t i = 0; i < count; i++) {
        const Vec2& po = outer.points.at(i);
        const Vec2& pi = inset.points.at(i);
        const double x = po.x + ((pi.x - po.x) * keep_inset) + ox;
        const double y = po.y + ((pi.y - po.y) * keep_inset) + oy;
        rings.at(segment).at(i) = mesh.AddVertex(x, y, z);
      }
    }

    for (int segment = 0; segment < segments; segment++) {
      for (size_t i = 0; i < count; i++) {
        const size_t j = (i + 1) % count;
        const int a0 = rings.at(segment).at(i);
        const int a1 = rings.at(segment).at(j);
        const int b0 = rings.at(segment + 1).at(i);
        const int b1 = rings.at(segment + 1).at(j);
        mesh.AddTriangle(a0, a1, b1, base_color, true);
        mesh.AddTriangle(a0, b1, b0, base_color, true);
      }
    }
  }
}

struct ProjectedVertex {
  double x;
  double y;
  double depth;
};

void RasterizeTriangle(std::vector<unsigned char>& color_buffer,
                       std::vector<double>& depth_buffer,
                       int width, int height,
                       double x0, double y0, double depth0,
                       double x1, double y1, double depth1,
                       double x2, double y2, double depth2,
                       const ColorBytes& color) {
  if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(depth0)
      || !std::isfinite(x1) || !std::isfinite(y1) || !std::isfinite(depth1)
      || !std::isfinite(x2) || !std::isfinite(y2) || !std::isfinite(depth2)) {
    return;
  }

  double area = ((x1 - x0) * (y2 - y0)) - ((y1 - y0) * (x2 - x0));
  if (qAbs(area) < 1e-12) {
    return;
  }

  if (area < 0.0) {
    std::swap(x1, x2);
    std::swap(y1, y2);
    std::swap(depth1, depth2);
    area = -area;
  }

  const double min_x_d = qMin(x0, qMin(x1, x2));
  const double max_x_d = qMax(x0, qMax(x1, x2));
  const double min_y_d = qMin(y0, qMin(y1, y2));
  const double max_y_d = qMax(y0, qMax(y1, y2));

  if (max_x_d < 0.0 || max_y_d < 0.0
      || min_x_d >= double(width) || min_y_d >= double(height)) {
    return;
  }

  const int min_x = static_cast<int>(qFloor(qBound(0.0, min_x_d, double(width - 1))));
  const int max_x = static_cast<int>(qCeil(qBound(0.0, max_x_d, double(width - 1))));
  const int min_y = static_cast<int>(qFloor(qBound(0.0, min_y_d, double(height - 1))));
  const int max_y = static_cast<int>(qCeil(qBound(0.0, max_y_d, double(height - 1))));

  if (min_x > max_x || min_y > max_y) {
    return;
  }

  const double inv_area = 1.0 / area;
  const double edge_tolerance = -1e-9 * (area + 1.0);

  const double step0 = -(y2 - y1);
  const double step1 = -(y0 - y2);
  const double step2 = -(y1 - y0);

  for (int py = min_y; py <= max_y; py++) {
    const double cy = double(py) + 0.5;
    const double cx_start = double(min_x) + 0.5;

    double w0 = ((x2 - x1) * (cy - y1)) - ((y2 - y1) * (cx_start - x1));
    double w1 = ((x0 - x2) * (cy - y2)) - ((y0 - y2) * (cx_start - x2));
    double w2 = ((x1 - x0) * (cy - y0)) - ((y1 - y0) * (cx_start - x0));

    const size_t row_offset = static_cast<size_t>(py) * width;

    for (int px = min_x; px <= max_x; px++) {
      if (w0 >= edge_tolerance && w1 >= edge_tolerance && w2 >= edge_tolerance) {
        const double invw = ((w0 * inv_area) * depth0)
            + ((w1 * inv_area) * depth1)
            + ((w2 * inv_area) * depth2);

        const size_t index = row_offset + static_cast<size_t>(px);
        if (invw < depth_buffer[index]) {
          depth_buffer[index] = invw;
          unsigned char* dst = &color_buffer[index * 4];
          dst[0] = color.r;
          dst[1] = color.g;
          dst[2] = color.b;
          dst[3] = color.a;
        }
      }

      w0 += step0;
      w1 += step1;
      w2 += step2;
    }
  }
}

bool RenderMeshToImage(QImage& target, const Mesh& mesh,
                       const ThreeDMeshProjection& projection,
                       double media_width, double media_height,
                       double specular, double shininess) {
  if (target.isNull() || target.width() <= 0 || target.height() <= 0
      || mesh.vertices.empty() || mesh.triangles.empty()) {
    return false;
  }

  const size_t vertex_count = mesh.vertices.size();
  std::vector<ProjectedVertex> projected(vertex_count);

  double min_x = std::numeric_limits<double>::max();
  double max_x = -std::numeric_limits<double>::max();
  double min_y = std::numeric_limits<double>::max();
  double max_y = -std::numeric_limits<double>::max();
  bool have_bounds = false;

  for (size_t i = 0; i < vertex_count; i++) {
    const Vec3& vertex = mesh.vertices.at(i);
    double sx, sy, weight;
    ThreeDTransformEffect::ProjectMeshPoint(projection, vertex.x, vertex.y, vertex.z,
                                            &sx, &sy, &weight);
    const double depth = (weight > 1e-12) ? (1.0 / weight) : 1.0e12;
    const double px = sx + (media_width * 0.5);
    const double py = sy + (media_height * 0.5);

    projected[i] = ProjectedVertex{ px, py, depth };

    if (std::isfinite(px) && std::isfinite(py) && std::isfinite(depth)) {
      min_x = qMin(min_x, px);
      max_x = qMax(max_x, px);
      min_y = qMin(min_y, py);
      max_y = qMax(max_y, py);
      have_bounds = true;
    }
  }

  if (!have_bounds) {
    return false;
  }

  if (max_x < 0.0 || max_y < 0.0
      || min_x >= double(target.width()) || min_y >= double(target.height())) {
    return false;
  }

  const double max_image_x = double(target.width() - 1);
  const double max_image_y = double(target.height() - 1);

  const int region_left = static_cast<int>(qFloor(qBound(0.0, min_x - 2.0, max_image_x)));
  const int region_top = static_cast<int>(qFloor(qBound(0.0, min_y - 2.0, max_image_y)));
  const int region_right = static_cast<int>(qCeil(qBound(0.0, max_x + 2.0, max_image_x)));
  const int region_bottom = static_cast<int>(qCeil(qBound(0.0, max_y + 2.0, max_image_y)));

  if (region_right < region_left || region_bottom < region_top) {
    return false;
  }

  const int region_width = region_right - region_left + 1;
  const int region_height = region_bottom - region_top + 1;
  const long long region_area = 1LL * region_width * region_height;

  int supersample = 2;
  if (region_area <= 120000) {
    supersample = 3;
  } else if (region_area > 1500000) {
    supersample = 1;
  }
  while (supersample > 1 && (region_area * supersample * supersample) > 6000000LL) {
    supersample--;
  }

  const int buffer_width = region_width * supersample;
  const int buffer_height = region_height * supersample;
  const size_t pixel_count = static_cast<size_t>(buffer_width) * static_cast<size_t>(buffer_height);

  std::vector<unsigned char> color_buffer(pixel_count * 4, 0);
  std::vector<double> depth_buffer(pixel_count, std::numeric_limits<double>::infinity());

  const QVector3D light_direction = QVector3D(-0.45f, -0.65f, 0.75f).normalized();
  const QVector3D view_direction(0.0f, 0.0f, 1.0f);
  const QVector3D half_vector = (light_direction + view_direction).normalized();
  const double specular_amount = qBound(0.0, specular, 1.0);
  const double shininess_value = qMax(1.0, shininess);

  for (size_t ti = 0; ti < mesh.triangles.size(); ti++) {
    const MeshTriangle& triangle = mesh.triangles.at(ti);
    ColorBytes color = triangle.color;

    if (triangle.lit) {
      const Vec3& v0 = mesh.vertices.at(triangle.i0);
      const Vec3& v1 = mesh.vertices.at(triangle.i1);
      const Vec3& v2 = mesh.vertices.at(triangle.i2);

      double sx0, sy0, sz0;
      double sx1, sy1, sz1;
      double sx2, sy2, sz2;
      mat4_transform_point_3d(projection.scene, v0.x, v0.y, v0.z, &sx0, &sy0, &sz0);
      mat4_transform_point_3d(projection.scene, v1.x, v1.y, v1.z, &sx1, &sy1, &sz1);
      mat4_transform_point_3d(projection.scene, v2.x, v2.y, v2.z, &sx2, &sy2, &sz2);

      const QVector3D edge_a(static_cast<float>(sx1 - sx0),
                             static_cast<float>(sy1 - sy0),
                             static_cast<float>(sz1 - sz0));
      const QVector3D edge_b(static_cast<float>(sx2 - sx0),
                             static_cast<float>(sy2 - sy0),
                             static_cast<float>(sz2 - sz0));
      QVector3D normal = QVector3D::crossProduct(edge_a, edge_b);
      double diffuse = 0.0;
      double specular_factor = 0.0;
      if (normal.lengthSquared() > 1e-12f) {
        normal.normalize();
        diffuse = qAbs(double(QVector3D::dotProduct(normal, light_direction)));
        const double half_dot = qAbs(double(QVector3D::dotProduct(normal, half_vector)));
        specular_factor = specular_amount
            * qPow(qBound(0.0, half_dot, 1.0), shininess_value);
      }

      const double intensity = 0.42 + (0.58 * qBound(0.0, diffuse, 1.0));
      const double alpha_scale = double(color.a) / 255.0;
      const double highlight = 255.0 * specular_factor * alpha_scale;
      color.r = static_cast<unsigned char>(qMin(255, qRound((color.r * intensity) + highlight)));
      color.g = static_cast<unsigned char>(qMin(255, qRound((color.g * intensity) + highlight)));
      color.b = static_cast<unsigned char>(qMin(255, qRound((color.b * intensity) + highlight)));
    }

    const ProjectedVertex& p0 = projected.at(triangle.i0);
    const ProjectedVertex& p1 = projected.at(triangle.i1);
    const ProjectedVertex& p2 = projected.at(triangle.i2);

    RasterizeTriangle(color_buffer, depth_buffer, buffer_width, buffer_height,
                      (p0.x - region_left) * supersample,
                      (p0.y - region_top) * supersample,
                      p0.depth,
                      (p1.x - region_left) * supersample,
                      (p1.y - region_top) * supersample,
                      p1.depth,
                      (p2.x - region_left) * supersample,
                      (p2.y - region_top) * supersample,
                      p2.depth,
                      color);
  }

  QImage region_image(region_width, region_height, QImage::Format_RGBA8888_Premultiplied);

  if (supersample == 1) {
    for (int y = 0; y < region_height; y++) {
      std::memcpy(region_image.scanLine(y),
                  &color_buffer[static_cast<size_t>(y) * region_width * 4],
                  static_cast<size_t>(region_width) * 4);
    }
  } else {
    const int sample_count = supersample * supersample;

    for (int y = 0; y < region_height; y++) {
      unsigned char* dst = region_image.scanLine(y);
      for (int x = 0; x < region_width; x++) {
        int sum_r = 0;
        int sum_g = 0;
        int sum_b = 0;
        int sum_a = 0;

        for (int sy = 0; sy < supersample; sy++) {
          const size_t row_base = static_cast<size_t>(y * supersample + sy) * buffer_width;
          for (int sx = 0; sx < supersample; sx++) {
            const size_t index = (row_base + static_cast<size_t>(x * supersample + sx)) * 4;
            sum_r += color_buffer.at(index + 0);
            sum_g += color_buffer.at(index + 1);
            sum_b += color_buffer.at(index + 2);
            sum_a += color_buffer.at(index + 3);
          }
        }

        dst[x * 4 + 0] = static_cast<unsigned char>((sum_r + (sample_count / 2)) / sample_count);
        dst[x * 4 + 1] = static_cast<unsigned char>((sum_g + (sample_count / 2)) / sample_count);
        dst[x * 4 + 2] = static_cast<unsigned char>((sum_b + (sample_count / 2)) / sample_count);
        dst[x * 4 + 3] = static_cast<unsigned char>((sum_a + (sample_count / 2)) / sample_count);
      }
    }
  }

  QPainter painter(&target);
  painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
  painter.drawImage(region_left, region_top, region_image);
  painter.end();
  return true;
}

QPainterPath BuildProjectedPath(const std::vector<Contour>& contours, Qt::FillRule fill_rule,
                                const ThreeDMeshProjection& projection,
                                double media_width, double media_height, double z) {
  QPainterPath projected_path;
  projected_path.setFillRule(fill_rule);

  for (size_t ci = 0; ci < contours.size(); ci++) {
    const Contour& contour = contours.at(ci);
    bool started = false;

    for (size_t i = 0; i < contour.points.size(); i++) {
      const Vec2& point = contour.points.at(i);
      double sx, sy, weight;
      ThreeDTransformEffect::ProjectMeshPoint(projection, point.x, point.y, z,
                                              &sx, &sy, &weight);
      const double px = sx + (media_width * 0.5);
      const double py = sy + (media_height * 0.5);

      if (!std::isfinite(px) || !std::isfinite(py)) {
        started = false;
        break;
      }

      if (!started) {
        projected_path.moveTo(px, py);
        started = true;
      } else {
        projected_path.lineTo(px, py);
      }
    }

    if (started) {
      projected_path.closeSubpath();
    }
  }

  return projected_path;
}

ThreeDTransformEffect* FindSiblingTransform(Clip* clip) {
  if (clip == nullptr) {
    return nullptr;
  }

  for (int i = 0; i < clip->effects.size(); i++) {
    Effect* effect = clip->effects.at(i).get();
    if (effect != nullptr && effect->IsEnabled() && effect->meta != nullptr
        && effect->meta->internal == EFFECT_INTERNAL_TRANSFORM_3D) {
      return static_cast<ThreeDTransformEffect*>(effect);
    }
  }
  return nullptr;
}

void BuildClipProjection(Clip* clip, double timecode, ThreeDMeshProjection* projection) {
  mat4_identity(projection->scene);
  projection->camera = nullptr;
  projection->camera_timecode = 0.0;
  projection->own_camera_distance = 2000.0;

  ThreeDTransformEffect* transform = FindSiblingTransform(clip);
  if (transform != nullptr) {
    transform->BuildMeshProjection(timecode, projection);
  }
}

bool ProjectionDiffers(const ThreeDMeshProjection& a, const ThreeDMeshProjection& b) {
  const double reference[8][3] = {
    { -100.0, -100.0, 0.0 }, { 100.0, -100.0, 0.0 },
    { 100.0, 100.0, 0.0 }, { -100.0, 100.0, 0.0 },
    { -100.0, -100.0, -64.0 }, { 100.0, -100.0, -64.0 },
    { 100.0, 100.0, -64.0 }, { -100.0, 100.0, -64.0 }
  };

  for (int i = 0; i < 8; i++) {
    double ax, ay, aw, bx, by, bw;
    ThreeDTransformEffect::ProjectMeshPoint(a, reference[i][0], reference[i][1], reference[i][2],
                                            &ax, &ay, &aw);
    ThreeDTransformEffect::ProjectMeshPoint(b, reference[i][0], reference[i][1], reference[i][2],
                                            &bx, &by, &bw);
    if (qAbs(ax - bx) > 1e-4 || qAbs(ay - by) > 1e-4 || qAbs(aw - bw) > 1e-6) {
      return true;
    }
  }
  return false;
}

} // namespace

ExtrudedTextEffect::ExtrudedTextEffect(Clip* c, const EffectMeta* em) : TextEffect(c, em) {
  // These rows stay after the Text effect's rows so saved projects still load by row position.
  EffectRow* depth_row = new EffectRow(this, tr("Extrusion Depth"));
  extrusion_depth_ = new DoubleField(depth_row, "extrusiondepth");
  extrusion_depth_->SetMinimum(0);
  extrusion_depth_->SetMaximum(128);
  extrusion_depth_->SetDefault(16);

  // 0 extrudes straight back along Z; other angles tilt the depth direction away from straight.
  EffectRow* angle_row = new EffectRow(this, tr("Extrusion Angle"));
  extrusion_angle_ = new DoubleField(angle_row, "extrusionangle");
  extrusion_angle_->SetMinimum(-360);
  extrusion_angle_->SetMaximum(360);
  extrusion_angle_->SetDefault(0);

  EffectRow* color_row = new EffectRow(this, tr("Extrusion Color"));
  extrusion_color_ = new ColorField(color_row, "extrusioncolor");
  extrusion_color_->SetValueAt(0, QColor(32, 48, 80));

  EffectRow* bevel_size_row = new EffectRow(this, tr("Bevel Size"));
  bevel_size_ = new DoubleField(bevel_size_row, "bevelsize");
  bevel_size_->SetMinimum(0);
  bevel_size_->SetMaximum(64);
  bevel_size_->SetDefault(1.5);

  EffectRow* bevel_segments_row = new EffectRow(this, tr("Bevel Segments"));
  bevel_segments_ = new DoubleField(bevel_segments_row, "bevelsegments");
  bevel_segments_->SetMinimum(1);
  bevel_segments_->SetMaximum(8);
  bevel_segments_->SetDefault(3);

  EffectRow* specular_row = new EffectRow(this, tr("Specular"));
  specular_ = new DoubleField(specular_row, "specular");
  specular_->SetMinimum(0);
  specular_->SetMaximum(100);
  specular_->SetDefault(45);

  EffectRow* shininess_row = new EffectRow(this, tr("Shininess"));
  shininess_ = new DoubleField(shininess_row, "shininess");
  shininess_->SetMinimum(1);
  shininess_->SetMaximum(128);
  shininess_->SetDefault(32);
}

bool ExtrudedTextEffect::HasExternalChange(double timecode) {
  ThreeDMeshProjection projection;
  BuildClipProjection(parent_clip, timecode, &projection);

  QVector<double> signature;
  signature.reserve(18 + (8 * 3) + 3);
  for (int i = 0; i < 16; i++) {
    signature.append(projection.scene[i]);
  }
  signature.append(projection.own_camera_distance);
  signature.append(projection.camera_timecode);

  ThreeDTransformEffect* transform = FindSiblingTransform(parent_clip);
  if (transform != nullptr) {
    double shutter_angle = 0.0;
    double shutter_phase = 0.0;
    int shutter_samples = 1;
    transform->GetMotionBlurSettings(timecode, &shutter_angle, &shutter_phase, &shutter_samples);
    signature.append(shutter_angle);
    signature.append(shutter_phase);
    signature.append(shutter_samples);
  } else {
    signature.append(0.0);
    signature.append(0.0);
    signature.append(0.0);
  }

  // Project a few points around the clip volume. Their screen positions and perspective weights
  // change whenever the 3D Transform, a 3D parent or a camera moves, so the generator redraws.
  const double reference[8][3] = {
    { -100.0, -100.0, 0.0 }, { 100.0, -100.0, 0.0 },
    { 100.0, 100.0, 0.0 }, { -100.0, 100.0, 0.0 },
    { -100.0, -100.0, -64.0 }, { 100.0, -100.0, -64.0 },
    { 100.0, 100.0, -64.0 }, { -100.0, 100.0, -64.0 }
  };

  for (int i = 0; i < 8; i++) {
    double sx, sy, weight;
    ThreeDTransformEffect::ProjectMeshPoint(projection,
                                            reference[i][0], reference[i][1], reference[i][2],
                                            &sx, &sy, &weight);
    signature.append(sx);
    signature.append(sy);
    signature.append(weight);
  }

  if (signature == external_signature_) {
    return false;
  }

  external_signature_ = signature;
  return true;
}

void ExtrudedTextEffect::RenderText(double timecode, const QPainterPath& path) {
  if (path.isEmpty() || img.isNull()) {
    return;
  }

  ThreeDMeshProjection projection;
  BuildClipProjection(parent_clip, timecode, &projection);

  const double depth_value = extrusion_depth_->GetDoubleAt(timecode);
  const double depth = qIsFinite(depth_value) ? qBound(0.0, depth_value, 128.0) : 0.0;

  const double angle_value = extrusion_angle_->GetDoubleAt(timecode);
  const double angle = qDegreesToRadians(qIsFinite(angle_value)
                                         ? qBound(-360.0, angle_value, 360.0) : 0.0);

  QColor base = extrusion_color_->GetColorAt(timecode);
  if (!base.isValid()) {
    base = QColor(32, 48, 80);
  }

  QColor face_color = set_color_button->GetColorAt(timecode);
  if (!face_color.isValid()) {
    face_color = QColor(255, 255, 255);
  }

  const double bevel_value = bevel_size_->GetDoubleAt(timecode);
  const double bevel = qIsFinite(bevel_value) ? qBound(0.0, bevel_value, 64.0) : 0.0;

  const double bevel_segments_value = bevel_segments_->GetDoubleAt(timecode);
  const int bevel_segments = qIsFinite(bevel_segments_value)
      ? qBound(1, qRound(bevel_segments_value), 8) : 3;

  const double specular_value = specular_->GetDoubleAt(timecode);
  const double specular = qIsFinite(specular_value)
      ? qBound(0.0, specular_value, 100.0) / 100.0 : 0.45;

  const double shininess_value = shininess_->GetDoubleAt(timecode);
  const double shininess = qIsFinite(shininess_value)
      ? qBound(1.0, shininess_value, 128.0) : 32.0;

  const double media_width = img.width();
  const double media_height = img.height();

  // The Text generator builds its path in image pixels. The 3D Transform works in clip-local
  // coordinates with (0,0) at the clip centre, so move the glyphs there before building the mesh.
  QPainterPath local_path = path;
  local_path.translate(-media_width * 0.5, -media_height * 0.5);

  const std::vector<Contour> contours = ExtractContours(local_path);
  if (contours.empty()) {
    return;
  }

  // Extrusion goes back from the text face. Centre the depth around z = 0 so rotation turns the
  // text around the middle of its volume instead of around its front surface.
  const double back_x = qSin(angle) * depth;
  const double back_z = -qCos(angle) * depth;
  const double front_z = (depth > 0.0) ? (-back_z * 0.5) : 0.0;
  const double rear_z = (depth > 0.0) ? (back_z * 0.5) : 0.0;

  // Limit the bevel to a small part of the font height so thin glyph strokes keep a solid face.
  const double max_bevel = qMax(0.0, QFontMetrics(font).height() * 0.025);
  const double effective_bevel = qMin(bevel, max_bevel);
  const bool use_bevel = (depth > 0.0 && effective_bevel > 0.0);
  const double bevel_fraction = use_bevel ? qMin(0.45, effective_bevel / depth) : 0.0;

  std::vector<Contour> inset_contours = contours;
  if (use_bevel) {
    for (size_t ci = 0; ci < contours.size(); ci++) {
      inset_contours[ci] = OffsetContourIntoFill(contours[ci], local_path, effective_bevel);
    }
  }

  Mesh mesh;

  AddPlanarFace(mesh, inset_contours, local_path.fillRule(), front_z, 0.0, 0.0,
                PremultipliedColor(face_color));

  if (depth > 0.0) {
    AddPlanarFace(mesh, inset_contours, local_path.fillRule(), rear_z, back_x, 0.0,
                  ScaledPremultipliedColor(base, 0.55));

    if (use_bevel) {
      const ColorBytes side_color = PremultipliedColor(base);
      AddBevel(mesh, contours, inset_contours, true, bevel_segments, bevel_fraction,
               back_x, 0.0, front_z, back_z, side_color);
      AddBevel(mesh, contours, inset_contours, false, bevel_segments, bevel_fraction,
               back_x, 0.0, front_z, back_z, side_color);
      AddWalls(mesh, contours, bevel_fraction, 1.0 - bevel_fraction,
               back_x, 0.0, front_z, back_z, side_color);
    } else {
      AddWalls(mesh, contours, 0.0, 1.0, back_x, 0.0, front_z, back_z,
               PremultipliedColor(base));
    }
  }

  // Outline stroke sits just behind the face fill, so only its outer half shows, matching the
  // 2D Text generator's outline.
  const double outline_value = outline_width->GetDoubleAt(timecode);
  const int max_outline = qMax(1, qMax(img.width(), img.height())) * 2;
  const int outline_width_val = qIsFinite(outline_value)
      ? qBound(0, qCeil(qBound(0.0, outline_value, double(max_outline))), max_outline)
      : 0;

  if (outline_bool->GetBoolAt(timecode) && outline_width_val > 0) {
    QPainterPathStroker stroker;
    stroker.setWidth(outline_width_val);
    stroker.setJoinStyle(Qt::BevelJoin);
    stroker.setCapStyle(Qt::FlatCap);

    QPainterPath stroked = stroker.createStroke(local_path);
    if (!stroked.isEmpty()) {
      stroked.setFillRule(Qt::WindingFill);
      const std::vector<Contour> outline_contours = ExtractContours(stroked);
      QColor outline_color_value = outline_color->GetColorAt(timecode);
      if (!outline_color_value.isValid()) {
        outline_color_value = QColor(0, 0, 0);
      }
      AddPlanarFace(mesh, outline_contours, stroked.fillRule(),
                    front_z - kOutlineZOffset, 0.0, 0.0,
                    PremultipliedColor(outline_color_value));
    }
  }

  // Sample the whole 3D mesh at the sibling 3D Transform's shutter times and average the
  // premultiplied RGBA results. This blurs rotation, perspective and extrusion together.
  QVector<ThreeDMeshProjection> sample_projections;
  ThreeDTransformEffect* transform = FindSiblingTransform(parent_clip);
  if (transform != nullptr && parent_clip != nullptr && parent_clip->sequence != nullptr) {
    Sequence* sequence = parent_clip->sequence;
    QVector<double> sample_offsets;
    if (sequence->frame_rate > 0.0 && transform->GetMotionBlurOffsets(timecode, sample_offsets)
        && sample_offsets.size() > 1) {
      QVector<ThreeDMeshProjection> candidates;
      candidates.reserve(sample_offsets.size());
      bool moving = false;
      for (int i = 0; i < sample_offsets.size(); i++) {
        ThreeDMeshProjection sample_projection;
        const double sample_time = timecode + (sample_offsets.at(i) / sequence->frame_rate);
        if (transform->BuildMeshProjection(sample_time, &sample_projection)) {
          if (ProjectionDiffers(sample_projection, projection)) {
            moving = true;
          }
          candidates.append(sample_projection);
        } else {
          candidates.append(projection);
        }
      }

      // Field evaluation stores values in the fields' persistent data. Restore the real time.
      BuildClipProjection(parent_clip, timecode, &projection);
      double restored_x, restored_y, restored_w;
      ThreeDTransformEffect::ProjectMeshPoint(projection, 0.0, 0.0, 0.0,
                                              &restored_x, &restored_y, &restored_w);

      if (moving) {
        sample_projections = candidates;
      }
    }
  }

  auto render_sample = [&](QImage& target, const ThreeDMeshProjection& sample_projection) {
    // Shadow follows the projected front face, so it stays attached in 3D.
    const QPainterPath projected_path = BuildProjectedPath(contours, local_path.fillRule(),
                                                           sample_projection, media_width, media_height,
                                                           front_z);
    if (!projected_path.isEmpty()) {
      DrawTextShadowTo(target, timecode, projected_path);
    }
    RenderMeshToImage(target, mesh, sample_projection, media_width, media_height,
                      specular, shininess);
  };

  if (sample_projections.isEmpty()) {
    render_sample(img, projection);
  } else {
    img.fill(Qt::transparent);
    QImage accumulated(img.size(), QImage::Format_RGBA8888_Premultiplied);
    accumulated.fill(Qt::transparent);
    QImage sample_image(img.size(), QImage::Format_RGBA8888_Premultiplied);
    const double sample_weight = 1.0 / double(sample_projections.size());

    QPainter accumulator(&accumulated);
    accumulator.setCompositionMode(QPainter::CompositionMode_Plus);
    for (int i = 0; i < sample_projections.size(); i++) {
      sample_image.fill(Qt::transparent);
      render_sample(sample_image, sample_projections.at(i));
      accumulator.setOpacity(sample_weight);
      accumulator.drawImage(0, 0, sample_image);
    }
    accumulator.end();
    img = accumulated;
  }
}
