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

#include "ofxhost.h"
#include "include/openfx/ofxGPURender.h"
#include "include/openfx/ofxInteract.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFileInfoList>
#include <QLibrary>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_RGBA32F
#define GL_RGBA32F 0x8814
#endif
#include <QMutex>
#include <QSet>
#include <QString>
#include <QStringList>

#include "global/parallel.h"


// Some OFX plug-ins (Red Giant Universe) bind their own OpenGL context while they run and do not
// make the host's context current again. Olive then draws into the wrong context and the frame is
// corrupted. This guard makes the host context current again at the end of the scope.
class OfxGLContextGuard {
public:
  OfxGLContextGuard() {
#ifdef Q_OS_WIN
    hdc_ = wglGetCurrentDC();
    hglrc_ = wglGetCurrentContext();
#else
    context_ = QOpenGLContext::currentContext();
    if (context_ != nullptr) surface_ = context_->surface();
#endif
  }
  ~OfxGLContextGuard() {
#ifdef Q_OS_WIN
    if (hglrc_ != nullptr && wglGetCurrentContext() != hglrc_) {
      wglMakeCurrent(hdc_, hglrc_);
    }
#else
    if (context_ != nullptr && surface_ != nullptr) {
      context_->doneCurrent();
      context_->makeCurrent(surface_);
    }
#endif
  }
private:
#ifdef Q_OS_WIN
  HDC hdc_;
  HGLRC hglrc_;
#else
  QOpenGLContext* context_;
  QSurface* surface_;
#endif
};

/* ============================================================================
 * Property set
 * ========================================================================== */

void OfxPropSet::set_int(const std::string& name, int index, int v) {
  if (index < 0) return;
  Value& val = values[name];
  if (int(val.ints.size()) <= index) val.ints.resize(size_t(index) + 1, 0);
  val.ints[size_t(index)] = v;
}

void OfxPropSet::set_double(const std::string& name, int index, double v) {
  if (index < 0) return;
  Value& val = values[name];
  if (int(val.doubles.size()) <= index) val.doubles.resize(size_t(index) + 1, 0.0);
  val.doubles[size_t(index)] = v;
}

void OfxPropSet::set_string(const std::string& name, int index, const std::string& v) {
  if (index < 0) return;
  Value& val = values[name];
  while (int(val.strings.size()) <= index) val.strings.push_back(std::string());
  val.strings[size_t(index)] = v;
}

void OfxPropSet::set_pointer(const std::string& name, int index, void* v) {
  if (index < 0) return;
  Value& val = values[name];
  if (int(val.pointers.size()) <= index) val.pointers.resize(size_t(index) + 1, static_cast<void*>(nullptr));
  val.pointers[size_t(index)] = v;
}

bool OfxPropSet::get_int(const std::string& name, int index, int* v) const {
  if (index < 0) return false;
  std::map<std::string, Value>::const_iterator it = values.find(name);
  if (it == values.end() || index >= int(it->second.ints.size())) return false;
  if (v != nullptr) *v = it->second.ints[size_t(index)];
  return true;
}

bool OfxPropSet::get_double(const std::string& name, int index, double* v) const {
  if (index < 0) return false;
  std::map<std::string, Value>::const_iterator it = values.find(name);
  if (it == values.end() || it->second.doubles.empty()) return false;
  size_t idx = size_t(index);
  if (idx >= it->second.doubles.size()) {
    // Some older OFX plug-ins (Red Giant Universe) index single-value properties from 1 instead
    // of 0. A one-element property has only one possible value, so return it for any index.
    if (it->second.doubles.size() == 1) idx = 0;
    else return false;
  }
  if (v != nullptr) *v = it->second.doubles[idx];
  return true;
}

bool OfxPropSet::get_string(const std::string& name, int index, std::string* v) const {
  if (index < 0) return false;
  std::map<std::string, Value>::const_iterator it = values.find(name);
  if (it == values.end() || index >= int(it->second.strings.size())) return false;
  if (v != nullptr) *v = it->second.strings[size_t(index)];
  return true;
}

bool OfxPropSet::get_pointer(const std::string& name, int index, void** v) const {
  if (index < 0) return false;
  std::map<std::string, Value>::const_iterator it = values.find(name);
  if (it == values.end() || index >= int(it->second.pointers.size())) return false;
  if (v != nullptr) *v = it->second.pointers[size_t(index)];
  return true;
}

int OfxPropSet::count(const std::string& name) const {
  std::map<std::string, Value>::const_iterator it = values.find(name);
  if (it == values.end()) return 0;
  size_t n = it->second.ints.size();
  if (it->second.doubles.size() > n) n = it->second.doubles.size();
  if (it->second.strings.size() > n) n = it->second.strings.size();
  if (it->second.pointers.size() > n) n = it->second.pointers.size();
  return int(n);
}

void OfxPropSet::reset(const std::string& name) {
  values.erase(name);
}

/* ============================================================================
 * Host handle objects
 * ========================================================================== */

enum OfxHandleKind {
  OFX_KIND_EFFECT_DESC = 1,
  OFX_KIND_INSTANCE,
  OFX_KIND_PARAM_INST,
  OFX_KIND_CLIP_INST,
  OFX_KIND_IMAGE,
  OFX_KIND_TEXTURE
};

struct OfxBase {
  int kind;
  explicit OfxBase(int k) : kind(k) {}
};

struct OfxParamDesc {
  OfxPropSet props;
  std::string name;
  std::string type;
  OfxParamDesc() { props.owner = this; }
};

struct OfxClipDesc {
  OfxPropSet props;
  std::string name;
  OfxClipDesc() { props.owner = this; }
};

struct OfxEffectDesc : OfxBase {
  OfxPropSet props;
  std::string context;
  std::vector<std::unique_ptr<OfxClipDesc> > clips;
  std::vector<std::unique_ptr<OfxParamDesc> > params;

  OfxEffectDesc() : OfxBase(OFX_KIND_EFFECT_DESC) { props.owner = this; }

  OfxClipDesc* find_clip(const std::string& n) {
    for (size_t i = 0; i < clips.size(); i++) {
      if (clips[i]->name == n) return clips[i].get();
    }
    return nullptr;
  }

  OfxParamDesc* find_param(const std::string& n) {
    for (size_t i = 0; i < params.size(); i++) {
      if (params[i]->name == n) return params[i].get();
    }
    return nullptr;
  }
};

struct OfxPluginEntry {
  QLibrary* library;
  OfxPlugin* plugin;
  std::unique_ptr<OfxEffectDesc> desc;
  OfxPluginInfo info;

  OfxPluginEntry() : library(nullptr), plugin(nullptr) {}
};

struct OfxInstance;

struct OfxParamInst : OfxBase {
  OfxPropSet props;
  OfxInstance* instance;
  int index;
  std::string name;
  std::string type;
  double d[4];
  int i[4];
  std::string s;

  OfxParamInst() : OfxBase(OFX_KIND_PARAM_INST), instance(nullptr), index(-1) {
    for (int k = 0; k < 4; k++) {
      d[k] = 0.0;
      i[k] = 0;
    }
    props.owner = this;
  }
};

struct OfxClipInst : OfxBase {
  OfxPropSet props;
  OfxInstance* instance;
  std::string name;
  bool is_output;
  bool optional;
  bool connected;

  OfxClipInst() : OfxBase(OFX_KIND_CLIP_INST), instance(nullptr), is_output(false), optional(false), connected(false) {
    props.owner = this;
  }
};

struct OfxImage : OfxBase {
  OfxPropSet props;
  OfxInstance* instance;
  std::vector<unsigned char> byte_data;
  std::vector<float> float_data;

  OfxImage() : OfxBase(OFX_KIND_IMAGE), instance(nullptr) {
    props.owner = this;
  }
};

// OpenGL texture handle returned by clipLoadTexture. Staging textures are owned by the host render
// call, so clipFreeTexture only releases this handle object, never the staging texture itself.
struct OfxTexture : OfxBase {
  OfxPropSet props;
  OfxInstance* instance;
  unsigned int texture;
  bool is_output;
  bool owns_texture;

  OfxTexture() : OfxBase(OFX_KIND_TEXTURE), instance(nullptr), texture(0), is_output(false), owns_texture(false) {
    props.owner = this;
  }
};

// Image memory block returned by the image memory functions
struct OfxImageMemoryStruct {
  void* data;
};

struct OfxInstance : OfxBase {
  OfxPluginEntry* entry;
  OfxEffectDesc* desc;
  OfxPropSet props;

  std::vector<std::unique_ptr<OfxClipInst> > clips;
  std::vector<std::unique_ptr<OfxParamInst> > params;

  bool created;
  bool is_generator;
  bool has_input;
  bool temporal_access;
  bool edit_open;
  bool in_render;
  std::string depth;
  int width;
  int height;
  // canonical project size (full resolution); render scale maps it to width x height
  int project_width;
  int project_height;
  double fps;
  double time_frames;

  void* in_ptr;
  void* out_ptr;

  // OpenGL render state for the current GPU render call (see ofx_render_frame_gl)
  unsigned int gl_input_texture;
  unsigned int gl_output_texture;
  unsigned int gl_output_fbo;
  bool gl_failed_reported;

  std::vector<unsigned char> byte_in;
  std::vector<unsigned char> byte_out;
  std::vector<float> float_in;
  std::vector<float> float_out;

  std::vector<OfxImage*> live_images;
  std::vector<OfxTexture*> live_textures;
  QMutex live_images_mutex;
  QMutex param_mutex;

  // host-side animation callbacks (see ofx_instance_set_param_callbacks)
  OfxParamEvalFunc eval_func;
  OfxParamKeyCountFunc key_count_func;
  OfxParamKeyTimeFunc key_time_func;
  void* eval_user;

  // called when the plug-in edits one of its own parameters from its UI
  OfxParamChangedFunc param_changed_func;
  void* param_changed_user;

  // called to fetch source images at other times for temporal plug-ins
  OfxFrameRequestFunc frame_request_func;
  void* frame_request_user;

  OfxInstance() :
    OfxBase(OFX_KIND_INSTANCE),
    entry(nullptr),
    desc(nullptr),
    created(false),
    is_generator(false),
    has_input(false),
    temporal_access(false),
    edit_open(false),
    in_render(false),
    width(0),
    height(0),
    project_width(0),
    project_height(0),
    fps(0.0),
    time_frames(0.0),
    in_ptr(nullptr),
    out_ptr(nullptr),
    gl_input_texture(0),
    gl_output_texture(0),
    gl_output_fbo(0),
    gl_failed_reported(false),
    eval_func(nullptr),
    key_count_func(nullptr),
    key_time_func(nullptr),
    eval_user(nullptr),
    param_changed_func(nullptr),
    param_changed_user(nullptr),
    frame_request_func(nullptr),
    frame_request_user(nullptr)
  {
    props.owner = this;
  }

  OfxClipInst* find_clip(const std::string& n) {
    for (size_t k = 0; k < clips.size(); k++) {
      if (clips[k]->name == n) return clips[k].get();
    }
    return nullptr;
  }

  OfxParamInst* find_param(const std::string& n) {
    for (size_t k = 0; k < params.size(); k++) {
      if (params[k]->name == n) return params[k].get();
    }
    return nullptr;
  }
};

static void ofx_notify_param_changed(OfxParamInst* p, double time_frames,
                                     const double* d, const int* i, const char* s) {
  if (p == nullptr || p->instance == nullptr) return;
  OfxInstance* inst = p->instance;
  if (inst->in_render || !inst->created || inst->param_changed_func == nullptr) return;
  inst->param_changed_func(inst->param_changed_user, p->index, time_frames, d, i, s);
}

static bool ofx_instance_opengl_support(const OfxInstance* inst, bool* needs_opengl) {
  if (needs_opengl != nullptr) *needs_opengl = false;
  if (inst == nullptr || inst->entry == nullptr) return false;

  std::string s;
  if (inst->props.get_string(kOfxImageEffectPropOpenGLRenderSupported, 0, &s)) {
    const bool needed = (s == "needed");
    if (needs_opengl != nullptr) *needs_opengl = needed;
    return s == "true" || needed;
  }
  if (needs_opengl != nullptr) *needs_opengl = inst->entry->info.needs_opengl;
  return inst->entry->info.supports_opengl;
}

bool ofx_instance_supports_opengl(const OfxInstance* inst) {
  // Temporal plug-ins get shifted source frames from the CPU frame callback. Use their CPU path
  // when available so clipGetImage can deliver those frames.
  if (inst != nullptr && inst->temporal_access && ofx_instance_supports_cpu(inst)) return false;
  return ofx_instance_opengl_support(inst, nullptr);
}

bool ofx_instance_supports_cpu(const OfxInstance* inst) {
  if (inst == nullptr || inst->entry == nullptr) return false;
  bool needs_opengl = false;
  ofx_instance_opengl_support(inst, &needs_opengl);
  if (needs_opengl) return false;

  std::string s;
  if (inst->props.get_string(kOfxImageEffectPropCPURenderSupported, 0, &s)) return s != "false";
  return inst->entry->info.supports_cpu;
}

int ofx_instance_gl_depth(const OfxInstance* inst) {
  if (inst == nullptr || inst->entry == nullptr) return -1;
  bool has_depth = false;
  bool byte = false;
  bool short_depth = false;
  bool half = false;
  bool flt = false;
  for (int k = 0; ; k++) {
    std::string d;
    if (!inst->props.get_string(kOfxOpenGLPropPixelDepth, k, &d)) break;
    has_depth = true;
    if (d == kOfxBitDepthByte) byte = true;
    else if (d == kOfxBitDepthShort) short_depth = true;
    else if (d == kOfxBitDepthHalf) half = true;
    else if (d == kOfxBitDepthFloat) flt = true;
  }
  if (!has_depth) return inst->entry->info.gl_depth;
  if (byte) return 0;
  if (short_depth) return 1;
  if (half) return 2;
  if (flt) return 3;
  return -1;
}

/* ============================================================================
 * Small helpers
 * ========================================================================== */

static OfxPropertySetHandle ofx_ps_handle(OfxPropSet* ps) {
  return reinterpret_cast<OfxPropertySetHandle>(ps);
}

static OfxPropSet* ofx_ps_from_handle(OfxPropertySetHandle handle) {
  return reinterpret_cast<OfxPropSet*>(handle);
}

static OfxBase* ofx_as_base(const void* handle) {
  if (handle == nullptr) return nullptr;
  return reinterpret_cast<OfxBase*>(const_cast<void*>(handle));
}

static OfxParamInst* ofx_as_param_inst(OfxParamHandle handle) {
  OfxBase* b = ofx_as_base(handle);
  if (b == nullptr || b->kind != OFX_KIND_PARAM_INST) return nullptr;
  return reinterpret_cast<OfxParamInst*>(b);
}

/* ============================================================================
 * Property suite
 * ========================================================================== */

static OfxStatus ofx_prop_set_pointer(OfxPropertySetHandle properties, const char* property, int index, void* value) {
  if (properties == nullptr || property == nullptr) return kOfxStatErrBadHandle;
  ofx_ps_from_handle(properties)->set_pointer(property, index, value);
  return kOfxStatOK;
}

static OfxStatus ofx_prop_set_string(OfxPropertySetHandle properties, const char* property, int index, const char* value) {
  if (properties == nullptr || property == nullptr) return kOfxStatErrBadHandle;
  ofx_ps_from_handle(properties)->set_string(property, index, value != nullptr ? std::string(value) : std::string());
  return kOfxStatOK;
}

static OfxStatus ofx_prop_set_double(OfxPropertySetHandle properties, const char* property, int index, double value) {
  if (properties == nullptr || property == nullptr) return kOfxStatErrBadHandle;
  ofx_ps_from_handle(properties)->set_double(property, index, value);
  return kOfxStatOK;
}

static OfxStatus ofx_prop_set_int(OfxPropertySetHandle properties, const char* property, int index, int value) {
  if (properties == nullptr || property == nullptr) return kOfxStatErrBadHandle;
  ofx_ps_from_handle(properties)->set_int(property, index, value);
  return kOfxStatOK;
}

static OfxStatus ofx_prop_set_pointer_n(OfxPropertySetHandle properties, const char* property, int count, void* const* value) {
  if (properties == nullptr || property == nullptr || value == nullptr || count < 0) return kOfxStatErrBadHandle;
  OfxPropSet* ps = ofx_ps_from_handle(properties);
  for (int k = 0; k < count; k++) ps->set_pointer(property, k, value[k]);
  return kOfxStatOK;
}

static OfxStatus ofx_prop_set_string_n(OfxPropertySetHandle properties, const char* property, int count, const char* const* value) {
  if (properties == nullptr || property == nullptr || value == nullptr || count < 0) return kOfxStatErrBadHandle;
  OfxPropSet* ps = ofx_ps_from_handle(properties);
  for (int k = 0; k < count; k++) ps->set_string(property, k, value[k] != nullptr ? std::string(value[k]) : std::string());
  return kOfxStatOK;
}

static OfxStatus ofx_prop_set_double_n(OfxPropertySetHandle properties, const char* property, int count, const double* value) {
  if (properties == nullptr || property == nullptr || value == nullptr || count < 0) return kOfxStatErrBadHandle;
  OfxPropSet* ps = ofx_ps_from_handle(properties);
  for (int k = 0; k < count; k++) ps->set_double(property, k, value[k]);
  return kOfxStatOK;
}

static OfxStatus ofx_prop_set_int_n(OfxPropertySetHandle properties, const char* property, int count, const int* value) {
  if (properties == nullptr || property == nullptr || value == nullptr || count < 0) return kOfxStatErrBadHandle;
  OfxPropSet* ps = ofx_ps_from_handle(properties);
  for (int k = 0; k < count; k++) ps->set_int(property, k, value[k]);
  return kOfxStatOK;
}

// Missing properties read as empty rather than failing. Plug-ins built on the OFX C++ Support
// library treat an unknown property as a fatal host error and refuse to load, while the spec
// requires unset list properties to have dimension 0 and many plug-ins query optional properties.
static const std::string g_empty_string;

static OfxStatus ofx_prop_get_pointer(OfxPropertySetHandle properties, const char* property, int index, void** value) {
  if (properties == nullptr || property == nullptr || value == nullptr) return kOfxStatErrBadHandle;
  if (!ofx_ps_from_handle(properties)->get_pointer(property, index, value)) *value = nullptr;
  return kOfxStatOK;
}

static OfxStatus ofx_prop_get_string(OfxPropertySetHandle properties, const char* property, int index, char** value) {
  if (properties == nullptr || property == nullptr || value == nullptr) return kOfxStatErrBadHandle;
  OfxPropSet* ps = ofx_ps_from_handle(properties);
  std::map<std::string, OfxPropSet::Value>::iterator it = ps->values.find(property);
  if (it == ps->values.end() || it->second.strings.empty()) {
    *value = const_cast<char*>(g_empty_string.c_str());
    return kOfxStatOK;
  }
  if (index < 0 || index >= int(it->second.strings.size())) {
    *value = const_cast<char*>(g_empty_string.c_str());
    return kOfxStatOK;
  }
  *value = const_cast<char*>(it->second.strings[size_t(index)].c_str());
  return kOfxStatOK;
}

static OfxStatus ofx_prop_get_double(OfxPropertySetHandle properties, const char* property, int index, double* value) {
  if (properties == nullptr || property == nullptr || value == nullptr) return kOfxStatErrBadHandle;
  if (!ofx_ps_from_handle(properties)->get_double(property, index, value)) *value = 0.0;
  return kOfxStatOK;
}

static OfxStatus ofx_prop_get_int(OfxPropertySetHandle properties, const char* property, int index, int* value) {
  if (properties == nullptr || property == nullptr || value == nullptr) return kOfxStatErrBadHandle;
  if (!ofx_ps_from_handle(properties)->get_int(property, index, value)) *value = 0;
  return kOfxStatOK;
}

static OfxStatus ofx_prop_get_pointer_n(OfxPropertySetHandle properties, const char* property, int count, void** value) {
  if (properties == nullptr || property == nullptr || value == nullptr || count < 0) return kOfxStatErrBadHandle;
  OfxPropSet* ps = ofx_ps_from_handle(properties);
  for (int k = 0; k < count; k++) {
    if (!ps->get_pointer(property, k, &value[k])) value[k] = nullptr;
  }
  return kOfxStatOK;
}

static OfxStatus ofx_prop_get_string_n(OfxPropertySetHandle properties, const char* property, int count, char** value) {
  if (properties == nullptr || property == nullptr || value == nullptr || count < 0) return kOfxStatErrBadHandle;
  OfxPropSet* ps = ofx_ps_from_handle(properties);
  std::map<std::string, OfxPropSet::Value>::iterator it = ps->values.find(property);
  for (int k = 0; k < count; k++) {
    if (it == ps->values.end() || k >= int(it->second.strings.size())) {
      value[k] = const_cast<char*>(g_empty_string.c_str());
    } else {
      value[k] = const_cast<char*>(it->second.strings[size_t(k)].c_str());
    }
  }
  return kOfxStatOK;
}

static OfxStatus ofx_prop_get_double_n(OfxPropertySetHandle properties, const char* property, int count, double* value) {
  if (properties == nullptr || property == nullptr || value == nullptr || count < 0) return kOfxStatErrBadHandle;
  OfxPropSet* ps = ofx_ps_from_handle(properties);
  for (int k = 0; k < count; k++) {
    if (!ps->get_double(property, k, &value[k])) value[k] = 0.0;
  }
  return kOfxStatOK;
}

static OfxStatus ofx_prop_get_int_n(OfxPropertySetHandle properties, const char* property, int count, int* value) {
  if (properties == nullptr || property == nullptr || value == nullptr || count < 0) return kOfxStatErrBadHandle;
  OfxPropSet* ps = ofx_ps_from_handle(properties);
  for (int k = 0; k < count; k++) {
    if (!ps->get_int(property, k, &value[k])) value[k] = 0;
  }
  return kOfxStatOK;
}

static OfxStatus ofx_prop_reset(OfxPropertySetHandle properties, const char* property) {
  if (properties == nullptr || property == nullptr) return kOfxStatErrBadHandle;
  ofx_ps_from_handle(properties)->reset(property);
  return kOfxStatOK;
}

static OfxStatus ofx_prop_get_dimension(OfxPropertySetHandle properties, const char* property, int* count) {
  if (properties == nullptr || property == nullptr || count == nullptr) return kOfxStatErrBadHandle;
  OfxPropSet* ps = ofx_ps_from_handle(properties);
  if (ps->values.find(property) == ps->values.end()) {
    *count = 0;
    return kOfxStatOK;
  }
  *count = ps->count(property);
  return kOfxStatOK;
}

/* ============================================================================
 * Parameter suite
 * ========================================================================== */

static OfxStatus ofx_param_define(OfxParamSetHandle paramSet, const char* paramType, const char* name, OfxPropertySetHandle* propertySet) {
  if (paramSet == nullptr || paramType == nullptr || name == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = ofx_as_base(paramSet);
  if (b == nullptr || b->kind != OFX_KIND_EFFECT_DESC) return kOfxStatErrBadHandle;
  OfxEffectDesc* desc = reinterpret_cast<OfxEffectDesc*>(b);

  std::unique_ptr<OfxParamDesc> pd(new OfxParamDesc());
  pd->type = paramType;
  pd->name = name;
  pd->props.set_string(kOfxPropType, 0, kOfxTypeParameter);
  pd->props.set_string(kOfxPropName, 0, name);
  pd->props.set_string(kOfxParamPropType, 0, paramType);
  OfxParamDesc* raw = pd.get();
  desc->params.push_back(std::move(pd));

  if (propertySet != nullptr) *propertySet = ofx_ps_handle(&raw->props);
  return kOfxStatOK;
}

static OfxStatus ofx_param_get_handle(OfxParamSetHandle paramSet, const char* name, OfxParamHandle* param, OfxPropertySetHandle* propertySet) {
  if (paramSet == nullptr || name == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = ofx_as_base(paramSet);
  if (b == nullptr || b->kind != OFX_KIND_INSTANCE) return kOfxStatErrBadHandle;
  OfxInstance* inst = reinterpret_cast<OfxInstance*>(b);
  OfxParamInst* p = inst->find_param(name);
  if (p == nullptr) return kOfxStatErrBadHandle;

  if (param != nullptr) *param = reinterpret_cast<OfxParamHandle>(static_cast<OfxBase*>(p));
  if (propertySet != nullptr) *propertySet = ofx_ps_handle(&p->props);
  return kOfxStatOK;
}

static OfxStatus ofx_param_set_get_property_set(OfxParamSetHandle paramSet, OfxPropertySetHandle* propHandle) {
  if (paramSet == nullptr || propHandle == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = ofx_as_base(paramSet);
  if (b == nullptr) return kOfxStatErrBadHandle;
  if (b->kind == OFX_KIND_INSTANCE) {
    *propHandle = ofx_ps_handle(&reinterpret_cast<OfxInstance*>(b)->props);
    return kOfxStatOK;
  }
  if (b->kind == OFX_KIND_EFFECT_DESC) {
    *propHandle = ofx_ps_handle(&reinterpret_cast<OfxEffectDesc*>(b)->props);
    return kOfxStatOK;
  }
  return kOfxStatErrBadHandle;
}

static OfxStatus ofx_param_get_property_set(OfxParamHandle param, OfxPropertySetHandle* propHandle) {
  OfxParamInst* p = ofx_as_param_inst(param);
  if (p == nullptr || propHandle == nullptr) return kOfxStatErrBadHandle;
  *propHandle = ofx_ps_handle(&p->props);
  return kOfxStatOK;
}

static void ofx_param_evaluate_at(OfxParamInst* p, double time) {
  if (p == nullptr || p->instance == nullptr || p->instance->eval_func == nullptr) return;
  p->instance->eval_func(p->instance->eval_user, p->index, time, p->d, p->i, &p->s);
}

static OfxStatus ofx_param_read_values(OfxParamInst* p, va_list arg) {
  const std::string& t = p->type;
  if (t == kOfxParamTypeDouble) {
    double* v = va_arg(arg, double*);
    if (v == nullptr) return kOfxStatErrBadHandle;
    *v = p->d[0];
  } else if (t == kOfxParamTypeInteger || t == kOfxParamTypeBoolean || t == kOfxParamTypeChoice) {
    int* v = va_arg(arg, int*);
    if (v == nullptr) return kOfxStatErrBadHandle;
    *v = p->i[0];
  } else if (t == kOfxParamTypeRGBA) {
    double* r = va_arg(arg, double*);
    double* g = va_arg(arg, double*);
    double* b = va_arg(arg, double*);
    double* a = va_arg(arg, double*);
    if (r) *r = p->d[0];
    if (g) *g = p->d[1];
    if (b) *b = p->d[2];
    if (a) *a = p->d[3];
  } else if (t == kOfxParamTypeRGB) {
    double* r = va_arg(arg, double*);
    double* g = va_arg(arg, double*);
    double* b = va_arg(arg, double*);
    if (r) *r = p->d[0];
    if (g) *g = p->d[1];
    if (b) *b = p->d[2];
  } else if (t == kOfxParamTypeDouble2D) {
    double* x = va_arg(arg, double*);
    double* y = va_arg(arg, double*);
    if (x) *x = p->d[0];
    if (y) *y = p->d[1];
  } else if (t == kOfxParamTypeDouble3D) {
    double* x = va_arg(arg, double*);
    double* y = va_arg(arg, double*);
    double* z = va_arg(arg, double*);
    if (x) *x = p->d[0];
    if (y) *y = p->d[1];
    if (z) *z = p->d[2];
  } else if (t == kOfxParamTypeInteger2D) {
    int* x = va_arg(arg, int*);
    int* y = va_arg(arg, int*);
    if (x) *x = p->i[0];
    if (y) *y = p->i[1];
  } else if (t == kOfxParamTypeInteger3D) {
    int* x = va_arg(arg, int*);
    int* y = va_arg(arg, int*);
    int* z = va_arg(arg, int*);
    if (x) *x = p->i[0];
    if (y) *y = p->i[1];
    if (z) *z = p->i[2];
  } else if (t == kOfxParamTypeString || t == kOfxParamTypeStrChoice) {
    char** s = va_arg(arg, char**);
    if (s != nullptr) *s = const_cast<char*>(p->s.c_str());
  } else {
    return kOfxStatErrUnsupported;
  }
  return kOfxStatOK;
}

static OfxStatus ofx_param_write_values(OfxParamInst* p, va_list arg) {
  const std::string& t = p->type;
  if (t == kOfxParamTypeDouble) {
    p->d[0] = va_arg(arg, double);
  } else if (t == kOfxParamTypeInteger || t == kOfxParamTypeBoolean || t == kOfxParamTypeChoice) {
    p->i[0] = va_arg(arg, int);
  } else if (t == kOfxParamTypeRGBA) {
    p->d[0] = va_arg(arg, double);
    p->d[1] = va_arg(arg, double);
    p->d[2] = va_arg(arg, double);
    p->d[3] = va_arg(arg, double);
  } else if (t == kOfxParamTypeRGB) {
    p->d[0] = va_arg(arg, double);
    p->d[1] = va_arg(arg, double);
    p->d[2] = va_arg(arg, double);
  } else if (t == kOfxParamTypeDouble2D) {
    p->d[0] = va_arg(arg, double);
    p->d[1] = va_arg(arg, double);
  } else if (t == kOfxParamTypeDouble3D) {
    p->d[0] = va_arg(arg, double);
    p->d[1] = va_arg(arg, double);
    p->d[2] = va_arg(arg, double);
  } else if (t == kOfxParamTypeInteger2D) {
    p->i[0] = va_arg(arg, int);
    p->i[1] = va_arg(arg, int);
  } else if (t == kOfxParamTypeInteger3D) {
    p->i[0] = va_arg(arg, int);
    p->i[1] = va_arg(arg, int);
    p->i[2] = va_arg(arg, int);
  } else if (t == kOfxParamTypeString || t == kOfxParamTypeStrChoice) {
    const char* s = va_arg(arg, const char*);
    p->s = (s != nullptr) ? std::string(s) : std::string();
  } else {
    return kOfxStatErrUnsupported;
  }
  return kOfxStatOK;
}

static OfxStatus ofx_param_get_value(OfxParamHandle paramHandle, ...) {
  OfxParamInst* p = ofx_as_param_inst(paramHandle);
  if (p == nullptr) return kOfxStatErrBadHandle;
  if (p->instance != nullptr) p->instance->param_mutex.lock();
  if (p->instance != nullptr) ofx_param_evaluate_at(p, p->instance->time_frames);
  va_list arg;
  va_start(arg, paramHandle);
  OfxStatus st = ofx_param_read_values(p, arg);
  va_end(arg);
  if (p->instance != nullptr) p->instance->param_mutex.unlock();
  return st;
}

static OfxStatus ofx_param_get_value_at_time(OfxParamHandle paramHandle, OfxTime time, ...) {
  OfxParamInst* p = ofx_as_param_inst(paramHandle);
  if (p == nullptr) return kOfxStatErrBadHandle;
  if (p->instance != nullptr) p->instance->param_mutex.lock();
  ofx_param_evaluate_at(p, time);
  va_list arg;
  va_start(arg, time);
  OfxStatus st = ofx_param_read_values(p, arg);
  va_end(arg);
  if (p->instance != nullptr) p->instance->param_mutex.unlock();
  return st;
}

static OfxStatus ofx_param_get_derivative(OfxParamHandle paramHandle, OfxTime time, ...) {
  OfxParamInst* p = ofx_as_param_inst(paramHandle);
  if (p == nullptr) return kOfxStatErrBadHandle;
  if (p->instance == nullptr || p->instance->eval_func == nullptr) return kOfxStatErrUnsupported;
  if (p->type != kOfxParamTypeDouble) return kOfxStatErrUnsupported;

  const double dt = 0.01;
  double d0 = p->d[0];
  double d1 = p->d[0];
  int i0[4];
  int i1[4];
  for (int k = 0; k < 4; k++) { i0[k] = p->i[k]; i1[k] = p->i[k]; }
  std::string s0 = p->s;
  std::string s1 = p->s;
  double tmp0[4] = { d0, p->d[1], p->d[2], p->d[3] };
  double tmp1[4] = { d1, p->d[1], p->d[2], p->d[3] };
  p->instance->eval_func(p->instance->eval_user, p->index, time - dt, tmp0, i0, &s0);
  p->instance->eval_func(p->instance->eval_user, p->index, time + dt, tmp1, i1, &s1);

  va_list arg;
  va_start(arg, time);
  double* out = va_arg(arg, double*);
  va_end(arg);
  if (out != nullptr) *out = (tmp1[0] - tmp0[0]) / (2.0 * dt);
  return kOfxStatOK;
}

static OfxStatus ofx_param_get_integral(OfxParamHandle paramHandle, OfxTime time1, OfxTime time2, ...) {
  (void)paramHandle; (void)time1; (void)time2;
  return kOfxStatErrUnsupported;
}

static OfxStatus ofx_param_set_value(OfxParamHandle paramHandle, ...) {
  OfxParamInst* p = ofx_as_param_inst(paramHandle);
  if (p == nullptr) return kOfxStatErrBadHandle;
  double d[4] = { 0.0, 0.0, 0.0, 0.0 };
  int i[4] = { 0, 0, 0, 0 };
  std::string s;
  if (p->instance != nullptr) p->instance->param_mutex.lock();
  va_list arg;
  va_start(arg, paramHandle);
  OfxStatus st = ofx_param_write_values(p, arg);
  va_end(arg);
  for (int k = 0; k < 4; k++) {
    d[k] = p->d[k];
    i[k] = p->i[k];
  }
  s = p->s;
  const double time_frames = (p->instance != nullptr) ? p->instance->time_frames : 0.0;
  if (p->instance != nullptr) p->instance->param_mutex.unlock();
  if (st == kOfxStatOK) ofx_notify_param_changed(p, time_frames, d, i, s.c_str());
  return st;
}

static OfxStatus ofx_param_set_value_at_time(OfxParamHandle paramHandle, OfxTime time, ...) {
  OfxParamInst* p = ofx_as_param_inst(paramHandle);
  if (p == nullptr) return kOfxStatErrBadHandle;
  double d[4] = { 0.0, 0.0, 0.0, 0.0 };
  int i[4] = { 0, 0, 0, 0 };
  std::string s;
  if (p->instance != nullptr) p->instance->param_mutex.lock();
  va_list arg;
  va_start(arg, time);
  OfxStatus st = ofx_param_write_values(p, arg);
  va_end(arg);
  for (int k = 0; k < 4; k++) {
    d[k] = p->d[k];
    i[k] = p->i[k];
  }
  s = p->s;
  if (p->instance != nullptr) p->instance->param_mutex.unlock();
  if (st == kOfxStatOK) ofx_notify_param_changed(p, time, d, i, s.c_str());
  return st;
}

static OfxStatus ofx_param_get_num_keys(OfxParamHandle paramHandle, unsigned int* numberOfKeys) {
  OfxParamInst* p = ofx_as_param_inst(paramHandle);
  if (p == nullptr || numberOfKeys == nullptr) return kOfxStatErrBadHandle;
  *numberOfKeys = 0;
  if (p->instance != nullptr && p->instance->key_count_func != nullptr) {
    int n = p->instance->key_count_func(p->instance->eval_user, p->index);
    *numberOfKeys = (n > 0) ? unsigned(n) : 0;
  }
  return kOfxStatOK;
}

static OfxStatus ofx_param_get_key_time(OfxParamHandle paramHandle, unsigned int nthKey, OfxTime* time) {
  OfxParamInst* p = ofx_as_param_inst(paramHandle);
  if (p == nullptr || time == nullptr) return kOfxStatErrBadHandle;
  if (p->instance == nullptr || p->instance->key_time_func == nullptr) return kOfxStatErrBadIndex;
  int n = (p->instance->key_count_func != nullptr)
      ? p->instance->key_count_func(p->instance->eval_user, p->index) : 0;
  if (int(nthKey) < 0 || int(nthKey) >= n) return kOfxStatErrBadIndex;
  *time = p->instance->key_time_func(p->instance->eval_user, p->index, int(nthKey));
  return kOfxStatOK;
}

static OfxStatus ofx_param_get_key_index(OfxParamHandle paramHandle, OfxTime time, int direction, int* index) {
  OfxParamInst* p = ofx_as_param_inst(paramHandle);
  if (p == nullptr || index == nullptr) return kOfxStatErrBadHandle;
  if (p->instance == nullptr || p->instance->key_time_func == nullptr || p->instance->key_count_func == nullptr) {
    return kOfxStatFailed;
  }
  const int n = p->instance->key_count_func(p->instance->eval_user, p->index);
  int found = -1;
  if (direction >= 0) {
    for (int k = 0; k < n; k++) {
      double kt = p->instance->key_time_func(p->instance->eval_user, p->index, k);
      if (kt >= time - 1.0e-6) { found = k; break; }
    }
  } else {
    for (int k = n - 1; k >= 0; k--) {
      double kt = p->instance->key_time_func(p->instance->eval_user, p->index, k);
      if (kt <= time + 1.0e-6) { found = k; break; }
    }
  }
  if (found < 0) return kOfxStatFailed;
  *index = found;
  return kOfxStatOK;
}

static OfxStatus ofx_param_delete_key(OfxParamHandle paramHandle, OfxTime time) {
  (void)paramHandle; (void)time;
  return kOfxStatOK;
}

static OfxStatus ofx_param_delete_all_keys(OfxParamHandle paramHandle) {
  (void)paramHandle;
  return kOfxStatOK;
}

static OfxStatus ofx_param_copy(OfxParamHandle paramTo, OfxParamHandle paramFrom, OfxTime dstOffset, const OfxRangeD* frameRange) {
  (void)paramTo; (void)paramFrom; (void)dstOffset; (void)frameRange;
  return kOfxStatErrUnsupported;
}

static OfxStatus ofx_param_edit_begin(OfxParamSetHandle paramSet, const char* name) {
  (void)paramSet; (void)name;
  return kOfxStatOK;
}

static OfxStatus ofx_param_edit_end(OfxParamSetHandle paramSet) {
  (void)paramSet;
  return kOfxStatOK;
}

/* ============================================================================
 * Image effect suite
 * ========================================================================== */

static OfxStatus ofx_get_property_set(OfxImageEffectHandle imageEffect, OfxPropertySetHandle* propHandle) {
  if (propHandle == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = ofx_as_base(imageEffect);
  if (b == nullptr) return kOfxStatErrBadHandle;
  if (b->kind == OFX_KIND_EFFECT_DESC) {
    *propHandle = ofx_ps_handle(&reinterpret_cast<OfxEffectDesc*>(b)->props);
    return kOfxStatOK;
  }
  if (b->kind == OFX_KIND_INSTANCE) {
    *propHandle = ofx_ps_handle(&reinterpret_cast<OfxInstance*>(b)->props);
    return kOfxStatOK;
  }
  return kOfxStatErrBadHandle;
}

static OfxStatus ofx_get_param_set(OfxImageEffectHandle imageEffect, OfxParamSetHandle* paramSet) {
  if (paramSet == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = ofx_as_base(imageEffect);
  if (b == nullptr) return kOfxStatErrBadHandle;
  if (b->kind != OFX_KIND_EFFECT_DESC && b->kind != OFX_KIND_INSTANCE) return kOfxStatErrBadHandle;
  *paramSet = reinterpret_cast<OfxParamSetHandle>(b);
  return kOfxStatOK;
}

static OfxStatus ofx_clip_define(OfxImageEffectHandle imageEffect, const char* name, OfxPropertySetHandle* propertySet) {
  if (name == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = ofx_as_base(imageEffect);
  if (b == nullptr || b->kind != OFX_KIND_EFFECT_DESC) return kOfxStatErrBadHandle;
  OfxEffectDesc* desc = reinterpret_cast<OfxEffectDesc*>(b);

  std::unique_ptr<OfxClipDesc> cd(new OfxClipDesc());
  cd->name = name;
  cd->props.set_string(kOfxPropType, 0, kOfxTypeClip);
  cd->props.set_string(kOfxPropName, 0, name);
  OfxClipDesc* raw = cd.get();
  desc->clips.push_back(std::move(cd));

  if (propertySet != nullptr) *propertySet = ofx_ps_handle(&raw->props);
  return kOfxStatOK;
}

static OfxStatus ofx_clip_get_handle(OfxImageEffectHandle imageEffect, const char* name, OfxImageClipHandle* clip, OfxPropertySetHandle* propertySet) {
  if (name == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = ofx_as_base(imageEffect);
  if (b == nullptr || b->kind != OFX_KIND_INSTANCE) return kOfxStatErrBadHandle;
  OfxInstance* inst = reinterpret_cast<OfxInstance*>(b);
  OfxClipInst* c = inst->find_clip(name);
  if (c == nullptr) return kOfxStatErrBadHandle;

  if (clip != nullptr) *clip = reinterpret_cast<OfxImageClipHandle>(static_cast<OfxBase*>(c));
  if (propertySet != nullptr) *propertySet = ofx_ps_handle(&c->props);
  return kOfxStatOK;
}

static OfxStatus ofx_clip_get_property_set(OfxImageClipHandle clip, OfxPropertySetHandle* propHandle) {
  if (propHandle == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = ofx_as_base(clip);
  if (b == nullptr || b->kind != OFX_KIND_CLIP_INST) return kOfxStatErrBadHandle;
  *propHandle = ofx_ps_handle(&reinterpret_cast<OfxClipInst*>(b)->props);
  return kOfxStatOK;
}

static OfxStatus ofx_clip_get_image(OfxImageClipHandle clipHandle, OfxTime time, const OfxRectD* region, OfxPropertySetHandle* imageHandle) {
  (void)region;
  if (imageHandle == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = ofx_as_base(clipHandle);
  if (b == nullptr || b->kind != OFX_KIND_CLIP_INST) return kOfxStatErrBadHandle;
  OfxClipInst* clip = reinterpret_cast<OfxClipInst*>(b);
  OfxInstance* inst = clip->instance;
  if (inst == nullptr) return kOfxStatFailed;
  if (!clip->connected) return kOfxStatFailed;

  void* data = clip->is_output ? inst->out_ptr : inst->in_ptr;

  const int w = inst->width;
  const int h = inst->height;
  if (w <= 0 || h <= 0) return kOfxStatFailed;

  const bool is_float = (inst->depth == kOfxBitDepthFloat);
  const size_t pixel_count = size_t(w) * size_t(h);

  OfxImage* img = new OfxImage();
  img->instance = inst;

  if (!clip->is_output && inst->frame_request_func != nullptr
      && qAbs(time - inst->time_frames) > 1.0e-6) {
    std::vector<unsigned char> requested_topdown(pixel_count * 4, 0);
    if (!inst->frame_request_func(inst->frame_request_user, time, w, h, requested_topdown)
        || requested_topdown.size() != pixel_count * 4) {
      delete img;
      return kOfxStatFailed;
    }
    if (is_float) {
      img->float_data.resize(pixel_count * 4);
      for (int y = 0; y < h; y++) {
        const unsigned char* src = requested_topdown.data() + size_t(h - 1 - y) * size_t(w) * 4;
        float* dst = img->float_data.data() + size_t(y) * size_t(w) * 4;
        for (size_t k = 0; k < size_t(w) * 4; k++) dst[k] = float(src[k]) / 255.0f;
      }
      data = img->float_data.data();
    } else {
      img->byte_data.resize(pixel_count * 4);
      for (int y = 0; y < h; y++) {
        memcpy(img->byte_data.data() + size_t(y) * size_t(w) * 4,
               requested_topdown.data() + size_t(h - 1 - y) * size_t(w) * 4,
               size_t(w) * 4);
      }
      data = img->byte_data.data();
    }
  } else if (data == nullptr) {
    delete img;
    return kOfxStatFailed;
  }

  OfxPropSet& p = img->props;
  p.set_string(kOfxPropType, 0, kOfxTypeImage);
  p.set_string(kOfxImageEffectPropPixelDepth, 0, inst->depth);
  p.set_string(kOfxImageEffectPropComponents, 0, kOfxImageComponentRGBA);
  p.set_string(kOfxImageEffectPropPreMultiplication, 0, kOfxImagePreMultiplied);
  const int pw = (inst->project_width > 0) ? inst->project_width : w;
  const int ph = (inst->project_height > 0) ? inst->project_height : h;
  p.set_double(kOfxImageEffectPropRenderScale, 0, double(w) / double(pw));
  p.set_double(kOfxImageEffectPropRenderScale, 1, double(h) / double(ph));
  p.set_double(kOfxImagePropPixelAspectRatio, 0, 1.0);
  p.set_int(kOfxImagePropBounds, 0, 0);
  p.set_int(kOfxImagePropBounds, 1, 0);
  p.set_int(kOfxImagePropBounds, 2, w);
  p.set_int(kOfxImagePropBounds, 3, h);
  p.set_int(kOfxImagePropRegionOfDefinition, 0, 0);
  p.set_int(kOfxImagePropRegionOfDefinition, 1, 0);
  p.set_int(kOfxImagePropRegionOfDefinition, 2, w);
  p.set_int(kOfxImagePropRegionOfDefinition, 3, h);
  p.set_int(kOfxImagePropRowBytes, 0, w * 4 * (is_float ? 4 : 1));
  p.set_pointer(kOfxImagePropData, 0, data);
  p.set_string(kOfxImagePropField, 0, kOfxImageFieldNone);
  p.set_string(kOfxImagePropUniqueIdentifier, 0,
               std::string("olive_") + clip->name + "_" + std::to_string(time));

  inst->live_images_mutex.lock();
  inst->live_images.push_back(img);
  inst->live_images_mutex.unlock();
  *imageHandle = ofx_ps_handle(&img->props);
  return kOfxStatOK;
}

static OfxStatus ofx_clip_release_image(OfxPropertySetHandle imageHandle) {
  if (imageHandle == nullptr) return kOfxStatErrBadHandle;
  OfxPropSet* ps = ofx_ps_from_handle(imageHandle);
  if (ps->owner == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = static_cast<OfxBase*>(ps->owner);
  if (b->kind != OFX_KIND_IMAGE) return kOfxStatErrBadHandle;
  OfxImage* img = reinterpret_cast<OfxImage*>(b);
  if (img->instance != nullptr) {
    img->instance->live_images_mutex.lock();
    std::vector<OfxImage*>& live = img->instance->live_images;
    for (size_t i = 0; i < live.size(); i++) {
      if (live[i] == img) {
        live[i] = nullptr;
        break;
      }
    }
    img->instance->live_images_mutex.unlock();
    img->instance = nullptr;
  }
  delete img;
  return kOfxStatOK;
}

static OfxStatus ofx_clip_get_region_of_definition(OfxImageClipHandle clipHandle, OfxTime time, OfxRectD* bounds) {
  (void)time;
  if (bounds == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = ofx_as_base(clipHandle);
  if (b == nullptr || b->kind != OFX_KIND_CLIP_INST) return kOfxStatErrBadHandle;
  OfxClipInst* clip = reinterpret_cast<OfxClipInst*>(b);
  OfxInstance* inst = clip->instance;
  if (inst == nullptr) return kOfxStatFailed;
  const int pw = (inst->project_width > 0) ? inst->project_width : inst->width;
  const int ph = (inst->project_height > 0) ? inst->project_height : inst->height;
  bounds->x1 = 0.0;
  bounds->y1 = 0.0;
  bounds->x2 = double(pw);
  bounds->y2 = double(ph);
  return kOfxStatOK;
}

static int ofx_abort(OfxImageEffectHandle imageEffect) {
  (void)imageEffect;
  return 0;
}

static OfxStatus ofx_image_memory_alloc(OfxImageEffectHandle instanceHandle, size_t nBytes, OfxImageMemoryHandle* memoryHandle) {
  (void)instanceHandle;
  if (memoryHandle == nullptr) return kOfxStatErrBadHandle;
  OfxImageMemoryStruct* mem = new OfxImageMemoryStruct();
  mem->data = std::malloc(nBytes > 0 ? nBytes : 1);
  if (mem->data == nullptr) {
    delete mem;
    *memoryHandle = nullptr;
    return kOfxStatErrMemory;
  }
  *memoryHandle = reinterpret_cast<OfxImageMemoryHandle>(mem);
  return kOfxStatOK;
}

static OfxStatus ofx_image_memory_free(OfxImageMemoryHandle memoryHandle) {
  if (memoryHandle == nullptr) return kOfxStatErrBadHandle;
  OfxImageMemoryStruct* mem = reinterpret_cast<OfxImageMemoryStruct*>(memoryHandle);
  std::free(mem->data);
  delete mem;
  return kOfxStatOK;
}

static OfxStatus ofx_image_memory_lock(OfxImageMemoryHandle memoryHandle, void** returnedPtr) {
  if (memoryHandle == nullptr || returnedPtr == nullptr) return kOfxStatErrBadHandle;
  OfxImageMemoryStruct* mem = reinterpret_cast<OfxImageMemoryStruct*>(memoryHandle);
  *returnedPtr = mem->data;
  return kOfxStatOK;
}

static OfxStatus ofx_image_memory_unlock(OfxImageMemoryHandle memoryHandle) {
  (void)memoryHandle;
  return kOfxStatOK;
}

/* ============================================================================
 * Memory, multithread, message and timeline suites
 * ========================================================================== */

static OfxStatus ofx_memory_alloc(void* handle, size_t nBytes, void** allocatedData) {
  (void)handle;
  if (allocatedData == nullptr) return kOfxStatErrValue;
  void* p = std::malloc(nBytes > 0 ? nBytes : 1);
  *allocatedData = p;
  return (p != nullptr) ? kOfxStatOK : kOfxStatErrMemory;
}

static OfxStatus ofx_memory_free(void* allocatedData) {
  std::free(allocatedData);
  return kOfxStatOK;
}

struct OfxMutexWrap {
  QMutex mutex;
};

static thread_local unsigned int t_ofx_thread_index = 0;
static thread_local bool t_ofx_thread_spawned = false;

static OfxStatus ofx_multithread(OfxThreadFunctionV1* func, unsigned int nThreads, void* customArg) {
  if (func == nullptr) return kOfxStatErrBadHandle;
  if (t_ofx_thread_spawned) return kOfxStatErrExists;

  const unsigned int available = unsigned(qMax(1, olive::cpu_thread_count()));
  unsigned int launched = nThreads;
  if (launched < 1) launched = available;
  if (launched > available) launched = available;

  olive::parallel_for_each(int(launched), [&](int index) {
    t_ofx_thread_spawned = true;
    t_ofx_thread_index = unsigned(index);
    func(unsigned(index), launched, customArg);
    t_ofx_thread_spawned = false;
    t_ofx_thread_index = 0;
  });
  return kOfxStatOK;
}

static OfxStatus ofx_multithread_num_cpus(unsigned int* nCPUs) {
  if (nCPUs == nullptr) return kOfxStatErrBadHandle;
  *nCPUs = unsigned(qMax(1, olive::cpu_thread_count()));
  return kOfxStatOK;
}

static OfxStatus ofx_multithread_index(unsigned int* threadIndex) {
  if (threadIndex == nullptr) return kOfxStatErrBadHandle;
  *threadIndex = t_ofx_thread_spawned ? t_ofx_thread_index : 0;
  return kOfxStatOK;
}

static int ofx_multithread_is_spawned(void) {
  return t_ofx_thread_spawned ? 1 : 0;
}

static OfxStatus ofx_mutex_create(OfxMutexHandle* mutex, int lockCount) {
  if (mutex == nullptr) return kOfxStatErrBadHandle;
  OfxMutexWrap* m = new OfxMutexWrap();
  if (lockCount > 0) m->mutex.lock();
  *mutex = reinterpret_cast<OfxMutexHandle>(m);
  return kOfxStatOK;
}

static OfxStatus ofx_mutex_destroy(const OfxMutexHandle mutex) {
  if (mutex == nullptr) return kOfxStatErrBadHandle;
  delete reinterpret_cast<OfxMutexWrap*>(mutex);
  return kOfxStatOK;
}

static OfxStatus ofx_mutex_lock(const OfxMutexHandle mutex) {
  if (mutex == nullptr) return kOfxStatErrBadHandle;
  reinterpret_cast<OfxMutexWrap*>(mutex)->mutex.lock();
  return kOfxStatOK;
}

static OfxStatus ofx_mutex_unlock(const OfxMutexHandle mutex) {
  if (mutex == nullptr) return kOfxStatErrBadHandle;
  reinterpret_cast<OfxMutexWrap*>(mutex)->mutex.unlock();
  return kOfxStatOK;
}

static OfxStatus ofx_mutex_try_lock(const OfxMutexHandle mutex) {
  if (mutex == nullptr) return kOfxStatErrBadHandle;
  return reinterpret_cast<OfxMutexWrap*>(mutex)->mutex.tryLock() ? kOfxStatOK : kOfxStatFailed;
}

static OfxStatus ofx_message_v(void* handle, const char* messageType, const char* messageId, const char* format, va_list arg) {
  (void)handle;
  char buffer[2048];
  buffer[0] = '\0';
  if (format != nullptr) {
    std::vsnprintf(buffer, sizeof(buffer), format, arg);
    buffer[sizeof(buffer) - 1] = '\0';
  }
  qWarning() << "OFX message" << (messageType ? messageType : "") << (messageId ? messageId : "") << buffer;
  return kOfxStatOK;
}

static OfxStatus ofx_message(void* handle, const char* messageType, const char* messageId, const char* format, ...) {
  va_list arg;
  va_start(arg, format);
  OfxStatus st = ofx_message_v(handle, messageType, messageId, format, arg);
  va_end(arg);
  return st;
}

static OfxStatus ofx_set_persistent_message(void* handle, const char* messageType, const char* messageId, const char* format, ...) {
  va_list arg;
  va_start(arg, format);
  OfxStatus st = ofx_message_v(handle, messageType, messageId, format, arg);
  va_end(arg);
  return st;
}

static OfxStatus ofx_clear_persistent_message(void* handle) {
  (void)handle;
  return kOfxStatOK;
}

static OfxInstance* ofx_instance_from_void(void* instance) {
  OfxBase* b = ofx_as_base(instance);
  if (b == nullptr || b->kind != OFX_KIND_INSTANCE) return nullptr;
  return reinterpret_cast<OfxInstance*>(b);
}

static OfxStatus ofx_timeline_get_time(void* instance, double* time) {
  OfxInstance* inst = ofx_instance_from_void(instance);
  if (inst == nullptr || time == nullptr) return kOfxStatErrBadHandle;
  *time = inst->time_frames;
  return kOfxStatOK;
}

static OfxStatus ofx_timeline_goto_time(void* instance, double time) {
  OfxInstance* inst = ofx_instance_from_void(instance);
  if (inst == nullptr) return kOfxStatErrBadHandle;
  inst->time_frames = time;
  return kOfxStatOK;
}

static OfxStatus ofx_timeline_get_time_bounds(void* instance, double* firstTime, double* lastTime) {
  OfxInstance* inst = ofx_instance_from_void(instance);
  if (inst == nullptr || firstTime == nullptr || lastTime == nullptr) return kOfxStatErrBadHandle;
  *firstTime = 0.0;
  *lastTime = (inst->fps > 0.0) ? 3600.0 * inst->fps : 108000.0;
  return kOfxStatOK;
}

/* ============================================================================
 * OpenGL render suite
 * ========================================================================== */

static const char* ofx_gl_depth_string(int depth) {
  switch (depth) {
    case 1: return kOfxBitDepthShort;
    case 2: return kOfxBitDepthHalf;
    case 3: return kOfxBitDepthFloat;
    default: return kOfxBitDepthByte;
  }
}

// Draw src_tex into dst_tex (attached to fbo) with a vertical flip. Olive stores its OpenGL
// images with the top row at v=0, while OFX OpenGL textures use the standard bottom-up layout.
static bool ofx_gl_flip_copy(QOpenGLFunctions* f, GLuint src_tex, GLuint fbo, GLuint dst_tex,
                             int width, int height) {
  if (f == nullptr || src_tex == 0 || fbo == 0 || dst_tex == 0 || width <= 0 || height <= 0) return false;

  f->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst_tex, 0);
  if (f->glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;

  f->glViewport(0, 0, width, height);
  f->glDisable(GL_BLEND);
  f->glDisable(GL_DEPTH_TEST);
  f->glDisable(GL_SCISSOR_TEST);
  f->glDisable(GL_STENCIL_TEST);
  f->glDisable(GL_CULL_FACE);
  glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
  f->glUseProgram(0);

  glMatrixMode(GL_PROJECTION);
  glLoadIdentity();
  glOrtho(0.0, 1.0, 0.0, 1.0, -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glLoadIdentity();

  glEnable(GL_TEXTURE_2D);
  f->glActiveTexture(GL_TEXTURE0);
  f->glBindTexture(GL_TEXTURE_2D, src_tex);
  f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

  glBegin(GL_QUADS);
  glTexCoord2f(0.0f, 1.0f); glVertex2f(0.0f, 0.0f);
  glTexCoord2f(1.0f, 1.0f); glVertex2f(1.0f, 0.0f);
  glTexCoord2f(1.0f, 0.0f); glVertex2f(1.0f, 1.0f);
  glTexCoord2f(0.0f, 0.0f); glVertex2f(0.0f, 1.0f);
  glEnd();

  f->glBindTexture(GL_TEXTURE_2D, 0);
  return true;
}

static OfxStatus ofx_clip_load_texture(OfxImageClipHandle clipHandle, OfxTime time,
                                       const char* format, const OfxRectD* region,
                                       OfxPropertySetHandle* textureHandle) {
  (void)region;
  if (textureHandle == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = ofx_as_base(clipHandle);
  if (b == nullptr || b->kind != OFX_KIND_CLIP_INST) return kOfxStatErrBadHandle;
  OfxClipInst* clip = reinterpret_cast<OfxClipInst*>(b);
  OfxInstance* inst = clip->instance;
  if (inst == nullptr) return kOfxStatFailed;

  const int depth = ofx_instance_gl_depth(inst);
  GLuint tex = 0;
  if (clip->is_output) {
    tex = GLuint(inst->gl_output_texture);
    if (tex == 0 || inst->gl_output_fbo == 0) return kOfxStatFailed;

    // The output clip is the render target. Bind it before the plug-in draws.
    QOpenGLContext* ctx = QOpenGLContext::currentContext();
    if (ctx == nullptr) return kOfxStatFailed;
    QOpenGLFunctions* f = ctx->functions();
    f->glBindFramebuffer(GL_FRAMEBUFFER, inst->gl_output_fbo);
    f->glViewport(0, 0, inst->width, inst->height);
  } else {
    if (!inst->has_input || inst->gl_input_texture == 0) return kOfxStatFailed;
    if (format != nullptr && std::strcmp(format, ofx_gl_depth_string(depth)) != 0) {
      return kOfxStatErrImageFormat;
    }
    tex = GLuint(inst->gl_input_texture);
  }

  const int w = inst->width;
  const int h = inst->height;
  if (w <= 0 || h <= 0) return kOfxStatFailed;
  const int pw = (inst->project_width > 0) ? inst->project_width : w;
  const int ph = (inst->project_height > 0) ? inst->project_height : h;

  OfxTexture* texture = new OfxTexture();
  texture->instance = inst;
  texture->texture = tex;
  texture->is_output = clip->is_output;
  texture->owns_texture = false;

  OfxPropSet& p = texture->props;
  p.set_string(kOfxPropType, 0, kOfxTypeImage);
  p.set_int(kOfxImageEffectPropOpenGLTextureIndex, 0, int(tex));
  p.set_int(kOfxImageEffectPropOpenGLTextureTarget, 0, int(GL_TEXTURE_2D));
  p.set_string(kOfxImageEffectPropPixelDepth, 0, ofx_gl_depth_string(depth));
  p.set_string(kOfxImageEffectPropComponents, 0, kOfxImageComponentRGBA);
  p.set_string(kOfxImageEffectPropPreMultiplication, 0, kOfxImagePreMultiplied);
  p.set_double(kOfxImageEffectPropRenderScale, 0, double(w) / double(pw));
  p.set_double(kOfxImageEffectPropRenderScale, 1, double(h) / double(ph));
  p.set_double(kOfxImagePropPixelAspectRatio, 0, 1.0);
  p.set_int(kOfxImagePropBounds, 0, 0);
  p.set_int(kOfxImagePropBounds, 1, 0);
  p.set_int(kOfxImagePropBounds, 2, w);
  p.set_int(kOfxImagePropBounds, 3, h);
  p.set_int(kOfxImagePropRegionOfDefinition, 0, 0);
  p.set_int(kOfxImagePropRegionOfDefinition, 1, 0);
  p.set_int(kOfxImagePropRegionOfDefinition, 2, w);
  p.set_int(kOfxImagePropRegionOfDefinition, 3, h);
  const int bytes_per_pixel = (depth == 3) ? 16 : ((depth == 1 || depth == 2) ? 8 : 4);
  p.set_int(kOfxImagePropRowBytes, 0, w * bytes_per_pixel);
  p.set_string(kOfxImagePropField, 0, kOfxImageFieldNone);
  p.set_string(kOfxImagePropUniqueIdentifier, 0,
               std::string(clip->is_output ? "olive_gl_out_" : "olive_gl_in_") + clip->name + "_" + std::to_string(time));

  inst->live_textures.push_back(texture);
  *textureHandle = ofx_ps_handle(&texture->props);
  return kOfxStatOK;
}

static OfxStatus ofx_clip_free_texture(OfxPropertySetHandle textureHandle) {
  if (textureHandle == nullptr) return kOfxStatErrBadHandle;
  OfxPropSet* ps = ofx_ps_from_handle(textureHandle);
  if (ps == nullptr || ps->owner == nullptr) return kOfxStatErrBadHandle;
  OfxBase* b = static_cast<OfxBase*>(ps->owner);
  if (b->kind != OFX_KIND_TEXTURE) return kOfxStatErrBadHandle;

  OfxTexture* texture = reinterpret_cast<OfxTexture*>(b);
  if (texture->instance != nullptr) {
    std::vector<OfxTexture*>& live = texture->instance->live_textures;
    for (size_t i = 0; i < live.size(); i++) {
      if (live[i] == texture) {
        live[i] = nullptr;
        break;
      }
    }
  }
  if (texture->owns_texture && texture->texture != 0) {
    QOpenGLContext* ctx = QOpenGLContext::currentContext();
    if (ctx != nullptr) {
      GLuint t = GLuint(texture->texture);
      ctx->functions()->glDeleteTextures(1, &t);
    }
  }
  delete texture;
  return kOfxStatOK;
}

static OfxStatus ofx_gl_flush_resources() {
  return kOfxStatReplyDefault;
}

static OfxImageEffectOpenGLRenderSuiteV1 g_opengl_suite = {
  ofx_clip_load_texture,
  ofx_clip_free_texture,
  ofx_gl_flush_resources
};

/* ============================================================================
 * Suite tables and host
 * ========================================================================== */

static OfxPropertySuiteV1 g_property_suite = {
  ofx_prop_set_pointer,
  ofx_prop_set_string,
  ofx_prop_set_double,
  ofx_prop_set_int,
  ofx_prop_set_pointer_n,
  ofx_prop_set_string_n,
  ofx_prop_set_double_n,
  ofx_prop_set_int_n,
  ofx_prop_get_pointer,
  ofx_prop_get_string,
  ofx_prop_get_double,
  ofx_prop_get_int,
  ofx_prop_get_pointer_n,
  ofx_prop_get_string_n,
  ofx_prop_get_double_n,
  ofx_prop_get_int_n,
  ofx_prop_reset,
  ofx_prop_get_dimension
};

static OfxParameterSuiteV1 g_parameter_suite = {
  ofx_param_define,
  ofx_param_get_handle,
  ofx_param_set_get_property_set,
  ofx_param_get_property_set,
  ofx_param_get_value,
  ofx_param_get_value_at_time,
  ofx_param_get_derivative,
  ofx_param_get_integral,
  ofx_param_set_value,
  ofx_param_set_value_at_time,
  ofx_param_get_num_keys,
  ofx_param_get_key_time,
  ofx_param_get_key_index,
  ofx_param_delete_key,
  ofx_param_delete_all_keys,
  ofx_param_copy,
  ofx_param_edit_begin,
  ofx_param_edit_end
};

static OfxImageEffectSuiteV1 g_image_effect_suite = {
  ofx_get_property_set,
  ofx_get_param_set,
  ofx_clip_define,
  ofx_clip_get_handle,
  ofx_clip_get_property_set,
  ofx_clip_get_image,
  ofx_clip_release_image,
  ofx_clip_get_region_of_definition,
  ofx_abort,
  ofx_image_memory_alloc,
  ofx_image_memory_free,
  ofx_image_memory_lock,
  ofx_image_memory_unlock
};

static OfxMemorySuiteV1 g_memory_suite = {
  ofx_memory_alloc,
  ofx_memory_free
};

static OfxMultiThreadSuiteV1 g_multithread_suite = {
  ofx_multithread,
  ofx_multithread_num_cpus,
  ofx_multithread_index,
  ofx_multithread_is_spawned,
  ofx_mutex_create,
  ofx_mutex_destroy,
  ofx_mutex_lock,
  ofx_mutex_unlock,
  ofx_mutex_try_lock
};

static OfxMessageSuiteV1 g_message_suite_v1 = {
  ofx_message
};

static OfxMessageSuiteV2 g_message_suite_v2 = {
  ofx_message,
  ofx_set_persistent_message,
  ofx_clear_persistent_message
};

static OfxTimeLineSuiteV1 g_timeline_suite = {
  ofx_timeline_get_time,
  ofx_timeline_goto_time,
  ofx_timeline_get_time_bounds
};

// Minimal interact suite. This host does not create custom interactive overlays, but some plug-ins
// require the suite to be present before they will describe themselves.
static OfxStatus ofx_interact_swap_buffers(OfxInteractHandle interactInstance) {
  (void)interactInstance;
  return kOfxStatReplyDefault;
}

static OfxStatus ofx_interact_redraw(OfxInteractHandle interactInstance) {
  (void)interactInstance;
  return kOfxStatReplyDefault;
}

static OfxStatus ofx_interact_get_property_set(OfxInteractHandle interactInstance,
                                                OfxPropertySetHandle* property) {
  (void)interactInstance;
  if (property != nullptr) *property = nullptr;
  return kOfxStatErrUnsupported;
}

static OfxInteractSuiteV1 g_interact_suite = {
  ofx_interact_swap_buffers,
  ofx_interact_redraw,
  ofx_interact_get_property_set
};

static OfxHost g_ofx_host;
static OfxPropSet g_ofx_host_props;
static bool g_ofx_host_ready = false;
static void* g_ofx_host_os_handle = nullptr;

void ofx_set_host_os_handle(void* handle) {
  g_ofx_host_os_handle = handle;
  if (g_ofx_host_ready) {
    g_ofx_host_props.set_pointer(kOfxPropHostOSHandle, 0, handle);
  }
}

static const void* ofx_fetch_suite(OfxPropertySetHandle host, const char* suiteName, int suiteVersion) {
  (void)host;
  if (suiteName == nullptr) return nullptr;
  if (std::strcmp(suiteName, kOfxPropertySuite) == 0 && suiteVersion == 1) return &g_property_suite;
  if (std::strcmp(suiteName, kOfxParameterSuite) == 0 && suiteVersion == 1) return &g_parameter_suite;
  if (std::strcmp(suiteName, kOfxImageEffectSuite) == 0 && suiteVersion == 1) return &g_image_effect_suite;
  if (std::strcmp(suiteName, kOfxMemorySuite) == 0 && suiteVersion == 1) return &g_memory_suite;
  if (std::strcmp(suiteName, kOfxMultiThreadSuite) == 0 && suiteVersion == 1) return &g_multithread_suite;
  if (std::strcmp(suiteName, kOfxMessageSuite) == 0) {
    if (suiteVersion == 1) return &g_message_suite_v1;
    if (suiteVersion == 2) return &g_message_suite_v2;
    return nullptr;
  }
  if (std::strcmp(suiteName, kOfxTimeLineSuite) == 0 && suiteVersion == 1) return &g_timeline_suite;
  if (std::strcmp(suiteName, kOfxInteractSuite) == 0 && suiteVersion == 1) return &g_interact_suite;
  if (std::strcmp(suiteName, kOfxOpenGLRenderSuite) == 0 && suiteVersion == 1) return &g_opengl_suite;
  return nullptr;
}

static void ofx_init_host() {
  OfxPropSet& h = g_ofx_host_props;
  h.owner = nullptr;
  h.set_string(kOfxPropType, 0, kOfxTypeImageEffectHost);
  // Some OFX plug-ins, including Red Giant Universe, return kOfxStatErrMissingHostFeature when
  // the host name is not one they recognize. Use a compatible host name and keep OlivePLUS as
  // the display label.
  h.set_string(kOfxPropName, 0, "Resolve");
  h.set_string(kOfxPropLabel, 0, "OlivePLUS");
  h.set_pointer(kOfxPropHostOSHandle, 0, g_ofx_host_os_handle);
  h.set_int(kOfxPropVersion, 0, 1);
  h.set_int(kOfxPropVersion, 1, 1);
  h.set_int(kOfxPropVersion, 2, 2);
  h.set_string(kOfxPropVersionLabel, 0, "1.1.2 Alpha");
  h.set_int(kOfxPropAPIVersion, 0, 1);
  h.set_int(kOfxPropAPIVersion, 1, 4);
  h.set_string(kOfxImageEffectPropSupportedPixelDepths, 0, kOfxBitDepthFloat);
  h.set_string(kOfxImageEffectPropSupportedPixelDepths, 1, kOfxBitDepthByte);
  h.set_string(kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
  h.set_int(kOfxImageEffectPropSupportsOverlays, 0, 0);
  h.set_string(kOfxImageEffectPropOpenGLRenderSupported, 0, "true");
  h.set_string(kOfxImageEffectPropCPURenderSupported, 0, "true");
  h.set_string(kOfxImageEffectPropCudaRenderSupported, 0, "false");
  h.set_string(kOfxImageEffectPropMetalRenderSupported, 0, "false");
  h.set_string(kOfxImageEffectPropOpenCLRenderSupported, 0, "false");
  h.set_int(kOfxImageEffectPropSupportsMultipleClipDepths, 0, 0);
  h.set_int(kOfxImageEffectPropSupportsMultipleClipPARs, 0, 0);
  h.set_int(kOfxImageEffectPropSupportsMultiResolution, 0, 1);
  h.set_int(kOfxImageEffectPropSupportsTiles, 0, 0);
  h.set_int(kOfxImageEffectPropTemporalClipAccess, 0, 1);
  h.set_int(kOfxImageEffectHostPropIsBackground, 0, 0);
  h.set_int(kOfxImageEffectPropSetableFrameRate, 0, 0);
  h.set_int(kOfxImageEffectPropSetableFielding, 0, 0);
  h.set_string(kOfxImageEffectHostPropNativeOrigin, 0, kOfxHostNativeOriginTopLeft);
  h.set_int(kOfxParamHostPropMaxParameters, 0, 100000);
  h.set_int(kOfxParamHostPropMaxPages, 0, 1000);
  h.set_int(kOfxParamHostPropPageRowColumnCount, 0, 1);
  h.set_int(kOfxParamHostPropPageRowColumnCount, 1, 1);
  h.set_int(kOfxParamHostPropSupportsCustomInteract, 0, 0);
  h.set_int(kOfxParamHostPropSupportsCustomAnimation, 0, 0);
  h.set_int(kOfxParamHostPropSupportsStringAnimation, 0, 0);
  h.set_int(kOfxParamHostPropSupportsBooleanAnimation, 0, 1);
  h.set_int(kOfxParamHostPropSupportsChoiceAnimation, 0, 1);
  h.set_int(kOfxParamHostPropSupportsStrChoice, 0, 1);
  h.set_int(kOfxParamHostPropSupportsStrChoiceAnimation, 0, 0);
  h.set_int("OfxParamHostPropSupportsParametricAnimation", 0, 0);

  g_ofx_host.host = ofx_ps_handle(&g_ofx_host_props);
  g_ofx_host.fetchSuite = ofx_fetch_suite;
}

/* ============================================================================
 * Plugin registry and scanning
 * ========================================================================== */

static std::vector<std::unique_ptr<OfxPluginEntry> >& ofx_entries() {
  static std::vector<std::unique_ptr<OfxPluginEntry> >* entries = new std::vector<std::unique_ptr<OfxPluginEntry> >();
  return *entries;
}

int ofx_plugin_count() {
  return int(ofx_entries().size());
}

const OfxPluginInfo* ofx_plugin_info(int index) {
  if (index < 0 || index >= ofx_plugin_count()) return nullptr;
  return &ofx_entries()[size_t(index)]->info;
}

static bool ofx_is_double_param_type(const std::string& t) {
  return t == kOfxParamTypeDouble || t == kOfxParamTypeRGBA || t == kOfxParamTypeRGB ||
      t == kOfxParamTypeDouble2D || t == kOfxParamTypeDouble3D;
}

static bool ofx_is_int_param_type(const std::string& t) {
  return t == kOfxParamTypeInteger || t == kOfxParamTypeBoolean || t == kOfxParamTypeChoice ||
      t == kOfxParamTypeInteger2D || t == kOfxParamTypeInteger3D;
}

static void ofx_fill_param_info(OfxParamDesc* pd, OfxParamInfo* out) {
  out->name = pd->name;
  out->type = pd->type;

  std::string s;
  if (pd->props.get_string(kOfxPropLabel, 0, &s) && !s.empty()) {
    out->label = s;
  } else {
    out->label = pd->name;
  }
  if (pd->props.get_string(kOfxParamPropHint, 0, &s)) out->hint = s;

  int iv = 0;
  out->secret = pd->props.get_int(kOfxParamPropSecret, 0, &iv) && iv != 0;
  out->enabled = !(pd->props.get_int(kOfxParamPropEnabled, 0, &iv) && iv == 0);

  if (pd->props.get_string(kOfxParamPropParent, 0, &s)) out->parent = s;
  int open = 1;
  out->group_open = !(pd->props.get_int(kOfxParamPropGroupOpen, 0, &open) && open == 0);

  const std::string& t = out->type;

  if (t == kOfxParamTypePage) {
    for (int k = 0; ; k++) {
      std::string child;
      if (!pd->props.get_string(kOfxParamPropPageChild, k, &child)) break;
      out->page_children.push_back(child);
    }
  }
  int dim = 1;
  if (t == kOfxParamTypeRGBA) {
    dim = 4;
  } else if (t == kOfxParamTypeRGB || t == kOfxParamTypeDouble3D || t == kOfxParamTypeInteger3D) {
    dim = 3;
  } else if (t == kOfxParamTypeDouble2D || t == kOfxParamTypeInteger2D) {
    dim = 2;
  }
  out->default_count = dim;

  if (ofx_is_double_param_type(t)) {
    for (int k = 0; k < dim; k++) {
      double dv = (t == kOfxParamTypeRGBA && k == 3) ? 1.0 : 0.0;
      pd->props.get_double(kOfxParamPropDefault, k, &dv);
      out->defaults[k] = dv;
    }
  } else if (ofx_is_int_param_type(t)) {
    for (int k = 0; k < dim; k++) {
      int dv = 0;
      pd->props.get_int(kOfxParamPropDefault, k, &dv);
      out->idefaults[k] = dv;
    }
  } else if (t == kOfxParamTypeString || t == kOfxParamTypeStrChoice) {
    pd->props.get_string(kOfxParamPropDefault, 0, &out->s_default);
  }

  if (dim == 1) {
    if (ofx_is_double_param_type(t)) {
      double v = 0.0;
      if (pd->props.get_double(kOfxParamPropMin, 0, &v) ||
          pd->props.get_double(kOfxParamPropDisplayMin, 0, &v)) {
        out->has_min = true;
        out->min_val = v;
      }
      if (pd->props.get_double(kOfxParamPropMax, 0, &v) ||
          pd->props.get_double(kOfxParamPropDisplayMax, 0, &v)) {
        out->has_max = true;
        out->max_val = v;
      }
    } else if (ofx_is_int_param_type(t) && t != kOfxParamTypeBoolean && t != kOfxParamTypeChoice) {
      int v = 0;
      if (pd->props.get_int(kOfxParamPropMin, 0, &v) ||
          pd->props.get_int(kOfxParamPropDisplayMin, 0, &v)) {
        out->has_min = true;
        out->min_val = double(v);
      }
      if (pd->props.get_int(kOfxParamPropMax, 0, &v) ||
          pd->props.get_int(kOfxParamPropDisplayMax, 0, &v)) {
        out->has_max = true;
        out->max_val = double(v);
      }
    }
  }

  if (t == kOfxParamTypeChoice || t == kOfxParamTypeStrChoice) {
    for (int k = 0; ; k++) {
      std::string opt;
      if (!pd->props.get_string(kOfxParamPropChoiceOption, k, &opt)) break;
      out->choices.push_back(opt);
    }
  }
}

static void ofx_init_param_defaults(OfxParamInst* p, const OfxPropSet& props) {
  const std::string& t = p->type;
  if (t == kOfxParamTypeDouble) {
    double v = 0.0;
    props.get_double(kOfxParamPropDefault, 0, &v);
    p->d[0] = v;
  } else if (t == kOfxParamTypeInteger || t == kOfxParamTypeBoolean || t == kOfxParamTypeChoice) {
    int v = 0;
    props.get_int(kOfxParamPropDefault, 0, &v);
    p->i[0] = v;
  } else if (t == kOfxParamTypeRGBA) {
    for (int k = 0; k < 4; k++) {
      double v = (k == 3) ? 1.0 : 0.0;
      props.get_double(kOfxParamPropDefault, k, &v);
      p->d[k] = v;
    }
  } else if (t == kOfxParamTypeRGB) {
    for (int k = 0; k < 3; k++) {
      double v = 0.0;
      props.get_double(kOfxParamPropDefault, k, &v);
      p->d[k] = v;
    }
    p->d[3] = 1.0;
  } else if (t == kOfxParamTypeDouble2D) {
    for (int k = 0; k < 2; k++) {
      double v = 0.0;
      props.get_double(kOfxParamPropDefault, k, &v);
      p->d[k] = v;
    }
  } else if (t == kOfxParamTypeDouble3D) {
    for (int k = 0; k < 3; k++) {
      double v = 0.0;
      props.get_double(kOfxParamPropDefault, k, &v);
      p->d[k] = v;
    }
  } else if (t == kOfxParamTypeInteger2D) {
    for (int k = 0; k < 2; k++) {
      int v = 0;
      props.get_int(kOfxParamPropDefault, k, &v);
      p->i[k] = v;
    }
  } else if (t == kOfxParamTypeInteger3D) {
    for (int k = 0; k < 3; k++) {
      int v = 0;
      props.get_int(kOfxParamPropDefault, k, &v);
      p->i[k] = v;
    }
  } else if (t == kOfxParamTypeString || t == kOfxParamTypeStrChoice) {
    props.get_string(kOfxParamPropDefault, 0, &p->s);
  }
}

// True for parameter types that Olive shows as an editable row in the Effects tab.
static bool ofx_is_control_param(const OfxParamInfo& p) {
  if (p.secret) return false;
  const std::string& t = p.type;
  return t == kOfxParamTypeDouble || t == kOfxParamTypeInteger || t == kOfxParamTypeBoolean ||
      t == kOfxParamTypeChoice || t == kOfxParamTypeRGBA || t == kOfxParamTypeRGB ||
      t == kOfxParamTypeStrChoice || t == kOfxParamTypeString ||
      t == kOfxParamTypeDouble2D || t == kOfxParamTypeDouble3D ||
      t == kOfxParamTypeInteger2D || t == kOfxParamTypeInteger3D;
}

// True when a page label is a generic name such as "Page 2", which plug-ins use to lay out
// parameters one page at a time instead of naming a real category.
static bool ofx_is_auto_page_label(const std::string& label) {
  if (label.size() <= 5) return false;
  std::string head(label, 0, 5);
  if (head != "Page " && head != "page ") return false;
  for (size_t i = 5; i < label.size(); i++) {
    if (label[i] < '0' || label[i] > '9') return false;
  }
  return true;
}

static std::string ofx_lower_ascii(const std::string& s) {
  std::string out = s;
  for (size_t i = 0; i < out.size(); i++) {
    if (out[i] >= 'A' && out[i] <= 'Z') out[i] = char(out[i] - 'A' + 'a');
  }
  return out;
}

static bool ofx_contains_text(const std::string& s, const char* needle) {
  return s.find(needle) != std::string::npos;
}

static bool ofx_starts_with_text(const std::string& s, const char* prefix) {
  const size_t n = std::strlen(prefix);
  return s.size() >= n && s.compare(0, n, prefix) == 0;
}

static std::string ofx_title_case(const std::string& s) {
  std::string out = s;
  if (!out.empty() && out[0] >= 'a' && out[0] <= 'z') out[0] = char(out[0] - 'a' + 'A');
  return out;
}

// Section names that match the grouped layout used by VEGAS for S_TVDamage. The OFX plug-in
// itself only defines auto pages named "Page 2", "Page 3" and so on, so the category names
// come from the parameter labels. Parameters not in this table stay at the top level.
struct OfxSapphireRule {
  const char* label;
  const char* section;
  bool open;
};

static const OfxSapphireRule kOfxTVDamageRules[] = {
  // Mocha and mask controls
  { "Blur Mocha", "Mocha", false },
  { "Mocha Opacity", "Mocha", false },
  { "Invert Mocha", "Mocha", false },
  { "Resize Mocha", "Mocha", false },
  { "Resize Rel X", "Mocha", false },
  { "Resize Rel Y", "Mocha", false },
  { "Shift Mocha X", "Mocha", false },
  { "Shift Mocha Y", "Mocha", false },
  { "Bypass Mocha", "Mocha", false },
  { "Show Mocha Only", "Mocha", false },
  { "Combine Masks", "Mocha", false },
  { "Mask Use", "Mocha", false },
  { "Blur Mask", "Mocha", false },
  { "Invert Mask", "Mocha", false },

  // Static starts open, like the VEGAS layout
  { "Static Amplitude", "Static", true },
  { "Static Density", "Static", true },

  { "Interference Frequency", "Interference Details", false },
  { "Dots Speed X", "Interference Details", false },
  { "Dots Speed Y", "Interference Details", false },
  { "Jitter Amount", "Interference Details", false },

  { "Num Ghosts", "Ghosting Details", false },
  { "Negative Ghosts", "Ghosting Details", false },
  { "Spacing", "Ghosting Details", false },
  { "Vary Position", "Ghosting Details", false },
  { "Shift", "Ghosting Details", false },
  { "Blur", "Ghosting Details", false },

  { "H Frequency", "Horiz. Hold Details", false },
  { "H Time Vary", "Horiz. Hold Details", false },
  { "H Octaves", "Horiz. Hold Details", false },
  { "Border Width", "Horiz. Hold Details", false },

  { "V Frequency", "Vert. Hold Details", false },
  { "V Speed", "Vert. Hold Details", false },
  { "V Random", "Vert. Hold Details", false },
  { "Border Height", "Vert. Hold Details", false },
  { "Border Data", "Vert. Hold Details", false },

  { "Bar Roll Speed", "Bars Details", false },
  { "Bar Sharpness", "Bars Details", false },
  { "Bar Frequency", "Bars Details", false },
  { "Bar1 Width", "Bars Details", false },
  { "Bar2 Rel Frequency", "Bars Details", false },
  { "Bar2 Sharpness", "Bars Details", false },

  { "Color Frequency", "Stripes Details", false },
  { "Color Angle", "Stripes Details", false },
  { "Roll Speed", "Stripes Details", false },

  { "FF Band Frequency", "Fast Forward Details", false },
  { "FF Band Shift", "Fast Forward Details", false },
  { "FF Band Height", "Fast Forward Details", false },

  { "Dropout Length", "Dropouts Details", false },
  { "Dropout Gap Length", "Dropouts Details", false },
  { "Dropout Y Freq", "Dropouts Details", false },
  { "Dropout Y Threshold", "Dropouts Details", false },
  { "Dropouts Always", "Dropouts Details", false },

  { "Vignette Radius", "Vignette Details", false },
  { "Vignette Edge Softness", "Vignette Details", false },
  { "Vignette Rel Height", "Vignette Details", false },

  { "Scanlines", "Scanlines", false },
  { "Scanlines Rel Freq", "Scanlines", false },

  { "Orthicon", "Orthicon", false },
  { "Threshold", "Orthicon", false },
  { "Darks Width", "Orthicon", false },

  { "Hue Shift", "Color Correct", false },
  { "Saturation", "Color Correct", false },
  { "Scale Lights", "Color Correct", false },
  { "Offset Darks", "Color Correct", false },
  { "Tint Lights", "Color Correct", false },
  { "Tint Darks", "Color Correct", false },

  { "Flare Width", "TurnOff Details", false },
  { "Flare Brightness", "TurnOff Details", false },
  { "Fade Out Time", "TurnOff Details", false }
};

// Return a grouping key from the first meaningful word of a Sapphire parameter label.
// "Show Edge Width" and "Enable Motion Blur" skip their leading verb; labels such as
// "Bars Brightness" and "Bar Roll Speed" share the "bars" key.
static std::string ofx_sapphire_group_key(const std::string& label) {
  const std::string lower = ofx_lower_ascii(label);
  std::vector<std::string> words;
  std::string cur;
  for (size_t i = 0; i < lower.size(); i++) {
    const char c = lower[i];
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      cur += c;
    } else if (!cur.empty()) {
      words.push_back(cur);
      cur.clear();
    }
  }
  if (!cur.empty()) words.push_back(cur);

  size_t wi = 0;
  while (wi < words.size()) {
    const std::string& w = words[wi];
    if (w == "show" || w == "enable" || w == "disable" || w == "rel" ||
        w == "relative" || w == "vary") {
      wi++;
      continue;
    }
    break;
  }
  if (wi >= words.size()) return std::string();

  std::string key = words[wi];
  if (key == "bar" || key == "bars" || key == "bar1" || key == "bar2") key = "bars";
  else if (key == "dropout" || key == "dropouts") key = "dropouts";
  else if (key == "ghost" || key == "ghosts" || key == "ghosting") key = "ghosts";
  else if (key == "scanline" || key == "scanlines") key = "scanlines";
  else if (key == "block" || key == "blocks") key = "blocks";
  else if (key == "mo") key = "motion";
  else if (key == "red" || key == "green" || key == "blue" || key == "rgb") key = "rgb";
  return key;
}

static std::string ofx_sapphire_group_title(const std::string& key) {
  if (key == "bars") return "Bars";
  if (key == "dropouts") return "Dropouts";
  if (key == "ghosts") return "Ghosting";
  if (key == "scanlines") return "Scanlines";
  if (key == "motion") return "Motion Blur";
  if (key == "rgb") return "RGB";
  return ofx_title_case(key);
}

// Sapphire's OFX plug-in exposes one auto page per parameter instead of named groups. Build
// VEGAS-style sections from the labels so the Effects tab stays compact and usable.
static void ofx_assign_sapphire_sections(OfxPluginInfo& info) {
  const std::string lower_id = ofx_lower_ascii(info.identifier);
  const bool tvdamage = ofx_contains_text(lower_id, "tvdamage");

  if (tvdamage) {
    for (size_t i = 0; i < info.params.size(); i++) {
      OfxParamInfo& p = info.params[i];
      if (!ofx_is_control_param(p) || !p.section.empty()) continue;
      for (size_t r = 0; r < sizeof(kOfxTVDamageRules) / sizeof(kOfxTVDamageRules[0]); r++) {
        if (p.label == kOfxTVDamageRules[r].label) {
          p.section = kOfxTVDamageRules[r].section;
          p.section_open = kOfxTVDamageRules[r].open;
          break;
        }
      }
    }
    return;
  }

  // first pass: Mocha and mask parameters always form one collapsed section
  bool has_mocha = false;
  for (size_t i = 0; i < info.params.size(); i++) {
    const OfxParamInfo& p = info.params[i];
    if (ofx_is_control_param(p) && ofx_contains_text(ofx_lower_ascii(p.label), "mocha")) {
      has_mocha = true;
      break;
    }
  }
  const std::string mocha_section = has_mocha ? "Mocha" : "Mask";
  std::vector<std::string> used_sections;
  int candidates = 0;
  for (size_t i = 0; i < info.params.size(); i++) {
    OfxParamInfo& p = info.params[i];
    if (!ofx_is_control_param(p)) continue;
    if (!p.section.empty()) {
      bool seen = false;
      for (size_t k = 0; k < used_sections.size(); k++) {
        if (used_sections[k] == p.section) { seen = true; break; }
      }
      if (!seen) used_sections.push_back(p.section);
      continue;
    }
    const std::string lower = ofx_lower_ascii(p.label);
    const bool mask = ofx_contains_text(lower, "mocha") || ofx_contains_text(lower, "mask") ||
        (has_mocha && ofx_starts_with_text(lower, "resize rel ")) ||
        ofx_starts_with_text(lower, "shift mocha ");
    if (mask) {
      p.section = mocha_section;
      p.section_open = false;
      bool seen = false;
      for (size_t k = 0; k < used_sections.size(); k++) {
        if (used_sections[k] == mocha_section) { seen = true; break; }
      }
      if (!seen) used_sections.push_back(mocha_section);
    } else {
      candidates++;
    }
  }

  // small effects show their few controls directly; only group effects with enough options
  if (candidates < 8) return;

  std::map<std::string, int> key_counts;
  for (size_t i = 0; i < info.params.size(); i++) {
    const OfxParamInfo& p = info.params[i];
    if (!ofx_is_control_param(p) || !p.section.empty()) continue;
    const std::string key = ofx_sapphire_group_key(p.label);
    if (!key.empty()) key_counts[key]++;
  }

  std::map<std::string, int> title_use;
  for (size_t i = 0; i < info.params.size(); i++) {
    OfxParamInfo& p = info.params[i];
    if (!ofx_is_control_param(p) || !p.section.empty()) continue;
    const std::string key = ofx_sapphire_group_key(p.label);
    if (key.empty() || key_counts[key] < 2) continue;
    std::string title = ofx_sapphire_group_title(key);
    bool clash = false;
    for (size_t k = 0; k < used_sections.size(); k++) {
      if (used_sections[k] == title) { clash = true; break; }
    }
    if (clash) title += " Details";
    p.section = title;
    p.section_open = false;
    title_use[title]++;
  }

  // if every control ended up in a group, open the first group so the effect is not a blank panel
  int root_controls = 0;
  for (size_t i = 0; i < info.params.size(); i++) {
    const OfxParamInfo& p = info.params[i];
    if (ofx_is_control_param(p) && p.section.empty()) root_controls++;
  }
  if (root_controls == 0 && !title_use.empty()) {
    const std::string& first = title_use.begin()->first;
    for (size_t i = 0; i < info.params.size(); i++) {
      OfxParamInfo& p = info.params[i];
      if (p.section == first) p.section_open = true;
    }
  }
}

// Assign each parameter to a UI section using OFX groups and pages. Parameters in a group use the
// label of the outermost group; parameters that only belong to a page use the page label. Any
// remaining parameter goes into a default section, so an OFX effect never shows every parameter
// at once in the Effects tab.
//
// Some plug-ins (Sapphire, for example) create one page per parameter, named "Page 2", "Page 3"
// and so on. Those pages are layout artefacts, not categories, so a page becomes a UI section only
// when it holds more than one usable parameter.
static void ofx_resolve_sections(OfxPluginInfo& info) {
  const int n = int(info.params.size());
  std::map<std::string, int> index_by_name;
  for (int i = 0; i < n; i++) index_by_name[info.params[size_t(i)].name] = i;

  const std::string lower_id = ofx_lower_ascii(info.identifier);
  const bool sapphire = ofx_contains_text(lower_id, "sapphire");

  // recursive count of visible control parameters under a group or page
  // (std::function would need <functional>; use a small recursive lambda instead)
  struct Counter {
    const OfxPluginInfo& info;
    const std::map<std::string, int>& by_name;
    int group_count(const std::string& group_name, int depth) const {
      if (depth > 32) return 0;
      int count = 0;
      for (int j = 0; j < int(info.params.size()); j++) {
        const OfxParamInfo& c = info.params[size_t(j)];
        if (c.parent != group_name) continue;
        if (c.type == kOfxParamTypeGroup) count += group_count(c.name, depth + 1);
        else if (ofx_is_control_param(c)) count++;
      }
      return count;
    }
    int page_count(const OfxParamInfo& page) const {
      int count = 0;
      for (size_t k = 0; k < page.page_children.size(); k++) {
        std::map<std::string, int>::const_iterator it = by_name.find(page.page_children[k]);
        if (it == by_name.end()) continue;
        const OfxParamInfo& c = info.params[size_t(it->second)];
        if (c.type == kOfxParamTypeGroup) count += group_count(c.name, 0);
        else if (ofx_is_control_param(c)) count++;
      }
      return count;
    }
  };
  Counter counter = { info, index_by_name };

  // group membership first: it is the strongest category signal
  for (int i = 0; i < n; i++) {
    OfxParamInfo& p = info.params[size_t(i)];
    if (!ofx_is_control_param(p)) continue;
    if (p.parent.empty()) continue;
    std::string top = p.parent;
    for (int depth = 0; depth < 16; depth++) {
      std::map<std::string, int>::const_iterator it = index_by_name.find(top);
      if (it == index_by_name.end()) break;
      const OfxParamInfo& g = info.params[size_t(it->second)];
      if (g.parent.empty() || g.type == kOfxParamTypePage) break;
      top = g.parent;
    }
    std::map<std::string, int>::const_iterator it = index_by_name.find(top);
    if (it == index_by_name.end()) continue;
    const OfxParamInfo& g = info.params[size_t(it->second)];
    p.section = g.label.empty() ? g.name : g.label;
    p.section_open = g.group_open;
  }

  // page membership: skip single-parameter pages (auto-generated layout pages)
  for (int i = 0; i < n; i++) {
    const OfxParamInfo& page = info.params[size_t(i)];
    if (page.type != kOfxParamTypePage) continue;
    if (counter.page_count(page) < 2) continue;
    const std::string page_label = page.label.empty() ? page.name : page.label;
    if (ofx_is_auto_page_label(page_label)) continue;
    for (size_t k = 0; k < page.page_children.size(); k++) {
      std::map<std::string, int>::const_iterator it = index_by_name.find(page.page_children[k]);
      if (it == index_by_name.end()) continue;
      OfxParamInfo& child = info.params[size_t(it->second)];
      if (ofx_is_control_param(child) && child.section.empty()) child.section = page_label;
    }
  }

  // Sapphire has no named categories in OFX, so use label-based categories there
  if (sapphire) ofx_assign_sapphire_sections(info);

  // parameters without a page or group get a default section
  std::vector<std::string> sections;
  for (int i = 0; i < n; i++) {
    OfxParamInfo& p = info.params[size_t(i)];
    if (!ofx_is_control_param(p)) continue;
    if (p.section.empty() && !sapphire) {
      p.section = "Parameters";
      p.section_open = false;
    }
    if (p.section.empty()) continue;
    bool seen = false;
    for (size_t k = 0; k < sections.size(); k++) {
      if (sections[k] == p.section) { seen = true; break; }
    }
    if (!seen) sections.push_back(p.section);
  }

  // an effect with only one section starts collapsed so its parameters stay compact
  if (!sapphire && sections.size() <= 1) {
    for (int i = 0; i < n; i++) info.params[size_t(i)].section_open = false;
  }
}

static void ofx_register_plugin(QLibrary* library, OfxPlugin* plugin, const QString& bundle_path) {
  OfxGLContextGuard gl_context_guard;
  const std::string id(plugin->pluginIdentifier != nullptr ? plugin->pluginIdentifier : "");
  if (plugin->setHost != nullptr) plugin->setHost(&g_ofx_host);

  OfxStatus st = plugin->mainEntry(kOfxActionLoad, nullptr, nullptr, nullptr);
  if (st != kOfxStatOK && st != kOfxStatReplyDefault) {
    qWarning() << "OFX: load action failed for" << plugin->pluginIdentifier << int(st);
    return;
  }

  std::unique_ptr<OfxEffectDesc> desc(new OfxEffectDesc());
  const std::string bundle_utf8(bundle_path.toUtf8().constData());
  desc->props.set_string(kOfxPropType, 0, kOfxTypeImageEffect);
  desc->props.set_pointer(kOfxImageEffectPropPluginHandle, 0, plugin);
  desc->props.set_string(kOfxPluginPropFilePath, 0, bundle_utf8);
  desc->props.set_string(kOfxPropName, 0, id);
  desc->props.set_string(kOfxPropLabel, 0, id);
  desc->props.set_int(kOfxPropVersion, 0, int(plugin->pluginVersionMajor));
  desc->props.set_int(kOfxPropVersion, 1, int(plugin->pluginVersionMinor));
  desc->props.set_string(kOfxPropVersionLabel, 0,
                         std::to_string(plugin->pluginVersionMajor) + "." + std::to_string(plugin->pluginVersionMinor));
  desc->props.set_int(kOfxImageEffectPluginPropSingleInstance, 0, 0);
  desc->props.set_int(kOfxImageEffectPluginPropHostFrameThreading, 0, 0);

  OfxPropSet describe_args;
  describe_args.set_int(kOfxPropIsInteractive, 0, 0);
  st = plugin->mainEntry(kOfxActionDescribe, desc.get(), ofx_ps_handle(&describe_args), nullptr);
  if (st != kOfxStatOK && st != kOfxStatReplyDefault) {
    qWarning() << "OFX: describe failed for" << QString::fromStdString(id) << int(st);
    return;
  }

  // supported contexts, in our order of preference
  std::vector<std::string> contexts;
  for (int k = 0; ; k++) {
    std::string ctx;
    if (!desc->props.get_string(kOfxImageEffectPropSupportedContexts, k, &ctx)) break;
    contexts.push_back(ctx);
  }

  std::string chosen;
  const char* preferred[3] = {
    kOfxImageEffectContextFilter,
    kOfxImageEffectContextGeneral,
    kOfxImageEffectContextGenerator
  };
  for (int p = 0; p < 3 && chosen.empty(); p++) {
    for (size_t c = 0; c < contexts.size(); c++) {
      if (contexts[c] == preferred[p]) {
        chosen = contexts[c];
        break;
      }
    }
  }
  if (chosen.empty()) {
    // Transition / Paint / Retimer contexts are not supported by this host
    return;
  }

  desc->context = chosen;
  desc->props.set_string(kOfxImageEffectPropContext, 0, chosen);
  OfxPropSet dic_args;
  dic_args.set_string(kOfxImageEffectPropContext, 0, chosen);
  dic_args.set_int(kOfxPropIsInteractive, 0, 0);
  st = plugin->mainEntry(kOfxImageEffectActionDescribeInContext, desc.get(), ofx_ps_handle(&dic_args), nullptr);
  if (st != kOfxStatOK && st != kOfxStatReplyDefault) {
    qWarning() << "OFX: describe in context failed for" << QString::fromStdString(id) << int(st);
    return;
  }

  if (desc->find_clip(kOfxImageEffectOutputClipName) == nullptr) {
    qWarning() << "OFX: plugin" << QString::fromStdString(id) << "has no Output clip";
    return;
  }
  if (chosen == kOfxImageEffectContextFilter && desc->find_clip(kOfxImageEffectSimpleSourceClipName) == nullptr) {
    qWarning() << "OFX: filter plugin" << QString::fromStdString(id) << "has no Source clip";
    return;
  }

  // build the plug-in info exposed to Olive
  std::unique_ptr<OfxPluginEntry> entry(new OfxPluginEntry());
  entry->library = library;
  entry->plugin = plugin;
  entry->desc = std::move(desc);

  OfxPluginInfo& info = entry->info;
  info.identifier = id;
  info.bundle_path = bundle_utf8;
  info.context = chosen;
  info.is_generator = (chosen == kOfxImageEffectContextGenerator);
  info.version_major = int(plugin->pluginVersionMajor);
  info.version_minor = int(plugin->pluginVersionMinor);

  std::string s;
  if (entry->desc->props.get_string(kOfxPropLabel, 0, &s) && !s.empty()) info.label = s; else info.label = id;
  if (entry->desc->props.get_string(kOfxImageEffectPluginPropGrouping, 0, &s)) info.grouping = s;
  int iv = 0;
  if (entry->desc->props.get_int(kOfxImageEffectPluginPropSingleInstance, 0, &iv)) info.single_instance = (iv != 0);

  // GPU and CPU render capabilities. Old plug-ins do not set these properties; they are treated as
  // CPU-only, which keeps their existing behaviour unchanged.
  if (entry->desc->props.get_string(kOfxImageEffectPropOpenGLRenderSupported, 0, &s)) {
    info.supports_opengl = (s == "true" || s == "needed");
    info.needs_opengl = (s == "needed");
  }
  if (entry->desc->props.get_string(kOfxImageEffectPropCPURenderSupported, 0, &s)) {
    info.supports_cpu = (s != "false");
  }
  if (info.needs_opengl) info.supports_cpu = false;

  info.gl_depth = 0; // shader plug-ins often leave the depth unset; byte is the host default
  bool has_gl_depth = false;
  bool gl_byte = false;
  bool gl_short = false;
  bool gl_half = false;
  bool gl_float = false;
  for (int k = 0; ; k++) {
    std::string d;
    if (!entry->desc->props.get_string(kOfxOpenGLPropPixelDepth, k, &d)) break;
    has_gl_depth = true;
    if (d == kOfxBitDepthByte) gl_byte = true;
    else if (d == kOfxBitDepthShort) gl_short = true;
    else if (d == kOfxBitDepthHalf) gl_half = true;
    else if (d == kOfxBitDepthFloat) gl_float = true;
  }
  if (has_gl_depth) {
    if (gl_byte) info.gl_depth = 0;
    else if (gl_short) info.gl_depth = 1;
    else if (gl_half) info.gl_depth = 2;
    else if (gl_float) info.gl_depth = 3;
    else info.gl_depth = -1;
  }

  if (!info.supports_cpu && (!info.supports_opengl || info.gl_depth < 0)) {
    qWarning() << "OFX: plugin" << QString::fromStdString(id)
               << "needs a GPU render path this host cannot provide";
    return;
  }

  std::vector<std::string> depths;
  for (int k = 0; ; k++) {
    std::string d;
    if (!entry->desc->props.get_string(kOfxImageEffectPropSupportedPixelDepths, k, &d)) break;
    depths.push_back(d);
  }
  info.supports_float = false;
  info.supports_byte = false;
  for (size_t k = 0; k < depths.size(); k++) {
    if (depths[k] == kOfxBitDepthFloat) info.supports_float = true;
    if (depths[k] == kOfxBitDepthByte) info.supports_byte = true;
  }
  if (!info.supports_float && !info.supports_byte) {
    // the plug-in has not declared a depth we can deliver; fall back to 8-bit RGBA
    info.supports_byte = true;
  }

  for (size_t k = 0; k < entry->desc->clips.size(); k++) {
    info.clip_names.push_back(entry->desc->clips[k]->name);
  }
  for (size_t k = 0; k < entry->desc->params.size(); k++) {
    OfxParamInfo pi;
    ofx_fill_param_info(entry->desc->params[k].get(), &pi);
    info.params.push_back(pi);
  }
  ofx_resolve_sections(info);

  qInfo() << "OFX: loaded plugin" << QString::fromStdString(info.label)
          << "(" << QString::fromStdString(info.identifier) << ") from" << bundle_path;

  ofx_entries().push_back(std::move(entry));
}

static QStringList ofx_split_env_paths(const QString& value) {
  QStringList out;
  const QChar sep = QDir::listSeparator();
  QString cur;
  for (int i = 0; i < value.size(); i++) {
    if (value.at(i) == sep) {
      if (!cur.isEmpty()) out.append(cur);
      cur.clear();
    } else {
      cur.append(value.at(i));
    }
  }
  if (!cur.isEmpty()) out.append(cur);
  return out;
}

static QStringList ofx_search_paths() {
  QStringList paths;

  // explicit plug-in paths from OFX_PLUGIN_PATH
  paths.append(ofx_split_env_paths(QString::fromLocal8Bit(qgetenv("OFX_PLUGIN_PATH"))));

  QDir app(QCoreApplication::applicationDirPath());
  paths.append(app.filePath("ofx"));
  paths.append(app.filePath("OFX"));
  paths.append(app.filePath("effects/ofx"));
  paths.append(app.filePath("effects/OFX"));
  paths.append(app.filePath("../OFX/Plugins"));
  paths.append(app.filePath("../ofx"));

#if defined(Q_OS_WIN)
  paths.append("C:/Program Files/Common Files/OFX/Plugins");
  paths.append("C:/Program Files (x86)/Common Files/OFX/Plugins");
  paths.append("C:/Program Files/OFX/Plugins");
  paths.append("C:/Program Files (x86)/OFX/Plugins");
  QString programData = QString::fromLocal8Bit(qgetenv("PROGRAMDATA"));
  if (!programData.isEmpty()) paths.append(QDir(programData).filePath("OFX/Plugins"));
#elif defined(Q_OS_MACOS)
  paths.append("/Library/OFX/Plugins");
  paths.append(QDir::homePath() + "/Library/OFX/Plugins");
#else
  paths.append("/usr/OFX/Plugins");
  paths.append("/usr/local/OFX/Plugins");
  paths.append(QDir::homePath() + "/.OFX/Plugins");
  paths.append("/opt/OFX/Plugins");
#endif

  return paths;
}

static QString ofx_find_bundle_binary(const QString& bundle_dir) {
  QDir dir(bundle_dir);
  const QString base = QFileInfo(bundle_dir).completeBaseName();

  QStringList direct;
  direct << base
         << base + ".ofx"
         << base + ".dll"
         << base + ".so"
         << base + ".dylib"
         << "Contents/MacOS/" + base
         << "Contents/Win64/" + base + ".ofx";

  for (int i = 0; i < direct.size(); i++) {
    QFileInfo fi(dir.filePath(direct.at(i)));
    if (fi.isFile()) return fi.absoluteFilePath();
  }

  // fall back to the first shared library / OFX binary found inside the bundle
  QDirIterator it(bundle_dir, QDir::Files, QDirIterator::Subdirectories);
  int guard = 0;
  while (it.hasNext() && guard < 512) {
    const QString p = it.next();
    guard++;
    if (p.endsWith(".ofx", Qt::CaseInsensitive) ||
        p.endsWith(".dll", Qt::CaseInsensitive) ||
        p.endsWith(".so", Qt::CaseInsensitive) ||
        p.endsWith(".dylib", Qt::CaseInsensitive)) {
      return p;
    }
  }
  return QString();
}

static void ofx_load_bundle(const QString& binary_path, const QString& bundle_path, QSet<QString>& loaded_libraries) {
  QString key = QFileInfo(binary_path).canonicalFilePath();
  if (key.isEmpty()) key = QFileInfo(binary_path).absoluteFilePath();
  if (loaded_libraries.contains(key)) return;
  loaded_libraries.insert(key);

  QLibrary* library = new QLibrary(binary_path);
  if (!library->load()) {
    qWarning() << "OFX: failed to load plugin bundle" << binary_path << ":" << library->errorString();
    delete library;
    return;
  }

  typedef int (*OfxGetNumberOfPluginsFunc)(void);
  typedef OfxPlugin* (*OfxGetPluginFunc)(int);
  typedef void (*OfxSetHostFunc)(OfxHost*);

  OfxGetNumberOfPluginsFunc get_num = reinterpret_cast<OfxGetNumberOfPluginsFunc>(library->resolve("OfxGetNumberOfPlugins"));
  OfxGetPluginFunc get_plugin = reinterpret_cast<OfxGetPluginFunc>(library->resolve("OfxGetPlugin"));
  OfxSetHostFunc set_host = reinterpret_cast<OfxSetHostFunc>(library->resolve("OfxSetHost"));

  if (get_num == nullptr || get_plugin == nullptr) {
    qWarning() << "OFX: bundle has no OFX entry points:" << binary_path;
    library->unload();
    delete library;
    return;
  }

  if (set_host != nullptr) set_host(&g_ofx_host);

  const int count = get_num();
  for (int i = 0; i < count; i++) {
    OfxPlugin* plugin = get_plugin(i);
    if (plugin == nullptr || plugin->pluginApi == nullptr || plugin->mainEntry == nullptr) continue;
    if (std::strcmp(plugin->pluginApi, kOfxImageEffectPluginApi) != 0) continue;
    if (plugin->apiVersion != kOfxImageEffectPluginApiVersion) continue;
    if (plugin->pluginIdentifier == nullptr) continue;
    ofx_register_plugin(library, plugin, bundle_path);
  }
}

static void ofx_scan_directory(const QString& path, int depth, QSet<QString>& loaded_libraries) {
  if (depth > 8) return;
  QDir dir(path);
  if (!dir.exists()) return;

  QFileInfoList entries = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name);
  for (int i = 0; i < entries.size(); i++) {
    const QFileInfo& fi = entries.at(i);
    if (fi.isDir()) {
      if (fi.fileName().endsWith(".ofx", Qt::CaseInsensitive)) {
        QString bin = ofx_find_bundle_binary(fi.absoluteFilePath());
        if (!bin.isEmpty()) ofx_load_bundle(bin, fi.absoluteFilePath(), loaded_libraries);
      } else {
        ofx_scan_directory(fi.absoluteFilePath(), depth + 1, loaded_libraries);
      }
    } else if (fi.fileName().endsWith(".ofx", Qt::CaseInsensitive)) {
      ofx_load_bundle(fi.absoluteFilePath(), fi.absoluteFilePath(), loaded_libraries);
    }
  }
}

void ofx_scan_plugins() {
  if (g_ofx_host_ready) return;
  ofx_init_host();
  g_ofx_host_ready = true;

  QSet<QString> loaded_libraries;
  QStringList paths = ofx_search_paths();
  for (int i = 0; i < paths.size(); i++) {
    ofx_scan_directory(paths.at(i), 0, loaded_libraries);
  }
  qInfo() << "OFX: scan finished," << ofx_plugin_count() << "plugin(s) registered";
}

/* ============================================================================
 * Instance API
 * ========================================================================== */

OfxInstance* ofx_instance_create(int plugin_index, double fps, int width, int height,
                                 int project_width, int project_height) {
  if (plugin_index < 0 || plugin_index >= ofx_plugin_count()) return nullptr;
  OfxPluginEntry* entry = ofx_entries()[size_t(plugin_index)].get();
  if (entry == nullptr || entry->plugin == nullptr || entry->plugin->mainEntry == nullptr || entry->desc == nullptr) {
    return nullptr;
  }
  OfxEffectDesc* desc = entry->desc.get();
  if (fps <= 0.0) fps = 30.0;
  if (project_width <= 0) project_width = width;
  if (project_height <= 0) project_height = height;
  const double sx = (project_width > 0) ? double(width) / double(project_width) : 1.0;
  const double sy = (project_height > 0) ? double(height) / double(project_height) : 1.0;

  std::unique_ptr<OfxInstance> inst(new OfxInstance());
  inst->entry = entry;
  inst->desc = desc;
  inst->props = desc->props;
  inst->props.owner = inst.get();
  inst->props.reset(kOfxPropInstanceData);
  inst->width = width;
  inst->height = height;
  inst->project_width = project_width;
  inst->project_height = project_height;
  inst->fps = fps;
  inst->time_frames = 0.0;
  inst->is_generator = (desc->context == kOfxImageEffectContextGenerator);
  int temporal_value = 0;
  if (desc->props.get_int(kOfxImageEffectPropTemporalClipAccess, 0, &temporal_value)
      && temporal_value != 0) {
    inst->temporal_access = true;
  }

  const std::string depth = entry->info.supports_float ? std::string(kOfxBitDepthFloat) : std::string(kOfxBitDepthByte);
  inst->depth = depth;
  const double frame_end = 3600.0 * fps;

  OfxPropSet& p = inst->props;
  p.set_string(kOfxPropType, 0, kOfxTypeImageEffectInstance);
  p.set_string(kOfxImageEffectPropContext, 0, desc->context);
  p.set_pointer(kOfxPropInstanceData, 0, nullptr);
  p.set_pointer(kOfxImageEffectPropPluginHandle, 0, entry->plugin);
  p.set_pointer(kOfxPropHostOSHandle, 0, g_ofx_host_os_handle);
  p.set_double(kOfxImageEffectPropProjectSize, 0, double(project_width));
  p.set_double(kOfxImageEffectPropProjectSize, 1, double(project_height));
  p.set_double(kOfxImageEffectPropProjectExtent, 0, double(project_width));
  p.set_double(kOfxImageEffectPropProjectExtent, 1, double(project_height));
  p.set_double(kOfxImageEffectPropProjectOffset, 0, 0.0);
  p.set_double(kOfxImageEffectPropProjectOffset, 1, 0.0);
  p.set_double(kOfxImageEffectPropProjectPixelAspectRatio, 0, 1.0);
  p.set_double(kOfxImageEffectPropFrameRate, 0, fps);
  p.set_double(kOfxImageEffectPropFrameRange, 0, 0.0);
  p.set_double(kOfxImageEffectPropFrameRange, 1, frame_end);
  p.set_double(kOfxImageEffectInstancePropEffectDuration, 0, frame_end);
  p.set_int(kOfxPropIsInteractive, 0, 1);
  p.set_int(kOfxImageEffectInstancePropSequentialRender, 0, 0);
  p.set_double(kOfxPropTime, 0, 0.0);
  p.set_double(kOfxImageEffectPropRenderScale, 0, sx);
  p.set_double(kOfxImageEffectPropRenderScale, 1, sy);
  p.set_double(kOfxImageEffectPropRegionOfInterest, 0, 0.0);
  p.set_double(kOfxImageEffectPropRegionOfInterest, 1, 0.0);
  p.set_double(kOfxImageEffectPropRegionOfInterest, 2, double(project_width));
  p.set_double(kOfxImageEffectPropRegionOfInterest, 3, double(project_height));

  // clips
  for (size_t i = 0; i < desc->clips.size(); i++) {
    OfxClipDesc* cd = desc->clips[i].get();
    std::unique_ptr<OfxClipInst> ci(new OfxClipInst());
    ci->props = cd->props;
    ci->props.owner = ci.get();
    ci->instance = inst.get();
    ci->name = cd->name;
    ci->is_output = (cd->name == kOfxImageEffectOutputClipName);
    int iv = 0;
    ci->optional = cd->props.get_int(kOfxImageClipPropOptional, 0, &iv) && iv != 0;
    ci->connected = ci->is_output || !ci->optional;
    int temporal_value = 0;
    if (cd->props.get_int(kOfxImageEffectPropTemporalClipAccess, 0, &temporal_value)
        && temporal_value != 0) {
      inst->temporal_access = true;
    }

    OfxPropSet& cp = ci->props;
    cp.set_string(kOfxPropType, 0, kOfxTypeClip);
    cp.set_string(kOfxPropName, 0, ci->name);
    cp.set_string(kOfxImageEffectPropPixelDepth, 0, depth);
    cp.set_string(kOfxImageClipPropUnmappedPixelDepth, 0, depth);
    cp.set_string(kOfxImageEffectPropComponents, 0, kOfxImageComponentRGBA);
    cp.set_string(kOfxImageClipPropUnmappedComponents, 0, kOfxImageComponentRGBA);
    cp.set_string(kOfxImageEffectPropPreMultiplication, 0, kOfxImagePreMultiplied);
    cp.set_double(kOfxImagePropPixelAspectRatio, 0, 1.0);
    cp.set_double(kOfxImageEffectPropFrameRate, 0, fps);
    cp.set_double(kOfxImageEffectPropUnmappedFrameRate, 0, fps);
    cp.set_double(kOfxImageEffectPropFrameRange, 0, 0.0);
    cp.set_double(kOfxImageEffectPropFrameRange, 1, frame_end);
    cp.set_double(kOfxImageEffectPropUnmappedFrameRange, 0, 0.0);
    cp.set_double(kOfxImageEffectPropUnmappedFrameRange, 1, frame_end);
    cp.set_string(kOfxImageClipPropFieldOrder, 0, kOfxImageFieldNone);
    cp.set_int(kOfxImageClipPropContinuousSamples, 0, 0);
    cp.set_int(kOfxImageClipPropConnected, 0, ci->connected ? 1 : 0);

    inst->clips.push_back(std::move(ci));
  }

  // parameters
  for (size_t i = 0; i < desc->params.size(); i++) {
    OfxParamDesc* pd = desc->params[i].get();
    std::unique_ptr<OfxParamInst> pi(new OfxParamInst());
    pi->props = pd->props;
    pi->props.owner = pi.get();
    pi->instance = inst.get();
    pi->name = pd->name;
    pi->type = pd->type;
    pi->index = int(i);
    pi->props.set_int(kOfxParamPropIsAnimating, 0, 0);
    pi->props.set_int(kOfxParamPropIsAutoKeying, 0, 0);
    ofx_init_param_defaults(pi.get(), pd->props);
    inst->params.push_back(std::move(pi));
  }

  // Plug-ins may create their own OpenGL context during instance creation.
  OfxGLContextGuard gl_context_guard;

  OfxInstance* raw = inst.release();
  OfxStatus st = entry->plugin->mainEntry(kOfxActionCreateInstance, raw, nullptr, nullptr);
  raw->created = (st == kOfxStatOK || st == kOfxStatReplyDefault);
  if (!raw->created) {
    qWarning() << "OFX: create instance failed for" << QString::fromStdString(entry->info.identifier) << int(st);
    return raw;
  }

  // tell the plug-in about the clip formats (clip preferences action)
  OfxPropSet inargs;
  inargs.set_double(kOfxPropTime, 0, 0.0);
  inargs.set_string(kOfxImageEffectPropFieldToRender, 0, kOfxImageFieldNone);
  inargs.set_double(kOfxImageEffectPropRenderScale, 0, sx);
  inargs.set_double(kOfxImageEffectPropRenderScale, 1, sy);
  inargs.set_int(kOfxImageEffectPropSequentialRenderStatus, 0, 0);
  inargs.set_int(kOfxImageEffectPropInteractiveRenderStatus, 0, 1);

  OfxPropSet outargs;
  outargs.set_string(kOfxImageClipPropFieldOrder, 0, kOfxImageFieldNone);
  outargs.set_string(kOfxImageEffectPropPreMultiplication, 0, kOfxImagePreMultiplied);
  outargs.set_double(kOfxImageEffectPropFrameRate, 0, fps);
  outargs.set_int(kOfxImageClipPropContinuousSamples, 0, 0);
  outargs.set_int(kOfxImageEffectFrameVarying, 0, 0);
  for (size_t i = 0; i < raw->clips.size(); i++) {
    OfxClipInst* c = raw->clips[i].get();
    outargs.set_string(std::string("OfxImageClipPropComponents_") + c->name, 0, kOfxImageComponentRGBA);
    outargs.set_string(std::string("OfxImageClipPropDepth_") + c->name, 0, depth);
    outargs.set_double(std::string("OfxImageClipPropPAR_") + c->name, 0, 1.0);
  }
  entry->plugin->mainEntry(kOfxImageEffectActionGetClipPreferences, raw, ofx_ps_handle(&inargs), ofx_ps_handle(&outargs));

  return raw;
}

void ofx_instance_destroy(OfxInstance* inst) {
  if (inst == nullptr) return;
  for (size_t i = 0; i < inst->live_images.size(); i++) {
    delete inst->live_images[i];
  }
  inst->live_images.clear();
  for (size_t i = 0; i < inst->live_textures.size(); i++) {
    delete inst->live_textures[i];
  }
  inst->live_textures.clear();
  if (inst->created && inst->entry != nullptr && inst->entry->plugin != nullptr && inst->entry->plugin->mainEntry != nullptr) {
    OfxGLContextGuard gl_context_guard;
    if (inst->edit_open) {
      ofx_instance_end_edit(inst);
    }
    inst->entry->plugin->mainEntry(kOfxActionDestroyInstance, inst, nullptr, nullptr);
  }
  delete inst;
}

static OfxParamInst* ofx_param_at(OfxInstance* inst, int index) {
  if (inst == nullptr || index < 0 || size_t(index) >= inst->params.size()) return nullptr;
  return inst->params[size_t(index)].get();
}

void ofx_instance_set_double(OfxInstance* inst, int param_index, double v) {
  OfxParamInst* p = ofx_param_at(inst, param_index);
  if (p != nullptr) p->d[0] = v;
}

void ofx_instance_set_int(OfxInstance* inst, int param_index, int v) {
  OfxParamInst* p = ofx_param_at(inst, param_index);
  if (p != nullptr) p->i[0] = v;
}

void ofx_instance_set_rgba(OfxInstance* inst, int param_index, double r, double g, double b, double a) {
  OfxParamInst* p = ofx_param_at(inst, param_index);
  if (p != nullptr) {
    p->d[0] = r;
    p->d[1] = g;
    p->d[2] = b;
    p->d[3] = a;
  }
}

void ofx_instance_set_rgb(OfxInstance* inst, int param_index, double r, double g, double b) {
  OfxParamInst* p = ofx_param_at(inst, param_index);
  if (p != nullptr) {
    p->d[0] = r;
    p->d[1] = g;
    p->d[2] = b;
    p->d[3] = 1.0;
  }
}

void ofx_instance_set_double2(OfxInstance* inst, int param_index, double x, double y) {
  OfxParamInst* p = ofx_param_at(inst, param_index);
  if (p != nullptr) {
    p->d[0] = x;
    p->d[1] = y;
  }
}

void ofx_instance_set_double3(OfxInstance* inst, int param_index, double x, double y, double z) {
  OfxParamInst* p = ofx_param_at(inst, param_index);
  if (p != nullptr) {
    p->d[0] = x;
    p->d[1] = y;
    p->d[2] = z;
  }
}

void ofx_instance_set_int2(OfxInstance* inst, int param_index, int x, int y) {
  OfxParamInst* p = ofx_param_at(inst, param_index);
  if (p != nullptr) {
    p->i[0] = x;
    p->i[1] = y;
  }
}

void ofx_instance_set_int3(OfxInstance* inst, int param_index, int x, int y, int z) {
  OfxParamInst* p = ofx_param_at(inst, param_index);
  if (p != nullptr) {
    p->i[0] = x;
    p->i[1] = y;
    p->i[2] = z;
  }
}

void ofx_instance_set_string(OfxInstance* inst, int param_index, const std::string& s) {
  OfxParamInst* p = ofx_param_at(inst, param_index);
  if (p != nullptr) p->s = s;
}

void ofx_instance_set_param_callbacks(OfxInstance* inst, OfxParamEvalFunc eval_func,
                                      OfxParamKeyCountFunc key_count_func, OfxParamKeyTimeFunc key_time_func,
                                      void* user) {
  if (inst == nullptr) return;
  inst->eval_func = eval_func;
  inst->key_count_func = key_count_func;
  inst->key_time_func = key_time_func;
  inst->eval_user = user;
}

void ofx_instance_set_param_animating(OfxInstance* inst, int param_index, bool animating) {
  OfxParamInst* p = ofx_param_at(inst, param_index);
  if (p != nullptr) p->props.set_int(kOfxParamPropIsAnimating, 0, animating ? 1 : 0);
}

void ofx_instance_set_param_changed_callback(OfxInstance* inst, OfxParamChangedFunc callback, void* user) {
  if (inst == nullptr) return;
  inst->param_changed_func = callback;
  inst->param_changed_user = user;
}

void ofx_instance_set_frame_request_callback(OfxInstance* inst, OfxFrameRequestFunc callback, void* user) {
  if (inst == nullptr) return;
  inst->frame_request_func = callback;
  inst->frame_request_user = user;
}

void ofx_instance_set_time(OfxInstance* inst, double time_frames, double fps) {
  if (inst == nullptr) return;
  if (fps > 0.0) inst->fps = fps;
  inst->time_frames = time_frames;
  OfxPropSet& p = inst->props;
  p.set_double(kOfxPropTime, 0, time_frames);
  p.set_double(kOfxImageEffectPropFrameRate, 0, inst->fps > 0.0 ? inst->fps : 30.0);
  double sx = 1.0;
  double sy = 1.0;
  if (inst->width > 0 && inst->project_width > 0) sx = double(inst->width) / double(inst->project_width);
  if (inst->height > 0 && inst->project_height > 0) sy = double(inst->height) / double(inst->project_height);
  p.set_double(kOfxImageEffectPropRenderScale, 0, sx);
  p.set_double(kOfxImageEffectPropRenderScale, 1, sy);
}

bool ofx_instance_begin_edit(OfxInstance* inst) {
  if (inst == nullptr || !inst->created || inst->entry == nullptr || inst->entry->plugin == nullptr
      || inst->entry->plugin->mainEntry == nullptr) {
    return false;
  }
  if (inst->edit_open) return true;
  OfxGLContextGuard gl_context_guard;
  OfxStatus st = inst->entry->plugin->mainEntry(kOfxActionBeginInstanceEdit, inst, nullptr, nullptr);
  if (st == kOfxStatOK || st == kOfxStatReplyDefault) {
    inst->edit_open = true;
    qInfo() << "OFX: begin instance edit" << QString::fromStdString(inst->entry->info.identifier) << int(st);
    return true;
  }
  qWarning() << "OFX: begin instance edit failed" << QString::fromStdString(inst->entry->info.identifier) << int(st);
  return false;
}

bool ofx_instance_is_editing(const OfxInstance* inst) {
  return inst != nullptr && inst->edit_open;
}

void ofx_instance_end_edit(OfxInstance* inst) {
  if (inst == nullptr) return;
  if (inst->edit_open && inst->created && inst->entry != nullptr && inst->entry->plugin != nullptr
      && inst->entry->plugin->mainEntry != nullptr) {
    OfxGLContextGuard gl_context_guard;
    OfxStatus st = inst->entry->plugin->mainEntry(kOfxActionEndInstanceEdit, inst, nullptr, nullptr);
    qInfo() << "OFX: end instance edit" << QString::fromStdString(inst->entry->info.identifier) << int(st);
  }
  inst->edit_open = false;
}

bool ofx_instance_press_button(OfxInstance* inst, int param_index, double time_frames, double fps) {
  if (inst == nullptr || !inst->created || inst->entry == nullptr || inst->entry->plugin == nullptr
      || inst->entry->plugin->mainEntry == nullptr) {
    return false;
  }
  OfxParamInst* p = ofx_param_at(inst, param_index);
  if (p == nullptr || p->type != kOfxParamTypePushButton) return false;
  if (fps <= 0.0) fps = (inst->fps > 0.0) ? inst->fps : 30.0;
  inst->fps = fps;
  inst->time_frames = time_frames;
  OfxPropSet& props = inst->props;
  props.set_double(kOfxPropTime, 0, time_frames);
  props.set_double(kOfxImageEffectPropFrameRate, 0, fps);
  double sx = 1.0;
  double sy = 1.0;
  if (inst->width > 0 && inst->project_width > 0) sx = double(inst->width) / double(inst->project_width);
  if (inst->height > 0 && inst->project_height > 0) sy = double(inst->height) / double(inst->project_height);
  props.set_double(kOfxImageEffectPropRenderScale, 0, sx);
  props.set_double(kOfxImageEffectPropRenderScale, 1, sy);

  OfxGLContextGuard gl_context_guard;
  OfxPropSet reason_args;
  reason_args.set_string(kOfxPropChangeReason, 0, kOfxChangeUserEdited);
  inst->entry->plugin->mainEntry(kOfxActionBeginInstanceChanged, inst, ofx_ps_handle(&reason_args), nullptr);

  OfxPropSet changed_args;
  changed_args.set_string(kOfxPropType, 0, kOfxTypeParameter);
  changed_args.set_string(kOfxPropName, 0, p->name);
  changed_args.set_string(kOfxPropChangeReason, 0, kOfxChangeUserEdited);
  changed_args.set_double(kOfxPropTime, 0, time_frames);
  changed_args.set_double(kOfxImageEffectPropRenderScale, 0, sx);
  changed_args.set_double(kOfxImageEffectPropRenderScale, 1, sy);
  OfxStatus st = inst->entry->plugin->mainEntry(kOfxActionInstanceChanged, inst,
                                                 ofx_ps_handle(&changed_args), nullptr);

  inst->entry->plugin->mainEntry(kOfxActionEndInstanceChanged, inst, ofx_ps_handle(&reason_args), nullptr);
  qInfo() << "OFX: button" << QString::fromStdString(p->name) << "on"
          << QString::fromStdString(inst->entry->info.identifier) << int(st);
  return st == kOfxStatOK || st == kOfxStatReplyDefault;
}

bool ofx_render_frame(OfxInstance* inst, double time_frames, double fps, int width, int height,
                      const unsigned char* in_topdown, unsigned char* out_topdown, bool has_input) {
  if (inst == nullptr || out_topdown == nullptr || width <= 0 || height <= 0) return false;
  const size_t pixels = size_t(width) * size_t(height);
  const size_t bytes = pixels * 4;

  if (!inst->created || inst->entry == nullptr || inst->entry->plugin == nullptr || inst->entry->plugin->mainEntry == nullptr) {
    if (in_topdown != nullptr && has_input) std::memcpy(out_topdown, in_topdown, bytes);
    else std::memset(out_topdown, 0, bytes);
    return false;
  }
  if (!ofx_instance_supports_cpu(inst)) {
    if (in_topdown != nullptr && has_input) std::memcpy(out_topdown, in_topdown, bytes);
    else std::memset(out_topdown, 0, bytes);
    return false;
  }

  if (fps <= 0.0) fps = 30.0;
  inst->width = width;
  inst->height = height;
  inst->fps = fps;
  inst->time_frames = time_frames;
  inst->has_input = has_input;

  const bool use_float = (inst->depth == kOfxBitDepthFloat);

  const int row_count = height;
  const size_t row_floats = size_t(width) * 4;
  const size_t row_bytes = size_t(width) * 4;

  if (use_float) {
    inst->float_in.assign(pixels * 4, 0.0f);
    if (in_topdown != nullptr && has_input) {
      olive::parallel_for(row_count, [&](int y0, int y1) {
        for (int y = y0; y < y1; y++) {
          const unsigned char* src = in_topdown + size_t(row_count - 1 - y) * row_floats;
          float* dst = &inst->float_in[size_t(y) * row_floats];
          for (size_t k = 0; k < row_floats; k++) dst[k] = float(src[k]) / 255.0f;
        }
      });
    }
    inst->float_out.assign(pixels * 4, 0.0f);
    inst->in_ptr = inst->float_in.data();
    inst->out_ptr = inst->float_out.data();
  } else {
    inst->byte_in.assign(bytes, 0);
    if (in_topdown != nullptr && has_input) {
      olive::parallel_for(row_count, [&](int y0, int y1) {
        for (int y = y0; y < y1; y++) {
          std::memcpy(&inst->byte_in[size_t(y) * row_bytes],
                      in_topdown + size_t(row_count - 1 - y) * row_bytes, row_bytes);
        }
      });
    }
    inst->byte_out.assign(bytes, 0);
    inst->in_ptr = inst->byte_in.data();
    inst->out_ptr = inst->byte_out.data();
  }

  const int project_width = (inst->project_width > 0) ? inst->project_width : width;
  const int project_height = (inst->project_height > 0) ? inst->project_height : height;
  const double sx = double(width) / double(project_width);
  const double sy = double(height) / double(project_height);

  // per-frame properties visible to the plug-in through getPropertySet()
  OfxPropSet& p = inst->props;
  p.set_double(kOfxPropTime, 0, time_frames);
  p.set_double(kOfxImageEffectPropFrameRate, 0, fps);
  p.set_double(kOfxImageEffectPropRenderScale, 0, sx);
  p.set_double(kOfxImageEffectPropRenderScale, 1, sy);
  p.set_double(kOfxImageEffectPropRegionOfInterest, 0, 0.0);
  p.set_double(kOfxImageEffectPropRegionOfInterest, 1, 0.0);
  p.set_double(kOfxImageEffectPropRegionOfInterest, 2, double(project_width));
  p.set_double(kOfxImageEffectPropRegionOfInterest, 3, double(project_height));
  p.set_double(kOfxImageEffectPropProjectSize, 0, double(project_width));
  p.set_double(kOfxImageEffectPropProjectSize, 1, double(project_height));
  p.set_double(kOfxImageEffectPropProjectExtent, 0, double(project_width));
  p.set_double(kOfxImageEffectPropProjectExtent, 1, double(project_height));

  // Restore the host OpenGL context after the plug-in render calls (see OfxGLContextGuard).
  OfxGLContextGuard gl_context_guard;

  OfxPlugin* plugin = inst->entry->plugin;

  OfxPropSet seq_args;
  seq_args.set_double(kOfxImageEffectPropFrameRange, 0, time_frames);
  seq_args.set_double(kOfxImageEffectPropFrameRange, 1, time_frames);
  seq_args.set_double(kOfxImageEffectPropFrameStep, 0, 1.0);
  seq_args.set_int(kOfxPropIsInteractive, 0, 0);
  seq_args.set_double(kOfxImageEffectPropRenderScale, 0, sx);
  seq_args.set_double(kOfxImageEffectPropRenderScale, 1, sy);
  seq_args.set_int(kOfxImageEffectPropSequentialRenderStatus, 0, 0);
  seq_args.set_int(kOfxImageEffectPropInteractiveRenderStatus, 0, 0);

  inst->in_render = true;
  plugin->mainEntry(kOfxImageEffectActionBeginSequenceRender, inst, ofx_ps_handle(&seq_args), nullptr);

  OfxPropSet render_args;
  render_args.set_double(kOfxPropTime, 0, time_frames);
  render_args.set_string(kOfxImageEffectPropFieldToRender, 0, kOfxImageFieldNone);
  render_args.set_int(kOfxImageEffectPropRenderWindow, 0, 0);
  render_args.set_int(kOfxImageEffectPropRenderWindow, 1, 0);
  render_args.set_int(kOfxImageEffectPropRenderWindow, 2, width);
  render_args.set_int(kOfxImageEffectPropRenderWindow, 3, height);
  render_args.set_double(kOfxImageEffectPropRenderScale, 0, sx);
  render_args.set_double(kOfxImageEffectPropRenderScale, 1, sy);
  render_args.set_int(kOfxImageEffectPropSequentialRenderStatus, 0, 0);
  render_args.set_int(kOfxImageEffectPropInteractiveRenderStatus, 0, 0);
  render_args.set_int(kOfxImageEffectPropRenderQualityDraft, 0, 0);

  OfxStatus status = plugin->mainEntry(kOfxImageEffectActionRender, inst, ofx_ps_handle(&render_args), nullptr);

  plugin->mainEntry(kOfxImageEffectActionEndSequenceRender, inst, ofx_ps_handle(&seq_args), nullptr);
  inst->in_render = false;

  // release any images the plug-in forgot to release, so no stale handles survive the frame
  for (size_t i = 0; i < inst->live_images.size(); i++) {
    delete inst->live_images[i];
  }
  inst->live_images.clear();
  inst->in_ptr = nullptr;
  inst->out_ptr = nullptr;

  if (status != kOfxStatOK && status != kOfxStatReplyDefault) {
    if (in_topdown != nullptr && has_input) std::memcpy(out_topdown, in_topdown, bytes);
    else std::memset(out_topdown, 0, bytes);
    return false;
  }

  if (use_float) {
    olive::parallel_for(row_count, [&](int y0, int y1) {
      for (int y = y0; y < y1; y++) {
        const float* src = &inst->float_out[size_t(row_count - 1 - y) * row_floats];
        unsigned char* dst = out_topdown + size_t(y) * row_floats;
        for (size_t k = 0; k < row_floats; k++) {
          const float v = src[k];
          if (v <= 0.0f) dst[k] = 0;
          else if (v >= 1.0f) dst[k] = 255;
          else dst[k] = (unsigned char)(v * 255.0f + 0.5f);
        }
      }
    });
  } else {
    olive::parallel_for(row_count, [&](int y0, int y1) {
      for (int y = y0; y < y1; y++) {
        std::memcpy(out_topdown + size_t(y) * row_bytes,
                    &inst->byte_out[size_t(row_count - 1 - y) * row_bytes], row_bytes);
      }
    });
  }
  return true;
}

static void ofx_gl_setup_texture(QOpenGLFunctions* f, GLuint tex, int width, int height, int depth) {
  GLint internal_format = GL_RGBA;
  GLenum type = GL_UNSIGNED_BYTE;
  if (depth == 1) {
    internal_format = GL_RGBA16;
    type = GL_UNSIGNED_SHORT;
  } else if (depth == 2) {
    internal_format = GL_RGBA16F;
    type = GL_FLOAT;
  } else if (depth == 3) {
    internal_format = GL_RGBA32F;
    type = GL_FLOAT;
  }
  f->glBindTexture(GL_TEXTURE_2D, tex);
  f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  f->glTexImage2D(GL_TEXTURE_2D, 0, internal_format, width, height, 0, GL_RGBA, type, nullptr);
  f->glBindTexture(GL_TEXTURE_2D, 0);
}

static void ofx_gl_prepare_plugin_target(QOpenGLFunctions* f, GLuint fbo, int width, int height) {
  f->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  f->glViewport(0, 0, width, height);
  f->glDisable(GL_BLEND);
  f->glDisable(GL_DEPTH_TEST);
  f->glDisable(GL_SCISSOR_TEST);
  f->glDisable(GL_STENCIL_TEST);
  f->glDisable(GL_CULL_FACE);
  f->glDisable(GL_TEXTURE_2D);
  f->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
  f->glUseProgram(0);
  f->glActiveTexture(GL_TEXTURE0);
  f->glBindTexture(GL_TEXTURE_2D, 0);
  // Plug-ins such as the OpenFX OpenGL example draw to the current viewport in pixel coordinates.
  glMatrixMode(GL_PROJECTION);
  glLoadIdentity();
  glOrtho(0.0, double(width), 0.0, double(height), -1.0, 1.0);
  glMatrixMode(GL_MODELVIEW);
  glLoadIdentity();
}

bool ofx_render_frame_gl(OfxInstance* inst, double time_frames, double fps, int width, int height,
                         unsigned int input_texture, unsigned int output_texture, bool has_input) {
  if (inst == nullptr || output_texture == 0 || width <= 0 || height <= 0) return false;
  if (!inst->created || inst->entry == nullptr || inst->entry->plugin == nullptr || inst->entry->plugin->mainEntry == nullptr) return false;
  if (!ofx_instance_supports_opengl(inst)) return false;
  const int gl_depth = ofx_instance_gl_depth(inst);
  if (gl_depth < 0) return false;

  QOpenGLContext* ctx = QOpenGLContext::currentContext();
  if (ctx == nullptr) return false;
  QOpenGLFunctions* f = ctx->functions();
  if (f == nullptr) return false;

  // Restore the host OpenGL context after the plug-in render calls (see OfxGLContextGuard).
  OfxGLContextGuard gl_context_guard;

  if (fps <= 0.0) fps = 30.0;
  inst->width = width;
  inst->height = height;
  inst->fps = fps;
  inst->time_frames = time_frames;
  inst->has_input = has_input;
  inst->in_ptr = nullptr;
  inst->out_ptr = nullptr;

  const int project_width = (inst->project_width > 0) ? inst->project_width : width;
  const int project_height = (inst->project_height > 0) ? inst->project_height : height;
  const double sx = double(width) / double(project_width);
  const double sy = double(height) / double(project_height);

  OfxPropSet& p = inst->props;
  p.set_double(kOfxPropTime, 0, time_frames);
  p.set_double(kOfxImageEffectPropFrameRate, 0, fps);
  p.set_double(kOfxImageEffectPropRenderScale, 0, sx);
  p.set_double(kOfxImageEffectPropRenderScale, 1, sy);
  p.set_double(kOfxImageEffectPropRegionOfInterest, 0, 0.0);
  p.set_double(kOfxImageEffectPropRegionOfInterest, 1, 0.0);
  p.set_double(kOfxImageEffectPropRegionOfInterest, 2, double(project_width));
  p.set_double(kOfxImageEffectPropRegionOfInterest, 3, double(project_height));
  p.set_double(kOfxImageEffectPropProjectSize, 0, double(project_width));
  p.set_double(kOfxImageEffectPropProjectSize, 1, double(project_height));
  p.set_double(kOfxImageEffectPropProjectExtent, 0, double(project_width));
  p.set_double(kOfxImageEffectPropProjectExtent, 1, double(project_height));

  // Save the OpenGL state that the compositor relies on. Plug-ins are allowed to change GL state.
  glPushAttrib(GL_ALL_ATTRIB_BITS);
  GLint prev_matrix_mode = GL_MODELVIEW;
  glGetIntegerv(GL_MATRIX_MODE, &prev_matrix_mode);
  GLfloat prev_projection[16];
  GLfloat prev_modelview[16];
  GLfloat prev_texture_matrix[16];
  glGetFloatv(GL_PROJECTION_MATRIX, prev_projection);
  glGetFloatv(GL_MODELVIEW_MATRIX, prev_modelview);
  glGetFloatv(GL_TEXTURE_MATRIX, prev_texture_matrix);

  GLint prev_draw_fbo = 0;
  GLint prev_read_fbo = 0;
  GLint prev_viewport[4] = { 0, 0, width, height };
  GLint prev_active_tex = GL_TEXTURE0;
  GLint prev_tex0 = 0;
  glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prev_draw_fbo);
  glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prev_read_fbo);
  glGetIntegerv(GL_VIEWPORT, prev_viewport);
  glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_active_tex);
  f->glActiveTexture(GL_TEXTURE0);
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex0);

  GLuint in_stage = 0;
  GLuint out_stage = 0;
  GLuint fbo = 0;
  bool attached = false;
  bool rendered_ok = false;
  OfxStatus status = kOfxStatFailed;
  OfxPlugin* plugin = inst->entry->plugin;
  inst->in_render = true;

  do {
    if (has_input && input_texture != 0) {
      f->glGenTextures(1, &in_stage);
      if (in_stage == 0) break;
      ofx_gl_setup_texture(f, in_stage, width, height, gl_depth);
    }

    f->glGenTextures(1, &out_stage);
    if (out_stage == 0) break;
    ofx_gl_setup_texture(f, out_stage, width, height, gl_depth);

    f->glGenFramebuffers(1, &fbo);
    if (fbo == 0) break;

    if (in_stage != 0) {
      if (!ofx_gl_flip_copy(f, GLuint(input_texture), fbo, in_stage, width, height)) break;
    }

    f->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out_stage, 0);
    if (f->glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) break;
    f->glViewport(0, 0, width, height);
    f->glDisable(GL_BLEND);
    f->glDisable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    inst->gl_input_texture = in_stage;
    inst->gl_output_texture = out_stage;
    inst->gl_output_fbo = fbo;
    p.set_int(kOfxImageEffectPropOpenGLTextureIndex, 0, int(out_stage));
    p.set_int(kOfxImageEffectPropOpenGLTextureTarget, 0, int(GL_TEXTURE_2D));

    ofx_gl_prepare_plugin_target(f, fbo, width, height);
    OfxStatus attach_st = plugin->mainEntry(kOfxActionOpenGLContextAttached, inst, nullptr, nullptr);
    if (attach_st != kOfxStatOK && attach_st != kOfxStatReplyDefault) {
      if (!inst->gl_failed_reported) {
        qWarning() << "OFX: OpenGL context attach failed for"
                   << QString::fromStdString(inst->entry->info.identifier) << int(attach_st);
        inst->gl_failed_reported = true;
      }
      break;
    }
    attached = true;

    OfxPropSet seq_args;
    seq_args.set_double(kOfxImageEffectPropFrameRange, 0, time_frames);
    seq_args.set_double(kOfxImageEffectPropFrameRange, 1, time_frames);
    seq_args.set_double(kOfxImageEffectPropFrameStep, 0, 1.0);
    seq_args.set_int(kOfxPropIsInteractive, 0, 0);
    seq_args.set_double(kOfxImageEffectPropRenderScale, 0, sx);
    seq_args.set_double(kOfxImageEffectPropRenderScale, 1, sy);
    seq_args.set_int(kOfxImageEffectPropSequentialRenderStatus, 0, 0);
    seq_args.set_int(kOfxImageEffectPropInteractiveRenderStatus, 0, 0);
    seq_args.set_int(kOfxImageEffectPropOpenGLEnabled, 0, 1);
    seq_args.set_int(kOfxImageEffectPropOpenGLTextureIndex, 0, int(out_stage));
    seq_args.set_int(kOfxImageEffectPropOpenGLTextureTarget, 0, int(GL_TEXTURE_2D));

    // Set up the default render target once at the start of the sequence. Do not reset GL state
    // between BeginSequenceRender, Render and EndSequenceRender so plug-in state carries over.
    ofx_gl_prepare_plugin_target(f, fbo, width, height);
    plugin->mainEntry(kOfxImageEffectActionBeginSequenceRender, inst, ofx_ps_handle(&seq_args), nullptr);

    OfxPropSet render_args;
    render_args.set_double(kOfxPropTime, 0, time_frames);
    render_args.set_string(kOfxImageEffectPropFieldToRender, 0, kOfxImageFieldNone);
    render_args.set_int(kOfxImageEffectPropRenderWindow, 0, 0);
    render_args.set_int(kOfxImageEffectPropRenderWindow, 1, 0);
    render_args.set_int(kOfxImageEffectPropRenderWindow, 2, width);
    render_args.set_int(kOfxImageEffectPropRenderWindow, 3, height);
    render_args.set_double(kOfxImageEffectPropRenderScale, 0, sx);
    render_args.set_double(kOfxImageEffectPropRenderScale, 1, sy);
    render_args.set_int(kOfxImageEffectPropSequentialRenderStatus, 0, 0);
    render_args.set_int(kOfxImageEffectPropInteractiveRenderStatus, 0, 0);
    render_args.set_int(kOfxImageEffectPropRenderQualityDraft, 0, 0);
    render_args.set_int(kOfxImageEffectPropOpenGLEnabled, 0, 1);
    render_args.set_int(kOfxImageEffectPropOpenGLTextureIndex, 0, int(out_stage));
    render_args.set_int(kOfxImageEffectPropOpenGLTextureTarget, 0, int(GL_TEXTURE_2D));

    status = plugin->mainEntry(kOfxImageEffectActionRender, inst, ofx_ps_handle(&render_args), nullptr);

    plugin->mainEntry(kOfxImageEffectActionEndSequenceRender, inst, ofx_ps_handle(&seq_args), nullptr);

    plugin->mainEntry(kOfxActionOpenGLContextDetached, inst, nullptr, nullptr);
    attached = false;

    if (status != kOfxStatOK && status != kOfxStatReplyDefault) {
      if (!inst->gl_failed_reported) {
        qWarning() << "OFX: OpenGL render failed for"
                   << QString::fromStdString(inst->entry->info.identifier) << int(status);
        inst->gl_failed_reported = true;
      }
      break;
    }

    rendered_ok = ofx_gl_flip_copy(f, out_stage, fbo, output_texture, width, height);
  } while (false);
  inst->in_render = false;

  if (attached) {
    plugin->mainEntry(kOfxActionOpenGLContextDetached, inst, nullptr, nullptr);
  }

  for (size_t i = 0; i < inst->live_textures.size(); i++) {
    delete inst->live_textures[i];
  }
  inst->live_textures.clear();
  inst->gl_input_texture = 0;
  inst->gl_output_texture = 0;
  inst->gl_output_fbo = 0;
  p.reset(kOfxImageEffectPropOpenGLTextureIndex);
  p.reset(kOfxImageEffectPropOpenGLTextureTarget);

  if (out_stage != 0) f->glDeleteTextures(1, &out_stage);
  if (in_stage != 0) f->glDeleteTextures(1, &in_stage);
  if (fbo != 0) f->glDeleteFramebuffers(1, &fbo);

  glMatrixMode(GL_PROJECTION);
  glLoadMatrixf(prev_projection);
  glMatrixMode(GL_MODELVIEW);
  glLoadMatrixf(prev_modelview);
  glMatrixMode(GL_TEXTURE);
  glLoadMatrixf(prev_texture_matrix);
  glMatrixMode(prev_matrix_mode);

  f->glActiveTexture(GL_TEXTURE0);
  f->glBindTexture(GL_TEXTURE_2D, GLuint(prev_tex0));
  f->glActiveTexture(GLenum(prev_active_tex));
  f->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(prev_draw_fbo));
  f->glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(prev_read_fbo));
  f->glViewport(prev_viewport[0], prev_viewport[1], prev_viewport[2], prev_viewport[3]);
  glPopAttrib();

  return rendered_ok;
}
