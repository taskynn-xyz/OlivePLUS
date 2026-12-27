#ifndef UPDATENOTIFICATION_H
#define UPDATENOTIFICATION_H

#include <QObject>
#include <QPointer>
#include <QUrl>

class QFile;
class QNetworkReply;
class QProgressDialog;

class UpdateNotification : public QObject {
  Q_OBJECT
public:
  explicit UpdateNotification(QObject* parent = nullptr);

  /** Check GitHub for a newer release. Automatic checks stay silent on failure. */
  void check(bool user_initiated = false);

  static bool IsNewerVersion(const QString& candidate, const QString& current);

private slots:
  void download_ready_read();
  void download_progress(qint64 bytes_received, qint64 bytes_total);
  void download_finished();
  void cancel_download();

private:
  void handle_release(QNetworkReply* reply, bool user_initiated);
  void begin_download(const QUrl& url, const QString& file_name,
                      const QString& version, bool portable, const QUrl& checksum_url);
  void verify_checksum(const QString& path, bool portable);
  void launch_installed(const QString& installer_path);
  void launch_portable(const QString& package_path);
  void launch_linux_update(const QString& archive_path);
  void launch_macos_update(const QString& zip_path);
  void report_check_error(const QString& message, bool user_initiated);

  QNetworkReply* download_reply_;
  QNetworkReply* checksum_reply_;
  QFile* download_file_;
  QPointer<QProgressDialog> progress_dialog_;
  QString download_path_;
  QString download_version_;
  QString download_asset_name_;
  QUrl download_checksum_url_;
  bool download_portable_;
  bool download_cancelled_;
};

namespace olive {
  extern UpdateNotification update_notifier;
}

#endif // UPDATENOTIFICATION_H
