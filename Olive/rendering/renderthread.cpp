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

#include "renderthread.h"

#include <QApplication>
#include <QImage>
#include <QOpenGLFunctions>
#include <QDateTime>
#include <QDebug>
#ifdef OLIVE_OCIO
#include <OpenColorIO/OpenColorIO.h>
namespace OCIO = OCIO_NAMESPACE;
#endif

#include "rendering/renderfunctions.h"
#include "rendering/playbackcache.h"
#include "global/config.h"
#include "timeline/sequence.h"

RenderThread::RenderThread() :
  gizmos(nullptr),
  front_buffer_switcher(false),
  share_ctx(nullptr),
  ctx(nullptr),
  blend_mode_program(nullptr),
  premultiply_program(nullptr),
  seq(nullptr),
  divider(1),
  tex_width(-1),
  tex_height(-1),
  queued(false),
  texture_failed(false),
  running(true)
{
}

RenderThread::~RenderThread() {
  surface.destroy();
}

void RenderThread::run() {
  wait_lock_.lock();

  while (running) {
    if (!queued) {
      wait_cond_.wait(&wait_lock_);
    }
    if (!running) {
      break;
    }
    queued = false;

    if (share_ctx != nullptr) {
      if (ctx != nullptr && surface.isValid() && ctx->makeCurrent(&surface)) {
        // if the sequence size or the preview resolution has changed, we'll need to reinitialize the textures
        if (qMax(1, seq->width/divider) != tex_width || qMax(1, seq->height/divider) != tex_height) {
          delete_buffers();

          // cache the buffer size for future checks
          tex_width = qMax(1, seq->width/divider);
          tex_height = qMax(1, seq->height/divider);
        }

        // create any buffers that don't yet exist
        if (!front_buffer_1.IsCreated()) {
          front_buffer_1.Create(ctx, tex_width, tex_height);
        }
        if (!front_buffer_2.IsCreated()) {
          front_buffer_2.Create(ctx, tex_width, tex_height);
        }
        if (!back_buffer_1.IsCreated()) {
          back_buffer_1.Create(ctx, tex_width, tex_height);
        }
        if (!back_buffer_2.IsCreated()) {
          back_buffer_2.Create(ctx, tex_width, tex_height);
        }

        if (blend_mode_program == nullptr) {
          // create shader program to make blending modes work
          delete_shaders();

          blend_mode_program = new QOpenGLShaderProgram();
          blend_mode_program->addShaderFromSourceFile(QOpenGLShader::Vertex, ":/internalshaders/common.vert");
          blend_mode_program->addShaderFromSourceFile(QOpenGLShader::Fragment, ":/internalshaders/blending.frag");
          blend_mode_program->link();

          premultiply_program = new QOpenGLShaderProgram();
          premultiply_program->addShaderFromSourceFile(QOpenGLShader::Vertex, ":/internalshaders/common.vert");
          premultiply_program->addShaderFromSourceFile(QOpenGLShader::Fragment, ":/internalshaders/premultiply.frag");
          premultiply_program->link();
        }

        // draw frame
        paint();

        front_buffer_switcher = !front_buffer_switcher;

        emit ready();
      } else {
        // Never touch GL without a current context: the function table is null and the first GL call crashes.
        texture_failed = true;
      }
    }
  }

  delete_ctx();

  wait_lock_.unlock();
}

QMutex *RenderThread::get_texture_mutex()
{
  // return the mutex for the opposite texture being drawn to by the renderer
  return front_buffer_switcher ? &front_mutex2 : &front_mutex1;
}

const GLuint &RenderThread::get_texture()
{
  // return the opposite texture to the texture being drawn to by the renderer
  return front_buffer_switcher ? front_buffer_2.texture() : front_buffer_1.texture();
}

void RenderThread::set_up_ocio()
{
}

void RenderThread::paint() {
    // Keep the frame number fixed for this whole paint. The GUI can move the playhead
  // while we render, and a cached frame must belong to the frame it was rendered from.
  const long render_frame = seq->playhead;

  // set up compose_sequence() parameters
  ComposeSequenceParams params;
  params.viewer = nullptr;
  params.ctx = ctx;
  params.seq = seq;
  params.playhead = render_frame;
  params.video = true;
  params.texture_failed = false;
  params.wait_for_mutexes = true;
  params.playback_speed = playback_speed_;
  params.blend_mode_program = blend_mode_program;
  params.premultiply_program = premultiply_program;
  params.backend_buffer1 = back_buffer_1.buffer();
  params.backend_buffer2 = back_buffer_2.buffer();
  params.backend_attachment1 = back_buffer_1.texture();
  params.backend_attachment2 = back_buffer_2.texture();
  params.divider = divider;
  params.main_buffer = front_buffer_switcher ? front_buffer_1.buffer() : front_buffer_2.buffer();
  params.main_attachment = front_buffer_switcher ? front_buffer_1.texture() : front_buffer_2.texture();

  // get currently selected gizmos
  gizmos = seq->GetSelectedGizmo();
  params.gizmos = gizmos;

  QMutex& active_mutex = front_buffer_switcher ? front_mutex1 : front_mutex2;
  active_mutex.lock();

  // bind framebuffer for drawing
  ctx->functions()->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, params.main_buffer);

  glLoadIdentity();

  glClearColor(0.0, 0.0, 0.0, 0.0);
  glClear(GL_COLOR_BUFFER_BIT);

  glMatrixMode(GL_MODELVIEW);

  glEnable(GL_TEXTURE_2D);
  glEnable(GL_BLEND);

  // playback cache: preview renders are always cached and reused when possible
  const bool use_cache = save_fn.isEmpty() && pixel_buffer == nullptr;
  QByteArray cached_frame;
  const bool cache_hit = use_cache
      && PlaybackCache::instance().Get(seq, render_frame, tex_width, tex_height, divider, &cached_frame);

  if (cache_hit) {
    // Upload the cached pixels straight into the display texture. Unbind the framebuffer first:
    // the texture is attached to it, and we only need to fill the texture here.
    ctx->functions()->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    ctx->functions()->glBindTexture(GL_TEXTURE_2D, params.main_attachment);
    ctx->functions()->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, tex_width, tex_height,
                                      GL_RGBA, GL_UNSIGNED_BYTE, cached_frame.constData());
    ctx->functions()->glBindTexture(GL_TEXTURE_2D, 0);
    // The viewer draws this texture from a different context. Wait until the upload is done,
    // otherwise the viewer can show a partly updated frame or flicker.
    ctx->functions()->glFinish();
    texture_failed = false;
  } else {
    olive::rendering::compose_sequence(params);

    // flush changes
    ctx->functions()->glFinish();

    texture_failed = params.texture_failed;

    if (use_cache && !texture_failed) {
      // store the finished frame for later playback
      const qint64 frame_bytes = qint64(tex_width) * qint64(tex_height) * 4;
      if (frame_bytes > 0) {
        QByteArray frame_data(int(frame_bytes), Qt::Uninitialized);
        ctx->functions()->glBindFramebuffer(GL_READ_FRAMEBUFFER, params.main_buffer);
        ctx->functions()->glReadPixels(0, 0, tex_width, tex_height, GL_RGBA, GL_UNSIGNED_BYTE, frame_data.data());
        ctx->functions()->glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        PlaybackCache::instance().Put(seq, render_frame, tex_width, tex_height, divider, frame_data);
      }
    }
  }

  active_mutex.unlock();

  if (!save_fn.isEmpty()) {
    if (texture_failed) {
      // texture failed, try again
      queued = true;
    } else {
      ctx->functions()->glBindFramebuffer(GL_READ_FRAMEBUFFER, params.main_buffer);
      QImage img(tex_width, tex_height, QImage::Format_RGBA8888);
      glReadPixels(0, 0, tex_width, tex_height, GL_RGBA, GL_UNSIGNED_BYTE, img.bits());
      img.save(save_fn);
      ctx->functions()->glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
      save_fn = "";
    }
  }

  if (pixel_buffer != nullptr) {

    // set main framebuffer to the current read buffer
    ctx->functions()->glBindFramebuffer(GL_READ_FRAMEBUFFER, params.main_buffer);

    // store pixels in buffer
    glReadPixels(0,
                 0,
                 pixel_buffer_linesize == 0 ? tex_width : pixel_buffer_linesize,
                 tex_height,
                 GL_RGBA,
                 GL_UNSIGNED_BYTE,
                 pixel_buffer);

    // release current read buffer
    ctx->functions()->glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);

    pixel_buffer = nullptr;
  }

  glDisable(GL_BLEND);
  glDisable(GL_TEXTURE_2D);

  // release
  ctx->functions()->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
}

void RenderThread::start_render(QOpenGLContext *share,
                                Sequence* s,
                                int playback_speed,
                                const QString& save,
                                GLvoid* pixels,
                                int pixel_linesize,
                                int idivider,
                                bool wait) {
  seq = s;

  divider = qMax(1, idivider);

  playback_speed_ = playback_speed;

  // stall any dependent actions
  texture_failed = true;

  if (share != nullptr && (ctx == nullptr || ctx->shareContext() != share_ctx)) {
    share_ctx = share;
    delete_ctx();

    // The viewer context has multisampling removed by QOpenGLWidget (it renders to an FBO),
    // so the offscreen surface must use that same format. A mismatched surface makes
    // makeCurrent() fail on X11 and leaves QOpenGLContext::functions() uninitialized.
    surface.destroy();
    surface.setFormat(share_ctx->format());
    surface.create();

    ctx = new QOpenGLContext();
    ctx->setFormat(share_ctx->format());
    ctx->setShareContext(share_ctx);
    if (ctx->create()) {
      ctx->moveToThread(this);
    } else {
      qWarning() << "RenderThread: Could not create an OpenGL context";
      delete ctx;
      ctx = nullptr;
      share_ctx = nullptr;
    }
  }

  save_fn = save;
  pixel_buffer = pixels;
  pixel_buffer_linesize = pixel_linesize;

  queued = true;

  if (wait) {
    wait_lock_.lock();
  }

  wait_cond_.wakeAll();

  if (wait) {
    wait_lock_.unlock();
  }
}

bool RenderThread::did_texture_fail() {
  return texture_failed;
}

void RenderThread::cancel() {
  running = false;
  wait_cond_.wakeAll();
  wait();
}

void RenderThread::wait_until_paused()
{

  // Wait for thread to finish whatever it's doing before proceeding.
  //
  // FIXME: This is slow. Perhaps there's a better way...

  if (wait_lock_.tryLock()) {
    wait_lock_.unlock();
    return;
  } else {
    wait_lock_.lock();
    wait_lock_.unlock();
  }
}

void RenderThread::delete_buffers() {
  front_buffer_1.Destroy();
  front_buffer_2.Destroy();
  back_buffer_1.Destroy();
  back_buffer_2.Destroy();
}

void RenderThread::delete_shaders() {
  delete blend_mode_program;
  blend_mode_program = nullptr;

  delete premultiply_program;
  premultiply_program = nullptr;
}

void RenderThread::delete_ctx() {
  if (ctx != nullptr) {
    delete_shaders();
    delete_buffers();
  }

  delete ctx;
  ctx = nullptr;
}
