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

#include "parallel.h"

#include <QSemaphore>
#include <QThread>
#include <QThreadPool>
#include <QRunnable>

#include "global/config.h"

namespace {

class ParallelTask : public QRunnable {
public:
  ParallelTask(const std::function<void()>& fn, QSemaphore* sem) :
    fn_(fn),
    sem_(sem)
  {}

  void run() override {
    fn_();
    sem_->release(1);
  }

private:
  std::function<void()> fn_;
  QSemaphore* sem_;
};

QThreadPool* cpu_pool(int threads) {
  static QThreadPool* pool = new QThreadPool();
  if (pool->maxThreadCount() != threads) {
    pool->setMaxThreadCount(threads);
  }
  return pool;
}

}

int olive::cpu_thread_count() {
  const int ideal = qMax(1, QThread::idealThreadCount());
  const int requested = olive::CurrentConfig.render_threads;
  return (requested > 0) ? requested : ideal;
}

void olive::parallel_for(int count, const std::function<void(int, int)>& fn) {
  if (count <= 0) return;

  const int threads = qMin(olive::cpu_thread_count(), count);
  if (threads <= 1) {
    fn(0, count);
    return;
  }

  QThreadPool* pool = cpu_pool(olive::cpu_thread_count());
  QSemaphore sem;
  const int chunk = (count + threads - 1) / threads;
  int tasks = 0;

  for (int start = 0; start < count; start += chunk) {
    const int end = qMin(count, start + chunk);
    std::function<void()> run = [&fn, start, end]() {
      fn(start, end);
    };
    pool->start(new ParallelTask(run, &sem));
    tasks++;
  }

  sem.acquire(tasks);
}

void olive::parallel_for_each(int count, const std::function<void(int)>& fn) {
  if (count <= 0) return;

  const int threads = qMin(olive::cpu_thread_count(), count);
  if (threads <= 1) {
    for (int i = 0; i < count; i++) fn(i);
    return;
  }

  QThreadPool* pool = cpu_pool(olive::cpu_thread_count());
  QSemaphore sem;

  for (int i = 0; i < count; i++) {
    std::function<void()> run = [&fn, i]() {
      fn(i);
    };
    pool->start(new ParallelTask(run, &sem));
  }

  sem.acquire(count);
}
