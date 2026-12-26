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

#ifndef OFXEFFECT_H
#define OFXEFFECT_H

#include <cstdint>

#include "effects/effect.h"
#include "ofxhost.h"

/**
 * @brief Olive Effect wrapper around an OFX image-effect plugin
 *
 * One OfxEffect maps to one OFX plugin instance. Its rows and fields are built from the plug-in's
 * parameter descriptors at construction; each frame the field values are pushed into the OFX
 * parameter set and the plug-in is driven through the OFX render action on CPU buffers. The
 * compositor reads the clip's composited texture back and uploads the result (see
 * rendering/renderfunctions.cpp and OFXFlag).
 */
class OfxEffect : public Effect {
public:
  OfxEffect(Clip* c, const EffectMeta* em);
  ~OfxEffect();

  virtual void refresh() override;

  bool IsValid() const;
  bool CanRenderWithoutInput() const;
  bool SupportsOpenGL() const;
  bool SupportsCPU() const;

  /**
   * @brief Create or refresh the OFX plug-in instance before render capability checks
   *
   * This lets the compositor read OpenGL and CPU support from the plug-in instance properties
   * instead of only from the plug-in descriptor.
   */
  bool PrepareInstance(int width, int height, int project_width, int project_height, double fps);

  /**
   * @brief Run one frame through the OFX plugin (called from the compositor)
   *
   * Both buffers are top-down RGBA8. Returns true if the plug-in rendered the frame into
   * output_topdown.
   */
  bool ProcessFrame(double timecode, int width, int height,
                    int project_width, int project_height, double fps,
                    const uint8_t* input_topdown, uint8_t* output_topdown, bool has_input);

  /**
   * @brief Run one frame through the OFX plugin using OpenGL textures
   *
   * Requires a current OpenGL context. input_texture is Olive's RGBA8 composite texture (0 when
   * there is no input). On success the result is in the texture returned by OutputTextureId().
   */
  bool ProcessFrameGL(double timecode, int width, int height,
                      int project_width, int project_height, double fps,
                      unsigned int input_texture, bool has_input);

  /**
   * @brief Upload the rendered RGBA8 frame into the OpenGL texture returned by OutputTextureId()
   */
  bool UploadOutput(int width, int height, const uint8_t* topdown);
  GLuint OutputTextureId() const;

  // called by the OFX host through the parameter callbacks
  void evaluate_param(int param_index, double time_frames, double* d, int* i, std::string* s);
  int param_key_count(int param_index);
  double param_key_time(int param_index, int key_index);

private:
  enum BindingKind {
    B_DOUBLE,
    B_INTEGER,
    B_BOOL,
    B_CHOICE,
    B_RGBA,
    B_RGB,
    B_DOUBLE2,
    B_DOUBLE3,
    B_INT2,
    B_INT3,
    B_STRING,
    B_STRCHOICE
  };

  struct Binding {
    int param_index;
    int kind;
    EffectField* fields[4];
    Binding() : param_index(-1), kind(B_DOUBLE) {
      for (int i = 0; i < 4; i++) fields[i] = nullptr;
    }
  };

  bool EnsureInstance(int width, int height, int project_width, int project_height, double fps);
  bool EnsureOutputTexture(int width, int height);
  void build_rows();
  EffectRow* make_row(const QString& label, const OfxParamInfo& p);
  void add_binding(int param_index, int kind, EffectField* f0, EffectField* f1 = nullptr,
                   EffectField* f2 = nullptr, EffectField* f3 = nullptr);
  void sync_params(double timecode);
  void eval_binding(const Binding& b, double timecode, double* d, int* i, std::string* s);
  const Binding* find_binding(int param_index) const;
  void destroy_instance();

  int plugin_index_;
  const OfxPluginInfo* info_;
  OfxInstance* instance_;
  int inst_width_;
  int inst_height_;
  int inst_project_width_;
  int inst_project_height_;
  double inst_fps_;
  QMutex mutex_;
  QVector<Binding> bindings_;
  QOpenGLTexture* out_tex_;
  int out_tex_width_;
  int out_tex_height_;
};

#endif // OFXEFFECT_H
