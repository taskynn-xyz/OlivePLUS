#include "updatenotification.h"

#include <QApplication>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStringList>
#include <QUrl>

#include "global/version.h"
#include "mainwindow.h"

UpdateNotification olive::update_notifier;

namespace {

QString clean_version(QString version) {
  version = version.trimmed();
  if (version.startsWith('v', Qt::CaseInsensitive)) {
    version.remove(0, 1);
  }
  for (int i = 0; i < version.size(); i++) {
    if (version.at(i) == '-' || version.at(i) == '+') {
      version.truncate(i);
      break;
    }
  }
  return version;
}

QString markdown_inline(QString text) {
  text.replace(QRegularExpression(QStringLiteral("\\*\\*(.+?)\\*\\*")), QStringLiteral("<b>\\1</b>"));
  text.replace(QRegularExpression(QStringLiteral("__(.+?)__")), QStringLiteral("<b>\\1</b>"));
  text.replace(QRegularExpression(QStringLiteral("\\*([^*\\n]+)\\*")), QStringLiteral("<i>\\1</i>"));
  text.replace(QRegularExpression(QStringLiteral("`([^`\\n]+)`")), QStringLiteral("<code>\\1</code>"));
  text.replace(QRegularExpression(QStringLiteral("\\[([^\\]]+)\\]\\(([^)\\s]+)\\)")),
               QStringLiteral("<a href=\"\\2\">\\1</a>"));
  return text;
}

QString markdown_to_html(const QString& markdown) {
  const QStringList lines = markdown.toHtmlEscaped().split('\n');
  QString html;
  QString list_tag;

  auto close_list = [&html, &list_tag]() {
    if (!list_tag.isEmpty()) {
      html += QStringLiteral("</%1>").arg(list_tag);
      list_tag.clear();
    }
  };

  for (int i = 0; i < lines.size(); i++) {
    QString line = lines.at(i);
    if (line.endsWith('\r')) {
      line.chop(1);
    }
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty()) {
      close_list();
      continue;
    }

    const QRegularExpressionMatch heading = QRegularExpression(QStringLiteral("^(#{1,6})\\s+(.+)$"))
        .match(trimmed);
    if (heading.hasMatch()) {
      close_list();
      html += QStringLiteral("<p><b>%1</b></p>").arg(markdown_inline(heading.captured(2)));
      continue;
    }

    const QRegularExpressionMatch bullet = QRegularExpression(QStringLiteral("^\\s*[-*+]\\s+(.+)$"))
        .match(line);
    const QRegularExpressionMatch numbered = QRegularExpression(QStringLiteral("^\\s*\\d+[.)]\\s+(.+)$"))
        .match(line);
    if (bullet.hasMatch() || numbered.hasMatch()) {
      const QString tag = bullet.hasMatch() ? QStringLiteral("ul") : QStringLiteral("ol");
      if (list_tag != tag) {
        close_list();
        html += QStringLiteral("<%1>").arg(tag);
        list_tag = tag;
      }
      const QString item = bullet.hasMatch() ? bullet.captured(1) : numbered.captured(1);
      html += QStringLiteral("<li>%1</li>").arg(markdown_inline(item));
      continue;
    }

    close_list();
    html += QStringLiteral("<p>%1</p>").arg(markdown_inline(trimmed));
  }
  close_list();
  return html;
}

bool is_installed_build() {
#ifdef Q_OS_WIN
  QSettings settings("HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OlivePLUS",
                     QSettings::NativeFormat);
  const QString location = settings.value("InstallLocation").toString();
  if (!location.isEmpty()) {
    const QString app_dir = QDir::cleanPath(QCoreApplication::applicationDirPath());
    const QString install_dir = QDir::cleanPath(QDir(location).absolutePath());
    return app_dir.compare(install_dir, Qt::CaseInsensitive) == 0;
  }
#endif
  return QFileInfo::exists(QDir(QCoreApplication::applicationDirPath()).filePath("uninstall.exe"));
}

QString preferred_asset_name(bool portable) {
#ifdef Q_OS_WIN
  return portable ? "OlivePLUS-windows-x64.zip" : "OlivePLUS-windows-x64-setup.exe";
#elif defined(Q_OS_MACOS) || defined(Q_OS_MAC)
  Q_UNUSED(portable);
  return "OlivePLUS-macos.zip";
#elif defined(Q_OS_LINUX)
  Q_UNUSED(portable);
  return "OlivePLUS-linux-x64.tar.gz";
#else
  Q_UNUSED(portable);
  return QString();
#endif
}

bool asset_matches_platform(const QString& lower, bool portable) {
#ifdef Q_OS_WIN
  if (portable) {
    return lower.endsWith(".zip") && lower.contains("windows");
  }
  return (lower.endsWith("-setup.exe") || lower.endsWith("setup.exe"))
      && (lower.contains("windows") || lower.contains("oliveplus"));
#elif defined(Q_OS_MACOS) || defined(Q_OS_MAC)
  Q_UNUSED(portable);
  return lower.endsWith(".zip")
      && (lower.contains("macos") || lower.contains("osx") || lower.contains("mac"));
#elif defined(Q_OS_LINUX)
  Q_UNUSED(portable);
  return (lower.endsWith(".tar.gz") || lower.endsWith(".tgz")) && lower.contains("linux");
#else
  Q_UNUSED(lower);
  Q_UNUSED(portable);
  return false;
#endif
}

QString find_release_asset(const QJsonArray& assets, bool portable, QString* name_out) {
  const QString preferred = preferred_asset_name(portable);
  if (preferred.isEmpty()) {
    return QString();
  }

  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < assets.size(); i++) {
      const QJsonObject asset = assets.at(i).toObject();
      const QString name = asset.value("name").toString();
      const QString url = asset.value("browser_download_url").toString();
      if (name.isEmpty() || url.isEmpty()) {
        continue;
      }
      const QString lower = name.toLower();
      const bool match = (pass == 0)
          ? (lower == preferred.toLower())
          : asset_matches_platform(lower, portable);
      if (match) {
        if (name_out != nullptr) {
          *name_out = QFileInfo(name).fileName();
        }
        return url;
      }
    }
  }
  return QString();
}

QString find_checksum_asset(const QJsonArray& assets, const QString& asset_name) {
  const QStringList preferred = QStringList() << "sha256sums.txt" << "sha256sum.txt"
                                              << "checksums.txt" << "sha256-checksums.txt";
  const QString per_asset = (asset_name + ".sha256").toLower();

  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < assets.size(); i++) {
      const QJsonObject asset = assets.at(i).toObject();
      const QString name = asset.value("name").toString();
      const QString url = asset.value("browser_download_url").toString();
      if (name.isEmpty() || url.isEmpty()) {
        continue;
      }
      const QString lower = name.toLower();
      if (pass == 0) {
        if (preferred.contains(lower)) {
          return url;
        }
      } else if (lower == per_asset || lower.endsWith(".sha256")) {
        return url;
      }
    }
  }
  return QString();
}

bool is_sha256_hex(const QString& value) {
  if (value.size() != 64) {
    return false;
  }
  for (int i = 0; i < value.size(); i++) {
    const QChar c = value.at(i);
    const bool digit = c >= '0' && c <= '9';
    const bool lower = c >= 'a' && c <= 'f';
    const bool upper = c >= 'A' && c <= 'F';
    if (!digit && !lower && !upper) {
      return false;
    }
  }
  return true;
}

QString parse_checksum_for(const QString& text, const QString& asset_name) {
  QString bare_hash;
  const QStringList lines = text.split('\n');
  for (int i = 0; i < lines.size(); i++) {
    const QString line = lines.at(i).trimmed();
    if (line.isEmpty() || line.startsWith('#')) {
      continue;
    }
    int split = 0;
    while (split < line.size() && !line.at(split).isSpace()) {
      split++;
    }
    const QString hash = line.left(split).toLower();
    if (!is_sha256_hex(hash)) {
      continue;
    }
    QString name = line.mid(split).trimmed();
    if (name.startsWith('*')) {
      name.remove(0, 1);
    }
    name = QFileInfo(name).fileName();
    if (name.isEmpty()) {
      if (bare_hash.isEmpty()) {
        bare_hash = hash;
      }
      continue;
    }
    if (name.compare(asset_name, Qt::CaseInsensitive) == 0) {
      return hash;
    }
  }
  return bare_hash;
}

QUrl update_api_url() {
  const QString override_url = QString::fromUtf8(qgetenv("OLIVEPLUS_UPDATE_API_URL")).trimmed();
  if (!override_url.isEmpty()) {
    const QUrl url(override_url);
    const QString host = url.host().toLower();
    const bool local = host == "127.0.0.1" || host == "localhost" || host == "::1";
    if (url.isValid() && url.scheme() == "http" && local) {
      return url;
    }
  }
  return QUrl(QString("https://api.github.com/repos/%1/releases/latest").arg(OLIVEPLUS_GITHUB_REPO));
}

QString linux_bundle_root() {
#ifdef Q_OS_LINUX
  const QString env_appdir = QString::fromLocal8Bit(qgetenv("APPDIR"));
  if (!env_appdir.isEmpty()) {
    QDir env_dir(env_appdir);
    if (env_dir.exists("AppRun") || env_dir.exists("usr/bin/olive-editor")) {
      return QDir::cleanPath(env_dir.absolutePath());
    }
  }
  QDir app_dir(QCoreApplication::applicationDirPath());
  if (app_dir.exists("../../AppRun") || app_dir.exists("../../usr/bin/olive-editor")) {
    return QDir::cleanPath(app_dir.absoluteFilePath("../.."));
  }
#endif
  return QString();
}

QString macos_bundle_path() {
#if defined(Q_OS_MACOS) || defined(Q_OS_MAC)
  QDir app_dir(QCoreApplication::applicationDirPath());
  if (app_dir.dirName() == "MacOS" && QFileInfo::exists(app_dir.filePath("../Info.plist"))) {
    return QDir::cleanPath(app_dir.filePath("../.."));
  }
#endif
  return QString();
}

} // namespace

UpdateNotification::UpdateNotification(QObject* parent) :
  QObject(parent),
  download_reply_(nullptr),
  checksum_reply_(nullptr),
  download_file_(nullptr),
  download_portable_(false),
  download_cancelled_(false)
{
}

bool UpdateNotification::IsNewerVersion(const QString& candidate, const QString& current) {
  const QStringList candidate_parts = clean_version(candidate).split('.');
  const QStringList current_parts = clean_version(current).split('.');
  const int count = qMax(candidate_parts.size(), current_parts.size());
  for (int i = 0; i < count; i++) {
    bool candidate_ok = true;
    bool current_ok = true;
    const int candidate_number = i < candidate_parts.size() ? candidate_parts.at(i).toInt(&candidate_ok) : 0;
    const int current_number = i < current_parts.size() ? current_parts.at(i).toInt(&current_ok) : 0;
    const int candidate_value = candidate_ok ? candidate_number : 0;
    const int current_value = current_ok ? current_number : 0;
    if (candidate_value > current_value) {
      return true;
    }
    if (candidate_value < current_value) {
      return false;
    }
  }
  return false;
}

void UpdateNotification::check(bool user_initiated) {
  QNetworkAccessManager* manager = new QNetworkAccessManager(this);
  QNetworkRequest request(update_api_url());
  request.setRawHeader("Accept", "application/vnd.github+json");
  request.setRawHeader("User-Agent", QString("OlivePLUS-Updater/%1").arg(OLIVEPLUS_VERSION).toUtf8());
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
#else
  request.setAttribute(QNetworkRequest::FollowRedirectsAttribute, true);
#endif

  QNetworkReply* reply = manager->get(request);
  reply->setProperty("oliveUserInitiated", user_initiated);
  connect(reply, &QNetworkReply::finished, this, [this, reply, manager]() {
    const bool initiated = reply->property("oliveUserInitiated").toBool();
    handle_release(reply, initiated);
    reply->deleteLater();
    manager->deleteLater();
  });

  if (user_initiated && olive::MainWindow != nullptr && olive::MainWindow->statusBar() != nullptr) {
    olive::MainWindow->statusBar()->showMessage(tr("Checking for updates..."));
  }
}

void UpdateNotification::report_check_error(const QString& message, bool user_initiated) {
  if (user_initiated) {
    QMessageBox::warning(olive::MainWindow, tr("Update Check Failed"), message);
  }
}

void UpdateNotification::handle_release(QNetworkReply* reply, bool user_initiated) {
  if (olive::MainWindow != nullptr && olive::MainWindow->statusBar() != nullptr && user_initiated) {
    olive::MainWindow->statusBar()->clearMessage();
  }

  if (reply->error() != QNetworkReply::NoError) {
    report_check_error(tr("Could not check GitHub for updates.\n\n%1").arg(reply->errorString()), user_initiated);
    return;
  }

  const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  if (status != 200) {
    report_check_error(tr("GitHub returned an error while checking for updates (HTTP %1).").arg(status), user_initiated);
    return;
  }

  QJsonParseError parse_error;
  const QJsonDocument document = QJsonDocument::fromJson(reply->readAll(), &parse_error);
  if (parse_error.error != QJsonParseError::NoError || !document.isObject()) {
    report_check_error(tr("GitHub returned an invalid release response."), user_initiated);
    return;
  }

  const QJsonObject release = document.object();
  const QString tag = release.value("tag_name").toString();
  if (tag.isEmpty()) {
    report_check_error(tr("The latest GitHub release has no version tag."), user_initiated);
    return;
  }

  if (!IsNewerVersion(tag, OLIVEPLUS_VERSION)) {
    if (user_initiated) {
      QMessageBox::information(olive::MainWindow, tr("No Updates"),
                               tr("You are using the latest version of OlivePLUS (%1).").arg(OLIVEPLUS_VERSION));
    }
    return;
  }

  const QString latest = clean_version(tag);
  if (!user_initiated) {
    if (olive::MainWindow != nullptr && olive::MainWindow->statusBar() != nullptr) {
      olive::MainWindow->statusBar()->showMessage(
            tr("OlivePLUS %1 is available. Use Help > Check for Updates to install it.").arg(latest));
    }
    return;
  }

  const QString html_url = release.value("html_url").toString();
  const QString body = release.value("body").toString().trimmed();
  const QJsonArray assets = release.value("assets").toArray();
  const bool portable = !is_installed_build();

  QString asset_name;
  const QString asset_url = find_release_asset(assets, portable, &asset_name);
  const QString checksum_url = asset_url.isEmpty() ? QString()
                                                   : find_checksum_asset(assets, asset_name);

  QMessageBox box(olive::MainWindow);
  box.setIcon(QMessageBox::Information);
  box.setWindowTitle(tr("Update Available"));
  box.setText(tr("OlivePLUS %1 is available. You have %2.").arg(latest, OLIVEPLUS_VERSION));
  QString details = body;
  if (details.size() > 1500) {
    details = details.left(1500) + "...";
  }
  if (details.isEmpty()) {
    details = tr("Open the release page to see what changed.");
  }
  if (!asset_url.isEmpty() && checksum_url.isEmpty()) {
    details += "\n\n" + tr("This release has no SHA-256 checksum file, so automatic update is disabled.");
  }
  box.setTextFormat(Qt::RichText);
  box.setInformativeText(markdown_to_html(details));

  QPushButton* install_button = nullptr;
  if (!asset_url.isEmpty() && !checksum_url.isEmpty()) {
    install_button = box.addButton(portable ? tr("Download && Update") : tr("Download && Install"),
                                   QMessageBox::AcceptRole);
  }
  QPushButton* page_button = nullptr;
  if (!html_url.isEmpty()) {
    page_button = box.addButton(tr("Open Release Page"), QMessageBox::ActionRole);
  }
  QPushButton* later_button = box.addButton(QMessageBox::Cancel);
  box.setDefaultButton(install_button != nullptr ? install_button : later_button);
  box.exec();

  if (install_button != nullptr && box.clickedButton() == install_button) {
    begin_download(QUrl(asset_url), asset_name, latest, portable, QUrl(checksum_url));
  } else if (page_button != nullptr && box.clickedButton() == page_button) {
    QDesktopServices::openUrl(QUrl(html_url));
  }
}

void UpdateNotification::begin_download(const QUrl& url, const QString& file_name,
                                        const QString& version, bool portable,
                                        const QUrl& checksum_url) {
  QString safe_name = QFileInfo(file_name).fileName();
  if (safe_name.isEmpty()) {
#ifdef Q_OS_WIN
    safe_name = portable ? "OlivePLUS-update.zip" : "OlivePLUS-update-setup.exe";
#elif defined(Q_OS_MACOS) || defined(Q_OS_MAC)
    safe_name = "OlivePLUS-update.zip";
#else
    safe_name = "OlivePLUS-update.tar.gz";
#endif
  }

  download_path_ = QDir(QDir::tempPath()).filePath(QString("OlivePLUS-update-%1-%2").arg(version, safe_name));
  QFile::remove(download_path_);

  download_file_ = new QFile(download_path_);
  if (!download_file_->open(QIODevice::WriteOnly)) {
    QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                         tr("Could not write the update file to:\n%1").arg(QDir::toNativeSeparators(download_path_)));
    delete download_file_;
    download_file_ = nullptr;
    download_path_.clear();
    return;
  }

  download_version_ = version;
  download_asset_name_ = safe_name;
  download_checksum_url_ = checksum_url;
  download_portable_ = portable;
  download_cancelled_ = false;

  progress_dialog_ = new QProgressDialog(tr("Downloading OlivePLUS %1...").arg(version), tr("Cancel"),
                                         0, 100, olive::MainWindow);
  progress_dialog_->setWindowTitle(tr("OlivePLUS Update"));
  progress_dialog_->setWindowModality(Qt::WindowModal);
  progress_dialog_->setMinimumDuration(0);
  progress_dialog_->setAutoClose(false);
  progress_dialog_->setAutoReset(false);
  progress_dialog_->setValue(0);
  connect(progress_dialog_, &QProgressDialog::canceled, this, &UpdateNotification::cancel_download);

  QNetworkAccessManager* manager = new QNetworkAccessManager(this);
  QNetworkRequest request(url);
  request.setRawHeader("User-Agent", QString("OlivePLUS-Updater/%1").arg(OLIVEPLUS_VERSION).toUtf8());
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
#else
  request.setAttribute(QNetworkRequest::FollowRedirectsAttribute, true);
#endif

  download_reply_ = manager->get(request);
  connect(download_reply_, &QNetworkReply::readyRead, this, &UpdateNotification::download_ready_read);
  connect(download_reply_, &QNetworkReply::downloadProgress, this, &UpdateNotification::download_progress);
  connect(download_reply_, &QNetworkReply::finished, this, [this, manager]() {
    download_finished();
    if (download_reply_ != nullptr) {
      download_reply_->deleteLater();
      download_reply_ = nullptr;
    }
    manager->deleteLater();
  });
}

void UpdateNotification::download_ready_read() {
  if (download_reply_ != nullptr && download_file_ != nullptr) {
    download_file_->write(download_reply_->readAll());
  }
}

void UpdateNotification::download_progress(qint64 bytes_received, qint64 bytes_total) {
  if (progress_dialog_ != nullptr && bytes_total > 0) {
    progress_dialog_->setValue(static_cast<int>((bytes_received * 100) / bytes_total));
  }
}

void UpdateNotification::cancel_download() {
  if (download_reply_ != nullptr) {
    download_cancelled_ = true;
    download_reply_->abort();
  }
}

void UpdateNotification::download_finished() {
  const bool cancelled = download_cancelled_;
  download_cancelled_ = false;
  const QNetworkReply::NetworkError error = download_reply_ != nullptr ? download_reply_->error()
                                                                      : QNetworkReply::UnknownNetworkError;
  const QString error_string = download_reply_ != nullptr ? download_reply_->errorString()
                                                          : tr("Unknown error");
  const int status = download_reply_ != nullptr
      ? download_reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() : 0;

  if (download_file_ != nullptr) {
    download_file_->flush();
    download_file_->close();
    delete download_file_;
    download_file_ = nullptr;
  }
  if (progress_dialog_ != nullptr) {
    progress_dialog_->close();
    progress_dialog_->deleteLater();
    progress_dialog_ = nullptr;
  }

  if (cancelled) {
    QFile::remove(download_path_);
    download_path_.clear();
    return;
  }

  if (error != QNetworkReply::NoError || (status != 0 && status != 200)) {
    QFile::remove(download_path_);
    QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                         tr("The update could not be downloaded.\n\n%1").arg(error_string));
    download_path_.clear();
    return;
  }

  const QFileInfo info(download_path_);
  if (!info.exists() || info.size() == 0) {
    QFile::remove(download_path_);
    QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                         tr("The downloaded update file is empty."));
    download_path_.clear();
    return;
  }

  const QString path = download_path_;
  const bool portable = download_portable_;
  download_path_.clear();

  verify_checksum(path, portable);
}

void UpdateNotification::verify_checksum(const QString& path, bool portable) {
  if (download_checksum_url_.isEmpty()) {
    QFile::remove(path);
    QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                         tr("The update could not be verified because no SHA-256 checksum file is available."));
    return;
  }

  QNetworkAccessManager* manager = new QNetworkAccessManager(this);
  QNetworkRequest request(download_checksum_url_);
  request.setRawHeader("User-Agent", QString("OlivePLUS-Updater/%1").arg(OLIVEPLUS_VERSION).toUtf8());
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
#else
  request.setAttribute(QNetworkRequest::FollowRedirectsAttribute, true);
#endif

  checksum_reply_ = manager->get(request);
  connect(checksum_reply_, &QNetworkReply::finished, this, [this, manager, path, portable]() {
    QNetworkReply* reply = checksum_reply_;
    checksum_reply_ = nullptr;
    if (reply == nullptr) {
      manager->deleteLater();
      QFile::remove(path);
      return;
    }
    const QNetworkReply::NetworkError error = reply->error();
    const QString error_string = reply->errorString();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray data = reply->readAll();
    reply->deleteLater();
    manager->deleteLater();

    if (error != QNetworkReply::NoError || (status != 0 && status != 200)) {
      QFile::remove(path);
      QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                           tr("The update checksum file could not be downloaded.\n\n%1").arg(error_string));
      return;
    }

    const QString expected = parse_checksum_for(QString::fromUtf8(data), download_asset_name_);
    if (expected.isEmpty()) {
      QFile::remove(path);
      QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                           tr("The checksum file has no SHA-256 entry for %1. The update was canceled.")
                           .arg(download_asset_name_));
      return;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
      QFile::remove(path);
      QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                           tr("The downloaded update file could not be read for checksum verification."));
      return;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const bool hashed = hash.addData(&file);
    file.close();
    if (!hashed) {
      QFile::remove(path);
      QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                           tr("The downloaded update file could not be read for checksum verification."));
      return;
    }

    const QString actual = QString::fromLatin1(hash.result().toHex());
    if (actual.compare(expected, Qt::CaseInsensitive) != 0) {
      QFile::remove(path);
      QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                           tr("The downloaded update failed the SHA-256 checksum check. "
                              "It was deleted and will not be installed.\n\nExpected: %1\nActual: %2")
                           .arg(expected, actual));
      return;
    }

    if (portable) {
      launch_portable(path);
    } else {
      launch_installed(path);
    }
  });
}

void UpdateNotification::launch_installed(const QString& installer_path) {
#ifndef Q_OS_WIN
  launch_portable(installer_path);
  return;
#else
  if (olive::MainWindow != nullptr && !olive::MainWindow->close()) {
    return;
  }

  if (!QProcess::startDetached(installer_path, QStringList() << "/S" << "/UPDATE=1")) {
    QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                         tr("Could not start the installer. You can run it manually:\n%1")
                         .arg(QDir::toNativeSeparators(installer_path)));
    return;
  }
  QApplication::quit();
#endif
}

void UpdateNotification::launch_portable(const QString& zip_path) {
#ifdef Q_OS_WIN
  const QString app_dir = QCoreApplication::applicationDirPath();
  const QString exe_path = QCoreApplication::applicationFilePath();
  const QString script_path = QDir(QDir::tempPath()).filePath(
        QString("OlivePLUS-updater-%1.ps1").arg(QCoreApplication::applicationPid()));

  QFile script(script_path);
  if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
    QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                         tr("Could not create the portable update script. The update file is:\n%1")
                         .arg(QDir::toNativeSeparators(zip_path)));
    return;
  }

  const QString script_body =
      "param([int]$ProcessId, [string]$ZipPath, [string]$AppDir, [string]$ExePath)\n"
      "try {\n"
      "    Wait-Process -Id $ProcessId -ErrorAction SilentlyContinue\n"
      "    Start-Sleep -Milliseconds 500\n"
      "    $extract = Join-Path $env:TEMP (\"OlivePLUS-update-\" + [guid]::NewGuid().ToString(\"N\"))\n"
      "    New-Item -ItemType Directory -Path $extract -Force | Out-Null\n"
      "    Expand-Archive -LiteralPath $ZipPath -DestinationPath $extract -Force\n"
      "    $source = Join-Path $extract \"OlivePLUS\"\n"
      "    if (-not (Test-Path $source)) {\n"
      "        $dirs = @(Get-ChildItem $extract -Directory)\n"
      "        if ($dirs.Count -gt 0) { $source = $dirs[0].FullName } else { $source = $extract }\n"
      "    }\n"
      "    Copy-Item -Path (Join-Path $source \"*\") -Destination $AppDir -Recurse -Force\n"
      "    Remove-Item $extract -Recurse -Force -ErrorAction SilentlyContinue\n"
      "    Remove-Item $ZipPath -Force -ErrorAction SilentlyContinue\n"
      "    Start-Process -FilePath $ExePath -WorkingDirectory $AppDir\n"
      "} catch {\n"
      "    $message = \"OlivePLUS update failed: \" + $_.Exception.Message\n"
      "    Add-Content -Path (Join-Path $env:TEMP \"OlivePLUS-update-error.log\") -Value $message\n"
      "    Add-Type -AssemblyName System.Windows.Forms\n"
      "    [System.Windows.Forms.MessageBox]::Show($message, \"OlivePLUS Update\") | Out-Null\n"
      "}\n"
      "Remove-Item -LiteralPath $MyInvocation.MyCommand.Path -Force -ErrorAction SilentlyContinue\n";
  script.write(script_body.toUtf8());
  script.close();

  if (olive::MainWindow != nullptr && !olive::MainWindow->close()) {
    QFile::remove(script_path);
    return;
  }

  QStringList arguments;
  arguments << "-NoProfile" << "-ExecutionPolicy" << "Bypass" << "-WindowStyle" << "Hidden"
            << "-File" << script_path
            << "-ProcessId" << QString::number(QCoreApplication::applicationPid())
            << "-ZipPath" << zip_path
            << "-AppDir" << app_dir
            << "-ExePath" << exe_path;
  if (!QProcess::startDetached("powershell.exe", arguments)) {
    QFile::remove(script_path);
    QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                         tr("Could not start the portable updater. The update file is:\n%1")
                         .arg(QDir::toNativeSeparators(zip_path)));
    return;
  }
  QApplication::quit();
#elif defined(Q_OS_MACOS) || defined(Q_OS_MAC)
  launch_macos_update(zip_path);
#elif defined(Q_OS_LINUX)
  launch_linux_update(zip_path);
#else
  Q_UNUSED(zip_path);
  QDesktopServices::openUrl(QUrl(QString("https://github.com/%1/releases/latest").arg(OLIVEPLUS_GITHUB_REPO)));
#endif
}

void UpdateNotification::launch_linux_update(const QString& archive_path) {
#ifdef Q_OS_LINUX
  const QString app_dir = linux_bundle_root();
  if (app_dir.isEmpty()) {
    QMessageBox::information(olive::MainWindow, tr("Update Downloaded"),
                             tr("The update was downloaded to:\n%1\n\nThis build is not running from a portable OlivePLUS folder, so it cannot update itself. Download the new package from the release page.")
                             .arg(QDir::toNativeSeparators(archive_path)));
    QDesktopServices::openUrl(QUrl(QString("https://github.com/%1/releases/latest").arg(OLIVEPLUS_GITHUB_REPO)));
    return;
  }

  const QString exe_path = QCoreApplication::applicationFilePath();
  const QString script_path = QDir(QDir::tempPath()).filePath(
        QString("OlivePLUS-updater-%1.sh").arg(QCoreApplication::applicationPid()));
  QFile script(script_path);
  if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
    QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                         tr("Could not create the update script. The update file is:\n%1")
                         .arg(QDir::toNativeSeparators(archive_path)));
    return;
  }

  const QString script_body = QString::fromUtf8(R"LINUXUPDATER(#!/bin/sh
pid="$1"
archive="$2"
appdir="$3"
exe="$4"
log="${TMPDIR:-/tmp}/OlivePLUS-update-error.log"
notify_error() {
  printf '%s\n' "$1" >> "$log" 2>/dev/null || true
  if command -v zenity >/dev/null 2>&1; then
    zenity --error --title="OlivePLUS Update" --text="$1" >/dev/null 2>&1 || true
  elif command -v kdialog >/dev/null 2>&1; then
    kdialog --title "OlivePLUS Update" --error "$1" >/dev/null 2>&1 || true
  elif command -v xmessage >/dev/null 2>&1; then
    xmessage -center "OlivePLUS Update: $1" >/dev/null 2>&1 || true
  fi
}
relaunch_old() {
  if [ -x "$appdir/AppRun" ]; then
    ( cd "$appdir" && nohup ./AppRun >/dev/null 2>&1 & )
  elif [ -x "$exe" ]; then
    ( cd "$(dirname "$exe")" && nohup "$exe" >/dev/null 2>&1 & )
  fi
}
while kill -0 "$pid" 2>/dev/null; do sleep 0.2; done
tmp="$(mktemp -d "${TMPDIR:-/tmp}/oliveplus-update.XXXXXX")" || { notify_error "Could not create a temporary folder."; relaunch_old; exit 1; }
cleanup() { rm -rf "$tmp"; }
trap cleanup EXIT
if ! tar -xzf "$archive" -C "$tmp" >/dev/null 2>&1; then
  notify_error "The update archive could not be extracted."
  rm -f "$archive"
  relaunch_old
  exit 1
fi
src="$tmp/OlivePLUS-linux-x64"
if [ ! -x "$src/AppRun" ] && [ ! -x "$src/usr/bin/olive-editor" ]; then
  src=""
  for candidate in "$tmp"/*; do
    if [ -d "$candidate" ] && { [ -x "$candidate/AppRun" ] || [ -x "$candidate/usr/bin/olive-editor" ]; }; then
      src="$candidate"
      break
    fi
  done
fi
if [ -z "$src" ] || [ ! -d "$src" ]; then
  notify_error "The update archive does not contain a valid OlivePLUS package."
  rm -f "$archive"
  relaunch_old
  exit 1
fi
parent="$(dirname "$appdir")"
if [ ! -w "$parent" ]; then
  notify_error "No write permission for $parent. Install the update manually."
  rm -f "$archive"
  relaunch_old
  exit 1
fi
backup="${appdir}.oliveplus-backup-$$"
if mv "$appdir" "$backup" && cp -a "$src" "$appdir"; then
  rm -rf "$backup"
  rm -f "$archive"
  if [ -x "$appdir/AppRun" ]; then
    ( cd "$appdir" && nohup ./AppRun >/dev/null 2>&1 & )
  else
    ( cd "$(dirname "$exe")" && nohup "$exe" >/dev/null 2>&1 & )
  fi
else
  if [ -d "$backup" ]; then
    rm -rf "$appdir"
    mv "$backup" "$appdir"
  fi
  notify_error "The update could not be installed. The previous version was restored."
  relaunch_old
fi
rm -f "$0" 2>/dev/null || true
)LINUXUPDATER");
  script.write(script_body.toUtf8());
  script.close();
  QFile::setPermissions(script_path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

  if (olive::MainWindow != nullptr && !olive::MainWindow->close()) {
    QFile::remove(script_path);
    return;
  }

  QStringList arguments;
  arguments << script_path << QString::number(QCoreApplication::applicationPid())
            << archive_path << app_dir << exe_path;
  if (!QProcess::startDetached("/bin/sh", arguments)) {
    QFile::remove(script_path);
    QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                         tr("Could not start the update script. The update file is:\n%1")
                         .arg(QDir::toNativeSeparators(archive_path)));
    return;
  }
  QApplication::quit();
#else
  Q_UNUSED(archive_path);
#endif
}

void UpdateNotification::launch_macos_update(const QString& zip_path) {
#if defined(Q_OS_MACOS) || defined(Q_OS_MAC)
  const QString bundle_path = macos_bundle_path();
  if (bundle_path.isEmpty()) {
    QMessageBox::information(olive::MainWindow, tr("Update Downloaded"),
                             tr("The update was downloaded to:\n%1\n\nThis build is not running from an OlivePLUS app bundle, so it cannot update itself. Download the new package from the release page.")
                             .arg(QDir::toNativeSeparators(zip_path)));
    QDesktopServices::openUrl(QUrl(QString("https://github.com/%1/releases/latest").arg(OLIVEPLUS_GITHUB_REPO)));
    return;
  }

  const QString exe_path = QCoreApplication::applicationFilePath();
  const QString script_path = QDir(QDir::tempPath()).filePath(
        QString("OlivePLUS-updater-%1.sh").arg(QCoreApplication::applicationPid()));
  QFile script(script_path);
  if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
    QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                         tr("Could not create the update script. The update file is:\n%1")
                         .arg(QDir::toNativeSeparators(zip_path)));
    return;
  }

  const QString script_body = QString::fromUtf8(R"MACUPDATER(#!/bin/sh
pid="$1"
archive="$2"
bundle="$3"
exe="$4"
notify_error() {
  message="$1"
  osascript -e 'display alert "OlivePLUS Update" message "'"$message"'" as critical' >/dev/null 2>&1 || true
}
open_app() {
  if [ -d "$bundle" ]; then open "$bundle" >/dev/null 2>&1 & fi
}
while kill -0 "$pid" 2>/dev/null; do sleep 0.2; done
tmp="$(mktemp -d "${TMPDIR:-/tmp}/oliveplus-update.XXXXXX")" || { notify_error "Could not create a temporary folder."; open_app; exit 1; }
cleanup() { rm -rf "$tmp"; }
trap cleanup EXIT
if command -v ditto >/dev/null 2>&1; then
  ditto -x -k "$archive" "$tmp" >/dev/null 2>&1 || true
else
  unzip -q "$archive" -d "$tmp" >/dev/null 2>&1 || true
fi
src="$tmp/OlivePLUS.app"
if [ ! -d "$src" ] || [ ! -x "$src/Contents/MacOS/OlivePLUS" ]; then
  notify_error "The update archive does not contain a valid OlivePLUS app."
  rm -f "$archive"
  open_app
  exit 1
fi
parent="$(dirname "$bundle")"
if [ ! -w "$parent" ]; then
  notify_error "No write permission for $parent. Move OlivePLUS to Applications or install the update manually."
  rm -f "$archive"
  open_app
  exit 1
fi
backup="${bundle}.oliveplus-backup-$$"
if mv "$bundle" "$backup" && ditto "$src" "$bundle"; then
  rm -rf "$backup"
  xattr -dr com.apple.quarantine "$bundle" >/dev/null 2>&1 || true
  rm -f "$archive"
  open_app
else
  if [ -d "$backup" ]; then
    rm -rf "$bundle"
    mv "$backup" "$bundle"
  fi
  notify_error "The update could not be installed. The previous version was restored."
  open_app
fi
rm -f "$0" 2>/dev/null || true
)MACUPDATER");
  script.write(script_body.toUtf8());
  script.close();
  QFile::setPermissions(script_path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

  if (olive::MainWindow != nullptr && !olive::MainWindow->close()) {
    QFile::remove(script_path);
    return;
  }

  QStringList arguments;
  arguments << script_path << QString::number(QCoreApplication::applicationPid())
            << zip_path << bundle_path << exe_path;
  if (!QProcess::startDetached("/bin/sh", arguments)) {
    QFile::remove(script_path);
    QMessageBox::warning(olive::MainWindow, tr("Update Failed"),
                         tr("Could not start the update script. The update file is:\n%1")
                         .arg(QDir::toNativeSeparators(zip_path)));
    return;
  }
  QApplication::quit();
#else
  Q_UNUSED(zip_path);
#endif
}
