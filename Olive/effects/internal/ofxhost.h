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

#ifndef OFXHOST_H
#define OFXHOST_H

/**
 * Minimal OFX image-effect host used by OlivePLUS.
 *
 * Scans the machine for OFX plug-in bundles, loads them, describes the effects they contain and
 * exposes an instance-based render call that Olive's OfxEffect can drive on the CPU. The host
 * implements the property, parameter, image-effect, memory, message and timeline suites.
 *
 * The OFX API headers live in Olive/include/openfx and are BSD-3-Clause licensed (see
 * Olive/include/openfx/LICENSE.md).
 */

#include <map>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "include/openfx/ofxCore.h"
#include "include/openfx/ofxProperty.h"
#include "include/openfx/ofxParam.h"
#include "include/openfx/ofxImageEffect.h"
#include "include/openfx/ofxMemory.h"
#include "include/openfx/ofxMultiThread.h"
#include "include/openfx/ofxMessage.h"
#include "include/openfx/ofxTimeLine.h"

/**
 * @brief A generic OFX property set (a name -> values map)
 *
 * A single instance of this class backs each OFX property set handle given to a plug-in. Values of
 * different types are stored separately; setting an index past the current dimension grows the
 * property, as the OFX API requires for variable-dimension properties.
 */
class OfxPropSet {
public:
  struct Value {
    std::vector<int> ints;
    std::vector<double> doubles;
    std::deque<std::string> strings;
    std::vector<void*> pointers;
  };

  std::map<std::string, Value> values;

  // back-pointer to the owning handle object (used to find the C++ object behind an image handle)
  void* owner;

  OfxPropSet() : owner(nullptr) {}

  void set_int(const std::string& name, int index, int v);
  void set_double(const std::string& name, int index, double v);
  void set_string(const std::string& name, int index, const std::string& v);
  void set_pointer(const std::string& name, int index, void* v);

  bool get_int(const std::string& name, int index, int* v) const;
  bool get_double(const std::string& name, int index, double* v) const;
  bool get_string(const std::string& name, int index, std::string* v) const;
  bool get_pointer(const std::string& name, int index, void** v) const;

  int count(const std::string& name) const;
  void reset(const std::string& name);
};

struct OfxParamInfo {
  std::string name;
  std::string type;
  std::string label;
  std::string hint;

  bool secret;
  bool enabled;

  // scalar and multi-dimensional defaults
  double defaults[4];
  int idefaults[4];
  int default_count;
  std::string s_default;

  bool has_min;
  bool has_max;
  double min_val;
  double max_val;

  std::vector<std::string> choices;

  // hierarchy: parent group name, group open flag, page members and the resolved UI section
  std::string parent;
  bool group_open;
  std::vector<std::string> page_children;
  std::string section;
  bool section_open;

  OfxParamInfo() :
    secret(false),
    enabled(true),
    default_count(1),
    has_min(false),
    has_max(false),
    min_val(0),
    max_val(0),
    group_open(true),
    section_open(true)
  {
    for (int i = 0; i < 4; i++) {
      defaults[i] = 0.0;
      idefaults[i] = 0;
    }
  }
};

struct OfxPluginInfo {
  std::string identifier;
  std::string label;
  std::string grouping;
  std::string bundle_path;
  std::string context;
  int version_major;
  int version_minor;

  bool supports_float;
  bool supports_byte;
  bool supports_opengl;
  bool needs_opengl;
  bool supports_cpu;
  int gl_depth; // selected OpenGL staging depth: 0=byte, 1=short, 2=half, 3=float, -1=unsupported
  bool single_instance;
  bool is_generator;

  std::vector<OfxParamInfo> params;
  std::vector<std::string> clip_names;

  OfxPluginInfo() :
    version_major(0),
    version_minor(0),
    supports_float(true),
    supports_byte(false),
    supports_opengl(false),
    needs_opengl(false),
    supports_cpu(true),
    gl_depth(0),
    single_instance(false),
    is_generator(false)
  {}
};

// forward declaration: runtime instance, defined in ofxhost.cpp
struct OfxInstance;

/**
 * @brief Scan the standard OFX plug-in locations and load every plug-in bundle found.
 *
 * Safe to call once during effect initialisation. Every loaded plug-in is described in the
 * preferred context (Filter, then General, then Generator) and added to the plug-in registry.
 */
void ofx_scan_plugins();

/**
 * @brief Give OFX plug-ins the native handle of the main application window
 *
 * Plug-ins use kOfxPropHostOSHandle to parent their own editor and preset windows. On Windows
 * this is the HWND of Olive's main window.
 */
void ofx_set_host_os_handle(void* handle);

int ofx_plugin_count();
const OfxPluginInfo* ofx_plugin_info(int index);

/**
 * @brief Create and initialise an OFX effect instance for the given plug-in.
 *
 * Returns nullptr if the plug-in cannot be instantiated. The returned instance is owned by the
 * caller and must be freed with ofx_instance_destroy().
 */
OfxInstance* ofx_instance_create(int plugin_index, double fps, int width, int height,
                                 int project_width, int project_height);
void ofx_instance_destroy(OfxInstance* instance);

// Per-instance render capabilities, read from the plug-in instance properties so changes made
// after instance creation are respected.
bool ofx_instance_supports_opengl(const OfxInstance* instance);
bool ofx_instance_supports_cpu(const OfxInstance* instance);
int ofx_instance_gl_depth(const OfxInstance* instance);

// parameter setters used to push Olive field values into a plug-in instance before render
void ofx_instance_set_double(OfxInstance* instance, int param_index, double v);
void ofx_instance_set_int(OfxInstance* instance, int param_index, int v);
void ofx_instance_set_rgba(OfxInstance* instance, int param_index, double r, double g, double b, double a);
void ofx_instance_set_rgb(OfxInstance* instance, int param_index, double r, double g, double b);
void ofx_instance_set_double2(OfxInstance* instance, int param_index, double x, double y);
void ofx_instance_set_double3(OfxInstance* instance, int param_index, double x, double y, double z);
void ofx_instance_set_int2(OfxInstance* instance, int param_index, int x, int y);
void ofx_instance_set_int3(OfxInstance* instance, int param_index, int x, int y, int z);
void ofx_instance_set_string(OfxInstance* instance, int param_index, const std::string& s);

/**
 * Callbacks that let the host query parameter values, keyframe counts and keyframe times from the
 * host application's own animation data. Called by the plug-in through the parameter suite.
 */
typedef void (*OfxParamEvalFunc)(void* user, int param_index, double time_frames, double* d, int* i, std::string* s);
typedef int (*OfxParamKeyCountFunc)(void* user, int param_index);
typedef double (*OfxParamKeyTimeFunc)(void* user, int param_index, int key_index);

void ofx_instance_set_param_callbacks(OfxInstance* instance, OfxParamEvalFunc eval_func,
                                      OfxParamKeyCountFunc key_count_func, OfxParamKeyTimeFunc key_time_func,
                                      void* user);
void ofx_instance_set_param_animating(OfxInstance* instance, int param_index, bool animating);

/**
 * Called when a plug-in changes one of its own parameters through the parameter suite
 * (paramSetValue or paramSetValueAtTime). Values are copies, so the callback may safely be queued
 * to the UI thread. Calls made during a render action are ignored.
 */
typedef void (*OfxParamChangedFunc)(void* user, int param_index, double time_frames,
                                    const double* d, const int* i, const char* s);
void ofx_instance_set_param_changed_callback(OfxInstance* instance,
                                             OfxParamChangedFunc callback, void* user);

/**
 * Supply an input image for a time other than the frame currently being rendered.
 *
 * Temporal plug-ins fetch source frames with clipGetImage at shifted times. The callback
 * provides RGBA8 pixels in top-down row order; the host converts them to the plug-in pixel
 * depth and OFX bottom-up layout. It returns false when no image exists at that time.
 */
typedef bool (*OfxFrameRequestFunc)(void* user, double time_frames, int width, int height,
                                    std::vector<unsigned char>& rgba_topdown);
void ofx_instance_set_frame_request_callback(OfxInstance* instance,
                                             OfxFrameRequestFunc callback, void* user);

/**
 * @brief Tell the plug-in which time and frame rate the editor is currently showing
 */
void ofx_instance_set_time(OfxInstance* instance, double time_frames, double fps);

/**
 * @brief Open/close the plug-in's private editor interface (BeginInstanceEdit/EndInstanceEdit)
 */
bool ofx_instance_begin_edit(OfxInstance* instance);
void ofx_instance_end_edit(OfxInstance* instance);
bool ofx_instance_is_editing(const OfxInstance* instance);

/**
 * @brief Trigger a PushButton parameter (InstanceChanged with UserEdited)
 *
 * Used for plug-in buttons such as Load Preset, Save Preset and Edit Effect.
 */
bool ofx_instance_press_button(OfxInstance* instance, int param_index,
                               double time_frames, double fps);

/**
 * @brief Render one frame through the OFX instance.
 *
 * Input and output are top-down RGBA8 buffers (row 0 is the top row of the picture, pixels are
 * straight/premultiplied RGBA as Olive stores them; the buffers are converted to OFX's bottom-up
 * layout and to the plug-in's preferred pixel depth inside this call). If has_input is false the
 * input clip is presented as transparent black. Returns true when the plug-in rendered the frame.
 */
bool ofx_render_frame(OfxInstance* instance, double time_frames, double fps, int width, int height,
                      const unsigned char* in_rgba_topdown, unsigned char* out_rgba_topdown,
                      bool has_input);

/**
 * @brief Render one frame through the OFX instance using OpenGL textures.
 *
 * Requires a current OpenGL context. Both textures are GL_TEXTURE_2D RGBA8 textures in Olive's
 * orientation. The host performs the vertical flips needed to give the plug-in standard
 * bottom-up OpenGL textures and converts the result back into output_texture. No pixels are
 * read back to CPU memory. Returns true when the plug-in rendered the frame.
 */
bool ofx_render_frame_gl(OfxInstance* instance, double time_frames, double fps, int width, int height,
                         unsigned int input_texture, unsigned int output_texture, bool has_input);

#endif // OFXHOST_H
