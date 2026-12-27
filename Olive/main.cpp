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

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QSurfaceFormat>
#include <QtGlobal>

#include "global/debug.h"
#include "global/config.h"
#include "global/global.h"
#include "global/gpu.h"
#include "panels/timeline.h"
#include "ui/mediaiconservice.h"
#include "ui/mainwindow.h"

extern "C" {
#include <libavformat/avformat.h>
#include <libavfilter/avfilter.h>
}

int main(int argc, char *argv[]) {
  olive::Global = std::unique_ptr<OliveGlobal>(new OliveGlobal);

  bool launch_fullscreen = false;
  QString load_proj;

  bool use_internal_logger = true;

  if (argc > 1) {
    for (int i=1;i<argc;i++) {
      if (argv[i][0] == '-') {
        if (!strcmp(argv[i], "--version") || !strcmp(argv[i], "-v")) {
#ifndef GITHASH
          qWarning() << "No Git commit information found";
#endif
          printf("%s\n", olive::AppName.toUtf8().constData());
          return 0;
        } else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
          printf("Usage: %s [options] [filename]\n\n"
                 "[filename] is the file to open on startup.\n\n"
                 "Options:\n"
                 "\t-v, --version\t\tShow version information\n"
                 "\t-h, --help\t\tShow this help\n"
                 "\t-f, --fullscreen\tStart in full screen mode\n"
                 "\t--disable-shaders\tDisable OpenGL shaders (for debugging)\n"
                 "\t--no-debug\t\tDisable internal debug log and output directly to console\n"
                 "\t--disable-blend-modes\tDisable shader-based blending for older GPUs\n"
                 "\t--translation <file>\tSet an external language file to use\n"
                 "\n"
                 "Environment Variables:\n"
                 "\tOLIVE_EFFECTS_PATH\tSpecify a path to search for GLSL shader effects\n"
                 "\tFREI0R_PATH\t\tSpecify a path to search for Frei0r effects\n"
                 "\tOFX_PLUGIN_PATH\t\tSpecify a path to search for OFX plugin bundles\n"
                 "\tOLIVE_LANG_PATH\t\tSpecify a path to search for translation files\n"
                 "\n", argv[0]);
          return 0;
        } else if (!strcmp(argv[i], "--fullscreen") || !strcmp(argv[i], "-f")) {
          launch_fullscreen = true;
        } else if (!strcmp(argv[i], "--disable-shaders")) {
          olive::CurrentRuntimeConfig.shaders_are_enabled = false;
        } else if (!strcmp(argv[i], "--no-debug")) {
          use_internal_logger = false;
        } else if (!strcmp(argv[i], "--disable-blend-modes")) {
          olive::CurrentRuntimeConfig.disable_blending = true;
        } else if (!strcmp(argv[i], "--translation")) {
          if (i + 1 < argc && argv[i + 1][0] != '-') {
            // load translation file
            olive::CurrentRuntimeConfig.external_translation_file = argv[i + 1];

            i++;
          } else {
            printf("[ERROR] No translation file specified\n");
            return 1;
          }
        } else {
          printf("[ERROR] Unknown argument '%s'\n", argv[1]);
          return 1;
        }
      } else if (load_proj.isEmpty()) {
        load_proj = argv[i];
      }
    }
  }

  if (use_internal_logger) {
    qInstallMessageHandler(debug_message_handler);
  }

  // Initialize ffmpeg subsystem
  // (these have been deprecated in FFmpeg 4, but are still necessary for FFmpeg 3)
#if LIBAVFORMAT_VERSION_INT < AV_VERSION_INT(58, 9, 100)
  av_register_all();
#endif

#if LIBAVFILTER_VERSION_INT < AV_VERSION_INT(7, 14, 100)
  avfilter_register_all();
#endif

  QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);

  // The configuration directory is derived from these names, and the configuration has to be read before the
  // default OpenGL format is decided below, so set them before QApplication exists.
  QCoreApplication::setOrganizationName("olivevideoeditor.org");
  QCoreApplication::setOrganizationDomain("olivevideoeditor.org");
  // the application name doubles as the settings/cache directory name, so it is deliberately left as
  // "Olive" to keep existing settings, layouts and the portable package working
  QCoreApplication::setApplicationName("Olive");

  // Read the configuration now: the GPU acceleration level decides the multisample count and the vsync behaviour
  // of every OpenGL surface, and the default format has to be in place before QApplication is constructed.
  // MainWindow loads the rest of the configuration (this file included) once it exists.
  const QString exe_path = QFileInfo(QString::fromLocal8Bit(argv[0])).absoluteFilePath();
  {
    QDir exe_dir(QFileInfo(exe_path).absolutePath());
    QString config_path = QFileInfo::exists(exe_dir.filePath("portable"))
        ? exe_dir.absolutePath()
        : QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (!config_path.isEmpty()) {
      olive::CurrentConfig.load(QDir(config_path).filePath("config.xml"));
    }
  }

  // Ask the driver for the GPU the user chose before any OpenGL context exists. On machines with a single adapter
  // this is a no-op.
  olive::gpu::ApplyPreference(olive::CurrentConfig.gpu_device, exe_path);

  // Scale the whole interface (controls, icons, panels and point-sized fonts) with Qt's high-DPI
  // scaling. Setting QT_SCALE_FACTOR before QApplication exists applies the configured UI scale
  // to every painted and laid-out device-independent pixel, including fixed-size CSS rules.
  QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
  QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
  QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
      Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
#endif
  double existing_scale = 1.0;
  {
    bool ok = false;
    const double env_scale = qgetenv("QT_SCALE_FACTOR").toDouble(&ok);
    if (ok && env_scale > 0.0) {
      existing_scale = env_scale;
    }
  }
  const double ui_scale = qBound(75, olive::CurrentConfig.ui_scale_percent, 150) / 100.0;
  if (!qFuzzyCompare(existing_scale, 1.0) || !qFuzzyCompare(ui_scale, 1.0)) {
    qputenv("QT_SCALE_FACTOR", QByteArray::number(existing_scale * ui_scale, 'f', 6));
  }

  QSurfaceFormat format;
  format.setDepthBufferSize(24);
  switch (olive::CurrentConfig.gpu_acceleration) {
  case olive::kGPUAccelerationLight:
    // no multisampling, and the GPU is held to the display refresh rate
    format.setSamples(0);
    format.setSwapInterval(1);
    break;
  case olive::kGPUAccelerationAggressive:
    // heavy multisampling and no vsync, so the GPU is free to run as fast as it can
    format.setSamples(8);
    format.setSwapInterval(0);
    break;
  case olive::kGPUAccelerationBalanced:
  default:
    format.setSamples(4);
    format.setSwapInterval(1);
    break;
  }
  QSurfaceFormat::setDefaultFormat(format);

  QApplication a(argc, argv);
  a.setWindowIcon(QIcon(":/icons/oliveplus.png"));
  QGuiApplication::setApplicationDisplayName("OlivePLUS");

  // start media icon service (uses QPixmaps which require a QGuiApplication to have been created)
  olive::media_icon_service = std::unique_ptr<MediaIconService>(new MediaIconService());

  // (the organization/application name data was set before QApplication, see above)

#if (QT_VERSION >= QT_VERSION_CHECK(5, 7, 0))
  QGuiApplication::setDesktopFileName("org.olivevideoeditor.Olive");
#endif

  MainWindow w(nullptr);

  // connect main window's first paint to global's init finished function
  QObject::connect(&w, SIGNAL(finished_first_paint()), olive::Global.get(), SLOT(finished_initialize()), Qt::QueuedConnection);

  if (!load_proj.isEmpty()) {
    olive::Global->load_project_on_launch(load_proj);
  }
  if (launch_fullscreen) {
    w.showFullScreen();
  } else {
    w.showMaximized();
  }

  return a.exec();
}
