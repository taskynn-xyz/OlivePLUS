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

#include "prerenderthread.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>

#include "effects/effect.h"
#include "rendering/framebufferobject.h"
#include "rendering/playbackcache.h"
#include "rendering/renderfunctions.h"
#include "timeline/sequence.h"

namespace {
const int kMinRetryDelayMs = 40;
}

PrerenderThread::PrerenderThread(const Params& params,
                                 Sequence* render_seq,
                                 const void* cache_seq,
                                 QOpenGLContext* share_context,
                                 QObject* parent) :
  QThread(parent),
  params_(params),
  render_seq_(render_seq),
  cache_seq_(cache_seq),
  share_ctx_(share_context),
  ctx_(nullptr),
  context_ok_(false),
  stop_(false),
  paused_(false)
{
  // QOffscreenSurface and the shared QOpenGLContext are created on the GUI thread,
  // then the context is moved to this worker thread (same setup as RenderThread).
  if (share_ctx_ != nullptr) {
    surface_.setFormat(share_ctx_->format());
  }
  surface_.create();

  if (share_ctx_ != nullptr) {
    ctx_ = new QOpenGLContext();
    ctx_->setFormat(share_ctx_->format());
    ctx_->setShareContext(share_ctx_);
    context_ok_ = ctx_->create();
    ctx_->moveToThread(this);
  }
}

PrerenderThread::~PrerenderThread() {
  stop();
  wait();
}

void PrerenderThread::stop() {
  QMutexLocker locker(&mutex_);
  stop_ = true;
  paused_ = false;
  pause_cond_.wakeAll();
}

void PrerenderThread::setPaused(bool paused) {
  QMutexLocker locker(&mutex_);
  paused_ = paused;
  pause_cond_.wakeAll();
}

bool PrerenderThread::isPaused() const {
  QMutexLocker locker(&mutex_);
  return paused_;
}

bool PrerenderThread::stop_requested() const {
  QMutexLocker locker(&mutex_);
  return stop_;
}

quint64 PrerenderThread::current_generation() const {
  return PlaybackCache::instance().Generation();
}

void PrerenderThread::wait_if_paused() {
  QMutexLocker locker(&mutex_);
  while (paused_ && !stop_) {
    pause_cond_.wait(&mutex_);
  }
}

void PrerenderThread::run() {
  bool stopped = false;
  bool cache_full = false;
  QString error;
  int rendered = 0;
  int skipped = 0;
  int failed = 0;

  long start_frame = qMin(params_.start_frame, params_.end_frame);
  long end_frame = qMax(params_.start_frame, params_.end_frame);
  int step = qMax(1, params_.frame_step);
  int total = qMax(0, int((end_frame - start_frame) / step) + 1);

  if (params_.cache_generation != current_generation()) {
    stopped = true;
    error = tr("Stopped because the project changed.");
  } else if (render_seq_ == nullptr || share_ctx_ == nullptr || ctx_ == nullptr) {
    error = tr("No sequence or preview OpenGL context is available.");
  } else if (!context_ok_) {
    error = tr("Could not create an OpenGL context for prerendering.");
  } else if (!surface_.isValid()) {
    error = tr("Could not create an offscreen render surface.");
  } else if (!ctx_->makeCurrent(&surface_)) {
    error = tr("Could not activate the prerender OpenGL context.");
  } else {
      {
        QOpenGLShaderProgram blend_program;
        QOpenGLShaderProgram premultiply_program;

        bool shaders_ok =
            blend_program.addShaderFromSourceFile(QOpenGLShader::Vertex, ":/internalshaders/common.vert")
            && blend_program.addShaderFromSourceFile(QOpenGLShader::Fragment, ":/internalshaders/blending.frag")
            && blend_program.link()
            && premultiply_program.addShaderFromSourceFile(QOpenGLShader::Vertex, ":/internalshaders/common.vert")
            && premultiply_program.addShaderFromSourceFile(QOpenGLShader::Fragment, ":/internalshaders/premultiply.frag")
            && premultiply_program.link();

        if (!shaders_ok) {
          error = tr("Could not load the prerender shaders.");
        } else {
          const int divider = qMax(1, params_.divider);
          const int tex_width = qMax(1, render_seq_->width / divider);
          const int tex_height = qMax(1, render_seq_->height / divider);

          FramebufferObject front_buffer;
          FramebufferObject back_buffer_1;
          FramebufferObject back_buffer_2;
          front_buffer.Create(ctx_, tex_width, tex_height);
          back_buffer_1.Create(ctx_, tex_width, tex_height);
          back_buffer_2.Create(ctx_, tex_width, tex_height);

          QOpenGLFunctions* f = ctx_->functions();
          QElapsedTimer progress_timer;
          progress_timer.start();

          for (int index=0; index<total; index++) {
            wait_if_paused();

            if (stop_requested()) {
              stopped = true;
              break;
            }
            if (current_generation() != params_.cache_generation) {
              stopped = true;
              error = tr("Stopped because the project changed.");
              break;
            }

            long frame = params_.reverse
                ? end_frame - long(index) * step
                : start_frame + long(index) * step;

            if (params_.skip_cached && !params_.overwrite_cached
                && PlaybackCache::instance().Contains(cache_seq_, frame, tex_width, tex_height, divider)) {
              skipped++;
              if (index == total - 1 || progress_timer.elapsed() >= 50) {
                emit ProgressChanged(frame, index + 1, total, rendered, skipped, failed);
                progress_timer.restart();
              }
              continue;
            }

            bool frame_ok = false;
            int attempts = qMax(0, params_.retries) + 1;

            for (int attempt=0; attempt<attempts; attempt++) {
              if (stop_requested()) {
                stopped = true;
                break;
              }
              if (current_generation() != params_.cache_generation) {
                stopped = true;
                error = tr("Stopped because the project changed.");
                break;
              }

              render_seq_->playhead = frame;

              ComposeSequenceParams params;
              params.viewer = nullptr;
              params.ctx = ctx_;
              params.seq = render_seq_;
              params.playhead = frame;
              params.video = true;
              params.texture_failed = false;
              params.wait_for_mutexes = true;
              params.playback_speed = 1;
              params.gizmos = nullptr;
              params.divider = divider;
              params.blend_mode_program = &blend_program;
              params.premultiply_program = &premultiply_program;
              params.backend_buffer1 = back_buffer_1.buffer();
              params.backend_buffer2 = back_buffer_2.buffer();
              params.backend_attachment1 = back_buffer_1.texture();
              params.backend_attachment2 = back_buffer_2.texture();
              params.main_buffer = front_buffer.buffer();
              params.main_attachment = front_buffer.texture();

              f->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, params.main_buffer);
              glLoadIdentity();
              glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
              glClear(GL_COLOR_BUFFER_BIT);
              glMatrixMode(GL_MODELVIEW);
              glEnable(GL_TEXTURE_2D);
              glEnable(GL_BLEND);

              olive::rendering::compose_sequence(params);
              f->glFinish();

              if (!params.texture_failed) {
                frame_ok = true;
                break;
              }

              if (attempt + 1 < attempts) {
                QThread::msleep(kMinRetryDelayMs);
              }
            }

            glDisable(GL_BLEND);
            glDisable(GL_TEXTURE_2D);
            f->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);

            if (stopped) {
              break;
            }

            if (frame_ok) {
              const qint64 frame_bytes = qint64(tex_width) * qint64(tex_height) * 4;
              QByteArray pixels(int(frame_bytes), Qt::Uninitialized);
              f->glBindFramebuffer(GL_READ_FRAMEBUFFER, front_buffer.buffer());
              f->glReadPixels(0, 0, tex_width, tex_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
              f->glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);

              if (PlaybackCache::instance().Put(cache_seq_, frame, tex_width, tex_height,
                                                divider, pixels, params_.overwrite_cached)) {
                rendered++;
              } else {
                cache_full = true;
                error = tr("Stopped because the playback cache is full or could not be written.");
              }
            } else {
              failed++;
            }

            if (index == total - 1 || progress_timer.elapsed() >= 50 || cache_full) {
              emit ProgressChanged(frame, index + 1, total, rendered, skipped, failed);
              progress_timer.restart();
            }

            if (cache_full) {
              stopped = true;
              break;
            }
          }

          ::close_active_clips(render_seq_);
        }
      }

      ctx_->doneCurrent();
  }

  if (ctx_ != nullptr) {
    delete ctx_;
    ctx_ = nullptr;
  }

  emit Finished(stopped, rendered, skipped, failed, cache_full, error);
}
