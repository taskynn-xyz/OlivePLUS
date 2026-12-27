#include "changelogdialog.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QTabWidget>
#include <QTextBrowser>
#include <QDialogButtonBox>
#include <QFile>
#include <QFontDatabase>
#include <QTextStream>

#include "global/global.h"
#include "global/version.h"

namespace {

/// Load a file from the executable's Qt resources, falling back to a readable message
QString read_resource(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    return QString();
  }

  QTextStream stream(&file);
  return stream.readAll();
}

/// Return a standalone HTML document containing only the current release notes.
QString whats_new_html(const QString& full_html) {
  const QString start_marker = QStringLiteral("<!-- whats-new-start -->");
  const QString end_marker = QStringLiteral("<!-- whats-new-end -->");
  const int start = full_html.indexOf(start_marker);
  const int end = full_html.indexOf(end_marker);
  if (start < 0 || end <= start) return QString();

  QString style;
  const int style_start = full_html.indexOf(QStringLiteral("<style"));
  const int style_end = full_html.indexOf(QStringLiteral("</style>"), style_start);
  if (style_start >= 0 && style_end > style_start) {
    style = full_html.mid(style_start, style_end + int(QStringLiteral("</style>").size()) - style_start);
  }

  const QString section = full_html.mid(start + start_marker.size(), end - start - start_marker.size());
  return QStringLiteral("<html><head>%1</head><body>%2</body></html>").arg(style, section);
}

}

ChangelogDialog::ChangelogDialog(QWidget *parent, bool whats_new_only) :
  QDialog(parent)
{
  setWindowTitle(whats_new_only
                 ? QString("What's New in %1 %2").arg(olive::AppName, QStringLiteral(OLIVEPLUS_VERSION))
                 : QString("%1 - Changelog").arg(olive::AppName));
  resize(whats_new_only ? 680 : 820, whats_new_only ? 560 : 640);

  QVBoxLayout* layout = new QVBoxLayout(this);

  const QString changelog_html = read_resource(":/changelog/changelog.html");
  QTextBrowser* changelog = new QTextBrowser(this);
  changelog->setOpenExternalLinks(true);

  if (whats_new_only) {
    const QString release_html = changelog_html.isEmpty() ? QString() : whats_new_html(changelog_html);
    if (release_html.isEmpty()) {
      changelog->setPlainText(tr("The release notes could not be loaded."));
    } else {
      changelog->setHtml(release_html);
    }
    layout->addWidget(changelog, 1);
  } else {
    QTabWidget* tabs = new QTabWidget(this);
    if (changelog_html.isEmpty()) {
      changelog->setPlainText(tr("The changelog could not be loaded."));
    } else {
      changelog->setHtml(changelog_html);
    }
    changelog->setParent(tabs);
    tabs->addTab(changelog, tr("Changelog"));

    // Tab 2: the raw build notes the changelog is summarised from
    QTextBrowser* notes = new QTextBrowser(tabs);
    notes->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    notes->setLineWrapMode(QTextEdit::NoWrap);

    const QString build_notes = read_resource(":/changelog/buildnotes.txt");
    if (build_notes.isEmpty()) {
      notes->setPlainText(tr("The build notes could not be loaded."));
    } else {
      notes->setPlainText(build_notes);
    }
    tabs->addTab(notes, tr("Build Notes"));
    layout->addWidget(tabs, 1);
  }

  QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  layout->addWidget(buttons);

  connect(buttons, SIGNAL(rejected()), this, SLOT(reject()));
}
