#include "maskeffect.h"

#include <QImage>
#include <QPainter>
#include <QtMath>
#include <cmath>
#include <cstring>

#include "global/parallel.h"
#include "timeline/clip.h"
#include "project/media.h"
#include "project/footage.h"

namespace {

struct ColorSample {
  float r, g, b;
};

void scaled_mask_size(int width, int height, int max_dim, int& out_w, int& out_h) {
  const double scale = qMin(1.0, double(max_dim) / double(qMax(width, height)));
  out_w = qMax(1, qRound(width * scale));
  out_h = qMax(1, qRound(height * scale));
}

/// Box blur a float mask in place. Edges use clamp addressing so the mask stays the same size.
void blur_mask(QVector<float>& mask, int w, int h, int radius) {
  if (w <= 0 || h <= 0 || mask.size() != w * h || radius <= 0) {
    return;
  }
  radius = qMin(radius, qMax(w, h));

  // The caller may share this vector (for example the previous auto mask). Detach once on the
  // calling thread before worker threads write to it.
  mask.detach();
  QVector<float> temp(w * h);
  const float window = float((radius * 2) + 1);
  float* mask_data = mask.data();
  float* temp_data = temp.data();

  olive::parallel_for(h, [&](int y_begin, int y_end) {
    for (int y = y_begin; y < y_end; y++) {
      const float* in = mask_data + (y * w);
      float* out = temp_data + (y * w);

      double sum = 0.0;
      for (int k = -radius; k <= radius; k++) {
        sum += in[qBound(0, k, w - 1)];
      }
      for (int x = 0; x < w; x++) {
        out[x] = float(sum / window);
        sum += in[qBound(0, x + radius + 1, w - 1)];
        sum -= in[qBound(0, x - radius, w - 1)];
      }
    }
  });

  olive::parallel_for(w, [&](int x_begin, int x_end) {
    for (int x = x_begin; x < x_end; x++) {
      double sum = 0.0;
      for (int k = -radius; k <= radius; k++) {
        sum += temp_data[qBound(0, k, h - 1) * w + x];
      }
      for (int y = 0; y < h; y++) {
        mask_data[y * w + x] = float(sum / window);
        sum += temp_data[qBound(0, y + radius + 1, h - 1) * w + x];
        sum -= temp_data[qBound(0, y - radius, h - 1) * w + x];
      }
    }
  });
}

void morph_binary(const QVector<quint8>& src, QVector<quint8>& dst, int w, int h, bool dilate) {
  dst.resize(src.size());
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      bool value = dilate ? false : true;
      for (int dy = -1; dy <= 1 && (dilate ? !value : value); dy++) {
        for (int dx = -1; dx <= 1; dx++) {
          const int yy = qBound(0, y + dy, h - 1);
          const int xx = qBound(0, x + dx, w - 1);
          const bool hit = src.at((yy * w) + xx) != 0;
          if (dilate) {
            if (hit) {
              value = true;
              break;
            }
          } else {
            if (!hit) {
              value = false;
              break;
            }
          }
        }
      }
      dst[(y * w) + x] = value ? 1 : 0;
    }
  }
}

}

MaskEffect::MaskEffect(Clip* c, const EffectMeta* em) :
  Effect(c, em),
  bezier_gizmo_(nullptr),
  path_drag_change_(nullptr),
  prev_auto_w_(0),
  prev_auto_h_(0),
  prev_auto_time_(0.0)
{
  SetFlags(Effect::ImageFlag);

  EffectRow* mode_row = new EffectRow(this, tr("Mode"));
  mode_ = new ComboField(mode_row, "mode");
  mode_->AddItem(tr("Bezier"), int(MASK_BEZIER));
  mode_->AddItem(tr("Auto Subject"), int(MASK_AUTO_SUBJECT));
  mode_->SetColumnSpan(2);

  EffectRow* path_row = new EffectRow(this, tr("Bezier Path"));
  path_ = new MaskPathField(path_row, "path");
  path_->SetColumnSpan(2);

  EffectRow* invert_row = new EffectRow(this, tr("Invert"));
  invert_ = new BoolField(invert_row, "invert");
  invert_->SetColumnSpan(2);

  EffectRow* opacity_row = new EffectRow(this, tr("Opacity"));
  opacity_ = new DoubleField(opacity_row, "opacity");
  opacity_->SetMinimum(0);
  opacity_->SetMaximum(100);
  opacity_->SetColumnSpan(2);

  EffectRow* feather_row = new EffectRow(this, tr("Feather"));
  feather_ = new DoubleField(feather_row, "feather");
  feather_->SetMinimum(0);
  feather_->SetMaximum(200);
  feather_->SetColumnSpan(2);

  EffectRow* sensitivity_row = new EffectRow(this, tr("Sensitivity"));
  sensitivity_ = new DoubleField(sensitivity_row, "sensitivity");
  sensitivity_->SetMinimum(0);
  sensitivity_->SetMaximum(100);
  sensitivity_->SetColumnSpan(2);

  EffectRow* bias_row = new EffectRow(this, tr("Center Bias"));
  center_bias_ = new DoubleField(bias_row, "centerbias");
  center_bias_->SetMinimum(0);
  center_bias_->SetMaximum(100);
  center_bias_->SetColumnSpan(2);

  EffectRow* smoothing_row = new EffectRow(this, tr("Temporal Smoothing"));
  temporal_smoothing_ = new DoubleField(smoothing_row, "smoothing");
  temporal_smoothing_->SetMinimum(0);
  temporal_smoothing_->SetMaximum(100);
  temporal_smoothing_->SetColumnSpan(2);

  mode_->SetValueAt(0, int(MASK_BEZIER));
  invert_->SetValueAt(0, false);
  opacity_->SetDefault(100);
  feather_->SetDefault(0);
  sensitivity_->SetDefault(50);
  center_bias_->SetDefault(60);
  temporal_smoothing_->SetDefault(35);

  bezier_gizmo_ = add_gizmo(GIZMO_TYPE_BEZIER);
  bezier_gizmo_->color = QColor(70, 190, 255);

  connect(mode_, SIGNAL(DataChanged(const QVariant&)), this, SLOT(update_ui()));
  connect(path_, SIGNAL(PathEdited()), this, SLOT(switch_to_bezier()));
  update_ui();
}

void MaskEffect::update_ui() {
  const double time = (parent_clip != nullptr && parent_clip->sequence != nullptr) ? mode_->Now() : 0.0;
  const int mode = mode_->GetValueAt(time).toInt();
  const bool bezier = (mode == MASK_BEZIER);
  // Keep the path row active so its Reset/Add Point buttons work in either mode. Editing the path
  // switches the mask back to Bezier mode automatically.
  path_->SetEnabled(true);
  sensitivity_->SetEnabled(!bezier);
  center_bias_->SetEnabled(!bezier);
  temporal_smoothing_->SetEnabled(!bezier);
}

void MaskEffect::switch_to_bezier() {
  const double time = (parent_clip != nullptr && parent_clip->sequence != nullptr) ? mode_->Now() : 0.0;
  if (mode_->GetValueAt(time).toInt() == MASK_BEZIER) {
    return;
  }
  KeyframeDataChange* kdc = new KeyframeDataChange(mode_);
  mode_->SetValueAt(time, int(MASK_BEZIER));
  kdc->SetNewKeyframes();
  olive::UndoStack.push(kdc);
  update_ui();
}

QPainterPath MaskEffect::build_bezier_path(const QVector<MaskBezierPoint>& points,
                                           int width, int height) const {
  QPainterPath path;
  if (points.isEmpty()) {
    return path;
  }

  path.moveTo(points.at(0).x * width, points.at(0).y * height);
  for (int i = 0; i < points.size(); i++) {
    const MaskBezierPoint& p = points.at(i);
    const MaskBezierPoint& next = points.at((i + 1) % points.size());
    path.cubicTo(p.out_x * width, p.out_y * height,
                 next.in_x * width, next.in_y * height,
                 next.x * width, next.y * height);
  }
  path.closeSubpath();
  return path;
}

bool MaskEffect::build_bezier_mask(double timecode, int width, int height,
                                   QVector<float>& mask, int& mask_w, int& mask_h) {
  const QVector<MaskBezierPoint> points = path_->GetPointsAt(timecode);
  if (points.size() < 2) {
    return false;
  }

  int sw = 1;
  int sh = 1;
  scaled_mask_size(width, height, 512, sw, sh);

  QImage image(sw, sh, QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::transparent);

  QPainter painter(&image);
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setPen(Qt::NoPen);
  painter.setBrush(Qt::white);
  painter.drawPath(build_bezier_path(points, sw, sh));
  painter.end();

  mask.resize(sw * sh);
  for (int y = 0; y < sh; y++) {
    const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
    float* out = mask.data() + (y * sw);
    for (int x = 0; x < sw; x++) {
      out[x] = float(qAlpha(line[x])) / 255.0f;
    }
  }

  const double feather = qMax(0.0, feather_->GetDoubleAt(timecode));
  if (feather > 0.0) {
    int radius = qMax(1, qRound(feather * double(sw) / double(width)));
    radius = qMin(radius, qMax(sw, sh));
    blur_mask(mask, sw, sh, radius);
  }

  mask_w = sw;
  mask_h = sh;
  return true;
}

bool MaskEffect::build_auto_mask(double timecode, const uint8_t* input,
                                 int width, int height, int stride,
                                 QVector<float>& mask, int& mask_w, int& mask_h) {
  const double sensitivity = qBound(0.0, sensitivity_->GetDoubleAt(timecode), 100.0);
  const double center_bias = qBound(0.0, center_bias_->GetDoubleAt(timecode), 100.0) * 0.01;
  const double temporal = qBound(0.0, temporal_smoothing_->GetDoubleAt(timecode), 100.0) * 0.01;
  const double feather = qMax(0.0, feather_->GetDoubleAt(timecode));

  int sw = 1;
  int sh = 1;
  scaled_mask_size(width, height, 160, sw, sh);
  const int n = sw * sh;
  if (n < 4) {
    prev_auto_mask_.clear();
    return false;
  }

  // Downsample the frame by averaging the corner pixels of each source cell. This is cheap and
  // avoids aliasing coloured details into the background palette.
  QVector<float> red(n);
  QVector<float> green(n);
  QVector<float> blue(n);
  float* red_data = red.data();
  float* green_data = green.data();
  float* blue_data = blue.data();

  olive::parallel_for(sh, [&](int sy_begin, int sy_end) {
    for (int sy = sy_begin; sy < sy_end; sy++) {
      const double sy0 = (double(sy) * height) / sh;
      const double sy1 = (double(sy + 1) * height) / sh;
      const int iy0 = qBound(0, int(sy0), height - 1);
      const int iy1 = qBound(0, int(sy1), height - 1);
      const uint8_t* row0 = input + (size_t(iy0) * size_t(stride) * 4);
      const uint8_t* row1 = input + (size_t(iy1) * size_t(stride) * 4);

      for (int sx = 0; sx < sw; sx++) {
        const double sx0 = (double(sx) * width) / sw;
        const double sx1 = (double(sx + 1) * width) / sw;
        const int ix0 = qBound(0, int(sx0), width - 1) * 4;
        const int ix1 = qBound(0, int(sx1), width - 1) * 4;

        const int idx = (sy * sw) + sx;
        red_data[idx] = float(row0[ix0] + row0[ix1] + row1[ix0] + row1[ix1]) * 0.25f;
        green_data[idx] = float(row0[ix0 + 1] + row0[ix1 + 1] + row1[ix0 + 1] + row1[ix1 + 1]) * 0.25f;
        blue_data[idx] = float(row0[ix0 + 2] + row0[ix1 + 2] + row1[ix0 + 2] + row1[ix1 + 2]) * 0.25f;
      }
    }
  });

  // Collect border pixels as the background colour model.
  const int band = qMax(1, qMin(sw, sh) / 24);
  QVector<ColorSample> samples;
  samples.reserve((sw * 2) + (sh * 2));
  for (int sy = 0; sy < sh; sy++) {
    for (int sx = 0; sx < sw; sx++) {
      if (sx < band || sx >= sw - band || sy < band || sy >= sh - band) {
        const int idx = (sy * sw) + sx;
        ColorSample sample;
        sample.r = red.at(idx);
        sample.g = green.at(idx);
        sample.b = blue.at(idx);
        samples.append(sample);
      }
    }
  }
  if (samples.isEmpty()) {
    prev_auto_mask_.clear();
    return false;
  }

  // k-means background palette (a few centres cover gradients and multi-coloured borders).
  const int k = qMin(8, qMax(1, samples.size()));
  QVector<ColorSample> centers(k);
  for (int i = 0; i < k; i++) {
    centers[i] = samples.at((i * samples.size()) / k);
  }
  QVector<double> sum_r(k);
  QVector<double> sum_g(k);
  QVector<double> sum_b(k);
  QVector<int> counts(k);
  for (int iter = 0; iter < 6; iter++) {
    sum_r.fill(0.0);
    sum_g.fill(0.0);
    sum_b.fill(0.0);
    counts.fill(0);
    for (int s = 0; s < samples.size(); s++) {
      const ColorSample& sample = samples.at(s);
      int best = 0;
      float best_dist = 1e30f;
      for (int c = 0; c < k; c++) {
        const float dr = sample.r - centers.at(c).r;
        const float dg = sample.g - centers.at(c).g;
        const float db = sample.b - centers.at(c).b;
        const float dist = (dr * dr) + (dg * dg) + (db * db);
        if (dist < best_dist) {
          best_dist = dist;
          best = c;
        }
      }
      sum_r[best] += sample.r;
      sum_g[best] += sample.g;
      sum_b[best] += sample.b;
      counts[best]++;
    }
    for (int c = 0; c < k; c++) {
      if (counts.at(c) > 0) {
        const double inv = 1.0 / double(counts.at(c));
        centers[c].r = float(sum_r.at(c) * inv);
        centers[c].g = float(sum_g.at(c) * inv);
        centers[c].b = float(sum_b.at(c) * inv);
      }
    }
  }

  QVector<float> luminance(n);
  for (int i = 0; i < n; i++) {
    luminance[i] = (0.299f * red.at(i)) + (0.587f * green.at(i)) + (0.114f * blue.at(i));
  }

  // Saliency: colour distance from background + edge strength, weighted toward the centre.
  QVector<float> saliency(n);
  float max_saliency = 0.0f;
  for (int sy = 0; sy < sh; sy++) {
    const double ny = (((double(sy) + 0.5) / double(sh)) * 2.0) - 1.0;
    for (int sx = 0; sx < sw; sx++) {
      const int idx = (sy * sw) + sx;
      const double nx = (((double(sx) + 0.5) / double(sw)) * 2.0) - 1.0;

      float min_dist = 1e30f;
      for (int c = 0; c < k; c++) {
        const float dr = red.at(idx) - centers.at(c).r;
        const float dg = green.at(idx) - centers.at(c).g;
        const float db = blue.at(idx) - centers.at(c).b;
        const float dist = qSqrt((dr * dr) + (dg * dg) + (db * db));
        if (dist < min_dist) {
          min_dist = dist;
        }
      }
      const float color_saliency = qBound(0.0f, min_dist / 180.0f, 1.0f);

      const int xl = qMax(0, sx - 1);
      const int xr = qMin(sw - 1, sx + 1);
      const int yu = qMax(0, sy - 1);
      const int yd = qMin(sh - 1, sy + 1);
      const float gx = luminance.at((sy * sw) + xr) - luminance.at((sy * sw) + xl);
      const float gy = luminance.at((yd * sw) + sx) - luminance.at((yu * sw) + sx);
      const float edge = qBound(0.0f, float(qSqrt((gx * gx) + (gy * gy)) / 90.0), 1.0f);

      const double center = qExp(-((nx * nx) + (ny * ny)) / (2.0 * 0.55 * 0.55));
      const double weight = (1.0 - center_bias) + (center_bias * center);
      const float value = float(((0.75 * color_saliency) + (0.25 * edge)) * weight);
      saliency[idx] = value;
      if (value > max_saliency) {
        max_saliency = value;
      }
    }
  }

  if (max_saliency < 0.05f) {
    prev_auto_mask_.clear();
    return false;
  }

  for (int i = 0; i < n; i++) {
    saliency[i] /= max_saliency;
  }

  // Otsu threshold on the normalized saliency.
  int histogram[64] = { 0 };
  for (int i = 0; i < n; i++) {
    const int bin = qBound(0, int(saliency.at(i) * 63.0f), 63);
    histogram[bin]++;
  }
  double total = n;
  double sum_all = 0.0;
  for (int bin = 0; bin < 64; bin++) {
    sum_all += double(bin) * double(histogram[bin]);
  }
  double weight_bg = 0.0;
  double sum_bg = 0.0;
  double best_variance = -1.0;
  int otsu_bin = 32;
  for (int bin = 0; bin < 64; bin++) {
    weight_bg += double(histogram[bin]);
    if (weight_bg <= 0.0) {
      continue;
    }
    const double weight_fg = total - weight_bg;
    if (weight_fg <= 0.0) {
      break;
    }
    sum_bg += double(bin) * double(histogram[bin]);
    const double mean_bg = sum_bg / weight_bg;
    const double mean_fg = (sum_all - sum_bg) / weight_fg;
    const double variance = weight_bg * weight_fg * (mean_bg - mean_fg) * (mean_bg - mean_fg);
    if (variance > best_variance) {
      best_variance = variance;
      otsu_bin = bin;
    }
  }
  const double otsu = (double(otsu_bin) + 0.5) / 64.0;
  const double adjustment = ((50.0 - sensitivity) / 100.0) * 0.45;
  const double threshold = qBound(0.12, otsu + adjustment, 0.95);

  QVector<quint8> foreground(n);
  int foreground_count = 0;
  for (int i = 0; i < n; i++) {
    const bool hit = saliency.at(i) >= threshold;
    foreground[i] = hit ? 1 : 0;
    if (hit) {
      foreground_count++;
    }
  }
  if (foreground_count == 0) {
    prev_auto_mask_.clear();
    return false;
  }

  // Morphological close removes speckles and bridges small gaps.
  QVector<quint8> temporary;
  QVector<quint8> closed;
  morph_binary(foreground, temporary, sw, sh, true);
  morph_binary(temporary, closed, sw, sh, false);
  foreground = closed;

  // Fill interior holes by flooding the background from the frame border.
  QVector<quint8> outside(n, 0);
  QVector<int> queue;
  queue.reserve(n);
  auto push_outside = [&](int idx) {
    if (!foreground.at(idx) && !outside.at(idx)) {
      outside[idx] = 1;
      queue.append(idx);
    }
  };
  for (int x = 0; x < sw; x++) {
    push_outside(x);
    push_outside(((sh - 1) * sw) + x);
  }
  for (int y = 0; y < sh; y++) {
    push_outside(y * sw);
    push_outside((y * sw) + (sw - 1));
  }
  int head = 0;
  while (head < queue.size()) {
    const int idx = queue.at(head++);
    const int x = idx % sw;
    const int y = idx / sw;
    if (x > 0) push_outside(idx - 1);
    if (x < sw - 1) push_outside(idx + 1);
    if (y > 0) push_outside(idx - sw);
    if (y < sh - 1) push_outside(idx + sw);
  }
  for (int i = 0; i < n; i++) {
    if (!foreground.at(i) && !outside.at(i)) {
      foreground[i] = 1;
    }
  }

  // Connected components: keep the best centre-weighted, high-saliency component.
  QVector<quint8> visited(n, 0);
  QVector<quint8> best_component(n, 0);
  QVector<int> component;
  component.reserve(n);
  int best_area = 0;
  double best_score = -1.0;
  const int min_area = qMax(4, int(n * 0.0015));

  for (int start = 0; start < n; start++) {
    if (!foreground.at(start) || visited.at(start)) {
      continue;
    }
    component.clear();
    component.append(start);
    visited[start] = 1;
    double sum_saliency = 0.0;
    double sum_x = 0.0;
    double sum_y = 0.0;
    int comp_head = 0;
    while (comp_head < component.size()) {
      const int idx = component.at(comp_head++);
      const int x = idx % sw;
      const int y = idx / sw;
      sum_saliency += saliency.at(idx);
      sum_x += x;
      sum_y += y;

      if (x > 0) {
        const int nb = idx - 1;
        if (foreground.at(nb) && !visited.at(nb)) {
          visited[nb] = 1;
          component.append(nb);
        }
      }
      if (x < sw - 1) {
        const int nb = idx + 1;
        if (foreground.at(nb) && !visited.at(nb)) {
          visited[nb] = 1;
          component.append(nb);
        }
      }
      if (y > 0) {
        const int nb = idx - sw;
        if (foreground.at(nb) && !visited.at(nb)) {
          visited[nb] = 1;
          component.append(nb);
        }
      }
      if (y < sh - 1) {
        const int nb = idx + sw;
        if (foreground.at(nb) && !visited.at(nb)) {
          visited[nb] = 1;
          component.append(nb);
        }
      }
    }

    const int area = component.size();
    if (area < min_area) {
      continue;
    }

    const double cx = ((sum_x / area + 0.5) / sw * 2.0) - 1.0;
    const double cy = ((sum_y / area + 0.5) / sh * 2.0) - 1.0;
    const double center_weight = qExp(-((cx * cx) + (cy * cy)) / (2.0 * 0.7 * 0.7));
    const double mean_saliency = sum_saliency / double(area);
    const double score = double(area) * (mean_saliency + 0.01) * center_weight;

    if (score > best_score) {
      best_score = score;
      best_area = area;
      best_component.fill(0);
      for (int c = 0; c < component.size(); c++) {
        best_component[component.at(c)] = 1;
      }
    }
  }

  if (best_area <= 0 || best_area >= int(n * 0.98)) {
    prev_auto_mask_.clear();
    return false;
  }

  mask.resize(n);
  for (int i = 0; i < n; i++) {
    mask[i] = best_component.at(i) ? 1.0f : 0.0f;
  }

  // Temporal smoothing blends with the previous frame's mask when frames are close in time.
  if (temporal > 0.0
      && prev_auto_mask_.size() == n
      && prev_auto_w_ == sw
      && prev_auto_h_ == sh) {
    const double delta = timecode - prev_auto_time_;
    if (delta != 0.0 && qAbs(delta) < 0.5) {
      const double amount = 0.85 * temporal;
      for (int i = 0; i < n; i++) {
        mask[i] = float((prev_auto_mask_.at(i) * amount) + (mask.at(i) * (1.0 - amount)));
      }
    }
  }
  prev_auto_mask_ = mask;
  prev_auto_w_ = sw;
  prev_auto_h_ = sh;
  prev_auto_time_ = timecode;

  if (feather > 0.0) {
    int radius = qMax(1, qRound(feather * double(sw) / double(width)));
    radius = qMin(radius, qMax(sw, sh));
    blur_mask(mask, sw, sh, radius);
  }

  mask_w = sw;
  mask_h = sh;
  return true;
}

void MaskEffect::apply_small_mask(uint8_t* output, int width, int height, int stride,
                                  const QVector<float>& mask, int sw, int sh,
                                  bool invert, double opacity, bool premultiplied) const {
  if (sw <= 0 || sh <= 0 || mask.size() != sw * sh || width <= 0 || height <= 0 || stride < width) {
    return;
  }
  opacity = qBound(0.0, opacity, 1.0);
  if (!invert && opacity <= 0.0) {
    return;
  }

  QVector<int> ix0(width);
  QVector<int> ix1(width);
  QVector<float> tx(width);
  for (int x = 0; x < width; x++) {
    const double fx = (((double(x) + 0.5) * sw) / width) - 0.5;
    int x0 = int(qFloor(fx));
    int x1 = x0 + 1;
    float t = float(fx - x0);
    if (x0 < 0) {
      x0 = 0;
      x1 = 0;
      t = 0.0f;
    }
    if (x1 >= sw) {
      x1 = sw - 1;
      if (x0 >= sw) {
        x0 = sw - 1;
      }
      t = 0.0f;
    }
    ix0[x] = x0;
    ix1[x] = x1;
    tx[x] = t;
  }

  const float opacity_f = float(opacity);
  const float* mask_data = mask.constData();
  olive::parallel_for(height, [&](int y_begin, int y_end) {
    for (int y = y_begin; y < y_end; y++) {
      const double fy = (((double(y) + 0.5) * sh) / height) - 0.5;
      int y0 = int(qFloor(fy));
      int y1 = y0 + 1;
      float ty = float(fy - y0);
      if (y0 < 0) {
        y0 = 0;
        y1 = 0;
        ty = 0.0f;
      }
      if (y1 >= sh) {
        y1 = sh - 1;
        if (y0 >= sh) {
          y0 = sh - 1;
        }
        ty = 0.0f;
      }

      const float* mask_row0 = mask_data + (y0 * sw);
      const float* mask_row1 = mask_data + (y1 * sw);
      uint8_t* row = output + (size_t(y) * size_t(stride) * 4);

      for (int x = 0; x < width; x++) {
        const int x0 = ix0.at(x);
        const int x1 = ix1.at(x);
        const float t = tx.at(x);
        const float m0 = mask_row0[x0] + ((mask_row0[x1] - mask_row0[x0]) * t);
        const float m1 = mask_row1[x0] + ((mask_row1[x1] - mask_row1[x0]) * t);
        float m = m0 + ((m1 - m0) * ty);
        m = qBound(0.0f, m, 1.0f);
        if (invert) {
          m = 1.0f - m;
        }
        const float effective = 1.0f - ((1.0f - m) * opacity_f);
        if (effective >= 0.9999f) {
          continue;
        }

        const int base = x * 4;
        const int alpha = row[base + 3];
        const int new_alpha = qBound(0, qRound(double(alpha) * double(effective)), 255);
        row[base + 3] = uint8_t(new_alpha);
        if (premultiplied) {
          for (int c = 0; c < 3; c++) {
            row[base + c] = uint8_t(qBound(0, qRound(double(row[base + c]) * double(effective)), 255));
          }
        }
      }
    }
  });
}

void MaskEffect::process_image(double timecode, uint8_t* input, uint8_t* output, int size,
                               int width, int height, int stride) {
  QMutexLocker process_locker(&process_mutex_);
  if (input == nullptr || output == nullptr || size <= 0
      || width <= 0 || height <= 0 || stride < width) {
    return;
  }
  if (output != input) {
    memcpy(output, input, size_t(size));
  }
  if (!IsEnabled()) {
    return;
  }

  const int mode = mode_->GetValueAt(timecode).toInt();
  const bool invert = invert_->GetBoolAt(timecode);
  const double opacity = qBound(0.0, opacity_->GetDoubleAt(timecode) * 0.01, 1.0);
  bool premultiplied = false;
  if (parent_clip != nullptr && parent_clip->media() != nullptr
      && parent_clip->media()->get_type() == MEDIA_TYPE_FOOTAGE) {
    Footage* footage = parent_clip->media()->to_footage();
    if (footage != nullptr) {
      premultiplied = footage->alpha_is_premultiplied;
    }
  }

  QVector<float> mask;
  int sw = 0;
  int sh = 0;
  bool has_mask;
  if (mode == MASK_AUTO_SUBJECT) {
    has_mask = build_auto_mask(timecode, output, width, height, stride, mask, sw, sh);
  } else {
    has_mask = build_bezier_mask(timecode, width, height, mask, sw, sh);
  }
  if (!has_mask) {
    return;
  }

  apply_small_mask(output, width, height, stride, mask, sw, sh,
                   invert, opacity, premultiplied);
}

bool MaskEffect::are_gizmos_enabled() {
  return mode_->GetValueAt(0).toInt() == MASK_BEZIER;
}

void MaskEffect::gizmo_draw(double timecode, GLTextureCoords& coords) {
  if (bezier_gizmo_ == nullptr) {
    return;
  }

  if (mode_->GetValueAt(timecode).toInt() != MASK_BEZIER) {
    bezier_gizmo_->world_pos.clear();
    bezier_gizmo_->screen_pos.clear();
    return;
  }

  const QVector<MaskBezierPoint> points = path_->GetPointsAt(timecode);
  if (points.isEmpty()) {
    bezier_gizmo_->world_pos.clear();
    bezier_gizmo_->screen_pos.clear();
    return;
  }

  const int count = points.size() * 3;
  bezier_gizmo_->world_pos.resize(count);
  bezier_gizmo_->screen_pos.resize(count);

  auto map_point = [&](double u, double v) {
    const double x = (double(coords.vertexTopLeftX) * (1.0 - u) * (1.0 - v))
                   + (double(coords.vertexTopRightX) * u * (1.0 - v))
                   + (double(coords.vertexBottomLeftX) * (1.0 - u) * v)
                   + (double(coords.vertexBottomRightX) * u * v);
    const double y = (double(coords.vertexTopLeftY) * (1.0 - u) * (1.0 - v))
                   + (double(coords.vertexTopRightY) * u * (1.0 - v))
                   + (double(coords.vertexBottomLeftY) * (1.0 - u) * v)
                   + (double(coords.vertexBottomRightY) * u * v);
    return QPoint(qRound(x), qRound(y));
  };

  for (int i = 0; i < points.size(); i++) {
    const MaskBezierPoint& p = points.at(i);
    bezier_gizmo_->world_pos[(i * 3) + 0] = map_point(p.x, p.y);
    bezier_gizmo_->world_pos[(i * 3) + 1] = map_point(p.in_x, p.in_y);
    bezier_gizmo_->world_pos[(i * 3) + 2] = map_point(p.out_x, p.out_y);
  }
}

void MaskEffect::gizmo_move(EffectGizmo* gizmo, int x_movement, int y_movement,
                            double timecode, bool done) {
  if (gizmo != bezier_gizmo_ || mode_->GetValueAt(timecode).toInt() != MASK_BEZIER) {
    return;
  }
  if (done && path_drag_change_ == nullptr) {
    return;
  }
  if (!done && path_drag_change_ == nullptr && x_movement == 0 && y_movement == 0) {
    return;
  }
  if (!done && path_drag_change_ == nullptr) {
    path_drag_change_ = new KeyframeDataChange(path_);
  }

  const int selected = gizmo->selected_point;
  const int index = (selected >= 0) ? (selected / 3) : -1;
  const int kind = (selected >= 0) ? (selected % 3) : -1;
  QVector<MaskBezierPoint> points = path_->GetPointsAt(timecode);

  if (parent_clip == nullptr) {
    return;
  }
  if (index >= 0 && index < points.size()) {
    const double dx = double(x_movement) / double(qMax(1, parent_clip->media_width()));
    const double dy = double(y_movement) / double(qMax(1, parent_clip->media_height()));

    MaskBezierPoint& p = points[index];
    if (kind == 0) {
      const double old_x = p.x;
      const double old_y = p.y;
      p.x = qBound(0.0, p.x + dx, 1.0);
      p.y = qBound(0.0, p.y + dy, 1.0);
      const double adx = p.x - old_x;
      const double ady = p.y - old_y;
      p.in_x = qBound(-1.0, p.in_x + adx, 2.0);
      p.in_y = qBound(-1.0, p.in_y + ady, 2.0);
      p.out_x = qBound(-1.0, p.out_x + adx, 2.0);
      p.out_y = qBound(-1.0, p.out_y + ady, 2.0);
    } else if (kind == 1) {
      p.in_x = qBound(-1.0, p.in_x + dx, 2.0);
      p.in_y = qBound(-1.0, p.in_y + dy, 2.0);
    } else if (kind == 2) {
      p.out_x = qBound(-1.0, p.out_x + dx, 2.0);
      p.out_y = qBound(-1.0, p.out_y + dy, 2.0);
    }
    path_->SetPointsAt(timecode, points);
  }

  if (done && path_drag_change_ != nullptr) {
    path_drag_change_->SetNewKeyframes();
    olive::UndoStack.push(path_drag_change_);
    path_drag_change_ = nullptr;
  }
}
