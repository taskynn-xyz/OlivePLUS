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

#ifndef PARALLEL_H
#define PARALLEL_H

#include <functional>

namespace olive {

/**
 * @brief Number of CPU worker threads that Olive may use
 *
 * Returns the preview thread count from the configuration, or the number of logical CPU cores when
 * it is set to Automatic (0).
 */
int cpu_thread_count();

/**
 * @brief Run a range function over disjoint index ranges and wait for completion
 *
 * Calls fn(begin, end) with consecutive ranges covering [0, count). Tasks run on a shared CPU
 * thread pool. Small jobs or a thread count of one run directly on the calling thread.
 */
void parallel_for(int count, const std::function<void(int, int)>& fn);

/**
 * @brief Run fn(index) for every index in parallel and wait for completion
 *
 * Each index is a separate task, used by the OFX multi-thread suite where every worker thread has
 * its own thread index. If only one thread is allowed the calls run sequentially.
 */
void parallel_for_each(int count, const std::function<void(int)>& fn);

}

#endif // PARALLEL_H
