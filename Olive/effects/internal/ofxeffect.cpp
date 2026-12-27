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

#include "ofxeffect.h"

#include <QColor>
#include <QCoreApplication>
#include <QDebug>
#include <QImage>
#include <QMetaObject>
#include <QOpenGLContext>
#include <QPointer>
#include <QThread>

#include "effects/fields/buttonfield.h"
#include "rendering/renderfunctions.h"
#include "project/footage.h"
#include "timeline/clip.h"
#include "timeline/sequence.h"

/**
 * Color field that keeps the alpha value in saved project files
 *
 * ColorField stores colors as QColor::name() (#rrggbb), which drops alpha. OFX RGBA parameters
 * need all four components, so this subclass saves #aarrggbb instead.
 */
class OfxColorField : public ColorField {
public:
  OfxColorField(EffectRow* parent, const QString& id) : ColorField(parent, id) {}

  virtual QVariant ConvertStringToValue(const QString& s) override {
    return QColor(s);
  }

  virtual QString ConvertValueToString(const QVariant& v) override {
    return v.value<QColor>().name(QColor::HexArgb);
  }
};

OfxEffect::OfxEffect(Clip* c, const EffectMeta* em) :
  Effect(c, em),
  plugin_index_(-1),
  info_(nullptr),
  instance_(nullptr),
  inst_width_(0),
  inst_height_(0),
  inst_project_width_(0),
  inst_project_height_(0),
  inst_fps_(0.0),
  out_tex_(nullptr),
  out_tex_width_(0),
  out_tex_height_(0),
  render_playhead_(-1),
  render_time_frames_(0.0)
{
  SetFlags(OfxFlag);

  if (em == nullptr) return;
  plugin_index_ = em->ofx_index;
  if (plugin_index_ < 0) return;
  const OfxPluginInfo* info = ofx_plugin_info(plugin_index_);
  if (info == nullptr) return;

  // keep a stable pointer: the registry is fully built before any effect is created
  info_ = info;
  build_rows();
}

OfxEffect::~OfxEffect() {
  QMutexLocker locker(&mutex_);
  destroy_instance();
  if (out_tex_ != nullptr) {
    delete out_tex_;
    out_tex_ = nullptr;
  }
}

void OfxEffect::refresh() {
  // Parameter values are pushed into the plug-in on every render, so nothing has to be reloaded
  // here. Keeping the instance alive preserves the plug-in's internal caches while the user
  // drags a slider.
}

bool OfxEffect::IsValid() const {
  return info_ != nullptr;
}

bool OfxEffect::CanRenderWithoutInput() const {
  return info_ != nullptr && info_->is_generator;
}

bool OfxEffect::SupportsOpenGL() const {
  if (info_ == nullptr) return false;
  if (instance_ != nullptr) {
    return ofx_instance_supports_opengl(instance_) && ofx_instance_gl_depth(instance_) >= 0;
  }
  return info_->supports_opengl && info_->gl_depth >= 0;
}

bool OfxEffect::SupportsCPU() const {
  if (info_ == nullptr) return false;
  if (instance_ != nullptr) return ofx_instance_supports_cpu(instance_);
  return info_->supports_cpu;
}

void OfxEffect::destroy_instance() {
  if (instance_ != nullptr) {
    ofx_instance_set_param_changed_callback(instance_, nullptr, nullptr);
    ofx_instance_set_frame_request_callback(instance_, nullptr, nullptr);
    ofx_instance_destroy(instance_);
    instance_ = nullptr;
  }
}

void OfxEffect::add_binding(int param_index, int kind, EffectField* f0, EffectField* f1,
                            EffectField* f2, EffectField* f3) {
  Binding b;
  b.param_index = param_index;
  b.kind = kind;
  b.fields[0] = f0;
  b.fields[1] = f1;
  b.fields[2] = f2;
  b.fields[3] = f3;
  bindings_.append(b);
}

EffectRow* OfxEffect::make_row(const QString& label, const OfxParamInfo& p) {
  EffectRow* row = new EffectRow(this, label);
  if (!p.section.empty()) {
    row->SetSection(QString::fromUtf8(p.section.c_str()), p.section_open);
  }
  return row;
}

void OfxEffect::build_rows() {
  if (info_ == nullptr) return;

  for (int pi = 0; pi < int(info_->params.size()); pi++) {
    const OfxParamInfo& p = info_->params[pi];
    if (p.secret) continue;

    const QString name = QString::fromUtf8(p.name.c_str());
    const QString type = QString::fromLatin1(p.type.c_str());
    QString label = QString::fromUtf8(p.label.c_str());
    if (label.isEmpty()) label = name;
    if (name.isEmpty()) continue;

    if (type == QLatin1String(kOfxParamTypeDouble)) {
      EffectRow* row = make_row(label, p);
      DoubleField* f = new DoubleField(row, name);
      f->SetDefault(p.defaults[0]);
      if (p.has_min) f->SetMinimum(p.min_val);
      if (p.has_max) f->SetMaximum(p.max_val);
      if (!p.enabled) f->SetEnabled(false);
      add_binding(pi, B_DOUBLE, f);

    } else if (type == QLatin1String(kOfxParamTypeInteger)) {
      EffectRow* row = make_row(label, p);
      DoubleField* f = new DoubleField(row, name);
      f->SetDefault(double(p.idefaults[0]));
      if (p.has_min) f->SetMinimum(p.min_val);
      if (p.has_max) f->SetMaximum(p.max_val);
      if (!p.enabled) f->SetEnabled(false);
      add_binding(pi, B_INTEGER, f);

    } else if (type == QLatin1String(kOfxParamTypeBoolean)) {
      EffectRow* row = make_row(label, p);
      BoolField* f = new BoolField(row, name);
      f->SetValueAt(0, p.idefaults[0] != 0);
      if (!p.enabled) f->SetEnabled(false);
      add_binding(pi, B_BOOL, f);

    } else if (type == QLatin1String(kOfxParamTypeChoice)) {
      EffectRow* row = make_row(label, p);
      ComboField* f = new ComboField(row, name);
      int choice_count = int(p.choices.size());
      if (choice_count == 0) {
        f->AddItem(QString(), 0);
        choice_count = 1;
      }
      for (int k = 0; k < int(p.choices.size()); k++) {
        QString item = QString::fromUtf8(p.choices[size_t(k)].c_str());
        if (item.isEmpty()) item = QString::number(k);
        f->AddItem(item, k);
      }
      int def = p.idefaults[0];
      if (def < 0 || def >= choice_count) def = 0;
      f->SetValueAt(0, def);
      if (!p.enabled) f->SetEnabled(false);
      add_binding(pi, B_CHOICE, f);

    } else if (type == QLatin1String(kOfxParamTypeRGBA) || type == QLatin1String(kOfxParamTypeRGB)) {
      EffectRow* row = make_row(label, p);
      OfxColorField* f = new OfxColorField(row, name);
      const bool has_alpha = (p.type == kOfxParamTypeRGBA);
      const double alpha = has_alpha ? p.defaults[3] : 1.0;
      const QColor color = QColor::fromRgbF(qBound(0.0, p.defaults[0], 1.0),
                                            qBound(0.0, p.defaults[1], 1.0),
                                            qBound(0.0, p.defaults[2], 1.0),
                                            qBound(0.0, alpha, 1.0));
      f->SetValueAt(0, color);
      if (!p.enabled) f->SetEnabled(false);
      add_binding(pi, has_alpha ? B_RGBA : B_RGB, f);

    } else if (type == QLatin1String(kOfxParamTypeStrChoice)) {
      // string-valued choice: a drop-down with string data (OFX 1.5)
      EffectRow* row = make_row(label, p);
      ComboField* f = new ComboField(row, name);
      QStringList options;
      for (int k = 0; k < int(p.choices.size()); k++) {
        options.append(QString::fromUtf8(p.choices[size_t(k)].c_str()));
      }
      const QString default_value = QString::fromUtf8(p.s_default.c_str());
      if (options.isEmpty()) options.append(default_value);
      int def = 0;
      for (int k = 0; k < options.size(); k++) {
        const QString opt = options.at(k);
        f->AddItem(opt.isEmpty() ? QString::number(k) : opt, opt);
        if (opt == default_value) def = k;
      }
      f->SetValueAt(0, options.at(def));
      if (!p.enabled) f->SetEnabled(false);
      add_binding(pi, B_STRCHOICE, f);

    } else if (type == QLatin1String(kOfxParamTypeString)) {
      EffectRow* row = make_row(label, p);
      StringField* f = new StringField(row, name, false);
      f->SetValueAt(0, QString::fromUtf8(p.s_default.c_str()));
      if (!p.enabled) f->SetEnabled(false);
      add_binding(pi, B_STRING, f);

    } else if (type == QLatin1String(kOfxParamTypeDouble2D) || type == QLatin1String(kOfxParamTypeDouble3D)) {
      EffectRow* row = make_row(label, p);
      DoubleField* fx = new DoubleField(row, name + "_x");
      fx->SetDefault(p.defaults[0]);
      DoubleField* fy = new DoubleField(row, name + "_y");
      fy->SetDefault(p.defaults[1]);
      if (!p.enabled) {
        fx->SetEnabled(false);
        fy->SetEnabled(false);
      }
      if (type == QLatin1String(kOfxParamTypeDouble3D)) {
        DoubleField* fz = new DoubleField(row, name + "_z");
        fz->SetDefault(p.defaults[2]);
        if (!p.enabled) fz->SetEnabled(false);
        add_binding(pi, B_DOUBLE3, fx, fy, fz);
      } else {
        add_binding(pi, B_DOUBLE2, fx, fy);
      }

    } else if (type == QLatin1String(kOfxParamTypeInteger2D) || type == QLatin1String(kOfxParamTypeInteger3D)) {
      EffectRow* row = make_row(label, p);
      DoubleField* fx = new DoubleField(row, name + "_x");
      fx->SetDefault(double(p.idefaults[0]));
      DoubleField* fy = new DoubleField(row, name + "_y");
      fy->SetDefault(double(p.idefaults[1]));
      if (!p.enabled) {
        fx->SetEnabled(false);
        fy->SetEnabled(false);
      }
      if (type == QLatin1String(kOfxParamTypeInteger3D)) {
        DoubleField* fz = new DoubleField(row, name + "_z");
        fz->SetDefault(double(p.idefaults[2]));
        if (!p.enabled) fz->SetEnabled(false);
        add_binding(pi, B_INT3, fx, fy, fz);
      } else {
        add_binding(pi, B_INT2, fx, fy);
      }

    }
    // Group, Page, PushButton, Custom, Bytes and unknown parameter types have no editable value
    // in Olive and are skipped here. PushButtons are added after all value rows below so the
    // saved-row order of existing projects does not change.
  }

  // OFX PushButton parameters have no value; they trigger an action in the plug-in such as
  // opening the plug-in window or loading/saving a preset.
  for (int pi = 0; pi < int(info_->params.size()); pi++) {
    const OfxParamInfo& p = info_->params[pi];
    if (p.secret || p.type != kOfxParamTypePushButton) continue;
    QString label = QString::fromUtf8(p.label.c_str());
    if (label.isEmpty()) label = QString::fromUtf8(p.name.c_str());
    if (label.isEmpty()) label = tr("Button");
    EffectRow* row = new EffectRow(this, label, false, false);
    ButtonField* field = new ButtonField(row, tr("Open"));
    if (!p.enabled) field->SetEnabled(false);
    const int param_index = pi;
    connect(field, &EffectField::Clicked, this, [this, param_index]() {
      PressButton(param_index);
    });
  }

  // Some plug-ins create their private editor window in BeginInstanceEdit instead of exposing a
  // dedicated PushButton. Give every OFX effect a button that starts that editor session.
  EffectRow* window_row = new EffectRow(this, tr("Plug-in Window"), false, false);
  ButtonField* window_field = new ButtonField(window_row, tr("Open Window"));
  connect(window_field, &EffectField::Clicked, this, [this]() {
    OpenPluginWindow();
  });
}

void OfxEffect::eval_binding(const Binding& b, double timecode, double* d, int* i, std::string* s) {
  switch (b.kind) {
  case B_DOUBLE:
    d[0] = b.fields[0]->GetValueAt(timecode).toDouble();
    break;
  case B_INTEGER:
    i[0] = qRound(b.fields[0]->GetValueAt(timecode).toDouble());
    break;
  case B_BOOL:
    i[0] = b.fields[0]->GetValueAt(timecode).toBool() ? 1 : 0;
    break;
  case B_CHOICE:
    i[0] = b.fields[0]->GetValueAt(timecode).toInt();
    break;
  case B_RGBA:
  {
    const QColor c = b.fields[0]->GetValueAt(timecode).value<QColor>();
    d[0] = c.redF();
    d[1] = c.greenF();
    d[2] = c.blueF();
    d[3] = c.alphaF();
  }
    break;
  case B_RGB:
  {
    const QColor c = b.fields[0]->GetValueAt(timecode).value<QColor>();
    d[0] = c.redF();
    d[1] = c.greenF();
    d[2] = c.blueF();
    d[3] = 1.0;
  }
    break;
  case B_DOUBLE2:
    d[0] = b.fields[0]->GetValueAt(timecode).toDouble();
    d[1] = b.fields[1]->GetValueAt(timecode).toDouble();
    break;
  case B_DOUBLE3:
    d[0] = b.fields[0]->GetValueAt(timecode).toDouble();
    d[1] = b.fields[1]->GetValueAt(timecode).toDouble();
    d[2] = b.fields[2]->GetValueAt(timecode).toDouble();
    break;
  case B_INT2:
    i[0] = qRound(b.fields[0]->GetValueAt(timecode).toDouble());
    i[1] = qRound(b.fields[1]->GetValueAt(timecode).toDouble());
    break;
  case B_INT3:
    i[0] = qRound(b.fields[0]->GetValueAt(timecode).toDouble());
    i[1] = qRound(b.fields[1]->GetValueAt(timecode).toDouble());
    i[2] = qRound(b.fields[2]->GetValueAt(timecode).toDouble());
    break;
  case B_STRING:
  case B_STRCHOICE:
  {
    const QByteArray bytes = b.fields[0]->GetValueAt(timecode).toString().toUtf8();
    *s = std::string(bytes.constData());
  }
    break;
  }
}

const OfxEffect::Binding* OfxEffect::find_binding(int param_index) const {
  for (int k = 0; k < bindings_.size(); k++) {
    if (bindings_.at(k).param_index == param_index) return &bindings_.at(k);
  }
  return nullptr;
}

void OfxEffect::evaluate_param(int param_index, double time_frames, double* d, int* i, std::string* s) {
  const Binding* b = find_binding(param_index);
  if (b == nullptr || inst_fps_ <= 0.0) return;
  eval_binding(*b, time_frames / inst_fps_, d, i, s);
}

int OfxEffect::param_key_count(int param_index) {
  const Binding* b = find_binding(param_index);
  if (b == nullptr || b->fields[0] == nullptr) return 0;
  return b->fields[0]->keyframes.size();
}

double OfxEffect::param_key_time(int param_index, int key_index) {
  const Binding* b = find_binding(param_index);
  if (b == nullptr || b->fields[0] == nullptr) return 0.0;
  if (key_index < 0 || key_index >= b->fields[0]->keyframes.size()) return 0.0;
  return double(b->fields[0]->keyframes.at(key_index).time);
}

static void ofx_effect_eval_cb(void* user, int param_index, double time_frames, double* d, int* i, std::string* s) {
  OfxEffect* self = static_cast<OfxEffect*>(user);
  if (self != nullptr) self->evaluate_param(param_index, time_frames, d, i, s);
}

static int ofx_effect_key_count_cb(void* user, int param_index) {
  OfxEffect* self = static_cast<OfxEffect*>(user);
  return (self != nullptr) ? self->param_key_count(param_index) : 0;
}

static double ofx_effect_key_time_cb(void* user, int param_index, int key_index) {
  OfxEffect* self = static_cast<OfxEffect*>(user);
  return (self != nullptr) ? self->param_key_time(param_index, key_index) : 0.0;
}

static void ofx_effect_param_changed_cb(void* user, int param_index, double time_frames,
                                        const double* d, const int* i, const char* s) {
  OfxEffect* self = static_cast<OfxEffect*>(user);
  if (self != nullptr) self->on_plugin_param_changed(param_index, time_frames, d, i, s);
}

static bool ofx_effect_frame_request_cb(void* user, double time_frames, int width, int height,
                                        std::vector<unsigned char>& rgba_topdown) {
  OfxEffect* self = static_cast<OfxEffect*>(user);
  return self != nullptr && self->provide_source_frame(time_frames, width, height, rgba_topdown);
}

void OfxEffect::RegisterCallbacks() {
  if (instance_ == nullptr) return;
  ofx_instance_set_param_callbacks(instance_, &ofx_effect_eval_cb,
                                   &ofx_effect_key_count_cb, &ofx_effect_key_time_cb, this);
  ofx_instance_set_param_changed_callback(instance_, &ofx_effect_param_changed_cb, this);
  ofx_instance_set_frame_request_callback(instance_, &ofx_effect_frame_request_cb, this);
}

bool OfxEffect::provide_source_frame(double time_frames, int width, int height,
                                     std::vector<unsigned char>& rgba_topdown) {
  if (parent_clip == nullptr || width <= 0 || height <= 0) return false;

  QMutexLocker locker(&frame_fetch_mutex_);
  if (render_playhead_ < 0) return false;

  const long current_frame = qRound64(render_time_frames_);
  const long requested_frame = qRound64(time_frames);
  if (requested_frame == current_frame) return false;

  const long requested_playhead = render_playhead_ + (requested_frame - current_frame);
  if (requested_playhead < parent_clip->timeline_in(true)
      || requested_playhead >= parent_clip->timeline_out(true)) {
    return false;
  }

  const size_t target_bytes = size_t(width) * size_t(height) * 4;
  std::map<long, std::vector<unsigned char> >::iterator cached = frame_cache_.find(requested_playhead);
  if (cached != frame_cache_.end()) {
    if (cached->second.size() != target_bytes) return false;
    rgba_topdown = cached->second;
    return true;
  }

  std::vector<unsigned char> source;
  int source_width = 0;
  int source_height = 0;
  if (!parent_clip->ReadSourceFrameAt(requested_playhead, source, source_width, source_height)) {
    return false;
  }
  if (source_width <= 0 || source_height <= 0
      || source.size() != size_t(source_width) * size_t(source_height) * 4) {
    return false;
  }

  std::vector<unsigned char> result(target_bytes, 0);
  if (source_width == width && source_height == height) {
    result.swap(source);
  } else {
    QImage image(source.data(), source_width, source_height, source_width * 4,
                 QImage::Format_RGBA8888);
    QImage scaled = image.scaled(width, height, Qt::IgnoreAspectRatio,
                                 Qt::SmoothTransformation)
                        .convertToFormat(QImage::Format_RGBA8888);
    for (int y = 0; y < height; y++) {
      memcpy(result.data() + size_t(y) * size_t(width) * 4, scaled.constScanLine(y),
             size_t(width) * 4);
    }
  }

  Media* media = parent_clip->media();
  if (media != nullptr && media->get_type() == MEDIA_TYPE_FOOTAGE) {
    Footage* footage = media->to_footage();
    if (footage != nullptr && !footage->alpha_is_premultiplied) {
      for (size_t i = 0; i + 3 < result.size(); i += 4) {
        const unsigned int alpha = result[i + 3];
        if (alpha == 255) continue;
        result[i] = static_cast<unsigned char>((result[i] * alpha + 127) / 255);
        result[i + 1] = static_cast<unsigned char>((result[i + 1] * alpha + 127) / 255);
        result[i + 2] = static_cast<unsigned char>((result[i + 2] * alpha + 127) / 255);
      }
    }
  }

  frame_cache_[requested_playhead] = result;
  rgba_topdown.swap(result);
  return rgba_topdown.size() == target_bytes;
}

void OfxEffect::sync_params(double timecode) {
  for (int k = 0; k < bindings_.size(); k++) {
    const Binding& b = bindings_.at(k);
    double d[4] = { 0.0, 0.0, 0.0, 0.0 };
    int i[4] = { 0, 0, 0, 0 };
    std::string s;
    eval_binding(b, timecode, d, i, &s);

    ofx_instance_set_param_animating(instance_, b.param_index,
                                     b.fields[0] != nullptr && !b.fields[0]->keyframes.isEmpty());

    switch (b.kind) {
    case B_DOUBLE:
      ofx_instance_set_double(instance_, b.param_index, d[0]);
      break;
    case B_INTEGER:
    case B_BOOL:
    case B_CHOICE:
      ofx_instance_set_int(instance_, b.param_index, i[0]);
      break;
    case B_RGBA:
      ofx_instance_set_rgba(instance_, b.param_index, d[0], d[1], d[2], d[3]);
      break;
    case B_RGB:
      ofx_instance_set_rgb(instance_, b.param_index, d[0], d[1], d[2]);
      break;
    case B_DOUBLE2:
      ofx_instance_set_double2(instance_, b.param_index, d[0], d[1]);
      break;
    case B_DOUBLE3:
      ofx_instance_set_double3(instance_, b.param_index, d[0], d[1], d[2]);
      break;
    case B_INT2:
      ofx_instance_set_int2(instance_, b.param_index, i[0], i[1]);
      break;
    case B_INT3:
      ofx_instance_set_int3(instance_, b.param_index, i[0], i[1], i[2]);
      break;
    case B_STRING:
    case B_STRCHOICE:
      ofx_instance_set_string(instance_, b.param_index, s);
      break;
    }
  }
}

bool OfxEffect::EnsureInstance(int width, int height, int project_width, int project_height, double fps) {
  if (instance_ != nullptr && (inst_width_ != width || inst_height_ != height
                               || inst_project_width_ != project_width || inst_project_height_ != project_height
                               || !qFuzzyCompare(inst_fps_, fps))) {
    destroy_instance();
  }
  if (instance_ == nullptr) {
    instance_ = ofx_instance_create(plugin_index_, fps, width, height, project_width, project_height);
    inst_width_ = width;
    inst_height_ = height;
    inst_project_width_ = project_width;
    inst_project_height_ = project_height;
    inst_fps_ = fps;
  }
  return instance_ != nullptr;
}

bool OfxEffect::PrepareInstance(int width, int height, int project_width, int project_height, double fps) {
  QMutexLocker locker(&mutex_);
  if (info_ == nullptr || width <= 0 || height <= 0 || project_width <= 0 || project_height <= 0 || fps <= 0.0) {
    return false;
  }
  return EnsureInstance(width, height, project_width, project_height, fps);
}

bool OfxEffect::ProcessFrame(double timecode, int width, int height,
                             int project_width, int project_height, double fps,
                             const uint8_t* input_topdown, uint8_t* output_topdown, bool has_input,
                             long playhead) {
  QMutexLocker locker(&mutex_);
  if (info_ == nullptr || width <= 0 || height <= 0 || project_width <= 0 || project_height <= 0 || fps <= 0.0) {
    return false;
  }
  if (!EnsureInstance(width, height, project_width, project_height, fps)) return false;
  if (!ofx_instance_supports_cpu(instance_)) return false;

  {
    QMutexLocker frame_locker(&frame_fetch_mutex_);
    render_playhead_ = playhead;
    render_time_frames_ = timecode * fps;
    frame_cache_.clear();
  }
  RegisterCallbacks();
  sync_params(timecode);
  const bool rendered = ofx_render_frame(instance_, timecode * fps, fps, width, height,
                                         input_topdown, output_topdown, has_input);
  {
    QMutexLocker frame_locker(&frame_fetch_mutex_);
    render_playhead_ = -1;
    frame_cache_.clear();
  }
  return rendered;
}

bool OfxEffect::ProcessFrameGL(double timecode, int width, int height,
                               int project_width, int project_height, double fps,
                               unsigned int input_texture, bool has_input, long playhead) {
  QMutexLocker locker(&mutex_);
  if (info_ == nullptr
      || width <= 0 || height <= 0 || project_width <= 0 || project_height <= 0 || fps <= 0.0) {
    return false;
  }
  if (QOpenGLContext::currentContext() == nullptr) return false;
  if (!EnsureInstance(width, height, project_width, project_height, fps)) return false;
  if (!ofx_instance_supports_opengl(instance_) || ofx_instance_gl_depth(instance_) < 0) return false;
  if (!EnsureOutputTexture(width, height)) return false;

  {
    QMutexLocker frame_locker(&frame_fetch_mutex_);
    render_playhead_ = playhead;
    render_time_frames_ = timecode * fps;
    frame_cache_.clear();
  }
  RegisterCallbacks();
  sync_params(timecode);
  const bool rendered = ofx_render_frame_gl(instance_, timecode * fps, fps, width, height,
                                           input_texture, out_tex_->textureId(), has_input);
  {
    QMutexLocker frame_locker(&frame_fetch_mutex_);
    render_playhead_ = -1;
    frame_cache_.clear();
  }
  return rendered;
}

bool OfxEffect::EnsureOutputTexture(int width, int height) {
  if (width <= 0 || height <= 0) return false;
  if (QOpenGLContext::currentContext() == nullptr) return false;

  if (out_tex_ == nullptr || out_tex_width_ != width || out_tex_height_ != height) {
    delete out_tex_;
    out_tex_ = nullptr;
    out_tex_ = new QOpenGLTexture(QOpenGLTexture::Target2D);
    out_tex_->setSize(width, height);
    out_tex_->setFormat(QOpenGLTexture::RGBA8_UNorm);
    out_tex_->setMipLevels(out_tex_->maximumMipLevels());
    out_tex_->setMinMagFilters(QOpenGLTexture::Linear, QOpenGLTexture::Linear);
    out_tex_->allocateStorage(QOpenGLTexture::RGBA, QOpenGLTexture::UInt8);
    out_tex_width_ = width;
    out_tex_height_ = height;
  }
  return out_tex_ != nullptr && out_tex_->textureId() != 0;
}

bool OfxEffect::UploadOutput(int width, int height, const uint8_t* topdown) {
  if (topdown == nullptr || width <= 0 || height <= 0) return false;
  if (!EnsureOutputTexture(width, height)) return false;

  out_tex_->setData(0, QOpenGLTexture::RGBA, QOpenGLTexture::UInt8, topdown);
  return true;
}

GLuint OfxEffect::OutputTextureId() const {
  return (out_tex_ != nullptr) ? out_tex_->textureId() : 0;
}

bool OfxEffect::EnsureEditorInstance(double* timecode) {
  if (info_ == nullptr) return false;
  Clip* c = parent_clip;
  int project_width = 1920;
  int project_height = 1080;
  double fps = 30.0;
  double tc = 0.0;
  int div = 1;
  if (c != nullptr) {
    if (c->sequence != nullptr) {
      if (c->sequence->frame_rate > 0.0) fps = c->sequence->frame_rate;
      tc = playhead_to_clip_seconds(c, c->sequence->playhead);
    }
    if (c->IsAdjustmentLayer() && c->sequence != nullptr) {
      project_width = c->sequence->width;
      project_height = c->sequence->height;
    } else {
      project_width = c->media_width();
      project_height = c->media_height();
    }
    if ((project_width <= 0 || project_height <= 0) && c->sequence != nullptr) {
      project_width = c->sequence->width;
      project_height = c->sequence->height;
    }
    div = qMax(1, c->fbo_divider);
  }
  if (project_width <= 0) project_width = 1920;
  if (project_height <= 0) project_height = 1080;
  const int width = qMax(1, project_width / div);
  const int height = qMax(1, project_height / div);
  if (!EnsureInstance(width, height, project_width, project_height, fps)) return false;
  RegisterCallbacks();
  sync_params(tc);
  ofx_instance_set_time(instance_, tc * fps, fps);
  if (timecode != nullptr) *timecode = tc;
  return true;
}

void OfxEffect::OpenPluginWindow() {
  QMutexLocker locker(&mutex_);
  double timecode = 0.0;
  if (!EnsureEditorInstance(&timecode)) {
    qWarning() << "OFX: cannot create instance for plug-in window"
               << (info_ != nullptr ? QString::fromStdString(info_->identifier) : QString());
    return;
  }
  // Restart the editor session so a plug-in window that was closed by the user opens again.
  if (ofx_instance_is_editing(instance_)) {
    ofx_instance_end_edit(instance_);
  }
  ofx_instance_begin_edit(instance_);
}

void OfxEffect::PressButton(int param_index) {
  QMutexLocker locker(&mutex_);
  double timecode = 0.0;
  if (!EnsureEditorInstance(&timecode)) {
    qWarning() << "OFX: cannot create instance for button"
               << (info_ != nullptr ? QString::fromStdString(info_->identifier) : QString());
    return;
  }
  ofx_instance_begin_edit(instance_);
  ofx_instance_press_button(instance_, param_index, timecode * inst_fps_, inst_fps_);
}

void OfxEffect::on_plugin_param_changed(int param_index, double time_frames,
                                        const double* d, const int* i, const char* s) {
  const double d0 = (d != nullptr) ? d[0] : 0.0;
  const double d1 = (d != nullptr) ? d[1] : 0.0;
  const double d2 = (d != nullptr) ? d[2] : 0.0;
  const double d3 = (d != nullptr) ? d[3] : 0.0;
  const int i0 = (i != nullptr) ? i[0] : 0;
  const int i1 = (i != nullptr) ? i[1] : 0;
  const int i2 = (i != nullptr) ? i[2] : 0;
  const int i3 = (i != nullptr) ? i[3] : 0;
  const QString value = QString::fromUtf8(s != nullptr ? s : "");

  QCoreApplication* app = QCoreApplication::instance();
  if (app == nullptr || QThread::currentThread() == app->thread()) {
    QMutexLocker locker(&mutex_);
    apply_plugin_param_change(param_index, time_frames, d0, d1, d2, d3, i0, i1, i2, i3, value);
  } else {
    QPointer<OfxEffect> guard(this);
    QMetaObject::invokeMethod(this, [guard, param_index, time_frames, d0, d1, d2, d3,
                                     i0, i1, i2, i3, value]() {
      if (guard.isNull()) return;
      QMutexLocker locker(&guard->mutex_);
      guard->apply_plugin_param_change(param_index, time_frames, d0, d1, d2, d3, i0, i1, i2, i3, value);
    }, Qt::QueuedConnection);
  }
}

void OfxEffect::apply_plugin_param_change(int param_index, double time_frames,
                                          double d0, double d1, double d2, double d3,
                                          int i0, int i1, int i2, int i3, const QString& s) {
  const Binding* b = find_binding(param_index);
  if (b == nullptr || b->fields[0] == nullptr) return;
  const double timecode = (inst_fps_ > 0.0) ? (time_frames / inst_fps_) : time_frames;
  switch (b->kind) {
  case B_DOUBLE:
    b->fields[0]->SetValueAt(timecode, d0);
    break;
  case B_INTEGER:
    b->fields[0]->SetValueAt(timecode, double(i0));
    break;
  case B_BOOL:
    b->fields[0]->SetValueAt(timecode, i0 != 0);
    break;
  case B_CHOICE:
    b->fields[0]->SetValueAt(timecode, i0);
    break;
  case B_RGBA:
    b->fields[0]->SetValueAt(timecode, QColor::fromRgbF(qBound(0.0, d0, 1.0), qBound(0.0, d1, 1.0),
                                                       qBound(0.0, d2, 1.0), qBound(0.0, d3, 1.0)));
    break;
  case B_RGB:
    b->fields[0]->SetValueAt(timecode, QColor::fromRgbF(qBound(0.0, d0, 1.0), qBound(0.0, d1, 1.0),
                                                       qBound(0.0, d2, 1.0)));
    break;
  case B_DOUBLE2:
    b->fields[0]->SetValueAt(timecode, d0);
    if (b->fields[1] != nullptr) b->fields[1]->SetValueAt(timecode, d1);
    break;
  case B_DOUBLE3:
    b->fields[0]->SetValueAt(timecode, d0);
    if (b->fields[1] != nullptr) b->fields[1]->SetValueAt(timecode, d1);
    if (b->fields[2] != nullptr) b->fields[2]->SetValueAt(timecode, d2);
    break;
  case B_INT2:
    b->fields[0]->SetValueAt(timecode, double(i0));
    if (b->fields[1] != nullptr) b->fields[1]->SetValueAt(timecode, double(i1));
    break;
  case B_INT3:
    b->fields[0]->SetValueAt(timecode, double(i0));
    if (b->fields[1] != nullptr) b->fields[1]->SetValueAt(timecode, double(i1));
    if (b->fields[2] != nullptr) b->fields[2]->SetValueAt(timecode, double(i2));
    break;
  case B_STRING:
  case B_STRCHOICE:
    b->fields[0]->SetValueAt(timecode, s);
    break;
  default:
    break;
  }
}
